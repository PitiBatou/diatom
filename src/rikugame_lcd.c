/* See rikugame_lcd.h. */
#include "rikugame_lcd.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RG_PALETTE_KEY "rikugame_palette"
#define RG_COLOR_KEY   "rikugame_color_correction"
#define RG_BLEND_KEY   "rikugame_blend"

/* Super-Bit-Shader's palettes, from its shaders at commit 29bdee3a: the Game
   Boy's "SBS - Game Boy (4-bit)" and the Neo Geo Pocket's "SBS - Neo Geo
   Pocket (8-bit)" */
/* Gambatte's shades: a luma at or above a threshold takes its colour, the
   lightest first; below the last, the last colour */
static const float GB_THRESH[3] = { 0.9f, 0.63f, 0.06f };
static const float GB_PALETTES[][4][3] = {
	{ /* frost */
		{ 0.922f, 0.737f, 0.608f },   /* white */
		{ 0.0f, 0.839f, 0.831f },   /* first */
		{ 0.514f, 0.58f, 0.875f },   /* second */
		{ 0.129f, 0.157f, 0.212f },   /* black */
	},
	{ /* jade */
		{ 0.894f, 0.859f, 0.812f },   /* white */
		{ 0.863f, 0.71f, 0.157f },   /* first */
		{ 0.204f, 0.545f, 0.643f },   /* second */
		{ 0.498f, 0.278f, 0.263f },   /* black */
	},
	{ /* sunset */
		{ 0.894f, 0.816f, 0.71f },   /* white */
		{ 0.922f, 0.596f, 0.224f },   /* first */
		{ 0.957f, 0.278f, 0.439f },   /* second */
		{ 0.0f, 0.325f, 0.498f },   /* black */
	},
	{ /* avocado */
		{ 0.894f, 0.863f, 0.635f },   /* white */
		{ 0.51f, 0.757f, 0.122f },   /* first */
		{ 0.0f, 0.412f, 0.533f },   /* second */
		{ 0.078f, 0.169f, 0.133f },   /* black */
	},
};
/* Beetle NeoPop's shades: a luma at or above a threshold takes its colour, the
   lightest first; below the last, the last colour */
static const float NGP_THRESH[7] = { 0.9f, 0.8f, 0.7f, 0.5f, 0.35f, 0.25f, 0.1f };
static const float NGP_PALETTES[][8][3] = {
	{ /* frost */
		{ 0.902f, 0.902f, 0.902f },   /* white */
		{ 0.69f, 0.714f, 0.667f },   /* first */
		{ 0.2f, 0.722f, 0.808f },   /* second */
		{ 0.592f, 0.569f, 0.843f },   /* third */
		{ 0.427f, 0.427f, 0.427f },   /* fourth */
		{ 0.282f, 0.31f, 0.439f },   /* fifth */
		{ 0.184f, 0.184f, 0.184f },   /* sixth */
		{ 0.0f, 0.0f, 0.0f },   /* black */
	},
	{ /* jade */
		{ 0.902f, 0.902f, 0.902f },   /* white */
		{ 0.69f, 0.714f, 0.667f },   /* first */
		{ 0.616f, 0.663f, 0.196f },   /* second */
		{ 0.235f, 0.655f, 0.737f },   /* third */
		{ 0.58f, 0.392f, 0.376f },   /* fourth */
		{ 0.259f, 0.29f, 0.392f },   /* fifth */
		{ 0.184f, 0.184f, 0.184f },   /* sixth */
		{ 0.0f, 0.0f, 0.0f },   /* black */
	},
	{ /* sunset */
		{ 0.902f, 0.902f, 0.902f },   /* white */
		{ 0.69f, 0.714f, 0.667f },   /* first */
		{ 0.804f, 0.612f, 0.212f },   /* second */
		{ 0.941f, 0.42f, 0.435f },   /* third */
		{ 0.42f, 0.424f, 0.651f },   /* fourth */
		{ 0.318f, 0.282f, 0.345f },   /* fifth */
		{ 0.184f, 0.184f, 0.184f },   /* sixth */
		{ 0.0f, 0.0f, 0.0f },   /* black */
	},
};
/* Gambatte's palettes (gambatte-libretro 77f2567, libgambatte/libretro/gbcpalettes.h, GPL-2.0):
 * GB - DMG, Pocket and Light; TWB64 168 - Swampy Ogre Green and TWB64 201 - DMG-GOLD by
 * TheWolfBunny64 (deviantart.com/thewolfbunny64, Game Boy palettes); PixelShift 03 - BGB 0.3
 * Emulator by PixelShift (gambatte-libretro issue 219). Lightest shade first. */
