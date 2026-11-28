/* A core's lights and discs: src/rikugame_disc.h */
#include "rikugame_disc.h"

#include <stdio.h>
#include <string.h>

#include "diatom.h"
#include "diatom_port.h"
#include "libretro.h"
#include "rikugame_replay.h"

__attribute__((weak)) void diatom_port_disc_led(bool on) { (void)on; }
__attribute__((weak)) void diatom_port_disc_side(int side) { (void)side; }

void rg_disc_led(int led, int state)
{
	if (led == RG_DISC_LED)       diatom_port_disc_led(state != 0);
	else if (led == RG_DISC_SIDE) diatom_port_disc_side(state > 0 ? state : 0);
}

/* ---- disc control ----------------------------------------------------------- */

#define RG_DISC_OWNERS 32

/* Each core's interface, the old one held in the new one's first fields */
static struct {
	const void *owner;
	struct retro_disk_control_ext_callback cb;
	bool declared;
} g_owner[RG_DISC_OWNERS];
static int g_cur = -1;

static bool     g_running;        /* a game is loaded and has started */
static int      g_want = -1;      /* the disc the next game starts on */
static char     g_want_path[1024];
static bool     g_tray_open;      /* opened by a choice, closing after its time */
static uint64_t g_tray_last;      /* the last turn's time; 0 before the first */
static uint64_t g_tray_played;    /* the play added up since the choice */

static const struct retro_disk_control_ext_callback *cb(void)
{
	return g_cur >= 0 && g_owner[g_cur].declared ? &g_owner[g_cur].cb : NULL;
}

void rg_disc_bind(const void *owner)
{
	int i, free_ = -1;

	for (i = 0; i < RG_DISC_OWNERS; i++) {
		if (g_owner[i].owner == owner) { g_cur = i; return; }
		if (!g_owner[i].owner && free_ < 0) free_ = i;
	}
	g_cur = free_;
	if (free_ >= 0) {
		memset(&g_owner[free_], 0, sizeof g_owner[free_]);
		g_owner[free_].owner = owner;
	}
}

void rg_disc_control(const void *callbacks, bool ext)
{
	struct retro_disk_control_ext_callback *c;

	if (g_cur < 0 || !callbacks) return;
	c = &g_owner[g_cur].cb;
	memset(c, 0, sizeof *c);
	if (ext) {
		memcpy(c, callbacks, sizeof *c);
	} else {
		const struct retro_disk_control_callback *o = callbacks;

		c->set_eject_state     = o->set_eject_state;
		c->get_eject_state     = o->get_eject_state;
		c->get_image_index     = o->get_image_index;
		c->set_image_index     = o->set_image_index;
		c->get_num_images      = o->get_num_images;
		c->replace_image_index = o->replace_image_index;
		c->add_image_index     = o->add_image_index;
	}
	g_owner[g_cur].declared = c->get_num_images && c->get_image_index &&
	                          c->set_image_index && c->set_eject_state;
}

void rg_disc_before_load(void)
{
	const struct retro_disk_control_ext_callback *c = cb();

	if (g_want >= 0 && g_want_path[0] && c && c->set_initial_image) {
		bool ok = c->set_initial_image((unsigned)g_want, g_want_path);

		fprintf(stderr, "diatom: starting on disc %d%s\n", g_want + 1,
		        ok ? "" : " refused by the core");
	}
	g_want = -1;
	g_want_path[0] = '\0';
}

void rg_disc_emit(void)
{
	const struct retro_disk_control_ext_callback *c = cb();
	char path[1024] = "";
	unsigned n, i;
	char *p;

	if (!g_running || !c || (n = c->get_num_images()) < 2) {
		diatom_proto_send("DISCS\tcount=0");
		return;
	}
	i = c->get_image_index();
	if (c->get_image_path && !c->get_image_path(i, path, sizeof path)) path[0] = '\0';
	for (p = path; *p; p++)
		if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' ';
	diatom_proto_send("DISCS\tcount=%u\tindex=%u\tpath=%s", n, i, path);
}

void rg_disc_started(void)
{
	const struct retro_disk_control_ext_callback *c = cb();

	g_running = true;
	g_tray_open = false;
	if (c && c->get_num_images() > 1) rg_disc_emit();
}

static void tray_close(void)
{
	const struct retro_disk_control_ext_callback *c = cb();

	if (g_tray_open && c) c->set_eject_state(false);
	g_tray_open = false;
	g_tray_last = g_tray_played = 0;
}

void rg_disc_set(int index, const char *path)
{
	const struct retro_disk_control_ext_callback *c = cb();

	if (rg_replay_holds()) {   /* the recording's discs stay */
		rg_disc_emit();
		return;
	}
	if (!g_running) {
		g_want = index;
		snprintf(g_want_path, sizeof g_want_path, "%s", path ? path : "");
		return;
	}
	if (!c || index < 0 || (unsigned)index >= c->get_num_images()) {
		rg_disc_emit();
		return;
	}
	if ((unsigned)index != c->get_image_index()) {
		if (!c->get_eject_state || !c->get_eject_state()) c->set_eject_state(true);
		g_tray_open = true;
		g_tray_last = g_tray_played = 0;
		if (!c->set_image_index((unsigned)index)) {
			fprintf(stderr, "diatom: the core refused disc %d\n", index + 1);
			tray_close();
		} else {
			fprintf(stderr, "diatom: disc %d in, the tray closes after %d ms of play\n",
			        index + 1, RG_DISC_TRAY_US / 1000);
		}
	}
	rg_disc_emit();
}

void rg_disc_tick(uint64_t now_us)
{
	uint64_t d;

	if (!g_tray_open) return;
	/* Play, not time: a longer step is the in-game menu's, or a stall */
	d = g_tray_last ? now_us - g_tray_last : 0;
	g_tray_last = now_us ? now_us : 1;
	g_tray_played += d < RG_DISC_TURN_MAX_US ? d : RG_DISC_TURN_MAX_US;
	if (g_tray_played >= RG_DISC_TRAY_US) tray_close();
}

void rg_disc_reset(void)
{
	diatom_port_disc_led(false);
	diatom_port_disc_side(0);
	tray_close();
	g_running = false;
	g_want = -1;
	g_want_path[0] = '\0';
}

bool rg_disc_state(bool *open, unsigned *index)
{
	const struct retro_disk_control_ext_callback *c = cb();

	if (!g_running || !c) return false;
	*open = c->get_eject_state ? c->get_eject_state() : g_tray_open;
	*index = c->get_image_index();
	return true;
}

void rg_disc_path(unsigned index, char *path, size_t cap)
{
	const struct retro_disk_control_ext_callback *c = cb();

	if (cap) path[0] = '\0';
	if (c && c->get_image_path && cap && !c->get_image_path(index, path, cap)) path[0] = '\0';
}

void rg_disc_replay(int open, int index)
{
	const struct retro_disk_control_ext_callback *c = cb();

	if (!g_running || !c) return;
	if (open >= 0) c->set_eject_state(open != 0);
	if (index >= 0 && !c->set_image_index((unsigned)index))
		fprintf(stderr, "diatom: replay: the core refused disc %d\n", index + 1);
}
