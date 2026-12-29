/* In-game hotkeys: src/rikugame_hotkeys.h */
#include "rikugame_hotkeys.h"

#include <string.h>

#include "diatom_port.h"

#define B(x)   DIATOM_BIT(DIATOM_BTN_##x)
#define CHORD  (B(L1) | B(R1) | B(L2) | B(R2))
#define DPAD   (B(LEFT) | B(RIGHT) | B(UP) | B(DOWN))

/* Select: up; down and held back; down and the game's; down and a modifier */
static enum { SEL_UP, SEL_WAIT, SEL_GAME, SEL_CHORD } g_sel;
static uint64_t g_sel_t0;
static int      g_tap;         /* frames a held-back Select is still given */
static uint32_t g_prev;
static uint32_t g_chord_hold;  /* chord buttons hidden until let go */
static uint32_t g_dpad_hold;   /* the d-pad, hidden from MENU's press */
static int      g_hold;        /* the ramp running: 1 fast forward, -1 rewind */
static uint64_t g_hold_t0;
static bool     g_rw_ended;

void rg_hotkeys_reset(uint32_t held)
{
	g_prev       = held;
	g_sel        = (held & B(SELECT)) ? SEL_GAME : SEL_UP;
	g_tap        = 0;
	g_chord_hold = 0;
	g_dpad_hold  = 0;
	g_hold       = 0;
	g_rw_ended   = false;
}

void rg_hotkeys_rewind_ended(void) { g_rw_ended = true; }

static void hold_start(int which, uint64_t now_us)
{
	g_hold    = which;
	g_hold_t0 = now_us;
	if (which < 0) g_rw_ended = false;
}

void rg_hotkeys_frame(uint32_t buttons, uint64_t now_us, rg_hotkeys *out)
{
	const uint32_t pressed = buttons & ~g_prev;
	const bool sel = (buttons & B(SELECT)) != 0;

	memset(out, 0, sizeof *out);
	out->ff = 1;

	/* Select's state */
	if (!sel) {
		if (g_sel == SEL_WAIT) g_tap = RG_HK_TAP_FRAMES;   /* let go first: a press */
		g_sel = SEL_UP;
	} else if (g_sel == SEL_UP) {
		g_sel    = SEL_WAIT;
		g_sel_t0 = now_us;
		g_tap    = 0;
	}
	if ((g_sel == SEL_WAIT || g_sel == SEL_GAME) && (pressed & CHORD))
		g_sel = SEL_CHORD;
	else if (g_sel == SEL_WAIT &&
	         ((pressed & ~B(SELECT)) ||
	          now_us - g_sel_t0 >= (uint64_t)RG_HK_SELECT_MS * 1000))
		g_sel = SEL_GAME;

	if (g_sel == SEL_WAIT || g_sel == SEL_CHORD) out->hide |= B(SELECT);
	if (g_tap > 0) {
		out->give |= B(SELECT);
		g_tap--;
	}

	/* Select's chords. A chord button already held for the game when Select
	 * went down stays the game's. */
	if (g_sel == SEL_CHORD) {
		g_chord_hold |= pressed & CHORD;
		if (pressed & B(R2)) out->event = RG_HK_SAVE;
		else if (pressed & B(L2)) out->event = RG_HK_LOAD;
		/* The last pressed of R1 and L1 runs; let go, the other if held */
		if (pressed & B(R1)) {
			hold_start(1, now_us);
		} else if (pressed & B(L1)) {
			hold_start(-1, now_us);
		} else if (g_hold > 0 && !(buttons & B(R1))) {
			if (buttons & g_chord_hold & B(L1)) hold_start(-1, now_us);
			else                                g_hold = 0;
		} else if (g_hold < 0 && !(buttons & B(L1))) {
			if (buttons & g_chord_hold & B(R1)) hold_start(1, now_us);
			else                                g_hold = 0;
		}
	} else {
		g_hold = 0;
	}
	g_chord_hold &= buttons;
	out->hide |= g_chord_hold;

	if (g_hold) {
		const uint64_t t = now_us - g_hold_t0;
		const int step = t >= RG_HK_RAMP2_US ? 2 : t >= RG_HK_RAMP1_US ? 1 : 0;

		if (g_hold > 0)       out->ff = 2 + step;
		else if (!g_rw_ended) out->rw = step == 2 ? 4 : step + 1;
	}

	/* MENU with the d-pad: the d-pad is MENU's from the moment it is down,
	 * so the press doesn't reach the game, and stays hidden until let go */
	if (buttons & B(MENU)) {
		g_dpad_hold = DPAD;
		if (!out->event && (pressed & B(LEFT)))       out->event = RG_HK_SLOT_PREV;
		else if (!out->event && (pressed & B(RIGHT))) out->event = RG_HK_SLOT_NEXT;
		else if (!out->event && (pressed & B(UP)))    out->event = RG_HK_PERF_MORE;
		else if (!out->event && (pressed & B(DOWN)))  out->event = RG_HK_PERF_LESS;
		if (pressed & DPAD) out->menu_chord = true;
	} else {
		g_dpad_hold &= buttons;
	}
	out->hide |= g_dpad_hold;

	g_prev = buttons;
}

/* The game polls the pad while it runs, after this frame's check, so a chord
 * button pressed since then is held back at once rather than a frame late */
uint32_t rg_hotkeys_live_hide(uint32_t live)
{
	uint32_t hide = 0;

	if (live & B(SELECT)) hide |= live & CHORD & ~g_prev;
	if (live & B(MENU))   hide |= live & DPAD & ~g_prev;
	return hide;
}

const char *rg_hotkeys_name(int event)
{
	switch (event) {
	case RG_HK_SAVE:      return "save";
	case RG_HK_LOAD:      return "load";
	case RG_HK_SLOT_PREV: return "slot_prev";
	case RG_HK_SLOT_NEXT: return "slot_next";
	case RG_HK_PERF_MORE: return "perf_more";
	case RG_HK_PERF_LESS: return "perf_less";
	default:              return NULL;
	}
}
