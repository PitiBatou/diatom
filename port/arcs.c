/* ARC-S port for plastron: GLES3/GBM/KMS presentation, SDL audio and
 * controller support, and evdev built-in input. A latest-wins mailbox feeds a
 * dedicated display thread. The host surface stays 640x480, turned clockwise
 * on the panel or fitted to HDMI's 4:3 frame. DRM master is held only while
 * presenting. Volume/backlight calibration is inherited from Pixel 2. No
 * libretro dependency enters this port. */
#define _GNU_SOURCE   /* pthread_setname_np: the threads named for top and perf */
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
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <math.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "diatom_port.h"
#include "ladder.h"
#include "port_clock.h"
#include "port_cpufreq.h"
#define ARCS_PADS_CLAIM             /* this side feeds the game: players claimed */
#include "arcs_shared.h"     /* What the launcher and Diatom share */
#include "arcs_pads.h"      /* External controllers */
#define PERF_TTF                 /* the overlay's text in a TrueType face */
#include "arcs_perf.h"      /* The performance overlay's pictures */
#include "arcs_disc.h"      /* The disc mark's shapes */

#define AUDIO_RATE 48000
/* Audio capacity is 4096 frames (about 85 ms at 48 kHz); rate control targets
 * approximately half capacity. */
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

/* The host surface stays 640x480. Output dimensions describe the portrait
 * panel or HDMI mode; g_turned selects panel rotation. */
static int  g_panel_w, g_panel_h;
static int  g_surface_w, g_surface_h;
static bool g_turned;
static bool g_capture_panel;   /* a capture laid out as the panel is, overlay and all */
static _Atomic unsigned g_game_turns;   /* the core's own quarter turns, SET_ROTATION */

bool diatom_port_set_rotation(unsigned quarter_turns)
{
	g_game_turns = quarter_turns & 3;
	return true;
}
static atomic_bool g_on_hdmi;   /* written by the presenting thread, read by input */

/* The 4:3 surface's place inside the current target, centered when aspect
 * ratios differ. */
static float g_pic_x, g_pic_y, g_pic_w, g_pic_h;
static int   g_target_w, g_target_h;

/* Three frame roles: front is retained for capture, inflight is rendering,
 * pending awaits display. A new frame takes a free slot or replaces pending;
 * the latest wins. */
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
/* The width TortOS lays its screens out for (TORTOS_SCREEN_W); its notices
 * and its battery dot are scaled from it to the surface */
#define LAUNCHER_W 1024.0f
static int    g_tex_w = -1, g_tex_h = -1;
static diatom_pixfmt g_tex_fmt;

/* ---------- the overlay and the level bar ----------------------------------- */

/* The host's overlay buffer, borrowed. Uploads happen under g_mx and a
 * replacement takes the same lock, so the host can free the old buffer safely. */
static const uint8_t *g_ov;
static int            g_ov_w, g_ov_h;
static uint64_t       g_ov_until;
static bool           g_ov_dirty;           /* a new image to upload */

static uint64_t g_osd_until;
static int      g_osd_level, g_osd_max, g_osd_kind;   /* kind 0 volume, 1 brightness */
static bool     g_lowbat, g_lowbat_blink;   /* the low-battery disc; under g_mx */

/* The disc mark (port/arcs_disc.h): the core's drive light, when it last
 * went out, and which mark DISC_FILE asks for */
static atomic_bool      g_disc_lit;
static _Atomic uint64_t g_disc_out_us;
static _Atomic unsigned g_disc_reads;    /* times it lit, this game */
static _Atomic int      g_disc_side;     /* a Famicom Disk System's disk and side */
static _Atomic uint64_t g_disc_side_us;  /* when it last changed */
#define DISC_BLINK_US 125000   /* the card's flicker, on and off each this long */
#define DISC_SIDE_US  1500000  /* a new side shown this long, steady */
static int              g_disc_kind;   /* presenting thread */

/* The performance overlay (port/arcs_perf.h): its level from PERF_FILE, the
 * panel the sampling thread drew, the graph the presenting thread draws each
 * frame from the turns diatom reports, and what that drawing costs */
#define PERF_RING 1024
#define PERF_X    8
#define PERF_Y    8
static diatom_perf_turn g_perf_ring[PERF_RING];
static _Atomic uint32_t g_perf_head;              /* turns written, in all */
static _Atomic int      g_perf_level;
static pthread_mutex_t  g_perf_mx = PTHREAD_MUTEX_INITIALIZER;
static perf_canvas      g_perf_panel;             /* under g_perf_mx */
static int              g_perf_panel_level;       /* under g_perf_mx */
static perf_layout      g_perf_panel_layout;      /* under g_perf_mx */
static bool             g_perf_panel_new;         /* under g_perf_mx */
static double           g_perf_target_ms = 1000.0 / 60.0;   /* under g_perf_mx */
static GLuint           g_perf_tex, g_perf_graph_tex;       /* presenting thread */
static int              g_perf_tex_w, g_perf_tex_h, g_perf_tex_level;
static perf_layout      g_perf_tex_layout;
static perf_canvas      g_perf_graph;
static int              g_perf_graph_w, g_perf_graph_h;
static _Atomic uint64_t g_perf_osd_us, g_perf_osd_n;

/* ---------- levels ---------------------------------------------------------- */

/* The RK817, found by name, its mixer reached by ioctl. Master Playback
 * Volume is non-inverted raw 0-255 (0 dB at 255); jackswitch controls
 * speaker/headphone selection. */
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

#define GAIN_RAW_MAX    255

static bool g_muted;                /* the launcher's */
static int  g_mixer_fd = -1;
static int  g_level = -1;           /* the position last read or written; -1 none */

/* Backlight uses /sys/class/backlight/backlight, range 0-255. The inherited
 * Pixel 2 ladder starts at 17 and uses geometric steps. */
#define BACKLIGHT "/sys/class/backlight/backlight/brightness"
#define BACKLIGHT_POWER "/sys/class/backlight/backlight/bl_power"
#define BRIGHT_LEVELS ((int)(sizeof bright_ladder / sizeof bright_ladder[0]) - 1)

/* ---------- input ----------------------------------------------------------- */

#define BITS_PER_LONG   (8 * (int)sizeof(long))
#define NLONGS(max)     (((max) + BITS_PER_LONG) / BITS_PER_LONG)
#define BIT_IS_SET(a,b) (((a)[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1UL)

static int      g_pad_fd = -1;      /* the gamepad: "rg_arc_joypad" */
static int      g_keys_fd = -1;     /* the volume keys: "gpio-keys-vol" */
static int      g_jack_fd = -1;     /* the codec's jack switch */
static uint32_t g_buttons;
static uint32_t g_ext;              /* External pads' buttons (arcs_pads.h) */
static bool     g_ext_on;           /* their look begun, at the first game */
static bool     g_input_debug;

/* Codes measured per cap: A/B/X/Y = 305/304/307/308, C/Z = 306/309. C/Z
 * default to R3/L3 unless remapped. MODE is host MENU; console layouts are
 * supplied by the launcher. */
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

/* One scan of the input nodes, keeping matches by identity rather than event
 * number, with no evdev closes on the startup path. The launcher handles the
 * power key. */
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
		/* Identify built-in inputs by name so an external
		 * controller cannot occupy their slots. */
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

/* The output in use: the requested USB first, then wired headphones,
 * requested HDMI, or the speaker. */
enum { OUT_SPK, OUT_HP, OUT_HDMI, OUT_USB, OUT_N };
_Static_assert((int)OUT_USB == (int)ARCS_LV_USB && (int)OUT_N == (int)ARCS_LV_N, "the levels file's order");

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

/* ARC-S: a level per output lives in LEVELS_FILE (arcs_shared.h), so a plug or
 * a move to or from HDMI brings back that output's level. The launcher writes
 * it before a game; whoever owns input keeps it up to date. */

static bool g_level_moved;          /* the level changed under the host: see diatom_port_level_moved */

static void levels_file_get(int lv[OUT_N])
{
	arcs_levels_read(lv);
}

static void levels_file_put(int out, int level)
{
	int lv[OUT_N];

	arcs_levels_read(lv);
	lv[out] = level;
	arcs_levels_write(lv);
}

/* The departing output's level is saved and the destination's restored; an
 * unset destination inherits the current level. */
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

/* Bilinear weights scaled so blending spans one destination pixel. Integer
 * scaling reduces to nearest sampling; CLAMP_TO_EDGE handles borders. */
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

/* The rect the unturned path maps the surface into, in target pixels */
typedef struct { float x, y, w, h; } frame_rect;

/* Landscape surface coordinates to clip space, turned clockwise for the
 * panel: (x,y) -> (H-y,x). Captures stay unturned. */

