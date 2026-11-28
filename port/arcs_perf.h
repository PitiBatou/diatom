/* The ARC-S's performance overlay: what is drawn and how, apart from the
 * device. Levels as the Steam Deck's: FPS alone in a corner; FPS with a
 * frame-time graph; or the full panel down the left side (frame times, CPU,
 * GPU, memory, battery, sound and the overlay's own cost). Text is in the
 * face the port loads (perf_font_load), or without one a 5x7 font of our
 * own drawn twice its size, so it reads on the 640x480 panel.
 * Everything here draws into RGBA memory; port/arcs.c samples the device,
 * uploads the pictures and draws them over the game. test/perf_test.c
 * renders each level from made-up samples. */
#ifndef ARCS_PERF_H
#define ARCS_PERF_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PERF_OFF, PERF_FPS, PERF_GRAPH, PERF_FULL, PERF_LEVELS };

/* ---------- the font --------------------------------------------------------- */

#define PERF_GLYPH_W 5
#define PERF_GLYPH_H 7
#define PERF_SCALE   2
#define PERF_ADV     ((PERF_GLYPH_W + 1) * PERF_SCALE)   /* 12: a glyph and its gap */
#define PERF_LINE    ((PERF_GLYPH_H + 2) * PERF_SCALE)   /* 18 */
#define PERF_DEGREE  '`'                                 /* drawn as a degree sign */

