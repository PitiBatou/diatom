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
 * Players, press to claim (Bap, 2026-11-08; RECORDS.md, Local multiplayer),
 * where the includer defines ARCS_PADS_CLAIM (diatom's port, which feeds the
 * game): the built-in controls are player 1; the first external pad pressed
 * joins player 1, so one person picks up any pad and plays; the next claims
 * player 2, then 3, then 4. A pad that goes keeps its player for the session,
 * found again by name and GUID when it comes back. Reassign forgets them all
 * and the pads claim again in the order pressed. Home or Guide on any pad is
 * MENU. The players are written to PADS_FILE, for the launcher's Controllers
 * page, whose Reassign asks each player's pad for Start in turn
 * (pads_take_pressed, on its side) and hands the result over in PADS_ASSIGN, read within a second of
 * the game running again.
 *
 * Without ARCS_PADS_CLAIM (TortOS, at the shelf and in its menus) every pad is
 * player 1, combined, as before. */
#ifndef ARCS_PADS_H
#define ARCS_PADS_H

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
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

#define PADS_PLAYERS  4
#define PADS_FILE     "/tmp/arcs-pads"
#define PADS_ASSIGN   "/tmp/arcs-pads-assign"
/* Players whose controller went in a game, a number a line, for the launcher
 * to say so when the game stops for it (pads_take_lost) */
#define PADS_LOST     "/tmp/arcs-pads-lost"
#define PADS_KEY      96

static struct {
	SDL_GameController *pad[PADS_MAX];
	SDL_JoystickID      id[PADS_MAX];
	char                key[PADS_MAX][PADS_KEY];   /* GUID and name */
	int                 player[PADS_MAX];          /* 0-3, or -1: not claimed */
	char                claim[PADS_PLAYERS][PADS_KEY]; /* who has each, gone or not */
	uint32_t            held;     /* bits of P_*, player 1's pads together */
	uint32_t            bits[PADS_PLAYERS];        /* bits of P_*, players 2-4 */
	uint32_t            last[PADS_MAX];            /* each pad's, at the last look */
	int                 pressed;                   /* a pad just pressed, or -1 */
	bool                lost;                      /* a player's pad just went */
	bool                quiet;                     /* settling after a pause: no "lost" */
	bool                went;     /* a pad went during this poll: what it held lets go */
	char                gone[PADS_KEY];            /* the last pad gone, for the launcher */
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
	g_pads.pressed = -1;
	g_pads.on = true;
}

static int pads_slot(SDL_JoystickID id)
{
	int k;

	for (k = 0; k < PADS_MAX; k++)
		if (g_pads.pad[k] && g_pads.id[k] == id) return k;
	return -1;
}

/* A pad's key: its GUID, the kernel's unique id for it where it has one (a
 * Bluetooth pad's address, a USB serial number), a space, its name. Without
 * the id two pads of a kind (two DualShock 4s) were one key, and shared a
 * player. The id read from its evdev node (EVIOCGUNIQ), SDL's path to it. */
static void pads_key(int index, const char *guid, const char *name, char *out)
{
	char uniq[48] = "";
	const char *path = SDL_JoystickPathForIndex(index);
	int fd, i;

	if (path && (fd = open(path, O_RDONLY | O_CLOEXEC)) >= 0) {
		if (ioctl(fd, EVIOCGUNIQ(sizeof uniq - 1), uniq) < 0) uniq[0] = '\0';
		close(fd);
	}
	uniq[sizeof uniq - 1] = '\0';
	for (i = 0; uniq[i]; i++)             /* the key's first space is the name's */
		if (uniq[i] == ' ' || uniq[i] == '\t') uniq[i] = '_';
	snprintf(out, PADS_KEY, "%s%s%s %s", guid, uniq[0] ? "/" : "", uniq, name ? name : "");
}

/* The player a pad claimed earlier this session, by its key, or -1 */
static int pads_claimed(const char *key)
{
	int p;

	for (p = 0; p < PADS_PLAYERS; p++)
		if (g_pads.claim[p][0] && !strcmp(g_pads.claim[p], key)) return p;
	return -1;
}

/* Who is which player, for the launcher: one line a claimed player, "N<tab>
 * connected (1 or 0)<tab>key" (the GUID, a space, the name), N from 1. The key
 * lets the launcher see for itself whether the pad is there while the game is
 * paused and this side looks at nothing. Only where players are claimed. */
