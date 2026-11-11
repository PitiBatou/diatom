/* Anbernic RG ARC-S port.
 *
 * port/pixel2.c, the GKD Pixel 2's, made over for the ARC-S: the same system
 * (plastron) and the same shape of panel, mounted the other way round. What
 * differs is marked where it is - the turn (to_clip), the buttons (keymap),
 * the sound card, found by name (mixer_open), the speaker and the headphones
 * each keeping a volume of their own (levels), and HDMI, picked over the
 * panel when a cable is in at start, as the launcher's src/device/arcs.c
 * picks it, in a 4:3 frame of the mode (kms_find, hdmi_pick, target_set).
 * Measurements quoted from the Pixel 2 are marked as
 * its; the ARC-S's volume windows and backlight rungs are still the Pixel's.
 *
 * The ARC-S is an RK3566 with a Mali-G52 and a 640x480 panel that is
 * physically 480x640 portrait, mounted turned. Its system is plastron:
 * mainline Linux, Mesa's Panfrost, SDL2 with ALSA, no udev, no fbdev.
 *
 * Presentation is OpenGL ES 3 on a GBM surface, page-flipped through KMS by a
 * thread of its own. present() copies the core's frame into a latest-wins
 * mailbox and returns; the thread uploads it as a texture, draws it scaled and
 * turned in one quad, and flips at the panel's rate. That is the Brick's flip
 * thread with the blit moved to the GPU, because the CPU blit measured 7.7 ms
 * a frame here against a SNES core that already takes 10.5.
 *
 * The panel's orientation never leaves this file: the surface is reported as
 * 640x480, and the turn is in the quad's vertices.
 *
 * The display is shared with the launcher by DRM master, held only between the
 * first present after a stop and the end of the next present_stop.
 *
 * SDL2 provides audio and the clock only. Buttons are read straight from the
 * kernel's input devices, found by what they report.
 *
 * This file does not include libretro.h and must never need to.
 */
#include <SDL.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <drm_fourcc.h>
#include <gbm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <math.h>
#include <unistd.h>

#include "diatom_port.h"
#include "ladder.h"
#include "port_clock.h"
#include "port_cpufreq.h"
#define ARCS_PADS_CLAIM             /* this side feeds the game: players claimed */
#include "arcs_pads.h"      /* RikuGame: external controllers */

#define AUDIO_RATE 48000
/* Capacity in FRAMES, the Brick's figure: 4096 at 48 kHz is about 85 ms, with
 * rate control holding it near half. Measured here 2026-10-01 through the
 * desktop port and the system's dmix: 1,200 frames of Contra, nothing dropped,
 * the queue between 131 and 2912. */
#define AUDIO_BUFFER_FRAMES 4096
#define AUDIO_FRAME_BYTES   (2 * (int)sizeof(int16_t))

/* ---------- the display ---------------------------------------------------- */

static int                 g_drm_fd = -1;
static struct gbm_device  *g_gbm;
static struct gbm_surface *g_gbm_surface;
static struct gbm_bo      *g_shown_bo;      /* on glass, released after the next flip */
static uint32_t            g_crtc_id, g_connector_id;
static int                 g_crtc_pipe;     /* index in the resources, for vblank waits */
static drmModeModeInfo     g_mode;
static bool                g_crtc_lit;      /* something already scans out on the CRTC */
static bool                g_have_master;

static EGLDisplay g_egl_display = EGL_NO_DISPLAY;
static EGLContext g_egl_context = EGL_NO_CONTEXT;
static EGLSurface g_egl_surface = EGL_NO_SURFACE;
static EGLConfig  g_egl_config;     /* kept for a new surface when the cable moves */

/* The panel in its own terms, and the surface as the host sees it. On this
 * device the panel is 480x640 and the surface 640x480; g_turned says the two
 * differ. On HDMI "the panel" is the HDMI mode, unturned, and the surface
 * stays the panel's 640x480, so a game is laid out exactly as on the panel and
 * scaled up in the same quad. */
static int  g_panel_w, g_panel_h;
static int  g_surface_w, g_surface_h;
static bool g_turned;
static bool g_capture_panel;   /* a capture laid out as the panel is, overlay and all */
static volatile unsigned g_game_turns;   /* the core's own quarter turns, SET_ROTATION */

bool diatom_port_set_rotation(unsigned quarter_turns)
{
	g_game_turns = quarter_turns & 3;
	return true;
}
static bool g_on_hdmi;

/* Where the surface lands on the target being drawn, unturned (target_set):
 * all of it, unless the target is wider or taller than the surface's 4:3 -
 * HDMI, 960x720 in the middle of 1280x720. */
static float g_pic_x, g_pic_y, g_pic_w, g_pic_h;
static int   g_target_w, g_target_h;

/* Frames handed over by present(). Three, with the Brick's roles: front is
 * the last one drawn (kept for a capture), inflight is being drawn now,
 * pending is published and waiting. present() writes into whichever holds no
 * role and steals pending when all three are taken. Latest wins. */
#define MAILBOX_FRAMES 3
typedef struct {
	uint8_t      *pixels;
	size_t        cap;
	int           w, h;
	size_t        pitch;
	diatom_pixfmt fmt;
	diatom_rect   dst;
	diatom_filter filter;
} mailbox_frame;

static mailbox_frame    g_frames[MAILBOX_FRAMES];
static pthread_t        g_thread;
static pthread_mutex_t  g_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t   g_cv = PTHREAD_COND_INITIALIZER;     /* work for the thread */
static pthread_cond_t   g_idle = PTHREAD_COND_INITIALIZER;   /* the thread went idle */
static int              g_front = -1, g_inflight = -1, g_pending = -1;
static bool             g_thread_running, g_thread_stop;
static bool             g_want_blank;       /* present_stop(BLANK) asked for black */
static bool             g_blanking;
static const char      *g_capture_path;     /* a capture asked for, and its answer */
static bool             g_capture_ok;
static bool             g_presented;        /* anything presented since the last stop */

/* Startup handshake: the EGL context belongs to the thread, so the thread
 * builds it and init waits to hear whether that worked. */
static int              g_thread_ready;     /* 0 waiting, 1 ok, -1 failed */

static bool g_present_debug;

/* GL objects, all owned by the thread. */
static GLuint g_prog_plain, g_prog_sharp, g_prog_solid;
static GLuint g_frame_tex, g_overlay_tex;
static int    g_tex_w = -1, g_tex_h = -1;
static diatom_pixfmt g_tex_fmt;

/* ---------- the overlay and the level bar ----------------------------------- */

/* The overlay from diatom_port_overlay: a borrowed pointer, not a copy (see
 * diatom_port.h). The thread uploads it under g_mx, and the host's next call
 * takes g_mx first, so the buffer is never read after the host lets go of it. */
static const uint8_t *g_ov;
static int            g_ov_w, g_ov_h;
static uint64_t       g_ov_until;
static bool           g_ov_dirty;           /* a new image to upload */

static uint64_t g_osd_until;
static int      g_osd_level, g_osd_max, g_osd_kind;   /* kind 0 volume, 1 brightness */
static bool     g_lowbat, g_lowbat_blink;   /* the low-battery disc; under g_mx */

/* ---------- levels ---------------------------------------------------------- */

/* Output gain, by ioctl on the RK817's control device, with the kernel's struct
 * vendored the way the Brick port does it (see port/brick.c for why a raw
 * ioctl and not alsa-lib). The RK817's "Master Playback Volume" is 0-255, two
 * channels, and not inverted: 255 is 0 dB, 0 is -95 dB, 0.375 dB a step (read
 * with amixer on the ARC-S, 2026-10-30). It has no switch; speaker or
 * headphones is the "Internal Speakers Switch", which the system's jackswitch
 * daemon drives, not us.
 *
 * The RK817 is card 1 here, not 0: the HDMI output is card 0. Found by its
 * name (mixer_open). */
struct dm_ctl_elem_id {
	unsigned int numid; int iface; unsigned int device, subdevice;
	unsigned char name[44]; unsigned int index;
};
struct dm_aes_iec958 {
	unsigned char status[24], subcode[147], pad, dig_subframe[4];
};
struct dm_ctl_elem_value {
	struct dm_ctl_elem_id id;
	unsigned int indirect: 1;
	union {
		union { long value[128]; long *value_ptr; } integer;
		union { long long value[64]; long long *value_ptr; } integer64;
		union { unsigned int item[128]; unsigned int *item_ptr; } enumerated;
		union { unsigned char data[512]; unsigned char *data_ptr; } bytes;
		struct dm_aes_iec958 iec958;
	} value;
	unsigned char reserved[128];
};
#define DM_CTL_ELEM_READ   _IOWR('U', 0x12, struct dm_ctl_elem_value)
#define DM_CTL_ELEM_WRITE  _IOWR('U', 0x13, struct dm_ctl_elem_value)

#define GAIN_CTL     "Master Playback Volume"
#define GAIN_LEVELS  20         /* what the USER moves in: 20 steps of 5% */

/* The windows the twenty levels spread over, as ATTENUATION from the
 * register's top: 0 is 255, 0 dB.
 *
 * The Pixel 2's, set there by ear with a game playing, as the Brick's were (the
 * steps taken are in TortOS's src/device/pixel2.c); the ARC-S's are still to
 * be set. Speaker: level 20 on raw
 * 255, level 1 on raw 172, about 31 dB. Headphones (Apple EarPods): level 20
 * on raw 244, level 1 on raw 76, about 63 dB. The windows below are the ones
 * that land levels 1 and 20 exactly there with the rounding both sides share.
 *
 * Level 0 is raw 0, -95 dB, as the cut: the control has no switch. Whether
 * that is silent by ear is also unmeasured.
 *
 * Attenuation, not raw, because that is how TortOS's launcher holds it (its
 * src/device/pixel2.c): its shared ladder arithmetic was written for the
 * Brick's inverted register, loud end low, and attenuation is that shape. The
 * same numbers and the same rounding on both sides, for the reason brick.c
 * gives: a level that crosses the socket has to mean the same thing on both.
 * Change one, change the other. */
/* ARC-S: the Pixel 2's windows for now, a starting guess; to be set by ear
 * here, the speaker's above all, as its amplifier is fed from the headphone
 * outputs. TortOS's src/device/arcs.c holds the same numbers. */
#define GAIN_RAW_MAX    255
#define SPK_ATT_TOP     0
#define SPK_ATT_BOTTOM  87
#define HP_ATT_TOP      11
#define HP_ATT_BOTTOM   188

/* A USB-C DAC's volume (OTG host support, 2026-11-07): "USB Playback Volume"
 * on the RK817's card, a software one in front of the DAC in plastron's ALSA
 * config (its pcm.usb), as on the Pixel 2; the launcher adds it at start and
 * turns the DAC's own to full (TortOS's src/device/arcs.c). The headphones'
 * window, as the Pixel 2's. Change one, change the other. */
#define USB_CTL         "USB Playback Volume"
#define USB_ATT_TOP     11
#define USB_ATT_BOTTOM  188

/* HDMI's volume is a software one, "HDMI Playback Volume" on the RK817's card,
 * in front of the HDMI output in plastron's ALSA config (its pcm.hdmi); the
 * launcher adds it at start (TortOS's src/device/arcs.c, hdmi_volume_create).
 * The same 0-255 at 0.375 dB a step, and the same window: a starting guess,
 * level 20 at 0 dB, level 1 at -40 dB. Change one, change the other. */
#define HDMI_CTL        "HDMI Playback Volume"
#define HDMI_ATT_TOP    0
#define HDMI_ATT_BOTTOM 107

static bool g_muted;                /* the launcher's */
static int  g_mixer_fd = -1;
static int  g_level = -1;           /* the position last read or written; -1 none */

/* Backlight, /sys/class/backlight/backlight, 0-255, 0 is off. The same rungs
 * as TortOS's src/device/pixel2.c, which says how they were found: the device
 * tree's brightness-levels table sends 1 to 17 all to the same output, so the
 * Brick's rungs (2, 4, 8, 16) were four steps of one brightness. 17 is the
 * floor, and the panel went black below it (checked by eye 2026-10-02 on the
 * PWM directly); the rungs are equal ratios from there to 255, since
 * brightness is perceived in ratios (spike 2026-08-26). */
/* ARC-S: the same path and the Pixel's rungs for now, not yet checked by eye
 * on this panel (whose levels are linear, ROCKNIX's patch 0015). TortOS's
 * src/device/arcs.c holds the same rungs. */
#define BACKLIGHT "/sys/class/backlight/backlight/brightness"
#define BACKLIGHT_POWER "/sys/class/backlight/backlight/bl_power"
static const unsigned char bright_ladder[] = {
	17, 22, 28, 36, 46, 58, 74, 95, 122, 156, 199, 255
};
#define BRIGHT_LEVELS ((int)(sizeof bright_ladder / sizeof bright_ladder[0]) - 1)

/* ---------- input ----------------------------------------------------------- */

#define BITS_PER_LONG   (8 * (int)sizeof(long))
#define NLONGS(max)     (((max) + BITS_PER_LONG) / BITS_PER_LONG)
#define BIT_IS_SET(a,b) (((a)[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1UL)

static int      g_pad_fd = -1;      /* the gamepad: "rg_arc_joypad" */
static int      g_keys_fd = -1;     /* the volume keys: "gpio-keys-vol" */
static int      g_jack_fd = -1;     /* the codec's jack switch */
static uint32_t g_buttons;
static uint32_t g_ext;              /* RikuGame: external pads' buttons (arcs_pads.h) */
static bool     g_ext_on;           /* their look begun, at the first game */
static bool     g_input_debug;

/* Kernel code -> Diatom button.
 *
 * The codes are the device tree's (mainline's rk3566-anbernic-rg-arc.dtsi
 * with ROCKNIX's patch 0005), and the labels are MEASURED: each key pressed
 * with evtest on 2026-10-30. The caps marked A, B, X, Y send EAST, SOUTH,
 * NORTH, WEST (305, 304, 307, 308; the device tree's own node labels have A
 * and B the other way round). Mapped by the label on the cap, as on the
 * Pixel 2, so the cap marked A is the game's A. C (306) and Z (309), the
 * ARC's third column, are Diatom's C and Z, R3 and L3 to a core unless the
 * launcher's map for the system puts them elsewhere (TortOS's
 * src/device/arcs.c holds those maps, per system and core: a game gets its
 * own pad's layout, not the labels). The d-pad is four
 * keys, L2 and R2 are real keys, and MODE (BTN_MODE, which the system's
 * adc-keys reads and hands to the joypad's device) is MENU. */
