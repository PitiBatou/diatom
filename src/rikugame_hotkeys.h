/* In-game hotkeys on player 1's controls (the device's own and the pad that
 * is player 1; players 2 to 4 have none). Select with R1 held is fast forward
 * and with L1 held rewind, each a step faster the longer it is held; Select
 * with R2 is a quick save and with L2 a quick load; MENU with Left or Right
 * picks the quick save slot, and with Up or Down steps the performance
 * overlay's level. The slots and the level are the launcher's: these are
 * events it is told (HOTKEY key=...).
 *
 * Select alone reaches the game a little late: it is held back until it is
 * let go (then given as a short press), another button is pressed, or
 * RG_HK_SELECT_MS pass. So a hotkey never shows the game a Select press, and
 * a game's own Select still works held, or with any button but L1, R1, L2
 * and R2 pressed after it: those four are the hotkeys'. */
#ifndef RIKUGAME_HOTKEYS_H
#define RIKUGAME_HOTKEYS_H

#include <stdbool.h>
#include <stdint.h>

#define RG_HK_SELECT_MS  250      /* Select held back at most this long */
#define RG_HK_TAP_FRAMES 4        /* a held-back Select's press, given late */
#define RG_HK_RAMP1_US   1000000  /* held this long: the second step */
#define RG_HK_RAMP2_US   2500000  /* and this long: the third */

enum {
	RG_HK_NONE,
	RG_HK_SAVE,       /* Select+R2 */
	RG_HK_LOAD,       /* Select+L2 */
	RG_HK_SLOT_PREV,  /* MENU+Left */
	RG_HK_SLOT_NEXT,  /* MENU+Right */
	RG_HK_PERF_MORE,  /* MENU+Up */
	RG_HK_PERF_LESS   /* MENU+Down */
};

typedef struct {
	int      ff;          /* fast forward's step: 1 (off), 2, 3, 4 */
	int      rw;          /* rewind's speed: 0 (off), 1, 2, 4 */
	uint32_t hide;        /* buttons the game doesn't see this frame */
	uint32_t give;        /* buttons the game sees though up (Select's press) */
	bool     menu_chord;  /* MENU was a modifier: its release opens no menu */
	int      event;       /* RG_HK_*, one a frame */
} rg_hotkeys;

/* At a game's start and each resume: buttons already down are held, not
 * pressed, and nothing is fast, rewinding or held back */
void rg_hotkeys_reset(uint32_t held);

/* Once a frame, with player 1's buttons and the time */
void rg_hotkeys_frame(uint32_t buttons, uint64_t now_us, rg_hotkeys *out);

/* Rewind reached the oldest state: off until L1 is pressed again */
void rg_hotkeys_rewind_ended(void);

/* The event's name on the protocol, NULL for none */
const char *rg_hotkeys_name(int event);

/* The chord buttons pressed since the frame's check, with Select or MENU
 * down, to hide from the game's own polls */
uint32_t rg_hotkeys_live_hide(uint32_t live);

#endif
