/* A game's play recorded, and played again from the recording.
 *
 * Recording runs beside a port's performance recording
 * (diatom_port_recording): at the next frame the core's state goes to
 * `<base>.state` and `<base>.input` starts, a text file.
 *
 *     diatom-input 1
 *     core mednafen_supergrafx_libretro.so     the core's file
 *     corename Mednafen SuperGrafx
 *     coreversion v1.31.0
 *     rom /mnt/SDCARD/Roms/PCE/Game.pce
 *     tag PCE
 *     fps 59.826000
 *     clock 1795000000                 what time() answered the core at frame 0
 *     tz Asia/Tokyo                    the zone (TZ) a core turns it into a date by
 *     runs 5403                        the core's runs before frame 0, since its game loaded
 *     port 0 1                         each port's libretro device
 *     disc 0 0 /path/Game (Disc 1).chd the disc in, the tray (1 open), its path
 *     opt key value                    an option off its default: set before the load
 *     def key value                    an option at its default
 *     begin
 *     i 12 1 0 0108       frame, poll, port, the RetroPad's 16 buttons (hex)
 *     v 250 0             from this frame the core is told its frames aren't shown
 *                         (fast forward's; 1: shown again)
 *     p 300 1 1           frame, port, device: a pad plugged in
 *     o 512 key value     an option changed
 *     d 900 eject 1       the tray opened (0: closed); "d 900 index 1": a disc put in
 *     r 1200              the core reset
 *     s 1500 1            the core's state replaced by `<base>.1.state`
 *     h 1560 9f3c... 320x224   a hash of the picture the core handed over
 *     e 7200              the end: frames 0 to 7199 were played
 *
 * A frame is one retro_run played forwards since the recording began, fast
 * forward's unshown ones included; rewind's turns are none. An event applies
 * before its frame runs. Buttons are what the core was answered, so the
 * launcher's map, turbo and the host's own chords are in them: they are
 * taken before the frame (poll 0) and at each of the core's input polls in
 * it (1, 2...), written when a port's change, and the core is answered from
 * what was taken. A state loaded during the recording, and the state a
 * rewind left, are each saved as a numbered state and loaded there on
 * replay. A picture's hash is taken every RG_REPLAY_HASH_EVERY frames from
 * the first such, when the frame was run to be shown.
 *
 * While a recording or a replay runs, time() answers the core's own code
 * with the header's clock plus the frames played at the game's rate, so a
 * game that reads the date plays the same again; every other caller gets
 * the real time. The device's link exports time() for the cores to find.
 *
 * A replay (RUN's `replay=<base>`, or DIATOM_REPLAY without a launcher)
 * takes the recording's options, ports, disc, clock and zone, loads its state
 * after the warmup (a frame longer when the recording began on a run of the
 * other parity), answers the core from the recorded buttons, tells it a
 * frame is shown or not as the recording's was told, compares
 * each picture's hash and ends at the end line. It reads no battery save
 * and writes none, takes no state from the launcher and writes none, loads
 * no achievements and keeps no rewind; the launcher's options are refused.
 * The port is told (diatom_port_replay, diatom_port_replay_result) so its
 * own recording of the replay says what it replayed and where the pictures
 * first differed.
 *
 * Without a launcher, DIATOM_REPLAY_RECORD=<base> records from the first
 * frame (or once the core has run DIATOM_REPLAY_RECORD_FROM times) on a port
 * that records nothing itself, and DIATOM_REPLAY_PRESS
 * ("mask@first-last,...", mask in hex) holds player 1's buttons down over
 * those frames of it: for tests. */
#ifndef RIKUGAME_REPLAY_H
#define RIKUGAME_REPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "diatom.h"

#define RG_REPLAY_HASH_EVERY 60
#define RG_REPLAY_PORTS      4

/* A RUN from the launcher: the game's tag, its file and the recording to
 * replay, "" for none. A recording of another core or another game (by the
 * files' names) is refused. A replay's core becomes a copy of the file
 * named, loaded apart from the one the player's games run on: it carries
 * nothing over from them, and keeps its own files in the replay's folder
 * whenever it asked where that is. */
void rg_replay_run(const char *tag, char *core, size_t core_cap, const char *rom, const char *replay);

/* The core's environment is bound, before its game loads: the input callback
 * that answers from the pads, and for a replay the recording read and its
 * options, ports and disc put in place of the launcher's */
void rg_replay_bind(const diatom_core *c, retro_input_state_t pads);

/* Why the replay asked for can't start, NULL when it can or none was asked */
const char *rg_replay_failed(void);

/* This game is a replay */
bool rg_replay_on(void);

/* A replay is running and the caller isn't the replay itself: options, states
 * and ports from anyone else are refused */
bool rg_replay_holds(void);

/* The game has loaded and its ports are set */
void rg_replay_started(diatom_core *c, const char *core_path, const char *rom);

/* After the warmup, before the first paced frame: a replay loads its state */
void rg_replay_begin(double fps);

/* Each turn of the frame loop, before its frames: a recording starts or ends
 * with the port's, and notes what changed since the last turn */
void rg_replay_turn(bool rewinding);

/* Before each frame played forwards, with whether it will be shown: a replay
 * puts there what the recording's core was told, for this core to be told
 * the same. False when a replay has reached its end */
bool rg_replay_frame(bool *shown);

/* After it */
void rg_replay_ran(void);

/* The core's input poll, and its questions while buttons are held for it */
void    rg_replay_polled(void);
bool    rg_replay_latched(void);
int16_t rg_replay_input(unsigned port, unsigned device, unsigned index, unsigned id);

/* The picture the core handed over, as it gave it */
void rg_replay_video(const void *data, unsigned w, unsigned h, size_t pitch, unsigned bpp);

/* The core was reset; a state was loaded into it */
void rg_replay_reset(void);
void rg_replay_loaded(void);

/* Where the core keeps its own files: the launcher's folder, or a replay's
 * scratch one */
const char *rg_replay_save_dir(const char *dir);

/* The game's end */
void rg_replay_stop(void);

/* The picture's hash: 64 bits over the size and each row's pixels */
uint64_t rg_replay_hash(const void *data, unsigned w, unsigned h, size_t pitch, unsigned bpp);

/* The port's side is in include/diatom_port.h: diatom_port_recording,
 * diatom_port_replay and diatom_port_replay_result. */

#endif
