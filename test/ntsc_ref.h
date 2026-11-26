/* The NTSC look as blargg's own blitters draw it (vendor/blargg), the
 * reference src/rikugame_ntsc.c's kernels are compared with and timed
 * against. One row filter and one table set per width, chosen as
 * rg_ntsc_frame chooses them. */
#ifndef NTSC_REF_H
#define NTSC_REF_H

#include <stdbool.h>
#include <stdlib.h>

#include "../vendor/blargg/md_ntsc.h"
#include "../vendor/blargg/sms_ntsc.h"
#include "../vendor/blargg/snes_ntsc.h"

enum { REF_NONE, REF_MEGA, REF_PCE, REF_WIDE };
enum { REF_W = 1280, REF_H = 512 };

static md_ntsc_t   *ref_md;
static sms_ntsc_t  *ref_sms;
static snes_ntsc_t *ref_snes;
static unsigned     ref_phase;     /* the burst phase, a step on with each snes_ntsc frame */

/* The tables for one signal: 0 composite, 1 S-video, 2 RGB, 3 monochrome. */
static inline void ref_tables(int signal)
{
	static const md_ntsc_setup_t *md[]     = { &md_ntsc_composite, &md_ntsc_svideo, &md_ntsc_rgb, &md_ntsc_monochrome };
	static const sms_ntsc_setup_t *sms[]   = { &sms_ntsc_composite, &sms_ntsc_svideo, &sms_ntsc_rgb, &sms_ntsc_monochrome };
	static const snes_ntsc_setup_t *snes[] = { &snes_ntsc_composite, &snes_ntsc_svideo, &snes_ntsc_rgb, &snes_ntsc_monochrome };

	if (!ref_md)   ref_md = calloc(1, sizeof *ref_md);
	if (!ref_sms)  ref_sms = calloc(1, sizeof *ref_sms);
	if (!ref_snes) ref_snes = calloc(1, sizeof *ref_snes);
	if (!ref_md || !ref_sms || !ref_snes) abort();
	md_ntsc_init(ref_md, md[signal]);
	sms_ntsc_init(ref_sms, sms[signal]);
	snes_ntsc_init(ref_snes, snes[signal]);
}

/* One frame into out (REF_W x REF_H at most). Returns the filtered width, or
 * 0 for a frame the look leaves alone. hires: the PlayStation's and Saturn's
 * modes above 400 wide are filtered too. */
static inline unsigned ref_frame(int family, bool hires, const unsigned short *in, unsigned iw,
                          unsigned ih, long row, unsigned short *out)
{
	unsigned ow, y;

	if (family == REF_NONE || ih > REF_H || iw < 16) return 0;
	if (family == REF_MEGA) {
		if (iw == 320) ow = MD_NTSC_OUT_WIDTH(iw);
		else if (iw == 256) ow = SMS_NTSC_OUT_WIDTH(iw);
		else return 0;
		for (y = 0; y < ih; y++) {
			if (iw == 320) md_ntsc_blit(ref_md, in + y * row, (int)iw, out + y * ow);
			else           sms_ntsc_blit(ref_sms, in + y * row, (int)iw, out + y * ow);
		}
	} else if (family == REF_WIDE && iw > 288 && iw <= 400) {
		ow = MD_NTSC_OUT_WIDTH(iw);
		if (ow > REF_W) return 0;
		for (y = 0; y < ih; y++)
			md_ntsc_blit(ref_md, in + y * row, (int)iw, out + y * ow);
	} else {
		if (family == REF_WIDE && iw > 400 && !hires) return 0;
		ref_phase = (ref_phase + 1) % 3;
		if (iw > 400) {
			ow = SNES_NTSC_OUT_WIDTH(iw / 2);
			if (ow > REF_W) return 0;
			snes_ntsc_blit_hires(ref_snes, in, row, (int)ref_phase, (int)iw, (int)ih, out, (long)ow * 2);
		} else {
			ow = SNES_NTSC_OUT_WIDTH(iw);
			if (ow > REF_W) return 0;
			snes_ntsc_blit(ref_snes, in, row, (int)ref_phase, (int)iw, (int)ih, out, (long)ow * 2);
		}
	}
	return ow;
}

#endif
