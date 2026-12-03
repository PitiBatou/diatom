/* src/rikugame_lcd.c: the palettes and colour correction on frames as the
 * cores hand them over. The expected colours come from a model of SBS's
 * GLSL (GLSL's column-major mat4, RetroArch's 8-bit framebuffer between
 * passes), which matches the tables in all 65,536 entries of each. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rikugame_lcd.h"

static int g_fails;

#define CHECK(cond, ...) do { if (!(cond)) { g_fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

/* An 8-bit grey in RGB565, as the cores make one */
static uint16_t grey(unsigned v)
{
	return (uint16_t)(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
}

/* A w x h frame of the given colours, repeated, in rows of pitch bytes */
static uint16_t *frame_of(const uint16_t *cols, int n, unsigned w, unsigned h, size_t pitch)
{
	uint16_t *f = calloc(h, pitch);
	unsigned x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			f[y * (pitch / 2) + x] = cols[(y * w + x) % (unsigned)n];
	return f;
}

/* Runs a frame through, and checks each pixel against want (NULL: untouched) */
static void run(const char *what, const uint16_t *in, unsigned w, unsigned h, size_t pitch,
                const uint16_t *cols, const uint16_t *want, int n)
{
	void *out = NULL;
	size_t cap = 0, p = pitch;
	bool changed = rg_lcd_frame(&out, &cap, in, w, h, &p, true);
	unsigned x, y;

	if (!want) {
		CHECK(!changed && p == pitch, "%s: changed a frame it should leave", what);
		free(out);
		return;
	}
	CHECK(changed && p == (size_t)w * 2, "%s: not changed, or pitch %zu", what, p);
	if (!changed) { free(out); return; }
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			int k = (int)((y * w + x) % (unsigned)n);
			uint16_t got = ((uint16_t *)out)[y * w + x];

			CHECK(got == want[k], "%s: pixel %u,%u (%04x) is %04x, wants %04x",
			      what, x, y, cols[k], got, want[k]);
		}
	free(out);
}

