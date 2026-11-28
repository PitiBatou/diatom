/* A game's discs (src/rikugame_disc.h) against a made-up core with three:
 *
 *     make check-discs
 *
 * The disc wished for before a load reaches set_initial_image; DISCS reports
 * the discs once the game runs; a choice opens the tray, puts the disc in and
 * closes the tray after RG_DISC_TRAY_US of play, not of menu; the end of a
 * game closes a tray left open; each core keeps the interface it declared. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "diatom.h"
#include "libretro.h"
#include "rikugame_disc.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL: " __VA_ARGS__); printf("\n        at line %d: %s\n", __LINE__, #c); failures++; } } while (0)

/* What the launcher would read */
static char g_sent[8][256];
static int  g_nsent;

void diatom_proto_send(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	if (g_nsent < 8) vsnprintf(g_sent[g_nsent++], sizeof g_sent[0], fmt, ap);
	va_end(ap);
}

bool rg_replay_holds(void) { return false; }

static const char *last(void) { return g_nsent ? g_sent[g_nsent - 1] : ""; }

/* The made-up core */
static unsigned g_n = 3, g_index;
static bool     g_ejected;
static int      g_eject_calls, g_initial = -1;
static char     g_initial_path[256];

static bool set_eject(bool e) { g_ejected = e; g_eject_calls++; return true; }
static bool get_eject(void) { return g_ejected; }
static unsigned get_index(void) { return g_index; }
static bool set_index(unsigned i) { if (!g_ejected || i >= g_n) return false; g_index = i; return true; }
static unsigned get_num(void) { return g_n; }
static bool set_initial(unsigned i, const char *p) { g_initial = (int)i; snprintf(g_initial_path, sizeof g_initial_path, "%s", p); return true; }
static bool get_path(unsigned i, char *s, size_t n) { snprintf(s, n, "/roms/Game (Disc %u).chd", i + 1); return true; }

int main(void)
{
	static char core_a, core_b;   /* two cores, by their addresses */
	struct retro_disk_control_ext_callback ext = {
		.set_eject_state = set_eject, .get_eject_state = get_eject,
		.get_image_index = get_index, .set_image_index = set_index,
		.get_num_images = get_num, .set_initial_image = set_initial,
		.get_image_path = get_path,
	};
	struct retro_disk_control_callback old = {
		.set_eject_state = set_eject, .get_eject_state = get_eject,
		.get_image_index = get_index, .set_image_index = set_index,
		.get_num_images = get_num,
	};

	printf("discs: a game on three discs\n");

	/* Core A declares the new interface at retro_init */
	rg_disc_bind(&core_a);
	rg_disc_control(&ext, true);

	/* The launcher's wish arrives before RUN; the core is told before the load */
	rg_disc_set(2, "/roms/Game (Disc 3).chd");
	CHECK(g_initial == -1, "set_initial_image called before the load");
	rg_disc_before_load();
	CHECK(g_initial == 2 && !strcmp(g_initial_path, "/roms/Game (Disc 3).chd"),
	      "the starting disc did not reach the core (%d, %s)", g_initial, g_initial_path);
	g_index = 2;   /* as the core would, from the wish */

	/* The game runs: DISCS */
	rg_disc_started();
	CHECK(!strcmp(last(), "DISCS\tcount=3\tindex=2\tpath=/roms/Game (Disc 3).chd"), "start: %s", last());

	/* A wish is spent by one load */
	g_initial = -1;
	rg_disc_before_load();
	CHECK(g_initial == -1, "a wish applied to a second load");

	/* Disc 1 chosen in the menu: tray open, disc in, closing after a second of play */
	g_eject_calls = 0;
	rg_disc_set(0, "");
	CHECK(g_index == 0 && g_ejected, "disc 1 not in, or the tray not open");
	CHECK(!strcmp(last(), "DISCS\tcount=3\tindex=0\tpath=/roms/Game (Disc 1).chd"), "after: %s", last());
	{
		uint64_t t = 5000000, played = 0;   /* the first turn after RESUME */

		rg_disc_tick(t);
		/* 0.3 s of play, then the menu again for 5 s: its time is no play */
		for (; played < 300000; played += 10000) rg_disc_tick(t += 10000);
		rg_disc_tick(t += 5000000);
		played += RG_DISC_TURN_MAX_US;
		CHECK(g_ejected, "the tray closed during the menu");
		for (; played < RG_DISC_TRAY_US - 10000; played += 10000) rg_disc_tick(t += 10000);
		CHECK(g_ejected, "the tray closed before its time");
		rg_disc_tick(t += 10000);
		CHECK(!g_ejected && g_eject_calls == 2, "the tray did not close (%d calls)", g_eject_calls);
	}

	/* The same disc again: nothing moves */
	g_eject_calls = 0;
	rg_disc_set(0, "");
	CHECK(g_eject_calls == 0, "the tray opened for the disc already in");

	/* Out of range: nothing moves, DISCS says what is in */
	rg_disc_set(7, "");
	CHECK(g_index == 0 && g_eject_calls == 0, "disc 8 of 3 accepted");

	/* The game ends with the tray open: it closes */
	rg_disc_set(1, "");
	CHECK(g_ejected, "tray not open");
	rg_disc_reset();
	CHECK(!g_ejected, "a game ended with the tray open");

	/* Between games, DISC says one disc (there is no game) */
	g_nsent = 0;
	rg_disc_emit();
	CHECK(!strcmp(last(), "DISCS\tcount=0"), "between games: %s", last());

	/* Core B declares nothing; core A keeps its own */
	rg_disc_bind(&core_b);
	rg_disc_started();
	rg_disc_emit();
	CHECK(!strcmp(last(), "DISCS\tcount=0"), "core B has A's discs: %s", last());
	rg_disc_reset();
	rg_disc_bind(&core_a);
	rg_disc_started();
	CHECK(!strncmp(last(), "DISCS\tcount=3", 13), "core A lost its interface: %s", last());
	rg_disc_reset();

	/* The old interface: swaps work, no starting disc, no path */
	rg_disc_bind(&core_b);
	rg_disc_control(&old, false);
	g_initial = -1;
	rg_disc_set(1, "/roms/Game (Disc 2).chd");
	rg_disc_before_load();
	CHECK(g_initial == -1, "the old interface has no set_initial_image");
	rg_disc_started();
	rg_disc_set(2, "");
	CHECK(g_index == 2 && !strcmp(last(), "DISCS\tcount=3\tindex=2\tpath="), "old interface: %s", last());
	rg_disc_reset();

	/* One disc: nothing said at the start */
	g_n = 1;
	g_index = 0;
	g_nsent = 0;
	rg_disc_started();
	CHECK(g_nsent == 0, "a one-disc game reported discs: %s", last());
	rg_disc_reset();

	if (failures) { printf("%d failed\n", failures); return 1; }
	printf("ok: starting disc, swap, tray after a second of play, one interface a core\n");
	return 0;
}
