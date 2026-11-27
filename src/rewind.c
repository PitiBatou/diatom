/* Rewind. See src/rewind.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cheevos.h"
#include "rewind.h"
#include "rikugame_replay.h"

/* ---- the codec: XOR, zero runs coded ------------------------------------ */

static size_t put_varint(uint8_t *o, size_t v)
{
	size_t k = 0;

	while (v >= 0x80) { o[k++] = (uint8_t)(v | 0x80); v >>= 7; }
	o[k++] = (uint8_t)v;
	return k;
}

static bool get_varint(const uint8_t *e, size_t len, size_t *at, size_t *v)
{
	size_t r = 0;
	unsigned s = 0;

	while (*at < len && s < 64) {
		uint8_t b = e[(*at)++];

		r |= (size_t)(b & 0x7f) << s;
		if (!(b & 0x80)) { *v = r; return true; }
		s += 7;
	}
	return false;
}

/* Where the run of equal bytes from i ends, eight at a time while it can */
static size_t same_until(const uint8_t *a, const uint8_t *b, size_t i, size_t n)
{
	while (i + 8 <= n) {
		uint64_t x, y;

		memcpy(&x, a + i, 8);
		memcpy(&y, b + i, 8);
		if (x != y) break;
		i += 8;
	}
	while (i < n && a[i] == b[i]) i++;
	return i;
}

/* Records are an equal-byte skip, a changed-byte count and an XOR payload. A
 * changed run ends only after at least four equal bytes, to amortize record
 * overhead. */
size_t diatom_rewind_encode(const uint8_t *prev, const uint8_t *next, size_t n,
                            uint8_t *out)
{
	size_t i = 0, o = 0;

	while (i < n) {
		size_t z = same_until(prev, next, i, n), l, k;

		if (z >= n) break;
		l = z;
		for (;;) {
			while (l < n && prev[l] != next[l]) l++;
			if (l >= n) break;
			k = l;
			while (k < n && k - l < 4 && prev[k] == next[k]) k++;
			if (k - l >= 4 || k >= n) break;
			l = k;
		}
		o += put_varint(out + o, z - i);
		o += put_varint(out + o, l - z);
		for (k = z; k < l; k++) out[o++] = prev[k] ^ next[k];
		i = l;
	}
	return o;
}

bool diatom_rewind_apply(uint8_t *state, size_t n, const uint8_t *enc, size_t len)
{
	size_t at = 0, i = 0, skip, run, k;

	while (at < len) {
		if (!get_varint(enc, len, &at, &skip) || !get_varint(enc, len, &at, &run))
			return false;
		if (skip > n - i || run > n - i - skip || run > len - at) return false;
		i += skip;
		for (k = 0; k < run; k++) state[i++] ^= enc[at++];
	}
	return true;
}

/* ---- the ring ------------------------------------------------------------ */

typedef struct { size_t off, len; } rec;

static diatom_core *g_c;
static bool     g_on;
static size_t   g_n;            /* a state's size; a change starts the ring over */
static uint8_t *g_cur;          /* the newest saved state, whole */
static uint8_t *g_next;         /* the one being saved */
static uint8_t *g_enc;          /* its change, coded */
static uint8_t *g_arena;
static size_t   g_arena_sz;
static rec     *g_recs;         /* oldest at g_head */
static int      g_rcap, g_head, g_count;
static bool     g_have_cur;     /* g_cur holds a state */
static bool     g_stepping;
static int      g_every, g_since;
static int      g_speed_rw;       /* states dropped a frame; 0 off */

/* For the summary line */
static unsigned long g_saves, g_steps, g_dropped, g_resets;
static uint64_t g_save_us, g_save_max_us, g_bytes;

static rec *rec_at(int k) { return &g_recs[(g_head + k) % g_rcap]; }

static void drop_oldest(void)
{
	g_head = (g_head + 1) % g_rcap;
	g_count--;
	g_dropped++;
}

static void ring_clear(void)
{
	g_head = g_count = 0;
	g_have_cur = false;
	g_since = 0;
}

static void ring_push(const uint8_t *data, size_t len)
{
	size_t at = 0;

	if (len > g_arena_sz) { ring_clear(); return; }
	if (g_count) {
		rec *nw = rec_at(g_count - 1);

		at = nw->off + nw->len;
		if (at + len > g_arena_sz) at = 0;
	}
	/* The oldest go while they lie where this one goes */
	while (g_count) {
		rec *old = rec_at(0);

		if (old->off + old->len <= at || old->off >= at + len) break;
		drop_oldest();
	}
	if (g_count == g_rcap) drop_oldest();
	memcpy(g_arena + at, data, len);
	*rec_at(g_count) = (rec){ at, len };
	g_count++;
}

static int env_int(const char *name, int def)
{
	const char *v = getenv(name);

	return v && *v ? atoi(v) : def;
}

