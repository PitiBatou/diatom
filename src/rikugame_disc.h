/* A core's discs.
 *
 * Its lights, libretro's LED interface: LED 1 is the disc drive, as Beetle
 * PSX and Genesis Plus GX Wide report it, on (non-zero) while the drive
 * reads. LED 2, by our Nestopia patch, is the disk in a Famicom Disk System's
 * drive: 0 none, then disk 1 side A, disk 1 side B, disk 2 side A and so on.
 * Both go to the port, which shows a disc mark (diatom_port_disc_led,
 * diatom_port_disc_side); the other lights are let be.
 *
 * Its disc control, libretro's disk control interface, for a game on several
 * discs (an .m3u): the launcher learns how many there are and which is in
 * ("DISCS\tcount=\tindex=\tpath=", when the game starts and after a change)
 * and chooses one (SETDISC index= path=). A choice during a game opens the
 * tray, puts the disc in, and closes the tray after RG_DISC_TRAY_US of play,
 * long enough for a game to see the tray open. Sent between games, it is the
 * disc the next game starts on (set_initial_image), for a game resumed from
 * a state made on a later disc: a core's state does not say which disc was
 * in. Each core keeps the interface it declared, as cores stay loaded. */
#ifndef RIKUGAME_DISC_H
#define RIKUGAME_DISC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RG_DISC_LED  1
#define RG_DISC_SIDE 2
#define RG_DISC_TRAY_US 1000000
#define RG_DISC_TURN_MAX_US 100000   /* the most one turn counts as play */

/* The core's set_led_state */
void rg_disc_led(int led, int state);

/* The core the environment now answers for (diatom_env_bind) */
void rg_disc_bind(const void *owner);

/* RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE (ext false) and _EXT_ */
void rg_disc_control(const void *callbacks, bool ext);

/* Between retro_init and retro_load_game: the disc wished for, if any */
void rg_disc_before_load(void);

/* The game is running: DISCS when it has more than one */
void rg_disc_started(void);

/* SETDISC: a disc for the game running, or for the next to start. Not during
 * a replay. */
void rg_disc_set(int index, const char *path);

/* DISC: DISCS again, or "DISCS\tcount=0" for a game on one disc */
void rg_disc_emit(void);

/* Each turn of the frame loop: closes the tray once its time of play is up */
void rg_disc_tick(uint64_t now_us);

/* A game's end, or a game that never started: the light goes out, a tray
 * still open closes, and a disc asked for the next game is forgotten */
void rg_disc_reset(void);

/* For a recording (src/rikugame_replay.h): whether the tray is open and
 * which disc is in, false for a core with no disc control; a disc's path,
 * "" when the core doesn't say */
bool rg_disc_state(bool *open, unsigned *index);
void rg_disc_path(unsigned index, char *path, size_t cap);

/* For a replay: the tray opened (1) or closed (0), a disc put in, each as the
 * recording has it and at once; -1 leaves that one be */
void rg_disc_replay(int open, int index);

#endif
