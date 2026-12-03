/* A cartridge's clock. See src/rikugame_clock.h. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "libretro.h"
#include "rikugame_clock.h"
#include "rikugame_replay.h"

#define CLOCK_MAX 256   /* armGBA's, the largest, is 80 */

static char     g_path[1280];
static uint8_t *g_mem;                /* the core's; NULL with no clock */
static size_t   g_size;
static bool     g_read, g_staged;
static uint8_t  g_next[CLOCK_MAX];    /* for the writer thread */
static uint8_t  g_kept[CLOCK_MAX];    /* what the file holds */
static size_t   g_kept_n;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;

static void say(const char *what)
{
	char b[1400];

	snprintf(b, sizeof b, "clock: %s %s", what, g_path);
	diatom_port_log(DIATOM_LOG_INFO, b);
}

/* The Game Boy cores' files read each other: the clock's start comes first */
static bool shared(const char *core)
{
	return !strcmp(core, "Gambatte") || !strcmp(core, "armGBA");
}

static bool blank(const uint8_t *p, size_t n)
{
	while (n && !*p) { p++; n--; }
	return !n;
}

void rg_clock_stop(void)
{
	g_mem = NULL;
	g_size = g_kept_n = 0;
	g_read = g_staged = false;
}

void rg_clock_start(diatom_core *c, const char *save_dir, const char *rom_path)
{
	struct retro_system_info si = { 0 };
	const char *base, *dot, *core, *p;
	char own[80] = "";
	size_t n = 0;
	FILE *f;

	rg_clock_stop();
	if (!c->get_memory_data || !c->get_memory_size || !c->get_system_info || !rom_path) return;
	if (rg_replay_on()) return;
	g_size = c->get_memory_size(RETRO_MEMORY_RTC);
	g_mem  = c->get_memory_data(RETRO_MEMORY_RTC);
	if (!g_mem || !g_size || g_size > CLOCK_MAX) { rg_clock_stop(); return; }

	c->get_system_info(&si);
	core = si.library_name ? si.library_name : "core";
	if (!shared(core)) {
		own[n++] = '.';
		for (p = core; *p && n < sizeof own - 1; p++)
			own[n++] = strchr("\\/:*?\"<>|", *p) ? '_' : *p;
		own[n] = '\0';
	}
	base = strrchr(rom_path, '/');
	base = base ? base + 1 : rom_path;
	dot  = strrchr(base, '.');
	snprintf(g_path, sizeof g_path, "%s/%.*s%s.rtc", save_dir ? save_dir : ".",
	         dot ? (int)(dot - base) : (int)strlen(base), base, own);

	if (!(f = fopen(g_path, "rb"))) return;
	g_kept_n = fread(g_kept, 1, sizeof g_kept, f);
	fclose(f);
	/* A shorter file leaves the rest blank, which armGBA takes as Gambatte's */
	n = g_kept_n < g_size ? g_kept_n : g_size;
	if (n < 8 || (n != g_size && !shared(core)) || blank(g_kept, n)) { say("not used:"); return; }
	memset(g_mem, 0, g_size);
	memcpy(g_mem, g_kept, n);
	g_read = true;
	say("read from");
}

bool rg_clock_read(void) { return g_read; }

void rg_clock_stage(void)
{
	if (!g_mem) return;
	pthread_mutex_lock(&g_mx);
	memcpy(g_next, g_mem, g_size);
	g_staged = true;
	pthread_mutex_unlock(&g_mx);
}

/* write, fsync, rename, as src/save.c's */
static bool put(const uint8_t *p, size_t n)
{
	char tmp[1288];
	bool ok;
	int fd;

	snprintf(tmp, sizeof tmp, "%s.tmp", g_path);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return false;
	ok = write(fd, p, n) == (ssize_t)n && fsync(fd) == 0;
	if (close(fd) != 0) ok = false;
	if (ok && rename(tmp, g_path) == 0) return true;
	unlink(tmp);
	return false;
}

/* A clock still as the file began, as Gambatte's is in a game that never sets
 * it, leaves the file alone: armGBA's says more than the 8 bytes would. */
static void keep(const uint8_t *p, size_t n)
{
	if (blank(p, n) || (g_kept_n >= n && !memcmp(p, g_kept, n))) return;
	if (!put(p, n)) {
		diatom_port_log(DIATOM_LOG_ERROR, "clock: not written");
		return;
	}
	memcpy(g_kept, p, n);
	g_kept_n = n;
}

void rg_clock_write(void)
{
	uint8_t b[CLOCK_MAX];
	bool staged;

	pthread_mutex_lock(&g_mx);
	staged = g_staged;
	g_staged = false;
	memcpy(b, g_next, sizeof b);
	pthread_mutex_unlock(&g_mx);
	if (staged) keep(b, g_size);
}

void rg_clock_flush(void)
{
	if (g_mem) keep(g_mem, g_size);
}
