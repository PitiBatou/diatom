/* What the NTSC look costs a frame: blargg's blitters as diatom called them
 * (old, and old+copy with the copy into the kept frame that followed) against
 * src/rikugame_ntsc.c's kernels (new), each on the same frames.
 *
 *   ntsc-bench [iters=N] [which=old|oldcopy|new|all] [fill=game|shaded|noise|ppm:FILE]
 *              [signal=composite|svideo|rgb|monochrome] [size=WxH]...
 *
 * Without a size, the PlayStation's and Saturn's modes, then 512x224 and
 * 704x480 through the PC Engine's path, the one that filters hi-res; a size
 * given is the Saturn's up to 400 wide (family=pce for the PC Engine's).
 * fill=shaded has some 5000 colours a frame and fill=noise nearly all 32768,
 * for what the tables cost the cache; fill=ppm:FILE is a frame from a game
 * (a binary PPM, as the Saturn bench's handover writes them), at its size. Each line ends with a checksum of the frames drawn, and all three of a
 * size agree. For an instruction counter, which=old or which=new at two
 * values of iters gives one frame's cost by the difference. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ntsc_ref.h"
#include "ntsc_frames.h"
#include "../src/rikugame_ntsc.h"

enum { FRAMES = 4 };

/* fill=ppm:FILE: a frame read from a binary PPM (P6, 8 bits), cut to 15-bit colour */
static unsigned char *ppm_rgb;
static unsigned ppm_w, ppm_h;

static int ppm_load(const char *path)
{
	FILE *f = fopen(path, "rb");
	unsigned maxv;

	if (!f || fscanf(f, "P6 %u %u %u", &ppm_w, &ppm_h, &maxv) != 3 || maxv != 255) return 0;
	fgetc(f);
	ppm_rgb = malloc((size_t)ppm_w * ppm_h * 3);
	if (!ppm_rgb || fread(ppm_rgb, 3, (size_t)ppm_w * ppm_h, f) != (size_t)ppm_w * ppm_h) return 0;
	fclose(f);
	return 1;
}

static const char *const SIGNALS[] = { "composite", "svideo", "rgb", "monochrome", "rf" };

static double now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e9 + ts.tv_nsec;
}

static uint32_t sum(const void *p, size_t n, uint32_t h)
{
	const unsigned char *b = p;

	while (n--) h = (h ^ *b++) * 16777619u;
	return h;
}

/* mode: 0 old, 1 old and the copy, 2 new. Prints mean and best ns a frame;
 * returns the frames' checksum. */
static uint32_t run(int mode, int family, unsigned w, unsigned h, int iters, int noise)
{
	static const char *const NAMES[] = { "old", "old+copy", "new" };
	static unsigned short *in[FRAMES], *out;
	static void *kept;
	static size_t kept_cap;
	static unsigned phase;         /* the new filter's burst phase, which no game resets */
	double total = 0, best = 0;
	uint32_t check = 2166136261u;
	long row = (long)w + 8;        /* a pitch wider than the picture, as cores give */
	int i, f;

	if (!out) out = malloc((size_t)REF_W * REF_H * 2);
	frames_seed = 0x2545F491u ^ w ^ h << 12;
	for (f = 0; f < FRAMES; f++) {
		in[f] = realloc(in[f], (size_t)row * h * 2);
		if (!in[f] || !out) abort();
		if (noise == 3) {
			unsigned x, y;

			for (y = 0; y < h; y++)
				for (x = 0; x < w; x++) {
					const unsigned char *p = ppm_rgb + ((size_t)y * ppm_w + x) * 3;

					in[f][(size_t)y * row + x] = frames_rgb(p[0] >> 3, p[1] >> 3, p[2] >> 3);
				}
		} else if (noise == 1) frames_noise(in[f], w, h, row);
		else if (noise == 2) frames_shaded(in[f], w, h, row, (unsigned)f * 16);
		else       frames_game(in[f], w, h, row, 100 + (unsigned)f * 3);
	}
	ref_phase = phase;
	for (i = 0; i < iters; i++) {
		const unsigned short *src = in[i % FRAMES];
		unsigned ow = 0, oh = h;
		size_t pitch = (size_t)row * 2;
		const void *shown = NULL;
		double t0 = now_ns(), t;

		if (mode < 2) {
			ow = ref_frame(family, true, src, w, h, row, out);
			shown = out;
			if (mode == 1 && ow) {
				size_t need = (size_t)ow * 2 * h;

				if (need > kept_cap) { kept = realloc(kept, need); kept_cap = need; }
				if (!kept) abort();
				memcpy(kept, out, need);
				shown = kept;
			}
		}
		else {
			ow = w;
			if (!rg_ntsc_frame(&kept, &kept_cap, src, &ow, &oh, &pitch, true)) ow = 0;
			shown = kept;
		}
		t = now_ns() - t0;
		total += t;
		if (!i || t < best) best = t;
		if (ow) check = sum(shown, (size_t)ow * 2 * h, check);
	}
	if (mode == 2 && (w <= 288 || w > 400 || family == REF_PCE)) phase = (phase + (unsigned)iters) % 3;
	printf("%-9s %4ux%-3u  mean %9.0f ns  best %9.0f ns  sum %08x\n",
	       NAMES[mode], w, h, total / iters, best, (unsigned)check);
	return check;
}

