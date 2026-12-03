/* The handhelds' screens: palettes for the grey ones, colour correction for
 * the colour ones, and frames blended as an LCD's slow pixels blend them.
 *
 * Each works on the frame a core hands over, before diatom keeps it, so any
 * Look draws over it, and whichever core plays the shelf it is the same:
 *
 * - A palette (rikugame_palette) recolours a grey game. Four shades of the
 *   Game Boy, from Gambatte with its colorization off or armGBA's grayscale,
 *   take a Super-Bit-Shader palette or one of Gambatte's; Beetle NeoPop's
 *   eight take a Super-Bit-Shader one. A pixel takes its colour by its luma.
 *   Only a frame whose every pixel is grey takes it; a colour frame passes
 *   untouched.
 * - Colour correction (rikugame_color_correction) gives a colour screen the
 *   dimmer colours of its LCD: Pokefan531's gbc-color, gba-color and
 *   vba-color, with Super-Bit-Shader's settings
 *   (github.com/AshleyPikachu/Super-Bit-Shader, public domain).
 * - Blending (rikugame_blend) mixes each picture with those before it, as
 *   mGBA's and Gambatte's Interframe Blending does.
 *
 * The first two are tables of the 65,536 RGB565 colours, made when an option
 * or the core changes, never on a game frame. The handhelds' colours are 15
 * bits at most, so a frame loses nothing on the way in.
 *
 * The launcher sends, as core options of our own which diatom_options_set
 * hands here (src/options.c, hook):
 * - rikugame_palette=off|frost|jade|sunset|avocado|dmg|pocket|light|ogre|gold|bgb
 * - rikugame_color_correction=off|on|gbc|gba|ngpc|gg ("on": the core's own screen)
 * - rikugame_blend=off|simple|smart|ghost|ghost_fast
 * Hooks in src/main.c: the core's name as it loads, each frame in
 * diatom_on_video, and the end of a game. */
#ifndef RIKUGAME_LCD_H
#define RIKUGAME_LCD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool rg_lcd_option(const char *key, const char *value);
void rg_lcd_core(const char *library_name);
/* The frame in RGB565, or XRGB8888 when rgb565 is false, w x h. Changed, it is
 * written into *frame in the same format, grown through *cap as realloc grows
 * it, with no padding and that pitch in *pitch. False for a frame left as it
 * is. */
bool rg_lcd_frame(void **frame, size_t *cap, const void *data, unsigned w, unsigned h,
                  size_t *pitch, bool rgb565);
void rg_lcd_stop(void);

/* The table in use for a colour, for the checks: the palette's when grey is
   true, else the colour correction's; the colour itself when neither is on */
uint16_t rg_lcd_lookup(uint16_t c, bool grey);

#endif
