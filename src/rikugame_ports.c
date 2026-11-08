/* RikuGame: the controller on each port. See src/rikugame_ports.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rikugame_ports.h"

#define RG_PORTS 4
#define RG_PORT_KEY "rikugame_port"

static unsigned     g_dev[RG_PORTS];     /* 0: not chosen, a plain pad */
static diatom_core *g_core;              /* while a game runs */

static void give(unsigned port)
{
	if (g_core && g_core->set_controller_port_device && g_dev[port]) {
		g_core->set_controller_port_device(port, g_dev[port]);
		fprintf(stderr, "diatom: port %u holds device %u\n", port, g_dev[port]);
	}
}

bool rg_ports_option(const char *key, const char *value)
{
	char *end;
	unsigned long port, dev;

	if (!key || strncmp(key, RG_PORT_KEY, sizeof RG_PORT_KEY - 1)) return false;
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
}
