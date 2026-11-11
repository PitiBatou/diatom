/* RikuGame controller-device overrides use SETOPT keys rikugame_port<N> with
 * libretro device IDs. Apply after default joypads at load, or immediately
 * while running; clear overrides at game end. This carries multitaps through
 * the existing option transport. */
#ifndef RIKUGAME_PORTS_H
#define RIKUGAME_PORTS_H

#include <stdbool.h>

#include "diatom.h"

/* True when the key is ours (and taken), false when it is the core's */
bool rg_ports_option(const char *key, const char *value);

/* The game has loaded on this core: the ports chosen are given to it */
void rg_ports_start(diatom_core *c);

/* The game has ended: no core to tell, nothing chosen */
void rg_ports_stop(void);

#endif
