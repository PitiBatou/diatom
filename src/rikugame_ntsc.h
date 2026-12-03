/* An NTSC look, the one Video Signal of every console the launcher shows
 * it for; those cores' own filters stay off. armNES keeps its own, which
 * works from the NES's palette entries, so it isn't listed.
 *
 * blargg's filters (vendor/blargg, LGPL 2.1) on the frame a core hands over,
 * before diatom keeps it. Genesis Plus GX (Mega Drive, Sega CD, Master
 * System) and PicoDrive (32X) get the Mega Drive's own, as Genesis Plus GX
 * chooses them: md_ntsc on a 320-wide frame, sms_ntsc on a 256-wide one and
 * on a Master System's 248 and 240 with its side borders hidden. Beetle
 * SuperGrafx (PC Engine), armSNES and Snes9x (SNES) get snes_ntsc,
 * exact at 256 wide (the same 5.37 MHz pixel clock) and close in the wider
 * modes, as Mesen2 does; 512 wide is the SNES's hi-res. PCSX ReARMed and
 * armPSX (PlayStation) and Yabanjin (Saturn) span both clocks: md_ntsc from
 * 289 to 400 wide (320, 352, 368; exact at 320), snes_ntsc at 256; their
 * hi-res modes (512 to 704) unfiltered. RGB565 frames only.
 *
 * The launcher chooses the signal as a core option of our own,
 * rikugame_ntsc=disabled|composite|svideo|rgb|monochrome|rf (RF: rikugame_ntsc.c), which
 * diatom_options_set hands here (src/options.c, hook). Hooks in src/main.c:
 * the core's name as it loads, each frame in diatom_on_video, and the end of
 * a game.
 *
 * blargg's code makes the tables. The frame is drawn by kernels of our own,
 * which give his blitters' pixels bit for bit (make check-ntsc) at a third
 * of their cost; sms_ntsc alone still draws with his. md_ntsc's table is
 * made for every 15-bit colour (md_ntsc_init_rgb15, our addition to his
 * file): his 512, the Mega Drive's own, leave 8 levels a channel of the 32 a
 * 32X, a PlayStation or a Saturn has. snes_ntsc keeps his 4 bits of red and
 * blue and 5 of green. */
#ifndef RIKUGAME_NTSC_H
#define RIKUGAME_NTSC_H

#include <stdbool.h>
#include <stddef.h>

bool rg_ntsc_option(const char *key, const char *value);
void rg_ntsc_core(const char *library_name);
/* The frame in RGB565, w x h. Filtered, it is drawn straight into *frame,
 * grown through *cap as realloc grows it, with its new width and pitch in *w
 * and *pitch. False for a frame the look leaves alone, with nothing changed. */
bool rg_ntsc_frame(void **frame, size_t *cap, const void *data, unsigned *w, unsigned *h,
                   size_t *pitch, bool rgb565);
void rg_ntsc_stop(void);

/* The setups of a signal (its index: composite, svideo, rgb, monochrome, rf),
   for each of blargg's filters; the check builds his tables from them too */
#include "../vendor/blargg/md_ntsc.h"
#include "../vendor/blargg/sms_ntsc.h"
#include "../vendor/blargg/snes_ntsc.h"
void rg_ntsc_setups(int signal, md_ntsc_setup_t *md, sms_ntsc_setup_t *sms, snes_ntsc_setup_t *snes);

#endif
