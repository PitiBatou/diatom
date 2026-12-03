/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* An NTSC look for Genesis Plus GX, PicoDrive, Beetle SuperGrafx, armSNES,
 * PCSX ReARMed, armPSX and Yabanjin. See src/rikugame_ntsc.h.
 *
 * A work based on blargg's blitters, so under their licence, the GNU Lesser
 * General Public License 2.1 or later (vendor/blargg/LICENSE.txt).
 *
 * The filter is Shay Green's (blargg's) md_ntsc and snes_ntsc (vendor/blargg,
 * LGPL 2.1): his code makes the tables, and the kernels here draw from them
 * what his blitters draw, bit for bit (make check-ntsc), four pixels at a
 * time. md_ntsc's table has every 15-bit colour, where his has the Mega
 * Drive's 512.
 *
 * His blitter sums, for each output pixel, one table entry from each of the
 * last 6 to 12 input pixels. Seen from the input side, a pixel adds a run of
 * consecutive entries (14 for snes_ntsc, 16 for md_ntsc) to as many
 * consecutive output pixels. So the kernels keep the unfinished output
 * pixels as a running sum in vectors, add each input pixel's run with four
 * or five vector loads, and clamp and pack the finished ones together. The
 * entries are kept as 32 bits (his `unsigned long` is 64 on a 64-bit ARM,
 * with nothing his blitters read above bit 31), in run order, with zeros
 * around a run where a load reaches past it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rikugame_ntsc.h"
#include "../vendor/blargg/md_ntsc.h"
#include "../vendor/blargg/sms_ntsc.h"
#include "../vendor/blargg/snes_ntsc.h"

#define RG_NTSC_KEY "rikugame_ntsc"
#define OUT_W 1280                 /* wider than any filtered row */
#define OUT_H 512

/* MEGA: the Mega Drive's and Master System's filters, as Genesis Plus GX
 * chooses them. PCE: snes_ntsc at every width, for the consoles on the
 * SNES's 5.37 MHz pixel clock (PC Engine, SNES). WIDE: a console whose
 * modes span the others' pixel clocks (PlayStation, Saturn); each width
 * takes the filter whose clock it is closest to. */
enum { NONE, MEGA, PCE, WIDE };

/* Four pixels' sums. GCC's vector types: NEON on the ARC-S, SSE on a PC. */
typedef uint32_t v4 __attribute__((vector_size(16)));
typedef uint16_t h4 __attribute__((vector_size(8)));
typedef uint16_t h8 __attribute__((vector_size(16)));

/* md_ntsc, a colour's entries: the 16 an even pixel adds, then the 16 an odd
 * one adds, each a cache line of 64 bytes, so a pixel reads one line. A
 * table entry for each 15-bit colour: his own table has the Mega Drive's
 * 512, 8 levels a channel, which shows a PlayStation's, a Saturn's or a
 * 32X's 32 levels in bands. The table is 4.2 MB and a frame of shaded
 * polygons takes its entries from all over it, so each pixel's line is
 * asked for MD_AHEAD pixels before the kernel reads it. */
enum { MD_EVEN = 0, MD_ODD = 16, MD_STRIDE = 32, MD_COLOURS = md_ntsc_rgb15_size, MD_AHEAD = 16 };

/* snes_ntsc, a colour's entries at one burst phase: its three runs of 14,
 * with zeros around each for the loads that start up to 3 entries before a
 * run or end up to 3 past it */
enum { SN_A = 1, SN_B = 18, SN_C = 35, SN_STRIDE = 52, SN_BURSTS = snes_ntsc_burst_count,
       SN_COLOURS = snes_ntsc_palette_size, SN_RUN = 14 };

static int  g_signal = -1;         /* -1 off, else an index in the setups below */
static int  g_family = NONE;
static bool g_ready;               /* the tables made for g_signal */
static unsigned g_phase;

static sms_ntsc_t *g_sms;
static uint32_t   *g_md;           /* MD_COLOURS x MD_STRIDE */
static uint32_t   *g_snes;         /* SN_COLOURS x SN_BURSTS x SN_STRIDE */

static const char *const SIGNALS[] = { "composite", "svideo", "rgb", "monochrome", "rf" };
enum { SIG_RF = 4 };

