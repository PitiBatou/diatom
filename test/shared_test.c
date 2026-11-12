/* RikuGame: check the levels file format shared with the launcher
 * (port/arcs_shared.h). */
#include <string.h>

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

	if (fails) { printf("%d shared format check(s) failed\n", fails); return 1; }
	printf("ok: the levels file format reads and writes as both sides expect\n");
	return 0;
}
