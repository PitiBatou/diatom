/* Checks that every resident core keeps its own option table
 * (src/options.c): more cores than upstream's 8, each value read back after
 * the others are bound. Offline, no core. */
#include <stdio.h>
#include <string.h>

#include "diatom.h"
#include "libretro.h"

/* What options.c calls that this test has no use for */
bool rg_ports_option(const char *key, const char *value) { (void)key; (void)value; return false; }
bool rg_ntsc_option(const char *key, const char *value) { (void)key; (void)value; return false; }
bool rg_lcd_option(const char *key, const char *value) { (void)key; (void)value; return false; }
bool rg_replay_holds(void) { return false; }
void diatom_port_log(diatom_log_level level, const char *msg) { (void)level; (void)msg; }
void diatom_proto_send(const char *fmt, ...) { (void)fmt; }

int main(void)
{
	static const struct retro_variable vars[] = {
		{ "test_option", "Test; a|b|c|d|e|f|g|h|i|j|k|l" }, { NULL, NULL } };
	static const char *const vals[] = { "a","b","c","d","e","f","g","h","i","j","k","l" };
	int owner[12], i, fails = 0;

	for (i = 0; i < 12; i++) {
		diatom_options_bind(&owner[i]);
		diatom_options_define_vars(vars);
		if (!diatom_options_set("test_option", vals[i])) {
			printf("  FAIL core %d: its option could not be set\n", i + 1);
			fails++;
		}
	}
	for (i = 11; i >= 0; i--) {
		const char *v;

		diatom_options_bind(&owner[i]);
		v = diatom_options_get("test_option");
		if (!v || strcmp(v, vals[i])) {
			printf("  FAIL core %d: read %s, set %s\n", i + 1, v ? v : "nothing", vals[i]);
			fails++;
		}
	}
	if (fails) { printf("%d option table check(s) failed\n", fails); return 1; }
	printf("ok: 12 cores, each its own options (tables for %d)\n", DIATOM_MAX_CORES);
	return 0;
}