/* RF: the composite signal through a modulator and a TV's tuner, a band
 * narrower and less clean. Composite's setup with less detail (sharpness,
 * resolution) and more of the colour carrier in it (artifacts, fringing,
 * bleed), on both clocks. On the Nintendo clock (snes_ntsc) the fields are
 * not merged either, as Snes9x's RF has them: each frame shows its own burst
 * phase, so the colour fringes crawl. The Mega Drive's clock keeps one phase
 * (md_ntsc, sms_ntsc model it so), and its fringes stay still on RF too. */
#define RF_SHARPNESS  (-0.3)
#define RF_RESOLUTION (-0.2)
#define RF_ARTIFACTS  (0.3)
#define RF_FRINGING   (0.3)
#define RF_BLEED      (0.3)
#define RF_FROM_COMPOSITE(s) do { \
	(s).sharpness += RF_SHARPNESS; (s).resolution += RF_RESOLUTION; \
	(s).artifacts += RF_ARTIFACTS; (s).fringing += RF_FRINGING; (s).bleed += RF_BLEED; \
} while (0)

void rg_ntsc_setups(int signal, md_ntsc_setup_t *md, sms_ntsc_setup_t *sms, snes_ntsc_setup_t *snes)
{
	static const md_ntsc_setup_t *mds[]     = { &md_ntsc_composite, &md_ntsc_svideo, &md_ntsc_rgb, &md_ntsc_monochrome };
	static const sms_ntsc_setup_t *smss[]   = { &sms_ntsc_composite, &sms_ntsc_svideo, &sms_ntsc_rgb, &sms_ntsc_monochrome };
	static const snes_ntsc_setup_t *sness[] = { &snes_ntsc_composite, &snes_ntsc_svideo, &snes_ntsc_rgb, &snes_ntsc_monochrome };
	const int base = signal == SIG_RF ? 0 : signal;

	*md = *mds[base];
	*sms = *smss[base];
	*snes = *sness[base];
	if (signal == SIG_RF) {
		RF_FROM_COMPOSITE(*md);
		RF_FROM_COMPOSITE(*sms);
		RF_FROM_COMPOSITE(*snes);
		snes->merge_fields = 0;
	}
}

static bool make_tables(void);

bool rg_ntsc_option(const char *key, const char *value)
{
	int i;

	if (!key || strcmp(key, RG_NTSC_KEY)) return false;
	g_signal = -1;
	for (i = 0; value && i < (int)(sizeof SIGNALS / sizeof SIGNALS[0]); i++)
		if (!strcmp(value, SIGNALS[i])) g_signal = i;
	g_ready = false;
	/* The tables are built now, while the game is paused: snes_ntsc's take about
	 * 50 ms, and building them on the next frame stalls the paced loop until
	 * its catch-up overflows the audio. */
	if (g_signal >= 0 && g_family != NONE) make_tables();
	return true;
}

void rg_ntsc_core(const char *name)
{
	g_family = !name ? NONE
	         : !strcmp(name, "PicoDrive") || !strcmp(name, "Genesis Plus GX") ? MEGA
	         : !strncmp(name, "Beetle SuperGrafx", 17) || !strncmp(name, "Beetle PCE", 10) ||
	           !strcmp(name, "armSNES") || !strcmp(name, "Snes9x") ? PCE
	         : !strcmp(name, "PCSX-ReARMed") || !strcmp(name, "armPSX") || !strncmp(name, "Yabanjin", 8) ? WIDE
	         : NONE;
	/* And at load, for a signal sent before the core was known */
	g_ready = false;
	if (g_signal >= 0 && g_family != NONE) make_tables();
}

void rg_ntsc_stop(void)
{
	g_signal = -1;
	g_ready = false;
	g_family = NONE;
}

/* md_ntsc's table in our order. His entry holds the even pixel's run in
 * [0..15] and the odd pixel's in [16..31]. */
static bool make_md(const md_ntsc_setup_t *setup)
{
	md_ntsc_rgb_t *his = malloc((size_t)MD_COLOURS * md_ntsc_entry_size * sizeof *his);
	int c, i;

	if (!g_md) g_md = aligned_alloc(64, (size_t)MD_COLOURS * MD_STRIDE * sizeof *g_md);
	if (!his || !g_md) { free(his); return false; }
	md_ntsc_init_rgb15(his, setup);
	for (c = 0; c < MD_COLOURS; c++) {
		const md_ntsc_rgb_t *k = his + (size_t)c * md_ntsc_entry_size;
		uint32_t *t = g_md + (size_t)c * MD_STRIDE;

		for (i = 0; i < MD_STRIDE; i++) t[i] = (uint32_t)k[i];
	}
	free(his);
	return true;
}