static const uint32_t GB_PACKS[][4] = {
	{ 0x578200, 0x317400, 0x005121, 0x00420C },
	{ 0xA7B19A, 0x86927C, 0x535F49, 0x2A3325 },
	{ 0x01CBDF, 0x01B6D5, 0x269BAD, 0x00778D },
	{ 0xC1D62E, 0x9AAB24, 0x606B17, 0x39400D },
	{ 0xA1B560, 0x80904C, 0x505A30, 0x30361C },
	{ 0xE8FCCC, 0xACD490, 0x548C70, 0x142C38 },
};
/* Between the Game Boy's shades as the cores draw them, colorization off: Gambatte's 248, 160, 80
 * and 0, armGBA's 255, 165, 82 and 0 */
static const float GB_MID[3] = { 0.82f, 0.48f, 0.16f };

/* rikugame_palette's values: the first four are Super-Bit-Shader's, the rest Gambatte's */
static const char *const PALETTE_NAMES[] = { "frost", "jade", "sunset", "avocado",
                                             "dmg", "pocket", "light", "ogre", "gold", "bgb" };
#define N_PALETTES (int)(sizeof PALETTE_NAMES / sizeof PALETTE_NAMES[0])
#define N_SBS 4

/* Pokefan531's colour mangler (hunterk's), public domain, as SBS ships it:
 * the colour raised to a gamma, scaled by lum, through the matrix, then to
 * the display's gamma. out.r = r R + gr G + br B, out.g = rg R + g G + bg B,
 * out.b = rb R + gb G + b B: GLSL's mat4 is filled column by column. */
typedef struct {
	float gamma;      /* the input's exponent, with SBS's lighten or darken */
	float lum;
	float display;
	float m[3][3];    /* [out][in] */
} colour_pass;

/* gba-color's matrix, and SBS's gbc-color's (the same numbers) */
#define GBA_M { { 0.82f, 0.24f, -0.06f }, { 0.125f, 0.665f, 0.21f }, { 0.195f, 0.075f, 0.73f } }
/* vba-color's */
#define VBA_M { { 0.73f, 0.27f, 0.0f }, { 0.085f, 0.675f, 0.24f }, { 0.085f, 0.24f, 0.675f } }

/* Neo Geo Pocket Color: gbc-color, lighten_screen 0.7 (2.2 - 0.7), then
   vba-color, darken_screen 0.8 (1.45 + 0.8 * 1.7) */
static const colour_pass NGPC_PASSES[] = {
	{ 1.5f, 0.94f, 2.2f, GBA_M },
	{ 2.81f, 1.0f, 1.45f, VBA_M },
};
/* Game Gear: gba-color, darken_screen 0.5 (2.2 + 0.5). The Game Boy Advance takes the same: its
   upstream default, 1.0, is for an unlit screen */
static const colour_pass GG_PASSES[] = {
	{ 2.7f, 0.94f, 2.2f, GBA_M },
};
/* Game Boy Color: gbc-color, lighten_screen 0.5 (2.2 - 0.5), Super-Bit-Shader's preset */
static const colour_pass GBC_PASSES[] = {
	{ 1.7f, 0.94f, 2.2f, GBA_M },
};

enum family { NONE, GB, NGP, GG };
/* The screen whose colours rikugame_color_correction gives; CC_CORE is "on": the core's own */
enum correction { CC_OFF, CC_CORE, CC_GBC, CC_GBA, CC_NGPC, CC_GG };

static enum family g_family = NONE;
static int         g_palette = -1;     /* PALETTE_NAMES index, -1 off */
static enum correction g_color;
/* How pictures are blended; the pictures shown last, before blending, newest
 * at g_newest, each g_prev_w x g_prev_h; and Fast's running mix, each channel
 * in 8.8 */
