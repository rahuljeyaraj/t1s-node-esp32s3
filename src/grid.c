/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Where each pixel of a square grid sits in its chain. See grid.h.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "grid.h"

#define CORNERS 4
/* grid_pack(): bits 0-1 the corner, bit 2 vertical, bit 3 serpentine. */
#define PACK_VERTICAL	0x04
#define PACK_SERPENTINE 0x08
#define PACK_MAX	0x0f

static const char *const corner_names[CORNERS] = { "tl", "tr", "br", "bl" };

/* The way the first row runs, [corner][vertical]: away from the corner. */
static const char *const way_names[CORNERS][2] = {
	{ "right", "down" },
	{ "left", "down" },
	{ "left", "up" },
	{ "right", "up" },
};

/*
 * Returns the position in the chain, 0 for its first pixel, of the pixel
 * the viewer sees at column x (from the left) and row y (from the top)
 * of a grid of size by size pixels laid out as l.
 */
unsigned
grid_index(unsigned size, unsigned x, unsigned y, struct grid_layout l)
{
	unsigned last, u, v, col, row;

	last = size - 1;
	/* How far the pixel is from the corner's side and its end. */
	u = l.corner == GRID_TR || l.corner == GRID_BR ? last - x : x;
	v = l.corner == GRID_BL || l.corner == GRID_BR ? last - y : y;
	/* Its column and row along the chain's own rows. */
	col = l.vertical ? v : u;
	row = l.vertical ? u : v;
	if (l.serpentine && row % 2 == 1)
		col = last - col;
	return (row * size + col);
}

/*
 * Reads a layout from its words: the corner of the first pixel (tl, tr,
 * br or bl), the way the first row runs (right, left, up or down), and
 * "serp" for a serpentine or NULL. Returns false, leaving *l alone, when
 * a word is unknown or the way does not leave the corner along an edge.
 */
bool
grid_parse(const char *corner, const char *way, const char *serp,
    struct grid_layout *l)
{
	int c, vert;

	if (serp != NULL && strcmp(serp, "serp") != 0)
		return (false);
	for (c = 0; c < CORNERS; c++)
		if (strcmp(corner, corner_names[c]) == 0)
			break;
	if (c == CORNERS)
		return (false);
	for (vert = 0; vert < 2; vert++)
		if (strcmp(way, way_names[c][vert]) == 0)
			break;
	if (vert == 2)
		return (false);
	l->corner = (enum grid_corner)c;
	l->vertical = vert == 1;
	l->serpentine = serp != NULL;
	return (true);
}

/* The corner's word, as grid_parse() takes it. */
const char *
grid_corner_name(struct grid_layout l)
{
	return (corner_names[l.corner % CORNERS]);
}

/* The way's word, as grid_parse() takes it. */
const char *
grid_way_name(struct grid_layout l)
{
	return (way_names[l.corner % CORNERS][l.vertical ? 1 : 0]);
}

/* The layout in one byte, 0 to 15, for storing. */
uint8_t
grid_pack(struct grid_layout l)
{
	return ((uint8_t)((unsigned)l.corner % CORNERS |
	    (l.vertical ? PACK_VERTICAL : 0) |
	    (l.serpentine ? PACK_SERPENTINE : 0)));
}

/* Reads a byte that grid_pack() made. Returns false for any other. */
bool
grid_unpack(uint8_t v, struct grid_layout *l)
{
	if (v > PACK_MAX)
		return (false);
	l->corner = (enum grid_corner)(v % CORNERS);
	l->vertical = (v & PACK_VERTICAL) != 0;
	l->serpentine = (v & PACK_SERPENTINE) != 0;
	return (true);
}

/*
 * Finds the layout that shows the picture turned clockwise by turns
 * quarter turns, as the viewer sees it. After one quarter turn, the
 * pixel drawn at column x and row y lands where l showed the pixel at
 * column size - 1 - y and row x. Every turn of a layout is one of the
 * sixteen, so the search tries them all. Returns false, leaving *turned
 * alone, if none fits.
 */
bool
grid_rotate(unsigned size, struct grid_layout l, unsigned turns,
    struct grid_layout *turned)
{
	struct grid_layout c;
	unsigned x0, y0, t;
	bool fits;

	for (unsigned v = 0; v <= PACK_MAX; v++) {
		(void)grid_unpack((uint8_t)v, &c);
		fits = true;
		for (unsigned y = 0; fits && y < size; y++) {
			for (unsigned x = 0; fits && x < size; x++) {
				/* c must put x, y where l put x0, y0. */
				x0 = x;
				y0 = y;
				for (unsigned i = 0; i < turns % 4; i++) {
					t = x0;
					x0 = size - 1 - y0;
					y0 = t;
				}
				fits = grid_index(size, x, y, c) ==
				    grid_index(size, x0, y0, l);
			}
		}
		if (fits) {
			*turned = c;
			return (true);
		}
	}
	return (false);
}