int main(int argc, char **argv)
{
	static const struct { int family; unsigned w, h; } DEFAULT[] = {
		{ REF_WIDE, 320, 224 }, { REF_WIDE, 352, 240 }, { REF_WIDE, 320, 240 },
		{ REF_WIDE, 368, 240 }, { REF_WIDE, 256, 224 },
		{ REF_PCE, 512, 224 }, { REF_PCE, 704, 480 },
	};
	struct { int family; unsigned w, h; } sizes[16];
	int nsizes = 0, iters = 200, which = 3, noise = 0, signal = 0, i, m, family = -1, differ = 0;

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];
		unsigned w, h;
		int s;

		if (!strncmp(a, "iters=", 6)) iters = atoi(a + 6);
		else if (!strcmp(a, "which=old")) which = 0;
		else if (!strcmp(a, "which=oldcopy")) which = 1;
		else if (!strcmp(a, "which=new")) which = 2;
		else if (!strcmp(a, "which=all")) which = 3;
		else if (!strcmp(a, "fill=noise")) noise = 1;
		else if (!strcmp(a, "fill=shaded")) noise = 2;
		else if (!strcmp(a, "fill=game")) noise = 0;
		else if (!strncmp(a, "fill=ppm:", 9)) {
			if (!ppm_load(a + 9)) {
				fprintf(stderr, "ntsc-bench: cannot read %s\n", a + 9);
				return 2;
			}
			noise = 3;
			sizes[0].family = ppm_w > 400 ? REF_PCE : REF_WIDE;
			sizes[0].w = ppm_w;
			sizes[0].h = ppm_h;
			nsizes = 1;
		}
		else if (!strcmp(a, "family=pce")) family = REF_PCE;
		else if (!strcmp(a, "family=wide")) family = REF_WIDE;
		else if (!strncmp(a, "signal=", 7)) {
			for (s = 0; s < 5; s++) if (!strcmp(a + 7, SIGNALS[s])) signal = s;
		} else if (sscanf(a, "size=%ux%u", &w, &h) == 2 && nsizes < 16) {
			sizes[nsizes].family = w > 400 ? REF_PCE : REF_WIDE;
			sizes[nsizes].w = w;
			sizes[nsizes++].h = h;
		} else {
			fprintf(stderr, "ntsc-bench: unknown argument %s\n", a);
			return 2;
		}
	}
	if (!nsizes)
		for (; nsizes < (int)(sizeof DEFAULT / sizeof DEFAULT[0]); nsizes++) {
			sizes[nsizes].family = DEFAULT[nsizes].family;
			sizes[nsizes].w = DEFAULT[nsizes].w;
			sizes[nsizes].h = DEFAULT[nsizes].h;
		}
	if (iters < 1) iters = 1;
	if (which != 2) ref_tables(signal);
	if (which >= 2) rg_ntsc_option("rikugame_ntsc", SIGNALS[signal]);
	printf("signal %s, %s frames, %d iterations\n", SIGNALS[signal],
	       noise == 1 ? "noise" : noise == 2 ? "shaded" : noise == 3 ? "ppm" : "game", iters);
	for (i = 0; i < nsizes; i++) {
		int fam = family > 0 && sizes[i].w <= 400 ? family : sizes[i].family;
		uint32_t sums[3] = { 0 };

		for (m = 0; m < 3; m++) {
			if (which != 3 && which != m) continue;
			if (m == 2) rg_ntsc_core(fam == REF_PCE ? "Beetle SuperGrafx" : "Yabanjin");
			sums[m] = run(m, fam, sizes[i].w, sizes[i].h, iters, noise);
		}
		if (which == 3 && (sums[0] != sums[1] || sums[0] != sums[2])) {
			printf("ntsc-bench: the new frames differ from the old at %ux%u\n", sizes[i].w, sizes[i].h);
			differ = 1;
		}
	}
	return differ;
}
