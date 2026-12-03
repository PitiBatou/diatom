/* The cartridge's clock (src/rikugame_clock.c), through the real
 * diatom_save_init, tick and shutdown, with pretend cores that have a clock of
 * a given size and a battery save. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cheevos.h"
#include "diatom.h"
#include "libretro.h"
#include "rikugame_clock.h"
#include "rikugame_replay.h"
#include "rikugame_states.h"

static bool g_replay;
bool rg_replay_on(void) { return g_replay; }
bool rg_replay_holds(void) { return false; }
void rg_replay_loaded(void) { }
void diatom_cheevos_runtime_reset(void) { }
void diatom_port_log(diatom_log_level lvl, const char *msg) { (void)lvl; (void)msg; }

static const char *g_name;
static uint8_t g_rtc[128], g_sram[16];
static size_t g_rtc_n, g_sram_n;

static void info(struct retro_system_info *si) { si->library_name = g_name; si->library_version = "1"; }
static size_t msize(unsigned id) { return id == RETRO_MEMORY_RTC ? g_rtc_n : id == RETRO_MEMORY_SAVE_RAM ? g_sram_n : 0; }
static void *mdata(unsigned id)
{
	if (id == RETRO_MEMORY_RTC) return g_rtc_n ? g_rtc : NULL;
	return id == RETRO_MEMORY_SAVE_RAM && g_sram_n ? g_sram : NULL;
}

static diatom_core core = { .get_system_info = info, .get_memory_size = msize, .get_memory_data = mdata };
static const char *dir;
static int fails;

#define CHECK(what, cond) do { if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)

static void start(const char *name, size_t rtc, size_t sram)
{
	g_name = name;
	g_rtc_n = rtc;
	g_sram_n = sram;
	memset(g_rtc, 0, sizeof g_rtc);
	memset(g_sram, 0, sizeof g_sram);
	diatom_save_init(&core, dir, "/roms/Gold (USA).zip");
}

static long file(const char *name, uint8_t *out)
{
	char p[1024];
	FILE *f;
	long n;

	snprintf(p, sizeof p, "%s/%s", dir, name);
	if (!(f = fopen(p, "rb"))) return -1;
	n = (long)fread(out, 1, 128, f);
	fclose(f);
	return n;
}

int main(int argc, char **argv)
{
	uint8_t b[128];
	int i;

	(void)argc;
	dir = argv[1];

	/* No file, and a clock the core never set: none is made */
	start("Gambatte", 8, 16);
	CHECK("nothing read", !rg_clock_read());
	diatom_save_shutdown();
	CHECK("no blank file", file("Gold (USA).rtc", b) == -1);

	/* Gambatte's is written at the end and read at the next start */
	start("Gambatte", 8, 16);
	memset(g_rtc, 0x11, 8);
	diatom_save_shutdown();
	CHECK("Gambatte's 8 bytes", file("Gold (USA).rtc", b) == 8 && b[0] == 0x11 && b[7] == 0x11);
	start("Gambatte", 8, 16);
	CHECK("read back", rg_clock_read() && g_rtc[0] == 0x11 && g_rtc[7] == 0x11);
	diatom_save_shutdown();
	CHECK("nothing read after the game", !rg_clock_read());

	/* armGBA reads them with the rest blank, and writes its 80 */
	start("armGBA", 80, 16);
	CHECK("armGBA reads Gambatte's", rg_clock_read() && g_rtc[7] == 0x11 && g_rtc[8] == 0 && g_rtc[79] == 0);
	for (i = 0; i < 80; i++) g_rtc[i] = (uint8_t)(0x20 + i);
	diatom_save_shutdown();
	CHECK("armGBA's 80 bytes", file("Gold (USA).rtc", b) == 80 && b[79] == 0x20 + 79);

	/* Gambatte takes the first 8. Its clock unchanged, the 80 stay */
	start("Gambatte", 8, 16);
	CHECK("Gambatte reads armGBA's start", rg_clock_read() && g_rtc[0] == 0x20 && g_rtc[7] == 0x27);
	diatom_save_shutdown();
	CHECK("unchanged, the 80 stay", file("Gold (USA).rtc", b) == 80);
	start("Gambatte", 8, 16);
	g_rtc[0] = 0x99;
	diatom_save_shutdown();
	CHECK("changed, Gambatte's 8", file("Gold (USA).rtc", b) == 8 && b[0] == 0x99);

	/* Written with the battery save, before the end */
	start("armGBA", 80, 16);
	memset(g_rtc, 0x55, 80);
	g_sram[0] = 1;
	usleep(1100000);
	diatom_save_tick();
	for (i = 0; i < 100 && file("Gold (USA).rtc", b) != 80; i++) usleep(10000);
	CHECK("written with the battery save", file("Gold (USA).rtc", b) == 80 && b[0] == 0x55);
	diatom_save_shutdown();

	/* The SNES cores keep their own, as the layouts differ */
	start("Snes9x", 20, 16);
	CHECK("not the Game Boy's", !rg_clock_read());
	memset(g_rtc, 0x66, 20);
	diatom_save_shutdown();
	start("armSNES", 16, 16);
	CHECK("not Snes9x's", !rg_clock_read());
	memset(g_rtc, 0x77, 16);
	diatom_save_shutdown();
	CHECK("Snes9x's stays", file("Gold (USA).Snes9x.rtc", b) == 20 && b[0] == 0x66);
	CHECK("armSNES's beside it", file("Gold (USA).armSNES.rtc", b) == 16 && b[0] == 0x77);
	CHECK("the Game Boy's stays", file("Gold (USA).rtc", b) == 80);

	/* A game with a clock and no battery save */
	start("Snes9x", 20, 0);
	CHECK("read with no battery", rg_clock_read() && g_rtc[0] == 0x66);
	g_rtc[0] = 0x67;
	diatom_save_shutdown();
	CHECK("written with no battery", file("Gold (USA).Snes9x.rtc", b) == 20 && b[0] == 0x67);

	/* No clock; a replay */
	start("Snes9x", 0, 16);
	CHECK("no clock", !rg_clock_read());
	diatom_save_shutdown();
	g_replay = true;
	start("Gambatte", 8, 16);
	CHECK("a replay reads none", !rg_clock_read());
	g_rtc[0] = 1;
	diatom_save_shutdown();
	CHECK("a replay writes none", file("Gold (USA).rtc", b) == 80);

	printf(fails ? "clock: %d failed\n" : "clock: all passed\n", fails);
	return fails != 0;
}