/* snes_ntsc's table in our order. His entry holds, for each burst phase, the
 * three runs end to end. */
static bool make_snes(const snes_ntsc_setup_t *setup)
{
	snes_ntsc_t *his = calloc(1, sizeof *his);
	size_t size = (size_t)SN_COLOURS * SN_BURSTS * SN_STRIDE * sizeof *g_snes;
	int c, b, i;

	if (!g_snes) g_snes = malloc(size);
	if (!his || !g_snes) { free(his); return false; }
	snes_ntsc_init(his, setup);
	memset(g_snes, 0, size);
	for (c = 0; c < SN_COLOURS; c++)
		for (b = 0; b < SN_BURSTS; b++) {
			const snes_ntsc_rgb_t *k = his->table[c] + b * snes_ntsc_burst_size;
			uint32_t *t = g_snes + ((size_t)c * SN_BURSTS + b) * SN_STRIDE;

			for (i = 0; i < SN_RUN; i++) {
				t[SN_A + i] = (uint32_t)k[i];
				t[SN_B + i] = (uint32_t)k[SN_RUN + i];
				t[SN_C + i] = (uint32_t)k[2 * SN_RUN + i];
			}
		}
	free(his);
	return true;
}

static bool make_tables(void)
{
	md_ntsc_setup_t md;
	sms_ntsc_setup_t sms;
	snes_ntsc_setup_t snes;

	rg_ntsc_setups(g_signal, &md, &sms, &snes);

	if (g_family == MEGA) {
		if (!g_sms && !(g_sms = calloc(1, sizeof *g_sms))) return false;
		sms_ntsc_init(g_sms, &sms);
	}
	if (g_family != PCE && !make_md(&md)) return false;
	if (g_family != MEGA && !make_snes(&snes)) return false;
	fprintf(stderr, "diatom: NTSC look %s for %s\n", SIGNALS[g_signal],
	        g_family == MEGA ? "the Mega Drive's filters" : g_family == PCE ? "snes_ntsc"
	        : "the PlayStation's or the Saturn's widths");
	g_ready = true;
	return true;
}

static inline v4 ld(const uint32_t *p)
{
	v4 v;

	memcpy(&v, p, sizeof v);
	return v;
}

/* blargg's clamp (MD_NTSC_CLAMP_, SNES_NTSC_CLAMP_), four sums at once.
 * shift: 1 where the sum is of half as many entries, snes_ntsc's lo-res. */
static inline __attribute__((always_inline)) v4 clamp(v4 io, int shift)
{
	const uint32_t builder = (1u << 21) | (1 << 11) | (1 << 1);
	v4 sub = (io >> (9 - shift)) & (builder * 3 / 2);
	v4 limit = builder * 0x101 - sub;

	io |= limit;
	limit -= sub;
	return io & limit;
}

/* Eight sums clamped and packed as RGB565, as his MD_NTSC_RGB_OUT_ and
 * SNES_NTSC_RGB_OUT_ pack one. The sum has red's five bits from bit 24,
 * green's six from 13 and blue's five from 4 (one lower with shift): the
 * shift by 13 leaves red in its place and green at bit 0. */
static inline __attribute__((always_inline)) h8 pack(v4 lo, v4 hi, int shift)
{
	h8 rg, b;

	lo = clamp(lo, shift);
	hi = clamp(hi, shift);
	rg = __builtin_shufflevector(__builtin_convertvector(lo >> (13 - shift), h4),
	                             __builtin_convertvector(hi >> (13 - shift), h4),
	                             0, 1, 2, 3, 4, 5, 6, 7);
	b = __builtin_shufflevector(__builtin_convertvector(lo >> (4 - shift), h4),
	                            __builtin_convertvector(hi >> (4 - shift), h4),
	                            0, 1, 2, 3, 4, 5, 6, 7);
	return (rg & 0xF800) | ((rg << 5) & 0x07E0) | (b & 0x001F);
}

/* Where each of a row's n pixels has its entries in a table, in bytes, by
 * the tables' index for an RGB565 pixel (md_ntsc_init_rgb15's: 5 bits a
 * channel, red highest; SNES_NTSC_RGB16: 4 bits of red and blue and 5 of
 * green, red highest). Worked out for the whole row first, eight pixels at a time, so
 * that the kernel's loop only loads them. */
