/* Values and file names the ARC-S launcher and Diatom's port must
 * agree on. Kept identical in diatom (port/arcs_shared.h) and TortOS
 * (src/device/arcs_shared.h); check-pads compares them. The evidence behind
 * the numbers is in each repo's DECISIONS.md. */
#ifndef ARCS_SHARED_H
#define ARCS_SHARED_H

#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Volume windows, as attenuation from raw 255 at levels 20 and 1, so both
 * sides round levels the same way. The speaker's and headphones' are the
 * Pixel 2's. */
#define SPK_ATT_TOP     0
#define SPK_ATT_BOTTOM  87
#define HP_ATT_TOP      11
#define HP_ATT_BOTTOM   188
#define HDMI_ATT_TOP    0
#define HDMI_ATT_BOTTOM 107
#define USB_ATT_TOP     11
#define USB_ATT_BOTTOM  188

/* Software volumes plastron's ALSA config puts in front of HDMI and a DAC,
 * on the RK817's card */
#define HDMI_CTL        "HDMI Playback Volume"
#define USB_CTL         "USB Playback Volume"

/* Backlight rungs, equal ratios from the panel's lowest visible level */
static const unsigned char bright_ladder[] = {
	17, 22, 28, 36, 46, 58, 74, 95, 122, 156, 199, 255
};

/* Files in /tmp shared between the launcher (TortOS) and Diatom's port. A
 * reboot clears them. Text files are written whole by arcs_write_whole.
 *
 *   LEVELS_FILE          volume per output, below. Both write; both read.
 *   BEZEL_FILE           the panel's overlay, "x y w h opacity integer path"
 *   BEZEL_HDMI_FILE      HDMI's, rect in 1920x1080 pixels. TortOS writes both
 *                        before each game and change; Diatom reads the one
 *                        for its output. Absent: no overlay.
 *   CORE_FILE            "name version" of the core Diatom loaded; TortOS
 *                        reads it for Info.
 *   PAUSE_SCREEN         BMP of the composed screen, written by Diatom when a
 *                        game pauses, before it reports PAUSED; TortOS's menu
 *                        backdrop.
 *   SETTINGS_OUTPUT_FILE "1" or "0": whether the settings TortOS last sent
 *                        were HDMI's. Diatom reads it when the cable moves.
 *   OUTPUT_MOVED_FILE    created by Diatom before pausing for the new
 *                        output's settings; TortOS removes it and resumes.
 *   HDMI_MOVED_FILE      created by TortOS when its menu changes the HDMI
 *                        mode; Diatom removes it and rebuilds the output.
 *   PERF_FILE            the performance overlay: "level record" (level 0
 *                        off, 1 FPS, 2 graph, 3 full; record 0 or 1), then
 *                        the game's name. TortOS writes it before each game
 *                        and on a change; Diatom's port reads it four times
 *                        a second. Absent: off.
 *   DISC_FILE            the disc mark the game's shelf has: "0" none or off,
 *                        "1" a disc, "2" the Famicom Disk System's card.
 *                        TortOS writes it before each game and on a change;
 *                        Diatom's port reads it twice a second.
 *   REPLAY_REQUEST_FILE  a recording to replay: its path without an extension,
 *                        on one line. A benchmark writes it from outside;
 *                        TortOS takes it at the shelf, removes it and starts
 *                        the recording's game as a replay (RUN's replay=).
 *
 * The controllers' four files (/tmp/arcs-pads*) are in arcs_pads_rules.h. */
#define LEVELS_FILE          "/tmp/arcs-levels"
#define BEZEL_FILE           "/tmp/arcs-bezel"
#define BEZEL_HDMI_FILE      "/tmp/arcs-bezel-hdmi"
#define CORE_FILE            "/tmp/arcs-core"
#define PAUSE_SCREEN         "/tmp/arcs-pause-screen.bmp"
#define SETTINGS_OUTPUT_FILE "/tmp/arcs-settings-output"
#define OUTPUT_MOVED_FILE    "/tmp/arcs-output-moved"
#define HDMI_MOVED_FILE      "/tmp/arcs-hdmi-moved"
#define PERF_FILE            "/tmp/arcs-perf"
#define DISC_FILE            "/tmp/arcs-disc"
#define REPLAY_REQUEST_FILE  "/tmp/arcs-replay-request"

/* Writes text to path.new and renames it over path, so a reader sees the old
 * file or the new one, never part of one. False on any failure, the old file
 * left as it was. */
static inline bool arcs_write_whole(const char *path, const char *text)
{
	char tmp[256];
	FILE *f;
	bool ok;

	if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp) return false;
	if (!(f = fopen(tmp, "w"))) return false;
	ok = fputs(text, f) >= 0;
	ok = fclose(f) == 0 && ok;
	if (ok && rename(tmp, path) == 0) return true;
	unlink(tmp);
	return false;
}

