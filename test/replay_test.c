/* A game's play recorded and replayed (src/rikugame_replay.h) on a made-up
 * core, driven as the frame loop drives a real one:
 *
 *     make check-replay
 *
 * The core's state and picture follow everything a recording keeps: the
 * buttons it is answered at each question (before its poll and after), the
 * clock, an option, each port's device, the disc and the tray, resets and
 * loaded states, and whether it is told a frame is shown. A session is recorded through a button script, an option
 * change, a multitap, a reset, a state loaded, frames run unshown, a rewind
 * and a disc swap; the file is read for each kind of line; then a replay on
 * a core started afresh, with other options and other buttons held, must end
 * on the same frame in the same state with every picture's hash the same. A
 * recording with one button changed must be told apart, one from another
 * core refused, and a state the recorder writes must load as diatom's own. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "diatom.h"
#include "libretro.h"
#include "rikugame_disc.h"
#include "rikugame_ports.h"
#include "rikugame_replay.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL: " __VA_ARGS__); printf("\n        at line %d: %s\n", __LINE__, #c); failures++; } } while (0)

/* What the rest of diatom would give */
void diatom_proto_send(const char *fmt, ...) { (void)fmt; }
void diatom_port_log(diatom_log_level level, const char *msg) { (void)level; (void)msg; }
void diatom_cheevos_runtime_reset(void) {}
bool rg_ntsc_option(const char *key, const char *value) { (void)key; (void)value; return false; }
bool rg_lcd_option(const char *key, const char *value) { (void)key; (void)value; return false; }

/* The port: its recording, and what a replay told it */
static unsigned g_rec;
static char     g_rec_base[512];
static char     g_replay_of[256];
static long     g_res_frames = -1, g_res_compared = -1, g_res_desync = -2;

unsigned diatom_port_recording(char *base, size_t cap)
{
	if (cap) snprintf(base, cap, "%s", g_rec_base);
	return g_rec;
}

void diatom_port_replay(const char *of)
{
	snprintf(g_replay_of, sizeof g_replay_of, "%s", of ? of : "(ended)");
}

void diatom_port_replay_result(long frames, long compared, long desync)
{
	g_res_frames = frames;
	g_res_compared = compared;
	g_res_desync = desync;
}

/* ---- the made-up core --------------------------------------------------------- */

static struct { uint64_t acc; uint32_t frame, resets; } S;   /* its state */
static unsigned  c_dev[4];           /* outside the state, as a real core's ports */
static unsigned  c_disc;
static bool      c_tray;
static long long c_time;             /* the clock it last read */
static uint16_t  c_seen[4];          /* the buttons it last read */
static bool      c_shown = true;     /* whether it was told this frame is shown */

static retro_input_state_t c_input;
static void (*c_poll)(void);

static uint64_t mixin(uint64_t h, uint64_t v) { h = (h ^ v) * 0x100000001B3ull; return h ^ (h >> 31); }

static uint16_t ask(unsigned port)
{
	uint16_t m = 0;
	unsigned id;

	for (id = 0; id < 16; id++)
		if (c_input(port, RETRO_DEVICE_JOYPAD, 0, id)) m |= (uint16_t)(1u << id);
	return m;
}

static void core_run(void)
{
	const char *speed = diatom_options_get("fake_speed");
	uint16_t pix[4][8];
	unsigned p, x, y;

	S.acc = mixin(S.acc, ask(0));      /* before its poll: the frame's first buttons */
	c_poll();
	for (p = 0; p < 4; p++) S.acc = mixin(S.acc, c_seen[p] = ask(p));
	c_time = (long long)time(NULL);
	S.acc = mixin(S.acc, (uint64_t)c_time);
	S.acc = mixin(S.acc, speed ? (uint64_t)speed[0] : 0);
	for (p = 0; p < 4; p++) S.acc = mixin(S.acc, c_dev[p]);
	S.acc = mixin(S.acc, c_disc * 2 + c_tray);
	S.acc = mixin(S.acc, c_shown);
	S.frame++;
	for (y = 0; y < 4; y++)
		for (x = 0; x < 8; x++) pix[y][x] = (uint16_t)(S.acc >> ((x + y) % 48));
	rg_replay_video(pix, 8, 4, sizeof pix[0], 2);
}

