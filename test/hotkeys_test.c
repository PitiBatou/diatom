/* Select's hotkeys (src/rikugame_hotkeys.h), frame by frame. Offline. */
#include <stdio.h>
#include <string.h>

#include "diatom_port.h"
#include "rikugame_hotkeys.h"

#define B(x)  DIATOM_BIT(DIATOM_BTN_##x)
#define FRAME 16667u

static int fails;
static uint64_t now;
static rg_hotkeys hk;

static void frame(uint32_t buttons)
{
	now += FRAME;
	rg_hotkeys_frame(buttons, now, &hk);
}

static void expect(const char *what, int ok)
{
	if (!ok) { printf("  FAIL %s\n", what); fails++; }
}

static void hold(uint32_t buttons, uint64_t us)
{
	uint64_t end = now + us;

	while (now < end) frame(buttons);
}

int main(void)
{
	int i, gave;

	/* Select tapped alone: held back, then given as a press */
	rg_hotkeys_reset(0);
	frame(B(SELECT));
	expect("tap: hidden while down", hk.hide & B(SELECT));
	for (gave = 0, i = 0; i < 10; i++) {
		frame(0);
		gave += !!(hk.give & B(SELECT));
	}
	expect("tap: given after, for its frames", gave == RG_HK_TAP_FRAMES);

	/* Select held alone: the game's after the wait */
	rg_hotkeys_reset(0);
	hold(B(SELECT), (RG_HK_SELECT_MS + 50) * 1000ull);
	expect("held: the game's", !(hk.hide & B(SELECT)) && !hk.give);

	/* Select with Start: the game's at once */
	rg_hotkeys_reset(0);
	frame(B(SELECT));
	frame(B(SELECT) | B(START));
	expect("with Start: the game's", !(hk.hide & B(SELECT)));

	/* Select+R1: fast forward while held, ramping, R1 and Select hidden */
	rg_hotkeys_reset(0);
	frame(B(SELECT));
	frame(B(SELECT) | B(R1));
	expect("ff: 2x at once", hk.ff == 2);
	expect("ff: Select and R1 hidden", (hk.hide & (B(SELECT) | B(R1))) == (B(SELECT) | B(R1)));
	hold(B(SELECT) | B(R1), RG_HK_RAMP1_US);
	expect("ff: 3x after the first step", hk.ff == 3);
	hold(B(SELECT) | B(R1), RG_HK_RAMP2_US - RG_HK_RAMP1_US);
	expect("ff: 4x after the second", hk.ff == 4);
	frame(B(SELECT));
	expect("ff: off on R1's release", hk.ff == 1);
	frame(0);
	expect("ff: no press given after a chord", !hk.give);

	/* Select let go first: off, R1 stays hidden until let go */
	rg_hotkeys_reset(0);
	frame(B(SELECT));
	frame(B(SELECT) | B(R1));
	frame(B(R1));
	expect("ff: off on Select's release", hk.ff == 1);
	expect("ff: R1 still hidden", hk.hide & B(R1));
	frame(0);
	frame(B(R1));
	expect("R1 alone: the game's", !(hk.hide & B(R1)) && hk.ff == 1);

	/* Select+L1: rewind 1, 2, 4; ended at the oldest until pressed again */
	rg_hotkeys_reset(0);
	frame(B(SELECT));
	frame(B(SELECT) | B(L1));
	expect("rw: 1x at once", hk.rw == 1 && hk.ff == 1);
	hold(B(SELECT) | B(L1), RG_HK_RAMP2_US);
	expect("rw: 4x at the top", hk.rw == 4);
	rg_hotkeys_rewind_ended();
	frame(B(SELECT) | B(L1));
	expect("rw: off at the oldest", hk.rw == 0);
	frame(B(SELECT));
	frame(B(SELECT) | B(L1));
	expect("rw: on again on a new press", hk.rw == 1);

	/* R1 while L1 held: fast forward; R1 let go: rewind again */
	frame(B(SELECT) | B(L1) | B(R1));
	expect("both: the last pressed", hk.ff == 2 && hk.rw == 0);
	frame(B(SELECT) | B(L1));
	expect("both: back to the other", hk.rw == 1 && hk.ff == 1);

	/* Select+R2 and Select+L2: one event a press */
	rg_hotkeys_reset(0);
	frame(B(SELECT));
	frame(B(SELECT) | B(R2));
	expect("save", hk.event == RG_HK_SAVE && (hk.hide & B(R2)));
	frame(B(SELECT) | B(R2));
	expect("save: once", hk.event == RG_HK_NONE);
	frame(B(SELECT));
	frame(B(SELECT) | B(L2));
	expect("load", hk.event == RG_HK_LOAD);

	/* A chord button held for the game before Select stays the game's */
	rg_hotkeys_reset(0);
	frame(B(R1));
	frame(B(R1) | B(SELECT));
	frame(B(R1) | B(SELECT) | B(R2));
	expect("held R1: no fast forward", hk.ff == 1 && !(hk.hide & B(R1)));
	expect("held R1: the save still", hk.event == RG_HK_SAVE);

	/* MENU with Left and Right: the slot, the d-pad hidden, MENU a chord */
	rg_hotkeys_reset(0);
	frame(B(MENU));
	expect("menu: the d-pad hidden", (hk.hide & (B(LEFT) | B(RIGHT) | B(UP) | B(DOWN))) == (B(LEFT) | B(RIGHT) | B(UP) | B(DOWN)));
	frame(B(MENU) | B(RIGHT));
	expect("menu: next slot", hk.event == RG_HK_SLOT_NEXT && hk.menu_chord);
	frame(B(MENU));
	frame(B(MENU) | B(LEFT));
	expect("menu: previous slot", hk.event == RG_HK_SLOT_PREV);
	frame(B(MENU));
	frame(B(MENU) | B(UP));
	expect("menu: the overlay's level up", hk.event == RG_HK_PERF_MORE && hk.menu_chord);
	frame(B(MENU));
	frame(B(MENU) | B(DOWN));
	expect("menu: and down", hk.event == RG_HK_PERF_LESS && (hk.hide & B(DOWN)));
	frame(B(MENU));
	frame(B(MENU) | B(LEFT));
	frame(B(LEFT));
	expect("menu: Left hidden until let go", hk.hide & B(LEFT));
	frame(0);
	frame(B(LEFT));
	expect("Left alone: the game's", !(hk.hide & B(LEFT)) && !hk.event);

	/* A press between the frame's check and the game's poll */
	rg_hotkeys_reset(0);
	frame(B(SELECT));
	expect("poll: R1 with Select hidden",
	       rg_hotkeys_live_hide(B(SELECT) | B(R1)) == B(R1));
	expect("poll: Left with Select the game's",
	       rg_hotkeys_live_hide(B(SELECT) | B(LEFT)) == 0);
	frame(0);
	frame(B(MENU));
	expect("poll: Up with MENU hidden",
	       rg_hotkeys_live_hide(B(MENU) | B(UP)) == B(UP));
	frame(0);
	frame(B(R1));
	expect("poll: R1 held before Select stays the game's",
	       rg_hotkeys_live_hide(B(SELECT) | B(R1)) == 0);
	expect("poll: nothing without Select or MENU",
	       rg_hotkeys_live_hide(B(R1) | B(UP)) == 0);
	frame(0);

	/* A resume with Select down: the game's, no chord */
	rg_hotkeys_reset(B(SELECT));
	frame(B(SELECT));
	expect("resume: Select the game's", !(hk.hide & B(SELECT)));

	if (fails) { printf("hotkeys: %d failed\n", fails); return 1; }
	printf("ok: Select's hotkeys\n");
	return 0;
}
