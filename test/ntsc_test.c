/* The NTSC look's kernels (src/rikugame_ntsc.c) draw what blargg's blitters
 * draw, bit for bit: every family, signal and width, on noise, on every
 * colour at every place in a chunk, on the patterns a composite signal
 * smears most, and on a made-up game screen. Also that a frame the look
 * leaves alone comes back untouched, and that nothing is written past the
 * frame. Offline. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ntsc_ref.h"
#include "ntsc_frames.h"
#include "../src/rikugame_ntsc.h"

enum { MAX_W = 720, MAX_H = 480, PAD = 8, GUARD = 64 };

static const char *const SIGNALS[] = { "composite", "svideo", "rgb", "monochrome", "rf" };
static const char *const CORES[] = { NULL, "PicoDrive", "Beetle SuperGrafx", "Yabanjin" };

static unsigned short *g_in, *g_want;
static int g_family, g_signal;
static long g_frames, g_filtered, g_failed;

/* One frame through both. The input sits at the end of its allocation and
 * the output buffer has exactly the size asked for, so the sanitizer sees a
 * read or a write past either. */
static void compare(const char *what, unsigned w, unsigned h)
{
	long row = (long)w + PAD;
	size_t in_size = ((size_t)row * (h - 1) + w) * 2, cap = 0, pitch = (size_t)row * 2;
	unsigned short *in = malloc(in_size);
	void *got = NULL;
	unsigned ow, gw = w, gh = h, x, y, drawn;
	bool filtered;

	if (!in) abort();
	for (y = 0; y < h; y++) memcpy(in + y * row, g_in + y * (MAX_W + PAD), w * 2);
	ow = ref_frame(g_family, false, in, w, h, row, g_want);
	filtered = rg_ntsc_frame(&got, &cap, in, &gw, &gh, &pitch, true);
	g_frames++;
	if (!ow) {
		if (filtered || got || cap || gw != w || gh != h || pitch != (size_t)row * 2) {
			printf("FAIL %s %s %ux%u %s: changed a frame the reference leaves alone\n",
			       CORES[g_family], SIGNALS[g_signal], w, h, what);
			g_failed++;
		}
		free(in);
		free(got);
		return;
	}
	g_filtered++;
	if (!filtered || gw != ow || gh != h || pitch != (size_t)ow * 2 || cap != (size_t)ow * h * 2) {
		printf("FAIL %s %s %ux%u %s: %s, %ux%u pitch %zu for %ux%u\n", CORES[g_family],
		       SIGNALS[g_signal], w, h, what, filtered ? "filtered" : "left alone", gw, gh,
		       pitch, ow, h);
		g_failed++;
		free(in);
		free(got);
		return;
	}
	/* md_ntsc draws 8 pixels fewer than it counts at a width of 4n + 3 */
	drawn = g_family != REF_PCE && w > 288 && w <= 400 ? w / 4 * 8 : ow;
	for (y = 0; y < h; y++)
		for (x = 0; x < drawn; x++) {
			unsigned a = g_want[y * ow + x], b = ((unsigned short *)got)[y * ow + x];

			if (a == b) continue;
			printf("FAIL %s %s %ux%u %s: pixel %u,%u is %04x, the reference's %04x\n",
			       CORES[g_family], SIGNALS[g_signal], w, h, what, x, y, b, a);
			g_failed++;
			y = h;
			break;
		}
	free(in);
	free(got);
}

static unsigned short *line(unsigned y) { return g_in + y * (MAX_W + PAD); }

static void fill_noise(unsigned w, unsigned h) { frames_noise(g_in, w, h, MAX_W + PAD); }

/* Every colour in turn, from `start`: with a start for each place in a chunk
 * of 3, 4 and 6, every colour meets every table run */
static void fill_sweep(unsigned w, unsigned h, unsigned start)
{
	unsigned x, y, n = start;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) line(y)[x] = (unsigned short)n++;
}

/* The patterns a composite signal smears most, in each pair of the extreme
 * colours: flat, columns, a checkerboard, rows */
static void patterns(unsigned w, unsigned h)
{
	static const unsigned short EXTREMES[] = { 0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0xFFE0, 0x07FF, 0xF81F };
	char what[64];
	unsigned i, j, k;

	for (k = 0; k < 4; k++)
		for (i = 0; i < 8; i++)
			for (j = k ? i + 1 : i; j < (k ? 8u : i + 1); j++) {
				frames_pattern(g_in, w, h, MAX_W + PAD, (int)k, EXTREMES[i], EXTREMES[j]);
				snprintf(what, sizeof what, "pattern %u of %04x and %04x", k, EXTREMES[i], EXTREMES[j]);
				compare(what, w, h);
			}
}

/* The 15-bit table's entries for black, white and the six colours between
 * with every channel off or full are blargg's own for them: the two tables'
 * levels meet there. */
static void corners(void)
{
	static md_ntsc_t his;
	md_ntsc_setup_t md;
	sms_ntsc_setup_t sms;
	snes_ntsc_setup_t snes;
	int c;

	rg_ntsc_setups(g_signal, &md, &sms, &snes);
	md_ntsc_init(&his, &md);
	for (c = 0; c < 8; c++) {
		int his_entry = (c & 4 ? 7 << 6 : 0) | (c & 2 ? 7 << 3 : 0) | (c & 1 ? 7 : 0);    /* blue, green, red */
		int entry = (c & 1 ? 31 << 10 : 0) | (c & 2 ? 31 << 5 : 0) | (c & 4 ? 31 : 0);     /* red, green, blue */

		if (!memcmp(his.table[his_entry], ref_md + entry * md_ntsc_entry_size, sizeof his.table[0])) continue;
		printf("FAIL %s: the 15-bit table's entry %04x is not md_ntsc's %03x\n", SIGNALS[g_signal],
		       entry, his_entry);
		g_failed++;
	}
}

