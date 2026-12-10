/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * What the ring shows: a colour sent over the bus, or the link.
 *
 * The ring is dark from start-up on. A RING_SET (udp.c, docs/frames.md)
 * sets its colour, or asks for the link: yellow when it is up, red when
 * it is down. Either stays until the next RING_SET. When the interface
 * did not start, the ring shows amber.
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