static const struct { int code; int btn; } keymap[] = {
	{ BTN_DPAD_UP,    DIATOM_BTN_UP },    { BTN_DPAD_DOWN,  DIATOM_BTN_DOWN },
	{ BTN_DPAD_LEFT,  DIATOM_BTN_LEFT },  { BTN_DPAD_RIGHT, DIATOM_BTN_RIGHT },
	{ BTN_EAST,       DIATOM_BTN_A },     { BTN_SOUTH,      DIATOM_BTN_B },
	{ BTN_NORTH,      DIATOM_BTN_X },     { BTN_WEST,       DIATOM_BTN_Y },
	{ BTN_TL,         DIATOM_BTN_L1 },    { BTN_TR,         DIATOM_BTN_R1 },
	{ BTN_TL2,        DIATOM_BTN_L2 },    { BTN_TR2,        DIATOM_BTN_R2 },
	{ BTN_SELECT,     DIATOM_BTN_SELECT },{ BTN_START,      DIATOM_BTN_START },
	{ BTN_C,          DIATOM_BTN_C },     { BTN_Z,          DIATOM_BTN_Z },
	{ BTN_MODE,       DIATOM_BTN_MENU },
};

/* ---------- audio ----------------------------------------------------------- */

static SDL_AudioDeviceID g_audio;
static char              g_audio_dev[128];

static void port_logf(diatom_log_level lvl, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));

static void port_logf(diatom_log_level lvl, const char *fmt, ...)
{
	char msg[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	diatom_port_log(lvl, msg);
}

/* ==================== levels ================================================ */

/* The gamepad, the volume keys and the headphone jack, found by what each
 * reports, not by number - there is no udev here, and enumeration order is not
 * a promise.
 *
 * In one pass, keeping the nodes it wants and closing only the rest (the power
 * key, which the launcher watches). Closing an evdev descriptor waits out an
 * RCU grace period in the kernel (evdev_detach_client), 10 to 50 ms each on
 * this device while the boot is busy; TortOS's scan of the same kind spent
 * about 190 ms of its startup in close(), measured 2026-10-02, and this port's
 * scan was the same shape - one per device, closing everything passed over. */
static void input_scan(void)
{
	unsigned long keys[NLONGS(KEY_MAX)], sw[NLONGS(SW_MAX)];
	char name[64];
	char path[32];
	int i, fd;

	for (i = 0; i < 32; i++) {
		bool kept = true;

		snprintf(path, sizeof path, "/dev/input/event%d", i);
		if ((fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC)) < 0) continue;
		memset(keys, 0, sizeof keys);
		memset(sw, 0, sizeof sw);
		ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
		ioctl(fd, EVIOCGBIT(EV_SW, sizeof sw), sw);
		/* RikuGame: the device's own by name as well: an external pad has a
		 * South button and its keyboard half volume keys, and one plugged in
		 * at boot can come first (2026-11-08, a GameSir took their places) */
		memset(name, 0, sizeof name);
		ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
		if      (g_pad_fd < 0  && BIT_IS_SET(keys, BTN_SOUTH) &&
		         !strcmp(name, "rg_arc_joypad"))                      g_pad_fd = fd;
		else if (g_keys_fd < 0 && BIT_IS_SET(keys, KEY_VOLUMEUP) &&
		         !strcmp(name, "gpio-keys-vol"))                      g_keys_fd = fd;
		else if (g_jack_fd < 0 && BIT_IS_SET(sw, SW_HEADPHONE_INSERT) &&
		         !strcmp(name, "rk817_ext Headphones"))  g_jack_fd = fd;
		else kept = false;
		if (!kept) close(fd);
	}
}

/* Is there a plug in the headphone jack? SW_HEADPHONE_INSERT on the codec's
 * input device ("rk817_ext Headphones"), found by input_scan. */
static void jack_open(void)
{
	if (g_jack_fd < 0) input_scan();
	if (g_jack_fd < 0)
		diatom_port_log(DIATOM_LOG_WARN, "arcs: no headphone jack input; "
		                "volume uses the speaker window");
}

static int jack_present(void)
{
	unsigned long bits[NLONGS(SW_MAX)];

	if (g_jack_fd < 0) return 0;
	memset(bits, 0, sizeof bits);
	if (ioctl(g_jack_fd, EVIOCGSW(sizeof bits), bits) < 0) return 0;
	return BIT_IS_SET(bits, SW_HEADPHONE_INSERT) ? 1 : 0;
}

/* ARC-S: the output whose level is in use: a DAC when the launcher sent this
 * its "usb" device, the headphones when a plug is in, HDMI when it sent
 * "hdmi", else the speaker. */
enum { OUT_SPK, OUT_HP, OUT_HDMI, OUT_USB, OUT_N };

static int out_now(void)
{
	return !strcmp(g_audio_dev, "usb") ? OUT_USB : jack_present() ? OUT_HP
	     : !strcmp(g_audio_dev, "hdmi") ? OUT_HDMI : OUT_SPK;
}

static int att_top(void)
{
	int o = out_now();
	return o == OUT_HP ? HP_ATT_TOP : o == OUT_HDMI ? HDMI_ATT_TOP
	     : o == OUT_USB ? USB_ATT_TOP : SPK_ATT_TOP;
}

static int att_bot(void)
{
	int o = out_now();
	return o == OUT_HP ? HP_ATT_BOTTOM : o == OUT_HDMI ? HDMI_ATT_BOTTOM
	     : o == OUT_USB ? USB_ATT_BOTTOM : SPK_ATT_BOTTOM;
}

/* The window is attenuation from the register's top (port/ladder.h), and
 * position 0 is then replaced by the cut. */
static int level_to_raw(int lv)
{
	if (lv <= 0) return 0;
	return GAIN_RAW_MAX - ladder_window_raw(lv, GAIN_LEVELS, att_top(), att_bot());
}

static int raw_to_level(int raw)
{
	return ladder_window_pos(GAIN_RAW_MAX - raw, GAIN_LEVELS, att_top(), att_bot());
}

static int ctl_io(const char *name, long *val, int write)
{
	struct dm_ctl_elem_value v;

	if (g_mixer_fd < 0) return -1;
	memset(&v, 0, sizeof v);
	v.id.iface = 2;                                 /* SNDRV_CTL_ELEM_IFACE_MIXER */
	snprintf((char *)v.id.name, sizeof v.id.name, "%s", name);
	if (write) {
		/* Both channels: a stereo control written in one leaves the other
		 * where it was, which reads as a balance problem. */
		v.value.integer.value[0] = *val;
		v.value.integer.value[1] = *val;
		if (ioctl(g_mixer_fd, DM_CTL_ELEM_WRITE, &v) < 0) {
			port_logf(DIATOM_LOG_WARN, "arcs: mixer rejected '%s' = %ld",
			          name, *val);
			return -1;
		}
		return 0;
	}
	if (ioctl(g_mixer_fd, DM_CTL_ELEM_READ, &v) < 0) return -1;
	*val = v.value.integer.value[0];
	return 0;
}

/* The control of the output in use: HDMI's own, the DAC's, or the codec's */
static int gain_io(long *val, int write)
{
	int o = out_now();

	return ctl_io(o == OUT_HDMI ? HDMI_CTL : o == OUT_USB ? USB_CTL : GAIN_CTL, val, write);
}

static int g_out_was = -1;          /* the output at the last write; -1 = never */

static void gain_apply(void)
{
	bool cut = g_level <= 0 || g_muted;
	long v   = cut ? 0 : level_to_raw(g_level);

	g_out_was = out_now();
	gain_io(&v, 1);
}

/* ARC-S: the speaker, headphones, HDMI and a USB DAC each keep a level of
 * their own, so a plug going in or out, or the sound moving to HDMI or off
 * it, brings back the level that output was last left at. The one in use is
 * in its control, where the launcher and this read it at each handover, as
 * on the Pixel 2; all four are in LEVELS_FILE, in RAM, which the launcher
 * writes before a game and whoever owns input keeps up to date with every
 * change (TortOS's src/device/arcs.c writes and reads the same file, the
 * same way: change one, change the other). One line, "spk=N hp=N hdmi=N usb=N",
 * -1 for a level not known yet. */
#define LEVELS_FILE "/tmp/arcs-levels"

static bool g_level_moved;          /* the level changed under the host: see diatom_port_level_moved */

/* The levels, by output (OUT_SPK, OUT_HP, OUT_HDMI, OUT_USB) */
static void levels_file_get(int lv[OUT_N])
{
	FILE *f = fopen(LEVELS_FILE, "r");

	lv[OUT_SPK] = lv[OUT_HP] = lv[OUT_HDMI] = lv[OUT_USB] = -1;
	if (!f) return;
	if (fscanf(f, "spk=%d hp=%d hdmi=%d usb=%d", &lv[OUT_SPK], &lv[OUT_HP],
	           &lv[OUT_HDMI], &lv[OUT_USB]) < 2)
		lv[OUT_SPK] = lv[OUT_HP] = lv[OUT_HDMI] = lv[OUT_USB] = -1;
	fclose(f);
}

static void levels_file_put(int out, int level)
{
	int lv[OUT_N];
	FILE *f;

	levels_file_get(lv);
	lv[out] = level;
	if (!(f = fopen(LEVELS_FILE, "w"))) return;
	fprintf(f, "spk=%d hp=%d hdmi=%d usb=%d\n", lv[OUT_SPK], lv[OUT_HP],
	        lv[OUT_HDMI], lv[OUT_USB]);
	fclose(f);
}

/* When the plug goes in or out, or the sound moves to HDMI or off it: the
 * level just used is kept for the output it was on, and the new output's
 * comes back, or, never set, the same level carries over. Whoever pumps
 * input owns the level, as on the Brick. */
static void gain_jack_poll(void)
{
	int now = out_now(), lv[OUT_N], back;

	if (now == g_out_was || g_level < 0) return;
	if (g_out_was >= 0) levels_file_put(g_out_was, g_level);
	levels_file_get(lv);
	back = lv[now];
	if (back >= 0 && back <= GAIN_LEVELS) g_level = back;
	gain_apply();
	g_level_moved = true;
}

static void osd_show(int kind, int level, int max)
{
	pthread_mutex_lock(&g_mx);
	g_osd_kind  = kind;
	g_osd_level = level;
	g_osd_max   = max;
	g_osd_until = diatom_port_now_us() + 1500000ull;
	pthread_mutex_unlock(&g_mx);
}

static int backlight_read(void)
{
	char buf[16];
	ssize_t n;
	int fd = open(BACKLIGHT, O_RDONLY | O_CLOEXEC);

	if (fd < 0) return -1;
	n = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (n <= 0) return -1;
	buf[n] = '\0';
	return atoi(buf);
}

/* bl_power, the backlight's own switch: off on HDMI, on off it, the level
 * untouched; as the launcher's plat_backlight. */
static void backlight_power(bool on)
{
	int fd = open(BACKLIGHT_POWER, O_WRONLY | O_CLOEXEC);

	if (fd < 0) return;
	if (write(fd, on ? "0\n" : "4\n", 2) != 2)
		diatom_port_log(DIATOM_LOG_WARN, "arcs: backlight power write failed");
	close(fd);
}

static void backlight_write(int raw)
{
	char buf[16];
	int fd = open(BACKLIGHT, O_WRONLY | O_CLOEXEC);
	int n = snprintf(buf, sizeof buf, "%d\n", raw);

	if (fd < 0) return;
	if (write(fd, buf, (size_t)n) != n)
		diatom_port_log(DIATOM_LOG_WARN, "arcs: backlight write failed");
	close(fd);
}

/* ==================== GL ==================================================== */

static const char *VERTEX_SHADER =
	"#version 300 es\n"
	"in vec2 a_pos;\n"
	"in vec2 a_src;\n"
	"out vec2 v_src;\n"
	"void main() { v_src = a_src; gl_Position = vec4(a_pos, 0.0, 1.0); }\n";

/* The panel's color matrix, applied in linear light: decoded from the
 * screen's gamma, mixed, encoded again. See matrix_load. */
#define PANEL_COLOR \
	"uniform mat3 u_matrix;\n" \
	"uniform bool u_panel;\n" \
	"vec4 panel(vec4 c) {\n" \
	"	if (!u_panel) return c;\n" \
	"	vec3 lin = pow(c.rgb, vec3(2.2));\n" \
	"	return vec4(pow(clamp(u_matrix * lin, 0.0, 1.0), vec3(1.0 / 2.2)), c.a);\n" \
	"}\n"

/* Nearest: the sampler's own, which picks the source pixel under the
 * destination pixel's centre - floor((i + 0.5) / scale), the same pixel
 * brick.c's map picks. */
static const char *PLAIN_SHADER =
	"#version 300 es\n"
	"precision highp float;\n"
	"uniform sampler2D u_tex;\n"
	"uniform vec2 u_size;\n"
	PANEL_COLOR
	"in vec2 v_src;\n"
	"out vec4 o_color;\n"
	"void main() { o_color = panel(texture(u_tex, v_src / u_size)); }\n";

/* Sharp-bilinear, brick.c's build_map in a shader: the bilinear weight,
 * steepened by the scale so the blend spans one destination pixel. Interior
 * pixels sample a texel centre exactly; only the pixel straddling a source
 * boundary mixes. At an integer factor every weight is 0 or 1, so it equals
 * nearest. The edges need no clamp of their own: CLAMP_TO_EDGE blends the
 * border texel with itself, which is brick.c's clamp. UNVERIFIED against
 * brick.c's output until a capture comparison. */
static const char *SHARP_SHADER =
	"#version 300 es\n"
	"precision highp float;\n"
	"uniform sampler2D u_tex;\n"
	"uniform vec2 u_size;\n"
	"uniform vec2 u_scale;\n"
	PANEL_COLOR
	"in vec2 v_src;\n"
	"out vec4 o_color;\n"
	"void main() {\n"
	"	vec2 c = v_src - 0.5;\n"
	"	vec2 p = floor(c);\n"
	"	vec2 f = clamp((c - p - 0.5) * u_scale + 0.5, 0.0, 1.0);\n"
	"	o_color = panel(texture(u_tex, (p + 0.5 + f) / u_size));\n"
	"}\n";


static const char *SOLID_SHADER =
	"#version 300 es\n"
	"precision mediump float;\n"
	"uniform vec4 u_color;\n"
	"out vec4 o_color;\n"
	"void main() { o_color = u_color; }\n";

static GLuint compile(GLenum type, const char *src)
{
	GLuint s = glCreateShader(type);
	GLint ok = 0;

	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetShaderInfoLog(s, sizeof log, NULL, log);
		port_logf(DIATOM_LOG_ERROR, "arcs: shader: %s", log);
		glDeleteShader(s);
		return 0;
	}
	return s;
}