/* Each glyph as seven rows of five, # set */
static const struct { char c; const char *rows[PERF_GLYPH_H]; } perf_glyphs[] = {
	{ ' ', { ".....", ".....", ".....", ".....", ".....", ".....", "....." } },
	{ '!', { "..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.." } },
	{ '"', { ".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....." } },
	{ '#', { ".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#." } },
	{ '$', { "..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.." } },
	{ '%', { "##...", "##..#", "...#.", "..#..", ".#...", "#..##", "...##" } },
	{ '&', { ".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#" } },
	{ '\'',{ "..#..", "..#..", ".....", ".....", ".....", ".....", "....." } },
	{ '(', { "...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#." } },
	{ ')', { ".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..." } },
	{ '*', { ".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....." } },
	{ '+', { ".....", "..#..", "..#..", "#####", "..#..", "..#..", "....." } },
	{ ',', { ".....", ".....", ".....", ".....", ".##..", "..#..", ".#..." } },
	{ '-', { ".....", ".....", ".....", "#####", ".....", ".....", "....." } },
	{ '.', { ".....", ".....", ".....", ".....", ".....", ".##..", ".##.." } },
	{ '/', { ".....", "....#", "...#.", "..#..", ".#...", "#....", "....." } },
	{ '0', { ".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###." } },
	{ '1', { "..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###." } },
	{ '2', { ".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####" } },
	{ '3', { "#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###." } },
	{ '4', { "...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#." } },
	{ '5', { "#####", "#....", "####.", "....#", "....#", "#...#", ".###." } },
	{ '6', { "..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###." } },
	{ '7', { "#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..." } },
	{ '8', { ".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###." } },
	{ '9', { ".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.." } },
	{ ':', { ".....", ".##..", ".##..", ".....", ".##..", ".##..", "....." } },
	{ ';', { ".....", ".##..", ".##..", ".....", ".##..", "..#..", ".#..." } },
	{ '<', { "...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#." } },
	{ '=', { ".....", ".....", "#####", ".....", "#####", ".....", "....." } },
	{ '>', { ".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..." } },
	{ '?', { ".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.." } },
	{ '@', { ".###.", "#...#", "....#", ".##.#", "#.#.#", "#.#.#", ".###." } },
	{ 'A', { ".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" } },
	{ 'B', { "####.", "#...#", "#...#", "####.", "#...#", "#...#", "####." } },
	{ 'C', { ".###.", "#...#", "#....", "#....", "#....", "#...#", ".###." } },
	{ 'D', { "###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.." } },
	{ 'E', { "#####", "#....", "#....", "####.", "#....", "#....", "#####" } },
	{ 'F', { "#####", "#....", "#....", "####.", "#....", "#....", "#...." } },
	{ 'G', { ".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####" } },
	{ 'H', { "#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" } },
	{ 'I', { ".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###." } },
	{ 'J', { "..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.." } },
	{ 'K', { "#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#" } },
	{ 'L', { "#....", "#....", "#....", "#....", "#....", "#....", "#####" } },
	{ 'M', { "#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#" } },
	{ 'N', { "#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#" } },
	{ 'O', { ".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###." } },
	{ 'P', { "####.", "#...#", "#...#", "####.", "#....", "#....", "#...." } },
	{ 'Q', { ".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#" } },
	{ 'R', { "####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#" } },
	{ 'S', { ".####", "#....", "#....", ".###.", "....#", "....#", "####." } },
	{ 'T', { "#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.." } },
	{ 'U', { "#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###." } },
	{ 'V', { "#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.." } },
	{ 'W', { "#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#." } },
	{ 'X', { "#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#" } },
	{ 'Y', { "#...#", "#...#", "#...#", ".#.#.", "..#..", "..#..", "..#.." } },
	{ 'Z', { "#####", "....#", "...#.", "..#..", ".#...", "#....", "#####" } },
	{ '[', { ".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###." } },
	{ '\\',{ ".....", "#....", ".#...", "..#..", "...#.", "....#", "....." } },
	{ ']', { ".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###." } },
	{ '^', { "..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....." } },
	{ '_', { ".....", ".....", ".....", ".....", ".....", ".....", "#####" } },
	{ '`', { ".##..", "#..#.", "#..#.", ".##..", ".....", ".....", "....." } },
	{ 'a', { ".....", ".....", ".###.", "....#", ".####", "#...#", ".####" } },
	{ 'b', { "#....", "#....", "#.##.", "##..#", "#...#", "#...#", "####." } },
	{ 'c', { ".....", ".....", ".###.", "#....", "#....", "#...#", ".###." } },
	{ 'd', { "....#", "....#", ".##.#", "#..##", "#...#", "#...#", ".####" } },
	{ 'e', { ".....", ".....", ".###.", "#...#", "#####", "#....", ".###." } },
	{ 'f', { "..##.", ".#..#", ".#...", "###..", ".#...", ".#...", ".#..." } },
	{ 'g', { ".....", ".####", "#...#", "#...#", ".####", "....#", ".###." } },
	{ 'h', { "#....", "#....", "#.##.", "##..#", "#...#", "#...#", "#...#" } },
	{ 'i', { "..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###." } },
	{ 'j', { "...#.", ".....", "..##.", "...#.", "...#.", "#..#.", ".##.." } },
	{ 'k', { "#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#." } },
	{ 'l', { ".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###." } },
	{ 'm', { ".....", ".....", "##.#.", "#.#.#", "#.#.#", "#...#", "#...#" } },
	{ 'n', { ".....", ".....", "#.##.", "##..#", "#...#", "#...#", "#...#" } },
	{ 'o', { ".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###." } },
	{ 'p', { ".....", ".....", "####.", "#...#", "####.", "#....", "#...." } },
	{ 'q', { ".....", ".....", ".##.#", "#..##", ".####", "....#", "....#" } },
	{ 'r', { ".....", ".....", "#.##.", "##..#", "#....", "#....", "#...." } },
	{ 's', { ".....", ".....", ".###.", "#....", ".###.", "....#", "####." } },
	{ 't', { ".#...", ".#...", "###..", ".#...", ".#...", ".#..#", "..##." } },
	{ 'u', { ".....", ".....", "#...#", "#...#", "#...#", "#..##", ".##.#" } },
	{ 'v', { ".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.." } },
	{ 'w', { ".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#." } },
	{ 'x', { ".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#" } },
	{ 'y', { ".....", ".....", "#...#", "#...#", ".####", "....#", ".###." } },
	{ 'z', { ".....", ".....", "#####", "...#.", "..#..", ".#...", "#####" } },
	{ '{', { "...#.", "..#..", "..#..", ".#...", "..#..", "..#..", "...#." } },
	{ '|', { "..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.." } },
	{ '}', { ".#...", "..#..", "..#..", "...#.", "..#..", "..#..", ".#..." } },
	{ '~', { ".....", ".....", ".#...", "#.#.#", "...#.", ".....", "....." } },
};