static void free_all(void)
{
	free(g_cur); free(g_next); free(g_enc); free(g_arena); free(g_recs);
	g_cur = g_next = g_enc = g_arena = NULL;
	g_recs = NULL;
	g_n = 0;
}

static bool size_for(size_t n)
{
	free(g_cur); free(g_next); free(g_enc);
	g_cur = malloc(n);
	g_next = malloc(n);
	g_enc = malloc(n + n / 64 + 16);
	g_n = n;
	ring_clear();
	return g_cur && g_next && g_enc;
}

bool diatom_rewind_start(diatom_core *c)
{
	size_t n, max_kb = (size_t)env_int("DIATOM_REWIND_MAX_KB", 2048);

	diatom_rewind_stop();
	g_c = c;
	g_on = false;
	g_speed_rw = 0;
	g_saves = g_steps = g_dropped = g_resets = 0;
	g_save_us = g_save_max_us = g_bytes = 0;
	if (!env_int("DIATOM_REWIND", 1) || !c->serialize_size || !c->serialize ||
	    !c->unserialize)
		return false;
	if (rg_replay_on()) return false;   /* a replay only plays forwards */
	n = c->serialize_size();
	if (!n || n > max_kb * 1024) {
		printf("diatom: rewind off, a state is %zu KB\n", n / 1024);
		fflush(stdout);
		return false;
	}
	g_every = env_int("DIATOM_REWIND_EVERY", 1);
	if (g_every < 1) g_every = 1;
	g_arena_sz = (size_t)env_int("DIATOM_REWIND_MB", 32) << 20;
	g_rcap = 1 << 16;
	g_arena = malloc(g_arena_sz);
	g_recs = malloc((size_t)g_rcap * sizeof *g_recs);
	if (!g_arena || !g_recs || !size_for(n)) { free_all(); return false; }
	g_on = true;
	g_stepping = false;
	return true;
}

bool diatom_rewind_on(void) { return g_on; }

void diatom_rewind_frame(void)
{
	uint64_t t0, us;
	size_t n;

	if (!g_on || ++g_since < g_every) return;
	g_since = 0;
	t0 = diatom_port_now_us();
	n = g_c->serialize_size();
	if (n != g_n) {
		g_resets++;
		if (!n || !size_for(n)) { g_on = false; return; }
	}
	if (!g_c->serialize(g_next, n)) return;
	if (g_have_cur) {
		size_t len = diatom_rewind_encode(g_cur, g_next, n, g_enc);

		ring_push(g_enc, len);
		g_bytes += len;
	}
	{
		uint8_t *t = g_cur;

		g_cur = g_next;
		g_next = t;
	}
	g_have_cur = true;
	us = diatom_port_now_us() - t0;
	g_saves++;
	g_save_us += us;
	if (us > g_save_max_us) g_save_max_us = us;
}

bool diatom_rewind_step(void)
{
	bool older = true;

	if (!g_on || !g_have_cur) return false;
	if (g_stepping) {
		int k;

		for (k = 0; k < g_speed_rw; k++) {
			rec *nw;

			if (!g_count) { older = k > 0; break; }
			nw = rec_at(g_count - 1);
			if (!diatom_rewind_apply(g_cur, g_n, g_arena + nw->off, nw->len)) {
				ring_clear();
				return false;
			}
			g_count--;
		}
	}
	g_stepping = true;
	g_c->unserialize(g_cur, g_n);
	g_steps++;
	return older;
}

int diatom_rewind_speed(void) { return g_speed_rw; }

int diatom_rewind_speed_step(void)
{
	g_speed_rw = (g_speed_rw + 1) % 5;
	return g_speed_rw;
}

void diatom_rewind_set_speed(int speed)
{
	g_speed_rw = speed < 0 ? 0 : speed > 4 ? 4 : speed;
}

void diatom_rewind_off(void) { g_speed_rw = 0; }

void diatom_rewind_released(void)
{
	if (!g_stepping) return;
	g_stepping = false;
	g_since = 0;
	/* As a loaded state: progress toward achievements belongs to a timeline
	 * that no longer exists (src/save.c) */
	diatom_cheevos_runtime_reset();
}

void diatom_rewind_stop(void)
{
	if (g_on && g_saves) {
		double secs = 0.0;

		/* What the ring holds now, in seconds of play at 60 fps */
		if (g_count) secs = (double)g_count * g_every / 60.0;
		printf("diatom: rewind state %zu KB every %d frames, save avg %.2f ms "
		       "max %.2f ms, change avg %.1f KB, ring %d (%.0f s) of %zu MB, "
		       "%lu stepped back, %lu dropped, %lu resized\n",
		       g_n / 1024, g_every, g_save_us / 1000.0 / g_saves,
		       g_save_max_us / 1000.0,
		       g_saves > 1 ? g_bytes / 1024.0 / (g_saves - 1) : 0.0,
		       g_count, secs, g_arena_sz >> 20, g_steps, g_dropped, g_resets);
		fflush(stdout);
	}
	free_all();
	g_on = false;
}
