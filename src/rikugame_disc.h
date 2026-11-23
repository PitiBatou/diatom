/* A core's lights, libretro's LED interface: LED 1 is the disc drive, as
 * Beetle PSX and Genesis Plus GX Wide report it, on (non-zero) while the
 * drive reads. LED 2, by our Nestopia patch, is the disk in a Famicom Disk
 * System's drive: 0 none, then disk 1 side A, disk 1 side B, disk 2 side A
 * and so on. Both go to the port, which shows a disc mark
 * (diatom_port_disc_led, diatom_port_disc_side); the other lights are let
 * be. */
#ifndef RIKUGAME_DISC_H
#define RIKUGAME_DISC_H

#define RG_DISC_LED  1
#define RG_DISC_SIDE 2

/* The core's set_led_state */
void rg_disc_led(int led, int state);

/* A game's end: the light goes out with it */
void rg_disc_reset(void);

#endif