static void core_reset(void) { S.acc = 99; S.resets++; }
static size_t core_size(void) { return sizeof S; }
static bool core_ser(void *d, size_t n) { if (n < sizeof S) return false; memcpy(d, &S, sizeof S); return true; }
static bool core_unser(const void *d, size_t n) { if (n < sizeof S) return false; memcpy(&S, d, sizeof S); return true; }
static void core_port(unsigned port, unsigned dev) { if (port < 4) c_dev[port] = dev; }
static const char *c_name = "Fake", *c_version = "1.0";
static void core_info(struct retro_system_info *si) { si->library_name = c_name; si->library_version = c_version; }

static bool d_set_eject(bool e) { c_tray = e; return true; }
static bool d_get_eject(void) { return c_tray; }
static unsigned d_get_index(void) { return c_disc; }
static bool d_set_index(unsigned i) { if (!c_tray || i >= 2) return false; c_disc = i; return true; }
static unsigned d_num(void) { return 2; }
static int      d_initial = -1;
static bool d_set_initial(unsigned i, const char *p) { (void)p; d_initial = (int)i; return true; }
static bool d_path(unsigned i, char *s, size_t n) { snprintf(s, n, "/roms/Fake (Disc %u).chd", i + 1); return true; }

static const struct retro_core_option_v2_definition c_defs[] = {
	{ .key = "fake_speed", .desc = "Speed", .values = { { "slow", NULL }, { "fast", NULL }, { "mid speed", NULL } },
	  .default_value = "slow" },
	{ .key = "fake_region", .desc = "Region", .values = { { "jp", NULL }, { "us", NULL } }, .default_value = "jp" },
	{ 0 }
};
static struct retro_core_options_v2 c_opts = { NULL, (struct retro_core_option_v2_definition *)c_defs };

/* ---- the frontend's side, as env.c and main.c have it ------------------------- */

static uint16_t g_pads[4];   /* what the pads hold now */

static int16_t pads_cb(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)index;
	if (device != RETRO_DEVICE_JOYPAD || port > 3 || id > 15) return 0;
	return (int16_t)((g_pads[port] >> id) & 1);
}

static int16_t input_cb(unsigned port, unsigned device, unsigned index, unsigned id)
{
	if (rg_replay_latched()) return rg_replay_input(port, device, index, id);
	return pads_cb(port, device, index, id);
}

/* The pads move at each poll: a frame's first question and its later ones differ */
static unsigned g_step;
static bool     g_garbage;   /* a replay's pads: everything held */

static void pads_move(void)
{
	g_step++;
	g_pads[0] = g_garbage ? 0xFFFF : (uint16_t)((g_step / 3) * 37 % 4096);
	g_pads[1] = g_garbage ? 0xFFFF : (uint16_t)(g_step % 11 == 0 ? 0x0100 : 0);
	g_pads[2] = g_pads[3] = g_garbage ? 0xFFFF : 0;
}

static void poll_cb(void)
{
	pads_move();
	rg_replay_polled();
}

static diatom_core g_core = {
	.path = "/cores/fake_libretro.so",
	.run = core_run, .reset = core_reset, .serialize_size = core_size, .serialize = core_ser,
	.unserialize = core_unser, .set_controller_port_device = core_port, .get_system_info = core_info,
};

/* A game loaded on the core, started afresh */
static void load(bool launcher, const char *replay)
{
	static const struct retro_disk_control_ext_callback ext = {
		.set_eject_state = d_set_eject, .get_eject_state = d_get_eject, .get_image_index = d_get_index,
		.set_image_index = d_set_index, .get_num_images = d_num, .set_initial_image = d_set_initial,
		.get_image_path = d_path,
	};
	char core[256] = "/cores/fake_libretro.so";
	int w;

	memset(&S, 0, sizeof S);
	memset(c_dev, 0, sizeof c_dev);
	c_disc = 0;
	c_tray = false;
	d_initial = -1;
	c_input = input_cb;
	c_poll = poll_cb;
	g_step = 0;

	if (launcher) rg_replay_run("FAKE", core, sizeof core, "/roms/Fake.m3u", replay);
	diatom_options_bind(&g_core);
	rg_disc_bind(&g_core);
	rg_replay_bind(&g_core, pads_cb);
	if (rg_replay_failed()) return;
	diatom_options_define_v2(&c_opts);        /* the core declares as it loads */
	rg_disc_control(&ext, true);
	rg_disc_before_load();
	if (d_initial >= 0) c_disc = (unsigned)d_initial;
	core_port(0, RETRO_DEVICE_JOYPAD);
	rg_ports_players(&g_core, "Fake");
	rg_ports_start(&g_core);
	rg_replay_started(&g_core, g_core.path, "/roms/Fake.m3u");
	rg_disc_started();
	for (w = 0; w < 3; w++) core_run();       /* the warmup */
	rg_replay_begin(60.0);
}