/* Row bits, the leftmost column the highest; a character with no glyph
 * draws as a box */
static uint8_t perf_font[128][PERF_GLYPH_H];
static bool    perf_font_have[128];

static void perf_font_init(void)
{
	size_t g;
	int r, c;

	if (perf_font_have[' ']) return;
	for (g = 0; g < sizeof perf_glyphs / sizeof perf_glyphs[0]; g++) {
		unsigned char ch = (unsigned char)perf_glyphs[g].c;

		for (r = 0; r < PERF_GLYPH_H; r++) {
			uint8_t bits = 0;

			for (c = 0; c < PERF_GLYPH_W; c++)
				if (perf_glyphs[g].rows[r][c] == '#') bits |= (uint8_t)(1u << (PERF_GLYPH_W - 1 - c));
			perf_font[ch][r] = bits;
		}
		perf_font_have[ch] = true;
	}
}

/* ---------- drawing into RGBA memory ---------------------------------------- */

typedef struct {
	int      w, h;
	uint8_t *px;     /* w * h * 4, R G B A */
} perf_canvas;

/* Colors as 0xRRGGBBAA */
#define PERF_BG       0x000000B4u
#define PERF_WHITE    0xF2F2F2FFu
#define PERF_DIM      0x9A9AA2FFu
#define PERF_GOOD     0x7CE07CFFu
#define PERF_WARN     0xFFD24AFFu
#define PERF_BAD      0xFF5A5AFFu
#define PERF_C_FRAME  0x5ED1E8FFu   /* frame times */
#define PERF_C_CPU    0x5AA8FFFFu
#define PERF_C_GPU    0x7CE07CFFu
#define PERF_C_MEM    0xC890FFFFu
#define PERF_C_BAT    0xFFD24AFFu
#define PERF_C_SND    0xFF9F4AFFu

static bool perf_canvas_size(perf_canvas *c, int w, int h)
{
	if (c->px && c->w == w && c->h == h) return true;
	free(c->px);
	c->px = calloc((size_t)w * (size_t)h, 4);
	c->w = c->px ? w : 0;
	c->h = c->px ? h : 0;
	return c->px != NULL;
}

static void perf_fill(perf_canvas *c, int x, int y, int w, int h, uint32_t rgba)
{
	int i, j;

	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > c->w) w = c->w - x;
	if (y + h > c->h) h = c->h - y;
	for (j = 0; j < h; j++) {
		uint8_t *p = c->px + ((size_t)(y + j) * (size_t)c->w + (size_t)x) * 4;

		for (i = 0; i < w; i++, p += 4) {
			p[0] = (uint8_t)(rgba >> 24);
			p[1] = (uint8_t)(rgba >> 16);
			p[2] = (uint8_t)(rgba >> 8);
			p[3] = (uint8_t)rgba;
		}
	}
}

/* A smooth face, when the port has loaded one (perf_font_load): each
 * printable character's coverage, its advance, and the line's height; digits
 * are drawn in cells as wide as the widest, so a changing number holds still.
 * Without one, the 5x7 font at twice its size. */
typedef struct { uint8_t *alpha; int w, h, adv, yoff; } perf_glyph;
typedef struct { perf_glyph g[128]; int height, digit_adv; bool ok; } perf_face;

static perf_face perf_ttf;

static int perf_adv(unsigned char ch)
{
	if (!perf_ttf.ok) return PERF_ADV;
	if (ch >= '0' && ch <= '9') return perf_ttf.digit_adv;
	return ch < 128 ? perf_ttf.g[ch].adv : perf_ttf.g['?'].adv;
}