static GLuint link_program(const char *fragment)
{
	GLuint vs = compile(GL_VERTEX_SHADER, VERTEX_SHADER);
	GLuint fs = compile(GL_FRAGMENT_SHADER, fragment);
	GLuint p;
	GLint ok = 0;

	if (!vs || !fs) return 0;
	p = glCreateProgram();
	glAttachShader(p, vs);
	glAttachShader(p, fs);
	glBindAttribLocation(p, 0, "a_pos");
	glBindAttribLocation(p, 1, "a_src");
	glLinkProgram(p);
	glDeleteShader(vs);
	glDeleteShader(fs);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: program did not link");
		glDeleteProgram(p);
		return 0;
	}
	return p;
}

/* A rect in SURFACE coordinates (landscape, y down) to clip space on the
 * target being drawn. On glass the panel is portrait and the picture turns
 * 90 degrees clockwise: the ARC-S's panel is mounted the other way round from
 * the Pixel 2's (its device tree says rotation = <90>, the Pixel's <270>), so
 * the Pixel's turn mirrored. Landscape (x, y) lands on portrait (H - y, x).
 * Still to be checked by eye with a marker drawn top-left, as the Pixel's
 * was. For a capture the target is the surface itself and nothing turns. */
static void to_clip(float x, float y, bool turned, float *out)
{
	if (turned) {
		float px = (float)g_surface_h - y, py = x;
		out[0] = px / (float)g_panel_w * 2.0f - 1.0f;
		out[1] = 1.0f - py / (float)g_panel_h * 2.0f;
	} else {
		float px = g_pic_x + x * g_pic_w / (float)g_surface_w;
		float py = g_pic_y + y * g_pic_h / (float)g_surface_h;
		out[0] = px / (float)g_target_w * 2.0f - 1.0f;
		out[1] = 1.0f - py / (float)g_target_h * 2.0f;
	}
}

/* The target the unturned path draws on: the largest frame of the surface's
 * shape in it, centered. The same frame as the launcher's hdmi_frame. */
static void target_set(int w, int h)
{
	int pw = w, ph = h;

	if (w * g_surface_h > h * g_surface_w) pw = h * g_surface_w / g_surface_h;
	else                                   ph = w * g_surface_h / g_surface_w;
	g_target_w = w;
	g_target_h = h;
	g_pic_w = (float)pw;
	g_pic_h = (float)ph;
	g_pic_x = (float)((w - pw) / 2);
	g_pic_y = (float)((h - ph) / 2);
}

/* One textured or solid quad. `src` is in texels, matching the rect's corners:
 * top-left, top-right, bottom-left, bottom-right. */
static void draw_quad(float x, float y, float w, float h,
                      float sw, float sh, bool turned)
{
	float pos[8], src[8] = { 0, 0, sw, 0, 0, sh, sw, sh };

	to_clip(x,     y,     turned, &pos[0]);
	to_clip(x + w, y,     turned, &pos[2]);
	to_clip(x,     y + h, turned, &pos[4]);
	to_clip(x + w, y + h, turned, &pos[6]);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, src);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* The same, the texture turned `turns` quarters counter-clockwise: each corner of the
 * rect takes the source corner that turning brings there. */
static void draw_quad_turned(float x, float y, float w, float h,
                             float sw, float sh, bool turned, unsigned turns)
{
	static const int at[4][4] = {      /* source corner for TL, TR, BL, BR */
		{ 0, 1, 2, 3 }, { 1, 3, 0, 2 }, { 3, 2, 1, 0 }, { 2, 0, 3, 1 },
	};
	float corner[8] = { 0, 0, sw, 0, 0, sh, sw, sh };
	float pos[8], src[8];
	int i;

	for (i = 0; i < 4; i++) {
		src[i * 2]     = corner[at[turns & 3][i] * 2];
		src[i * 2 + 1] = corner[at[turns & 3][i] * 2 + 1];
	}
	to_clip(x,     y,     turned, &pos[0]);
	to_clip(x + w, y,     turned, &pos[2]);
	to_clip(x,     y + h, turned, &pos[4]);
	to_clip(x + w, y + h, turned, &pos[6]);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, src);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void solid(float x, float y, float w, float h,
                  float r, float g, float b, float a, bool turned)
{
	glUseProgram(g_prog_solid);
	glUniform4f(glGetUniformLocation(g_prog_solid, "u_color"), r, g, b, a);
	draw_quad(x, y, w, h, 0, 0, turned);
}

/* Upload a mailbox frame into the frame texture. RGB565 goes up as is;
 * XRGB8888 goes up as bytes and the texture's swizzle puts B and R back and
 * pins alpha, so no shader needs to know which format it is drawing. */
static void upload_frame(const mailbox_frame *f)
{
	size_t bpp = (f->fmt == DIATOM_PIX_RGB565) ? 2 : 4;
	bool realloc_tex = f->w != g_tex_w || f->h != g_tex_h || f->fmt != g_tex_fmt;

	glBindTexture(GL_TEXTURE_2D, g_frame_tex);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, (GLint)(f->pitch / bpp));
	if (f->fmt == DIATOM_PIX_RGB565) {
		if (realloc_tex)
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB565, f->w, f->h, 0,
			             GL_RGB, GL_UNSIGNED_SHORT_5_6_5, f->pixels);
		else
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f->w, f->h,
			                GL_RGB, GL_UNSIGNED_SHORT_5_6_5, f->pixels);
	} else {
		if (realloc_tex) {
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, f->w, f->h, 0,
			             GL_RGBA, GL_UNSIGNED_BYTE, f->pixels);
		} else {
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f->w, f->h,
			                GL_RGBA, GL_UNSIGNED_BYTE, f->pixels);
		}
	}
	if (realloc_tex) {
		bool xrgb = f->fmt == DIATOM_PIX_XRGB8888;
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, xrgb ? GL_BLUE : GL_RED);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, xrgb ? GL_RED : GL_BLUE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
		g_tex_w = f->w;
		g_tex_h = f->h;
		g_tex_fmt = f->fmt;
	}
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

/* The level bar, the Brick's design so it reads the same on both devices and
 * on the shelf: a scrim across the top of the surface with a 6 px bar in it,
 * in the launcher's two colors. Blended, so "halve what is there" is black at
 * half alpha. */
static void draw_level_bar(int kind, int level, int max, bool turned)
{
	const float pad = 3, bar = 6, W = (float)g_surface_w;
	float fill = (level < 0 || max <= 0) ? 0 : W * (float)level / (float)max;

	solid(0, 0, W, pad, 0, 0, 0, 0.5f, turned);
	solid(0, pad + bar, W, pad, 0, 0, 0, 0.5f, turned);
	if (fill > 0) {
		if (kind) solid(0, pad, fill, bar, 255 / 255.f, 206 / 255.f, 128 / 255.f, 1, turned);
		else      solid(0, pad, fill, bar,  61 / 255.f, 214 / 255.f, 255 / 255.f, 1, turned);
	}
	if (fill < W)
		solid(fill, pad, W - fill, bar, 60 / 255.f, 62 / 255.f, 72 / 255.f, 1, turned);
}

/* The low-battery disc: the launcher's, in its place and color, as horizontal
 * spans so it matches TortOS's draw_low_battery_dot to the pixel: radius 9,
 * centered 34 px from the top and right edges of the surface. */
static void draw_low_battery(bool turned)
{
	const int r = 9, cx = g_surface_w - 34, cy = 34;
	int dy;

	for (dy = -r; dy <= r; dy++) {
		const int v = r * r - dy * dy;
		int dx = 0;

		/* sqrt(v) rounded, as the launcher's span is: the largest dx with
		 * (2dx - 1)^2 <= 4v. */
		while ((2 * (dx + 1) - 1) * (2 * (dx + 1) - 1) <= 4 * v) dx++;
		solid((float)(cx - dx), (float)(cy + dy), (float)(2 * dx + 1), 1,
		      224 / 255.f, 72 / 255.f, 72 / 255.f, 1, turned);
	}
}

/* The panel's color matrix, from plastron's /etc/panel-color: nine numbers,
 * row by row, lines starting with # skipped. Beside the Brick Hammer the
 * Pixel's panel shows greens yellow - its green has no blue in it where the
 * Brick's has some - and a curve per channel (the splash's gamma table) can't
 * add blue to a pixel that has none; a matrix can. Tuned by eye 2026-10-07:
 * blue gains a tenth of green, in linear light. Read once, at start; no file,
 * no matrix, and the shaders skip the math. Measured that day with the GPU's
 * work in the timing: 8.69 ms a frame with it, 8.86 without, the same within
 * the noise, as the turn to the panel is already a pass of its own. */
#define MATRIX_PATH "/etc/panel-color"
static float g_matrix[9];
static bool  g_matrix_on;

static void matrix_load(void)
{
	FILE *f = fopen(MATRIX_PATH, "r");
	char line[256];
	float m[9];
	int n = 0;

	if (!f) return;
	while (n < 9 && fgets(line, sizeof line, f)) {
		char *p = line, *end;

		if (line[0] == '#') continue;
		while (n < 9) {
			float v = strtof(p, &end);
			if (end == p) break;
			m[n++] = v;
			p = end;
		}
	}
	fclose(f);
	if (n != 9) {
		port_logf(DIATOM_LOG_WARN, "arcs: %s has %d numbers, not 9; no matrix", MATRIX_PATH, n);
		return;
	}
	memcpy(g_matrix, m, sizeof g_matrix);
	g_matrix_on = true;
	port_logf(DIATOM_LOG_INFO, "arcs: color matrix from %s", MATRIX_PATH);
}

/* The Look's program, compiled the first time it's chosen, so a boot pays only
 * for the one in use. A shader that won't build draws as nearest. */
static GLuint look_program(diatom_filter filter)
{
	return filter == DIATOM_FILTER_SHARP ? g_prog_sharp : g_prog_plain;
}

/* A shader from a file, for trying shaders: LOOKS_DIR/<name>.glsl, a single-pass
 * RetroArch GLSL shader (VERTEX and FRAGMENT in one file), after a first line
 * "//look linear|nearest [mask]" (the workspace's workbench/looks/arcs-looks.py makes these),
 * with <name>.mask its MASK texture. GLES 3 first, then GLES 2, as older ones
 * are written for it. gl_FragCoord is turned to landscape for them, as a mask
 * or a scanline by it would otherwise run the wrong way on the panel. */
#define LOOKS_DIR "/mnt/SDCARD/.userdata/arcs/looks"
#define LOOK_NAME_MAX 48

static char   g_look_want[LOOK_NAME_MAX], g_look_have[LOOK_NAME_MAX];
static GLuint g_prog_look, g_look_mask;
static bool   g_look_linear;

void diatom_port_look_file(const char *name)
{
	pthread_mutex_lock(&g_mx);
	snprintf(g_look_want, sizeof g_look_want, "%s", name);
	pthread_mutex_unlock(&g_mx);
}

static char *look_read(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	char *buf = NULL;
	long n;

	if (!f) return NULL;
	if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && n < (1L << 20) &&
	    fseek(f, 0, SEEK_SET) == 0 && (buf = malloc((size_t)n + 1))) {
		if (fread(buf, 1, (size_t)n, f) == (size_t)n) {
			buf[n] = '\0';
			if (len) *len = (size_t)n;
		} else {
			free(buf);
			buf = NULL;
		}
	}
	fclose(f);
	return buf;
}

static GLuint look_shader(GLenum type, const char *version, const char *head, const char *text)
{
	const char *src[3] = { version, head, text };
	GLuint s = glCreateShader(type);
	GLint ok = 0;

	glShaderSource(s, 3, src, NULL);
	glCompileShader(s);
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[256] = "";

		glGetShaderInfoLog(s, sizeof log, NULL, log);
		port_logf(DIATOM_LOG_INFO, "arcs: look: %s %s: %s",
		          type == GL_VERTEX_SHADER ? "vertex" : "fragment", version, log);
		glDeleteShader(s);
		return 0;
	}
	return s;
}

static GLuint look_build(const char *version, const char *text)
{
	static const char *const VERT = "#define VERTEX\n";
	static const char *const FRAG =
		"precision highp float;\n"
		"precision highp int;\n"
		"uniform vec2 look_turn;\n"
		"vec4 look_fc() { vec4 c = gl_FragCoord; return look_turn.x > 0.0 ?"
		" vec4(look_turn.y - c.y, look_turn.x - c.x, c.z, c.w) : c; }\n"
		"#define gl_FragCoord look_fc()\n"
		"#define FRAGMENT\n";
	GLuint vs = look_shader(GL_VERTEX_SHADER, version, VERT, text);
	GLuint fs = vs ? look_shader(GL_FRAGMENT_SHADER, version, FRAG, text) : 0;
	GLuint p = 0;
	GLint ok = 0;

	if (fs) {
		p = glCreateProgram();
		glAttachShader(p, vs);
		glAttachShader(p, fs);
		glBindAttribLocation(p, 0, "VertexCoord");
		glBindAttribLocation(p, 1, "TexCoord");
		glLinkProgram(p);
		glGetProgramiv(p, GL_LINK_STATUS, &ok);
		if (!ok) {
			glDeleteProgram(p);
			p = 0;
		}
	}
	if (vs) glDeleteShader(vs);
	if (fs) glDeleteShader(fs);
	return p;
}

/* The chosen file, when the choice has changed. On the present thread, where
 * the context is. */
static void look_refresh(void)
{
	char want[LOOK_NAME_MAX], path[LOOK_NAME_MAX + 64];
	char *text, *mask;
	size_t len = 0;

	pthread_mutex_lock(&g_mx);
	memcpy(want, g_look_want, sizeof want);
	pthread_mutex_unlock(&g_mx);
	if (!strcmp(want, g_look_have)) return;
	memcpy(g_look_have, want, sizeof want);

	if (g_prog_look) glDeleteProgram(g_prog_look);
	if (g_look_mask) glDeleteTextures(1, &g_look_mask);
	g_prog_look = g_look_mask = 0;

	snprintf(path, sizeof path, "%s/%s.glsl", LOOKS_DIR, want);
	if (!(text = look_read(path, NULL))) {
		port_logf(DIATOM_LOG_ERROR, "arcs: look: no %s", path);
		return;
	}
	g_look_linear = !strncmp(text, "//look linear", 13);
	if (!(g_prog_look = look_build("#version 300 es\n", text)))
		g_prog_look = look_build("#version 100\n", text);
	port_logf(g_prog_look ? DIATOM_LOG_INFO : DIATOM_LOG_ERROR,
	          "arcs: look %s %s", want, g_prog_look ? "loaded" : "won't build; drawn as nearest");
	free(text);

	snprintf(path, sizeof path, "%s/%s.mask", LOOKS_DIR, want);
	if ((mask = look_read(path, &len)) && len > 4) {
		const unsigned char *m = (const unsigned char *)mask;
		int w = m[0] | m[1] << 8, h = m[2] | m[3] << 8;

		if (len == 4 + (size_t)w * (size_t)h * 4) {
			glActiveTexture(GL_TEXTURE1);
			glGenTextures(1, &g_look_mask);
			glBindTexture(GL_TEXTURE_2D, g_look_mask);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA,
			             GL_UNSIGNED_BYTE, m + 4);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
			glActiveTexture(GL_TEXTURE0);
		}
	}
	free(mask);
}

