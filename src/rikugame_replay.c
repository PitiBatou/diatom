/* A game's play recorded and played again: src/rikugame_replay.h */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* dladdr */
#endif
#include "rikugame_replay.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "rikugame_disc.h"
#include "rikugame_ports.h"

/* Where the files a replay's core writes for itself go */
#define REPLAY_DIR   "/tmp/diatom-replay"
#define REPLAY_SAVES REPLAY_DIR "/saves"
/* A replay's own copy of its core, in this folder beside the recording */
#define REPLAY_CORES ".cores"

#define MAX_OPTS 128
#define ENV_ID   0xFFFFFFFFu   /* the recording DIATOM_REPLAY_RECORD asks for */

__attribute__((weak)) unsigned diatom_port_recording(char *base, size_t cap)
{
	(void)base;
	(void)cap;
	return 0;
}

__attribute__((weak)) void diatom_port_replay(const char *of) { (void)of; }

__attribute__((weak)) void diatom_port_replay_result(long frames, long compared, long desync)
{
	(void)frames;
	(void)compared;
	(void)desync;
}

enum { OFF, RECORDING, REPLAYING };

static int                 g_mode;
static bool                g_begun;      /* past the warmup: frames count */
static bool                g_in_frame;   /* a counted frame is running: not the warmup's or rewind's */
static diatom_core        *g_c;
static retro_input_state_t g_pads;
static bool                g_asking;     /* the recorder is asking the pads itself */
static bool                g_own;        /* the replay is changing the core itself */
static bool                g_launcher;   /* a RUN has come: the environment's settings are not read */
static char                g_tag[64], g_core_path[1024], g_rom[1024];
static double              g_fps = 60.0;
static long                g_frame;      /* the frame about to run, or running */
static unsigned            g_poll;       /* the core's input polls in it so far */
static bool                g_shown = true;   /* what the core was last told of a frame */
static long                g_hashed = -1;
static unsigned long       g_runs;       /* the core's runs since its game loaded, by its input polls */
static uint16_t            g_mask[RG_REPLAY_PORTS];

/* ---- the clock the core reads ----------------------------------------------- */

static _Atomic long long g_clock_base;    /* 0: the real time */
static _Atomic long      g_clock_frame;
static _Atomic(void *)   g_core_base;     /* where the core's file is mapped */

static time_t real_time(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_REALTIME, &ts);
	return ts.tv_sec;
}

/* In place of libc's for the whole process, the cores included where the link
 * exports it. Only a call from the running core's own code gets the
 * recording's clock. */
time_t time(time_t *t)
{
	long long base = atomic_load(&g_clock_base);
	time_t v;
	Dl_info di;

	if (base && dladdr(__builtin_return_address(0), &di) && di.dli_fbase &&
	    di.dli_fbase == atomic_load(&g_core_base))
		v = (time_t)(base + (long long)((double)atomic_load(&g_clock_frame) / g_fps));
	else
		v = real_time();
	if (t) *t = v;
	return v;
}

static void clock_set(long long base)
{
	atomic_store(&g_clock_frame, g_frame);
	atomic_store(&g_clock_base, base);
}

/* ---- the picture's hash ------------------------------------------------------- */

static uint64_t mix(uint64_t h, uint64_t v)
{
	h = (h ^ v) * 0x9E3779B97F4A7C15ull;
	return h ^ (h >> 29);
}

uint64_t rg_replay_hash(const void *data, unsigned w, unsigned h, size_t pitch, unsigned bpp)
{
	uint64_t x = mix(mix(0xCBF29CE484222325ull, w), h);
	size_t row = (size_t)w * bpp, i;
	unsigned y;

	for (y = 0; y < h; y++) {
		const uint8_t *p = (const uint8_t *)data + (size_t)y * pitch;
		uint64_t v;

		for (i = 0; i + 8 <= row; i += 8) {
			memcpy(&v, p + i, 8);
			x = mix(x, v);
		}
		if (i < row) {
			v = 0;
			memcpy(&v, p + i, row - i);
			x = mix(x, v);
		}
	}
	return x;
}

/* ---- states, written off the frame loop ------------------------------------- */

/* save.c's header, which diatom_state_load reads and state_read below */
struct state_header {
	char     magic[8];
	uint32_t version;
	uint32_t payload;
	char     core_name[64];
	char     core_version[32];
};

struct state_job { char path[1100]; uint8_t *buf; size_t len; };

static pthread_t g_writer;
static bool      g_writing;

static void *state_write(void *arg)
{
	struct state_job *j = arg;
	FILE *f = fopen(j->path, "wb");

	if (!f || fwrite(j->buf, 1, j->len, f) != j->len)
		fprintf(stderr, "diatom: replay: can't write %s\n", j->path);
	if (f) fclose(f);
	free(j->buf);
	free(j);
	return NULL;
}

static void writer_wait(void)
{
	if (g_writing) pthread_join(g_writer, NULL);
	g_writing = false;
}

/* The core's state as it is now, to `path`: taken here, written by a thread
 * so the card doesn't hold a frame back */