int main(void)
{
	/* The modes the consoles have */
	static const struct { unsigned w, h; } SIZES[] = {
		{ 320, 224 }, { 352, 240 }, { 320, 240 }, { 368, 240 }, { 256, 224 }, { 256, 240 },
		{ 384, 240 }, { 336, 240 }, { 512, 224 }, { 512, 240 }, { 640, 240 }, { 704, 240 },
		{ 704, 480 }, { 640, 480 }, { 512, 448 }, { 320, 480 }, { 368, 480 },
	};
	/* One for each filter, with room for every colour */
	static const struct { unsigned w, h; } SWEEPS[] = { { 320, 224 }, { 368, 240 }, { 256, 260 }, { 704, 96 } };
	char what[64];
	unsigned i, k, w;

	g_in = malloc((size_t)(MAX_W + PAD) * MAX_H * 2);
	g_want = malloc((size_t)REF_W * REF_H * 2);
	if (!g_in || !g_want) abort();
	for (g_signal = 0; g_signal < (int)(sizeof SIGNALS / sizeof SIGNALS[0]); g_signal++) {
		ref_tables(g_signal);
		corners();
		for (g_family = REF_MEGA; g_family <= REF_WIDE; g_family++) {
			rg_ntsc_stop();        /* so that the tables are made once, by the option */
			rg_ntsc_core(CORES[g_family]);
			rg_ntsc_option("rikugame_ntsc", SIGNALS[g_signal]);
			for (i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++) {
				fill_noise(SIZES[i].w, SIZES[i].h);
				compare("noise", SIZES[i].w, SIZES[i].h);
				frames_game(g_in, SIZES[i].w, SIZES[i].h, MAX_W + PAD, i * 37);
				compare("game screen", SIZES[i].w, SIZES[i].h);
				frames_shaded(g_in, SIZES[i].w, SIZES[i].h, MAX_W + PAD, i);
				compare("shaded ramps", SIZES[i].w, SIZES[i].h);
			}
			for (i = 0; i < sizeof SWEEPS / sizeof SWEEPS[0]; i++)
				for (k = 0; k < 12; k++) {
					fill_sweep(SWEEPS[i].w, SWEEPS[i].h, k * 5461 + k);
					snprintf(what, sizeof what, "colour sweep %u", k);
					compare(what, SWEEPS[i].w, SWEEPS[i].h);
				}
			for (i = 0; i < sizeof SWEEPS / sizeof SWEEPS[0]; i++) patterns(SWEEPS[i].w, 6);
			patterns(352, 6);
			patterns(512, 6);
			/* Every width, a few lines of noise: three, for each burst phase */
			for (w = 1; w <= MAX_W; w++) {
				fill_noise(w, 3);
				compare("noise", w, 3);
			}
		}
	}
	/* The other cores by their names, each in its family's filters: the
	 * Master System with its borders hidden, a SNES's hi-res, a
	 * PlayStation's 368; and armNES, which keeps its own filter, none */
	{
		static const struct { const char *name; int family; } NAMED[] = {
			{ "Genesis Plus GX", REF_MEGA }, { "armSNES", REF_PCE }, { "Snes9x", REF_PCE }, { "armPSX", REF_WIDE },
			{ "armNES", REF_NONE },
		};
		static const struct { unsigned w, h; } NAMED_SIZES[] = {
			{ 320, 224 }, { 256, 224 }, { 248, 192 }, { 240, 224 }, { 512, 224 }, { 368, 240 },
		};

		g_signal = 0;
		ref_tables(g_signal);
		for (i = 0; i < sizeof NAMED / sizeof NAMED[0]; i++) {
			g_family = NAMED[i].family;
			rg_ntsc_stop();
			rg_ntsc_core(NAMED[i].name);
			rg_ntsc_option("rikugame_ntsc", SIGNALS[g_signal]);
			for (k = 0; k < sizeof NAMED_SIZES / sizeof NAMED_SIZES[0]; k++) {
				fill_noise(NAMED_SIZES[k].w, NAMED_SIZES[k].h);
				snprintf(what, sizeof what, "noise, %s", NAMED[i].name);
				compare(what, NAMED_SIZES[k].w, NAMED_SIZES[k].h);
			}
		}
	}
	/* Off, and a core without the look: every frame left alone */
	rg_ntsc_option("rikugame_ntsc", "disabled");
	g_family = REF_NONE;
	fill_noise(320, 224);
	compare("noise, look off", 320, 224);
	rg_ntsc_option("rikugame_ntsc", "composite");
	rg_ntsc_core("Gambatte");
	compare("noise, another core", 320, 224);
	rg_ntsc_stop();
	if (g_failed) {
		printf("check-ntsc: %ld of %ld frames differ\n", g_failed, g_frames);
		return 1;
	}
	printf("ok: the NTSC look as blargg's blitters draw it (%ld frames, %ld filtered)\n",
	       g_frames, g_filtered);
	return 0;
}
