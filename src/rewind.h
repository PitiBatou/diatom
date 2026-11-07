/* RikuGame: rewind. Fast forward's mirror: MENU+L1 steps it 1x, 2x, 3x, 4x
 * and off, as MENU+R1 does fast forward, and while it is on the game runs
 * backwards; off, it plays on from there.
 *
 * Every few frames the core's state is saved into a ring in RAM. Only what
 * changed since the last one is kept: the two states XORed, which leaves
 * zeros wherever memory did not change, and those zeros run-length coded.
 * The newest whole state is kept beside the ring, so stepping back is
 * applying the newest change to it and loading the result.
 *
 * Off for a core whose state is too big to save every few frames (the
 * PlayStation's, about 4.5 MB). Settings from the environment, for
 * benchmarking: DIATOM_REWIND_EVERY (frames between saves, default 1: it
 * plays back at the game's speed; measured 2026-11-07 headless, saving and
 * coding cost at most about 2 ms a frame outside the PlayStation),
 * DIATOM_REWIND_MB (the ring, default 32), DIATOM_REWIND_MAX_KB (the biggest
 * state rewound, default 2048), DIATOM_REWIND=0 turns it off.
 *
 * Hooks in upstream's src/main.c, marked "RikuGame": start and stop around a
 * game, a capture after each core frame, a turn of rewind in place of the
 * frames while it is on, MENU+L1 beside MENU+R1, and `REWIND x=N` (0 off) to
 * the launcher on every change, as fast forward's `SPEED x=N`, for its
 * notice. Turning one on turns the other off. At the oldest state it turns
 * itself off. */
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
void diatom_rewind_off(void);

/* The button let go, after one or more steps. */
void diatom_rewind_released(void);

/* At the game's end: the summary line, and the memory freed. */
void diatom_rewind_stop(void);

/* The codec, for the benchmark (the workspace's workbench/bench/rewindbench.c):
 * `out` takes the change from `prev` to `next`, n bytes each, and needs
 * n + n / 64 + 16 bytes; returns its length. Applying it to `prev` gives
 * `next`, and applying it to `next` gives `prev`. */
size_t diatom_rewind_encode(const uint8_t *prev, const uint8_t *next, size_t n,
                            uint8_t *out);
bool   diatom_rewind_apply(uint8_t *state, size_t n, const uint8_t *enc,
                           size_t len);

#endif