#define MD_INDEX(p)   ((((p) >> 1) & 0x7FE0) | ((p) & 0x001F))
#define SNES_INDEX(p) ((((p) >> 1) & 0x000F) | (((p) >> 2) & 0x01F0) | (((p) >> 3) & 0x1E00))
#define OFFSETS(name, INDEX, bytes) \
static void name(uint32_t *off, const uint16_t *in, unsigned n) \
{ \
	unsigned i = 0; \
\
	for (; i + 8 <= n; i += 8) { \
		h8 p; \
		v4 lo, hi; \
\
		memcpy(&p, in + i, sizeof p); \
		p = INDEX(p); \
		lo = __builtin_convertvector(__builtin_shufflevector(p, p, 0, 1, 2, 3), v4) * (bytes); \
		hi = __builtin_convertvector(__builtin_shufflevector(p, p, 4, 5, 6, 7), v4) * (bytes); \
		memcpy(off + i, &lo, sizeof lo); \
		memcpy(off + i + 4, &hi, sizeof hi); \
	} \
	for (; i < n; i++) { \
		unsigned p = in[i]; \
\
		off[i] = INDEX(p) * (bytes); \
	} \
}
OFFSETS(md_offsets, MD_INDEX, MD_STRIDE * sizeof(uint32_t))
OFFSETS(snes_offsets, SNES_INDEX, SN_BURSTS * SN_STRIDE * sizeof(uint32_t))

/* The entries at a pixel's offset, from entry `first` */
static inline const uint32_t *at(const uint32_t *t, uint32_t off, int first)
{
	return (const uint32_t *)((const char *)(t + first) + off);
}

/* One row as md_ntsc_blit draws it: 8 pixels out for 4 in, iw / 4 * 8 in
 * all. Its pixels come in pairs: the even one adds its 16 entries from the
 * pair's first output pixel, the odd one from the third. The row is black
 * (entry 0) before its first pixel and after its last, and blargg's starts
 * one pixel into a group of four: 8 pixels left of the picture, the row's
 * first three among them, add to it and draw nothing themselves. The row's
 * first lines of the table are asked for together at its start, the rest
 * MD_AHEAD pixels before their turn. */
static void md_row(const uint32_t *t, const uint16_t *in, unsigned iw, uint16_t *out)
{
	/* A row no wider than OUT_W has half as many pixels in */
	uint32_t off[OUT_W / 2 + 16 + MD_AHEAD];
	unsigned n = iw / 4 * 4, i;
	/* The unfinished pixels: what the even pixels have added, from the
	 * pair's first output pixel, and the odd ones, from its third */
	v4 a0 = { 0 }, a1 = { 0 }, a2 = { 0 }, b0 = { 0 }, b1 = { 0 }, b2 = { 0 };
	v4 odd = { 0 }, was, lo, hi;
	h8 px;

	memset(off, 0, 5 * sizeof *off);
	md_offsets(off + 5, in, n);
	memset(off + 5 + n, 0, (3 + MD_AHEAD) * sizeof *off);

/* A pair's four pixels out: the even pixels' sum, and the odd ones' from the
 * pair before (its last two) and this one (its first two) */
#define MD_PAIR(done, i) do { \
	const uint32_t *e_ = at(t, off[i], MD_EVEN), *o_ = at(t, off[(i) + 1], MD_ODD); \
	was = odd; \
	odd = b0 + ld(o_); \
	b0 = b1 + ld(o_ + 4); \
	b1 = b2 + ld(o_ + 8); \
	b2 = ld(o_ + 12); \
	done = a0 + ld(e_) + __builtin_shufflevector(was, odd, 2, 3, 4, 5); \
	a0 = a1 + ld(e_ + 4); \
	a1 = a2 + ld(e_ + 8); \
	a2 = ld(e_ + 12); \
} while (0)
#define MD_ASK(i) do { \
	__builtin_prefetch(at(t, off[(i) + MD_AHEAD], MD_EVEN)); \
	__builtin_prefetch(at(t, off[(i) + MD_AHEAD + 1], MD_ODD)); \
} while (0)

	for (i = 0; i < 8 + MD_AHEAD; i += 2) MD_ASK(i - MD_AHEAD);
	for (i = 0; i < 8; i += 2) MD_PAIR(lo, i);
	for (; i < n + 8; i += 4, out += 8) {
		MD_ASK(i);
		MD_ASK(i + 2);
		MD_PAIR(lo, i);
		MD_PAIR(hi, i + 2);
		px = pack(lo, hi, 0);
		memcpy(out, &px, sizeof px);
	}