/* An overlay in the RetroArch sense, a bezel or LCD grid over the game: a PNG
 * with alpha, between the game and the notices. Named bezel here as OVERLAY is
 * Diatom's timed notice. The launcher writes one file per output,
 * /tmp/arcs-bezel for the panel and /tmp/arcs-bezel-hdmi for HDMI, one line
 * each: "x y w h opacity integer path". x y w h is the game's rect as the
 * overlay asks (w 0: leave the rect alone; w -1: whole-number lines), on the
 * 640x480 panel or in 1920x1080 pixels for HDMI whatever the mode; opacity is
 * 0 to 1; integer 1 puts the game at the largest whole-number scale inside the
 * rect. No file: no overlay. The panel's is drawn pixel for pixel, as its grid
 * is made for exact pixels; HDMI's is scaled to the mode. */
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "../vendor/stb/stb_image.h"
#pragma GCC diagnostic pop

static GLuint g_bezel_tex;
static int    g_bezel_w, g_bezel_h;
static int    g_bezel_x, g_bezel_y, g_bezel_rw, g_bezel_rh;
static bool   g_bezel_whole;   /* the game at a whole-number scale in the window */
static char   g_bezel_have[320];

static void bezel_refresh(void)
{
	static uint64_t last;
	uint64_t now = diatom_port_now_us();
	char line[sizeof g_bezel_have] = "";
	FILE *f;
	unsigned char *px;
	int x = 0, y = 0, w = 0, h = 0, whole = 0, off = 0, iw, ih, n;
	float opacity = 1.0f;

	if (now - last < 250000) return;
	last = now;
	/* The panel's overlay or HDMI's, each its own file from TortOS's arcs.c: an HDMI
	 * one is a 16:9 picture with its window in 1920x1080 pixels, whatever the mode. */
	if ((f = fopen(g_on_hdmi ? "/tmp/arcs-bezel-hdmi" : "/tmp/arcs-bezel", "r"))) {
		if (!fgets(line, sizeof line, f)) line[0] = '\0';
		fclose(f);
		line[strcspn(line, "\n")] = '\0';
	}
	if (!strcmp(line, g_bezel_have)) return;
	snprintf(g_bezel_have, sizeof g_bezel_have, "%s", line);

	if (g_bezel_tex) glDeleteTextures(1, &g_bezel_tex);
	g_bezel_tex = 0;
	g_bezel_rw = 0;
	if (sscanf(line, "%d %d %d %d %f %d %n", &x, &y, &w, &h, &opacity, &whole, &off) < 6 || !line[off]) return;
	if (!(px = stbi_load(line + off, &iw, &ih, &n, 4))) {
		port_logf(DIATOM_LOG_ERROR, "arcs: overlay %s: %s", line + off, stbi_failure_reason());
		return;
	}
	if (opacity < 1.0f) {
		int i;

		if (opacity < 0.0f) opacity = 0.0f;
		for (i = 0; i < iw * ih; i++) px[i * 4 + 3] = (unsigned char)((float)px[i * 4 + 3] * opacity + 0.5f);
	}
	glGenTextures(1, &g_bezel_tex);
	glBindTexture(GL_TEXTURE_2D, g_bezel_tex);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, iw, ih, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	/* The panel's are drawn pixel for pixel; HDMI's scale (2/3 at 720p) */
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, g_on_hdmi ? GL_LINEAR : GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, g_on_hdmi ? GL_LINEAR : GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	stbi_image_free(px);
	g_bezel_w = iw;
	g_bezel_h = ih;
	g_bezel_x = x;
	g_bezel_y = y;
	g_bezel_rw = w;
	g_bezel_rh = h;
	g_bezel_whole = whole != 0;
	port_logf(DIATOM_LOG_INFO, "arcs: overlay %s, %dx%d, opacity %.2f, game at %dx%d+%d+%d, in %llu us",
	          line + off, iw, ih, (double)opacity, w, h, x, y,
	          (unsigned long long)(diatom_port_now_us() - now));
}

/* What a RetroArch shader expects to be told. */
static void look_uniforms(GLuint prog, const mailbox_frame *f, float out_w, float out_h, bool turned)
{
	static const GLfloat ID[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
	static int frames;

	glUniformMatrix4fv(glGetUniformLocation(prog, "MVPMatrix"), 1, GL_FALSE, ID);
	glUniform1i(glGetUniformLocation(prog, "FrameDirection"), 1);
	glUniform1i(glGetUniformLocation(prog, "FrameCount"), frames++);
	glUniform2f(glGetUniformLocation(prog, "OutputSize"), out_w, out_h);
	glUniform2f(glGetUniformLocation(prog, "TextureSize"), (float)f->w, (float)f->h);
	glUniform2f(glGetUniformLocation(prog, "InputSize"), (float)f->w, (float)f->h);
	glUniform2f(glGetUniformLocation(prog, "OrigInputSize"), (float)f->w, (float)f->h);
	glUniform1i(glGetUniformLocation(prog, "Texture"), 0);
	glUniform2f(glGetUniformLocation(prog, "look_turn"),
	            turned ? (float)g_surface_h : 0.0f, turned ? (float)g_panel_h : 0.0f);
	if (g_look_mask) {
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, g_look_mask);
		glActiveTexture(GL_TEXTURE0);
		glUniform1i(glGetUniformLocation(prog, "MASK"), 1);
	}
}

/* RikuGame: Integer chosen (diatom_port_display_mode). On HDMI without an
 * overlay the surface is scaled 1.5 (720p) or 2.25 (1080p) times onto the
 * TV, so a whole-number scale on the surface isn't one on the TV, and a grid
 * shader (LCD Grid) comes out uneven: there the scale is taken in the TV's
 * pixels instead, in its 4:3 picture. */
static volatile bool g_scale_integer;

void diatom_port_display_mode(const char *name)
{
	g_scale_integer = name && !strcmp(name, "integer");
}

/* Draw one frame and whatever is over it, onto the current target. */
static void draw_scene(const mailbox_frame *f, bool overlay_live, bool osd_live,
                       int osd_kind, int osd_level, int osd_max, bool lowbat,
                       bool turned)
{
	GLuint prog;
	GLint  filter;
	bool   from_file = false;
	diatom_rect dst = f->dst;
	/* The panel's layout, its overlay included: drawn turned on the panel, or
	 * unturned into a capture of it (capture_front, the in-game menu's backdrop). */
	bool panel = turned || g_capture_panel;
	/* HDMI with an overlay: the picture is the whole 16:9 output, not its 4:3 frame,
	 * and the game goes in the overlay's window. Not in a capture, which is 4:3. */
	bool hdmi_bezel = !panel && g_on_hdmi;
	float pic_x = g_pic_x, pic_y = g_pic_y, pic_w = g_pic_w, pic_h = g_pic_h;
	float rx, ry, rw, rh;
	unsigned game_turns = g_game_turns;

	if (hdmi_bezel) {
		bezel_refresh();
		hdmi_bezel = g_bezel_tex && g_bezel_rw > 0 && g_bezel_w > 0 && g_bezel_h > 0;
	}
	if (panel) {
		bezel_refresh();
		if (g_bezel_tex && g_bezel_rw > 0) {
			dst.x = g_bezel_x;
			dst.y = g_bezel_y;
			dst.w = g_bezel_rw;
			dst.h = g_bezel_rh;
		} else if (g_bezel_tex && g_bezel_rw < 0 && f->h > 0) {
			/* A CRT overlay's lines are 2 panel rows each, so a game's must be too: a
			 * whole number of rows a line, full width, centred on an even row, whatever
			 * height the game runs at. 243 lines is let through at 2 and clipped. */
			int rows = (g_surface_h + 8) / f->h;

			if (rows < 1) rows = 1;
			dst.x = 0;
			dst.w = g_surface_w;
			dst.h = rows * f->h;
			dst.y = ((g_surface_h - dst.h) / 2) & ~1;
		}
	}
	rx = (float)dst.x;
	ry = (float)dst.y;
	rw = (float)dst.w;
	rh = (float)dst.h;
	/* RikuGame: Integer on HDMI without an overlay, in the TV's pixels */
	if (!panel && g_on_hdmi && !hdmi_bezel && g_scale_integer && f->w > 0 && f->h > 0 &&
	    g_pic_w > 0 && g_pic_h > 0) {
		int gw = (game_turns & 1) ? f->h : f->w, gh = (game_turns & 1) ? f->w : f->h;
		int k = (int)g_pic_w / gw < (int)g_pic_h / gh ? (int)g_pic_w / gw : (int)g_pic_h / gh;
		float ow, oh;

		if (k < 1) k = 1;
		ow = (float)(k * gw);
		oh = (float)(k * gh);
		rx = floorf((g_pic_w - ow) / 2.0f) * g_surface_w / g_pic_w;
		ry = floorf((g_pic_h - oh) / 2.0f) * g_surface_h / g_pic_h;
		rw = ow * g_surface_w / g_pic_w;
		rh = oh * g_surface_h / g_pic_h;
	}
	if (hdmi_bezel) {
		/* In surface units over the whole output: each surface unit is target/surface */
		g_pic_x = 0;
		g_pic_y = 0;
		g_pic_w = (float)g_target_w;
		g_pic_h = (float)g_target_h;
		/* The window on whole output pixels (2/3 of the 1080p one at 720p is not),
		 * so a grid or scanline shader lines up with the bezel's edges */
		float ox = floorf((float)g_bezel_x * g_target_w / (float)g_bezel_w + 0.5f);
		float oy = floorf((float)g_bezel_y * g_target_h / (float)g_bezel_h + 0.5f);
		float ow = floorf((float)(g_bezel_x + g_bezel_rw) * g_target_w / (float)g_bezel_w + 0.5f) - ox;
		float oh = floorf((float)(g_bezel_y + g_bezel_rh) * g_target_h / (float)g_bezel_h + 0.5f) - oy;

		if (g_bezel_whole && f->w > 0 && f->h > 0) {
			/* The largest whole-number scale that fits, centred on whole pixels */
			int gw = (game_turns & 1) ? f->h : f->w, gh = (game_turns & 1) ? f->w : f->h;
			int k = (int)ow / gw < (int)oh / gh ? (int)ow / gw : (int)oh / gh;

			if (k >= 1) {
				ox += floorf((ow - (float)(k * gw)) / 2.0f);
				oy += floorf((oh - (float)(k * gh)) / 2.0f);
				ow = (float)(k * gw);
				oh = (float)(k * gh);
			}
		}
		rx = ox * g_surface_w / (float)g_target_w;
		ry = oy * g_surface_h / (float)g_target_h;
		rw = ow * g_surface_w / (float)g_target_w;
		rh = oh * g_surface_h / (float)g_target_h;
	}
	if (f->filter == DIATOM_FILTER_FILE) {
		look_refresh();
		from_file = g_prog_look != 0;
	}
	prog = from_file ? g_prog_look : look_program(f->filter);
	filter = from_file ? (g_look_linear ? GL_LINEAR : GL_NEAREST)
	       : f->filter == DIATOM_FILTER_NEAREST || f->filter == DIATOM_FILTER_FILE ? GL_NEAREST
	       : GL_LINEAR;

	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);

	glBindTexture(GL_TEXTURE_2D, g_frame_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	glUseProgram(prog);
	glUniform1i(glGetUniformLocation(prog, "u_tex"), 0);
	glUniform2f(glGetUniformLocation(prog, "u_size"), (float)f->w, (float)f->h);
	glUniformMatrix3fv(glGetUniformLocation(prog, "u_matrix"), 1, GL_TRUE, g_matrix);
	glUniform1i(glGetUniformLocation(prog, "u_panel"), g_matrix_on);
	/* The scale on glass: on HDMI dst is in the surface's pixels, which the
	 * frame then scales again (1.5 times at 720p). */
	if (prog != g_prog_plain)
		glUniform2f(glGetUniformLocation(prog, "u_scale"),
		            ((game_turns & 1) ? rh : rw) / (float)f->w *
		            (turned ? 1.0f : ((game_turns & 1) ? g_pic_h / (float)g_surface_h : g_pic_w / (float)g_surface_w)),
		            ((game_turns & 1) ? rw : rh) / (float)f->h *
		            (turned ? 1.0f : ((game_turns & 1) ? g_pic_w / (float)g_surface_w : g_pic_h / (float)g_surface_h)));
	if (from_file)
		look_uniforms(prog, f,
		              ((game_turns & 1) ? rh * (turned ? 1.0f : g_pic_h / (float)g_surface_h)
		                                : rw * (turned ? 1.0f : g_pic_w / (float)g_surface_w)),
		              ((game_turns & 1) ? rw * (turned ? 1.0f : g_pic_w / (float)g_surface_w)
		                                : rh * (turned ? 1.0f : g_pic_h / (float)g_surface_h)), turned);
	/* dst may reach past the surface (fill, overscale): GL clips it. */
	draw_quad_turned(rx, ry, rw, rh,
	                 from_file ? 1.0f : (float)f->w, from_file ? 1.0f : (float)f->h,
	                 turned, game_turns);

	/* Alpha in the target stays 1 whatever is blended over it: the scanout
	 * format carries alpha, and this display controller is not trusted to
	 * ignore it (the Brick's composited per pixel - see brick.c, g_opaque). */
	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	if (hdmi_bezel) {
		glBindTexture(GL_TEXTURE_2D, g_bezel_tex);
		glUseProgram(g_prog_plain);
		glUniform1i(glGetUniformLocation(g_prog_plain, "u_tex"), 0);
		glUniform2f(glGetUniformLocation(g_prog_plain, "u_size"),
		            (float)g_bezel_w, (float)g_bezel_h);
		glUniformMatrix3fv(glGetUniformLocation(g_prog_plain, "u_matrix"), 1, GL_TRUE,
		                   g_matrix);
		glUniform1i(glGetUniformLocation(g_prog_plain, "u_panel"), g_matrix_on);
		draw_quad(0, 0, (float)g_surface_w, (float)g_surface_h,
		          (float)g_bezel_w, (float)g_bezel_h, false);
		/* Back to the 4:3 frame for the notices */
		g_pic_x = pic_x;
		g_pic_y = pic_y;
		g_pic_w = pic_w;
		g_pic_h = pic_h;
	}
	if (panel && g_bezel_tex) {
		glBindTexture(GL_TEXTURE_2D, g_bezel_tex);
		glUseProgram(g_prog_plain);
		glUniform1i(glGetUniformLocation(g_prog_plain, "u_tex"), 0);
		glUniform2f(glGetUniformLocation(g_prog_plain, "u_size"),
		            (float)g_bezel_w, (float)g_bezel_h);
		glUniformMatrix3fv(glGetUniformLocation(g_prog_plain, "u_matrix"), 1, GL_TRUE,
		                   g_matrix);
		glUniform1i(glGetUniformLocation(g_prog_plain, "u_panel"), g_matrix_on);
		draw_quad(0, 0, (float)g_bezel_w, (float)g_bezel_h,
		          (float)g_bezel_w, (float)g_bezel_h, turned);
	}
	if (overlay_live) {
		float x0 = (float)((g_surface_w - g_ov_w) / 2);
		float y0 = (float)(g_surface_h - g_ov_h - g_surface_h / 24);

		glBindTexture(GL_TEXTURE_2D, g_overlay_tex);
		glUseProgram(g_prog_plain);
		glUniform1i(glGetUniformLocation(g_prog_plain, "u_tex"), 0);
		glUniform2f(glGetUniformLocation(g_prog_plain, "u_size"),
		            (float)g_ov_w, (float)g_ov_h);
		glUniformMatrix3fv(glGetUniformLocation(g_prog_plain, "u_matrix"), 1, GL_TRUE,
		                   g_matrix);
		glUniform1i(glGetUniformLocation(g_prog_plain, "u_panel"), g_matrix_on);
		draw_quad(x0, y0, (float)g_ov_w, (float)g_ov_h,
		          (float)g_ov_w, (float)g_ov_h, turned);
	}
	if (osd_live)
		draw_level_bar(osd_kind, osd_level, osd_max, turned);
	if (lowbat)
		draw_low_battery(turned);
	glDisable(GL_BLEND);
}

