/* SPDX-License-Identifier: LGPL-2.1-or-later */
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

static md_ntsc_rgb_t *ref_md;     /* md_ntsc_init_rgb15's table */
static sms_ntsc_t  *ref_sms;
static snes_ntsc_t *ref_snes;
static unsigned     ref_phase;     /* the burst phase, a step on with each snes_ntsc frame */

/* The tables for one signal: 0 composite, 1 S-video, 2 RGB, 3 monochrome. */
static inline void ref_tables(int signal)
{
	static const md_ntsc_setup_t *md[]     = { &md_ntsc_composite, &md_ntsc_svideo, &md_ntsc_rgb, &md_ntsc_monochrome };
	static const sms_ntsc_setup_t *sms[]   = { &sms_ntsc_composite, &sms_ntsc_svideo, &sms_ntsc_rgb, &sms_ntsc_monochrome };
	static const snes_ntsc_setup_t *snes[] = { &snes_ntsc_composite, &snes_ntsc_svideo, &snes_ntsc_rgb, &snes_ntsc_monochrome };

	if (!ref_md)   ref_md = malloc((size_t)md_ntsc_rgb15_size * md_ntsc_entry_size * sizeof *ref_md);
	if (!ref_sms)  ref_sms = calloc(1, sizeof *ref_sms);
	if (!ref_snes) ref_snes = calloc(1, sizeof *ref_snes);
	if (!ref_md || !ref_sms || !ref_snes) abort();
	md_ntsc_init_rgb15(ref_md, md[signal]);
	sms_ntsc_init(ref_sms, sms[signal]);
	snes_ntsc_init(ref_snes, snes[signal]);
}

/* md_ntsc_blit, its pixels looked up in the 15-bit table: his blitter line
 * for line, with the table's index in place of MD_NTSC_RGB16. */
#define REF_MD15(table, n) ((table) + ((((n) >> 1) & 0x7FE0) | ((n) & 0x001F)) * md_ntsc_entry_size)
static inline void ref_md_blit(const md_ntsc_rgb_t *table, const unsigned short *input,
                               int in_width, unsigned short *line_out)
{
	int const chunk_count = in_width / md_ntsc_in_chunk - 1;
	md_ntsc_rgb_t raw_;
	md_ntsc_rgb_t const *kernel0 = REF_MD15(table, 0);
	md_ntsc_rgb_t const *kernel1 = REF_MD15(table, input[0]);
	md_ntsc_rgb_t const *kernel2 = REF_MD15(table, input[1]);
	md_ntsc_rgb_t const *kernel3 = REF_MD15(table, input[2]);
	md_ntsc_rgb_t const *kernelx0;
	md_ntsc_rgb_t const *kernelx1 = kernel0;
	md_ntsc_rgb_t const *kernelx2 = kernel0;
	md_ntsc_rgb_t const *kernelx3 = kernel0;
	int n;

	input += 3;
	for (n = chunk_count; n; --n) {
		MD_NTSC_COLOR_IN_(0, *input++, REF_MD15, table);
		MD_NTSC_RGB_OUT(0, *line_out++);
		MD_NTSC_RGB_OUT(1, *line_out++);
		MD_NTSC_COLOR_IN_(1, *input++, REF_MD15, table);
		MD_NTSC_RGB_OUT(2, *line_out++);
		MD_NTSC_RGB_OUT(3, *line_out++);
		MD_NTSC_COLOR_IN_(2, *input++, REF_MD15, table);
		MD_NTSC_RGB_OUT(4, *line_out++);
		MD_NTSC_RGB_OUT(5, *line_out++);
		MD_NTSC_COLOR_IN_(3, *input++, REF_MD15, table);
		MD_NTSC_RGB_OUT(6, *line_out++);
		MD_NTSC_RGB_OUT(7, *line_out++);
	}
	MD_NTSC_COLOR_IN_(0, *input++, REF_MD15, table);
	MD_NTSC_RGB_OUT(0, *line_out++);
	MD_NTSC_RGB_OUT(1, *line_out++);
	MD_NTSC_COLOR_IN_(1, 0, REF_MD15, table);
	MD_NTSC_RGB_OUT(2, *line_out++);
	MD_NTSC_RGB_OUT(3, *line_out++);
	MD_NTSC_COLOR_IN_(2, 0, REF_MD15, table);
	MD_NTSC_RGB_OUT(4, *line_out++);
	MD_NTSC_RGB_OUT(5, *line_out++);
	MD_NTSC_COLOR_IN_(3, 0, REF_MD15, table);
	MD_NTSC_RGB_OUT(6, *line_out++);
	MD_NTSC_RGB_OUT(7, *line_out++);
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
		else if (iw == 256 || iw == 248 || iw == 240) ow = SMS_NTSC_OUT_WIDTH(iw);
		else return 0;
		for (y = 0; y < ih; y++) {
			if (iw == 320) ref_md_blit(ref_md, in + y * row, (int)iw, out + y * ow);
			else           sms_ntsc_blit(ref_sms, in + y * row, (int)iw, out + y * ow);
		}
	} else if (family == REF_WIDE && iw > 288 && iw <= 400) {
		ow = MD_NTSC_OUT_WIDTH(iw);
		if (ow > REF_W) return 0;
		for (y = 0; y < ih; y++)
			ref_md_blit(ref_md, in + y * row, (int)iw, out + y * ow);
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
