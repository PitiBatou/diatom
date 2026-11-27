/* Controller-device overrides use SETOPT keys rikugame_port<N> with
 * libretro device IDs. They apply after default joypads at load, or at once
 * while running, and clear at game end. This carries multitaps through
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

/* Ports 1-3 at load, for players 2-4: a joypad on each, or, on the cores
 * that wait for a claim, nothing until a pad claims that player (a game
 * that asks every connected pad to confirm, such as Virtual On's device
 * select, then sees only the pads in use) */
void rg_ports_players(diatom_core *c, const char *library_name);

/* Once a turn of the main loop: plugs a joypad into a waiting port whose
 * player a pad has claimed. Not in a replay, whose plugs are the recording's. */
void rg_ports_frame(void);

/* The device the core was last given on a port, for a recording
 * (src/rikugame_replay.h), and a replay giving a port the recording's */
unsigned rg_ports_device(unsigned port);
void     rg_ports_replay(unsigned port, unsigned device);

/* Whether a pad has claimed this player (0 is player 1). The port answers;
 * without a pairing, no player is claimed. */
bool diatom_port_player_claimed(int player);

#endif