static bool snapshot(const char *path)
{
	struct retro_system_info si;
	struct state_header h;
	struct state_job *j;
	size_t n;

	if (!g_c || !g_c->serialize_size || !g_c->serialize) return false;
	writer_wait();
	n = g_c->serialize_size();
	j = n ? calloc(1, sizeof *j) : NULL;
	if (!j || !(j->buf = malloc(sizeof h + n))) { free(j); return false; }
	memset(&si, 0, sizeof si);
	g_c->get_system_info(&si);
	memset(&h, 0, sizeof h);
	memcpy(h.magic, "DIATOMST", 8);
	h.version = 1;
	h.payload = (uint32_t)n;
	snprintf(h.core_name, sizeof h.core_name, "%s", si.library_name ? si.library_name : "?");
	snprintf(h.core_version, sizeof h.core_version, "%s", si.library_version ? si.library_version : "?");
	memcpy(j->buf, &h, sizeof h);
	if (!g_c->serialize(j->buf + sizeof h, n)) { free(j->buf); free(j); return false; }
	/* Loaded straight back, so play goes on from a state restored, as a
	 * replay's will: a core's state doesn't hold all a running core does */
	if (g_c->unserialize) g_c->unserialize(j->buf + sizeof h, n);
	j->len = sizeof h + n;
	snprintf(j->path, sizeof j->path, "%s", path);
	if (pthread_create(&g_writer, NULL, state_write, j) == 0) g_writing = true;
	else state_write(j);
	return true;
}

/* A recording's state into the core, for its replay. As diatom_state_load
 * reads one, but for the version: a state of another version of the same
 * core is handed over, said once a replay, and the core's own unserialize
 * decides. A replay is a test on files of its own, and playing one build's
 * recording on another build is what it is for; a game's own states keep
 * diatom_state_load's exact match. */
static bool state_read(const char *path, bool *said)
{
	struct retro_system_info si;
	struct state_header h;
	const char *version;
	uint8_t *buf;
	FILE *f;
	bool ok;

	if (!g_c || !g_c->unserialize || !(f = fopen(path, "rb"))) return false;
	if (fread(&h, 1, sizeof h, f) != sizeof h || memcmp(h.magic, "DIATOMST", 8) || h.version != 1) {
		fprintf(stderr, "diatom: replay: %s is not a state\n", path);
		fclose(f);
		return false;
	}
	h.core_name[sizeof h.core_name - 1] = '\0';
	h.core_version[sizeof h.core_version - 1] = '\0';
	memset(&si, 0, sizeof si);
	g_c->get_system_info(&si);
	version = si.library_version ? si.library_version : "?";
	if (strcmp(h.core_name, si.library_name ? si.library_name : "?")) {
		fprintf(stderr, "diatom: replay: %s is %s's state, this is %s\n", path, h.core_name,
		        si.library_name ? si.library_name : "?");
		fclose(f);
		return false;
	}
	if (strcmp(h.core_version, version) && !*said) {
		fprintf(stderr, "diatom: replay: states of %s %s given to %s\n", h.core_name, h.core_version, version);
		*said = true;
	}
	if (!(buf = malloc(h.payload ? h.payload : 1)) || fread(buf, 1, h.payload, f) != h.payload) {
		fprintf(stderr, "diatom: replay: %s is cut short\n", path);
		free(buf);
		fclose(f);
		return false;
	}
	fclose(f);
	ok = g_c->unserialize(buf, h.payload);
	free(buf);
	if (!ok) fprintf(stderr, "diatom: replay: the core refused %s\n", path);
	return ok;
}

/* ---- recording ---------------------------------------------------------------- */

static FILE    *g_log;
static char     g_base[1024];
static unsigned g_rec_id;       /* the port's recording last seen */
static int      g_states;       /* numbered states written */
static bool     g_rewound;      /* rewind ran since the last frame played */
static unsigned g_port_dev[RG_REPLAY_PORTS];
static bool     g_disc_open;
static unsigned g_disc_index;
static bool     g_disc_known;
static struct { char key[80], value[128]; } g_opt[MAX_OPTS];
static int      g_nopt;

/* DIATOM_REPLAY_PRESS: buttons held over frames of a launcherless recording */
static struct { uint16_t mask; long from, to; } g_press[32];
static int g_npress;

static void press_parse(const char *s)
{
	g_npress = 0;
	while (s && *s && g_npress < 32) {
		unsigned mask;
		long from, to;

		if (sscanf(s, "%x@%ld-%ld", &mask, &from, &to) == 3) {
			g_press[g_npress].mask = (uint16_t)mask;
			g_press[g_npress].from = from;
			g_press[g_npress++].to = to;
		}
		s = strchr(s, ',');
		if (s) s++;
	}
}

static const char *base_name(const char *path)
{
	const char *s = strrchr(path, '/');

	return s ? s + 1 : path;
}

