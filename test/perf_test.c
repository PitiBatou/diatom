/* The performance overlay's pictures and parsers (port/arcs_perf.h). Offline:
 * each level is drawn from made-up samples over a 640x480 stand-in for a
 * game and written to build/<port>/perf-<level>.ppm to look at. */
#include <stdio.h>
#include <string.h>

#include "../port/arcs_perf.h"

static int fails;

static void expect(const char *what, int ok)
{
	if (!ok) { printf("  FAIL %s\n", what); fails++; }
}

/* A 640x480 screen: a stand-in game, the panel blended over it top-left */
static void write_screen(const char *path, const perf_canvas *panel,
                         const perf_canvas *graph, const perf_layout *l)
{
	static uint8_t scr[480][640][3];
	FILE *f;
	int x, y;

	for (y = 0; y < 480; y++)
		for (x = 0; x < 640; x++) {
			scr[y][x][0] = (uint8_t)(60 + (x * 120) / 640);
			scr[y][x][1] = (uint8_t)(((x / 32 + y / 32) & 1) ? 150 : 110);
			scr[y][x][2] = (uint8_t)(200 - (y * 120) / 480);
		}
	for (y = 0; y < panel->h; y++)
		for (x = 0; x < panel->w; x++) {
			const uint8_t *p = panel->px + ((size_t)y * panel->w + x) * 4;
			int k, X = 8 + x, Y = 8 + y;

			if (graph && x >= l->gx && x < l->gx + l->gw && y >= l->gy && y < l->gy + l->gh)
				p = graph->px + ((size_t)(y - l->gy) * graph->w + (x - l->gx)) * 4;
			for (k = 0; k < 3; k++)
				scr[Y][X][k] = (uint8_t)((p[k] * p[3] + scr[Y][X][k] * (255 - p[3])) / 255);
		}
	if (!(f = fopen(path, "wb"))) { expect("the picture is written", 0); return; }
	fprintf(f, "P6 640 480 255\n");
	fwrite(scr, 1, sizeof scr, f);
	fclose(f);
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : ".";
	perf_sample s;
	perf_canvas panel = { 0 }, graph = { 0 };
	perf_point pts[400];
	char path[512];
	int i, level, face;

	/* Every printable character has a glyph, each row five wide */
	perf_font_init();
	for (i = 32; i < 127; i++) {
		char what[48];

		snprintf(what, sizeof what, "a glyph for '%c'", i);
		expect(what, perf_font_have[i]);
	}
	for (i = 0; i < (int)(sizeof perf_glyphs / sizeof perf_glyphs[0]); i++) {
		int r;

		for (r = 0; r < PERF_GLYPH_H; r++)
			if (strlen(perf_glyphs[i].rows[r]) != PERF_GLYPH_W) {
				char what[48];

				snprintf(what, sizeof what, "'%c' row %d is five wide", perf_glyphs[i].c, r);
				expect(what, 0);
			}
	}

	/* Busy samples, the widest values each field can take */
	memset(&s, 0, sizeof s);
	s.fps = 59.7; s.target_fps = 59.83; s.mode = 0;
	s.frame_ms = 16.7; s.frame_max_ms = 18.2; s.core_ms = 9.1; s.draw_ms = 3.2; s.late = 0;
	s.cpu_pct = 100; s.cpu_core_pct[0] = 92; s.cpu_core_pct[1] = 41; s.cpu_core_pct[2] = 12;
	s.cpu_core_pct[3] = 3; s.cpu_mhz = 1800; s.cpu_max_mhz = 1416; s.cpu_top_mhz = 1800;
	s.cpu_c = 100; s.gpu_pct = 100; s.gpu_mhz = 800; s.gpu_c = 100;
	s.mem_free_mb = 1000; s.bat_pct = 100; s.bat_mw = 12500; s.bat_min_left = 1439;
	s.snd_ms = 100; s.snd_dropped = 9999; s.osd_ms = 0.25; s.recording = true;

	for (i = 0; i < 400; i++) {
		pts[i].frame_ms = 16.7f + (float)((i * 7) % 5) * 0.3f;
		pts[i].core_ms  = 8.0f + (float)((i * 13) % 9);
		if (i % 97 == 50) pts[i].frame_ms = 33.4f;
	}

	/* The 5x7 font, then TortOS's face when it is given */
	for (face = 0; face < 2; face++) {
		if (face == 1) {
#ifdef PERF_TTF
			if (argc < 3 || !perf_font_load(argv[2], 15)) break;
			expect("digits in cells as wide as the widest",
			       perf_text_w("1111") == perf_text_w("0000"));
			/* Every capital's baseline on the line's: the bottom row with
			 * ink is the same for E, M and U */
			{
				perf_canvas t = { 0 };
				const char *caps = "EMU";
				int k, base[3];

				for (k = 0; k < 3; k++) {
					char one[2] = { caps[k], 0 };
					int yy, xx;

					perf_canvas_size(&t, 40, 40);
					memset(t.px, 0, 40 * 40 * 4);
					perf_text(&t, 4, 8, one, 0xFFFFFFFFu);
					base[k] = -1;
					for (yy = 0; yy < 40; yy++)
						for (xx = 0; xx < 40; xx++)
							if (t.px[(yy * 40 + xx) * 4 + 3] > 128) base[k] = yy;
				}
				expect("E, M and U stand on one baseline", base[0] == base[1] && base[1] == base[2]);
				free(t.px);
			}
#else
			break;
#endif
		}
		for (level = PERF_FPS; level <= PERF_FULL; level++) {
			perf_layout l = perf_layout_of(level);
			char what[64];

			perf_render(&panel, level, &s);
			expect("the panel is its layout's size", panel.w == l.w && panel.h == l.h);
			snprintf(what, sizeof what, "level %d fits the screen's left half", level);
			expect(what, l.w <= 320 && l.h <= 480 - 16);
			if (l.gw) {
				perf_canvas_size(&graph, l.gw, l.gh);
				perf_graph(&graph, pts, 400, 1000.0 / 59.83);
			}
			snprintf(path, sizeof path, "%s/perf-%s%d.ppm", dir, face ? "face-" : "", level);
			write_screen(path, &panel, l.gw ? &graph : NULL, &l);
		}
		/* Every full line at its widest stays inside the panel */
		{
			perf_layout l = perf_layout_of(PERF_FULL);

			for (i = 0; i < (int)(sizeof perf_widest / sizeof perf_widest[0]); i++)
				expect("a full line at its widest fits",
				       perf_value_x() + perf_text_w(perf_widest[i]) <= l.w - PERF_PAD);
		}
	}

	/* Fast forward says how fast; rewind says back */
	s.mode = 1; s.fps = 179.4;
	perf_render(&panel, PERF_GRAPH, &s);
	s.mode = 0;

	/* /proc/stat */
	{
		perf_cpu_times t;
		const char *stat =
			"cpu  207281 141219 88202 2804748 1604 19088 10971 0 0 0\n"
			"cpu0 54878 35446 23942 696322 278 7648 5536 0 0 0\n"
			"cpu1 54111 35352 27440 698753 398 3851 1776 0 0 0\n"
			"cpu2 48347 35597 19848 704500 385 3874 1906 0 0 0\n"
			"cpu3 49943 34822 16971 705171 541 3714 1751 0 0 0\n"
			"intr 1 2 3\n";

		expect("five cpu lines", perf_parse_stat(stat, &t) == 5);
		expect("busy is total less idle and iowait",
		       t.total[0] == 207281ull + 141219 + 88202 + 2804748 + 1604 + 19088 + 10971 &&
		       t.busy[0] == t.total[0] - 2804748 - 1604);
		expect("cpu3 read", t.total[4] > 0);
		expect("a percentage", perf_pct(0, 0, 50, 100) == 50);
		expect("no time: unknown", perf_pct(10, 100, 10, 100) == -1);
	}

	/* Panfrost's fdinfo, as the ARC-S gives it with profiling on */
	{
		perf_gpu_info g;
		const char *fd =
			"pos:\t0\nflags:\t0400002\nmnt_id:\t25\nino:\t150\n"
			"drm-driver:\tpanfrost\ndrm-client-id:\t26\n"
			"drm-engine-fragment:\t123456789 ns\ndrm-cycles-fragment:\t1\n"
			"drm-engine-vertex-tiler:\t2345 ns\n"
			"drm-maxfreq-fragment:\t800000000 Hz\n"
			"drm-total-memory:\t137824 KiB\ndrm-resident-memory:\t6368 KiB\n";
		const char *kms = "pos:\t0\ndrm-driver:\trockchip\ndrm-client-id:\t3\n";

		perf_parse_fdinfo(fd, &g);
		expect("panfrost's", g.panfrost);
		expect("fragment ns", g.frag_ns == 123456789ull);
		expect("vertex ns", g.vert_ns == 2345ull);
		expect("resident KiB", g.resident_kib == 6368);
		perf_parse_fdinfo(kms, &g);
		expect("the display's isn't", !g.panfrost);
	}

	free(panel.px);
	free(graph.px);
	if (fails) { printf("perf: %d failed\n", fails); return 1; }
	printf("ok: the performance overlay's pictures and parsers (%s/perf-*.ppm)\n", dir);
	return 0;
}
