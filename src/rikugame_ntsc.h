/* An NTSC look for cores that have none of their own.
 *
 * blargg's filters (vendor/blargg, LGPL 2.1) on the frame a core hands over,
 * before diatom keeps it: PicoDrive (32X) gets the Mega Drive's own, as
 * Genesis Plus GX chooses them, md_ntsc on a 320-wide frame and sms_ntsc on a
 * 256-wide one; Beetle SuperGrafx (PC Engine) gets snes_ntsc, exact in its
 * 256-wide mode (the same 5.37 MHz pixel clock) and close in the wider ones,
 * as Mesen2 does. PCSX ReARMed (PlayStation) and Yabadabadoo (Saturn) span
 * both clocks: md_ntsc from 289 to 400 wide (320, 352, 368; exact at 320),
 * snes_ntsc at 256; their hi-res modes (512 to 704) unfiltered. RGB565
 * frames only.
 *
 * The launcher chooses the signal as a core option of our own,
 * rikugame_ntsc=disabled|composite|svideo|rgb|monochrome, which
 * diatom_options_set hands here (src/options.c, hook). Hooks in src/main.c:
 * the core's name as it loads, each frame in diatom_on_video, and the end of
 * a game. */
#ifndef RIKUGAME_NTSC_H
#define RIKUGAME_NTSC_H

#include <stdbool.h>
#include <stddef.h>

bool rg_ntsc_option(const char *key, const char *value);
void rg_ntsc_core(const char *library_name);
/* The frame in RGB565, w x h; on return, the filtered one if filtered. */
void rg_ntsc_frame(const void **data, unsigned *w, unsigned *h, size_t *pitch, bool rgb565);
void rg_ntsc_stop(void);

#endif