/* The height of a line of text, and the distance from one line to the next */
static int perf_text_h(void) { return perf_ttf.ok ? perf_ttf.height : PERF_GLYPH_H * PERF_SCALE; }
static int perf_line_h(void) { return perf_ttf.ok ? perf_ttf.height + 2 : PERF_LINE; }

/* One pixel of color laid over the canvas at coverage cov (0 to 255) */
static void perf_blend(perf_canvas *c, int x, int y, uint32_t rgba, unsigned cov)
{
	unsigned a = (rgba & 0xff) * cov / 255, k;
	uint8_t *p;

	if (!a || x < 0 || y < 0 || x >= c->w || y >= c->h) return;
	p = c->px + ((size_t)y * (size_t)c->w + (size_t)x) * 4;
	for (k = 0; k < 3; k++)
		p[k] = (uint8_t)((((rgba >> (24 - 8 * k)) & 0xff) * a + p[k] * (255 - a)) / 255);
	p[3] = (uint8_t)(a + p[3] * (255 - a) / 255);
}

/* Text at (x, y), its top-left; returns where the next character would go */
static int perf_text(perf_canvas *c, int x, int y, const char *s, uint32_t rgba)
{
	perf_font_init();
	for (; *s; s++) {
		unsigned char ch = (unsigned char)*s;
		int r, b;

		if (perf_ttf.ok) {
			const perf_glyph *g = &perf_ttf.g[ch < 128 && perf_ttf.g[ch].alpha ? ch : '?'];
			int dx = ch >= '0' && ch <= '9' ? (perf_ttf.digit_adv - g->adv) / 2 : 0;

			for (r = 0; r < g->h; r++)
				for (b = 0; b < g->w; b++)
					perf_blend(c, x + dx + b, y + g->yoff + r, rgba, g->alpha[r * g->w + b]);
			x += perf_adv(ch);
			continue;
		}
		if (ch >= 128 || !perf_font_have[ch])
			perf_fill(c, x, y, PERF_GLYPH_W * PERF_SCALE, PERF_GLYPH_H * PERF_SCALE, rgba);
		else
			for (r = 0; r < PERF_GLYPH_H; r++)
				for (b = 0; b < PERF_GLYPH_W; b++)
					if (perf_font[ch][r] & (1u << (PERF_GLYPH_W - 1 - b)))
						perf_fill(c, x + b * PERF_SCALE, y + r * PERF_SCALE,
						          PERF_SCALE, PERF_SCALE, rgba);
		x += PERF_ADV;
	}
	return x;
}

static int perf_text_w(const char *s)
{
	int w = 0;

	for (; *s; s++) w += perf_adv((unsigned char)*s);
	return w;
}

#ifdef PERF_TTF
#include <SDL_ttf.h>

/* The face at pt pixels, from a TrueType file; false leaves the 5x7 font.
 * '`' is drawn as the degree sign. A glyph that reaches above the face's
 * ascent (Josefin Sans' pointed M) comes in a taller picture with its
 * baseline lower by as much: it is drawn that much higher, on the line. */