static void unload(void)
{
	rg_replay_stop();
	rg_ports_stop();
	rg_disc_reset();
	diatom_options_clear_pending();
}

/* One turn of the frame loop: false when a replay has ended */
static bool turn(bool rewinding, bool shown)
{
	rg_ports_frame();
	rg_replay_turn(rewinding);
	if (rewinding) {
		core_run();
		return true;
	}
	if (!rg_replay_frame(&shown)) return false;
	c_shown = shown;
	core_run();
	rg_replay_ran();
	c_shown = true;
	return true;
}

static bool has_line(const char *text, const char *line)
{
	char want[256];

	snprintf(want, sizeof want, "\n%s\n", line);
	return strstr(text, want) != NULL;
}

static char *slurp(const char *path)
{
	FILE *f = fopen(path, "rb");
	char *buf = calloc(1, 1 << 20);

	if (f) { if (fread(buf, 1, (1 << 20) - 1, f) == 0) buf[0] = '\0'; fclose(f); }
	return buf;
}

/* A replay of `base` to its end: the frames it ran */
static long replay(const char *base, uint64_t *acc)
{
	long frames = 0;

	g_rec = 0;
	g_garbage = true;
	diatom_options_bind(&g_core);
	diatom_options_set("fake_speed", "mid speed");   /* the launcher's own choices */
	diatom_options_set("fake_region", "us");
	rg_ports_option("rikugame_port2", "513");
	rg_disc_set(1, "/roms/Fake (Disc 2).chd");
	load(true, base);
	if (rg_replay_failed()) return -1;
	while (frames < 100000 && turn(false, true)) {
		frames++;
		/* What a launcher might still send: refused */
		if (frames == 20) {
			CHECK(!diatom_options_set("fake_speed", "mid speed"), "a replay took the launcher's option");
			CHECK(!diatom_state_load(&g_core, "/nonexistent.state") && !diatom_state_save(&g_core, "/tmp/never.state"),
			      "a replay took or wrote a state for the launcher");
			rg_ports_option("rikugame_port3", "257");
			CHECK(rg_ports_device(3) != 257, "a replay took the launcher's multitap");
		}
	}
	*acc = S.acc;
	unload();
	g_garbage = false;
	return frames;
}

