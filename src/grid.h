/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Where each pixel of a square grid sits in its chain. A chain of pixels
 * is laid out in rows: its first pixel sits in a corner, its first row
 * runs along one edge, and the next rows follow one after the other. In
 * a serpentine, every second row runs back the other way.
 *
 * The layout is said the way it is seen: the corner of the chain's first
 * pixel, and the way its first row runs from there. So a viewer of the
 * chain pattern (the first pixel white, the rest of the first row red,
 * the first pixel of the second row green) reads it off directly.
 *
 * Every turn of the picture is a layout too. grid_rotate() finds the
 * layout that shows the picture turned by quarter turns.
 *
 * Plain C99, shared by the firmware and the host tests. The same file is
 * in can-node-rp2350 and t1s-node-esp32s3.
 */

#ifndef GRID_H
#define GRID_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The corner of the chain's first pixel, clockwise from the top left. */
enum grid_corner {
	GRID_TL, /* top left */
	GRID_TR, /* top right */
	GRID_BR, /* bottom right */
	GRID_BL, /* bottom left */
};

struct grid_layout {
	enum grid_corner corner;
	bool vertical;	 /* the first row runs up or down, not across */
	bool serpentine; /* every second row runs back */
};

/* The layout of a chain with its first pixel at the top left, its first
 * row running right, and every row running the same way. */
#define GRID_LAYOUT_DEFAULT ((struct grid_layout) { GRID_TL, false, false })

unsigned grid_index(unsigned size, unsigned x, unsigned y,
    struct grid_layout l);
bool grid_parse(const char *corner, const char *way, const char *serp,
    struct grid_layout *l);
const char *grid_corner_name(struct grid_layout l);
const char *grid_way_name(struct grid_layout l);
uint8_t grid_pack(struct grid_layout l);
bool grid_unpack(uint8_t v, struct grid_layout *l);
bool grid_rotate(unsigned size, struct grid_layout l, unsigned turns,
    struct grid_layout *turned);

#ifdef __cplusplus
}
#endif

#endif /* GRID_H */