static void pads_write(void)
{
#ifdef ARCS_PADS_CLAIM
	FILE *f = fopen(PADS_FILE ".new", "w");
	int p, k;

	if (!f) return;
	for (p = 0; p < PADS_PLAYERS; p++) {
		int there = 0;

		if (!g_pads.claim[p][0] || !strcmp(g_pads.claim[p], "-")) continue;
		for (k = 0; k < PADS_MAX; k++)
			if (g_pads.pad[k] && g_pads.player[k] == p) there = 1;
		fprintf(f, "%d\t%d\t%s\n", p + 1, there, g_pads.claim[p]);
	}
	fclose(f);
	rename(PADS_FILE ".new", PADS_FILE);
#endif
}

#ifdef ARCS_PADS_CLAIM
/* The launcher's Reassign: who is which player now, a line each, "N<tab>key"
 * (N from 1; player 1 with no key is the device's own controls alone). Every
 * claim before it is forgotten, and pads not in it claim when pressed. */
static void pads_assign(FILE *f)
{
	char line[PADS_KEY + 16];
	int k, p;

	memset(g_pads.claim, 0, sizeof g_pads.claim);
	while (fgets(line, sizeof line, f)) {
		char *tab = strchr(line, '\t');

		line[strcspn(line, "\n")] = '\0';
		if (!tab || (p = atoi(line)) < 1 || p > PADS_PLAYERS || !tab[1]) continue;
		if (pads_claimed(tab + 1) >= 0) continue;    /* one player a pad */
		snprintf(g_pads.claim[p - 1], PADS_KEY, "%s", tab + 1);
	}
	/* Player 1 taken even when nobody joins it, so a pad pressed later is
	 * player 2, not a second hand on player 1 */
	if (!g_pads.claim[0][0]) snprintf(g_pads.claim[0], PADS_KEY, "-");
	for (k = 0; k < PADS_MAX; k++)
		g_pads.player[k] = g_pads.pad[k] ? pads_claimed(g_pads.key[k]) : -1;
	fprintf(stderr, "pads: players reassigned by the launcher\n");
	pads_write();
}

/* A pad pressed for the first time: player 1 if no pad has joined it, else the
 * first free of 2 to 4; none when all four are taken */
static void pads_claim(int k)
{
	int p;

	/* One player a pad: a pad found twice (a Bluetooth pad reconnecting can
	 * be open twice for a moment, old and new) takes the one it has, never a
	 * second (2026-11-08, a DualShock 4 on players 2 and 3) */
	if ((p = pads_claimed(g_pads.key[k])) >= 0) {
		g_pads.player[k] = p;
		return;
	}
	for (p = 0; p < PADS_PLAYERS && g_pads.claim[p][0]; p++) { }
	if (p == PADS_PLAYERS) return;
	g_pads.player[k] = p;
	snprintf(g_pads.claim[p], PADS_KEY, "%s", g_pads.key[k]);
	fprintf(stderr, "pads: %s claims player %d\n",
	        SDL_GameControllerName(g_pads.pad[k]), p + 1);
	pads_write();
}
#endif

/* A pad gone: closed, its player kept for when it comes back; a player's
 * noted (PADS_LOST) for the launcher to say whose, and the game to stop */
static void pads_gone(int k)
{
	fprintf(stderr, "pads: %s gone\n", SDL_GameControllerName(g_pads.pad[k]));
	g_pads.went = true;
	/* Not one that went during a game: its page said so already */
	if (!g_pads.quiet) snprintf(g_pads.gone, sizeof g_pads.gone, "%s", g_pads.key[k]);
#ifdef ARCS_PADS_CLAIM
	/* Not one that went while the game was paused: the launcher's menu was
	 * up and showed it, and saying so on resume was a stale report of a
	 * pad since reassigned (2026-11-08) */
	if (g_pads.player[k] >= 0 && !g_pads.quiet) {
		FILE *f = fopen(PADS_LOST, "a");

		if (f) {
			fprintf(f, "%d\n", g_pads.player[k] + 1);
			fclose(f);
		}
		g_pads.lost = true;
	}
#endif
	SDL_GameControllerClose(g_pads.pad[k]);
	g_pads.pad[k] = NULL;
	g_pads.last[k] = 0;
	pads_write();        /* its claim stays, its pad shows gone */
}

/* Open any pad not open yet; close any gone. Looked for once a second: the
 * frames between cost a pass over a short list. */
