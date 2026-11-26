/* Frames for the NTSC look's test and benchmark: noise, shaded ramps, and a
 * made-up game screen with what a console draws (a sky in bands, dithered
 * tiles, outlined sprites, one-pixel text). */
#ifndef NTSC_FRAMES_H
#define NTSC_FRAMES_H

#include <stdint.h>

static uint32_t frames_seed = 0x2545F491u;

static inline uint32_t frames_rand(void)
{
	frames_seed ^= frames_seed << 13;
	frames_seed ^= frames_seed >> 17;
	frames_seed ^= frames_seed << 5;
	return frames_seed;
}

/* A console's 15-bit colour as RGB565 */
static inline uint16_t frames_rgb(unsigned r, unsigned g, unsigned b)
{
	r &= 31; g &= 31; b &= 31;
	return (uint16_t)(r << 11 | g << 6 | (g >> 4) << 5 | b);
}

static inline void frames_noise(uint16_t *p, unsigned w, unsigned h, long row)
{
	unsigned x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) p[y * row + x] = (uint16_t)frames_rand();
}

/* One colour, or two in columns or a checkerboard: the patterns that make
 * the most of a composite signal's artifacts. kind: 0 flat, 1 columns,
 * 2 checkerboard, 3 rows. */
static inline void frames_pattern(uint16_t *p, unsigned w, unsigned h, long row, int kind,
                           uint16_t a, uint16_t b)
{
	unsigned x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			p[y * row + x] = kind == 1 ? (x & 1 ? a : b)
			               : kind == 2 ? ((x ^ y) & 1 ? a : b)
			               : kind == 3 ? (y & 1 ? a : b) : a;
}

/* Shaded polygons at their worst: smooth ramps through some 5000 of the
 * 32768 colours, each with its own table entry. */
static inline void frames_shaded(uint16_t *p, unsigned w, unsigned h, long row, unsigned t)
{
	unsigned x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			p[y * row + x] = frames_rgb(x * 31 / (w - 1), y * 31 / (h - 1), (x * 3 + y * 5 + t) / 16);
}

/* The game screen, t frames into a scroll. */
static inline void frames_game(uint16_t *p, unsigned w, unsigned h, long row, unsigned t)
{
	unsigned x, y, i;
	uint32_t s;

	for (y = 0; y < h; y++) {
		uint16_t *l = p + y * row;

		if (y < h * 3 / 5) {
			/* Sky: bands, the edge between two dithered */
			unsigned band = y * 24 / h, mix = (y * 24 % h) * 4 / h;

			for (x = 0; x < w; x++) {
				unsigned v = band + (mix > ((x + y) & 3) ? 1 : 0);
				l[x] = frames_rgb(4 + v / 2, 8 + v, 31 - v / 3);
			}
		} else {
			/* Ground: 16-pixel tiles in three shades, dithered inside */
			for (x = 0; x < w; x++) {
				unsigned tx = (x + t * 2) >> 4, ty = y >> 4;
				unsigned shade = (tx * 7 + ty * 13) % 3;
				unsigned d = ((x + t * 2) ^ y) & 1;
				l[x] = frames_rgb(10 + shade * 4 + d, 18 - shade * 3, 5 + shade + d * 2);
			}
		}
	}
	/* Sprites: outlined, shaded across */
	s = 12345;
	for (i = 0; i < 14; i++) {
		unsigned sw, sh, sx, sy, r, g, b;

		s = s * 1103515245u + 12345u; sw = 16 + (s >> 16) % 33;
		s = s * 1103515245u + 12345u; sh = 16 + (s >> 16) % 33;
		s = s * 1103515245u + 12345u; sx = ((s >> 16) + t * (1 + i % 3)) % w;
		s = s * 1103515245u + 12345u; sy = (s >> 16) % h;
		s = s * 1103515245u + 12345u; r = s >> 16; g = s >> 21; b = s >> 26;
		for (y = sy; y < sy + sh && y < h; y++)
			for (x = sx; x < sx + sw && x < w; x++) {
				int edge = y == sy || y == sy + sh - 1 || x == sx || x == sx + sw - 1;
				unsigned k = (x - sx) * 8 / sw;
				p[y * row + x] = edge ? 0 : frames_rgb(r + k, g + k, b + k);
			}
	}
	/* Text: one-pixel strokes, white on black, in the top lines */
	s = 777 + t / 30;
	for (y = 8; y < 16 && y < h; y++)
		for (x = 8; x + 8 < w; x++) {
			if (!(x & 7)) s = s * 1103515245u + 12345u;
			p[y * row + x] = (s >> (8 + (x & 7) + (y & 3))) & 1 ? 0xFFFF : 0;
		}
}

#endif
