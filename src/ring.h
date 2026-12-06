/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * What the ring shows: the link, or a colour sent over the bus.
 *
 * The ring shows the link from start-up on: yellow when it is up, red
 * when it is down, and amber when the interface did not start. A colour
 * from a RING_SET (udp.c, docs/frames.md) takes its place until the link
 * next goes up or down, or a RING_SET asks for the link again.
 *
 * Safe to call from any task once pixels_start() has run.
 */

#ifndef RING_H
#define RING_H

#include "pixels.h"

enum ring_link {
	RING_LINK_DOWN,
	RING_LINK_UP,
	RING_LINK_FAILED, /* the interface did not start */
};

/* What the ring shows. Values as in RING_STATE, byte 3. */
enum ring_shows {
	RING_SHOWS_LINK = 0,
	RING_SHOWS_COLOUR = 1,
};

struct ring_state {
	enum ring_shows shows;
	/* The colour on the ring, before the ring's brightness scaling. */
	struct rgb c;
};

void ring_link(enum ring_link link);
void ring_show_link(void);
void ring_colour(struct rgb c);
struct ring_state ring_get(void);

#endif /* RING_H */
