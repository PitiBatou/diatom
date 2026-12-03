/* Save states kept apart by core (src/rikugame_states.c), through the real
 * diatom_state_save and diatom_state_load, with pretend cores whose whole
 * state is one byte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cheevos.h"
#include "diatom.h"
#include "rikugame_replay.h"
#include "rikugame_states.h"

/* What src/save.c asks of the rest of diatom */
bool rg_replay_on(void) { return false; }
bool rg_replay_holds(void) { return false; }
void rg_replay_loaded(void) { }
void diatom_cheevos_runtime_reset(void) { }
void diatom_port_log(diatom_log_level lvl, const char *msg) { (void)lvl; (void)msg; }

static const char *g_name, *g_version;
static uint8_t g_byte;

static void info(struct retro_system_info *si)
{
	si->library_name = g_name;
	si->library_version = g_version;
}
static size_t size(void) { return 1; }
static bool ser(void *p, size_t n) { (void)n; *(uint8_t *)p = g_byte; return true; }
static bool unser(const void *p, size_t n) { (void)n; g_byte = *(const uint8_t *)p; return true; }

static diatom_core core = { .get_system_info = info, .serialize_size = size,
                            .serialize = ser, .unserialize = unser };
static int fails;
static char root[512];

#define CHECK(what, cond) do { if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static const char *at(const char *rel)
{
	static char b[8][1024];
	static int i;

	i = (i + 1) % 8;
	snprintf(b[i], sizeof b[i], "%s/%s", root, rel);
	return b[i];
}
static void play(const char *name, const char *version) { g_name = name; g_version = version; }
static bool there(const char *rel) { return access(at(rel), F_OK) == 0; }
static void save(const char *rel, uint8_t v) { g_byte = v; CHECK(rel, diatom_state_save(&core, at(rel))); }
/* The byte the state loads, -1 when it is refused or absent */
static int load(const char *rel) { g_byte = 0; return diatom_state_load(&core, at(rel)) ? g_byte : -1; }
static bool sort(void) { return rg_states_sort(&core, at("Game (USA).gb.auto.state")); }
static void text(const char *rel, const char *s)
{
	FILE *f = fopen(at(rel), "w");

	fputs(s, f);
	fclose(f);
}
static bool reads(const char *rel, const char *want)
{
	char b[32] = { 0 };
	FILE *f = fopen(at(rel), "r");

	if (!f) return false;
	if (!fgets(b, sizeof b, f)) b[0] = '\0';
	fclose(f);
	return !strcmp(b, want);
}

int main(int argc, char **argv)
{
	snprintf(root, sizeof root, "%s/states-XXXXXX", argc > 1 ? argv[1] : "/tmp");
	if (!mkdtemp(root)) return 1;

	/* One core alone: nothing moves, no folder appears */
	play("Gambatte", "v0.5.0");
	save("Game (USA).gb.auto.state", 1); text("Game (USA).gb.auto.bmp", "gam-auto");
	save("Game (USA).gb.3.state", 3);    text("Game (USA).gb.3.bmp", "gam-3");
	save("Game (USA).gb2.auto.state", 9);
	CHECK("own states stay", !sort());
	CHECK("no folder made", !there("cores"));

	/* The other edition: every slot of this game moves, no other game's */
	play("armGBA", "1.0/a:b.");
	CHECK("foreign states move", sort());
	CHECK("auto is empty", !there("Game (USA).gb.auto.state") && !there("Game (USA).gb.auto.bmp"));
	CHECK("kept by core", there("cores/Gambatte v0.5.0/Game (USA).gb.3.state"));
	CHECK("with its picture", reads("cores/Gambatte v0.5.0/Game (USA).gb.3.bmp", "gam-3"));
	CHECK("another game's stays", there("Game (USA).gb2.auto.state"));
	CHECK("sorted once", !sort());
	save("Game (USA).gb.auto.state", 11); text("Game (USA).gb.auto.bmp", "arm-auto");

	/* And back: each core finds its own */
	play("Gambatte", "v0.5.0");
	CHECK("back", sort());
	CHECK("auto is Gambatte's", load("Game (USA).gb.auto.state") == 1);
	CHECK("and its picture", reads("Game (USA).gb.auto.bmp", "gam-auto"));
	CHECK("slot 3 too", load("Game (USA).gb.3.state") == 3);
	CHECK("a FAT name", there("cores/armGBA 1.0_a_b/Game (USA).gb.auto.state"));
	save("Game (USA).gb.auto.state", 2);
	play("armGBA", "1.0/a:b.");
	sort();
	CHECK("armGBA's again", load("Game (USA).gb.auto.state") == 11);
	CHECK("not Gambatte's slot 3", !there("Game (USA).gb.3.state"));
	play("Gambatte", "v0.5.0");
	sort();
	CHECK("the newer Gambatte state", load("Game (USA).gb.auto.state") == 2);

	/* Another version of the same core is another core, as a load has it */
	play("Gambatte", "v0.6.0");
	sort();
	CHECK("a new version starts empty", !there("Game (USA).gb.auto.state"));
	play("Gambatte", "v0.5.0");
	sort();
	CHECK("the old one has its states", load("Game (USA).gb.auto.state") == 2);

	/* A power cut after the picture, before the state: the next start ends it */
	play("armGBA", "1.0/a:b.");
	CHECK("cut", !rename(at("Game (USA).gb.auto.bmp"), at("cores/Gambatte v0.5.0/Game (USA).gb.auto.bmp")));
	sort();
	play("Gambatte", "v0.5.0");
	sort();
	CHECK("state and picture whole", load("Game (USA).gb.auto.state") == 2 && reads("Game (USA).gb.auto.bmp", "gam-auto"));

	/* A full slot keeps its state; this core's one kept aside waits */
	CHECK("copy", !rename(at("Game (USA).gb.3.state"), at("cores/Gambatte v0.5.0/Game (USA).gb.3.state")));
	save("Game (USA).gb.3.state", 33);
	CHECK("a full slot is left", !sort() && load("Game (USA).gb.3.state") == 33);

	/* What is no diatom state, and any path not an auto state's, is left alone */
	text("Game (USA).gb.4.state", "not a state");
	CHECK("not a state", !sort() && reads("Game (USA).gb.4.state", "not a state"));
	play("armGBA", "1.0/a:b.");
	CHECK("no path", !rg_states_sort(&core, NULL));
	CHECK("other path", !rg_states_sort(&core, at("Game (USA).gb.3.state")));
	CHECK("bare name", !rg_states_sort(&core, "Game.auto.state"));

	if (!fails) printf("ok: save states kept apart by core, and back\n");
	return fails != 0;
}
