/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/* Tests of the grid layout. The same file is in both node repositories. */

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "grid.h"
#include "t.h"

#define N 8

static struct grid_layout
layout(enum grid_corner c, bool vertical, bool serp)
{
	struct grid_layout l;

	l.corner = c;
	l.vertical = vertical;
	l.serpentine = serp;
	return (l);
}

/* Every layout gives each chain position to exactly one pixel. */
static void
test_each_position_once(void)
{
	struct grid_layout l;
	bool seen[N * N];
	unsigned i;

	for (unsigned v = 0; v < 16; v++) {
		CHECK(grid_unpack((uint8_t)v, &l));
		memset(seen, 0, sizeof(seen));
		for (unsigned y = 0; y < N; y++) {
			for (unsigned x = 0; x < N; x++) {
				i = grid_index(N, x, y, l);
				CHECK(i < N * N);
				if (i < N * N) {
					CHECK(!seen[i]);
					seen[i] = true;
				}
			}
		}
	}
}

/*
 * The chain's first pixel is in the named corner, its second pixel the
 * named way from it, and the first pixel of its second row next to the
 * first pixel (or, in a serpentine, next to the end of the first row).
 */
static void
test_corners_and_ways(void)
{
	const unsigned L = N - 1;
	/* corner, vertical; first pixel; second pixel; second row's start */
	const struct {
		enum grid_corner c;
		bool vert;
		unsigned x0, y0, x1, y1, x8, y8;
	} t[] = {
		{ GRID_TL, false, 0, 0, 1, 0, 0, 1 },
		{ GRID_TL, true, 0, 0, 0, 1, 1, 0 },
		{ GRID_TR, false, L, 0, L - 1, 0, L, 1 },
		{ GRID_TR, true, L, 0, L, 1, L - 1, 0 },
		{ GRID_BR, false, L, L, L - 1, L, L, L - 1 },
		{ GRID_BR, true, L, L, L, L - 1, L - 1, L },
		{ GRID_BL, false, 0, L, 1, L, 0, L - 1 },
		{ GRID_BL, true, 0, L, 0, L - 1, 1, L },
	};
	struct grid_layout l;

	for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		l = layout(t[i].c, t[i].vert, false);
		CHECK(grid_index(N, t[i].x0, t[i].y0, l) == 0);
		CHECK(grid_index(N, t[i].x1, t[i].y1, l) == 1);
		CHECK(grid_index(N, t[i].x8, t[i].y8, l) == N);
	}
}

/* In a serpentine, the second row starts next to the first row's end. */
static void
test_serpentine(void)
{
	struct grid_layout l;

	l = layout(GRID_TL, false, true);
	CHECK(grid_index(N, N - 1, 0, l) == N - 1);
	CHECK(grid_index(N, N - 1, 1, l) == N);
	CHECK(grid_index(N, 0, 1, l) == 2 * N - 1);
	CHECK(grid_index(N, 0, 2, l) == 2 * N);
	l = layout(GRID_BL, true, true);
	CHECK(grid_index(N, 0, 0, l) == N - 1);
	CHECK(grid_index(N, 1, 0, l) == N);
	CHECK(grid_index(N, 1, N - 1, l) == 2 * N - 1);
}

/* The CAN node's old settings, a rotation, are four of the layouts. */
static void
test_old_rotations(void)
{
	struct grid_layout l;

	l = layout(GRID_TR, true, false); /* 90 degrees */
	CHECK(grid_index(N, N - 1, 1, l) == 1);
	CHECK(grid_index(N, N - 2, 0, l) == N);
	l = layout(GRID_BR, false, false); /* 180 degrees */
	CHECK(grid_index(N, N - 2, N - 1, l) == 1);
	l = layout(GRID_BL, true, false); /* 270 degrees */
	CHECK(grid_index(N, 0, N - 2, l) == 1);
	CHECK(grid_index(N, 1, N - 1, l) == N);
}

static void
test_parse(void)
{
	struct grid_layout l;

	CHECK(grid_parse("tl", "right", NULL, &l));
	CHECK(l.corner == GRID_TL && !l.vertical && !l.serpentine);
	CHECK(grid_parse("br", "up", "serp", &l));
	CHECK(l.corner == GRID_BR && l.vertical && l.serpentine);
	CHECK(grid_parse("tr", "down", NULL, &l));
	CHECK(l.corner == GRID_TR && l.vertical && !l.serpentine);
	CHECK(grid_parse("bl", "right", NULL, &l));
	CHECK(l.corner == GRID_BL && !l.vertical);

	/* A way that does not leave the corner along an edge. */
	l = GRID_LAYOUT_DEFAULT;
	CHECK(!grid_parse("tl", "left", NULL, &l));
	CHECK(!grid_parse("tl", "up", NULL, &l));
	CHECK(!grid_parse("br", "right", NULL, &l));
	CHECK(!grid_parse("tr", "up", NULL, &l));
	CHECK(!grid_parse("xx", "right", NULL, &l));
	CHECK(!grid_parse("tl", "right", "snake", &l));
	CHECK(l.corner == GRID_TL && !l.vertical && !l.serpentine);
}

/* Names, packing and parsing agree for all sixteen layouts. */
static void
test_names_and_pack(void)
{
	struct grid_layout l, back;

	for (unsigned v = 0; v < 16; v++) {
		CHECK(grid_unpack((uint8_t)v, &l));
		CHECK(grid_pack(l) == v);
		CHECK(grid_parse(grid_corner_name(l), grid_way_name(l),
		    l.serpentine ? "serp" : NULL, &back));
		CHECK(grid_pack(back) == v);
	}
	CHECK(!grid_unpack(16, &l));
	CHECK(!grid_unpack(0xff, &l));
	CHECK(grid_pack(GRID_LAYOUT_DEFAULT) == 0);
}

int
main(void)
{
	T_RUN(test_each_position_once);
	T_RUN(test_corners_and_ways);
	T_RUN(test_serpentine);
	T_RUN(test_old_rotations);
	T_RUN(test_parse);
	T_RUN(test_names_and_pack);
	return (t_done());
}
