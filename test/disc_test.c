/* The disc mark's pictures (port/arcs_disc.h): the disc at six moments of a
 * turn and the Famicom Disk System's card, at their size and five times
 * over, on a light and a dark ground, into a picture. Offline. */
#include <stdio.h>
#include <string.h>

#include "../port/arcs_disc.h"

#define W 1290
#define H 190
#define ZOOM 5

static uint8_t img[H][W][3];
static int fails;

static void expect(const char *what, int ok)
{
	if (!ok) { printf("  FAIL %s\n", what); fails++; }
}

static void put(int ox, int oy, int zoom, const uint8_t *px)
{
	int x, y, k, c;

	for (y = 0; y < DISC_SIZE * zoom; y++)
		for (x = 0; x < DISC_SIZE * zoom; x++) {
			const uint8_t *p = px + ((y / zoom) * DISC_SIZE + x / zoom) * 4;

			if (ox + x >= W || oy + y >= H) continue;
			for (c = 0; c < 3; c++) {
				k = (p[c] * p[3] + img[oy + y][ox + x][c] * (255 - p[3])) / 255;
				img[oy + y][ox + x][c] = (uint8_t)k;
			}
		}
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : ".";
	static uint8_t px[DISC_SIZE * DISC_SIZE * 4], first[DISC_SIZE * DISC_SIZE * 4];
	char path[512];
	FILE *f;
	int x, y, i;

	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++)
			memset(img[y][x], y < H / 2 ? 225 : 32, 3);

	for (i = 0; i < 6; i++) {
		disc_draw(px, DISC_CD, disc_angle((uint64_t)i * DISC_TURN_US / 12), 0);
		if (i == 0) memcpy(first, px, sizeof px);
		put(8 + i * (DISC_SIZE * ZOOM + 4), 8, ZOOM, px);
		put(8 + i * 30, H - 60, 1, px);
		put(8 + i * 30, H - 30, 1, px);
	}
	expect("the corners are clear", px[3] == 0 && px[(DISC_SIZE * DISC_SIZE - 1) * 4 + 3] == 0);
	expect("the hole is clear",
	       px[((DISC_SIZE / 2) * DISC_SIZE + DISC_SIZE / 2) * 4 + 3] < 40);
	expect("the face is solid",
	       px[((DISC_SIZE / 2) * DISC_SIZE + DISC_SIZE / 2 + 7) * 4 + 3] == 255);
	disc_draw(px, DISC_CD, disc_angle(DISC_TURN_US / 4), 0);
	expect("the light moves as it turns", memcmp(px, first, sizeof px) != 0);
	disc_draw(px, DISC_CD, disc_angle(DISC_TURN_US), 0);
	expect("and a whole turn comes back", memcmp(px, first, sizeof px) == 0);

	/* The card with no disk, side A, side B and disk 2's side A */
	for (i = 0; i < 4; i++) {
		disc_draw(px, DISC_FLOPPY, 0, i);
		put(8 + (6 + i) * (DISC_SIZE * ZOOM + 4), 8, ZOOM, px);
		put(200 + i * 30, H - 60, 1, px);
		put(200 + i * 30, H - 30, 1, px);
		if (i == 0) {
			expect("the card's cut corner is clear", px[(1 * DISC_SIZE + DISC_SIZE - 3) * 4 + 3] == 0);
			expect("the card is solid", px[((DISC_SIZE / 2 + 1) * DISC_SIZE + 6) * 4 + 3] == 255);
		}
	}
	{
		static uint8_t a[DISC_SIZE * DISC_SIZE * 4];

		disc_draw(a, DISC_FLOPPY, 0, 2);
		disc_draw(px, DISC_FLOPPY, 0, 1);
		expect("side A and side B differ on the label", memcmp(a, px, sizeof a) != 0);
	}

	snprintf(path, sizeof path, "%s/disc.ppm", dir);
	if ((f = fopen(path, "wb"))) {
		fprintf(f, "P6 %d %d 255\n", W, H);
		fwrite(img, 1, sizeof img, f);
		fclose(f);
	}
	if (fails) { printf("disc: %d failed\n", fails); return 1; }
	printf("ok: the disc mark's pictures (%s/disc.ppm)\n", dir);
	return 0;
}