/* One line of text for the file: no tab stays a tab, no newline ends it early */
static const char *one_line(const char *s, char *buf, size_t n)
{
	size_t i;

	snprintf(buf, n, "%s", s ? s : "");
	for (i = 0; buf[i]; i++)
		if (buf[i] == '\n' || buf[i] == '\r') buf[i] = ' ';
	return buf;
}

/* The buttons each port's pad holds now, asked as the core asks; a change is
 * written with the frame and the poll it came at */
static void take(void)
{
	unsigned port, id;
	int i;

	for (port = 0; port < RG_REPLAY_PORTS; port++) {
		uint16_t m = 0;

		g_asking = true;
		for (id = 0; g_pads && id < 16; id++)
			if (g_pads(port, RETRO_DEVICE_JOYPAD, 0, id)) m |= (uint16_t)(1u << id);
		g_asking = false;
		for (i = 0; port == 0 && i < g_npress; i++)
			if (g_frame >= g_press[i].from && g_frame <= g_press[i].to) m |= g_press[i].mask;
		if (m == g_mask[port]) continue;
		g_mask[port] = m;
		fprintf(g_log, "i %ld %u %u %04x\n", g_frame, g_poll, port, m);
	}
}

static void state_event(void)
{
	char path[1100];

	snprintf(path, sizeof path, "%s.%d.state", g_base, g_states + 1);
	if (!snapshot(path)) {
		fprintf(stderr, "diatom: replay: no state at frame %ld; a replay goes its own way from there\n",
		        g_frame);
		return;
	}
	fprintf(g_log, "s %ld %d\n", g_frame, ++g_states);
}

/* Ports, options and the disc, against what was last written */
static void note_changes(void)
{
	const char *key, *value, *deflt;
	unsigned p, index = 0;
	bool open = false;
	char line[160];
	int i;

	for (p = 0; p < RG_REPLAY_PORTS; p++) {
		unsigned d = rg_ports_device(p);

		if (d == g_port_dev[p]) continue;
		g_port_dev[p] = d;
		fprintf(g_log, "p %ld %u %u\n", g_frame, p, d);
	}
	for (i = 0; i < MAX_OPTS && diatom_options_at(i, &key, &value, &deflt); i++) {
		if (i < g_nopt && !strcmp(g_opt[i].key, key) && !strcmp(g_opt[i].value, value)) continue;
		snprintf(g_opt[i].key, sizeof g_opt[i].key, "%s", key);
		snprintf(g_opt[i].value, sizeof g_opt[i].value, "%s", value);
		fprintf(g_log, "o %ld %s %s\n", g_frame, key, one_line(value, line, sizeof line));
	}
	g_nopt = i;
	if (rg_disc_state(&open, &index)) {
		if (g_disc_known && open && !g_disc_open) fprintf(g_log, "d %ld eject 1\n", g_frame);
		if (g_disc_known && index != g_disc_index) fprintf(g_log, "d %ld index %u\n", g_frame, index);
		if (g_disc_known && !open && g_disc_open) fprintf(g_log, "d %ld eject 0\n", g_frame);
		g_disc_open = open;
		g_disc_index = index;
		g_disc_known = true;
	}
}

static void record_start(const char *base)
{
	struct retro_system_info si;
	const char *key, *value, *deflt;
	char path[1100], line[1100];
	long long now = (long long)real_time();
	unsigned p, index = 0;
	bool open = false;
	int i;

	snprintf(g_base, sizeof g_base, "%s", base);
	snprintf(path, sizeof path, "%s.state", g_base);
	if (!snapshot(path)) {
		fprintf(stderr, "diatom: replay: this core gives no state, so nothing is recorded\n");
		return;
	}
	snprintf(path, sizeof path, "%s.input", g_base);
	if (!(g_log = fopen(path, "w"))) {
		fprintf(stderr, "diatom: replay: can't write %s\n", path);
		return;
	}
	memset(&si, 0, sizeof si);
	g_c->get_system_info(&si);
	fprintf(g_log, "diatom-input 1\ncore %s\n", base_name(g_core_path));
	fprintf(g_log, "corename %s\n", one_line(si.library_name, line, sizeof line));
	fprintf(g_log, "coreversion %s\n", one_line(si.library_version, line, sizeof line));
	fprintf(g_log, "rom %s\n", one_line(g_rom, line, sizeof line));
	fprintf(g_log, "tag %s\nfps %.6f\nclock %lld\n", g_tag, g_fps, now);
	fprintf(g_log, "tz %s\n", one_line(getenv("TZ"), line, sizeof line));
	fprintf(g_log, "runs %lu\n", g_runs);
	for (p = 0; p < RG_REPLAY_PORTS; p++)
		fprintf(g_log, "port %u %u\n", p, g_port_dev[p] = rg_ports_device(p));
	g_disc_known = rg_disc_state(&open, &index);
	if (g_disc_known) {
		char dpath[1024] = "";

		rg_disc_path(index, dpath, sizeof dpath);
		fprintf(g_log, "disc %u %d %s\n", index, open ? 1 : 0, one_line(dpath, line, sizeof line));
		g_disc_open = open;
		g_disc_index = index;
	}
	for (i = 0; i < MAX_OPTS && diatom_options_at(i, &key, &value, &deflt); i++) {
		snprintf(g_opt[i].key, sizeof g_opt[i].key, "%s", key);
		snprintf(g_opt[i].value, sizeof g_opt[i].value, "%s", value);
		fprintf(g_log, "%s %s %s\n", strcmp(value, deflt) ? "opt" : "def", key,
		        one_line(value, line, sizeof line));
	}
	g_nopt = i;
	fprintf(g_log, "begin\n");

	g_frame = 0;
	g_poll = 0;
	g_states = 0;
	g_hashed = -1;
	g_rewound = false;
	g_shown = true;
	memset(g_mask, 0, sizeof g_mask);
	g_mode = RECORDING;
	g_begun = true;
	clock_set(now);
	printf("diatom: recording input to %s.input\n", g_base);
	fflush(stdout);
}