static void pads_scan(void)
{
	int i, k, n = SDL_NumJoysticks();

	for (k = 0; k < PADS_MAX; k++)
		if (g_pads.pad[k] && !SDL_GameControllerGetAttached(g_pads.pad[k])) pads_gone(k);
	for (i = 0; i < n; i++) {
		const char *name = SDL_JoystickNameForIndex(i);
		SDL_GameController *c;
		char guid[33];

		if (pads_slot(SDL_JoystickGetDeviceInstanceID(i)) >= 0) continue;
		if (name && !strcmp(name, PADS_BUILTIN)) continue;
		/* A pad's other halves, which SDL lists as pads of their own: a
		 * DualShock 4's or DualSense's motion sensors and touchpad (two
		 * entries for each DS4, 2026-11-08), no buttons, not a controller */
		if (name && (strstr(name, "Motion Sensors") || strstr(name, "Touchpad")))
			continue;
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
		pads_key(i, guid, name, g_pads.key[k]);
		g_pads.player[k] = pads_claimed(g_pads.key[k]);
		{
			/* Which layout SDL took: a wrong one shows here */
			char *m = SDL_GameControllerMapping(c);

			fprintf(stderr, "pads: %s (%s), %s, layout %s\n",
			        SDL_GameControllerName(c), guid,
			        g_pads.player[k] >= 0 ? "back to its player" : "not claimed yet",
			        m ? m : "?");
			SDL_free(m);
		}
		pads_write();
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

/* Player 1's buttons from the external pads, and players 2 to 4's into
 * g_pads.bits; claiming as pads are first pressed. MENU from any pad. */
static uint32_t pads_gather(void)
{
	uint32_t now = 0, s;
	int k, p;

	for (p = 0; p < PADS_PLAYERS; p++) g_pads.bits[p] = 0;
	for (k = 0; k < PADS_MAX; k++) {
		if (!g_pads.pad[k]) continue;
		/* Gone between two looks: noted now, before the release of what
		 * it held reaches the game (a DualShock 4 switched off by holding
		 * PS lets go of MENU as it goes) */
		if (!SDL_GameControllerGetAttached(g_pads.pad[k])) { pads_gone(k); continue; }
		s = pads_read(g_pads.pad[k]);
		/* Start, newly pressed: Reassign asks each player's controller for it */
		if (s & ~g_pads.last[k] & (1u << P_START)) g_pads.pressed = k;
		g_pads.last[k] = s;
#ifdef ARCS_PADS_CLAIM
		if (g_pads.player[k] < 0 && s) pads_claim(k);
		p = g_pads.player[k];
		if (p < 0) continue;
		now |= s & (1u << P_MODE);
		if (p == 0) now |= s;
		else        g_pads.bits[p] |= s & ~(1u << P_MODE);
#else
		now |= s;
#endif
	}
	return now;
}

/* The pad whose Start was pressed since the last call, its key and name (the
 * launcher's Reassign asks each player's in turn); false when none was */
static inline bool pads_take_pressed(char *key, size_t kn, char *name, size_t nn)
{
	int k = g_pads.pressed;

	g_pads.pressed = -1;
	if (k < 0 || !g_pads.pad[k]) return false;
	snprintf(key, kn, "%s", g_pads.key[k]);
	snprintf(name, nn, "%s", SDL_GameControllerName(g_pads.pad[k]));
	return true;
}

/* Whether a player's pad went since the last call: the game is to stop */
static inline bool pads_take_lost(void)
{
	bool l = g_pads.lost;

	g_pads.lost = false;
	return l;
}

/* Whether a pad with this key (GUID and name) is connected now */
static inline bool pads_has_key(const char *key)
{
	int k;

	for (k = 0; k < PADS_MAX; k++)
		if (g_pads.pad[k] && !strcmp(g_pads.key[k], key)) return true;
	return false;
}

/* How many pads are connected now */
static inline int pads_connected(void)
{
	int k, n = 0;

	for (k = 0; k < PADS_MAX; k++)
		if (g_pads.pad[k]) n++;
	return n;
}

/* Players 2 to 4's buttons (player 1 to 3 here), as bits of P_* */
static inline uint32_t pads_player(int player)
{
	return player > 0 && player < PADS_PLAYERS ? g_pads.bits[player] : 0;
}

/* Each press and release since the last call, as key events the built-in
 * pad would send (EV_KEY, value 1 or 0), into `out`; returns how many. */
static int pads_poll(struct input_event *out, int max)
{
	uint32_t now, diff;
	long t;
	int n = 0, p;

	if (!g_pads.on) return 0;
	g_pads.went = false;
	SDL_GameControllerUpdate();
	if ((t = pads_now_ms()) >= g_pads.next_ms) {
		g_pads.next_ms = t + 1000;
#ifdef ARCS_PADS_CLAIM
		{
			FILE *f = fopen(PADS_ASSIGN, "r");

			if (f) {
				pads_assign(f);
				fclose(f);
				remove(PADS_ASSIGN);
			}
		}
#endif
		pads_scan();
	}
	now = pads_gather();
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
	if (!g_pads.on) return;
	SDL_GameControllerUpdate();
	g_pads.quiet = true;           /* what went meanwhile, the menu showed */
	g_pads.held = pads_gather();
	g_pads.quiet = false;
	g_pads.lost = false;
}

#endif
