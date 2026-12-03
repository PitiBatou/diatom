/* The handhelds' screens: palettes for the grey ones, colour correction for
 * the colour ones.
 *
 * Super-Bit-Shader's (github.com/AshleyPikachu/Super-Bit-Shader, public
 * domain) palettes and colour correction, worked out per pixel on the frame
 * a core hands over, before diatom keeps it, so any Look draws over them:
 *
 * - A palette recolours a grey game: Gambatte's four shades (its colorization
 *   off) and Beetle NeoPop's eight (a Neo Geo Pocket game), each to a colour by
 *   its luma, as SBS's shaders do with their thresholds. Only a frame whose
 *   every pixel is grey takes it; a colour frame passes untouched.
 * - Colour correction gives a colour screen the dimmer colours of its LCD:
 *   Pokefan531's gbc-color and vba-color chained for the Neo Geo Pocket
 *   Color, his gba-color darkened for the Game Gear, with SBS's settings.
 *
 * Each is a table of the 65,536 RGB565 colours, made when the option or the
 * core changes, never on a game frame. The handhelds' colours are 15 bits
 * at most, so a frame loses nothing on the way in.
 *
 * The launcher sends rikugame_palette=off|frost|jade|sunset|avocado and
 * rikugame_color_correction=off|on as core options of our own, which
 * diatom_options_set hands here (src/options.c, hook). Hooks in src/main.c:
 * the core's name as it loads, each frame in diatom_on_video, and the end of
 * a game. */
#ifndef RIKUGAME_LCD_H
#define RIKUGAME_LCD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool rg_lcd_option(const char *key, const char *value);
void rg_lcd_core(const char *library_name);
/* The frame in RGB565, w x h. Changed, it is written into *frame, grown
 * through *cap as realloc grows it, w * 2 bytes a row, with that pitch in
 * *pitch. False for a frame left alone, with nothing changed. */
bool rg_lcd_frame(void **frame, size_t *cap, const void *data, unsigned w, unsigned h,
                  size_t *pitch, bool rgb565);
void rg_lcd_stop(void);

/* The table in use for a colour, for the checks: the palette's when grey is
   true, else the colour correction's; the colour itself when neither is on */
uint16_t rg_lcd_lookup(uint16_t c, bool grey);

#endif