static void record_end(void)
{
	fprintf(g_log, "e %ld\n", g_frame);
	fclose(g_log);
	g_log = NULL;
	writer_wait();
	clock_set(0);
	g_mode = OFF;
	g_begun = false;
	printf("diatom: recorded %ld frames of input, %d state(s) loaded in them\n", g_frame, g_states);
	fflush(stdout);
}

/* ---- a recording read back ---------------------------------------------------- */

typedef struct {
	long        frame;
	unsigned    poll;
	char        type;       /* i v p o d r s */
	unsigned    a, b;
	const char *key, *value;
} rp_event;

typedef struct { long frame; uint64_t hash; } rp_hash;

static struct {
	char     *text;          /* the file, cut into strings where it is read */
	char      base[1024], name[256];
	char      core[256], corename[128], coreversion[64], rom[1024], tag[64], tz[64];
	char      tz_was[64];    /* the zone the replay's took the place of */
	bool      tz_set;
	long      runs;          /* the core's runs before the recording, -1 unknown */
	double    fps;
	long long clock;
	unsigned  port[RG_REPLAY_PORTS];
	bool      has_disc, disc_open;
	unsigned  disc_index;
	char      disc_path[1024];
	struct { const char *key, *value; bool set; } opt[MAX_OPTS];
	int       nopt;
	rp_event *ev;
	size_t    nev, ev_cap, at;
	rp_hash  *hash;
	size_t    nhash, hash_cap, hat;
	long      end;
	bool      ended;         /* by its end line */
	bool      broken;        /* its state didn't load: it ends at once */
	bool      version_said;  /* its states are another version's, and that was logged */
	long      compared, differ, desync;
} g_rp;

static char        g_want[1024];
static const char *g_fail;
static bool        g_read;   /* g_rp holds g_want's recording, read at RUN */

static void rp_free(void)
{
	free(g_rp.text);
	free(g_rp.ev);
	free(g_rp.hash);
	memset(&g_rp, 0, sizeof g_rp);
}

/* The rest of the line after its first word, and the word cut off it */
static char *rest(char *s)
{
	char *sp = strchr(s, ' ');

	if (!sp) return s + strlen(s);
	*sp = '\0';
	return sp + 1;
}

static bool rp_event_add(const rp_event *e)
{
	if (g_rp.nev == g_rp.ev_cap) {
		size_t cap = g_rp.ev_cap ? g_rp.ev_cap * 2 : 256;
		rp_event *v = realloc(g_rp.ev, cap * sizeof *v);

		if (!v) return false;
		g_rp.ev = v;
		g_rp.ev_cap = cap;
	}
	g_rp.ev[g_rp.nev++] = *e;
	return true;
}

static bool rp_hash_add(long frame, uint64_t hash)
{
	if (g_rp.nhash == g_rp.hash_cap) {
		size_t cap = g_rp.hash_cap ? g_rp.hash_cap * 2 : 256;
		rp_hash *v = realloc(g_rp.hash, cap * sizeof *v);

		if (!v) return false;
		g_rp.hash = v;
		g_rp.hash_cap = cap;
	}
	g_rp.hash[g_rp.nhash].frame = frame;
	g_rp.hash[g_rp.nhash++].hash = hash;
	return true;
}

