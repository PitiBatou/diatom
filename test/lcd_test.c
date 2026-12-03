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
	const uint16_t gb_frost[4] = { 0xedd3, 0x06ba, 0x84bb, 0x2147 };
	/* Beetle NeoPop's eight: 15 - 2k in each nibble, times 17 */
	const uint16_t ngp[8] = { grey(255), grey(221), grey(187), grey(153),
	                          grey(119), grey(85), grey(51), grey(17) };
	const uint16_t ngp_sunset[8] = { 0xe73c, 0xadb5, 0xcce7, 0xeb4d, 0x6b74, 0x524b, 0x3186, 0x0000 };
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