/* ==================== KMS =================================================== */

static void bo_destroyed(struct gbm_bo *bo, void *data)
{
	uint32_t fb = (uint32_t)(uintptr_t)data;

	if (fb) drmModeRmFB(gbm_device_get_fd(gbm_bo_get_device(bo)), fb);
}

/* The framebuffer for a GBM buffer, made once and kept with it. ARGB8888,
 * because a page flip cannot change format and the launcher's SDL scans out
 * ARGB8888 (measured as EINVAL otherwise). */
static uint32_t bo_fb(struct gbm_bo *bo)
{
	uint32_t fb = (uint32_t)(uintptr_t)gbm_bo_get_user_data(bo);
	uint32_t handles[4] = { gbm_bo_get_handle(bo).u32 };
	uint32_t pitches[4] = { gbm_bo_get_stride(bo) };
	uint32_t offsets[4] = { 0 };

	if (fb) return fb;
	if (drmModeAddFB2(g_drm_fd, gbm_bo_get_width(bo), gbm_bo_get_height(bo),
	                  DRM_FORMAT_ARGB8888, handles, pitches, offsets, &fb, 0)) {
		port_logf(DIATOM_LOG_ERROR, "arcs: AddFB2: %s", strerror(errno));
		return 0;
	}
	gbm_bo_set_user_data(bo, (void *)(uintptr_t)fb, bo_destroyed);
	return fb;
}

/* Take the display, if it is not ours already, and find out whether anything
 * is scanning out. With the launcher or the boot splash in front, the CRTC is
 * lit and a flip is all it takes; standalone, nothing is, and the first frame
 * sets the mode. */
static long long mode_mhz(const drmModeModeInfo *m);   /* RikuGame */

static bool take_display(void)
{
	drmModeCrtc *crtc;

	if (g_have_master) return true;
	if (drmSetMaster(g_drm_fd) != 0) {
		port_logf(DIATOM_LOG_ERROR, "arcs: cannot take the display: %s",
		          strerror(errno));
		return false;
	}
	g_have_master = true;
	crtc = drmModeGetCrtc(g_drm_fd, g_crtc_id);
	g_crtc_lit = crtc && crtc->mode_valid && crtc->buffer_id;
	/* RikuGame: lit at another rate (the launcher's SDL took 1080p30): a flip
	 * can't change the mode, so the first frame sets ours */
	if (g_crtc_lit && g_on_hdmi && mode_mhz(&crtc->mode) / 1000 != mode_mhz(&g_mode) / 1000) {
		port_logf(DIATOM_LOG_INFO, "arcs: HDMI lit at %lld Hz; setting %lld Hz",
		          mode_mhz(&crtc->mode) / 1000, mode_mhz(&g_mode) / 1000);
		g_crtc_lit = false;
	}
	drmModeFreeCrtc(crtc);
	return true;
}

static void give_display(void)
{
	if (!g_have_master) return;
	if (drmDropMaster(g_drm_fd) != 0)
		port_logf(DIATOM_LOG_WARN, "arcs: drop master: %s", strerror(errno));
	g_have_master = false;
}

/* How frames met the screen, for the end of a game's log. The game runs on its own
 * clock and hands frames over without waiting, so where the two rates differ a frame is
 * now and then replaced before it is shown, or a refresh goes by with no new one. */
static uint64_t g_stat_shown, g_stat_replaced, g_stat_repeats, g_stat_gaps;
static uint64_t g_stat_draw_us, g_stat_draw_max_us, g_stat_draws;
static unsigned g_stat_seq;
static bool     g_stat_have_seq;
#define STAT_LONG_GAP 8  /* more refreshes than this between frames: a pause, not a repeat */

static void flip_done(int fd, unsigned seq, unsigned sec, unsigned usec, void *data)
{
	(void)fd; (void)sec; (void)usec;
	if (g_stat_have_seq) {
		unsigned d = seq - g_stat_seq;

		if (d > STAT_LONG_GAP) g_stat_gaps++;
		else if (d > 1) g_stat_repeats += d - 1;
	}
	g_stat_seq = seq;
	g_stat_have_seq = true;
	g_stat_shown++;
	*(bool *)data = true;
}

static void wait_vblank(void)
{
	drmVBlank vbl;

	memset(&vbl, 0, sizeof vbl);
	vbl.request.type = DRM_VBLANK_RELATIVE;
	if (g_crtc_pipe == 1)
		vbl.request.type |= DRM_VBLANK_SECONDARY;
	else if (g_crtc_pipe > 1)
		vbl.request.type |= (g_crtc_pipe << DRM_VBLANK_HIGH_CRTC_SHIFT) &
		                    DRM_VBLANK_HIGH_CRTC_MASK;
	vbl.request.sequence = 1;
	drmWaitVBlank(g_drm_fd, &vbl);
}

/* Put what was just swapped on glass, and wait until it is. */
static void show_frame(void)
{
	struct gbm_bo *bo = gbm_surface_lock_front_buffer(g_gbm_surface);
	uint32_t fb;
	bool done = false;
	int tries = 0, ret, flip_err;

	if (!bo) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no front buffer after swap");
		return;
	}
	if (!(fb = bo_fb(bo)) || !take_display()) {
		gbm_surface_release_buffer(g_gbm_surface, bo);
		return;
	}

	if (!g_crtc_lit) {
		/* Standalone: nothing was lit, so this frame sets the mode. */
		if (drmModeSetCrtc(g_drm_fd, g_crtc_id, fb, 0, 0, &g_connector_id, 1,
		                   &g_mode) != 0) {
			port_logf(DIATOM_LOG_ERROR, "arcs: set mode: %s", strerror(errno));
			gbm_surface_release_buffer(g_gbm_surface, bo);
			return;
		}
		g_crtc_lit = true;
		done = true;
	} else {
		/* The previous owner's last frame may still be queued, and the
		 * flip comes back busy until it lands: measured every time, one
		 * refresh. Wait a refresh and retry, a few times at most. */
		while ((ret = drmModePageFlip(g_drm_fd, g_crtc_id, fb,
		                              DRM_MODE_PAGE_FLIP_EVENT, &done)) != 0 &&
		       errno == EBUSY && tries++ < 5)
			wait_vblank();
		/* What is lit is in another format, and a flip cannot change it:
		 * the boot splash's frame is XRGB8888, and a game resumed at boot
		 * comes before the launcher has put up anything of its own. Every
		 * flip came back EINVAL until the launcher drew its resume menu,
		 * 8 to 11 frames, seen 2026-10-27 on the Pixel 2 and in a player's
		 * logs. A mode-set can change it, as the standalone path's does,
		 * and after it the frames flip as usual. */
		flip_err = errno;
		if (ret != 0 && flip_err == EINVAL &&
		    drmModeSetCrtc(g_drm_fd, g_crtc_id, fb, 0, 0, &g_connector_id, 1,
		                   &g_mode) == 0) {
			port_logf(DIATOM_LOG_INFO, "arcs: what was lit would not take "
			          "a flip; set the mode with this frame instead");
			ret = 0;
			done = true;
		}
		if (ret != 0) {
			port_logf(DIATOM_LOG_WARN, "arcs: page flip: %s", strerror(flip_err));
			gbm_surface_release_buffer(g_gbm_surface, bo);
			return;
		}
	}

	while (!done) {
		struct pollfd p = { .fd = g_drm_fd, .events = POLLIN };
		drmEventContext ev = { .version = 2, .page_flip_handler = flip_done };

		/* Bounded, so a flip that never completes costs a frame and a log
		 * line rather than the thread. */
		if (poll(&p, 1, 100) <= 0) {
			diatom_port_log(DIATOM_LOG_WARN, "arcs: flip did not complete");
			break;
		}
		drmHandleEvent(g_drm_fd, &ev);
	}

	if (g_shown_bo) gbm_surface_release_buffer(g_gbm_surface, g_shown_bo);
	g_shown_bo = bo;
}

/* ==================== the presenting thread ================================= */

static bool gl_start(void)
{
	static const EGLint config_attribs[] = {
		EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
		EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
		EGL_NONE
	};
	static const EGLint context_attribs[] = {
		EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE
	};
	PFNEGLGETPLATFORMDISPLAYEXTPROC get_platform_display =
		(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	EGLConfig configs[64], config = NULL;
	EGLint n = 0, i;

	g_egl_display = get_platform_display
		? get_platform_display(EGL_PLATFORM_GBM_KHR, g_gbm, NULL)
		: eglGetDisplay((EGLNativeDisplayType)g_gbm);
	if (g_egl_display == EGL_NO_DISPLAY || !eglInitialize(g_egl_display, NULL, NULL)) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no EGL display");
		return false;
	}
	eglBindAPI(EGL_OPENGL_ES_API);

	/* The config whose native format is the scanout format exactly. */
	eglChooseConfig(g_egl_display, config_attribs, configs, 64, &n);
	for (i = 0; i < n; i++) {
		EGLint visual = 0;
		eglGetConfigAttrib(g_egl_display, configs[i], EGL_NATIVE_VISUAL_ID, &visual);
		if (visual == GBM_FORMAT_ARGB8888) { config = configs[i]; break; }
	}
	if (!config) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no ARGB8888 EGL config");
		return false;
	}
	g_egl_config = config;

	g_gbm_surface = gbm_surface_create(g_gbm, (uint32_t)g_panel_w, (uint32_t)g_panel_h,
	                                   GBM_FORMAT_ARGB8888,
	                                   GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
	if (!g_gbm_surface) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no GBM surface");
		return false;
	}
	g_egl_context = eglCreateContext(g_egl_display, config, EGL_NO_CONTEXT, context_attribs);
	g_egl_surface = eglCreateWindowSurface(g_egl_display, config,
	                                       (EGLNativeWindowType)g_gbm_surface, NULL);
	if (g_egl_context == EGL_NO_CONTEXT || g_egl_surface == EGL_NO_SURFACE ||
	    !eglMakeCurrent(g_egl_display, g_egl_surface, g_egl_surface, g_egl_context)) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no GLES 3 context");
		return false;
	}

	g_prog_look = g_look_mask = 0;
	g_look_have[0] = '\0';
	g_bezel_tex = 0;
	g_bezel_have[0] = '\0';
	g_prog_plain = link_program(PLAIN_SHADER);
	g_prog_sharp = link_program(SHARP_SHADER);
	g_prog_solid = link_program(SOLID_SHADER);
	if (!g_prog_plain || !g_prog_sharp || !g_prog_solid) return false;
	matrix_load();

	glGenTextures(1, &g_frame_tex);
	glGenTextures(1, &g_overlay_tex);
	glBindTexture(GL_TEXTURE_2D, g_frame_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	/* The overlay is BGRA straight alpha, uploaded as bytes: swizzled back. */
	glBindTexture(GL_TEXTURE_2D, g_overlay_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
	glViewport(0, 0, g_panel_w, g_panel_h);
	target_set(g_panel_w, g_panel_h);
	return true;
}

static void gl_stop(void)
{
	if (g_egl_display == EGL_NO_DISPLAY) return;
	eglMakeCurrent(g_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	if (g_egl_surface != EGL_NO_SURFACE) eglDestroySurface(g_egl_display, g_egl_surface);
	if (g_egl_context != EGL_NO_CONTEXT) eglDestroyContext(g_egl_display, g_egl_context);
	eglTerminate(g_egl_display);
	g_egl_display = EGL_NO_DISPLAY;
}

/* A capture: the front frame drawn again, unturned, into an offscreen target
 * the size of the surface, and read back. What the host asked for is the
 * picture as the player sees it, which is landscape. */
static bool capture_front(int front, const char *path)
{
	GLuint fbo, rb;
	uint8_t *rgba, *flipped;
	SDL_Surface *s, *rgb;
	/* On HDMI with an overlay the screen is the output's shape, 16:9, at the
	 * surface's height: TortOS draws its 4:3 middle and the sides around it */
	int cw = g_surface_w;
	size_t row;
	bool ok = false;
	int y;

	if (front < 0) return false;
	if (g_on_hdmi && g_panel_h > 0) {
		bezel_refresh();
		if (g_bezel_tex && g_bezel_rw > 0)
			cw = (g_surface_h * g_panel_w + g_panel_h / 2) / g_panel_h;
	}
	row = (size_t)cw * 4;
	rgba = malloc(row * (size_t)g_surface_h);
	flipped = malloc(row * (size_t)g_surface_h);
	if (!rgba || !flipped) { free(rgba); free(flipped); return false; }

	glGenFramebuffers(1, &fbo);
	glGenRenderbuffers(1, &rb);
	glBindRenderbuffer(GL_RENDERBUFFER, rb);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, cw, g_surface_h);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
	glViewport(0, 0, cw, g_surface_h);
	target_set(cw, g_surface_h);

	upload_frame(&g_frames[front]);
	g_capture_panel = !g_on_hdmi;
	draw_scene(&g_frames[front], false, false, 0, 0, 0, false, false);
	g_capture_panel = false;
	glReadPixels(0, 0, cw, g_surface_h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);

	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, g_panel_w, g_panel_h);
	target_set(g_panel_w, g_panel_h);
	glDeleteRenderbuffers(1, &rb);
	glDeleteFramebuffers(1, &fbo);

	/* GL reads bottom row first. */
	for (y = 0; y < g_surface_h; y++)
		memcpy(flipped + (size_t)y * row, rgba + (size_t)(g_surface_h - 1 - y) * row, row);

	s = SDL_CreateRGBSurfaceWithFormatFrom(flipped, cw, g_surface_h, 32,
	                                       (int)row, SDL_PIXELFORMAT_ABGR8888);
	if (s) {
		/* Plain 24-bit, as on the Brick: readers refuse 32-bit BMP headers. */
		rgb = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_RGB24, 0);
		if (rgb) { ok = SDL_SaveBMP(rgb, path) == 0; SDL_FreeSurface(rgb); }
		SDL_FreeSurface(s);
	}
	free(rgba);
	free(flipped);
	return ok;
}