static bool rp_header(char *line)
{
	char *v = rest(line);

	if      (!strcmp(line, "core"))        snprintf(g_rp.core, sizeof g_rp.core, "%s", v);
	else if (!strcmp(line, "corename"))    snprintf(g_rp.corename, sizeof g_rp.corename, "%s", v);
	else if (!strcmp(line, "coreversion")) snprintf(g_rp.coreversion, sizeof g_rp.coreversion, "%s", v);
	else if (!strcmp(line, "rom"))         snprintf(g_rp.rom, sizeof g_rp.rom, "%s", v);
	else if (!strcmp(line, "tag"))         snprintf(g_rp.tag, sizeof g_rp.tag, "%s", v);
	else if (!strcmp(line, "tz"))          snprintf(g_rp.tz, sizeof g_rp.tz, "%s", v);
	else if (!strcmp(line, "runs"))        g_rp.runs = strtol(v, NULL, 10);
	else if (!strcmp(line, "fps"))         g_rp.fps = strtod(v, NULL);
	else if (!strcmp(line, "clock"))       g_rp.clock = strtoll(v, NULL, 10);
	else if (!strcmp(line, "port")) {
		unsigned p = 0, d = 0;

		if (sscanf(v, "%u %u", &p, &d) == 2 && p < RG_REPLAY_PORTS) g_rp.port[p] = d;
	} else if (!strcmp(line, "disc")) {
		unsigned i = 0;
		int open = 0, used = 0;

		if (sscanf(v, "%u %d %n", &i, &open, &used) >= 2) {
			g_rp.has_disc = true;
			g_rp.disc_index = i;
			g_rp.disc_open = open != 0;
			snprintf(g_rp.disc_path, sizeof g_rp.disc_path, "%s", v + used);
		}
	} else if (!strcmp(line, "opt") || !strcmp(line, "def")) {
		if (g_rp.nopt < MAX_OPTS) {
			g_rp.opt[g_rp.nopt].set = line[0] == 'o';
			g_rp.opt[g_rp.nopt].key = v;
			g_rp.opt[g_rp.nopt++].value = rest(v);
		}
	}
	return true;
}

static bool rp_line(char *line)
{
	rp_event e;
	char *v = rest(line), *end;

	if (!line[0] || line[1]) return true;   /* a kind this reader doesn't know */
	memset(&e, 0, sizeof e);
	e.type = line[0];
	e.frame = strtol(v, &end, 10);
	if (end == v) return true;
	v = *end ? end + 1 : end;
	switch (e.type) {
	case 'i':
		if (sscanf(v, "%u %u %x", &e.poll, &e.a, &e.b) != 3 || e.a >= RG_REPLAY_PORTS) return true;
		break;
	case 'p':
		if (sscanf(v, "%u %u", &e.a, &e.b) != 2 || e.a >= RG_REPLAY_PORTS) return true;
		break;
	case 'o':
		e.key = v;
		e.value = rest(v);
		break;
	case 'd':
		e.key = v;
		e.a = (unsigned)strtoul(rest(v), NULL, 10);
		break;
	case 'r':
		break;
	case 's':
	case 'v':
		e.a = (unsigned)strtoul(v, NULL, 10);
		break;
	case 'h':
		return rp_hash_add(e.frame, strtoull(v, NULL, 16));
	case 'e':
		g_rp.end = e.frame;
		g_rp.ended = true;
		return true;
	default:
		return true;
	}
	if (!g_rp.ended && e.frame >= g_rp.end) g_rp.end = e.frame + 1;
	return rp_event_add(&e);
}

static const char *rp_read(const char *base)
{
	char path[1100], *line, *next;
	bool head = true;
	struct stat st;
	FILE *f;

	rp_free();
	snprintf(g_rp.base, sizeof g_rp.base, "%s", base);
	snprintf(g_rp.name, sizeof g_rp.name, "%s", base_name(base));
	snprintf(path, sizeof path, "%s.input", base);
	if (!(f = fopen(path, "rb")) || fstat(fileno(f), &st) != 0) {
		if (f) fclose(f);
		return "no recording there";
	}
	if (!(g_rp.text = malloc((size_t)st.st_size + 1)) ||
	    fread(g_rp.text, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
		fclose(f);
		return "the recording can't be read";
	}
	fclose(f);
	g_rp.text[st.st_size] = '\0';
	g_rp.fps = 60.0;
	g_rp.desync = -1;
	g_rp.runs = -1;
	if (strncmp(g_rp.text, "diatom-input 1\n", 15)) return "not a recording this diatom reads";
	for (line = g_rp.text + 15; line && *line; line = next) {
		/* A last line with no end was cut short as it was written: left out,
		 * as its frame, buttons or hash may be cut too */
		if (!(next = strchr(line, '\n'))) break;
		*next++ = '\0';
		if (head && !strcmp(line, "begin")) { head = false; continue; }
		if (!(head ? rp_header(line) : rp_line(line))) return "no memory for the recording";
	}
	if (head) return "the recording has no frames";
	/* Cut short, with no end line: it ends after the last thing it holds */
	if (!g_rp.ended && g_rp.nhash && g_rp.hash[g_rp.nhash - 1].frame >= g_rp.end)
		g_rp.end = g_rp.hash[g_rp.nhash - 1].frame + 1;
	if (g_rp.fps <= 0) g_rp.fps = 60.0;
	return NULL;
}

/* The recording's events up to the frame and poll now reached */
static void apply(void)
{
	char path[1100];

	while (g_rp.at < g_rp.nev) {
		const rp_event *e = &g_rp.ev[g_rp.at];

		if (e->frame > g_frame || (e->frame == g_frame && e->poll > g_poll)) break;
		g_rp.at++;
		g_own = true;
		switch (e->type) {
		case 'i': g_mask[e->a] = (uint16_t)e->b; break;
		case 'v': g_shown = e->a != 0; break;
		case 'p': rg_ports_replay(e->a, e->b); break;
		case 'o':
			if (!diatom_options_set(e->key, e->value))
				fprintf(stderr, "diatom: replay: frame %ld: %s can't be %s\n", g_frame, e->key, e->value);
			break;
		case 'd':
			if (!strcmp(e->key, "eject")) rg_disc_replay(e->a != 0, -1);
			else                          rg_disc_replay(-1, (int)e->a);
			break;
		case 'r':
			if (g_c) g_c->reset();
			break;
		case 's':
			snprintf(path, sizeof path, "%s.%u.state", g_rp.base, e->a);
			if (!state_read(path, &g_rp.version_said))
				fprintf(stderr, "diatom: replay: frame %ld: no state from %s\n", g_frame, path);
			break;
		}
		g_own = false;
	}
}

/* ---- a replay's own copy of its core ------------------------------------------ */

static bool copy_file(const char *from, const char *to, const struct stat *st)
{
	char tmp[1100], buf[65536];
	struct timespec times[2];
	int in = open(from, O_RDONLY | O_CLOEXEC), out;
	ssize_t n = -1;

	snprintf(tmp, sizeof tmp, "%s.new", to);
	out = in >= 0 ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755) : -1;
	while (out >= 0 && (n = read(in, buf, sizeof buf)) > 0)
		if (write(out, buf, (size_t)n) != n) { n = -1; break; }
	if (in >= 0) close(in);
	if (out < 0) return false;
	times[0] = times[1] = st->st_mtim;
	futimens(out, times);
	close(out);
	if (n == 0 && rename(tmp, to) == 0) return true;
	unlink(tmp);
	return false;
}

