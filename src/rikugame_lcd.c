/* See rikugame_lcd.h. */
#include "rikugame_lcd.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RG_PALETTE_KEY "rikugame_palette"
#define RG_COLOR_KEY   "rikugame_color_correction"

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
static const char *const PALETTE_NAMES[] = { "frost", "jade", "sunset", "avocado" };
#define N_PALETTES (int)(sizeof PALETTE_NAMES / sizeof PALETTE_NAMES[0])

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
/* Game Gear: gba-color, darken_screen 0.5 (2.2 + 0.5) */
static const colour_pass GG_PASSES[] = {
	{ 2.7f, 0.94f, 2.2f, GBA_M },
};

enum family { NONE, GB, NGP, GG };

static enum family g_family = NONE;
static int         g_palette = -1;     /* PALETTE_NAMES index, -1 off */
static bool        g_color;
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
	int n, i, k;

	if (g_palette < 0 || (g_family != GB && g_family != NGP)) return false;
	if (g_family == NGP && g_palette >= (int)(sizeof NGP_PALETTES / sizeof NGP_PALETTES[0]))
		return false;   /* Avocado is the Game Boy's alone */
	if (g_family == GB) { thresh = GB_THRESH; cols = GB_PALETTES[g_palette]; n = 4; }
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

	if (!g_color) return false;
	if (g_family == NGP)     { passes = NGPC_PASSES; n = (int)(sizeof NGPC_PASSES / sizeof NGPC_PASSES[0]); }
	else if (g_family == GG) { passes = GG_PASSES; n = (int)(sizeof GG_PASSES / sizeof GG_PASSES[0]); }
	else return false;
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
		g_color = value && !strcmp(value, "on");
	} else {
		return false;
	}
	make_tables();
	return true;
}

void rg_lcd_core(const char *name)
{
	g_family = !name ? NONE
	         : !strcmp(name, "Gambatte") ? GB
	         : !strcmp(name, "Beetle NeoPop") ? NGP
	         : !strcmp(name, "Genesis Plus GX") ? GG
	         : NONE;
	/* And at load, for an option sent before the core was known */
	make_tables();
}

void rg_lcd_stop(void)
{
	g_palette = -1;
	g_color = false;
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

bool rg_lcd_frame(void **frame, size_t *cap, const void *data, unsigned w, unsigned h,
                  size_t *pitch, bool rgb565)
{
	const uint8_t *in = data;
	uint16_t *out;
	size_t need = (size_t)w * h * 2;
	unsigned x, y;

	if ((!g_pal_ready && !g_cc_ready) || !rgb565 || !w || !h) return false;
	if (need > *cap) {
		void *p = realloc(*frame, need);

		if (!p) return false;
		*frame = p;
		*cap = need;
	}
	out = *frame;
	if (g_pal_ready) {
		unsigned acc = 0;

		for (y = 0; y < h; y++) {
			const uint16_t *row = (const uint16_t *)(in + y * *pitch);
			uint16_t *o = out + (size_t)y * w;

			for (x = 0; x < w; x++) {
				acc |= not_grey(row[x]);
				o[x] = g_pal_lut[row[x]];
			}
		}
		if (!acc) {
			*pitch = (size_t)w * 2;
			return true;
		}
		/* A colour frame: a colour game, or a colour screen of one */
	}
	if (!g_cc_ready) return false;
	for (y = 0; y < h; y++) {
		const uint16_t *row = (const uint16_t *)(in + y * *pitch);
		uint16_t *o = out + (size_t)y * w;

		for (x = 0; x < w; x++) o[x] = g_cc_lut[row[x]];
	}
	*pitch = (size_t)w * 2;
	return true;
}
