/* RikuGame: external controllers on the RG ARC-S, USB on the OTG port and
 * Bluetooth, as player 1 beside the built-in controls.
 *
 * The same file in diatom (port/arcs_pads.h) and TortOS
 * (src/device/arcs_pads.h): keep the two identical. Included once, by the
 * ARC-S's device file, which is why it holds the code and not only names.
 *
 * SDL's game controller layer finds the pads, without udev (inotify on
 * /dev/input), and reads them by what a button is: its own layouts for
 * hundreds of pads, an automatic one for any the kernel names (xpad,
 * hid-playstation, hid-nintendo), and the community list's for the rest
 * (res/controllers/gamecontrollerdb.txt, named by SDL_GAMECONTROLLERCONFIG_FILE
 * in launch.sh), then ours, which corrects it (rikugame.txt beside it). Each change comes back as the
 * key the built-in pad would send for it, so everything after (the maps,
 * MENU and its chords, volume and brightness under MENU) is the built-in
 * pad's, unchanged. By position, as the ARC's own caps are: bottom is B,
 * right A, left Y, top X, whatever the pad prints on them. Home or Guide is
 * MODE (MENU); the left stick is the d-pad too; the triggers are L2 and R2;
 * the stick clicks Z and C, the ARC's L3 and R3.
 *
 * Every pad is player 1, the built-in controls too: pick one up and press,
 * put it down and go back to the handheld. Several pads combine. Who is
 * which player, for local multiplayer, is for later: press-to-claim (Bap,
 * 2026-11-07). */
#ifndef ARCS_PADS_H
#define ARCS_PADS_H

#include <linux/input.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL.h>

#define PADS_MAX 8
/* The built-in controls, which the device file reads itself */
#define PADS_BUILTIN "rg_arc_joypad"
/* A stick or trigger past half way is pressed */
#define PADS_PRESS 16384

/* What a pad can press, as the built-in pad's kernel codes */
enum { P_UP, P_DOWN, P_LEFT, P_RIGHT, P_SOUTH, P_EAST, P_WEST, P_NORTH, P_TL,
       P_TR, P_TL2, P_TR2, P_SELECT, P_START, P_MODE, P_THUMBL, P_THUMBR, P_N };
static const uint16_t pads_code[P_N] = {
	BTN_DPAD_UP, BTN_DPAD_DOWN, BTN_DPAD_LEFT, BTN_DPAD_RIGHT,
	BTN_SOUTH, BTN_EAST, BTN_WEST, BTN_NORTH, BTN_TL, BTN_TR, BTN_TL2,
	BTN_TR2, BTN_SELECT, BTN_START, BTN_MODE,
	BTN_Z, BTN_C,      /* the ARC's L3 and R3 */
};

static struct {
	SDL_GameController *pad[PADS_MAX];
	SDL_JoystickID      id[PADS_MAX];
	uint32_t            held;     /* bits of P_*, all pads together */
	bool                on;
	long                next_ms;  /* the next look for a new pad */
} g_pads;

static long pads_now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* The layouts in one file, said in the log; missing is fine */
static void pads_layouts(const char *path)
{
	int n = path ? SDL_GameControllerAddMappingsFromFile(path) : -1;

	if (n >= 0) fprintf(stderr, "pads: %d layouts from %s\n", n, path);
}

/* Once, before the first pads_poll. `db` is the community list's file, or
 * NULL for the one SDL_GAMECONTROLLERCONFIG_FILE names; ours, rikugame.txt
 * in the same folder, is read after it and wins. Missing is fine (SDL's own
 * and the automatic layouts still apply).
 * SDL's signal handlers stay off: the caller has its own (diatom's
 * terminate_init found SDL's swallowing SIGTERM, 2026-08-30). */
static void pads_init(const char *db)
{
	SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
	/* By position everywhere, a Switch pad included: SDL swaps a Nintendo
	 * pad's A and B to their labels unless told */
	SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");      /* no hidraw here */
	SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
	if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
		fprintf(stderr, "pads: no controllers: %s\n", SDL_GetError());
		return;
	}
	/* Polled, not queued: nothing reads SDL's event queue for these */
	SDL_GameControllerEventState(SDL_IGNORE);
	SDL_JoystickEventState(SDL_IGNORE);
	if (!db) db = getenv("SDL_GAMECONTROLLERCONFIG_FILE");
	if (db) {
		char ours[512];
		const char *slash = strrchr(db, '/');

		pads_layouts(db);
		snprintf(ours, sizeof ours, "%.*srikugame.txt",
		         slash ? (int)(slash - db + 1) : 0, db);
		pads_layouts(ours);
	}
	g_pads.on = true;
}

static int pads_slot(SDL_JoystickID id)
{
	int k;

	for (k = 0; k < PADS_MAX; k++)
		if (g_pads.pad[k] && g_pads.id[k] == id) return k;
	return -1;
}

/* Open any pad not open yet; close any gone. Looked for once a second: the
 * frames between cost a pass over a short list. */
