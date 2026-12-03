/* Which cores the premap opens. TortOS has two sets in one cores folder, the
 * Legacy Cores' and Armulator's, and only one is in use. Its PREMAP names the
 * cores of the shelves in use: PREMAP cores=nestopia,snes9x,...
 *
 * - A PREMAP with no cores= opens every core of the folder, as without this.
 * - With DIATOM_CORES_NAMED set, a launcher that never sends PREMAP has none
 *   opened: the launcher is one that names them.
 *
 * A core not opened here is opened by the RUN that asks for it. */
#ifndef RIKUGAME_CORES_H
#define RIKUGAME_CORES_H

#include <stdbool.h>

/* PREMAP's cores=, short names with commas; empty or NULL names none of them
 * in particular, so all. Before premap_go. */
void rg_cores_name(const char *list);

/* Whether the premap opens this file, `<name>_libretro.so`. On its thread. */
bool rg_cores_wanted(const char *file);

#endif