static bool perf_font_load(const char *path, int pt)
{
	const SDL_Color white = { 255, 255, 255, 255 };
	TTF_Font *f;
	int ch, d, asc;

	if (!TTF_WasInit() && TTF_Init() != 0) return false;
	if (!(f = TTF_OpenFont(path, pt))) return false;
	TTF_SetFontHinting(f, TTF_HINTING_LIGHT);
	perf_ttf.height = TTF_FontHeight(f);
	asc = TTF_FontAscent(f);
	for (ch = 32; ch < 127; ch++) {
		Uint16 u = ch == PERF_DEGREE ? 0xB0 : (Uint16)ch;
		int minx, maxx, miny, maxy, adv, x, y;
		SDL_Surface *s, *a;
		perf_glyph *g = &perf_ttf.g[ch];

		if (TTF_GlyphMetrics(f, u, &minx, &maxx, &miny, &maxy, &adv) != 0) continue;
		if (!(s = TTF_RenderGlyph_Blended(f, u, white))) continue;
		a = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ARGB8888, 0);
		SDL_FreeSurface(s);
		if (!a) continue;
		g->alpha = malloc((size_t)a->w * (size_t)a->h);
		if (g->alpha) {
			for (y = 0; y < a->h; y++)
				for (x = 0; x < a->w; x++)
					g->alpha[y * a->w + x] =
						(uint8_t)(((const Uint32 *)((const uint8_t *)a->pixels + y * a->pitch))[x] >> 24);
			g->w = a->w;
			g->h = a->h;
			g->adv = adv;
			g->yoff = maxy > asc ? asc - maxy : 0;
		}
		SDL_FreeSurface(a);
	}
	TTF_CloseFont(f);
	for (d = '0'; d <= '9'; d++)
		if (perf_ttf.g[d].adv > perf_ttf.digit_adv) perf_ttf.digit_adv = perf_ttf.g[d].adv;
	perf_ttf.ok = perf_ttf.g['?'].alpha && perf_ttf.digit_adv > 0;
	return perf_ttf.ok;
}
#endif

/* ---------- what is shown ----------------------------------------------------- */

/* One reading, every half second. A field below zero is unknown and drawn
 * as "--". */
typedef struct {
	double fps, target_fps;       /* core frames a second, and the game's own */
	int    mode;                  /* 0 play, 1 fast forward, 2 rewind */
	double frame_ms, frame_max_ms;/* time between frames, average and worst */
	double core_ms;               /* in the core, a frame */
	double draw_ms;               /* uploading, drawing and swapping, a frame */
	int    late;                  /* refreshes a frame missed, this half second */
	int    cpu_pct, cpu_core_pct[4], cpu_mhz, cpu_max_mhz, cpu_top_mhz, cpu_c;
	int    gpu_pct, gpu_mhz, gpu_c;
	int    mem_free_mb, mem_diatom_mb, mem_gpu_mb;
	int    bat_pct, bat_ma, bat_mw, bat_min_left;   /* minutes left, -1 unknown */
	bool   charging;
	int    snd_ms, snd_dropped;
	double osd_ms;                /* the overlay's own cost, a frame */
	bool   recording;
} perf_sample;

/* The frame-time graph's place in a level's panel, and the panel's size */
typedef struct { int w, h, gx, gy, gw, gh; } perf_layout;

#define PERF_PAD 6
#define PERF_REC 14   /* room on the first line for the recording mark */

/* The full panel's labels, and its widest line of each kind: the panel is as
 * wide as the longest at its widest values */
static const char *const perf_labels[] = { "EMU", "CPU", "GPU", "RAM", "BAT", "SND", "VSYNC", "OSD" };
static const char *const perf_widest[] = {
	"00.0 DRAW 00.0ms", "100% 1800MHz 95`C", "100% 800MHz 95`C", "1000MB free",
	"100% 12.5W 23h59", "100ms 9999 drop", "99 late", "0.00ms  REC",
};

/* Where the values start: past the widest label and a space */
static int perf_value_x(void)
{
	int w = 0, i;

	for (i = 0; i < (int)(sizeof perf_labels / sizeof perf_labels[0]); i++)
		if (perf_text_w(perf_labels[i]) > w) w = perf_text_w(perf_labels[i]);
	return PERF_PAD + w + perf_text_w(" ");
}