/* ==================== following the cable ==================================== */

/* ARC-S: an HDMI cable put in or taken out during a game moves the picture,
 * here, while the launcher waits (TortOS's src/device/arcs.c does the same at
 * the shelf and in its menus, by the same readings and the same rule). */
static bool kms_find(void);

/* The HDMI connector's state as the kernel last found it: re-detected by
 * dw-hdmi's hot-plug interrupt, read without probing the TV (1000 reads took
 * 70 ms on the device). 1 connected, 0 not, -1 no such connector. */
static int hdmi_status(void)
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

/* The cable once a reading has held for a second, as a plug bounces; the
 * launcher's hdmi_cable. A reading after a second or more without one (a
 * game starting after the shelf) is taken as it is: the cable has had time
 * to settle, and the game should not start on the old screen. */
static int hdmi_cable(void)
{
	static int stable = -2, cand = -2;
	static uint64_t since, last;
	uint64_t now = diatom_port_now_us();
	int raw = hdmi_status();

	if (stable == -2 || now - last >= 1000000) {
		last = now;
		return stable = cand = raw;
	}
	last = now;
	if (raw != cand) {
		cand = raw;
		since = now;
	} else if (raw != stable && now - since >= 1000000) {
		stable = raw;
	}
	return stable;
}

static int g_cable_built = -2;      /* hdmi_cable() when the output was found */
/* RikuGame: the cable moved during play: set here, on the presenting thread,
 * and taken by the input's, which pauses the game when the launcher's
 * settings (Scaling, Shader, core options, each per output) are the other
 * screen's, for it to send this one's (TortOS's plat_output_paused) */
static int g_output_moved;

/* Whether the launcher's settings are for the screen in use: it notes the
 * screen in /tmp/arcs-settings-output as it sends them. Read as the input
 * takes the move, after any resend made while the game was paused. */
static bool output_settings_stale(void)
{
	FILE *f = fopen("/tmp/arcs-settings-output", "r");
	int was = -1;

	if (f) {
		if (fscanf(f, "%d", &was) != 1) was = -1;
		fclose(f);
	}
	return was >= 0 && was != (g_on_hdmi ? 1 : 0);
}

/* The output again, for the cable as it now is: the surfaces made anew on
 * the same context (shaders and textures stay), the connector, CRTC and mode
 * found by kms_find's rule, and the next frame sets the mode. The surface the
 * host sees stays 640x480, so the core never knows. The panel's light follows:
 * dark on HDMI, lit at its level off it (the brightness is not touched).
 * Looked at a few times a second, before a frame is drawn. */
static void output_follow(void)
{
	static uint64_t last;
	uint64_t now = diatom_port_now_us();
	int cable;
	/* The launcher's menu chose another HDMI mode while the game was paused:
	 * checked before any frame goes up on the old surface. */
	bool moved = access("/tmp/arcs-hdmi-moved", F_OK) == 0;

	if (moved) unlink("/tmp/arcs-hdmi-moved");
	if (!moved && now - last < 250000) return;
	last = now;
	cable = hdmi_cable();
	if (cable < 0 || (!moved && cable == g_cable_built)) return;
	g_cable_built = cable;

	eglMakeCurrent(g_egl_display, EGL_NO_SURFACE, EGL_NO_SURFACE, g_egl_context);
	/* Its framebuffer goes with it, which takes the old screen's picture down. */
	if (g_shown_bo) {
		gbm_surface_release_buffer(g_gbm_surface, g_shown_bo);
		g_shown_bo = NULL;
	}
	if (g_egl_surface != EGL_NO_SURFACE) eglDestroySurface(g_egl_display, g_egl_surface);
	if (g_gbm_surface) gbm_surface_destroy(g_gbm_surface);
	g_egl_surface = EGL_NO_SURFACE;
	g_gbm_surface = NULL;

	if (!kms_find()) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no output after the cable moved");
		return;
	}
	g_panel_w = g_mode.hdisplay;
	g_panel_h = g_mode.vdisplay;
	g_turned  = g_panel_h > g_panel_w;
	g_gbm_surface = gbm_surface_create(g_gbm, (uint32_t)g_panel_w, (uint32_t)g_panel_h,
	                                   GBM_FORMAT_ARGB8888,
	                                   GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
	if (g_gbm_surface)
		g_egl_surface = eglCreateWindowSurface(g_egl_display, g_egl_config,
		                                       (EGLNativeWindowType)g_gbm_surface, NULL);
	if (g_egl_surface == EGL_NO_SURFACE ||
	    !eglMakeCurrent(g_egl_display, g_egl_surface, g_egl_surface, g_egl_context)) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no surface after the cable moved");
		return;
	}
	glViewport(0, 0, g_panel_w, g_panel_h);
	target_set(g_panel_w, g_panel_h);
	g_crtc_lit = false;
	backlight_power(!g_on_hdmi);
	port_logf(DIATOM_LOG_INFO, "arcs: HDMI %s; now on the %s, %dx%d, crtc %u, in %llu us",
	          cable ? "connected" : "disconnected", g_on_hdmi ? "HDMI" : "panel",
	          g_panel_w, g_panel_h, g_crtc_id,
	          (unsigned long long)(diatom_port_now_us() - now));
	/* RikuGame: for the input to see whether the settings follow. Not for a
	 * mode chosen in the launcher's menu (moved): it sent them already */
	if (!moved) __atomic_store_n(&g_output_moved, 1, __ATOMIC_RELEASE);
}

static void *present_thread(void *arg)
{
	bool ok = gl_start();

	pthread_mutex_lock(&g_mx);
	g_thread_ready = ok ? 1 : -1;
	pthread_cond_broadcast(&g_idle);
	if (!ok) { pthread_mutex_unlock(&g_mx); gl_stop(); return arg; }

	while (!g_thread_stop) {
		int frame;
		bool ov_live, osd_live, lowbat;
		int osd_kind, osd_level, osd_max;
		uint64_t now, t0 = 0;

		if (g_pending < 0 && !g_want_blank && !g_capture_path) {
			pthread_cond_wait(&g_cv, &g_mx);
			continue;
		}

		if (g_capture_path) {
			const char *path = g_capture_path;
			int front = g_front;

			pthread_mutex_unlock(&g_mx);
			ok = capture_front(front, path);
			pthread_mutex_lock(&g_mx);
			g_capture_ok = ok;
			g_capture_path = NULL;
			pthread_cond_broadcast(&g_idle);
			continue;
		}

		if (g_want_blank) {
			g_want_blank = false;
			g_blanking = true;
			pthread_mutex_unlock(&g_mx);
			glClearColor(0, 0, 0, 1);
			glClear(GL_COLOR_BUFFER_BIT);
			eglSwapBuffers(g_egl_display, g_egl_surface);
			show_frame();
			pthread_mutex_lock(&g_mx);
			g_blanking = false;
			pthread_cond_broadcast(&g_idle);
			continue;
		}

		frame = g_pending;
		g_pending  = -1;
		g_inflight = frame;

		/* The overlay is read here, under the lock the host's next
		 * diatom_port_overlay takes, so the borrowed pointer is never read
		 * after the host has moved on. */
		now = diatom_port_now_us();
		ov_live = g_ov && now < g_ov_until;
		if (ov_live && g_ov_dirty) {
			glBindTexture(GL_TEXTURE_2D, g_overlay_tex);
			glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_ov_w, g_ov_h, 0,
			             GL_RGBA, GL_UNSIGNED_BYTE, g_ov);
			g_ov_dirty = false;
		}
		osd_live  = now < g_osd_until;
		osd_kind  = g_osd_kind;
		osd_level = g_osd_level;
		osd_max   = g_osd_max;
		/* Blinking: the even seconds, the launcher's rhythm. */
		lowbat    = g_lowbat && (!g_lowbat_blink || (now / 1000000u) % 2 == 0);
		pthread_mutex_unlock(&g_mx);

		output_follow();
		if (g_egl_surface == EGL_NO_SURFACE) {
			pthread_mutex_lock(&g_mx);
			g_inflight = -1;
			pthread_cond_broadcast(&g_idle);
			continue;
		}
		t0 = diatom_port_now_us();
		upload_frame(&g_frames[frame]);
		draw_scene(&g_frames[frame], ov_live, osd_live, osd_kind, osd_level,
		           osd_max, lowbat, g_turned);
		eglSwapBuffers(g_egl_display, g_egl_surface);
		{
			uint64_t spent = diatom_port_now_us() - t0;

			g_stat_draw_us += spent;
			if (spent > g_stat_draw_max_us) g_stat_draw_max_us = spent;
			g_stat_draws++;
		}
		if (g_present_debug) {
			static int n;
			uint64_t t1 = diatom_port_now_us();
			if (++n >= 60) {
				n = 0;
				port_logf(DIATOM_LOG_DEBUG, "present: upload+draw+swap %llu us",
				          (unsigned long long)(t1 - t0));
			}
		}
		show_frame();

		pthread_mutex_lock(&g_mx);
		g_front    = frame;
		g_inflight = -1;
		pthread_cond_broadcast(&g_idle);
	}
	pthread_mutex_unlock(&g_mx);
	gl_stop();
	return arg;
}

/* Until nothing is pending, nothing is being drawn and no request is open.
 * The thread keeps running: callers want quiescence, not teardown. */
static void drain(void)
{
	pthread_mutex_lock(&g_mx);
	while (g_thread_running &&
	       (g_pending >= 0 || g_inflight >= 0 || g_want_blank || g_blanking ||
	        g_capture_path))
		pthread_cond_wait(&g_idle, &g_mx);
	pthread_mutex_unlock(&g_mx);
}

/* ==================== the port interface ==================================== */

void diatom_port_present(const void *src, int w, int h, size_t pitch,
                         diatom_pixfmt fmt, diatom_rect dst, diatom_filter filter)
{
	mailbox_frame *f;
	size_t need;
	int i;

	/* Dupe frame: the panel already shows it. */
	if (!src || w <= 0 || h <= 0 || !g_thread_running) return;

	pthread_mutex_lock(&g_mx);
	for (i = 0; i < MAILBOX_FRAMES; i++)
		if (i != g_front && i != g_inflight && i != g_pending) break;
	if (i == MAILBOX_FRAMES) {
		i = g_pending;
		g_pending = -1;
		g_stat_replaced++;
	}
	pthread_mutex_unlock(&g_mx);

	f = &g_frames[i];
	need = pitch * (size_t)h;
	if (need > f->cap) {
		/* Grows only, and only when a core's geometry outgrows every frame so
		 * far: a few times per game at most, never per frame. */
		uint8_t *p = realloc(f->pixels, need);
		if (!p) {
			diatom_port_log(DIATOM_LOG_WARN, "present: no memory for the frame; dropped");
			return;
		}
		f->pixels = p;
		f->cap = need;
	}
	/* What the port was handed, once per change, as brick.c logs it. Against
	 * the last frame logged, not the slot's old contents: the slots rotate. */
	{
		static int lw = -1, lh = -1;
		static size_t lpitch;
		static diatom_rect ldst;
		static diatom_filter lfilter;

		if (w != lw || h != lh || pitch != lpitch || filter != lfilter ||
		    memcmp(&dst, &ldst, sizeof dst) != 0) {
			lw = w; lh = h; lpitch = pitch; ldst = dst; lfilter = filter;
			port_logf(DIATOM_LOG_INFO,
			          "present: src %dx%d pitch %zu fmt %d -> dst %dx%d at %d,%d "
			          "(surface %dx%d) %s",
			          w, h, pitch, (int)fmt, dst.w, dst.h, dst.x, dst.y,
			          g_surface_w, g_surface_h,
			          filter == DIATOM_FILTER_SHARP ? "sharp" :
			          filter == DIATOM_FILTER_SMOOTH ? "smooth" :
			          filter == DIATOM_FILTER_FILE ? "file" : "nearest");
		}
	}
	memcpy(f->pixels, src, need);
	f->w = w;
	f->h = h;
	f->pitch = pitch;
	f->fmt = fmt;
	f->dst = dst;
	f->filter = filter;

	pthread_mutex_lock(&g_mx);
	g_presented = true;
	if (g_pending >= 0) g_stat_replaced++;
	g_pending = i;
	pthread_cond_signal(&g_cv);
	pthread_mutex_unlock(&g_mx);
}

void diatom_port_session_summary(void)
{
	pthread_mutex_lock(&g_mx);
	printf("diatom: screen %llu frames shown, %llu replaced before showing, %llu refreshes "
	       "repeated, %llu long gaps; draw avg %.2f ms max %.2f ms\n",
	       (unsigned long long)g_stat_shown, (unsigned long long)g_stat_replaced,
	       (unsigned long long)g_stat_repeats, (unsigned long long)g_stat_gaps,
	       g_stat_draws ? (double)g_stat_draw_us / (double)g_stat_draws / 1000.0 : 0.0,
	       (double)g_stat_draw_max_us / 1000.0);
	g_stat_shown = g_stat_replaced = g_stat_repeats = g_stat_gaps = 0;
	g_stat_draw_us = g_stat_draw_max_us = g_stat_draws = 0;
	g_stat_have_seq = false;
	pthread_mutex_unlock(&g_mx);
	fflush(stdout);
}

void diatom_port_overlay(const uint8_t *bgra, int w, int h, unsigned ms)
{
	pthread_mutex_lock(&g_mx);
	if (!bgra || ms == 0 || w <= 0 || h <= 0) {
		g_ov = NULL;
		g_ov_until = 0;
	} else if (w > g_surface_w || h > g_surface_h) {
		/* Refused, not clipped: see diatom_port.h. */
		diatom_port_log(DIATOM_LOG_WARN, "overlay larger than the surface; ignored");
	} else {
		g_ov = bgra;
		g_ov_w = w;
		g_ov_h = h;
		g_ov_until = diatom_port_now_us() + (uint64_t)ms * 1000ull;
		g_ov_dirty = true;
	}
	pthread_mutex_unlock(&g_mx);
}

