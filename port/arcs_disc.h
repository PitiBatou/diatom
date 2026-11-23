/* The ARC-S's disc mark: a small disc (or, on the Famicom Disk System, a
 * yellow disk card) in the bottom-right corner while a core's drive light is
 * on, and a moment after, so a player waiting on a load knows the game is
 * reading and hasn't stopped. The disc turns: two bands of light sweep round
 * it, as on a spinning CD. Each frame's picture is drawn here,
 * smooth, into RGBA memory; port/arcs.c shows it, test/disc_test.c draws a
 * turn of it into a picture. */
#ifndef ARCS_DISC_H
#define ARCS_DISC_H

#include <math.h>
#include <stdint.h>
#include <string.h>

enum { DISC_NONE, DISC_CD, DISC_FLOPPY };

#define DISC_SIZE     24        /* the picture's side on the 640x480 surface */
#define DISC_HOLD_US  400000    /* shown this long after the light goes out */
#define DISC_TURN_US  1400000   /* one turn of the light bands */
#define DISC_SS       4         /* samples a pixel, each way */

typedef struct { float r, g, b, a; } disc_rgba;

/* One sample of the disc at (x, y) from its middle, its light at angle t */
static disc_rgba disc_cd_at(float x, float y, float t)
{
	const float R = DISC_SIZE / 2.0f - 1.5f;   /* the disc's edge */
	float d = sqrtf(x * x + y * y), a, band, k, shade;

	if (d > R + 1.2f) return (disc_rgba){ 0, 0, 0, 0 };
	if (d > R || (d >= 2.4f && d < 3.4f))      /* the outline, and round the hole */
		return (disc_rgba){ 0.09f, 0.09f, 0.12f, 0.9f };
	if (d < 2.4f) return (disc_rgba){ 0, 0, 0, 0 };   /* the hole */
	if (d < 5.0f)                                    /* the clear hub */
		return (disc_rgba){ 0.62f, 0.64f, 0.70f, 1 };
	/* The recorded face: silver with a faint rainbow round it, and two bands
	 * of light facing each other, turning with t */
	a = atan2f(y, x);
	band = cosf(2.0f * (a - t));
	band = band > 0 ? powf(band, 6.0f) : 0;
	k = 0.06f;
	shade = 0.80f + 0.06f * (d / R);
	return (disc_rgba){
		fminf(1, shade + k * cosf(a * 2 + 0.0f) + 0.30f * band),
		fminf(1, shade + k * cosf(a * 2 + 2.1f) + 0.30f * band),
		fminf(1, shade + 0.04f + k * cosf(a * 2 + 4.2f) + 0.30f * band),
		1 };
}

/* One sample of the Famicom Disk System's card: yellow, taller than wide,
 * its top right corner cut, the media's window in its lower half */
static disc_rgba disc_floppy_at(float x, float y)
{
	const float w = 8.0f, h = 10.5f;   /* half sizes */
	float cut = (x - (w - 3.5f)) - (y + h);   /* the corner's diagonal */

	if (x < -w - 1 || x > w + 1 || y < -h - 1 || y > h + 1 || cut > 1.2f)
		return (disc_rgba){ 0, 0, 0, 0 };
	if (x < -w || x > w || y < -h || y > h || cut > 0)
		return (disc_rgba){ 0.09f, 0.09f, 0.12f, 0.9f };
	if (x > -w / 2 && x < w / 2 && y > 1.5f && y < h - 2.0f)
		return (disc_rgba){ 0.29f, 0.29f, 0.32f, 1 };
	return (disc_rgba){ 0.95f, 0.76f, 0.19f, 1 };
}

/* The mark's picture, DISC_SIZE square, R G B A straight alpha; t the light's
 * angle (the CD's) */
static void disc_draw(uint8_t *px, int kind, float t)
{
	int x, y, i, j;

	memset(px, 0, DISC_SIZE * DISC_SIZE * 4);
	for (y = 0; y < DISC_SIZE; y++)
		for (x = 0; x < DISC_SIZE; x++) {
			float r = 0, g = 0, b = 0, a = 0;
			uint8_t *p = px + (y * DISC_SIZE + x) * 4;

			for (j = 0; j < DISC_SS; j++)
				for (i = 0; i < DISC_SS; i++) {
					float sx = x + (i + 0.5f) / DISC_SS - DISC_SIZE / 2.0f;
					float sy = y + (j + 0.5f) / DISC_SS - DISC_SIZE / 2.0f;
					disc_rgba s = kind == DISC_CD ? disc_cd_at(sx, sy, t)
					                              : disc_floppy_at(sx, sy);

					r += s.r * s.a;
					g += s.g * s.a;
					b += s.b * s.a;
					a += s.a;
				}
			if (a <= 0) continue;
			p[0] = (uint8_t)(r / a * 255 + 0.5f);
			p[1] = (uint8_t)(g / a * 255 + 0.5f);
			p[2] = (uint8_t)(b / a * 255 + 0.5f);
			p[3] = (uint8_t)(a / (DISC_SS * DISC_SS) * 255 + 0.5f);
		}
}

/* The light's angle at a moment, for a turn every DISC_TURN_US */
static float disc_angle(uint64_t now_us)
{
	return (float)((now_us % DISC_TURN_US) * (2.0 * M_PI / DISC_TURN_US));
}

#endif
