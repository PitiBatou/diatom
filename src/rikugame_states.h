/* Save states kept apart by core. A state loads only on the core and version
 * that wrote it, and a shelf's core can change: another edition, another
 * release, another card.
 *
 * At a game's start, once its core is loaded, the game's states beside its
 * auto state are sorted:
 * - One this core would refuse moves, with its picture, to
 *   cores/<core name and version>/ in the same folder.
 * - One of this core's kept there moves back, where its slot is empty.
 *
 * So the files in their usual place are always the playing core's, for the
 * launcher's slots, the hotkeys and the resume. The header in each state says
 * whose it is, never the folder's name. Nothing is deleted: a state moved
 * aside replaces only an older one of the same core, game and slot.
 *
 * The launcher hears STATES when a file moved, as its slots have changed. */
#ifndef RIKUGAME_STATES_H
#define RIKUGAME_STATES_H

#include <stdbool.h>
#include <stddef.h>

#include "diatom.h"

/* Whose a state file is (src/save.c, by diatom_state_load's own rule) */
enum rg_owner { RG_STATE_NONE, RG_STATE_OURS, RG_STATE_OTHER };
/* `label` is the writer's name and version. NONE: no file, or no state. */
enum rg_owner rg_state_owner(diatom_core *c, const char *path, char *label, size_t n);

/* Sorts the states of the game whose auto state is `auto_path`
 * (`<game>.auto.state`). Any other path is left alone. True when a file
 * moved. */
bool rg_states_sort(diatom_core *c, const char *auto_path);

#endif
