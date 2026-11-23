/* The ARC-S's disc mark: a small disc (or, on the Famicom Disk System, a
 * yellow disk card) in the bottom-right corner while a core's drive light is
 * on, and a moment after, so a player waiting on a load knows the game is
 * reading and hasn't stopped. The disc turns: two bands of light sweep round
 * it, as on a spinning CD. The card carries the side in the drive on its
 * label, A or B, with the disk's number from the second disk on. Each frame's picture is drawn here,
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

/* Whether (x, y) is inside a rectangle of half sizes w, h with corners
 * rounded by r, grown by g */
static int disc_in_round(float x, float y, float w, float h, float r, float g)
{
	float dx = fabsf(x) - (w - r), dy = fabsf(y) - (h - r);

	w += g; h += g; r += g;
	if (fabsf(x) > w || fabsf(y) > h) return 0;
	if (dx <= 0 || dy <= 0) return 1;
	return dx * dx + dy * dy <= r * r;
}

/* One sample of the Famicom Disk System's card: yellow plastic, taller than
 * wide, its corners rounded and its top right one cut; a cream label across
 * its top for the side, and the disk's dark window below */
static disc_rgba disc_floppy_at(float x, float y)
{
	const float w = 8.0f, h = 10.5f;               /* half sizes */
	float cut = (x - (w - 3.0f)) - (y + h);        /* the corner's diagonal */

	if (!disc_in_round(x, y, w, h, 1.6f, 1.1f) || cut > 1.1f)
		return (disc_rgba){ 0, 0, 0, 0 };
	if (!disc_in_round(x, y, w, h, 1.6f, 0) || cut > 0)
		return (disc_rgba){ 0.09f, 0.09f, 0.12f, 0.9f };
	if (disc_in_round(x, y + 4.5f, 5.6f, 4.2f, 1.0f, 0))      /* the label */
		return (disc_rgba){ 0.98f, 0.95f, 0.84f, 1 };
	if (disc_in_round(x, y - 6.0f, 3.6f, 2.3f, 1.4f, 0))      /* the window */
		return (disc_rgba){ 0.22f, 0.17f, 0.13f, 1 };
	return (disc_rgba){ 0.97f, 0.78f, 0.16f, 1 };
}

/* The label's letters, 5x7, a set bit a dot, the leftmost column highest */
static const struct { char c; uint8_t rows[7]; } disc_glyphs[] = {
	{ 'A', { 0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11 } },
	{ 'B', { 0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e } },
	{ '1', { 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e } },
	{ '2', { 0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f } },
	{ '3', { 0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e } },
	{ '4', { 0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02 } },
};

/* Text in dark ink at (x, y), its top left, on the picture */
static void disc_ink(uint8_t *px, int x, int y, const char *s)
{
	size_t g;
	int r, c;

	for (; *s; s++, x += 6)
		for (g = 0; g < sizeof disc_glyphs / sizeof disc_glyphs[0]; g++) {
			if (disc_glyphs[g].c != *s) continue;
			for (r = 0; r < 7; r++)
				for (c = 0; c < 5; c++)
					if ((disc_glyphs[g].rows[r] >> (4 - c)) & 1 &&
					    x + c >= 0 && x + c < DISC_SIZE && y + r >= 0 && y + r < DISC_SIZE) {
						uint8_t *p = px + ((y + r) * DISC_SIZE + x + c) * 4;

						p[0] = 0x2a; p[1] = 0x26; p[2] = 0x30; p[3] = 0xff;
					}
		}
}

/* The mark's picture, DISC_SIZE square, R G B A straight alpha; t the light's
 * angle (the CD's), side the card's (0 none, then 1A, 1B, 2A...) */
static void disc_draw(uint8_t *px, int kind, float t, int side)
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
	/* The side on the card's label, centred; the disk's number before it
	 * from the second disk on */
	if (kind == DISC_FLOPPY && side > 0 && side <= 8) {
		char t2[3];
		int disk = (side - 1) / 2 + 1;

		if (disk > 1) { t2[0] = (char)('0' + disk); t2[1] = (side - 1) % 2 ? 'B' : 'A'; t2[2] = 0; }
		else          { t2[0] = (side - 1) % 2 ? 'B' : 'A'; t2[1] = 0; }
		disc_ink(px, DISC_SIZE / 2 - (int)(strlen(t2) * 6 - 1) / 2, DISC_SIZE / 2 - 8, t2);
	}
}

/* The light's angle at a moment, for a turn every DISC_TURN_US */
static float disc_angle(uint64_t now_us)
{
	return (float)((now_us % DISC_TURN_US) * (2.0 * M_PI / DISC_TURN_US));
}

#endif