#undef MD_ASK
#undef MD_PAIR
}

/* The sums left for the next snes_ntsc chunk: lanes 7 and up, moved down to
 * lane 0 */
#define SN_NEXT(v1, v2, v3, v4_) do { \
	a0 = __builtin_shufflevector(v1, v2, 3, 4, 5, 6); \
	a1 = __builtin_shufflevector(v2, v3, 3, 4, 5, 6); \
	a2 = __builtin_shufflevector(v3, v4_, 3, 4, 5, 6); \
} while (0)

/* A chunk's 7 pixels, the sums in lo and hi's first three lanes. Eight are
 * stored where the next chunk overwrites the eighth; the row's last chunk
 * stores its 7 alone. */
#define SN_PUT(out, lo, hi, shift, last) do { \
	h8 px_ = pack(lo, hi, shift); \
	memcpy(out, &px_, (last) ? 7 * sizeof *(out) : sizeof px_); \
} while (0)

/* One row as snes_ntsc_blit draws it: 7 pixels out for 3 in. A chunk's
 * pixels add their runs of 14 from its output pixels 0, 2 and 4. t: the
 * table at the row's burst phase. The row is black before its first pixel
 * and after its last, and its first pixel is the last of a chunk: two
 * chunks left of the picture add to it and draw nothing themselves. */
static void snes_row(const uint32_t *t, const uint16_t *in, unsigned iw, uint16_t *out)
{
	uint32_t off[OUT_W / 2 + 16];  /* 3 pixels in for 7 out */
	unsigned n = (iw - 1) / 3 * 3 + 1, i;
	v4 a0 = { 0 }, a1 = { 0 }, a2 = { 0 }, v0, v1, v2, v3, v4_;

	memset(off, 0, 5 * sizeof *off);
	snes_offsets(off + 5, in, n);
	memset(off + 5 + n, 0, 3 * sizeof *off);

#define SN_CHUNK(i) do { \
	const uint32_t *k0_ = at(t, off[i], SN_A), *k1_ = at(t, off[(i) + 1], SN_B - 2), \
	               *k2_ = at(t, off[(i) + 2], SN_C); \
	v0 = a0 + ld(k0_) + ld(k1_); \
	v1 = a1 + ld(k0_ + 4) + ld(k1_ + 4) + ld(k2_); \
	v2 = a2 + ld(k0_ + 8) + ld(k1_ + 8) + ld(k2_ + 4); \
	v3 = ld(k0_ + 12) + ld(k1_ + 12) + ld(k2_ + 8); \
	v4_ = ld(k2_ + 12); \
	SN_NEXT(v1, v2, v3, v4_); \
} while (0)

	SN_CHUNK(0);
	SN_CHUNK(3);
	for (i = 6; i < n + 5; i += 3, out += 7) {
		SN_CHUNK(i);
		SN_PUT(out, v0, v1, 1, false);
	}
	SN_CHUNK(i);
	SN_PUT(out, v0, v1, 1, true);
#undef SN_CHUNK
}

/* One row as snes_ntsc_blit_hires draws it: 7 pixels out for 6 in, each
 * pixel adding its run from the output pixel of its place in the chunk, the
 * first two from the first run of 14, the next two from the second. The
 * row's first two pixels are the last two of a chunk. */