static perf_layout perf_layout_of(int level)
{
	perf_layout l = { 0, 0, 0, 0, 0, 0 };
	int i, w;

	perf_font_init();
	switch (level) {
	case PERF_FPS:
		l.w = PERF_PAD * 2 + perf_text_w("000 FPS") + PERF_REC;
		l.h = PERF_PAD * 2 + perf_text_h();
		break;
	case PERF_GRAPH:
		l.w  = PERF_PAD * 2 + perf_text_w("000 FPS  00.0ms") + PERF_REC;
		l.gx = PERF_PAD;
		l.gy = PERF_PAD + perf_line_h() + 2;
		l.gw = l.w - PERF_PAD * 2;
		l.gh = 36;
		l.h  = l.gy + l.gh + PERF_PAD;
		break;
	case PERF_FULL:
		w = perf_text_w("000 FPS  00.0ms") + PERF_REC;
		for (i = 0; i < (int)(sizeof perf_widest / sizeof perf_widest[0]); i++)
			if (perf_value_x() - PERF_PAD + perf_text_w(perf_widest[i]) > w)
				w = perf_value_x() - PERF_PAD + perf_text_w(perf_widest[i]);
		l.w  = PERF_PAD * 2 + w;
		l.gx = PERF_PAD;
		l.gy = PERF_PAD + perf_line_h() + 2;
		l.gw = l.w - PERF_PAD * 2;
		l.gh = 44;
		/* the graph, then eight lines and the CPU's four bars */
		l.h  = l.gy + l.gh + 6 + perf_line_h() * 7 + 12 + perf_text_h() + PERF_PAD;
		break;
	default:
		break;
	}
	return l;
}

static uint32_t perf_fps_color(const perf_sample *s)
{
	double r;

	if (s->mode != 0 || s->target_fps <= 0 || s->fps < 0) return PERF_WHITE;
	r = s->fps / s->target_fps;
	return r >= 0.97 ? PERF_GOOD : r >= 0.85 ? PERF_WARN : PERF_BAD;
}

/* "60 FPS", and in fast forward or rewind how fast against the game */
static void perf_fps_text(const perf_sample *s, char *out, size_t n)
{
	if (s->fps < 0) { snprintf(out, n, "-- FPS"); return; }
	snprintf(out, n, "%d FPS", (int)(s->fps + 0.5));
}

static void perf_val(char *out, size_t n, int v, const char *unit)
{
	if (v < 0) snprintf(out, n, "--%s", unit);
	else       snprintf(out, n, "%d%s", v, unit);
}

/* A label in its color, and from the values' column the rest in white;
 * returns where the rest ends */
static int perf_line(perf_canvas *c, int y, const char *label, uint32_t color,
                     const char *rest)
{
	perf_text(c, PERF_PAD, y, label, color);
	return perf_text(c, perf_value_x(), y, rest, PERF_WHITE);
}