static void to_clip(float x, float y, bool turned, const frame_rect *fr, float *out)
{
	const frame_rect pic = { g_pic_x, g_pic_y, g_pic_w, g_pic_h };

	if (!fr) fr = &pic;
	if (turned) {
		float px = (float)g_surface_h - y, py = x;
		out[0] = px / (float)g_panel_w * 2.0f - 1.0f;
		out[1] = 1.0f - py / (float)g_panel_h * 2.0f;
	} else {
		float px = fr->x + x * fr->w / (float)g_surface_w;
		float py = fr->y + y * fr->h / (float)g_surface_h;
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

/* One textured or solid quad, the texture turned `turns` quarters
 * counter-clockwise; `src` is in texels. fr NULL is the 4:3 picture frame. */
static void draw_quad_turned(const frame_rect *fr, float x, float y, float w, float h,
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
	to_clip(x,     y,     turned, fr, &pos[0]);
	to_clip(x + w, y,     turned, fr, &pos[2]);
	to_clip(x,     y + h, turned, fr, &pos[4]);
	to_clip(x + w, y + h, turned, fr, &pos[6]);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, src);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void draw_quad(float x, float y, float w, float h, float sw, float sh, bool turned)
{
	draw_quad_turned(NULL, x, y, w, h, sw, sh, turned, 0);
}

/* Uniform locations per program, looked up once at first use; forget a
 * program's before deleting it, as GL may reuse its id */
typedef struct {
	GLuint prog;
	GLint u_tex, u_size, u_matrix, u_panel, u_scale, u_color;
	GLint mvp, fdir, fcount, out_size, tex_size, in_size, orig_size, texture, look_turn, mask;
} prog_locs;
static prog_locs g_locs[8];

static const prog_locs *locs_of(GLuint prog)
{
	static int next;
	prog_locs *l;
	int i;

	for (i = 0; i < 8; i++)
		if (g_locs[i].prog == prog) return &g_locs[i];
	l = &g_locs[next];
	next = (next + 1) % 8;
	*l = (prog_locs){
		prog,
		glGetUniformLocation(prog, "u_tex"), glGetUniformLocation(prog, "u_size"),
		glGetUniformLocation(prog, "u_matrix"), glGetUniformLocation(prog, "u_panel"),
		glGetUniformLocation(prog, "u_scale"), glGetUniformLocation(prog, "u_color"),
		glGetUniformLocation(prog, "MVPMatrix"), glGetUniformLocation(prog, "FrameDirection"),
		glGetUniformLocation(prog, "FrameCount"), glGetUniformLocation(prog, "OutputSize"),
		glGetUniformLocation(prog, "TextureSize"), glGetUniformLocation(prog, "InputSize"),
		glGetUniformLocation(prog, "OrigInputSize"), glGetUniformLocation(prog, "Texture"),
		glGetUniformLocation(prog, "look_turn"), glGetUniformLocation(prog, "MASK"),
	};
	return l;
}

static void locs_forget(GLuint prog)
{
	int i;

	for (i = 0; i < 8; i++)
		if (g_locs[i].prog == prog) g_locs[i].prog = 0;
}

/* The panel's colour matrix, loaded by matrix_load */
static float g_matrix[9];
static bool  g_matrix_on;

/* Selects the plain program and sets its four uniforms for a tw x th texture */
static void use_plain(float tw, float th)
{
	const prog_locs *l = locs_of(g_prog_plain);

	glUseProgram(g_prog_plain);
	glUniform1i(l->u_tex, 0);
	glUniform2f(l->u_size, tw, th);
	glUniformMatrix3fv(l->u_matrix, 1, GL_TRUE, g_matrix);
	glUniform1i(l->u_panel, g_matrix_on);
}

/* Draws a whole tw x th texture into a rect through the plain program */
static void draw_textured(GLuint tex, float tw, float th, const frame_rect *fr,
                          float x, float y, float w, float h, bool turned)
{
	glBindTexture(GL_TEXTURE_2D, tex);
	use_plain(tw, th);
	draw_quad_turned(fr, x, y, w, h, tw, th, turned, 0);
}

static void solid(float x, float y, float w, float h,
                  float r, float g, float b, float a, bool turned)
{
	glUseProgram(g_prog_solid);
	glUniform4f(locs_of(g_prog_solid)->u_color, r, g, b, a);
	draw_quad(x, y, w, h, 0, 0, turned);
}

/* RGB565 uploads as is; XRGB8888 is swizzled with alpha forced opaque, so
 * shaders see one format. */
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

/* The launcher's level OSD: a translucent top scrim with a 6-pixel bar */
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

/* The launcher's battery dot: radius 9, centered 34 pixels from the top and
 * right edges of its 1024-wide screen, so the same size and place as on the
 * shelf */
static void draw_low_battery(bool turned)
{
	const float k = (float)g_surface_w / LAUNCHER_W;
	const int r = (int)(9 * k + 0.5f), in = (int)(34 * k + 0.5f);
	const int cx = g_surface_w - in, cy = in;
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

/* A core's drive light, from diatom (src/rikugame_disc.h) */
void diatom_port_disc_led(bool on)
{
	if (!on && atomic_load(&g_disc_lit)) atomic_store(&g_disc_out_us, diatom_port_now_us());
	if (on && !atomic_load(&g_disc_lit)) atomic_fetch_add(&g_disc_reads, 1);
	atomic_store(&g_disc_lit, on);
}

/* The disk in a Famicom Disk System's drive, from diatom */
void diatom_port_disc_side(int side)
{
	if (side != atomic_load(&g_disc_side)) {
		atomic_store(&g_disc_side, side);
		atomic_store(&g_disc_side_us, diatom_port_now_us());
	}
}

/* DISC_FILE, twice a second: the mark this game's shelf has, 0 for none */
static void disc_refresh(void)
{
	static uint64_t last;
	uint64_t now = diatom_port_now_us();
	char b[16] = "";
	FILE *f;

	if (now - last < 500000) return;
	last = now;
	if ((f = fopen(DISC_FILE, "r"))) {
		if (!fgets(b, sizeof b, f)) b[0] = '\0';
		fclose(f);
	}
	g_disc_kind = atoi(b);
	if (g_disc_kind != DISC_CD && g_disc_kind != DISC_FLOPPY) g_disc_kind = DISC_NONE;
}

/* The mark to draw now: while the light is on and a moment after; the disc
 * steady (its turning says it is busy), the card flickering. The card shows
 * steady for a moment too when its side changes. */
static int disc_shown(uint64_t now)
{
	bool busy;

	disc_refresh();
	if (g_disc_kind == DISC_NONE) return DISC_NONE;
	busy = atomic_load(&g_disc_lit) || now - atomic_load(&g_disc_out_us) <= DISC_HOLD_US;
	if (g_disc_kind == DISC_CD) return busy ? DISC_CD : DISC_NONE;
	if (busy) return (now / DISC_BLINK_US) % 2 == 0 ? DISC_FLOPPY : DISC_NONE;
	return atomic_load(&g_disc_side) > 0 && now - atomic_load(&g_disc_side_us) < DISC_SIDE_US
	       ? DISC_FLOPPY : DISC_NONE;
}

/* In the bottom-right corner, as far in as the battery dot is at the top:
 * this frame's picture of it (the disc turning), uploaded and drawn; nearest
 * on the panel, where it is drawn at its own size, linear on HDMI */
static GLuint  g_disc_tex;   /* presenting thread */
static uint8_t g_disc_px[DISC_SIZE * DISC_SIZE * 4];

static void draw_disc(int kind, bool turned)
{
	const float k = (float)g_surface_w / LAUNCHER_W;
	const int in = (int)(34 * k + 0.5f);
	const GLint filter = turned ? GL_NEAREST : GL_LINEAR;

	disc_draw(g_disc_px, kind, disc_angle(diatom_port_now_us()), atomic_load(&g_disc_side));
	if (!g_disc_tex) {
		glGenTextures(1, &g_disc_tex);
		glBindTexture(GL_TEXTURE_2D, g_disc_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, DISC_SIZE, DISC_SIZE, 0,
		             GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	}
	glBindTexture(GL_TEXTURE_2D, g_disc_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, DISC_SIZE, DISC_SIZE,
	                GL_RGBA, GL_UNSIGNED_BYTE, g_disc_px);
	draw_textured(g_disc_tex, DISC_SIZE, DISC_SIZE, NULL,
	              (float)(g_surface_w - in - DISC_SIZE / 2),
	              (float)(g_surface_h - in - DISC_SIZE / 2),
	              DISC_SIZE, DISC_SIZE, turned);
}

/* The newest turns as graph points, each the time to the next turn's start
 * over the refreshes it stood for; a pause's gap draws as one frame */
static int perf_points(perf_point *pts, int n, double target_ms)
{
	uint32_t head = atomic_load_explicit(&g_perf_head, memory_order_acquire);
	uint32_t have = head > PERF_RING - 1 ? PERF_RING - 1 : head;
	int m, i;

	if (have < 2) return 0;
	m = (int)(have - 1 < (uint32_t)n ? have - 1 : (uint32_t)n);
	for (i = 0; i < m; i++) {
		uint32_t k = head - 1 - (uint32_t)m + (uint32_t)i;
		const diatom_perf_turn *t = &g_perf_ring[(k - 1) % PERF_RING];
		const diatom_perf_turn *u = &g_perf_ring[k % PERF_RING];
		double per = t->periods ? t->periods : 1;
		double d = (double)(u->start_us - t->start_us) / 1000.0 / per;

		if (d <= 0 || d > 250) d = target_ms;
		pts[i].frame_ms = (float)d;
		pts[i].core_ms  = (float)(t->core_us / 1000.0 / per);
	}
	return m;
}

static void perf_tex_params(GLuint tex)
{
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

/* Before a frame is drawn: the sampler's newest panel and this frame's graph,
 * uploaded. Returns the level to draw, 0 for none (also while the sampler
 * hasn't drawn a level just chosen). */
static int perf_prepare(void)
{
	static perf_point pts[PERF_RING];
	int level = atomic_load(&g_perf_level);
	uint64_t t0;
	double target_ms;
	perf_layout l;

	if (level <= PERF_OFF || level >= PERF_LEVELS) return 0;
	t0 = diatom_port_now_us();
	pthread_mutex_lock(&g_perf_mx);
	if (g_perf_panel_new && g_perf_panel.px) {
		if (!g_perf_tex) {
			glGenTextures(1, &g_perf_tex);
			perf_tex_params(g_perf_tex);
		}
		glBindTexture(GL_TEXTURE_2D, g_perf_tex);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_perf_panel.w, g_perf_panel.h, 0,
		             GL_RGBA, GL_UNSIGNED_BYTE, g_perf_panel.px);
		g_perf_tex_w = g_perf_panel.w;
		g_perf_tex_h = g_perf_panel.h;
		g_perf_tex_level = g_perf_panel_level;
		g_perf_tex_layout = g_perf_panel_layout;
		g_perf_panel_new = false;
	}
	target_ms = g_perf_target_ms;
	pthread_mutex_unlock(&g_perf_mx);
	if (!g_perf_tex || g_perf_tex_level != level) return 0;

	l = g_perf_tex_layout;
	if (l.gw > 0 && perf_canvas_size(&g_perf_graph, l.gw, l.gh)) {
		int n = perf_points(pts, l.gw, target_ms);

		perf_graph(&g_perf_graph, pts, n, target_ms);
		if (!g_perf_graph_tex) {
			glGenTextures(1, &g_perf_graph_tex);
			perf_tex_params(g_perf_graph_tex);
		}
		glBindTexture(GL_TEXTURE_2D, g_perf_graph_tex);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		if (g_perf_graph_w != l.gw || g_perf_graph_h != l.gh) {
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, l.gw, l.gh, 0,
			             GL_RGBA, GL_UNSIGNED_BYTE, g_perf_graph.px);
			g_perf_graph_w = l.gw;
			g_perf_graph_h = l.gh;
		} else {
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, l.gw, l.gh,
			                GL_RGBA, GL_UNSIGNED_BYTE, g_perf_graph.px);
		}
	}
	atomic_fetch_add(&g_perf_osd_us, diatom_port_now_us() - t0);
	atomic_fetch_add(&g_perf_osd_n, 1);
	return level;
}

/* The panel at the top left, the graph in its place; nearest on the panel,
 * where it is drawn at its own size, linear when scaled up for HDMI */
static void draw_perf(int level, bool turned)
{
	perf_layout l = g_perf_tex_layout;
	GLint filter = turned ? GL_NEAREST : GL_LINEAR;

	glBindTexture(GL_TEXTURE_2D, g_perf_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	draw_textured(g_perf_tex, (float)g_perf_tex_w, (float)g_perf_tex_h, NULL,
	              PERF_X, PERF_Y, (float)g_perf_tex_w, (float)g_perf_tex_h, turned);
	if (l.gw > 0 && g_perf_graph_tex) {
		glBindTexture(GL_TEXTURE_2D, g_perf_graph_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
		draw_textured(g_perf_graph_tex, (float)l.gw, (float)l.gh, NULL,
		              (float)(PERF_X + l.gx), (float)(PERF_Y + l.gy),
		              (float)l.gw, (float)l.gh, turned);
	}
}

/* A row-major 3x3 linear-light color matrix, read from /etc/panel-color at
 * startup; # lines are ignored. Without the file, no correction. */
#define MATRIX_PATH "/etc/panel-color"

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

/* The built-in program for a filter: Sharp's, or the plain one */
static GLuint look_program(diatom_filter filter)
{
	return filter == DIATOM_FILTER_SHARP ? g_prog_sharp : g_prog_plain;
}

/* A Look is LOOKS_DIR/<name>.glsl, combined RetroArch vertex/fragment source
 * with a //look sampling header, and an optional <name>.mask texture. GLES3 is
 * tried before GLES2; fragment coordinates are turned to landscape. */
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

	if (g_prog_look) {
		locs_forget(g_prog_look);
		glDeleteProgram(g_prog_look);
	}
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

/* A PNG bezel, drawn between the game and notices. /tmp/arcs-bezel on the
 * panel, /tmp/arcs-bezel-hdmi on HDMI, holds x y w h opacity integer path.
 * Width 0 preserves the default rect; -1 requests whole-line scaling; integer
 * 1 scales the game by whole numbers inside the rect. Missing configuration
 * disables the bezel. Panel coordinates are pixel-exact; HDMI's are in
 * 1920x1080 pixels whatever the mode. */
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
	if ((f = fopen(g_on_hdmi ? BEZEL_HDMI_FILE : BEZEL_FILE, "r"))) {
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
	const prog_locs *l = locs_of(prog);

	glUniformMatrix4fv(l->mvp, 1, GL_FALSE, ID);
	glUniform1i(l->fdir, 1);
	glUniform1i(l->fcount, frames++);
	glUniform2f(l->out_size, out_w, out_h);
	glUniform2f(l->tex_size, (float)f->w, (float)f->h);
	glUniform2f(l->in_size, (float)f->w, (float)f->h);
	glUniform2f(l->orig_size, (float)f->w, (float)f->h);
	glUniform1i(l->texture, 0);
	glUniform2f(l->look_turn, turned ? (float)g_surface_h : 0.0f, turned ? (float)g_panel_h : 0.0f);
	if (g_look_mask) {
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, g_look_mask);
		glActiveTexture(GL_TEXTURE0);
		glUniform1i(l->mask, 1);
	}
}

/* Integer chosen (diatom_port_display_mode). On HDMI without an
 * overlay the surface is scaled 1.5 (720p) or 2.25 (1080p) times onto the
 * TV, so a whole-number scale on the surface isn't one on the TV, and a grid
 * shader (LCD Grid) comes out uneven: there the scale is taken in the TV's
 * pixels instead, in its 4:3 picture. */
static atomic_bool g_scale_integer;

void diatom_port_display_mode(const char *name)
{
	g_scale_integer = name && !strcmp(name, "integer");
}

/* Draws one frame and whatever is over it onto the current target */
static void draw_scene(const mailbox_frame *f, bool overlay_live, bool osd_live,
                       int osd_kind, int osd_level, int osd_max, bool lowbat,
                       int perf, int disc, bool turned)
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
	/* The game's frame on the target: the 4:3 picture, or the whole output
	 * under an HDMI overlay */
	frame_rect pic = { g_pic_x, g_pic_y, g_pic_w, g_pic_h };
	const prog_locs *l;
	float rx, ry, rw, rh, sx, sy, out_w, out_h;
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
			/* CRT bezels: each source line covers whole output
			 * rows, centered on an even row; 243-line content
			 * fits at 2x, clipped. */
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
	/* Integer on HDMI without an overlay, in the TV's pixels */
	if (!panel && g_on_hdmi && !hdmi_bezel && g_scale_integer && f->w > 0 && f->h > 0 &&
	    pic.w > 0 && pic.h > 0) {
		int gw = (game_turns & 1) ? f->h : f->w, gh = (game_turns & 1) ? f->w : f->h;
		int k = (int)pic.w / gw < (int)pic.h / gh ? (int)pic.w / gw : (int)pic.h / gh;
		float ow, oh;

		if (k < 1) k = 1;
		ow = (float)(k * gw);
		oh = (float)(k * gh);
		rx = floorf((pic.w - ow) / 2.0f) * g_surface_w / pic.w;
		ry = floorf((pic.h - oh) / 2.0f) * g_surface_h / pic.h;
		rw = ow * g_surface_w / pic.w;
		rh = oh * g_surface_h / pic.h;
	}
	if (hdmi_bezel) {
		/* In surface units over the whole output: each surface unit is target/surface */
		pic = (frame_rect){ 0, 0, (float)g_target_w, (float)g_target_h };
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
	/* The game's size on glass: on HDMI dst is in the surface's pixels, which
	 * the frame then scales again (1.5 times at 720p); a quarter turn swaps the
	 * axes */
	sx = turned ? 1.0f : pic.w / (float)g_surface_w;
	sy = turned ? 1.0f : pic.h / (float)g_surface_h;
	out_w = (game_turns & 1) ? rh * sy : rw * sx;
	out_h = (game_turns & 1) ? rw * sx : rh * sy;

	l = locs_of(prog);
	glUseProgram(prog);
	glUniform1i(l->u_tex, 0);
	glUniform2f(l->u_size, (float)f->w, (float)f->h);
	glUniformMatrix3fv(l->u_matrix, 1, GL_TRUE, g_matrix);
	glUniform1i(l->u_panel, g_matrix_on);
	if (prog != g_prog_plain)
		glUniform2f(l->u_scale, out_w / (float)f->w, out_h / (float)f->h);
	if (from_file) look_uniforms(prog, f, out_w, out_h, turned);
	/* dst may reach past the surface (fill, overscale): GL clips it. */
	draw_quad_turned(&pic, rx, ry, rw, rh,
	                 from_file ? 1.0f : (float)f->w, from_file ? 1.0f : (float)f->h,
	                 turned, game_turns);

	/* Target alpha stays 1 while blending: the scanout controller may
	 * composite it. */
	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	/* The HDMI overlay over the whole output; the panel's and the notices in
	 * the 4:3 frame */
	if (hdmi_bezel)
		draw_textured(g_bezel_tex, (float)g_bezel_w, (float)g_bezel_h, &pic,
		              0, 0, (float)g_surface_w, (float)g_surface_h, false);
	if (panel && g_bezel_tex)
		draw_textured(g_bezel_tex, (float)g_bezel_w, (float)g_bezel_h, NULL,
		              0, 0, (float)g_bezel_w, (float)g_bezel_h, turned);
	if (overlay_live) {
		/* A notice comes in TortOS's pixels and is drawn at the
		 * same share of the 640-wide surface */
		float nw = g_ov_w * (float)g_surface_w / LAUNCHER_W;
		float nh = g_ov_h * (float)g_surface_w / LAUNCHER_W;
		draw_textured(g_overlay_tex, (float)g_ov_w, (float)g_ov_h, NULL,
		              ((float)g_surface_w - nw) / 2,
		              (float)g_surface_h - nh - (float)(g_surface_h / 24),
		              nw, nh, turned);
	}
	if (osd_live)
		draw_level_bar(osd_kind, osd_level, osd_max, turned);
	if (lowbat)
		draw_low_battery(turned);
	if (perf)
		draw_perf(perf, turned);
	if (disc)
		draw_disc(disc, turned);
	glDisable(GL_BLEND);
}

/* ==================== KMS =================================================== */

static void bo_destroyed(struct gbm_bo *bo, void *data)
{
	uint32_t fb = (uint32_t)(uintptr_t)data;

	if (fb) drmModeRmFB(gbm_device_get_fd(gbm_bo_get_device(bo)), fb);
}

/* One cached ARGB8888 framebuffer per GBM buffer, in the launcher's scanout
 * format: page flips cannot change format. */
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

/* Takes DRM master and inspects the active CRTC: an existing mode is flipped
 * into, the first standalone frame mode-set. */
static long long mode_mhz(const drmModeModeInfo *m);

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
	/* Lit at another rate (the launcher's SDL took 1080p30): a flip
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

/* Shown and replaced frames and repeated refreshes, logged to tell game
 * cadence from display cadence. Atomic, so the flip wait holds no lock. */
static _Atomic uint64_t g_stat_shown, g_stat_replaced, g_stat_repeats, g_stat_gaps;
static _Atomic uint64_t g_stat_draw_us, g_stat_draw_max_us, g_stat_draws;
static unsigned    g_stat_seq;   /* presenting thread only */
static atomic_bool g_stat_have_seq;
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

/* Puts what was just swapped on glass and waits until it is there */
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
		/* If the previous owner's flip is pending, wait a refresh and
		 * retry a bounded number of times. */
		while ((ret = drmModePageFlip(g_drm_fd, g_crtc_id, fb,
		                              DRM_MODE_PAGE_FLIP_EVENT, &done)) != 0 &&
		       errno == EBUSY && tries++ < 5)
			wait_vblank();
		/* On format-related EINVAL, mode-set our framebuffer; page
		 * flips cannot replace the splash's incompatible scanout
		 * format. */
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

/* ==================== the performance overlay's sampling ==================== */

/* Recordings, a pair of CSV files a game: each turn, and each reading */
#define PERF_DIR "/mnt/SDCARD/.userdata/arcs/perf"
/* Fira Sans, which TortOS copies beside its own face on the card */
#define PERF_FONT    "/mnt/SDCARD/TortOS/FiraSans-Regular.ttf"
#define PERF_FONT_PX 15

static pthread_t   g_perf_thread;
static bool        g_perf_thread_on;
static atomic_bool g_perf_stop, g_perf_session_end;

/* The recording open now, for the frame loop to record the game's input
 * beside it (src/rikugame_replay.h): its id, 0 for none, and its path
 * without an extension */
static _Atomic unsigned g_rec_id;
static unsigned         g_rec_serial;               /* the sampling thread's */
static pthread_mutex_t  g_rec_mx = PTHREAD_MUTEX_INITIALIZER;
static char             g_rec_base[400];            /* under g_rec_mx */

/* A replay: recorded whatever PERF_FILE says, named as one, and its summary
 * says what it replayed and how the pictures compared */
static atomic_bool  g_replay, g_replay_over;         /* over: until its game's end is seen */
static char         g_replay_of[200];               /* under g_rec_mx */
static _Atomic long g_replay_frames, g_replay_compared, g_replay_desync;

typedef struct {
	/* The device's files, found once */
	char gpu_freq[320], cpu_temp[320], gpu_temp[320], bat[320], profiling[340];
	/* The last reading's counters */
	bool     primed;
	uint64_t t_us;
	uint32_t head;
	perf_cpu_times cpu;
	unsigned long long gpu_ns;
	int      gpu_fd;
	uint64_t repeats, draw_us, draws, osd_us, osd_n;
	uint32_t dropped0;
	bool     profiling_on;
	perf_canvas canvas;
	/* Recording */
	FILE    *frames, *sys;
	uint32_t rec_head;
	uint32_t ended_at;   /* the turns written when the last game ended */
	/* The recording's summary, kept as it goes and written at its end */
	char     rec_base[400];
	long     rec_start;
	unsigned sum_n, sum_full, sum_late, sum_mw_n;
	double   sum_fps, sum_core, sum_cpu, sum_mw, sum_target, max_frame;
	int      max_cpu_c, max_gpu_c, bat_first, bat_last, cpu_top, charged;
	double   rec_secs;
	uint64_t rec_t0;
	char     label[160];
	char     replay_of[200];   /* the recording this one replays, "" for play */
} perf_sampler;

static size_t perf_read(const char *path, char *buf, size_t cap)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0) { buf[0] = '\0'; return 0; }
	n = read(fd, buf, cap - 1);
	close(fd);
	if (n < 0) n = 0;
	buf[n] = '\0';
	return (size_t)n;
}

static long long perf_read_ll(const char *path)
{
	char b[64];

	if (!path[0] || !perf_read(path, b, sizeof b)) return -1;
	return strtoll(b, NULL, 10);
}

/* The GPU's clock, the CPU's and GPU's temperature zones, the battery and
 * Panfrost's profiling switch, by what they call themselves */
static void perf_find(perf_sampler *st)
{
	char path[320], b[64];
	struct dirent *e;
	DIR *d;

	if ((d = opendir("/sys/class/devfreq"))) {
		while ((e = readdir(d)))
			if (strstr(e->d_name, "gpu")) {
				snprintf(st->gpu_freq, sizeof st->gpu_freq, "/sys/class/devfreq/%s/cur_freq", e->d_name);
				break;
			}
		closedir(d);
	}
	if ((d = opendir("/sys/class/thermal"))) {
		while ((e = readdir(d))) {
			if (strncmp(e->d_name, "thermal_zone", 12)) continue;
			snprintf(path, sizeof path, "/sys/class/thermal/%s/type", e->d_name);
			perf_read(path, b, sizeof b);
			snprintf(path, sizeof path, "/sys/class/thermal/%s/temp", e->d_name);
			if (strstr(b, "cpu") && !st->cpu_temp[0]) snprintf(st->cpu_temp, sizeof st->cpu_temp, "%s", path);
			if (strstr(b, "gpu") && !st->gpu_temp[0]) snprintf(st->gpu_temp, sizeof st->gpu_temp, "%s", path);
		}
		closedir(d);
	}
	if ((d = opendir("/sys/class/power_supply"))) {
		while ((e = readdir(d))) {
			if (e->d_name[0] == '.') continue;
			snprintf(path, sizeof path, "/sys/class/power_supply/%s/type", e->d_name);
			perf_read(path, b, sizeof b);
			if (!strncmp(b, "Battery", 7)) {
				snprintf(st->bat, sizeof st->bat, "/sys/class/power_supply/%s", e->d_name);
				break;
			}
		}
		closedir(d);
	}
	if ((d = opendir("/sys/bus/platform/drivers/panfrost"))) {
		while ((e = readdir(d))) {
			snprintf(path, sizeof path, "/sys/bus/platform/drivers/panfrost/%s/profiling", e->d_name);
			if (strchr(e->d_name, '.') && e->d_name[0] != '.' && access(path, W_OK) == 0) {
				snprintf(st->profiling, sizeof st->profiling, "%s", path);
				break;
			}
		}
		closedir(d);
	}
	st->gpu_fd = -1;
}

/* Panfrost counts each client's busy time only while profiling is on: on for
 * the full panel or a recording, and off again after */
static void perf_profiling(perf_sampler *st, bool on)
{
	int fd;

	if (!st->profiling[0] || st->profiling_on == on) return;
	if ((fd = open(st->profiling, O_WRONLY | O_CLOEXEC)) >= 0) {
		if (write(fd, on ? "1" : "0", 1) == 1) st->profiling_on = on;
		close(fd);
	}
}

/* This process's Panfrost client: its fdinfo, the file descriptor kept */
static bool perf_gpu(perf_sampler *st, perf_gpu_info *g)
{
	char path[300], buf[2048];
	struct dirent *e;
	DIR *d;

	if (st->gpu_fd >= 0) {
		snprintf(path, sizeof path, "/proc/self/fdinfo/%d", st->gpu_fd);
		perf_read(path, buf, sizeof buf);
		perf_parse_fdinfo(buf, g);
		if (g->panfrost) return true;
		st->gpu_fd = -1;
	}
	if (!(d = opendir("/proc/self/fdinfo"))) return false;
	while ((e = readdir(d))) {
		if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
		snprintf(path, sizeof path, "/proc/self/fdinfo/%s", e->d_name);
		perf_read(path, buf, sizeof buf);
		perf_parse_fdinfo(buf, g);
		if (g->panfrost) {
			st->gpu_fd = atoi(e->d_name);
			break;
		}
	}
	closedir(d);
	return g->panfrost;
}

/* A counter that a game's end set back to zero reads from zero */
static uint64_t perf_delta(uint64_t now, uint64_t was)
{
	return now >= was ? now - was : now;
}

/* One reading: the turns since the last, the screen's counters, and the
 * device's files */
static void perf_take(perf_sampler *st, perf_sample *s)
{
	char buf[4096];
	uint64_t now = diatom_port_now_us();
	uint32_t head = atomic_load_explicit(&g_perf_head, memory_order_acquire);
	uint64_t repeats = g_stat_repeats, draw_us = g_stat_draw_us,
	         draws = g_stat_draws, osd_us = g_perf_osd_us, osd_n = g_perf_osd_n;
	perf_cpu_times cpu;
	perf_gpu_info gpu;
	long long v;
	int i;

	memset(s, 0, sizeof *s);
	s->fps = s->frame_ms = s->frame_max_ms = s->core_ms = s->draw_ms = s->osd_ms = -1;
	s->cpu_pct = s->cpu_mhz = s->cpu_max_mhz = s->cpu_top_mhz = s->cpu_c = -1;
	s->gpu_pct = s->gpu_mhz = s->gpu_c = -1;
	s->mem_free_mb = s->mem_diatom_mb = s->mem_gpu_mb = -1;
	s->bat_pct = s->bat_ma = s->bat_mw = s->bat_min_left = -1;
	s->snd_ms = s->snd_dropped = -1;
	for (i = 0; i < 4; i++) s->cpu_core_pct[i] = -1;

	/* The turns since the last reading */
	if (st->primed && head > st->head + 1) {
		uint32_t from = head - st->head > PERF_RING - 2 ? head - (PERF_RING - 2) : st->head;
		double ms = 0, worst = 0, core = 0;
		unsigned frames = 0, periods = 0;
		uint32_t k;

		for (k = from + 1; k < head; k++) {
			const diatom_perf_turn *t = &g_perf_ring[(k - 1) % PERF_RING];
			const diatom_perf_turn *u = &g_perf_ring[k % PERF_RING];
			double d = (double)(u->start_us - t->start_us) / 1000.0;
			double per = t->periods ? t->periods : 1;

			if (d <= 0 || d > 250) continue;   /* across a pause */
			ms += d;
			if (d / per > worst) worst = d / per;
			frames += t->frames;
			periods += t->periods ? t->periods : 1;
			core += t->core_us / 1000.0;
		}
		if (periods && ms > 0) {
			s->fps = frames * 1000.0 / ms;
			s->frame_ms = ms / periods;
			s->frame_max_ms = worst;
			s->core_ms = frames ? core / frames : 0;
		}
	}
	if (head) {
		const diatom_perf_turn *last = &g_perf_ring[(head - 1) % PERF_RING];

		s->target_fps = last->fps;
		s->mode = last->mode;
		s->snd_ms = (int)(last->audio_us / 1000);
		if (!st->primed) st->dropped0 = last->audio_dropped;
		s->snd_dropped = (int)(last->audio_dropped - st->dropped0);
		if (last->fps > 0) {
			pthread_mutex_lock(&g_perf_mx);
			g_perf_target_ms = 1000.0 / last->fps;
			pthread_mutex_unlock(&g_perf_mx);
		}
	}
	if (st->primed) {
		uint64_t dd = perf_delta(draws, st->draws), on = perf_delta(osd_n, st->osd_n);

		s->late = (int)perf_delta(repeats, st->repeats);
		if (dd) s->draw_ms = (double)perf_delta(draw_us, st->draw_us) / (double)dd / 1000.0;
		if (on) s->osd_ms = (double)perf_delta(osd_us, st->osd_us) / (double)on / 1000.0;
	}

	/* The CPU: all, each core, the clock, cooling's cap and the temperature */
	perf_read("/proc/stat", buf, sizeof buf);
	perf_parse_stat(buf, &cpu);
	if (st->primed) {
		s->cpu_pct = perf_pct(st->cpu.busy[0], st->cpu.total[0], cpu.busy[0], cpu.total[0]);
		for (i = 0; i < 4; i++)
			s->cpu_core_pct[i] = perf_pct(st->cpu.busy[i + 1], st->cpu.total[i + 1],
			                              cpu.busy[i + 1], cpu.total[i + 1]);
	}
	st->cpu = cpu;
	if ((v = perf_read_ll("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq")) > 0) s->cpu_mhz = (int)(v / 1000);
	if ((v = perf_read_ll("/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq")) > 0) s->cpu_max_mhz = (int)(v / 1000);
	if ((v = perf_read_ll("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq")) > 0) s->cpu_top_mhz = (int)(v / 1000);
	if ((v = perf_read_ll(st->cpu_temp)) > 0) s->cpu_c = (int)((v + 500) / 1000);

	/* The GPU: its clock, temperature, this process's busy time and memory */
	if ((v = perf_read_ll(st->gpu_freq)) > 0) s->gpu_mhz = (int)(v / 1000000);
	if ((v = perf_read_ll(st->gpu_temp)) > 0) s->gpu_c = (int)((v + 500) / 1000);
	if (perf_gpu(st, &gpu)) {
		unsigned long long ns = gpu.frag_ns > gpu.vert_ns ? gpu.frag_ns : gpu.vert_ns;

		if (st->profiling_on && st->primed && st->gpu_ns && ns >= st->gpu_ns && now > st->t_us)
			s->gpu_pct = (int)((ns - st->gpu_ns) / 10 / (now - st->t_us));
		if (s->gpu_pct > 100) s->gpu_pct = 100;
		st->gpu_ns = st->profiling_on ? ns : 0;
		if (gpu.resident_kib >= 0) s->mem_gpu_mb = (int)(gpu.resident_kib / 1024);
	}

	/* Memory free, and this process's */
	perf_read("/proc/meminfo", buf, sizeof buf);
	{
		const char *m = strstr(buf, "MemAvailable:");

		if (m) s->mem_free_mb = (int)(strtol(m + 13, NULL, 10) / 1024);
	}
	perf_read("/proc/self/statm", buf, sizeof buf);
	{
		long pages = 0, rss = 0;

		if (sscanf(buf, "%ld %ld", &pages, &rss) == 2)
			s->mem_diatom_mb = (int)(rss * (sysconf(_SC_PAGESIZE) / 1024) / 1024);
	}

	/* The battery: level, draw and time left while discharging */
	if (st->bat[0]) {
		char p[360];
		long long ua, uv, uah;

		snprintf(p, sizeof p, "%s/capacity", st->bat);
		s->bat_pct = (int)perf_read_ll(p);
		snprintf(p, sizeof p, "%s/current_avg", st->bat);
		if ((ua = perf_read_ll(p)) == -1) {
			snprintf(p, sizeof p, "%s/current_now", st->bat);
			ua = perf_read_ll(p);
		}
		snprintf(p, sizeof p, "%s/voltage_avg", st->bat);
		if ((uv = perf_read_ll(p)) <= 0) {
			snprintf(p, sizeof p, "%s/voltage_now", st->bat);
			uv = perf_read_ll(p);
		}
		snprintf(p, sizeof p, "%s/status", st->bat);
		perf_read(p, buf, 64);
		s->charging = !strncmp(buf, "Charging", 8) || !strncmp(buf, "Full", 4);
		if (ua < 0) ua = -ua;
		s->bat_ma = (int)(ua / 1000);
		if (uv > 0) s->bat_mw = (int)(ua / 1000 * (uv / 1000) / 1000);
		snprintf(p, sizeof p, "%s/charge_now", st->bat);
		if (!s->charging && ua > 1000 && (uah = perf_read_ll(p)) > 0)
			s->bat_min_left = (int)(uah * 60 / ua);
	}

	st->head = head;
	st->t_us = now;
	st->repeats = repeats;
	st->draw_us = draw_us;
	st->draws = draws;
	st->osd_us = osd_us;
	st->osd_n = osd_n;
	st->primed = true;
}

/* PERF_FILE: "level record", then the game's label; absent is off */
static void perf_settings(int *level, bool *record, char *label, size_t cap)
{
	char buf[256], *nl;
	int l = 0, r = 0;

	*level = 0;
	*record = false;
	label[0] = '\0';
	if (!perf_read(PERF_FILE, buf, sizeof buf)) return;
	if (sscanf(buf, "%d %d", &l, &r) >= 1 && l > 0 && l < PERF_LEVELS) *level = l;
	*record = r == 1;
	if ((nl = strchr(buf, '\n'))) {
		snprintf(label, cap, "%s", nl + 1);
		label[strcspn(label, "\n")] = '\0';
	}
}

/* The summary Over The Hare's Performance page lists, beside the CSVs:
 * key=value lines (TortOS's src/rikugame_web.c) */
static void perf_summary_write(perf_sampler *st)
{
	char path[440];
	FILE *f;

	if (!st->sum_n || !st->rec_base[0]) return;
	snprintf(path, sizeof path, "%s.summary", st->rec_base);
	if (!(f = fopen(path, "w"))) return;
	fprintf(f, "start=%ld\nsecs=%.1f\ntarget=%.3f\nfps=%.2f\nfull=%.4f\nlate=%u\n"
	           "core_ms=%.2f\nframe_max_ms=%.2f\ncpu_pct=%.1f\ncpu_c_max=%d\ngpu_c_max=%d\n",
	        st->rec_start, st->rec_secs, st->sum_target / st->sum_n, st->sum_fps / st->sum_n,
	        (double)st->sum_full / st->sum_n, st->sum_late, st->sum_core / st->sum_n,
	        st->max_frame, st->sum_cpu / st->sum_n, st->max_cpu_c, st->max_gpu_c);
	if (st->sum_mw_n) fprintf(f, "mw=%.0f\n", st->sum_mw / st->sum_mw_n);
	if (st->bat_first >= 0) fprintf(f, "bat_start=%d\nbat_end=%d\n", st->bat_first, st->bat_last);
	if (st->cpu_top > 0) fprintf(f, "cpu_top_mhz=%d\n", st->cpu_top);
	fprintf(f, "charging=%d\n", st->charged);
	if (st->replay_of[0]) {
		long desync = atomic_load(&g_replay_desync);

		fprintf(f, "replay=1\nreplay_of=%s\nreplay_frames=%ld\nreplay_compared=%ld\n", st->replay_of,
		        atomic_load(&g_replay_frames), atomic_load(&g_replay_compared));
		if (desync >= 0) fprintf(f, "desync_frame=%ld\n", desync);
		else             fprintf(f, "desync_frame=none\n");
	}
	fclose(f);
}

static void perf_record_close(perf_sampler *st)
{
	if (st->frames || st->sys) perf_summary_write(st);
	if (st->frames) fclose(st->frames);
	if (st->sys) fclose(st->sys);
	st->frames = st->sys = NULL;
	st->rec_base[0] = '\0';
	st->replay_of[0] = '\0';
	atomic_store(&g_rec_id, 0);
}

/* A recording's files, named by the time and the game */
static bool perf_record_open(perf_sampler *st, const char *label)
{
	char name[200], path[400], stamp[32], clean[120];
	time_t t = time(NULL);
	size_t i, n = 0;

	mkdir(PERF_DIR, 0755);
	strftime(stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S", localtime(&t));
	for (i = 0; label[i] && n < sizeof clean - 1; i++)
		clean[n++] = strchr("/\\:*?\"<>|", label[i]) || (unsigned char)label[i] < 32 ? '_' : label[i];
	clean[n] = '\0';
	snprintf(name, sizeof name, "%s %s", stamp, n ? clean : "game");
	snprintf(st->rec_base, sizeof st->rec_base, "%s/%s", PERF_DIR, name);
	st->rec_start = (long)t;
	st->sum_n = st->sum_full = st->sum_late = st->sum_mw_n = 0;
	st->sum_fps = st->sum_core = st->sum_cpu = st->sum_mw = st->sum_target = st->max_frame = 0;
	st->max_cpu_c = st->max_gpu_c = st->cpu_top = st->charged = 0;
	st->bat_first = st->bat_last = -1;
	st->rec_secs = 0;
	snprintf(path, sizeof path, "%s/%s.frames.csv", PERF_DIR, name);
	st->frames = fopen(path, "w");
	snprintf(path, sizeof path, "%s/%s.system.csv", PERF_DIR, name);
	st->sys = fopen(path, "w");
	if (!st->frames || !st->sys) {
		perf_record_close(st);
		port_logf(DIATOM_LOG_WARN, "arcs: no recording in %s", PERF_DIR);
		return false;
	}
	fprintf(st->frames, "t_ms,frame_ms,core_ms,work_ms,frames,periods,mode,audio_ms\n");
	fprintf(st->sys, "t_ms,fps,target_fps,frame_ms,frame_max_ms,core_ms,draw_ms,late,"
	                 "cpu_pct,cpu0,cpu1,cpu2,cpu3,cpu_mhz,cpu_max_mhz,cpu_c,"
	                 "gpu_pct,gpu_mhz,gpu_c,mem_free_mb,diatom_mb,gpu_mem_mb,"
	                 "bat_pct,bat_ma,bat_mw,charging,snd_ms,snd_dropped,osd_ms,sampler_ms\n");
	st->rec_head = atomic_load(&g_perf_head);
	st->rec_t0 = 0;
	pthread_mutex_lock(&g_rec_mx);
	snprintf(g_rec_base, sizeof g_rec_base, "%s", st->rec_base);
	snprintf(st->replay_of, sizeof st->replay_of, "%s", atomic_load(&g_replay) ? g_replay_of : "");
	pthread_mutex_unlock(&g_rec_mx);
	if (!++g_rec_serial) g_rec_serial = 1;
	atomic_store(&g_rec_id, g_rec_serial);
	port_logf(DIATOM_LOG_INFO, "arcs: recording to %s/%s.*.csv", PERF_DIR, name);
	return true;
}

/* The turns since the last write, and the reading */
static void perf_record(perf_sampler *st, const perf_sample *s, double sampler_ms)
{
	uint32_t head = atomic_load_explicit(&g_perf_head, memory_order_acquire), k;

	if (head - st->rec_head > PERF_RING - 2) st->rec_head = head - (PERF_RING - 2);
	for (k = st->rec_head; k < head; k++) {
		const diatom_perf_turn *t = &g_perf_ring[k % PERF_RING];
		const diatom_perf_turn *u = k + 1 < head ? &g_perf_ring[(k + 1) % PERF_RING] : NULL;

		if (!u) break;   /* its time runs to the next turn's start */
		if (!st->rec_t0) st->rec_t0 = t->start_us;
		fprintf(st->frames, "%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%.1f\n",
		        (double)(t->start_us - st->rec_t0) / 1000.0,
		        (double)(u->start_us - t->start_us) / 1000.0,
		        t->core_us / 1000.0, t->work_us / 1000.0,
		        t->frames, t->periods, t->mode, t->audio_us / 1000.0);
		st->rec_head = k + 1;
	}
	if (!st->rec_t0) return;
	/* The summary's sums, from readings with a frame rate (a pause has none) */
	if (s->fps > 0 && s->target_fps > 0) {
		st->sum_n++;
		st->sum_fps += s->fps;
		st->sum_target += s->target_fps;
		if (s->mode != 0 || s->fps >= s->target_fps * 0.97) st->sum_full++;
		if (s->late > 0) st->sum_late += (unsigned)s->late;
		if (s->core_ms > 0) st->sum_core += s->core_ms;
		if (s->cpu_pct >= 0) st->sum_cpu += s->cpu_pct;
		if (s->frame_max_ms > st->max_frame) st->max_frame = s->frame_max_ms;
	}
	if (s->cpu_c > st->max_cpu_c) st->max_cpu_c = s->cpu_c;
	if (s->gpu_c > st->max_gpu_c) st->max_gpu_c = s->gpu_c;
	if (s->cpu_top_mhz > st->cpu_top) st->cpu_top = s->cpu_top_mhz;
	/* Draw from the battery only: while charging, the reading is the charge */
	if (s->charging) st->charged = 1;
	else if (s->bat_mw >= 0) { st->sum_mw += s->bat_mw; st->sum_mw_n++; }
	if (s->bat_pct >= 0) { if (st->bat_first < 0) st->bat_first = s->bat_pct; st->bat_last = s->bat_pct; }
	st->rec_secs = (double)(st->t_us - st->rec_t0) / 1e6;
	fprintf(st->sys, "%.1f,%.2f,%.3f,%.2f,%.2f,%.2f,%.2f,%d,%d,%d,%d,%d,%d,%d,%d,%d,"
	                 "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.3f,%.3f\n",
	        (double)(st->t_us - st->rec_t0) / 1000.0, s->fps, s->target_fps,
	        s->frame_ms, s->frame_max_ms, s->core_ms, s->draw_ms, s->late,
	        s->cpu_pct, s->cpu_core_pct[0], s->cpu_core_pct[1], s->cpu_core_pct[2],
	        s->cpu_core_pct[3], s->cpu_mhz, s->cpu_max_mhz, s->cpu_c,
	        s->gpu_pct, s->gpu_mhz, s->gpu_c, s->mem_free_mb, s->mem_diatom_mb,
	        s->mem_gpu_mb, s->bat_pct, s->bat_ma, s->bat_mw, s->charging ? 1 : 0,
	        s->snd_ms, s->snd_dropped, s->osd_ms, sampler_ms);
	fflush(st->frames);
	fflush(st->sys);
}

/* Four times a second: the settings; twice a second while anything is on, a
 * reading, the panel drawn from it and handed to the presenting thread, and
 * the recording. Runs at a lower priority than the game. */
static void *perf_thread(void *arg)
{
	perf_sampler st;
	uint64_t next = 0;
	int level_was = -1;

	memset(&st, 0, sizeof st);
	perf_find(&st);
	if (!perf_font_load(PERF_FONT, PERF_FONT_PX))
		port_logf(DIATOM_LOG_INFO, "arcs: no %s; the overlay in its 5x7 font", PERF_FONT);
	setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
	while (!atomic_load(&g_perf_stop)) {
		struct timespec ts = { 0, 250000000 };
		char label[160];
		int level;
		bool record;
		uint64_t now;

		perf_settings(&level, &record, label, sizeof label);
		if (atomic_load(&g_replay)) {
			size_t n = strlen(label);

			record = true;
			snprintf(label + n, sizeof label - n, " (replay)");
		}
		atomic_store(&g_perf_level, level);
		perf_profiling(&st, level == PERF_FULL || record);
		/* A game's end or a new game ends a recording, and the counters
		 * that game's end set back start over */
		if (atomic_exchange(&g_perf_session_end, false)) {
			perf_record_close(&st);
			if (atomic_exchange(&g_replay_over, false)) atomic_store(&g_replay, false);
			st.primed = false;
			st.ended_at = atomic_load(&g_perf_head);
		}
		if (!record || strcmp(label, st.label)) perf_record_close(&st);
		snprintf(st.label, sizeof st.label, "%s", label);

		if (level == PERF_OFF && !record) {
			st.primed = false;
			level_was = level;
			nanosleep(&ts, NULL);
			continue;
		}
		now = diatom_port_now_us();
		if (level != level_was || now >= next) {
			perf_sample s;
			uint64_t t0 = now;
			double spent;

			perf_take(&st, &s);
			/* Opened once a game is running: a turn in the last second,
			 * since the last game ended */
			if (record && !st.frames && st.head > st.ended_at &&
			    now - g_perf_ring[(st.head - 1) % PERF_RING].start_us < 1000000)
				perf_record_open(&st, label);
			s.recording = st.frames != NULL;
			if (level != PERF_OFF) {
				perf_render(&st.canvas, level, &s);
				pthread_mutex_lock(&g_perf_mx);
				if (perf_canvas_size(&g_perf_panel, st.canvas.w, st.canvas.h)) {
					memcpy(g_perf_panel.px, st.canvas.px, (size_t)st.canvas.w * st.canvas.h * 4);
					g_perf_panel_level = level;
					g_perf_panel_layout = perf_layout_of(level);
					g_perf_panel_new = true;
				}
				pthread_mutex_unlock(&g_perf_mx);
			}
			spent = (double)(diatom_port_now_us() - t0) / 1000.0;
			if (st.frames) perf_record(&st, &s, spent);
			next = now + 500000;
			level_was = level;
		}
		nanosleep(&ts, NULL);
	}
	perf_record_close(&st);
	perf_profiling(&st, false);
	free(st.canvas.px);
	return arg;
}

static void perf_start(void)
{
	if (pthread_create(&g_perf_thread, NULL, perf_thread, NULL) == 0) {
		pthread_setname_np(g_perf_thread, "perf");
		g_perf_thread_on = true;
	} else {
		diatom_port_log(DIATOM_LOG_WARN, "arcs: no performance sampling thread");
	}
}

static void perf_stop(void)
{
	if (!g_perf_thread_on) return;
	atomic_store(&g_perf_stop, true);
	pthread_join(g_perf_thread, NULL);
	g_perf_thread_on = false;
}

unsigned diatom_port_recording(char *base, size_t cap)
{
	unsigned id = atomic_load(&g_rec_id);

	if (id && cap) {
		pthread_mutex_lock(&g_rec_mx);
		snprintf(base, cap, "%s", g_rec_base);
		pthread_mutex_unlock(&g_rec_mx);
		id = atomic_load(&g_rec_id);
	}
	return id;
}

void diatom_port_replay(const char *of)
{
	if (!of) {
		atomic_store(&g_replay_over, true);
		return;
	}
	pthread_mutex_lock(&g_rec_mx);
	snprintf(g_replay_of, sizeof g_replay_of, "%s", of);
	pthread_mutex_unlock(&g_rec_mx);
	atomic_store(&g_replay_frames, 0);
	atomic_store(&g_replay_compared, 0);
	atomic_store(&g_replay_desync, -1);
	atomic_store(&g_replay_over, false);
	atomic_store(&g_replay, true);
}

void diatom_port_replay_result(long frames, long compared, long desync)
{
	atomic_store(&g_replay_frames, frames);
	atomic_store(&g_replay_compared, compared);
	atomic_store(&g_replay_desync, desync);
}

/* Each turn of the frame loop, from diatom: kept for the graph, the readings
 * and the recording */
void diatom_port_perf_turn(const diatom_perf_turn *t)
{
	uint32_t h = atomic_load_explicit(&g_perf_head, memory_order_relaxed);

	g_perf_ring[h % PERF_RING] = *t;
	atomic_store_explicit(&g_perf_head, h + 1, memory_order_release);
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
	/* Linear: a notice is drawn smaller than it was rendered */
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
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

/* Renders the retained front frame into an unturned offscreen surface for a
 * landscape capture */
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
	/* Without the performance overlay: a capture is a save's picture */
	draw_scene(&g_frames[front], false, false, 0, 0, 0, false, 0, 0, false);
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

/* HDMI hotplug during gameplay; TortOS owns the equivalent handling on
 * launcher screens. */

static bool kms_find(void);

static int hdmi_cable(void)
{
	static arcs_cable cable = ARCS_CABLE_INIT;

	return arcs_cable_step(&cable, arcs_hdmi_status(), (unsigned long)(diatom_port_now_us() / 1000));
}

static int g_cable_built = -2;      /* hdmi_cable() when the output was found */

/* The cable moved during play: set here, on the presenting thread,
 * and taken by the input's, which pauses the game when the launcher's
 * settings (Scaling, Shader, core options, each per output) are the other
 * screen's, for it to send this one's (TortOS's plat_output_paused) */
static atomic_int g_output_moved;

/* Whether the launcher's settings are for the screen in use: it notes the
 * screen in /tmp/arcs-settings-output as it sends them, read as the input
 * takes the move, after any resend made while the game was paused. */
static bool output_settings_stale(void)
{
	FILE *f = fopen(SETTINGS_OUTPUT_FILE, "r");
	int was = -1;

	if (f) {
		if (fscanf(f, "%d", &was) != 1) was = -1;
		fclose(f);
	}
	return was >= 0 && was != (g_on_hdmi ? 1 : 0);
}

static bool g_output_failing;

/* A failure is retried on the next look and logged once until it clears */
static void output_failed(const char *what)
{
	g_cable_built = -2;
	if (!g_output_failing)
		port_logf(DIATOM_LOG_ERROR, "arcs: %s after the cable moved; retrying", what);
	g_output_failing = true;
}

/* On an output change the EGL/GBM surfaces are recreated; the context,
 * shaders and textures stay. The host surface stays 640x480, the mode is set on
 * the next frame, and the panel's backlight returns when leaving HDMI. */
static void output_follow(void)
{
	static uint64_t last;
	uint64_t now = diatom_port_now_us();
	int cable;
	/* The launcher's menu chose another HDMI mode while the game was paused:
	 * checked before any frame goes up on the old surface. */
	bool moved = access(HDMI_MOVED_FILE, F_OK) == 0;

	if (moved) unlink(HDMI_MOVED_FILE);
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
		output_failed("no output");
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
		output_failed("no surface");
		return;
	}
	g_output_failing = false;
	glViewport(0, 0, g_panel_w, g_panel_h);
	target_set(g_panel_w, g_panel_h);
	g_crtc_lit = false;
	backlight_power(!g_on_hdmi);
	port_logf(DIATOM_LOG_INFO, "arcs: HDMI %s; now on the %s, %dx%d, crtc %u, in %llu us",
	          cable ? "connected" : "disconnected", g_on_hdmi ? "HDMI" : "panel",
	          g_panel_w, g_panel_h, g_crtc_id,
	          (unsigned long long)(diatom_port_now_us() - now));
	/* For the input to see whether the settings follow. Not for a
	 * mode chosen in the launcher's menu (moved): it sent them already */
	if (!moved) atomic_store(&g_output_moved, 1);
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
		int osd_kind, osd_level, osd_max, perf;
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
		perf = perf_prepare();
		draw_scene(&g_frames[frame], ov_live, osd_live, osd_kind, osd_level,
		           osd_max, lowbat, perf, disc_shown(t0), g_turned);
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

/* Whether something drawn over the game moves on its own: the disc while
 * busy, the performance overlay, a notice or the blinking battery dot.
 * Under g_mx. */
static bool overlay_moves(uint64_t now)
{
	if (atomic_load(&g_perf_level) > PERF_OFF) return true;
	if ((g_ov && now < g_ov_until) || now < g_osd_until) return true;
	if (g_lowbat && g_lowbat_blink) return true;
	if (atomic_load(&g_disc_lit) || now - atomic_load(&g_disc_out_us) <= DISC_HOLD_US)
		return true;
	return now - atomic_load(&g_disc_side_us) < DISC_SIDE_US;
}

/* A dupe frame while an overlay moves: the shown frame drawn again, at most
 * this often, so the overlay goes on over a still picture */
#define REDRAW_US 33000

static void redraw_front(void)
{
	static uint64_t last;
	uint64_t now = diatom_port_now_us();

	if (now - last < REDRAW_US) return;
	pthread_mutex_lock(&g_mx);
	if (g_front >= 0 && g_pending < 0 && g_inflight < 0 && overlay_moves(now)) {
		g_pending = g_front;
		last = now;
		pthread_cond_signal(&g_cv);
	}
	pthread_mutex_unlock(&g_mx);
}

/* ==================== the port interface ==================================== */

void diatom_port_present(const void *src, int w, int h, size_t pitch,
                         diatom_pixfmt fmt, diatom_rect dst, diatom_filter filter)
{
	mailbox_frame *f;
	size_t need;
	int i;

	/* Dupe frame: the panel already shows it, and only a moving overlay
	 * needs it drawn again */
	if (!g_thread_running) return;
	if (!src) { redraw_front(); return; }
	if (w <= 0 || h <= 0) return;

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
	uint64_t shown = atomic_exchange(&g_stat_shown, 0);
	uint64_t replaced = atomic_exchange(&g_stat_replaced, 0);
	uint64_t repeats = atomic_exchange(&g_stat_repeats, 0);
	uint64_t gaps = atomic_exchange(&g_stat_gaps, 0);
	uint64_t draw_us = atomic_exchange(&g_stat_draw_us, 0);
	uint64_t draws = atomic_exchange(&g_stat_draws, 0);
	uint64_t draw_max = atomic_exchange(&g_stat_draw_max_us, 0);

	atomic_store(&g_stat_have_seq, false);
	atomic_store(&g_perf_session_end, true);   /* a recording ends with its game */
	{
		unsigned reads = atomic_exchange(&g_disc_reads, 0);

		if (reads) printf("diatom: disc light on %u times\n", reads);
	}
	printf("diatom: screen %llu frames shown, %llu replaced before showing, %llu refreshes "
	       "repeated, %llu long gaps; draw avg %.2f ms max %.2f ms\n",
	       (unsigned long long)shown, (unsigned long long)replaced,
	       (unsigned long long)repeats, (unsigned long long)gaps,
	       draws ? (double)draw_us / (double)draws / 1000.0 : 0.0, (double)draw_max / 1000.0);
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
	/* KEEP retains the displayed framebuffer and its backing buffer until
	 * the launcher replaces it; removing active scanout would blank the
	 * panel. */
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
	/* USB stream startup is retried once after 300 ms; some DACs
	 * reject the first attempt even after enumeration settles. */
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

/* Audio opens at session start. A failure isn't fatal: samples are dropped,
 * zero capacity turns rate control off, and the next start retries. */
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

/* Held buttons are resynced at entry and after SYN_DROPPED, so already-held
 * keys do not become new presses. */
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

/* Each volume key's role, volume or brightness, is latched at key-down until
 * release. Short taps are kept until read, and held state is checked against
 * the kernel; the host owns stepping and repeat. */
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

	/* Volume keys are host levels, never core buttons. MENU changes their
	 * role to brightness and marks the interaction as a chord. */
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

	/* External controllers start at the first game, so the
	 * startup pays no scan; their held bits stay apart from the built-in
	 * input's resync. */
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
		/* On a claimed controller's loss, synthesize a one-frame MENU
		 * tap and publish the player in PADS_LOST. */
		/* Not when MENU is held: letting go of it opens the menu already */
		if (pads_take_lost() && !menu_held) {
			/* A replay plays on without its pads, and has nobody to tell */
			if (atomic_load(&g_replay)) unlink(PADS_LOST);
			else                        tap = 2;
		}
		/* The screen moved (output_follow) and the launcher's
		 * settings are the other's: MENU too, noted first, so the launcher
		 * sends this screen's and resumes without its menu. A MENU held
		 * opens the menu as it lets go, which sends them too: no note */
		if (atomic_exchange(&g_output_moved, 0) && !menu_held &&
		    output_settings_stale()) {
			FILE *f = fopen(OUTPUT_MOVED_FILE, "w");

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
/* The external pads' bits, which skip the launcher's map (env.c) */
uint32_t diatom_port_input_state_ext(void) { return g_ext; }

/* Whether a pad has claimed the player (0 is player 1): rikugame_ports.c
 * leaves a waiting core's port empty until then */
bool diatom_port_player_claimed(int player)
{
	return player >= 0 && player < PADS_PLAYERS && g_pads.claim[player][0];
}

/* Players 2 to 4, the pads that claimed them (arcs_pads.h), as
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
	/* An external pad's held buttons count once pressed again,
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
		/* After handover, read and retain hardware volume before any
		 * key write so mute/output refresh uses the actual level. */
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

/* Host levels hear when an output switch restores another volume, so the
 * next step and launcher event use the refreshed value. */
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

	if (!diatom_cpufreq_hold_top(on, false) && !said) {
		said = true;
		diatom_port_log(DIATOM_LOG_WARN, "arcs: could not set the CPU's lowest clock");
	}
}

/* ---------- lifecycle ------------------------------------------------------- */

#define HDMI_MODE_FILE "/mnt/SDCARD/.userdata/arcs/hdmi-mode"

/* A mode's refresh rate in mHz */
static long long mode_mhz(const drmModeModeInfo *m)
{
	return arcs_mode_mhz(m->clock, m->htotal, m->vtotal);
}

/* The size requested in hdmi-mode, and the connector's modes fed to
 * arcs_hdmi_pick, shared with the launcher */
static int hdmi_pick(const drmModeModeInfo *m, int n)
{
	arcs_mode list[128];
	int want_w = 1280, want_h = 720, i;
	FILE *f = fopen(HDMI_MODE_FILE, "r");

	if (f) {
		int a, b;

		if (fscanf(f, "%dx%d", &a, &b) == 2 && a > 0 && b > 0) {
			want_w = a;
			want_h = b;
		}
		fclose(f);
	}
	if (n > 128) n = 128;
	for (i = 0; i < n; i++)
		list[i] = (arcs_mode){ m[i].hdisplay, m[i].vdisplay,
		                       arcs_mode_mhz(m[i].clock, m[i].htotal, m[i].vtotal),
		                       (m[i].flags & DRM_MODE_FLAG_INTERLACE) != 0,
		                       (m[i].type & DRM_MODE_TYPE_PREFERRED) != 0 };
	return arcs_hdmi_pick(list, n, want_w, want_h);
}

/* Finds HDMI, then DSI, then any connected output, during hotplug too */
static bool kms_find(void)
{
	drmModeRes *res = drmModeGetResources(g_drm_fd);
	drmModeConnector *conn = NULL;
	drmModeEncoder *enc = NULL;
	drmModeCrtc *lit;
	int i;

	g_crtc_id = 0;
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

	if (conn->encoder_id)
		enc = drmModeGetEncoder(g_drm_fd, conn->encoder_id);
	else if (conn->count_encoders > 0)
		enc = drmModeGetEncoder(g_drm_fd, conn->encoders[0]);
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
	/* The launcher's active HDMI timing, reused at the requested size, so
	 * no mode change shows. */
	if (g_on_hdmi && g_crtc_id && (lit = drmModeGetCrtc(g_drm_fd, g_crtc_id))) {
		if (lit->mode_valid && lit->mode.hdisplay == g_mode.hdisplay &&
		    lit->mode.vdisplay == g_mode.vdisplay && mode_mhz(&lit->mode) / 1000 ==
		    mode_mhz(&g_mode) / 1000)   /* And its rate, not 30 Hz */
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

/* The resident emulator's pid, where the launcher looks for it: launch.sh to
 * tell whether one runs, the launcher to end one a core has wedged. launch.sh
 * writes it for the one it starts; the launcher starts one too, after a
 * crash, and writes nothing, so the file named a process long gone. Resident
 * is a command line with --socket: a game run on its own has no place there. */
#define PID_FILE "/tmp/diatom.pid"

static void pid_tell(void)
{
	char cmd[1024], text[24];
	FILE *f = fopen("/proc/self/cmdline", "r");
	size_t n, i;
	bool resident = false;

	if (!f) return;
	n = fread(cmd, 1, sizeof cmd - 1, f);
	fclose(f);
	cmd[n] = '\0';
	for (i = 0; i < n; i += strlen(cmd + i) + 1)
		if (!strcmp(cmd + i, "--socket")) resident = true;
	if (!resident) return;
	snprintf(text, sizeof text, "%ld\n", (long)getpid());
	arcs_write_whole(PID_FILE, text);
}

bool diatom_port_init(diatom_port_caps *out)
{
	g_input_debug   = getenv("DIATOM_INPUT_DEBUG") != NULL;
	g_present_debug = getenv("DIATOM_PRESENT_DEBUG") != NULL;
	pid_tell();

	g_drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
	if (g_drm_fd < 0) { perror("open /dev/dri/card0"); return false; }
	/* DRM master, taken by the device open, is dropped until presentation
	 * begins. */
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
	pthread_setname_np(g_thread, "present");
	perf_start();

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

	perf_stop();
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
	char line[160];

	snprintf(line, sizeof line, "%s %s\n", name, version);
	arcs_write_whole(CORE_FILE, line);
}

/* Captures the composed paused output for TortOS, shader and bezel included.
 * The old capture goes first, so a failure cannot show stale content. */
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
