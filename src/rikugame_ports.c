/* The controller on each port. See src/rikugame_ports.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rikugame_ports.h"
#include "rikugame_replay.h"

#define RG_PORTS 4
#define RG_PORT_KEY "rikugame_port"

static unsigned     g_dev[RG_PORTS];     /* 0: not chosen, a plain pad */
static diatom_core *g_core;              /* while a game runs */
static bool         g_wait;              /* players' ports wait for a claim */
static bool         g_plugged[RG_PORTS]; /* a device was given to the port */
static unsigned     g_held[RG_PORTS];    /* the device the core was last given */

/* The cores whose players' ports start empty, by library name prefix */
static const char *const g_wait_cores[] = { "Yabanjin" };

__attribute__((weak)) bool diatom_port_player_claimed(int player)
{
	(void)player;
	return false;
}

static void give(unsigned port)
{
	if (g_core && g_core->set_controller_port_device && g_dev[port]) {
		g_core->set_controller_port_device(port, g_dev[port]);
		g_held[port] = g_dev[port];
		fprintf(stderr, "diatom: port %u holds device %u\n", port, g_dev[port]);
	}
}

bool rg_ports_option(const char *key, const char *value)
{
	char *end;
	unsigned long port, dev;

	if (!key || strncmp(key, RG_PORT_KEY, sizeof RG_PORT_KEY - 1)) return false;
	if (rg_replay_holds()) return true;                        /* the recording's stay */
	port = strtoul(key + sizeof RG_PORT_KEY - 1, &end, 10);
	if (*end || port >= RG_PORTS || !value) return true;      /* ours, unusable */
	dev = strtoul(value, &end, 10);
	if (*end) return true;
	g_dev[port] = (unsigned)dev;
	give((unsigned)port);
	return true;
}

void rg_ports_start(diatom_core *c)
{
	unsigned p;

	g_core = c;
	for (p = 0; p < RG_PORTS; p++) give(p);
}

void rg_ports_stop(void)
{
	g_core = NULL;
	memset(g_dev, 0, sizeof g_dev);
	g_wait = false;
	memset(g_plugged, 0, sizeof g_plugged);
}

void rg_ports_players(diatom_core *c, const char *library_name)
{
	unsigned p;
	size_t   i;

	g_wait = false;
	g_held[0] = RETRO_DEVICE_JOYPAD;   /* the frame loop's own call, before this one */
	for (i = 0; library_name && i < sizeof g_wait_cores / sizeof g_wait_cores[0]; i++)
		if (!strncmp(library_name, g_wait_cores[i], strlen(g_wait_cores[i])))
			g_wait = true;
	for (p = 1; p < RG_PORTS; p++) {
		g_held[p] = g_wait ? RETRO_DEVICE_NONE : RETRO_DEVICE_JOYPAD;
		c->set_controller_port_device(p, g_held[p]);
		g_plugged[p] = !g_wait;
	}
	if (g_wait)
		fprintf(stderr, "diatom: ports 1-3 empty until their players are claimed\n");
}

void rg_ports_frame(void)
{
	unsigned p;

	if (!g_wait || !g_core || rg_replay_on())
		return;
	for (p = 1; p < RG_PORTS; p++)
		if (!g_plugged[p] && diatom_port_player_claimed((int)p)) {
			g_held[p] = g_dev[p] ? g_dev[p] : RETRO_DEVICE_JOYPAD;
			g_core->set_controller_port_device(p, g_held[p]);
			g_plugged[p] = true;
			fprintf(stderr, "diatom: player %u claimed, port %u plugged in\n", p + 1, p);
		}
}

unsigned rg_ports_device(unsigned port)
{
	return port < RG_PORTS ? g_held[port] : RETRO_DEVICE_NONE;
}

void rg_ports_replay(unsigned port, unsigned device)
{
	if (port >= RG_PORTS || !g_core) return;
	g_core->set_controller_port_device(port, device);
	g_held[port] = device;
	g_plugged[port] = device != RETRO_DEVICE_NONE;
	fprintf(stderr, "diatom: replay: port %u holds device %u\n", port, device);
}