/* The panel's text and backdrop; the graph's area is left to perf_graph */
static void perf_render(perf_canvas *c, int level, const perf_sample *s)
{
	perf_layout l = perf_layout_of(level);
	const int lh = perf_line_h(), th = perf_text_h();
	char a[32], b[32], d[32], line[112];
	int y, x, i;

	if (level == PERF_OFF || !perf_canvas_size(c, l.w, l.h)) return;
	perf_fill(c, 0, 0, l.w, l.h, PERF_BG);

	/* The first line, every level: FPS, then the frame time */
	perf_fps_text(s, a, sizeof a);
	x = perf_text(c, PERF_PAD, PERF_PAD, a, perf_fps_color(s));
	if (s->recording) perf_fill(c, l.w - PERF_PAD - 8, PERF_PAD + (th - 8) / 2, 8, 8, PERF_BAD);
	if (level == PERF_FPS) return;
	if (s->mode == 1 && s->target_fps > 0 && s->fps > 0)
		snprintf(b, sizeof b, "x%.1f", s->fps / s->target_fps);
	else if (s->mode == 2)
		snprintf(b, sizeof b, "back");
	else if (s->frame_ms >= 0)
		snprintf(b, sizeof b, "%.1fms", s->frame_ms);
	else
		snprintf(b, sizeof b, "--ms");
	perf_text(c, x + perf_text_w("  "), PERF_PAD, b, PERF_C_FRAME);
	if (level == PERF_GRAPH) return;

	y = l.gy + l.gh + 6;
	snprintf(line, sizeof line, "%.1f DRAW %.1fms",
	         s->core_ms < 0 ? 0.0 : s->core_ms, s->draw_ms < 0 ? 0.0 : s->draw_ms);
	perf_line(c, y, "EMU", PERF_C_FRAME, line);

	y += lh;
	perf_val(a, sizeof a, s->cpu_pct, "%");
	perf_val(b, sizeof b, s->cpu_mhz, "MHz");
	perf_val(d, sizeof d, s->cpu_c, "`C");
	perf_text(c, PERF_PAD, y, "CPU", PERF_C_CPU);
	x = perf_text(c, perf_value_x(), y, a, PERF_WHITE) + perf_text_w(" ");
	/* Yellow when cooling holds the clock under its top */
	x = perf_text(c, x, y, b, s->cpu_max_mhz > 0 && s->cpu_top_mhz > 0 &&
	                          s->cpu_max_mhz < s->cpu_top_mhz ? PERF_WARN : PERF_WHITE) + perf_text_w(" ");
	perf_text(c, x, y, d, PERF_WHITE);

	/* The four cores, a bar each */
	y += lh;
	{
		int bw = (l.w - PERF_PAD * 2 - 3 * 6) / 4;

		for (i = 0; i < 4; i++) {
			int bx = PERF_PAD + i * (bw + 6);
			int v = s->cpu_core_pct[i] < 0 ? 0 : s->cpu_core_pct[i] > 100 ? 100 : s->cpu_core_pct[i];

			perf_fill(c, bx, y, bw, 6, 0x3A3A44FFu);
			perf_fill(c, bx, y, bw * v / 100, 6, PERF_C_CPU);
		}
	}

	y += 12;
	perf_val(a, sizeof a, s->gpu_pct, "%");
	perf_val(b, sizeof b, s->gpu_mhz, "MHz");
	perf_val(d, sizeof d, s->gpu_c, "`C");
	snprintf(line, sizeof line, "%s %s %s", a, b, d);
	perf_line(c, y, "GPU", PERF_C_GPU, line);

	y += lh;
	perf_val(a, sizeof a, s->mem_free_mb, "MB free");
	perf_line(c, y, "RAM", PERF_C_MEM, a);

	y += lh;
	perf_val(a, sizeof a, s->bat_pct, "%");
	if (s->bat_mw >= 0) snprintf(b, sizeof b, "%.1fW", s->bat_mw / 1000.0);
	else                snprintf(b, sizeof b, "--W");
	if (s->charging)              snprintf(d, sizeof d, "chg");
	else if (s->bat_min_left >= 0) snprintf(d, sizeof d, "%dh%02d", s->bat_min_left / 60, s->bat_min_left % 60);
	else                           snprintf(d, sizeof d, "--");
	snprintf(line, sizeof line, "%s %s %s", a, b, d);
	perf_line(c, y, "BAT", PERF_C_BAT, line);

	y += lh;
	perf_val(a, sizeof a, s->snd_ms, "ms");
	snprintf(line, sizeof line, "%s %d drop", a, s->snd_dropped < 0 ? 0 : s->snd_dropped);
	perf_line(c, y, "SND", PERF_C_SND, line);

	y += lh;
	snprintf(line, sizeof line, "%d late", s->late < 0 ? 0 : s->late);
	perf_line(c, y, "VSYNC", PERF_DIM, line);

	y += lh;
	snprintf(line, sizeof line, "%.2fms", s->osd_ms < 0 ? 0.0 : s->osd_ms);
	x = perf_line(c, y, "OSD", PERF_DIM, line);
	if (s->recording) perf_text(c, x + perf_text_w("  "), y, "REC", PERF_BAD);
}

/* The frame-time graph: one column a frame, newest on the right, 0 to two
 * frames' time from the bottom; the time in the core green over the frame's
 * whole time, a frame that missed its refresh red, a line at one frame. */
typedef struct { float frame_ms, core_ms; } perf_point;

