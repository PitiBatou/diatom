/* RikuGame: the controller on each of the core's ports, chosen by the launcher.
 *
 * A multitap is a device on a port, not an option, in some cores: Snes9x's
 * Multitap on port 1, Genesis Plus GX's Team Player and EA 4-Way Play. The
 * launcher sends them as core options of our own, `rikugame_port<N>` with the
 * libretro device id as the value (RETRO_DEVICE_SUBCLASS, the core's own), so
 * they travel with a game's other options and no message is added:
 * diatom_options_set hands them here (src/options.c, hook). Each is given to
 * the core as the game loads, after the plain pads (src/main.c, hook), or at
 * once while one runs; and forgotten as the game ends, so the next game, on
 * another core, starts with pads. */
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