/* The core named, as a file of the replay's own: loaded apart from the one
 * the player's games run on, it carries nothing over from them and keeps its
 * files in the replay's folder, whenever it asked where that is. The copy is
 * on the recording's card, where the memory it is mapped into can be given
 * back, and is made once for each version of the core. */
static void own_core(char *core, size_t cap)
{
	char to[2200], dir[1100];
	const char *slash = strrchr(g_rp.base, '/');
	struct stat src, dst;

	if (stat(core, &src) != 0) return;
	snprintf(dir, sizeof dir, "%.*s" REPLAY_CORES, slash ? (int)(slash - g_rp.base + 1) : 0, g_rp.base);
	mkdir(dir, 0755);
	snprintf(to, sizeof to, "%s/%s", dir, base_name(core));
	if (stat(to, &dst) != 0 || dst.st_size != src.st_size || dst.st_mtime != src.st_mtime)
		if (!copy_file(core, to, &src)) {
			g_fail = "no room for the replay's copy of the core";
			return;
		}
	snprintf(core, cap, "%s", to);
}

/* Everything in a folder removed, the folder kept */
static void empty_dir(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	char path[1400];

	if (!d) return;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		if (unlink(path) != 0) {
			empty_dir(path);
			rmdir(path);
		}
	}
	closedir(d);
}

/* ---- the calls ---------------------------------------------------------------- */

void rg_replay_run(const char *tag, char *core, size_t core_cap, const char *rom, const char *replay)
{
	g_launcher = true;
	g_fail = NULL;
	snprintf(g_tag, sizeof g_tag, "%s", tag ? tag : "");
	snprintf(g_want, sizeof g_want, "%s", replay ? replay : "");
	g_read = false;
	if (!g_want[0]) return;
	/* Read before the core is copied: a recording that can't be replayed
	 * costs no copy */
	g_fail = rp_read(g_want);
	if (!g_fail && strcmp(g_rp.core, base_name(core))) g_fail = "it was recorded on another core";
	if (!g_fail && strcmp(base_name(g_rp.rom), base_name(rom ? rom : "")))
		g_fail = "it was recorded with another game";
	if (!g_fail) own_core(core, core_cap);
	if (g_fail) rp_free();
	else        g_read = true;
}

void rg_replay_bind(const diatom_core *c, retro_input_state_t pads)
{
	const char *want = g_launcher ? g_want : getenv("DIATOM_REPLAY");
	const char *why;
	int i;

	g_pads = pads;
	g_mode = OFF;
	g_begun = false;
	g_c = NULL;
	if (!g_launcher) g_fail = NULL;
	if (!want || !*want || g_fail) { g_want[0] = '\0'; return; }

	why = g_read ? NULL : rp_read(want);
	g_read = false;
	g_want[0] = '\0';
	if (!why && strcmp(g_rp.core, base_name(c->path))) why = "it was recorded on another core";
	if (why) {
		g_fail = why;
		rp_free();
		return;
	}
	g_mode = REPLAYING;
	memset(g_mask, 0, sizeof g_mask);
	/* The launcher's choices for the game give way to the recording's */
	g_own = true;
	diatom_options_clear_pending();
	rg_ports_stop();
	for (i = 0; i < g_rp.nopt; i++)
		if (g_rp.opt[i].set && !diatom_options_set(g_rp.opt[i].key, g_rp.opt[i].value))
			fprintf(stderr, "diatom: replay: %s = %s not taken\n", g_rp.opt[i].key, g_rp.opt[i].value);
	rg_disc_set(g_rp.has_disc ? (int)g_rp.disc_index : -1, g_rp.disc_path);
	g_own = false;
	/* The core's own files from the replay before are not this one's */
	mkdir(REPLAY_DIR, 0755);
	mkdir(REPLAY_SAVES, 0755);
	empty_dir(REPLAY_SAVES);
}