enum blend_mode { BLEND_OFF, BLEND_SIMPLE, BLEND_SMART, BLEND_GHOST, BLEND_GHOST_FAST };
static enum blend_mode g_blend;
static uint16_t   *g_prev[4], *g_acc;
static int         g_newest;
static size_t      g_prev_cap;         /* pixels each of them holds */
static unsigned    g_prev_w, g_prev_h;
static uint16_t   *g_pal_lut;          /* 65,536 entries, made for g_family and g_palette */
static uint16_t   *g_cc_lut;           /* 65,536 entries, made for g_family */
static bool        g_pal_ready, g_cc_ready;

static uint16_t pack(const float c[3])
{
	float r = c[0] < 0.0f ? 0.0f : c[0] > 1.0f ? 1.0f : c[0];
	float g = c[1] < 0.0f ? 0.0f : c[1] > 1.0f ? 1.0f : c[1];
	float b = c[2] < 0.0f ? 0.0f : c[2] > 1.0f ? 1.0f : c[2];

	return (uint16_t)(((unsigned)lrintf(r * 31.0f) << 11) | ((unsigned)lrintf(g * 63.0f) << 5) |
	                  (unsigned)lrintf(b * 31.0f));
}

static void unpack(uint16_t c, float out[3])
{
	out[0] = (float)(c >> 11) / 31.0f;
	out[1] = (float)((c >> 5) & 63) / 63.0f;
	out[2] = (float)(c & 31) / 31.0f;
}