void diatom_port_present_stop(diatom_park park)
{
	bool was_presenting;

	if (!g_thread_running) return;
	drain();

	pthread_mutex_lock(&g_mx);
	was_presenting = g_presented;
	g_presented = false;
	pthread_mutex_unlock(&g_mx);

	/* Nothing presented since the last stop: the launcher has the display,
	 * and parking would take it (the Brick learned this the hard way, see
	 * brick.c). */
	if (!was_presenting) return;

	if (park == DIATOM_PARK_BLANK) {
		pthread_mutex_lock(&g_mx);
		g_want_blank = true;
		pthread_cond_signal(&g_cv);
		pthread_mutex_unlock(&g_mx);
		drain();
	}
	/* KEEP leaves the last frame on glass, and the buffer behind it stays
	 * allocated: removing a framebuffer that is on glass blanks the panel.
	 * The launcher's first flip replaces it. */
	give_display();
}

/* ---------- audio, as on the Brick ------------------------------------------ */

static bool audio_open(const char *name)
{
	SDL_AudioSpec want, have;

	if (g_audio) { SDL_CloseAudioDevice(g_audio); g_audio = 0; }
	if (name && *name) setenv("AUDIODEV", name, 1);
	else               unsetenv("AUDIODEV");

	SDL_memset(&want, 0, sizeof want);
	want.freq     = AUDIO_RATE;
	want.format   = AUDIO_S16SYS;
	want.channels = 2;
	want.samples  = 1024;

	if (SDL_WasInit(SDL_INIT_AUDIO) == 0 && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		return false;
	g_audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if (!g_audio) return false;
	SDL_PauseAudioDevice(g_audio, 0);
	port_logf(DIATOM_LOG_INFO,
	          "audio: opened %s at %d Hz, %d ch, %d frames/period, %u byte buffer",
	          name && *name ? name : "the default device",
	          have.freq, have.channels, have.samples, have.size);
	return true;
}

bool diatom_port_audio_set(const char *name, char *actual, size_t cap)
{
	const char *want = name ? name : "";
	bool ok;

	if (g_audio && !strcmp(want, g_audio_dev)) {
		diatom_port_audio_get(actual, cap);
		return true;
	}
	ok = audio_open(name);
	/* RikuGame: a USB DAC refuses its first stream (dmix's "unable to start
	 * PCM stream", Broken pipe) and takes the next, however long it has been
	 * plugged in (KTMicro, 2026-11-07, measured with aplay: 0.4 s apart).
	 * Once more, 300 ms on, rather than the speaker and TortOS's retry 5 s
	 * later */
	if (!ok && name && !strcmp(name, "usb")) {
		SDL_Delay(300);
		ok = audio_open(name);
	}
	if (!ok) {
		port_logf(DIATOM_LOG_WARN, "audio: %s unavailable (%s); using the default",
		          name && *name ? name : "the default device", SDL_GetError());
		if (audio_open(NULL)) g_audio_dev[0] = '\0';
	} else {
		snprintf(g_audio_dev, sizeof g_audio_dev, "%s", name ? name : "");
	}
	diatom_port_audio_get(actual, cap);
	return ok;
}

/* Not at init: see diatom_port_audio_start in diatom_port.h. NOT fatal when
 * it fails. A port that cannot open a sound device can still put pixels where
 * the device wants them, and silence costs far less than no emulator: the
 * write path drops, and the host configures the session with capacity 0, which
 * turns dynamic rate control off rather than leaving it correcting for a
 * buffer that does not exist. Tried again at the next start, which costs
 * nothing when it fails. */
bool diatom_port_audio_start(void)
{
	if (g_audio) return true;
	if (audio_open(NULL)) {
		g_audio_dev[0] = '\0';
		return true;
	}
	port_logf(DIATOM_LOG_WARN, "audio unavailable (%s); continuing without sound",
	          SDL_GetError());
	return false;
}

void diatom_port_audio_get(char *out, size_t cap)
{
	if (out && cap) snprintf(out, cap, "%s", g_audio_dev);
}

size_t diatom_port_audio_write(const int16_t *frames, size_t n)
{
	size_t queued, room;

	if (g_audio && g_audio_dev[0] &&
	    SDL_GetAudioDeviceStatus(g_audio) == SDL_AUDIO_STOPPED) {
		diatom_port_log(DIATOM_LOG_WARN,
		                "audio: the sink went away; falling back to the default");
		g_audio_dev[0] = '\0';
		audio_open(NULL);
	}
	if (!g_audio || !frames || !n) return 0;
	queued = diatom_port_audio_queued();
	room   = queued >= (size_t)AUDIO_BUFFER_FRAMES
	       ? 0 : (size_t)AUDIO_BUFFER_FRAMES - queued;
	if (n > room) n = room;
	if (!n) return 0;
	SDL_QueueAudio(g_audio, frames, (Uint32)(n * AUDIO_FRAME_BYTES));
	return n;
}

size_t diatom_port_audio_queued(void)
{
	if (!g_audio) return 0;
	return SDL_GetQueuedAudioSize(g_audio) / AUDIO_FRAME_BYTES;
}

/* ---------- input ----------------------------------------------------------- */

/* The pad's keys as they are right now, for a start or after the kernel
 * dropped events (SYN_DROPPED): the held-at-entry rule needs to know about a
 * key that was already down. */
static void pad_resync(void)
{
	unsigned long keys[NLONGS(KEY_MAX)];
	size_t i;

	if (g_pad_fd < 0) return;
	memset(keys, 0, sizeof keys);
	if (ioctl(g_pad_fd, EVIOCGKEY(sizeof keys), keys) < 0) return;
	g_buttons = 0;
	for (i = 0; i < sizeof keymap / sizeof keymap[0]; i++)
		if (BIT_IS_SET(keys, keymap[i].code))
			g_buttons |= DIATOM_BIT(keymap[i].btn);
}

/* Normally found already, by jack_open's scan, which runs first. */
static void input_open(void)
{
	if (g_pad_fd < 0 || g_keys_fd < 0) input_scan();
	if (g_pad_fd < 0)
		diatom_port_log(DIATOM_LOG_WARN, "arcs: no gamepad found; no game input");
	if (g_keys_fd < 0)
		diatom_port_log(DIATOM_LOG_WARN, "arcs: no volume keys found");
	pad_resync();
}

/* The two volume keys, as level keys. What a key is, volume or brightness under
 * MENU, is settled when it goes down and kept while it is held, as TortOS keeps
 * it, so letting go of MENU mid-hold does not turn brightness into volume. A
 * press is latched until the host has read it, so a tap between two frames
 * counts; a key the events say is held is checked against the kernel, so a
 * release this port never saw cannot leave the host repeating. The stepping
 * and the repeat are the host's. */
static const int level_codes[2] = { KEY_VOLUMEUP, KEY_VOLUMEDOWN };
static struct {
	bool down;           /* held, by the events */
	bool pressed;        /* went down since the host last asked */
	bool bright;         /* went down with MENU held */
} g_level_key[2];

void diatom_port_input_poll(void)
{
	struct input_event ev[32];
	ssize_t n;
	size_t i, k;

	gain_jack_poll();

	while (g_pad_fd >= 0 && (n = read(g_pad_fd, ev, sizeof ev)) > 0) {
		for (i = 0; i < (size_t)n / sizeof ev[0]; i++) {
			if (ev[i].type == EV_SYN && ev[i].code == SYN_DROPPED) {
				pad_resync();
				continue;
			}
			if (ev[i].type != EV_KEY || ev[i].value == 2) continue;
			if (g_input_debug)
				port_logf(DIATOM_LOG_DEBUG, "key %d -> %d", ev[i].code, ev[i].value);
			for (k = 0; k < sizeof keymap / sizeof keymap[0]; k++) {
				if (keymap[k].code != ev[i].code) continue;
				if (ev[i].value) g_buttons |=  DIATOM_BIT(keymap[k].btn);
				else             g_buttons &= ~DIATOM_BIT(keymap[k].btn);
			}
		}
	}

	/* The volume keys are level keys, never reported as buttons and never
	 * sent to a core. With MENU held they are brightness instead, the
	 * Pixel 2's only way to it; the host sees the level move and treats
	 * MENU's release as the end of a chord. */
	while (g_keys_fd >= 0 && (n = read(g_keys_fd, ev, sizeof ev)) > 0) {
		for (i = 0; i < (size_t)n / sizeof ev[0]; i++) {
			int key;

			if (ev[i].type != EV_KEY || ev[i].value == 2) continue;
			if      (ev[i].code == KEY_VOLUMEUP)   key = 0;
			else if (ev[i].code == KEY_VOLUMEDOWN) key = 1;
			else continue;
			if (!ev[i].value) {
				g_level_key[key].down = false;
				continue;
			}
			if (g_input_debug)
				port_logf(DIATOM_LOG_DEBUG, "level key %d", ev[i].code);
			g_level_key[key].down    = true;
			g_level_key[key].pressed = true;
			g_level_key[key].bright  = ((g_buttons | g_ext) & DIATOM_BIT(DIATOM_BTN_MENU)) != 0;
		}
	}

	/* RikuGame: external pads, as player 1 beside the built-in controls
	 * (arcs_pads.h). Begun at the first game, not at diatom's start: SDL's
	 * look at every input node costs a close each, 10 to 50 ms while the
	 * boot is busy (input_scan). Their own bits, so the built-in pad's
	 * resync never clears what a pad holds. */
	if (!g_ext_on) {
		g_ext_on = true;
		pads_init(NULL);
	}
	{
		struct input_event pe[P_N];
		/* MENU as held before this frame's events: a pad that goes while
		 * holding it lets go of it, and that release opens the menu */
		bool menu_held = (g_ext & DIATOM_BIT(DIATOM_BTN_MENU)) != 0;
		int np = pads_poll(pe, P_N), j;
		static int tap;          /* a MENU tap's frames to go */

		for (j = 0; j < np; j++)
			for (k = 0; k < sizeof keymap / sizeof keymap[0]; k++) {
				if (keymap[k].code != pe[j].code) continue;
				if (pe[j].value) g_ext |=  DIATOM_BIT(keymap[k].btn);
				else             g_ext &= ~DIATOM_BIT(keymap[k].btn);
			}
		/* A player's pad went (Bluetooth asleep, a cable out): MENU, pressed
		 * one frame and let go the next, as a tap opens the launcher's menu,
		 * which says whose (arcs_pads.h, PADS_LOST) */
		/* Not when MENU is held: letting go of it opens the menu already */
		if (pads_take_lost() && !menu_held) tap = 2;
		/* RikuGame: the screen moved (output_follow) and the launcher's
		 * settings are the other's: MENU too, noted first, so the launcher
		 * sends this screen's and resumes without its menu. A MENU held
		 * opens the menu as it lets go, which sends them too: no note */
		if (__atomic_exchange_n(&g_output_moved, 0, __ATOMIC_ACQ_REL) && !menu_held &&
		    output_settings_stale()) {
			FILE *f = fopen("/tmp/arcs-output-moved", "w");

			if (f) fclose(f);
			port_logf(DIATOM_LOG_INFO, "arcs: paused for the %s's settings",
			          g_on_hdmi ? "HDMI" : "panel");
			tap = 2;
		}
		if (tap == 2)      g_ext |=  DIATOM_BIT(DIATOM_BTN_MENU);
		else if (tap == 1) g_ext &= ~DIATOM_BIT(DIATOM_BTN_MENU);
		if (tap) tap--;
	}
}

uint32_t diatom_port_input_state(void) { return g_buttons | g_ext; }
/* RikuGame: the external pads' bits, which skip the launcher's map (env.c) */
uint32_t diatom_port_input_state_ext(void) { return g_ext; }

/* RikuGame: players 2 to 4, the pads that claimed them (arcs_pads.h), as
 * Diatom's buttons through the built-in pad's codes, as player 1's are */
uint32_t diatom_port_input_state_player(int player)
{
	uint32_t pb = pads_player(player), out = 0;
	size_t k;
	int p;

	for (p = 0; pb && p < P_N; p++) {
		if (!(pb & (1u << p))) continue;
		for (k = 0; k < sizeof keymap / sizeof keymap[0]; k++)
			if (keymap[k].code == pads_code[p]) out |= DIATOM_BIT(keymap[k].btn);
	}
	return out;
}

void diatom_port_input_reset(void)
{
	struct input_event ev[32];

	while (g_pad_fd >= 0 && read(g_pad_fd, ev, sizeof ev) > 0) { }
	while (g_keys_fd >= 0 && read(g_keys_fd, ev, sizeof ev) > 0) { }
	memset(g_level_key, 0, sizeof g_level_key);
	pad_resync();
	/* RikuGame: an external pad's held buttons count once pressed again,
	 * so the press that started the game doesn't reach it */
	pads_flush();
	g_ext = 0;
}

/* ---------- levels: the hardware under them --------------------------------- */

void diatom_port_level_invalidate(void)
{
	g_level    = -1;
	g_out_was  = -1;
}

int diatom_port_level_positions(diatom_level_kind kind)
{
	/* Asked every frame, so the backlight is looked for once, not read each
	 * time. */
	static int have_backlight = -1;

	switch (kind) {
	case DIATOM_LEVEL_VOLUME:
		return g_mixer_fd >= 0 ? GAIN_LEVELS + 1 : 0;
	case DIATOM_LEVEL_BRIGHTNESS:
		if (have_backlight < 0) have_backlight = backlight_read() >= 0;
		return have_backlight ? BRIGHT_LEVELS + 1 : 0;
	default:
		return 0;
	}
}

int diatom_port_level_read(diatom_level_kind kind)
{
	long v;
	int raw;

	switch (kind) {
	case DIATOM_LEVEL_VOLUME:
		/* Kept as well as returned: the mute and the jack re-apply act on
		 * the level the hardware is at, read here the first frame after a
		 * handover, before any press writes one. */
		if (gain_io(&v, 0) < 0) return -1;
		g_level = raw_to_level((int)v);
		return g_level;
	case DIATOM_LEVEL_BRIGHTNESS:
		/* Nearest rung, so a level the launcher left between two reads as the
		 * closer one. */
		if ((raw = backlight_read()) < 0) return -1;
		return ladder_nearest(bright_ladder, BRIGHT_LEVELS + 1, raw);
	default:
		return -1;
	}
}

void diatom_port_level_write(diatom_level_kind kind, int pos)
{
	switch (kind) {
	case DIATOM_LEVEL_VOLUME:
		g_level = pos;
		gain_apply();
		levels_file_put(out_now(), pos);
		break;
	case DIATOM_LEVEL_BRIGHTNESS:
		if (pos < 0)             pos = 0;
		if (pos > BRIGHT_LEVELS) pos = BRIGHT_LEVELS;
		backlight_write(bright_ladder[pos]);
		break;
	default:
		break;
	}
}

/* The volume changed under the host when a plug went in or out and the
 * other output's level came back (gain_jack_poll): the host's levels.c then
 * reads it afresh, steps from it, and tells the launcher. */
bool diatom_port_level_moved(diatom_level_kind kind)
{
	if (kind != DIATOM_LEVEL_VOLUME || !g_level_moved) return false;
	g_level_moved = false;
	return true;
}

uint32_t diatom_port_level_keys(void)
{
	static const uint32_t as_volume[2] = { DIATOM_LEVEL_KEY_VOLUME_UP, DIATOM_LEVEL_KEY_VOLUME_DOWN };
	static const uint32_t as_bright[2] = { DIATOM_LEVEL_KEY_BRIGHTNESS_UP, DIATOM_LEVEL_KEY_BRIGHTNESS_DOWN };
	unsigned long keys[NLONGS(KEY_MAX)];
	uint32_t out = 0;
	bool asked = false;
	int k;

	for (k = 0; k < 2; k++) {
		if (g_level_key[k].down) {
			if (!asked) {
				memset(keys, 0, sizeof keys);
				if (g_keys_fd < 0 || ioctl(g_keys_fd, EVIOCGKEY(sizeof keys), keys) < 0)
					memset(keys, 0, sizeof keys);
				asked = true;
			}
			if (!BIT_IS_SET(keys, level_codes[k])) g_level_key[k].down = false;
		}
		if (g_level_key[k].down || g_level_key[k].pressed)
			out |= g_level_key[k].bright ? as_bright[k] : as_volume[k];
		g_level_key[k].pressed = false;
	}
	return out;
}

void diatom_port_level_shown(diatom_level_kind kind, int pos, int positions)
{
	osd_show(kind == DIATOM_LEVEL_BRIGHTNESS ? 1 : 0, pos, positions - 1);
}

void diatom_port_low_battery(bool on, bool blink)
{
	pthread_mutex_lock(&g_mx);
	g_lowbat = on;
	g_lowbat_blink = blink;
	pthread_mutex_unlock(&g_mx);
}

/* No hardware mute on this device, but the launcher may still hold one:
 * while it does, the level never comes back on. */
void diatom_port_mute_set(bool on)
{
	if (on == g_muted) return;
	g_muted = on;
	if (g_mixer_fd >= 0 && g_level >= 0) gain_apply();
}

bool diatom_port_mute_get(void) { return g_muted; }

void diatom_port_fast_clock(bool on)
{
	static bool said;

	if (!diatom_cpufreq_hold_top(on) && !said) {
		said = true;
		diatom_port_log(DIATOM_LOG_WARN, "arcs: could not set the CPU's lowest clock");
	}
}

/* ---------- lifecycle ------------------------------------------------------- */

/* ARC-S: the HDMI mode, by the launcher's rule (src/device/arcs.c, hdmi_pick
 * there): the two must agree, or these frames would not fit the mode the
 * shelf left lit. The size in the device's userdata file hdmi-mode (one line
 * such as 1920x1080), then 1280x720, then 1920x1080, then the TV's preferred
 * mode, then its first; progressive only, and of several at a size the one
 * closest to 60 Hz. */
#define HDMI_MODE_FILE "/mnt/SDCARD/.userdata/arcs/hdmi-mode"

/* RikuGame: a mode's refresh rate in mHz, from its pixel clock (kHz) */
static long long mode_mhz(const drmModeModeInfo *m)
{
	long long total = (long long)m->htotal * m->vtotal;

	return total ? m->clock * 1000000LL / total : 0;
}

static int hdmi_pick(const drmModeModeInfo *m, int n)
{
	int sizes[3][2] = { { 1280, 720 }, { 1280, 720 }, { 1920, 1080 } };
	int s, i, best = -1;
	long long best_off = 0;
	FILE *f = fopen(HDMI_MODE_FILE, "r");

	if (f) {
		int a, b;

		if (fscanf(f, "%dx%d", &a, &b) == 2 && a > 0 && b > 0) {
			sizes[0][0] = a;
			sizes[0][1] = b;
		}
		fclose(f);
	}
	for (s = 0; s < 3 && best < 0; s++)
		for (i = 0; i < n; i++) {
			long long total = (long long)m[i].htotal * m[i].vtotal, off;

			if (m[i].hdisplay != sizes[s][0] || m[i].vdisplay != sizes[s][1] ||
			    (m[i].flags & DRM_MODE_FLAG_INTERLACE) || !total) continue;
			/* mHz from the pixel clock (kHz), off 60 Hz */
			off = llabs(m[i].clock * 1000000LL / total - 60000);
			if (best < 0 || off < best_off) { best = i; best_off = off; }
		}
	for (i = 0; i < n && best < 0; i++)
		if (m[i].type & DRM_MODE_TYPE_PREFERRED) best = i;
	return best < 0 ? 0 : best;
}

/* The connected connector, the CRTC driving it and its mode. ARC-S: HDMI when
 * a cable is in, as the launcher picks it, else the panel (DSI), whose
 * preferred mode is its only mode (480x640). Called again by output_follow
 * when the cable moves during a game. Pass 0 takes only HDMI, pass 1 only
 * DSI, pass 2 anything. */
static bool kms_find(void)
{
	drmModeRes *res = drmModeGetResources(g_drm_fd);
	drmModeConnector *conn = NULL;
	drmModeEncoder *enc = NULL;
	drmModeCrtc *lit;
	int i;

	if (!res) return false;
	for (int pass = 0; pass < 3 && !conn; pass++)
		for (i = 0; i < res->count_connectors && !conn; i++) {
			drmModeConnector *c = drmModeGetConnector(g_drm_fd, res->connectors[i]);
			if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes > 0 &&
			    (pass == 2 ||
			     c->connector_type == (pass == 0 ? DRM_MODE_CONNECTOR_HDMIA
			                                     : DRM_MODE_CONNECTOR_DSI))) conn = c;
			else drmModeFreeConnector(c);
		}
	if (!conn) { drmModeFreeResources(res); return false; }

	g_connector_id = conn->connector_id;
	g_on_hdmi = conn->connector_type == DRM_MODE_CONNECTOR_HDMIA;
	g_mode = conn->modes[0];
	if (g_on_hdmi)
		g_mode = conn->modes[hdmi_pick(conn->modes, conn->count_modes)];
	else
		for (i = 0; i < conn->count_modes; i++)
			if (conn->modes[i].type & DRM_MODE_TYPE_PREFERRED) { g_mode = conn->modes[i]; break; }

	enc = drmModeGetEncoder(g_drm_fd, conn->encoder_id ? conn->encoder_id : conn->encoders[0]);
	if (enc) {
		if (enc->crtc_id) {
			g_crtc_id = enc->crtc_id;
		} else {
			for (i = 0; i < res->count_crtcs; i++)
				if (enc->possible_crtcs & (1u << i)) { g_crtc_id = res->crtcs[i]; break; }
		}
	}
	for (i = 0; i < res->count_crtcs; i++)
		if (res->crtcs[i] == g_crtc_id) g_crtc_pipe = i;
	/* The launcher already lit HDMI at this size (SDL picks among modes of a
	 * size by its own order): its exact mode, so a mode-set here, if one is
	 * ever needed, changes nothing the TV can see. */
	if (g_on_hdmi && g_crtc_id && (lit = drmModeGetCrtc(g_drm_fd, g_crtc_id))) {
		if (lit->mode_valid && lit->mode.hdisplay == g_mode.hdisplay &&
		    lit->mode.vdisplay == g_mode.vdisplay && mode_mhz(&lit->mode) / 1000 ==
		    mode_mhz(&g_mode) / 1000)   /* RikuGame: and its rate, not 30 Hz */
			g_mode = lit->mode;
		drmModeFreeCrtc(lit);
	}

	drmModeFreeEncoder(enc);
	drmModeFreeConnector(conn);
	drmModeFreeResources(res);
	return g_crtc_id != 0;
}