static void pads_scan(void)
{
	int i, k, n = SDL_NumJoysticks();

	for (k = 0; k < PADS_MAX; k++) {
		if (!g_pads.pad[k] || SDL_GameControllerGetAttached(g_pads.pad[k])) continue;
		fprintf(stderr, "pads: %s gone\n", SDL_GameControllerName(g_pads.pad[k]));
		SDL_GameControllerClose(g_pads.pad[k]);
		g_pads.pad[k] = NULL;
	}
	for (i = 0; i < n; i++) {
		const char *name = SDL_JoystickNameForIndex(i);
		SDL_GameController *c;
		char guid[33];

		if (pads_slot(SDL_JoystickGetDeviceInstanceID(i)) >= 0) continue;
		if (name && !strcmp(name, PADS_BUILTIN)) continue;
		if (!SDL_IsGameController(i)) {
			static SDL_JoystickID told = -1;

			/* Once each: a pad with no layout yet wants a line in
			 * gamecontrollerdb.txt, under this GUID */
			if (told != SDL_JoystickGetDeviceInstanceID(i)) {
				told = SDL_JoystickGetDeviceInstanceID(i);
				SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guid, sizeof guid);
				fprintf(stderr, "pads: %s (%s) has no layout\n", name ? name : "?", guid);
			}
			continue;
		}
		for (k = 0; k < PADS_MAX && g_pads.pad[k]; k++) { }
		if (k == PADS_MAX || !(c = SDL_GameControllerOpen(i))) continue;
		g_pads.pad[k] = c;
		g_pads.id[k] = SDL_JoystickGetDeviceInstanceID(i);
		SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guid, sizeof guid);
		{
			/* Which layout SDL took: a wrong one shows here */
			char *m = SDL_GameControllerMapping(c);

			fprintf(stderr, "pads: %s (%s) is player 1, layout %s\n",
			        SDL_GameControllerName(c), guid, m ? m : "?");
			SDL_free(m);
		}
	}
}

static uint32_t pads_read(SDL_GameController *c)
{
	static const struct { SDL_GameControllerButton b; int p; } map[] = {
		{ SDL_CONTROLLER_BUTTON_DPAD_UP, P_UP },
		{ SDL_CONTROLLER_BUTTON_DPAD_DOWN, P_DOWN },
		{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, P_LEFT },
		{ SDL_CONTROLLER_BUTTON_DPAD_RIGHT, P_RIGHT },
		/* SDL's A is the bottom button, B the right, X the left, Y the top */
		{ SDL_CONTROLLER_BUTTON_A, P_SOUTH }, { SDL_CONTROLLER_BUTTON_B, P_EAST },
		{ SDL_CONTROLLER_BUTTON_X, P_WEST },  { SDL_CONTROLLER_BUTTON_Y, P_NORTH },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, P_TL },
		{ SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, P_TR },
		{ SDL_CONTROLLER_BUTTON_BACK, P_SELECT },
		{ SDL_CONTROLLER_BUTTON_START, P_START },
		{ SDL_CONTROLLER_BUTTON_GUIDE, P_MODE },
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, P_THUMBL },
		{ SDL_CONTROLLER_BUTTON_RIGHTSTICK, P_THUMBR },
	};
	uint32_t s = 0;
	size_t i;
	int x = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
	int y = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY);

	for (i = 0; i < sizeof map / sizeof map[0]; i++)
		if (SDL_GameControllerGetButton(c, map[i].b)) s |= 1u << map[i].p;
	if (x < -PADS_PRESS) s |= 1u << P_LEFT;
	if (x >  PADS_PRESS) s |= 1u << P_RIGHT;
	if (y < -PADS_PRESS) s |= 1u << P_UP;
	if (y >  PADS_PRESS) s |= 1u << P_DOWN;
	if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT)  > PADS_PRESS) s |= 1u << P_TL2;
	if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > PADS_PRESS) s |= 1u << P_TR2;
	return s;
}

/* Each press and release since the last call, as key events the built-in
 * pad would send (EV_KEY, value 1 or 0), into `out`; returns how many. */
static int pads_poll(struct input_event *out, int max)
{
	uint32_t now = 0, diff;
	long t;
	int k, n = 0, p;

	if (!g_pads.on) return 0;
	SDL_GameControllerUpdate();
	if ((t = pads_now_ms()) >= g_pads.next_ms) {
		g_pads.next_ms = t + 1000;
		pads_scan();
	}
	for (k = 0; k < PADS_MAX; k++)
		if (g_pads.pad[k]) now |= pads_read(g_pads.pad[k]);
	diff = now ^ g_pads.held;
	for (p = 0; p < P_N && n < max; p++) {
		if (!(diff & (1u << p))) continue;
		memset(&out[n], 0, sizeof out[n]);
		out[n].type = EV_KEY;
		out[n].code = pads_code[p];
		out[n].value = (now >> p) & 1;
		n++;
		g_pads.held ^= 1u << p;
	}
	return n;
}

/* Forget what happened while someone else had the input (a game, for the
 * launcher): what is held now counts as already reported, so a press that
 * went to the game isn't seen again, and its release isn't seen at all. */
static void pads_flush(void)
{
	int k;

	if (!g_pads.on) return;
	SDL_GameControllerUpdate();
	g_pads.held = 0;
	for (k = 0; k < PADS_MAX; k++)
		if (g_pads.pad[k]) g_pads.held |= pads_read(g_pads.pad[k]);
}

#endif
