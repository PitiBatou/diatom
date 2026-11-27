/* Rewind's codec round-trips (src/rewind.h). Offline, no core. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rewind.h"

uint64_t diatom_port_now_us(void) { return 0; }
void diatom_cheevos_runtime_reset(void) {}
bool rg_replay_on(void) { return false; }

static int fails;

static void trip(const char *what, const uint8_t *a, const uint8_t *b, size_t n)
{
	uint8_t *enc = malloc(n + n / 64 + 16), *s = malloc(n);
	size_t len = diatom_rewind_encode(a, b, n, enc);

	memcpy(s, a, n);
	if (!diatom_rewind_apply(s, n, enc, len) || memcmp(s, b, n)) {
		printf("  FAIL %s: forwards\n", what); fails++;
	}
	if (!diatom_rewind_apply(s, n, enc, len) || memcmp(s, a, n)) {
		printf("  FAIL %s: back\n", what); fails++;
	}
	if (len > n + n / 64 + 16) { printf("  FAIL %s: %zu over the bound\n", what, len); fails++; }
	free(enc); free(s);
}

int main(void)
{
	size_t n = 300000, i;
	uint8_t *a = malloc(n), *b = malloc(n);

	srand(7);
	for (i = 0; i < n; i++) a[i] = (uint8_t)rand();
	memcpy(b, a, n);
	trip("no change", a, b, n);
	b[0] ^= 1; b[n - 1] ^= 0x80; b[n / 2] ^= 3;
	trip("three bytes", a, b, n);
	for (i = 0; i < n; i += 5) b[i] ^= 0x55;   /* changed, 4 equal, changed... */
	trip("every fifth byte", a, b, n);
	for (i = 0; i < n; i++) b[i] = (uint8_t)~a[i];
	trip("every byte", a, b, n);
	trip("one byte long", a, b, 1);
	{
		uint8_t junk[3] = { 0xff, 0xff, 0xff };

		if (diatom_rewind_apply(a, n, junk, sizeof junk)) {
			printf("  FAIL a broken change is refused\n"); fails++;
		}
	}
	if (fails) { printf("%d rewind check(s) failed\n", fails); return 1; }
	printf("ok: rewind's codec round-trips\n");
	return 0;
}
