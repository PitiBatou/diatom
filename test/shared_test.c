/* RikuGame: checks what port/arcs_shared.h shares with the launcher: whole-file
 * writes, the levels format, the cable debounce and the HDMI mode pick. */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../port/arcs_shared.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
	int lv[ARCS_LV_N], back[ARCS_LV_N];
	const int set[ARCS_LV_N] = { 10, 8, 12, 14 };
	char line[96];

	arcs_levels_format(line, sizeof line, set);
	CHECK(!strcmp(line, "spk=10 hp=8 hdmi=12 usb=14\n"), "format: %s", line);
	CHECK(arcs_levels_parse(line, back) && !memcmp(set, back, sizeof set), "round trip");
	CHECK(arcs_levels_parse("spk=5 hp=-1 hdmi=7 usb=-1\n", lv) && lv[1] == -1 && lv[2] == 7,
	      "unknown levels stay -1");
	CHECK(arcs_levels_parse("spk=3 hp=4\n", lv) && lv[0] == 3 && lv[1] == 4 && lv[2] == -1 &&
	      lv[3] == -1, "an older file with two fields");
	CHECK(arcs_levels_parse("spk=3 hp=4 hdmi=6\n", lv) && lv[2] == 6 && lv[3] == -1,
	      "an older file with three fields");
	CHECK(!arcs_levels_parse("", lv) && lv[0] == -1 && lv[3] == -1, "empty: all unknown");
	CHECK(!arcs_levels_parse("spk=3\n", lv) && lv[0] == -1, "one field is malformed: all unknown");
	CHECK(!arcs_levels_parse("garbage", lv) && lv[1] == -1, "garbage: all unknown");

	{
		arcs_cable c = ARCS_CABLE_INIT;

		CHECK(arcs_cable_step(&c, 0, 5000) == 0, "the first reading is taken at once");
		CHECK(arcs_cable_step(&c, 1, 5250) == 0, "a new reading waits");
		CHECK(arcs_cable_step(&c, 0, 5500) == 0, "a bounce back keeps the old state");
		CHECK(arcs_cable_step(&c, 1, 5750) == 0 && arcs_cable_step(&c, 1, 6000) == 0 &&
		      arcs_cable_step(&c, 1, 6500) == 0, "under a second held: still old");
		CHECK(arcs_cable_step(&c, 1, 6750) == 1, "held a second: taken");
		CHECK(arcs_cable_step(&c, 0, 9000) == 0, "after a gap of a second or more: at once");
		CHECK(arcs_cable_step(&c, -1, 9250) == 0 && arcs_cable_step(&c, -1, 10250) == -1,
		      "no connector: held a second like any reading");
	}

	{
		const arcs_mode tv[] = {
			{ 1920, 1080, 30000, false, false }, { 1920, 1080, 60000, false, true },
			{ 1920, 1080, 59940, false, false }, { 1920, 1080, 60000, true, false },
			{ 1280, 720, 50000, false, false }, { 1280, 720, 60000, false, false },
		};
		const arcs_mode odd[] = { { 1024, 768, 60004, false, false }, { 800, 600, 0, false, true } };

		CHECK(arcs_hdmi_pick(tv, 6, 1920, 1080) == 1, "1080p: 60 Hz over 30 and 59.94, not interlaced");
		CHECK(arcs_hdmi_pick(tv, 6, 1280, 720) == 5, "720p: 60 Hz over 50");
		CHECK(arcs_hdmi_pick(tv, 6, 3840, 2160) == 5, "an absent size falls back to 720p");
		CHECK(arcs_hdmi_pick(odd, 2, 1920, 1080) == 1, "no known size: the preferred mode");
		CHECK(arcs_hdmi_pick(odd, 0, 1920, 1080) == 0, "no modes: the first");
		CHECK(arcs_mode_mhz(148500, 2200, 1125) == 60000 && arcs_mode_mhz(1, 0, 0) == 0,
		      "1080p60's timing is 60000 mHz");
	}

	{
		char dir[] = "/tmp/shared-test-XXXXXX", path[64], tmp[72], got[32] = "";
		FILE *f;

		CHECK(mkdtemp(dir) != NULL, "a temporary folder");
		snprintf(path, sizeof path, "%s/file", dir);
		snprintf(tmp, sizeof tmp, "%s.new", path);
		CHECK(arcs_write_whole(path, "old\n"), "first write");
		CHECK(arcs_write_whole(path, "new\n"), "replace");
		if ((f = fopen(path, "r"))) { if (!fgets(got, sizeof got, f)) got[0] = 0; fclose(f); }
		CHECK(!strcmp(got, "new\n"), "the new text, whole: %s", got);
		CHECK(access(tmp, F_OK) != 0, "no .new left behind");
		chmod(dir, 0500);
		CHECK(!arcs_write_whole(path, "lost\n"), "a write that can't happen fails");
		got[0] = 0;
		if ((f = fopen(path, "r"))) { if (!fgets(got, sizeof got, f)) got[0] = 0; fclose(f); }
		CHECK(!strcmp(got, "new\n"), "and the old file stays: %s", got);
		chmod(dir, 0700);
		unlink(path);
		rmdir(dir);
	}

	if (fails) { printf("%d shared format check(s) failed\n", fails); return 1; }
	printf("ok: whole-file writes, the levels format, cable debounce, HDMI mode pick\n");
	return 0;
}