int main(void)
{
	/* Gambatte's shades, colorization off: 248, 160, 80, 0 */
	const uint16_t gb[4] = { grey(248), grey(160), grey(80), grey(0) };
	const uint16_t gb_frost[4] = { 0xf6f9, 0x5617, 0x6bb3, 0x10a3 };
	/* Beetle NeoPop's eight: 15 - 2k in each nibble, times 17 */
	const uint16_t ngp[8] = { grey(255), grey(221), grey(187), grey(153),
	                          grey(119), grey(85), grey(51), grey(17) };
	const uint16_t ngp_sunset[8] = { 0xef9d, 0xc658, 0xc54e, 0xc430, 0x6b71, 0x526a, 0x3186, 0x0000 };
	/* 12-bit colours: red, green, blue, white, a brown, black */
	const uint16_t col[6] = { 0xf800, 0x07e0, 0x001f, 0xffff, 0x8d48, 0x0000 };
	const uint16_t ngpc_cc[6] = { 0xa209, 0x6429, 0x1af2, 0xef9d, 0x7b4a, 0x0000 };
	const uint16_t gg_cc[6] = { 0xe30e, 0x8669, 0x03da, 0xf7be, 0x842a, 0x0000 };
	uint16_t *f;

	/* Nothing on: every frame passes */
	rg_lcd_core("Gambatte");
	f = frame_of(gb, 4, 160, 144, 320);
	run("off", f, 160, 144, 320, gb, NULL, 4);

	/* A palette, sent before the core is known (the launcher's order) */
	rg_lcd_stop();
	rg_lcd_option("rikugame_palette", "frost");
	rg_lcd_core("Gambatte");
	run("gb frost", f, 160, 144, 320, gb, gb_frost, 4);
	free(f);
	/* in rows longer than the picture */
	f = frame_of(gb, 4, 160, 144, 512);
	run("gb frost, wide rows", f, 160, 144, 512, gb, gb_frost, 4);
	free(f);
	/* A colour pixel anywhere leaves the frame as it is */
	{
		uint16_t mixed[5] = { gb[0], gb[1], gb[2], gb[3], 0xf800 };

		f = frame_of(mixed, 5, 160, 144, 320);
		run("gb frost, colour frame", f, 160, 144, 320, mixed, NULL, 5);
		free(f);
	}

	/* The Neo Geo Pocket's eight shades, each its own colour */
	rg_lcd_stop();
	rg_lcd_core("Beetle NeoPop");
	rg_lcd_option("rikugame_palette", "sunset");
	f = frame_of(ngp, 8, 160, 152, 320);
	run("ngp sunset", f, 160, 152, 320, ngp, ngp_sunset, 8);
	free(f);
	/* Every palette, as Super-Bit-Shader's "Color Corrected" pictures have it, on
	 * Gambatte's greys and on armGBA's */
	{
		static const struct { const char *name; uint16_t to[4]; } GB[] = {
			{ "frost", { 0xf6f9, 0x5617, 0x6bb3, 0x10a3 } },
			{ "jade", { 0xef7c, 0xc58d, 0x4b8f, 0x4124 } },
			{ "sunset", { 0xef3b, 0xcd0e, 0xa28c, 0x0148 } },
			{ "avocado", { 0xef79, 0x95ac, 0x2b0e, 0x08a2 } },
		};
		static const struct { const char *name; uint16_t to[8]; } NGP[] = {
			{ "frost", { 0xef9d, 0xc658, 0x75b8, 0x9cb6, 0x738e, 0x4a8b, 0x3186, 0x0000 } },
			{ "jade", { 0xef9d, 0xc658, 0xad6e, 0x6d15, 0x836d, 0x4a8b, 0x3186, 0x0000 } },
			{ "sunset", { 0xef9d, 0xc658, 0xc54e, 0xc430, 0x6b71, 0x526a, 0x3186, 0x0000 } },
		};
		const uint16_t arm[4] = { grey(255), grey(165), grey(82), grey(0) };
		unsigned i;

		for (i = 0; i < sizeof NGP / sizeof NGP[0]; i++) {
			rg_lcd_option("rikugame_palette", NGP[i].name);
			f = frame_of(ngp, 8, 160, 152, 320);
			run(NGP[i].name, f, 160, 152, 320, ngp, NGP[i].to, 8);
			free(f);
		}
		for (i = 0; i < 2 * sizeof GB / sizeof GB[0]; i++) {
			const uint16_t *from = i & 1 ? arm : gb;

			rg_lcd_stop();
			rg_lcd_core(i & 1 ? "armGBA" : "Gambatte");
			rg_lcd_option("rikugame_palette", GB[i / 2].name);
			f = frame_of(from, 4, 160, 144, 320);
			run(GB[i / 2].name, f, 160, 144, 320, from, GB[i / 2].to, 4);
			free(f);
		}
		rg_lcd_stop();
		rg_lcd_core("Beetle NeoPop");
	}
	/* Avocado is the Game Boy's alone */
	rg_lcd_option("rikugame_palette", "avocado");
	f = frame_of(ngp, 8, 160, 152, 320);
	run("ngp avocado", f, 160, 152, 320, ngp, NULL, 8);
	free(f);

	/* Colour correction: the Neo Geo Pocket Color's, then the Game Gear's */
	rg_lcd_option("rikugame_palette", "off");
	rg_lcd_option("rikugame_color_correction", "on");
	f = frame_of(col, 6, 160, 152, 320);
	run("ngpc correction", f, 160, 152, 320, col, ngpc_cc, 6);
	/* a palette on as well: a colour frame takes the correction */
	rg_lcd_option("rikugame_palette", "jade");
	run("ngpc correction, palette on", f, 160, 152, 320, col, ngpc_cc, 6);
	free(f);

	rg_lcd_stop();
	rg_lcd_core("Genesis Plus GX");
	rg_lcd_option("rikugame_color_correction", "on");
	f = frame_of(col, 6, 160, 144, 512);
	run("gg correction", f, 160, 144, 512, col, gg_cc, 6);
	CHECK(rg_lcd_lookup(0xffff, false) == 0xf7be, "lookup of white");

	/* Gambatte's palettes, on armGBA's greys: GB - DMG and BGB, each channel to 5 bits as Gambatte has it */
	{
		const uint16_t arg[4] = { grey(255), grey(165), grey(82), grey(0) };
		const uint16_t dmg[4] = { 0x5c20, 0x3380, 0x0284, 0x0201 };
		const uint16_t bgb[4] = { 0xe7f9, 0xaeb2, 0x546e, 0x1147 };
		uint16_t *g4 = frame_of(arg, 4, 160, 144, 320);

		rg_lcd_stop();
		rg_lcd_core("armGBA");
		rg_lcd_option("rikugame_palette", "dmg");
		run("armGBA dmg", g4, 160, 144, 320, arg, dmg, 4);
		rg_lcd_option("rikugame_palette", "bgb");
		run("armGBA bgb", g4, 160, 144, 320, arg, bgb, 4);
		free(g4);
		/* and on Gambatte's */
		rg_lcd_core("Gambatte");
		g4 = frame_of(gb, 4, 160, 144, 320);
		run("gambatte bgb", g4, 160, 144, 320, gb, bgb, 4);
		free(g4);
		/* Gambatte's are the Game Boy's alone */
		rg_lcd_stop();
		rg_lcd_core("Beetle NeoPop");
		rg_lcd_option("rikugame_palette", "dmg");
		g4 = frame_of(ngp, 8, 160, 152, 320);
		run("ngp dmg", g4, 160, 152, 320, ngp, NULL, 8);
		free(g4);
	}

	/* Corrections by screen, whatever the core: the Game Boy Color's and the Advance's */
	{
		const uint16_t gbc_cc[6] = { 0xe30e, 0x8669, 0x03da, 0xf7be, 0xa50e, 0x0000 };
		const uint16_t gba_cc[6] = { 0xe30e, 0x8669, 0x03da, 0xf7be, 0x842a, 0x0000 };
		uint16_t *c6 = frame_of(col, 6, 160, 144, 320);

		rg_lcd_stop();
		rg_lcd_core("mGBA");
		rg_lcd_option("rikugame_color_correction", "gba");
		run("gba correction, mGBA", c6, 160, 144, 320, col, gba_cc, 6);
		rg_lcd_core("armGBA");
		rg_lcd_option("rikugame_color_correction", "gbc");
		run("gbc correction, armGBA", c6, 160, 144, 320, col, gbc_cc, 6);
		/* "on" is the core's own screen: neither of these has one */
		rg_lcd_option("rikugame_color_correction", "on");
		run("on without a screen", c6, 160, 144, 320, col, NULL, 6);
		free(c6);
	}

	/* Blending. Simple: a sprite drawn every other picture is half there in
	 * each, and the first picture and one of another size are as they are */
	{
		const uint16_t white = 0xffff, black = 0x0000, half = 0x8410;
		uint16_t *w = frame_of(&white, 1, 160, 144, 320), *k = frame_of(&black, 1, 160, 144, 320);

		rg_lcd_stop();
		rg_lcd_core("mGBA");
		rg_lcd_option("rikugame_blend", "simple");
		run("simple, first", w, 160, 144, 320, &white, NULL, 1);
		run("simple, off", k, 160, 144, 320, &black, &half, 1);
		run("simple, on", w, 160, 144, 320, &white, &half, 1);
		run("simple, off again", k, 160, 144, 320, &black, &half, 1);
		run("simple, another size", k, 128, 144, 320, &black, NULL, 1);
		rg_lcd_option("rikugame_blend", "off");
		run("blend off", w, 160, 144, 320, &white, NULL, 1);
		/* Smart: a flicker is mixed; a change that stays isn't */
		rg_lcd_option("rikugame_blend", "smart");
		run("smart, first", k, 160, 144, 320, &black, NULL, 1);
		run("smart, a change", w, 160, 144, 320, &white, &white, 1);
		run("smart, kept", w, 160, 144, 320, &white, &white, 1);
		run("smart, a change back", k, 160, 144, 320, &black, &black, 1);
		run("smart, flickering", w, 160, 144, 320, &white, &white, 1);
		run("smart, flicker known", k, 160, 144, 320, &black, &half, 1);
		run("smart, flicker on", w, 160, 144, 320, &white, &half, 1);
		free(w);
		free(k);
	}

	/* The two ghostings against the cores' own formulas in floating point
	 * (mGBA's libretro.c), over random pictures: within one step a channel,
	 * as rounding may fall either side of a half */
	{
		static const char *const modes[] = { "ghost", "ghost_fast" };
		enum { W = 64, H = 32, FRAMES = 40, PX = W * H };
		static uint16_t in[FRAMES][PX];
		static float acc[PX][3];
		const float resp[4] = { 0.333f, 0.333f * 0.333f, 0.333f * 0.333f * 0.333f, 0.333f * 0.333f * 0.333f * 0.333f };
		const int sh[3] = { 11, 5, 0 }, mask[3] = { 31, 63, 31 };
		int m, f, i, c, k;

		srand(1);
		for (f = 0; f < FRAMES; f++) for (i = 0; i < PX; i++) in[f][i] = (uint16_t)rand();
		for (m = 0; m < 2; m++) {
			void *out = NULL;
			size_t cap = 0;
			int off = 0, exact = 0, all = 0;

			rg_lcd_stop();
			rg_lcd_core("mGBA");
			rg_lcd_option("rikugame_blend", modes[m]);
			for (i = 0; i < PX; i++) for (c = 0; c < 3; c++) acc[i][c] = (float)(in[0][i] >> sh[c] & mask[c]);
			for (f = 0; f < FRAMES; f++) {
				size_t pitch = W * 2;
				bool ch = rg_lcd_frame(&out, &cap, in[f], W, H, &pitch, true);
				const uint16_t *got = ch ? out : in[f];

				for (i = 0; i < PX; i++) for (c = 0; c < 3; c++) {
					float v = (float)(in[f][i] >> sh[c] & mask[c]);
					int d;

					if (m == 0) for (k = 0; k < 4; k++) {
						float q = (float)(in[f - 1 - k < 0 ? 0 : f - 1 - k][i] >> sh[c] & mask[c]);

						v += (q - v) * resp[k];
					} else if (f) v = acc[i][c] = (v + acc[i][c]) / 2;
					d = (got[i] >> sh[c] & mask[c]) - (int)(v + 0.5f);
					all++;
					exact += d == 0;
					off += d < -1 || d > 1;
				}
			}
			CHECK(!off && exact > all - all / 100, "%s: %d of %d channels off, %d exact", modes[m], off, all, exact);
			free(out);
		}
	}

	/* armGBA's Game Boy frames are XRGB8888: the same colours as in RGB565,
	 * in their own format, from rows longer than the picture */
	{
		const uint32_t in[4] = { 0xFFFFFFFF, 0xA5A5A5, 0x525252, 0x000000 };
		const uint32_t bgb[4] = { 0xE7FFCE, 0xADD794, 0x528E73, 0x102839 };
		uint32_t *f = malloc(200 * 144 * 4);
		void *out = NULL;
		size_t cap = 0, pitch = 200 * 4;
		const uint32_t *o;
		unsigned k, bad = 0;

		for (k = 0; k < 200 * 144; k++) f[k] = k % 200 < 160 ? in[k % 4] : 0xFF00FF;
		rg_lcd_stop();
		rg_lcd_core("armGBA");
		CHECK(!rg_lcd_frame(&out, &cap, f, 160, 144, &pitch, false) && pitch == 800, "32-bit: no look, left alone");
		rg_lcd_option("rikugame_palette", "bgb");
		CHECK(rg_lcd_frame(&out, &cap, f, 160, 144, &pitch, false) && pitch == 640, "32-bit: the palette drawn");
		o = out;
		for (k = 0; o && k < 160 * 144; k++) bad += o[k] != bgb[k % 160 % 4];
		CHECK(o && !bad, "32-bit BGB: %u pixels differ, the first four %06x %06x %06x %06x", bad,
		      o ? o[0] : 0, o ? o[1] : 0, o ? o[2] : 0, o ? o[3] : 0);
		free(out);
		free(f);
	}

	/* The end of a game turns everything off, for the next one */
	rg_lcd_stop();
	rg_lcd_core("Genesis Plus GX");
	run("after stop", f, 160, 144, 512, col, NULL, 6);
	/* and a core without a family takes nothing */
	rg_lcd_core("PicoDrive");
	rg_lcd_option("rikugame_color_correction", "on");
	run("other core", f, 160, 144, 512, col, NULL, 6);
	free(f);

	/* Other keys are not ours */
	CHECK(!rg_lcd_option("rikugame_ntsc", "composite"), "took another key");

	printf("lcd: %s\n", g_fails ? "FAILED" : "all passed");
	return g_fails ? 1 : 0;
}