int main(int argc, char **argv)
{
	char dir[400], base[512], path[600], other[512], cmd[3400], blob[sizeof S], *text;
	uint64_t acc_end = 0, acc = 0;
	long long clock0 = 0;
	long t, recorded = -1, frames;
	uint64_t now_us = 1000000;
	int hashes = 0;
	const char *p;
	FILE *f;

	snprintf(dir, sizeof dir, "%s/replay-files", argc > 1 ? argv[1] : "/tmp");
	snprintf(cmd, sizeof cmd, "rm -rf '%s' && mkdir -p '%s'", dir, dir);
	if (system(cmd) != 0) { printf("FAIL: no folder %s\n", dir); return 1; }
	snprintf(base, sizeof base, "%s/2026-11-27_10-00-00 FAKE Fake", dir);

	/* ---- the session recorded ---- */
	diatom_options_bind(&g_core);
	diatom_options_set("fake_region", "us");          /* off its default before the load */
	load(true, "");
	CHECK(!rg_replay_on() && !rg_replay_failed(), "a game with no replay asked is one");
	for (t = 0; t < 260; t++) {
		bool rewinding = t >= 110 && t < 113, shown = !(t >= 100 && t < 105);

		if (t == 5) { g_rec = 7; snprintf(g_rec_base, sizeof g_rec_base, "%s", base); }
		if (t == 40) diatom_options_set("fake_speed", "mid speed");
		if (t == 50) rg_ports_option("rikugame_port1", "257");
		if (t == 60) { core_reset(); rg_replay_reset(); }
		if (t == 70) {
			snprintf(path, sizeof path, "%s/slot.state", dir);
			CHECK(diatom_state_save(&g_core, path), "no state saved during a recording");
		}
		if (t == 90) CHECK(diatom_state_load(&g_core, path), "no state loaded during a recording");
		if (t == 105) core_ser(blob, sizeof blob);
		if (rewinding) core_unser(blob, sizeof blob);
		if (t == 130) rg_disc_set(1, "");
		rg_disc_tick(now_us += 20000);
		if (t == 200) {
			acc_end = S.acc;
			g_rec = 0;
		}
		turn(rewinding, shown);
		if (t == 188) {
			/* Frame 180 has just run: three seconds of play at 60 a second */
			struct timespec ts;
			char name[600];

			snprintf(name, sizeof name, "%s.input", base);
			text = slurp(name);
			p = strstr(text, "\nclock ");
			clock0 = p ? atoll(p + 7) : 0;
			clock_gettime(CLOCK_REALTIME, &ts);
			CHECK(clock0 > 0 && llabs((long long)ts.tv_sec - clock0) < 60, "the header's clock isn't the time it began");
			CHECK(c_time == clock0 + 3, "the core's clock at frame 180 is %lld, the header's %lld", c_time, clock0);
			free(text);
		}
	}
	unload();

	/* ---- what the file holds ---- */
	snprintf(path, sizeof path, "%s.input", base);
	text = slurp(path);
	CHECK(!strncmp(text, "diatom-input 1\n", 15), "no header line");
	CHECK(has_line(text, "core fake_libretro.so") && has_line(text, "corename Fake") &&
	      has_line(text, "coreversion 1.0") && has_line(text, "rom /roms/Fake.m3u") &&
	      has_line(text, "tag FAKE") && has_line(text, "fps 60.000000") && strstr(text, "\ntz "),
	      "the header's core, rom, tag, rate or zone");
	CHECK(has_line(text, "port 0 1") && has_line(text, "port 1 1") && has_line(text, "port 3 1"), "the ports");
	CHECK(has_line(text, "disc 0 0 /roms/Fake (Disc 1).chd"), "the disc");
	CHECK(has_line(text, "opt fake_region us") && has_line(text, "def fake_speed slow"), "the options");
	CHECK(has_line(text, "o 35 fake_speed mid speed"), "the option changed at frame 35");
	CHECK(has_line(text, "p 45 1 257"), "the multitap at frame 45");
	CHECK(has_line(text, "r 55"), "the reset at frame 55");
	CHECK(has_line(text, "s 85 1"), "the state loaded at frame 85");
	CHECK(has_line(text, "v 95 0") && has_line(text, "v 100 1"), "the frames run unshown, 95 to 99");
	CHECK(has_line(text, "s 105 2"), "the state a rewind left at frame 105");
	CHECK(has_line(text, "d 122 eject 1") && has_line(text, "d 122 index 1"), "the disc swap at frame 122");
	CHECK(strstr(text, " eject 0\n") != NULL, "the tray closing");
	CHECK(strstr(text, "\ne 192\n") != NULL, "the end at frame 192");
	CHECK(strstr(text, "\ni 0 0 0 ") && strstr(text, "\ni 0 1 0 "), "buttons before the first frame's poll and at it");
	for (p = text; (p = strstr(p, "\nh ")); p++) hashes++;
	CHECK(hashes == 3 && !strstr(text, "\nh 0 "), "%d pictures hashed in 192 frames, not 3", hashes);
	p = strstr(text, "\ne ");
	recorded = p ? atol(p + 3) : -1;
	free(text);
	snprintf(path, sizeof path, "%s.1.state", base);
	CHECK(access(path, R_OK) == 0, "no numbered state");
	snprintf(path, sizeof path, "%s.state", base);
	CHECK(diatom_state_load(&g_core, path), "the recorder's state isn't one diatom loads");

	/* ---- the replay ---- */
	frames = replay(base, &acc);
	CHECK(frames == recorded, "the replay ran %ld frames of %ld", frames, recorded);
	CHECK(acc == acc_end, "the replay ended in another state");
	CHECK(!strcmp(g_replay_of, "(ended)"), "the port wasn't told the replay ended: %s", g_replay_of);
	CHECK(g_res_frames == recorded && g_res_compared == hashes && g_res_desync == -1,
	      "the result: %ld frames, %ld compared, differs at %ld", g_res_frames, g_res_compared, g_res_desync);
	CHECK(!rg_replay_on() && !rg_replay_holds(), "the replay outlived its game");
	diatom_options_bind(&g_core);
	CHECK(diatom_options_set("fake_speed", "fast"), "options still refused after a replay");
	diatom_options_clear_pending();

	/* ---- a second time, the same ---- */
	frames = replay(base, &acc);
	CHECK(frames == recorded && acc == acc_end && g_res_desync == -1, "a second replay went another way");

	/* ---- one button changed: told apart ---- */
	snprintf(other, sizeof other, "%s/2026-11-27_10-00-01 FAKE Changed", dir);
	snprintf(cmd, sizeof cmd, "cp '%s.state' '%s.state' && cp '%s.1.state' '%s.1.state' && "
	         "cp '%s.2.state' '%s.2.state'", base, other, base, other, base, other);
	CHECK(system(cmd) == 0, "no copy of the states");
	snprintf(path, sizeof path, "%s.input", base);
	text = slurp(path);
	for (p = text; (p = strstr(p, "\ni ")); p++) {
		long fr = 0;
		unsigned k = 0, port = 9;

		if (sscanf(p + 3, "%ld %u %u", &fr, &k, &port) == 3 && fr >= 106 && port == 0) break;
	}
	CHECK(p != NULL, "no buttons after frame 106 to change");
	if (p) {
		char *mask = strchr(p + 1, '\n') - 4;

		mask[3] = mask[3] == 'f' ? '0' : 'f';
		snprintf(path, sizeof path, "%s.input", other);
		f = fopen(path, "w");
		fputs(text, f);
		fclose(f);
		frames = replay(other, &acc);
		CHECK(frames == recorded && acc != acc_end, "a changed button changed nothing");
		CHECK(g_res_desync >= 106 && g_res_desync % RG_REPLAY_HASH_EVERY == 0,
		      "the first picture that differs is at %ld", g_res_desync);
	}

	/* ---- a recording cut short ends after its last line ---- */
	snprintf(path, sizeof path, "%s.input", base);
	free(text);
	text = slurp(path);
	if ((p = strstr(text, "\ne "))) {
		((char *)p)[1] = '\0';
		snprintf(path, sizeof path, "%s.input", other);
		f = fopen(path, "w");
		fputs(text, f);
		fclose(f);
		frames = replay(other, &acc);
		CHECK(frames > 150 && frames <= recorded && g_res_desync == -1, "cut short, it ran %ld frames", frames);
	}
	free(text);

	/* ---- another build of the core: the recording's states are taken, and
	 * play's own are not; a core of another name takes neither ---- */
	c_version = "2.0";
	frames = replay(base, &acc);
	CHECK(frames == recorded && acc == acc_end && g_res_desync == -1,
	      "on another version it ran %ld frames, the first picture to differ %ld", frames, g_res_desync);
	load(false, "");
	snprintf(path, sizeof path, "%s.state", base);
	CHECK(!diatom_state_load(&g_core, path), "a game took a state of another version");
	unload();
	c_version = "1.0";
	c_name = "Other";
	frames = replay(base, &acc);
	CHECK(frames == 0, "a core of another name ran %ld frames of the recording", frames);
	c_name = "Fake";

	/* ---- another core's recording, and none at all ---- */
	snprintf(path, sizeof path, "%s.input", other);
	f = fopen(path, "w");
	fputs("diatom-input 1\ncore other_libretro.so\nbegin\ne 10\n", f);
	fclose(f);
	CHECK(replay(other, &acc) == -1 && rg_replay_failed(), "another core's recording started");
	f = fopen(path, "w");
	fputs("diatom-input 1\ncore fake_libretro.so\nrom /roms/Other.m3u\nbegin\ne 10\n", f);
	fclose(f);
	CHECK(replay(other, &acc) == -1 && rg_replay_failed(), "another game's recording started");
	snprintf(other, sizeof other, "%s/none", dir);
	CHECK(replay(other, &acc) == -1 && rg_replay_failed(), "a recording that isn't there started");
	load(true, "");
	CHECK(!rg_replay_failed() && !rg_replay_on(), "the next game after a refused replay");
	unload();

	/* ---- the hash: the picture's pixels, not its padding ---- */
	{
		uint16_t a[2][6] = { { 1, 2, 3, 4, 0xAAAA, 0xBBBB }, { 5, 6, 7, 8, 0xCCCC, 0xDDDD } };
		uint16_t b[2][4] = { { 1, 2, 3, 4 }, { 5, 6, 7, 8 } };

		CHECK(rg_replay_hash(a, 4, 2, sizeof a[0], 2) == rg_replay_hash(b, 4, 2, sizeof b[0], 2), "padding hashed");
		b[1][3] = 9;
		CHECK(rg_replay_hash(a, 4, 2, sizeof a[0], 2) != rg_replay_hash(b, 4, 2, sizeof b[0], 2), "a pixel not hashed");
		CHECK(rg_replay_hash(a, 2, 4, sizeof a[0] / 2, 2) != rg_replay_hash(a, 4, 2, sizeof a[0], 2), "the size not hashed");
	}

	if (failures) { printf("%d check(s) FAILED\n", failures); return 1; }
	printf("ok: a recording holds every kind of event, and its replay ends as it did (%ld frames, %d pictures)\n",
	       recorded, hashes);
	return 0;
}