/* The shaders' luma: Rec. 709's weights on the colour as sampled */
static float luma(const float c[3])
{
	return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

static bool make_palette(void)
{
	const float *thresh, (*cols)[3];
	float packed[4][3];
	int n, i, k;

	if (g_palette < 0 || (g_family != GB && g_family != NGP)) return false;
	if (g_family == NGP && g_palette >= (int)(sizeof NGP_PALETTES / sizeof NGP_PALETTES[0]))
		return false;   /* Avocado and Gambatte's are the Game Boy's alone */
	if (g_family == GB && g_palette >= N_SBS) {
		/* As Gambatte shows them: each channel to 5 bits its way (TO5BIT) */
		for (i = 0; i < 4; i++) {
			const uint32_t rgb = GB_PACKS[g_palette - N_SBS][i];

			for (k = 0; k < 3; k++)
				packed[i][k] = (float)(((rgb >> (16 - 8 * k) & 0xFF) * 0x1F * 2 + 0xFF) / (0xFF * 2)) / 31.0f;
		}
		thresh = GB_MID; cols = packed; n = 4;
	}
	else if (g_family == GB) { thresh = GB_THRESH; cols = GB_PALETTES[g_palette]; n = 4; }
	else                { thresh = NGP_THRESH; cols = NGP_PALETTES[g_palette]; n = 8; }
	if (!g_pal_lut && !(g_pal_lut = malloc(65536 * sizeof *g_pal_lut))) return false;
	for (i = 0; i < 65536; i++) {
		float c[3];
		float y;

		unpack((uint16_t)i, c);
		y = luma(c);
		for (k = 0; k < n - 1 && y < thresh[k]; k++)
			;
		g_pal_lut[i] = pack(cols[k]);
	}
	return g_pal_ready = true;
}

/* One shader pass on one colour. Below 0 a matrix row gives 0 (GLSL's pow is
   undefined there), and the pass's output is kept in 8 bits, as RetroArch's
   framebuffer between passes keeps it. */
static void run_pass(const colour_pass *p, float c[3])
{
	float s[3], o[3];
	int i;

	for (i = 0; i < 3; i++) {
		s[i] = powf(c[i], p->gamma) * p->lum;
		if (s[i] > 1.0f) s[i] = 1.0f;
	}
	for (i = 0; i < 3; i++) {
		o[i] = p->m[i][0] * s[0] + p->m[i][1] * s[1] + p->m[i][2] * s[2];
		o[i] = o[i] <= 0.0f ? 0.0f : o[i] >= 1.0f ? 1.0f : powf(o[i], 1.0f / p->display);
		c[i] = (float)lrintf(o[i] * 255.0f) / 255.0f;
	}
}

static bool make_correction(void)
{
	const colour_pass *passes;
	int n, i, k;

	enum correction cc = g_color;

	if (cc == CC_CORE) cc = g_family == NGP ? CC_NGPC : g_family == GG ? CC_GG : CC_OFF;
	n = 1;
	switch (cc) {
	case CC_NGPC: passes = NGPC_PASSES; n = (int)(sizeof NGPC_PASSES / sizeof NGPC_PASSES[0]); break;
	case CC_GG:
	case CC_GBA:  passes = GG_PASSES; break;
	case CC_GBC:  passes = GBC_PASSES; break;
	default:      return false;
	}
	if (!g_cc_lut && !(g_cc_lut = malloc(65536 * sizeof *g_cc_lut))) return false;
	for (i = 0; i < 65536; i++) {
		float c[3];

		unpack((uint16_t)i, c);
		for (k = 0; k < n; k++) run_pass(&passes[k], c);
		g_cc_lut[i] = pack(c);
	}
	return g_cc_ready = true;
}

/* The tables are made now, while the game is paused or not yet running: the
   correction's take a few hundred thousand powf, too many for a frame */
static void make_tables(void)
{
	g_pal_ready = g_cc_ready = false;
	make_palette();
	make_correction();
}

bool rg_lcd_option(const char *key, const char *value)
{
	int i;

	if (!key) return false;
	if (!strcmp(key, RG_PALETTE_KEY)) {
		g_palette = -1;
		for (i = 0; value && i < N_PALETTES; i++)
			if (!strcmp(value, PALETTE_NAMES[i])) g_palette = i;
	} else if (!strcmp(key, RG_COLOR_KEY)) {
		static const struct { const char *name; enum correction cc; } SCREENS[] = {
			{ "on", CC_CORE }, { "gbc", CC_GBC }, { "gba", CC_GBA }, { "ngpc", CC_NGPC }, { "gg", CC_GG },
		};

		g_color = CC_OFF;
		for (i = 0; value && i < (int)(sizeof SCREENS / sizeof SCREENS[0]); i++)
			if (!strcmp(value, SCREENS[i].name)) g_color = SCREENS[i].cc;
	} else if (!strcmp(key, RG_BLEND_KEY)) {
		static const struct { const char *name; enum blend_mode mode; } MODES[] = {
			{ "simple", BLEND_SIMPLE }, { "smart", BLEND_SMART },
			{ "ghost", BLEND_GHOST }, { "ghost_fast", BLEND_GHOST_FAST },
		};

		g_blend = BLEND_OFF;
		for (i = 0; value && i < (int)(sizeof MODES / sizeof MODES[0]); i++)
			if (!strcmp(value, MODES[i].name)) g_blend = MODES[i].mode;
		g_prev_w = 0;   /* the next picture starts afresh */
		return true;
	} else {
		return false;
	}
	make_tables();
	return true;
}

void rg_lcd_core(const char *name)
{
	g_family = !name ? NONE
	         : !strcmp(name, "Gambatte") || !strcmp(name, "armGBA") ? GB
	         : !strcmp(name, "Beetle NeoPop") ? NGP
	         : !strcmp(name, "Genesis Plus GX") ? GG
	         : NONE;
	/* And at load, for an option sent before the core was known */
	make_tables();
}

void rg_lcd_stop(void)
{
	g_palette = -1;
	g_color = CC_OFF;
	g_blend = BLEND_OFF;
	g_prev_w = 0;
	g_family = NONE;
	g_pal_ready = g_cc_ready = false;
}

uint16_t rg_lcd_lookup(uint16_t c, bool grey)
{
	if (grey && g_pal_ready) return g_pal_lut[c];
	if (g_cc_ready) return g_cc_lut[c];
	return c;
}

/* Non-zero for a colour that is not grey: red and blue equal, and green's
   top five bits theirs (an 8-bit grey in RGB565) */
static inline unsigned not_grey(unsigned p)
{
	unsigned r = p >> 11, g = (p >> 6) & 31, b = p & 31;

	return (r ^ b) | (g ^ r);
}

/* The frame's colours into out, w pixels a row: the palette's when every pixel is grey, else the
 * correction's, else the frame as it is. False when neither table changes it. */
static bool colour(uint16_t *out, const uint8_t *in, size_t pitch, unsigned w, unsigned h)
{
	const uint16_t *lut = g_cc_ready ? g_cc_lut : NULL;
	unsigned x, y;

	if (g_pal_ready) {
		unsigned acc = 0;

		for (y = 0; y < h; y++) {
			const uint16_t *row = (const uint16_t *)(in + y * pitch);
			uint16_t *o = out + (size_t)y * w;

			for (x = 0; x < w; x++) {
				acc |= not_grey(row[x]);
				o[x] = g_pal_lut[row[x]];
			}
		}
		if (!acc) return true;
		/* A colour frame: a colour game, or a colour screen of one */
	}
	for (y = 0; y < h; y++) {
		const uint16_t *row = (const uint16_t *)(in + y * pitch);
		uint16_t *o = out + (size_t)y * w;

		if (lut) for (x = 0; x < w; x++) o[x] = lut[row[x]];
		else memcpy(o, row, w * 2);
	}
	return lut != NULL;
}

/* Half of each of two pixels, rounded up (blargg's packed mix) */
static uint16_t half(unsigned a, unsigned b)
{
	return (uint16_t)((a + b + ((a ^ b) & 0x0821)) >> 1);
}

/* Room for the history at this size. A picture of another size, or the first,
 * starts it: every past picture is this one. */
static bool history(const uint16_t *now, unsigned w, unsigned h, bool *fresh)
{
	const size_t n = (size_t)w * h;
	size_t i;
	int k;

	*fresh = g_prev_w != w || g_prev_h != h;
	if (!*fresh) return true;
	g_prev_w = 0;
	if (n > g_prev_cap) {
		g_prev_cap = 0;
		for (k = 0; k < 4; k++) {
			free(g_prev[k]);
			if (!(g_prev[k] = malloc(n * 2))) return false;
		}
		free(g_acc);
		if (!(g_acc = malloc(n * 6))) return false;
		g_prev_cap = n;
	}
	for (k = 0; k < 4; k++) memcpy(g_prev[k], now, n * 2);
	for (i = 0; i < n; i++) {
		g_acc[i]         = (uint16_t)((now[i] >> 11) << 8);
		g_acc[n + i]     = (uint16_t)((now[i] >> 5 & 0x3F) << 8);
		g_acc[2 * n + i] = (uint16_t)((now[i] & 0x1F) << 8);
	}
	g_prev_w = w;
	g_prev_h = h;
	return true;
}

/* LCD Ghosting's weights in 16.16: this picture's, then one to four pictures
 * ago. Each is the cores' chain of mixes at 0.333, 0.333^2, ^3 and ^4,
 * multiplied out; they add up to 65536. */
static const uint32_t GHOST_W[5] = { 36970, 18457, 6913, 2390, 806 };

/* The picture blended with those before it, as mGBA's and Gambatte's libretro
 * ports blend (Interframe Blending), in RGB565's own depth:
 * - Simple: half this picture, half the last. A sprite drawn every other
 *   picture looks half there, steadily.
 * - Smart (mGBA's): Simple, only where a pixel alternates from one picture to
 *   the next. Motion isn't blurred.
 * - LCD Ghosting: the last four pictures fading, a slow LCD's response.
 * - LCD Ghosting (Fast): half this picture, half the mix shown before. */
static bool blend(uint16_t *out, unsigned w, unsigned h)
{
	const size_t n = (size_t)w * h;
	const uint16_t *p1, *p2, *p3, *p4;
	uint16_t *oldest;
	bool fresh;
	size_t i;

	if (!history(out, w, h, &fresh)) return false;
	if (fresh) return false;
	p1 = g_prev[g_newest];
	p2 = g_prev[(g_newest + 1) & 3];
	p3 = g_prev[(g_newest + 2) & 3];
	p4 = oldest = g_prev[(g_newest + 3) & 3];

	switch (g_blend) {
	case BLEND_SIMPLE:
		for (i = 0; i < n; i++) {
			const uint16_t c = out[i];

			out[i] = half(c, p1[i]);
			oldest[i] = c;
		}
		break;
	case BLEND_SMART:
		for (i = 0; i < n; i++) {
			const uint16_t c = out[i];
			const bool flickers = (c == p2[i] || p1[i] == p3[i]) &&
			                      c != p1[i] && c != p3[i] && p1[i] != p2[i];

			if (flickers) out[i] = half(c, p1[i]);
			oldest[i] = c;
		}
		break;
	case BLEND_GHOST:
		for (i = 0; i < n; i++) {
			const uint32_t c = out[i], a = p1[i], b = p2[i], d = p3[i], e = p4[i];
#define GHOST(sh, m) ((((c >> (sh) & (m)) * GHOST_W[0] + (a >> (sh) & (m)) * GHOST_W[1] + \
                        (b >> (sh) & (m)) * GHOST_W[2] + (d >> (sh) & (m)) * GHOST_W[3] + \
                        (e >> (sh) & (m)) * GHOST_W[4] + 32768) >> 16) << (sh))
			out[i] = (uint16_t)(GHOST(11, 0x1F) | GHOST(5, 0x3F) | GHOST(0, 0x1F));
#undef GHOST
			oldest[i] = (uint16_t)c;
		}
		break;
	default:   /* BLEND_GHOST_FAST */
		for (i = 0; i < n; i++) {
			const uint32_t c = out[i];
			const uint32_t cr = ((c >> 11) << 8) + g_acc[i];
			const uint32_t cg = ((c >> 5 & 0x3F) << 8) + g_acc[n + i];
			const uint32_t cb = ((c & 0x1F) << 8) + g_acc[2 * n + i];

			g_acc[i] = (uint16_t)((cr + 1) >> 1);
			g_acc[n + i] = (uint16_t)((cg + 1) >> 1);
			g_acc[2 * n + i] = (uint16_t)((cb + 1) >> 1);
			out[i] = (uint16_t)((((cr >> 1) + 128) >> 8) << 11 | (((cg >> 1) + 128) >> 8) << 5 |
			                    (((cb >> 1) + 128) >> 8));
			oldest[i] = (uint16_t)c;
		}
		break;
	}
	g_newest = (g_newest + 3) & 3;
	return true;
}

