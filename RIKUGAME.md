# RikuGame: diatom on the Anbernic RG ARC-S

This is the `arc-s` branch of diatom, part of RikuGame (陸亀, "tortoise"),
a port of TortOS, diatom and plastron to the Anbernic RG ARC-S. It adds the
device's port, `port/arcs.c` (`make PORT=arcs`), the C and Z buttons the
ARC's third column of face buttons needs, and one optional hook
(`diatom_port_level_moved`). Based on upstream's c52c347, the diatom TortOS
v2.1.1 ships (upstream has no tag for it). The RK817 headroom that commit
gives the Pixel 2 isn't in `port/arcs.c`: the ARC-S played the same loud
intro clean on its speaker and headphones.

## About this project

RikuGame was built with AI assistance throughout: the code, kernel and build
changes were written by AI coding agents (Anthropic's Claude, via Claude
Code), working under my direction. I chose the approach, made the design
decisions, and tested every change on real hardware, but I did not write the
code by hand, and it has not been reviewed line by line by an experienced
developer.

RikuGame is an unofficial personal port. It is not affiliated with or
endorsed by Eric Reinsmidt (TortOS, diatom, plastron), the ROCKNIX team, or
Anbernic. Please don't report RikuGame problems to them; their projects
aren't responsible for changes made here.

## Credits

diatom is Eric Reinsmidt's (https://github.com/ericreinsmidt/diatom); its
third-party code is in `THIRD-PARTY.md`. The RikuGame workspace's
`CREDITS.md` credits everything else RikuGame is built on, the libretro
cores' authors among them.