const char *rg_replay_failed(void) { return g_fail; }

bool rg_replay_on(void) { return g_mode == REPLAYING; }

bool rg_replay_holds(void) { return g_mode == REPLAYING && !g_own; }

void rg_replay_started(diatom_core *c, const char *core_path, const char *rom)
{
	struct retro_system_info si;
	Dl_info di;
	unsigned p;
	int i;

	g_c = c;
	g_runs = 0;
	snprintf(g_core_path, sizeof g_core_path, "%s", core_path ? core_path : "");
	snprintf(g_rom, sizeof g_rom, "%s", rom ? rom : "");
	atomic_store(&g_core_base, dladdr((void *)(uintptr_t)c->run, &di) ? di.dli_fbase : NULL);
	if (g_mode != REPLAYING) return;

	memset(&si, 0, sizeof si);
	c->get_system_info(&si);
	if (strcmp(g_rp.coreversion, si.library_version ? si.library_version : "?"))
		fprintf(stderr, "diatom: replay: recorded on %s %s, this is %s\n", g_rp.corename,
		        g_rp.coreversion, si.library_version ? si.library_version : "?");
	if (strcmp(base_name(g_rp.rom), base_name(g_rom)))
		fprintf(stderr, "diatom: replay: recorded with %s, this is %s\n", g_rp.rom, g_rom);
	g_own = true;
	for (p = 0; p < RG_REPLAY_PORTS; p++)
		if (rg_ports_device(p) != g_rp.port[p]) rg_ports_replay(p, g_rp.port[p]);
	for (i = 0; i < g_rp.nopt; i++) {
		const char *now = diatom_options_get(g_rp.opt[i].key);

		if (now && !strcmp(now, g_rp.opt[i].value)) continue;
		if (!now || !diatom_options_set(g_rp.opt[i].key, g_rp.opt[i].value))
			fprintf(stderr, "diatom: replay: this core has no %s = %s\n", g_rp.opt[i].key,
			        g_rp.opt[i].value);
	}
	g_own = false;
}

void rg_replay_begin(double fps)
{
	char path[1100];
	unsigned index = 0;
	bool open = false;

	g_fps = fps > 0 ? fps : 60.0;
	if (g_mode != REPLAYING) return;
	g_own = true;
	/* One more frame of warmup when the recording began on a run of the other
	 * parity: a core may keep outside its state what alternates each frame
	 * (the field Yabanjin weaves an interlaced picture from) */
	if (g_rp.runs >= 0 && (((unsigned long)g_rp.runs ^ g_runs) & 1)) g_c->run();
	snprintf(path, sizeof path, "%s.state", g_rp.base);
	if (!state_read(path, &g_rp.version_said)) {
		fprintf(stderr, "diatom: replay: no state from %s, so no replay\n", path);
		g_rp.broken = true;
	}
	if (g_rp.has_disc && rg_disc_state(&open, &index)) {
		if (index != g_rp.disc_index) {
			rg_disc_replay(1, (int)g_rp.disc_index);
			open = true;
		}
		if (open != g_rp.disc_open) rg_disc_replay(g_rp.disc_open, -1);
	}
	g_own = false;
	/* The recording's zone too: a core turns the clock into a date by it */
	if (g_rp.tz[0] && strcmp(g_rp.tz, getenv("TZ") ? getenv("TZ") : "")) {
		snprintf(g_rp.tz_was, sizeof g_rp.tz_was, "%s", getenv("TZ") ? getenv("TZ") : "");
		g_rp.tz_set = true;
		setenv("TZ", g_rp.tz, 1);
		tzset();
	}
	g_frame = 0;
	g_poll = 0;
	g_hashed = -1;
	g_shown = true;
	g_begun = true;
	clock_set(g_rp.clock);
	diatom_port_replay(g_rp.name);
	printf("diatom: replaying %s, %ld frames\n", g_rp.name, g_rp.end);
	fflush(stdout);
}

