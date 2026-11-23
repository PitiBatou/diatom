/* Rewind stores XOR/RLE state deltas and the latest full state in
 * RAM. Held on Select+L1, faster the longer it is held
 * (src/rikugame_hotkeys.h); rewind and fast forward are exclusive. It emits
 * REWIND x=N and stops at the oldest state. Defaults:
 * DIATOM_REWIND_EVERY=1 frame, DIATOM_REWIND_MB=32,
 * DIATOM_REWIND_MAX_KB=2048; DIATOM_REWIND=0 disables it. See RIKUGAME.md for
 * host hooks and benchmarks. */
#ifndef DIATOM_REWIND_H
#define DIATOM_REWIND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "diatom.h"

/* At a game's start, after its load. False when rewind is off for it. */
bool diatom_rewind_start(diatom_core *c);

/* Whether this game can rewind. */
bool diatom_rewind_on(void);

/* After each core frame played forwards. */
void diatom_rewind_frame(void);

/* One step back: as many saved states as the speed are dropped and the one
 * then newest loaded. False when there is nothing older left (the oldest
 * stays loaded). */
bool diatom_rewind_step(void);

/* The speed: 0 off, else 1 to 4 saved states a frame. Off at each game's
 * start, as fast forward's is reset. Step: 1, 2, 3, 4, off. */
int  diatom_rewind_speed(void);
int  diatom_rewind_speed_step(void);
void diatom_rewind_set_speed(int speed);   /* 0 to 4 */
void diatom_rewind_off(void);

/* The button let go, after one or more steps. */
void diatom_rewind_released(void);

/* At the game's end: the summary line, and the memory freed. */
void diatom_rewind_stop(void);

/* Encode the XOR delta between two n-byte states into out (capacity n + n/64
 * + 16) and returns its length. Applying the same delta converts either state
 * into the other. */
size_t diatom_rewind_encode(const uint8_t *prev, const uint8_t *next, size_t n,
                            uint8_t *out);
bool   diatom_rewind_apply(uint8_t *state, size_t n, const uint8_t *enc,
                           size_t len);

#endif
