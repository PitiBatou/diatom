/* RikuGame: an NTSC look for PicoDrive and Beetle SuperGrafx. See
 * src/rikugame_ntsc.h. */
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

enum { NONE, MEGA, PCE };

static int  g_signal = -1;         /* -1 off, else an index in the setups below */
static int  g_family = NONE;
static bool g_ready;               /* the tables made for g_signal */
static unsigned g_phase;

static md_ntsc_t   *g_md;
static sms_ntsc_t  *g_sms;
static snes_ntsc_t *g_snes;
static unsigned short *g_out;

static const char *const SIGNALS[] = { "composite", "svideo", "rgb", "monochrome" };

static bool make_tables(void);

bool rg_ntsc_option(const char *key, const char *value)
{
	int i;

	if (!key || strcmp(key, RG_NTSC_KEY)) return false;
	g_signal = -1;
	for (i = 0; value && i < (int)(sizeof SIGNALS / sizeof SIGNALS[0]); i++)
		if (!strcmp(value, SIGNALS[i])) g_signal = i;
	g_ready = false;
	/* Made now, while the game is paused in the menu: snes_ntsc's tables
	 * take about 50 ms, and made on the next frame they stalled the paced
	 * loop, whose catch-up overflowed the audio (2026-11-11) */
	if (g_signal >= 0 && g_family != NONE) make_tables();
	return true;
}

void rg_ntsc_core(const char *name)
{
	g_family = !name ? NONE
	         : !strcmp(name, "PicoDrive") ? MEGA
	         : !strncmp(name, "Beetle SuperGrafx", 17) || !strncmp(name, "Beetle PCE", 10) ? PCE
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

static bool make_tables(void)
{
	static const md_ntsc_setup_t *md[]     = { &md_ntsc_composite, &md_ntsc_svideo, &md_ntsc_rgb, &md_ntsc_monochrome };
	static const sms_ntsc_setup_t *sms[]   = { &sms_ntsc_composite, &sms_ntsc_svideo, &sms_ntsc_rgb, &sms_ntsc_monochrome };
	static const snes_ntsc_setup_t *snes[] = { &snes_ntsc_composite, &snes_ntsc_svideo, &snes_ntsc_rgb, &snes_ntsc_monochrome };

	if (!g_out && !(g_out = malloc((size_t)OUT_W * OUT_H * sizeof *g_out))) return false;
	if (g_family == MEGA) {
		if (!g_md && !(g_md = calloc(1, sizeof *g_md))) return false;
		if (!g_sms && !(g_sms = calloc(1, sizeof *g_sms))) return false;
		md_ntsc_init(g_md, md[g_signal]);
		sms_ntsc_init(g_sms, sms[g_signal]);
	} else {
		if (!g_snes && !(g_snes = calloc(1, sizeof *g_snes))) return false;
		snes_ntsc_init(g_snes, snes[g_signal]);
	}
	fprintf(stderr, "diatom: NTSC look %s for %s\n", SIGNALS[g_signal],
	        g_family == MEGA ? "PicoDrive" : "Beetle SuperGrafx");
	g_ready = true;
	return true;
}

void rg_ntsc_frame(const void **data, unsigned *w, unsigned *h, size_t *pitch, bool rgb565)
{
	const unsigned short *in = *data;
	unsigned ow, y, iw = *w, ih = *h;
	long row = (long)(*pitch / 2);

	if (g_signal < 0 || g_family == NONE || !rgb565 || ih > OUT_H || iw < 16) return;
	if (!g_ready && !make_tables()) return;
	if (g_family == MEGA) {
		/* As Genesis Plus GX: the 320-wide mode (H40) md_ntsc, 256 sms_ntsc */
		if (iw == 320) ow = MD_NTSC_OUT_WIDTH(iw);
		else if (iw == 256) ow = SMS_NTSC_OUT_WIDTH(iw);
		else return;
		if (ow > OUT_W) return;
		for (y = 0; y < ih; y++) {
			if (iw == 320) md_ntsc_blit(g_md, in + y * row, (int)iw, g_out + y * ow);
			else           sms_ntsc_blit(g_sms, in + y * row, (int)iw, g_out + y * ow);
		}
	} else {
		/* 512 wide as the SNES's hi-res, as Mesen2 does; the rest as 256 */
		g_phase = (g_phase + 1) % 3;
		if (iw > 400) {
			ow = SNES_NTSC_OUT_WIDTH(iw / 2);
			if (ow > OUT_W) return;
			snes_ntsc_blit_hires(g_snes, in, row, (int)g_phase, (int)iw, (int)ih, g_out, (long)ow * 2);
		} else {
			ow = SNES_NTSC_OUT_WIDTH(iw);
			if (ow > OUT_W) return;
			snes_ntsc_blit(g_snes, in, row, (int)g_phase, (int)iw, (int)ih, g_out, (long)ow * 2);
		}
	}
	*data = g_out;
	*w = ow;
	*pitch = (size_t)ow * 2;
}