void rg_replay_turn(bool rewinding)
{
	const char *env = g_launcher ? NULL : getenv("DIATOM_REPLAY_RECORD");
	unsigned id = diatom_port_recording(NULL, 0);
	char base[1024] = "";

	if (!id && env && *env && g_runs >= strtoul(getenv("DIATOM_REPLAY_RECORD_FROM") ? getenv("DIATOM_REPLAY_RECORD_FROM") : "0", NULL, 10))
		id = ENV_ID;
	if (g_mode == REPLAYING) {
		g_rec_id = id;   /* the replay's own, which is no recording of play */
		return;
	}
	if (g_mode == RECORDING && id != g_rec_id) record_end();
	if (g_mode == OFF && id && id != g_rec_id && !rewinding && g_c) {
		g_rec_id = id;
		if (id == ENV_ID) {
			snprintf(base, sizeof base, "%s", env);
			press_parse(getenv("DIATOM_REPLAY_PRESS"));
		} else if (diatom_port_recording(base, sizeof base) != id) {
			base[0] = '\0';
		}
		if (base[0]) record_start(base);
	}
	if (!id) g_rec_id = 0;
	if (g_mode != RECORDING) return;
	if (rewinding) {
		g_rewound = true;
		return;
	}
	if (g_rewound) {
		g_rewound = false;
		state_event();
	}
	note_changes();
}

bool rg_replay_frame(bool *shown)
{
	g_poll = 0;
	if (g_mode == RECORDING) {
		if (*shown != g_shown) fprintf(g_log, "v %ld %d\n", g_frame, *shown ? 1 : 0);
		g_shown = *shown;
		take();
	} else if (g_mode == REPLAYING && g_begun) {
		if (g_rp.broken || g_frame >= g_rp.end) return false;
		apply();
		*shown = g_shown;
	} else {
		g_shown = *shown;
	}
	g_in_frame = g_begun;
	return true;
}

void rg_replay_ran(void)
{
	if (!g_in_frame) return;
	g_in_frame = false;
	g_frame++;
	atomic_store(&g_clock_frame, g_frame);
}

void rg_replay_polled(void)
{
	g_runs++;
	if (!g_in_frame) return;
	g_poll++;
	if (g_mode == RECORDING) take();
	else if (g_mode == REPLAYING) apply();
}

bool rg_replay_latched(void)
{
	return (g_mode == REPLAYING || g_mode == RECORDING) && !g_asking;
}

int16_t rg_replay_input(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)index;
	if (device != RETRO_DEVICE_JOYPAD || port >= RG_REPLAY_PORTS || id >= 16) return 0;
	return (int16_t)((g_mask[port] >> id) & 1);
}

void rg_replay_video(const void *data, unsigned w, unsigned h, size_t pitch, unsigned bpp)
{
	uint64_t hash;

	/* Not frame 0's: a replay's first picture after its state can still be
	 * the size of the one before it */
	if (!g_in_frame || !data || !g_shown || !g_frame || g_frame % RG_REPLAY_HASH_EVERY ||
	    g_hashed == g_frame)
		return;
	g_hashed = g_frame;
	hash = rg_replay_hash(data, w, h, pitch, bpp);
	if (g_mode == RECORDING) {
		fprintf(g_log, "h %ld %016llx %ux%u\n", g_frame, (unsigned long long)hash, w, h);
		fflush(g_log);
		return;
	}
	while (g_rp.hat < g_rp.nhash && g_rp.hash[g_rp.hat].frame < g_frame) g_rp.hat++;
	if (g_rp.hat >= g_rp.nhash || g_rp.hash[g_rp.hat].frame != g_frame) return;
	g_rp.compared++;
	if (g_rp.hash[g_rp.hat].hash != hash) g_rp.differ++;
	if (g_rp.hash[g_rp.hat].hash != hash && g_rp.desync < 0) {
		g_rp.desync = g_frame;
		printf("diatom: replay: the picture differs from the recording's at frame %ld\n", g_frame);
		fflush(stdout);
	}
}

void rg_replay_reset(void)
{
	if (g_mode == RECORDING) fprintf(g_log, "r %ld\n", g_frame);
}

void rg_replay_loaded(void)
{
	if (g_mode == RECORDING) state_event();
}

const char *rg_replay_save_dir(const char *dir)
{
	return g_mode == REPLAYING ? REPLAY_SAVES : dir;
}

void rg_replay_stop(void)
{
	if (g_mode == RECORDING) record_end();
	if (g_mode == REPLAYING) {
		if (g_begun) {
			if (g_rp.desync >= 0)
				printf("diatom: replay of %s: %ld of %ld frames, %ld pictures compared, "
				       "%ld differ, the first at frame %ld\n", g_rp.name, g_frame, g_rp.end,
				       g_rp.compared, g_rp.differ, g_rp.desync);
			else
				printf("diatom: replay of %s: %ld of %ld frames, %ld pictures compared, all the same\n",
				       g_rp.name, g_frame, g_rp.end, g_rp.compared);
			fflush(stdout);
			diatom_port_replay_result(g_frame, g_rp.compared, g_rp.desync);
			diatom_port_replay(NULL);
		}
		clock_set(0);
		if (g_rp.tz_set) {
			if (g_rp.tz_was[0]) setenv("TZ", g_rp.tz_was, 1);
			else                unsetenv("TZ");
			tzset();
		}
		rp_free();
		g_mode = OFF;
	}
	if (g_read) rp_free();   /* read at RUN for a game that never loaded */
	g_read = false;
	g_begun = false;
	g_in_frame = false;
	g_c = NULL;
}
