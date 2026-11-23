/* A core's lights: src/rikugame_disc.h */
#include "rikugame_disc.h"

#include "diatom_port.h"

__attribute__((weak)) void diatom_port_disc_led(bool on) { (void)on; }

void rg_disc_led(int led, int state)
{
	if (led == RG_DISC_LED) diatom_port_disc_led(state != 0);
}

void rg_disc_reset(void)
{
	diatom_port_disc_led(false);
}
