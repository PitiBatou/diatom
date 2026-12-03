/* A cartridge's clock (RETRO_MEMORY_RTC), kept beside its battery save.
 *
 * Game Boy: <game>.rtc, shared by Gambatte and armGBA. Gambatte's is the 8
 * bytes of the clock's start, which armGBA's file begins with and armGBA
 * reads. Any other core's is <game>.<core>.rtc, as the layouts differ.
 *
 * It is written with each battery save and at the game's end. A clock that
 * runs on the device's time needs no write in between. */
#ifndef RIKUGAME_CLOCK_H
#define RIKUGAME_CLOCK_H

#include <stdbool.h>

#include "diatom.h"

/* At a game's start, once loaded: the file into the core's memory */
void rg_clock_start(diatom_core *c, const char *save_dir, const char *rom_path);

/* Whether a file was read. A state loaded before the first frame replaces
 * armGBA's clock with its own: the host runs a frame first. */
bool rg_clock_read(void);

/* The clock as it is, for the next write (the frame thread) */
void rg_clock_stage(void);
/* Writes it (the battery save's writer thread) */
void rg_clock_write(void);
/* At the game's end, while the core still has it: written if it changed */
void rg_clock_flush(void);
void rg_clock_stop(void);

#endif