static bool grow(void **buf, size_t *cap, size_t need)
{
	void *p;

	if (need <= *cap) return true;
	if (!(p = realloc(*buf, need))) return false;
	*buf = p;
	*cap = need;
	return true;
}

/* An XRGB8888 frame goes through RGB565 and back: armGBA hands over the Game
 * Boy's and the Color's that way, and their 15-bit colours lose nothing */
static void *g_low, *g_done;
static size_t g_low_cap, g_done_cap;

static bool frame32(void **frame, size_t *cap, const uint8_t *in, unsigned w, unsigned h, size_t *pitch)
{
	const size_t n = (size_t)w * h;
	const uint16_t *from;
	uint16_t *low;
	uint32_t *out;
	bool changed;
	unsigned x, y;
	size_t i;

	if (!grow(&g_low, &g_low_cap, n * 2) || !grow(&g_done, &g_done_cap, n * 2)) return false;
	low = g_low;
	for (y = 0; y < h; y++) {
		const uint32_t *row = (const uint32_t *)(in + y * *pitch);

		for (x = 0; x < w; x++)
			*low++ = (uint16_t)((row[x] >> 8 & 0xF800) | (row[x] >> 5 & 0x07E0) | (row[x] >> 3 & 0x001F));
	}
	changed = colour(g_done, g_low, (size_t)w * 2, w, h);
	if (g_blend) changed |= blend(g_done, w, h);
	if (!changed || !grow(frame, cap, n * 4)) return false;
	from = g_done;
	out = *frame;
	for (i = 0; i < n; i++) {
		const uint32_t r = from[i] >> 11, g = from[i] >> 5 & 0x3F, b = from[i] & 0x1F;

		out[i] = (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
	}
	*pitch = (size_t)w * 4;
	return true;
}

bool rg_lcd_frame(void **frame, size_t *cap, const void *data, unsigned w, unsigned h,
                  size_t *pitch, bool rgb565)
{
	bool changed;

	if ((!g_pal_ready && !g_cc_ready && !g_blend) || !w || !h) return false;
	if (!rgb565) return frame32(frame, cap, data, w, h, pitch);
	if (!grow(frame, cap, (size_t)w * h * 2)) return false;
	changed = colour(*frame, data, *pitch, w, h);
	if (g_blend) changed |= blend(*frame, w, h);
	if (changed) *pitch = (size_t)w * 2;
	return changed;
}