/* ARC-S: the RK817's control device, by the card's name, rk817ext: card 1,
 * as the HDMI output is card 0. */
static int mixer_open(void)
{
	char path[48], id[32];
	int n, fd;

	for (n = 0; n < 8; n++) {
		FILE *f;

		snprintf(path, sizeof path, "/sys/class/sound/card%d/id", n);
		if (!(f = fopen(path, "r"))) continue;
		if (!fgets(id, sizeof id, f)) id[0] = '\0';
		fclose(f);
		if (strncmp(id, "rk817ext", 8)) continue;
		snprintf(path, sizeof path, "/dev/snd/controlC%d", n);
		if ((fd = open(path, O_RDWR | O_CLOEXEC)) >= 0) return fd;
	}
	diatom_port_log(DIATOM_LOG_WARN, "arcs: no rk817ext sound card; no volume");
	return -1;
}

bool diatom_port_init(diatom_port_caps *out)
{
	g_input_debug   = getenv("DIATOM_INPUT_DEBUG") != NULL;
	g_present_debug = getenv("DIATOM_PRESENT_DEBUG") != NULL;

	g_drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
	if (g_drm_fd < 0) { perror("open /dev/dri/card0"); return false; }
	/* Opening the device while nobody holds master makes us master, and a
	 * resident Diatom must not hold the display while the launcher draws.
	 * Taken back at the first present. */
	drmDropMaster(g_drm_fd);

	if (!kms_find()) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no connected panel");
		return false;
	}
	g_cable_built = hdmi_cable();
	g_panel_w = g_mode.hdisplay;
	g_panel_h = g_mode.vdisplay;
	/* Portrait panel, landscape surface. On HDMI the panel's 640x480 all the
	 * same, scaled to the mode on glass (target_set). */
	g_turned    = g_panel_h > g_panel_w;
	g_surface_w = g_on_hdmi ? 640 : g_turned ? g_panel_h : g_panel_w;
	g_surface_h = g_on_hdmi ? 480 : g_turned ? g_panel_w : g_panel_h;

	g_gbm = gbm_create_device(g_drm_fd);
	if (!g_gbm) { diatom_port_log(DIATOM_LOG_ERROR, "arcs: no GBM device"); return false; }

	if (pthread_create(&g_thread, NULL, present_thread, NULL) != 0) {
		diatom_port_log(DIATOM_LOG_ERROR, "arcs: no presenting thread");
		return false;
	}
	pthread_mutex_lock(&g_mx);
	while (g_thread_ready == 0) pthread_cond_wait(&g_idle, &g_mx);
	pthread_mutex_unlock(&g_mx);
	if (g_thread_ready < 0) {
		pthread_join(g_thread, NULL);
		return false;
	}
	g_thread_running = true;

	g_mixer_fd = mixer_open();
	jack_open();
	input_open();

	/* No audio here: it opens once the launcher has drawn, or at the first
	 * game; see diatom_port_audio_start. */

	port_logf(DIATOM_LOG_INFO,
	          "arcs: %s %dx%d%s, surface %dx%d, crtc %u, audio %d Hz, pad %s",
	          g_on_hdmi ? "HDMI" : "panel",
	          g_panel_w, g_panel_h, g_turned ? " (turned)" : "",
	          g_surface_w, g_surface_h, g_crtc_id, AUDIO_RATE,
	          g_pad_fd >= 0 ? "yes" : "none");

	out->surface_w           = g_surface_w;
	out->surface_h           = g_surface_h;
	out->audio_rate          = AUDIO_RATE;
	out->audio_buffer_frames = AUDIO_BUFFER_FRAMES;   /* open or not yet */
	out->present_blocks      = false;
	return true;
}

void diatom_port_shutdown(void)
{
	int i;

	if (g_thread_running) {
		drain();
		pthread_mutex_lock(&g_mx);
		g_thread_stop = true;
		pthread_cond_signal(&g_cv);
		pthread_mutex_unlock(&g_mx);
		pthread_join(g_thread, NULL);
		g_thread_running = false;
	}
	give_display();
	for (i = 0; i < MAILBOX_FRAMES; i++) free(g_frames[i].pixels);
	/* The level and the brightness are user settings and stay where they are,
	 * as on the Brick. */
	if (g_mixer_fd >= 0) { close(g_mixer_fd); g_mixer_fd = -1; }
	if (g_pad_fd >= 0)   close(g_pad_fd);
	if (g_keys_fd >= 0)  close(g_keys_fd);
	if (g_jack_fd >= 0)  close(g_jack_fd);
	if (g_audio)         SDL_CloseAudioDevice(g_audio);
	SDL_Quit();
	/* The GBM surface and device go with the process: the buffer on glass
	 * stays allocated until then. */
	if (g_drm_fd >= 0)   close(g_drm_fd);
}

bool diatom_port_should_quit(void) { return false; }

/* The running core's name and version, for TortOS's in-game Info (its arcs.c). */
void diatom_port_core_named(const char *name, const char *version)
{
	FILE *f = fopen("/tmp/arcs-core.new", "w");

	if (!f) return;
	fprintf(f, "%s %s\n", name, version);
	fclose(f);
	rename("/tmp/arcs-core.new", "/tmp/arcs-core");
}

/* The screen at pause, overlay and Look included, for TortOS's in-game menu to
 * draw behind itself (its arcs.c, plat_pause_screen): the core's frame alone
 * would lose both. Gone first, so a failed capture leaves nothing stale. */
#define PAUSE_SCREEN "/tmp/arcs-pause-screen.bmp"
void diatom_port_pause_capture(void)
{
	unlink(PAUSE_SCREEN);
	if (!diatom_port_capture(PAUSE_SCREEN))
		port_logf(DIATOM_LOG_INFO, "arcs: no pause screen");
}

bool diatom_port_capture(const char *path)
{
	bool ok;

	if (!g_thread_running || !path) return false;
	drain();
	pthread_mutex_lock(&g_mx);
	g_capture_path = path;
	pthread_cond_signal(&g_cv);
	while (g_capture_path) pthread_cond_wait(&g_idle, &g_mx);
	ok = g_capture_ok;
	pthread_mutex_unlock(&g_mx);
	return ok;
}

uint64_t diatom_port_now_us(void)
{
	return diatom_ticks_to_us(SDL_GetPerformanceCounter(),
	                          SDL_GetPerformanceFrequency());
}

void diatom_port_log(diatom_log_level lvl, const char *msg)
{
	static const char *tag[] = { "debug", "info", "warn", "error" };
	fprintf(stderr, "[%s] %s\n", tag[lvl], msg);
}