static void snes_row_hires(const uint32_t *t, const uint16_t *in, unsigned iw, uint16_t *out)
{
	uint32_t off[OUT_W + 32];      /* 6 pixels in for 7 out */
	unsigned n = (iw - 2) / 6 * 6 + 2, i;
	v4 a0 = { 0 }, a1 = { 0 }, a2 = { 0 }, v0, v1, v2, v3, v4_;

	memset(off, 0, 10 * sizeof *off);
	snes_offsets(off + 10, in, n);
	memset(off + 10 + n, 0, 6 * sizeof *off);

#define SN_CHUNK(i) do { \
	const uint32_t *k0_ = at(t, off[i], SN_A), *k1_ = at(t, off[(i) + 1], SN_A - 1), \
	               *k2_ = at(t, off[(i) + 2], SN_B - 2), *k3_ = at(t, off[(i) + 3], SN_B - 3), \
	               *k4_ = at(t, off[(i) + 4], SN_C), *k5_ = at(t, off[(i) + 5], SN_C - 1); \
	v0 = a0 + ld(k0_) + ld(k1_) + ld(k2_) + ld(k3_); \
	v1 = a1 + ld(k0_ + 4) + ld(k1_ + 4) + ld(k2_ + 4) + ld(k3_ + 4) + ld(k4_) + ld(k5_); \
	v2 = a2 + ld(k0_ + 8) + ld(k1_ + 8) + ld(k2_ + 8) + ld(k3_ + 8) + ld(k4_ + 4) + ld(k5_ + 4); \
	v3 = ld(k0_ + 12) + ld(k1_ + 12) + ld(k2_ + 12) + ld(k3_ + 12) + ld(k4_ + 8) + ld(k5_ + 8); \
	v4_ = ld(k3_ + 16) + ld(k4_ + 12) + ld(k5_ + 12); \
	SN_NEXT(v1, v2, v3, v4_); \
} while (0)

	SN_CHUNK(0);
	SN_CHUNK(6);
	for (i = 12; i < n + 10; i += 6, out += 7) {
		SN_CHUNK(i);
		SN_PUT(out, v0, v1, 0, false);
	}
	SN_CHUNK(i);
	SN_PUT(out, v0, v1, 0, true);
#undef SN_CHUNK
}

bool rg_ntsc_frame(void **frame, size_t *cap, const void *data, unsigned *w, unsigned *h,
                   size_t *pitch, bool rgb565)
{
	enum { MD, SMS, SNES, SNES_HIRES } filter;
	const uint16_t *in = data;
	uint16_t *out;
	unsigned ow, y, iw = *w, ih = *h;
	long row = (long)(*pitch / 2);
	size_t need;

	if (g_signal < 0 || g_family == NONE || !rgb565 || ih > OUT_H || iw < 16) return false;
	if (!g_ready && !make_tables()) return false;
	if (g_family == MEGA) {
		/* As Genesis Plus GX: the 320-wide mode (H40) md_ntsc, 256 sms_ntsc;
		 * and sms_ntsc on a Master System's 248 and 240, its side borders
		 * hidden */
		if (iw == 320) filter = MD;
		else if (iw == 256 || iw == 248 || iw == 240) filter = SMS;
		else return false;
	} else if (g_family == WIDE && iw > 288 && iw <= 400) {
		/* PlayStation 320 and 368, Saturn 320 and 352: about the Mega Drive's
		 * H40 clock (6.7 MHz), exact at 320 */
		filter = MD;
	} else {
		/* 512 wide as the SNES's hi-res, as Mesen2 does; the rest as 256.
		 * On the PlayStation and Saturn 256 (5.3 MHz) is the SNES's; their
		 * hi-res modes (512 to 704, mostly interlaced 480 lines) stay
		 * unfiltered: a 704x480 frame costs four times a 320-wide one's,
		 * more than a Saturn frame can spare */
		if (g_family == WIDE && iw > 400) return false;
		filter = iw > 400 ? SNES_HIRES : SNES;
	}
	ow = filter == MD ? MD_NTSC_OUT_WIDTH(iw) : filter == SMS ? SMS_NTSC_OUT_WIDTH(iw)
	   : filter == SNES ? SNES_NTSC_OUT_WIDTH(iw) : SNES_NTSC_OUT_WIDTH(iw / 2);
	if (ow > OUT_W) return false;
	need = (size_t)ow * ih * sizeof *out;
	if (need > *cap) {
		void *p = realloc(*frame, need);

		if (!p) return false;
		*frame = p;
		*cap = need;
	}
	out = *frame;
	if (filter == SNES || filter == SNES_HIRES) g_phase = (g_phase + 1) % 3;
	for (y = 0; y < ih; y++, in += row, out += ow) {
		const uint32_t *t = g_snes + (g_phase + y) % SN_BURSTS * SN_STRIDE;

		if (filter == MD) {
			md_row(g_md, in, iw, out);
			/* A width of 4n + 3 has 8 more pixels than md_ntsc draws */
			if (ow > iw / 4 * 8) memset(out + iw / 4 * 8, 0, (ow - iw / 4 * 8) * sizeof *out);
		} else if (filter == SMS) sms_ntsc_blit(g_sms, in, (int)iw, out);
		else if (filter == SNES) snes_row(t, in, iw, out);
		else snes_row_hires(t, in, iw, out);
	}
	*w = ow;
	*pitch = (size_t)ow * sizeof *out;
	return true;
}