static void perf_graph(perf_canvas *c, const perf_point *pts, int n, double target_ms)
{
	const int m = n < c->w ? n : c->w;   /* the newest m, right-aligned */
	double full = target_ms > 0 ? target_ms * 2 : 33.4;
	int i, x;

	perf_fill(c, 0, 0, c->w, c->h, 0x14141CD0u);
	for (i = 0; i < m; i++) {
		const perf_point *p = &pts[n - m + i];
		int col = c->w - m + i;
		int fh = (int)(p->frame_ms / full * c->h + 0.5);
		int ch = (int)(p->core_ms / full * c->h + 0.5);
		bool late = target_ms > 0 && p->frame_ms > target_ms * 1.5;

		if (fh > c->h) fh = c->h;
		if (fh < 0) fh = 0;
		if (ch > fh) ch = fh;
		if (ch < 0) ch = 0;
		perf_fill(c, col, c->h - fh, 1, fh, late ? PERF_BAD : 0x5E7C88FFu);
		if (!late) perf_fill(c, col, c->h - ch, 1, ch, PERF_GOOD);
	}
	/* one frame's time, dashed */
	for (x = 0; x < c->w; x += 4)
		perf_fill(c, x, c->h - c->h / 2, 2, 1, 0xFFFFFFD0u);
}

/* ---------- reading the device's text files ---------------------------------- */

/* /proc/stat's "cpu" lines: busy and total jiffies, all CPUs then each */
typedef struct { unsigned long long busy[5], total[5]; } perf_cpu_times;

static int perf_parse_stat(const char *text, perf_cpu_times *t)
{
	const char *p = text;
	int got = 0;

	memset(t, 0, sizeof *t);
	while (p && *p) {
		unsigned long long v[8] = { 0 };
		int k = -1, n;

		if (!strncmp(p, "cpu ", 4)) k = 0;
		else if (!strncmp(p, "cpu", 3) && p[3] >= '0' && p[3] <= '3') k = 1 + (p[3] - '0');
		if (k >= 0) {
			n = sscanf(p + 4 + (k > 0), "%llu %llu %llu %llu %llu %llu %llu %llu",
			           &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
			if (n >= 4) {
				unsigned long long idle = v[3] + v[4], all = 0;
				int i;

				for (i = 0; i < n; i++) all += v[i];
				t->total[k] = all;
				t->busy[k] = all - idle;
				got++;
			}
		}
		p = strchr(p, '\n');
		if (p) p++;
	}
	return got;
}

static int perf_pct(unsigned long long busy0, unsigned long long total0,
                    unsigned long long busy1, unsigned long long total1)
{
	if (total1 <= total0 || busy1 < busy0) return -1;
	return (int)((busy1 - busy0) * 100 / (total1 - total0));
}

/* Panfrost's fdinfo: whether it is Panfrost's, its engines' busy
 * nanoseconds (fragment and vertex-tiler) and its resident memory in KiB */
typedef struct { bool panfrost; unsigned long long frag_ns, vert_ns; long resident_kib; } perf_gpu_info;

static void perf_parse_fdinfo(const char *text, perf_gpu_info *g)
{
	const char *p = text;

	memset(g, 0, sizeof *g);
	g->resident_kib = -1;
	while (p && *p) {
		if (!strncmp(p, "drm-driver:", 11) && strstr(p, "panfrost") &&
		    strstr(p, "panfrost") < (strchr(p, '\n') ? strchr(p, '\n') : p + strlen(p)))
			g->panfrost = true;
		else if (!strncmp(p, "drm-engine-fragment:", 20)) g->frag_ns = strtoull(p + 20, NULL, 10);
		else if (!strncmp(p, "drm-engine-vertex-tiler:", 24)) g->vert_ns = strtoull(p + 24, NULL, 10);
		else if (!strncmp(p, "drm-resident-memory:", 20)) g->resident_kib = strtol(p + 20, NULL, 10);
		p = strchr(p, '\n');
		if (p) p++;
	}
}

#endif
