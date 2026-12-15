/* Which cores the premap opens: src/rikugame_cores.h */
#include "rikugame_cores.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXT "_libretro.so"

static char        g_list[1024];
static atomic_bool g_said;      /* PREMAP came: g_list is as it left it */

void rg_cores_name(const char *list)
{
	if (atomic_load(&g_said)) return;   /* the premap may be reading g_list */
	snprintf(g_list, sizeof g_list, "%s", list ? list : "");
	atomic_store(&g_said, true);
	/* The flag the premap waits on is written after this, not before */
	atomic_thread_fence(memory_order_seq_cst);
}

bool rg_cores_wanted(const char *file)
{
	const size_t len = strlen(file), n = len > strlen(EXT) ? len - strlen(EXT) : 0;
	const char *p;

	atomic_thread_fence(memory_order_seq_cst);
	if (!atomic_load(&g_said)) return !getenv("DIATOM_CORES_NAMED");
	if (!g_list[0]) return true;
	for (p = g_list; *p; p += strcspn(p, ",")) {
		while (*p == ',') p++;
		if (n && strcspn(p, ",") == n && !strncmp(p, file, n)) return true;
	}
	return false;
}