/* Cached HDMI connector state, read without probing the monitor: 1 connected,
 * 0 disconnected, -1 unavailable. */
static inline int arcs_hdmi_status(void)
{
	char buf[16] = { 0 };
	int fd = open("/sys/class/drm/card0-HDMI-A-1/status", O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0) return -1;
	n = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (n <= 0) return -1;
	return !strncmp(buf, "connected", 9);
}

/* Cable changes, debounced for one second. The first reading, or one after a
 * polling gap of a second or more, counts at once: the cable has settled. */
typedef struct { int stable, cand; unsigned long since, last; } arcs_cable;
#define ARCS_CABLE_INIT { -2, -2, 0, 0 }

static inline int arcs_cable_step(arcs_cable *c, int raw, unsigned long now_ms)
{
	if (c->stable == -2 || now_ms - c->last >= 1000) {
		c->last = now_ms;
		return c->stable = c->cand = raw;
	}
	c->last = now_ms;
	if (raw != c->cand) {
		c->cand = raw;
		c->since = now_ms;
	} else if (raw != c->stable && now_ms - c->since >= 1000) {
		c->stable = raw;
	}
	return c->stable;
}

/* An HDMI mode as the pick needs it, filled from either side's DRM type */
typedef struct { int w, h; long long mhz; bool interlaced, preferred; } arcs_mode;

/* Refresh rate in mHz from the pixel clock (kHz) and the totals; 0 if unknown */
static inline long long arcs_mode_mhz(int clock_khz, int htotal, int vtotal)
{
	long long total = (long long)htotal * vtotal;

	return total ? clock_khz * 1000000LL / total : 0;
}

/* Picks the requested size, then 720p, then 1080p, progressive only and
 * nearest 60 Hz; else the preferred mode; else the first. */
static inline int arcs_hdmi_pick(const arcs_mode *m, int n, int want_w, int want_h)
{
	const int sizes[3][2] = { { want_w, want_h }, { 1280, 720 }, { 1920, 1080 } };
	int s, i, best = -1;
	long long best_off = 0;

	for (s = 0; s < 3 && best < 0; s++)
		for (i = 0; i < n; i++) {
			long long off;

			if (m[i].w != sizes[s][0] || m[i].h != sizes[s][1] || m[i].interlaced || !m[i].mhz)
				continue;
			off = llabs(m[i].mhz - 60000);
			if (best < 0 || off < best_off) { best = i; best_off = off; }
		}
	for (i = 0; i < n && best < 0; i++)
		if (m[i].preferred) best = i;
	return best < 0 ? 0 : best;
}

/* LEVELS_FILE holds each output's volume level, -1 when not known yet:
 * "spk=N hp=N hdmi=N usb=N\n". Older files with two or three fields still
 * read. */
enum { ARCS_LV_SPK, ARCS_LV_HP, ARCS_LV_HDMI, ARCS_LV_USB, ARCS_LV_N };

static inline bool arcs_levels_parse(const char *line, int lv[ARCS_LV_N])
{
	lv[ARCS_LV_SPK] = lv[ARCS_LV_HP] = lv[ARCS_LV_HDMI] = lv[ARCS_LV_USB] = -1;
	if (sscanf(line, "spk=%d hp=%d hdmi=%d usb=%d", &lv[ARCS_LV_SPK], &lv[ARCS_LV_HP],
	           &lv[ARCS_LV_HDMI], &lv[ARCS_LV_USB]) >= 2)
		return true;
	lv[ARCS_LV_SPK] = lv[ARCS_LV_HP] = lv[ARCS_LV_HDMI] = lv[ARCS_LV_USB] = -1;
	return false;
}

static inline int arcs_levels_format(char *buf, size_t n, const int lv[ARCS_LV_N])
{
	return snprintf(buf, n, "spk=%d hp=%d hdmi=%d usb=%d\n", lv[ARCS_LV_SPK],
	                lv[ARCS_LV_HP], lv[ARCS_LV_HDMI], lv[ARCS_LV_USB]);
}

static inline bool arcs_levels_read(int lv[ARCS_LV_N])
{
	char line[96] = "";
	FILE *f = fopen(LEVELS_FILE, "r");

	if (f) {
		if (!fgets(line, sizeof line, f)) line[0] = '\0';
		fclose(f);
	}
	return arcs_levels_parse(line, lv);
}

static inline bool arcs_levels_write(const int lv[ARCS_LV_N])
{
	char line[96];

	arcs_levels_format(line, sizeof line, lv);
	return arcs_write_whole(LEVELS_FILE, line);
}

#endif
