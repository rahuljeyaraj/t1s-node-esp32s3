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

/*
 * Where the pixel drawn at x, y was shown before the picture turned
 * clockwise by turns quarter turns, on a grid of size by size.
 */
static void
before_turn(unsigned size, unsigned turns, unsigned x, unsigned y, unsigned *x0,
    unsigned *y0)
{
	const unsigned last = size - 1;

	switch (turns % 4) {
	case 1:
		*x0 = last - y;
		*y0 = x;
		break;
	case 2:
		*x0 = last - x;
		*y0 = last - y;
		break;
	case 3:
		*x0 = y;
		*y0 = last - x;
		break;
	default:
		*x0 = x;
		*y0 = y;
		break;
	}
}

/* True if r puts every pixel where l put it before the turn. */
static bool
turned(unsigned size, unsigned turns, struct grid_layout l,
    struct grid_layout r)
{
	unsigned x0, y0;

	for (unsigned y = 0; y < size; y++) {
		for (unsigned x = 0; x < size; x++) {
			before_turn(size, turns, x, y, &x0, &y0);
			if (grid_index(size, x, y, r) !=
			    grid_index(size, x0, y0, l))
				return (false);
		}
	}
	return (true);
}

/*
 * Every layout turns into one of the sixteen, on an odd and an even
 * grid, and the turned layout puts each pixel where the turn says.
 */
static void
test_rotate_all(void)
{
	const unsigned sizes[] = { 3, N };
	struct grid_layout l, r;

	for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
		for (unsigned v = 0; v < 16; v++) {
			CHECK(grid_unpack((uint8_t)v, &l));
			for (unsigned turns = 0; turns < 4; turns++) {
				r = GRID_LAYOUT_DEFAULT;
				CHECK(grid_rotate(sizes[s], l, turns, &r));
				CHECK(turned(sizes[s], turns, l, r));
				CHECK(r.serpentine == l.serpentine);
				if (turns == 0)
					CHECK(grid_pack(r) == v);
			}
		}
	}
}

/*
 * A clockwise turn, as the viewer sees it: with the grid's own layout,
 * the picture's top left lands at the top right, and its top right at
 * the bottom right.
 */
static void
test_rotate_as_seen(void)
{
	const struct grid_layout l = GRID_LAYOUT_DEFAULT;
	struct grid_layout r;

	CHECK(grid_rotate(N, l, 1, &r));
	CHECK(grid_index(N, 0, 0, r) == grid_index(N, N - 1, 0, l));
	CHECK(grid_index(N, N - 1, 0, r) == grid_index(N, N - 1, N - 1, l));
	CHECK(grid_index(N, 0, N - 1, r) == grid_index(N, 0, 0, l));
}

/* The layouts the console prints after a turn of "tl right". */
static void
test_rotate_names(void)
{
	struct grid_layout l, r;

	l = GRID_LAYOUT_DEFAULT;
	CHECK(grid_rotate(N, l, 1, &r));
	CHECK(strcmp(grid_corner_name(r), "bl") == 0);
	CHECK(strcmp(grid_way_name(r), "up") == 0);
	CHECK(grid_rotate(N, l, 2, &r));
	CHECK(strcmp(grid_corner_name(r), "br") == 0);
	CHECK(strcmp(grid_way_name(r), "left") == 0);
	CHECK(grid_rotate(N, l, 3, &r));
	CHECK(strcmp(grid_corner_name(r), "tr") == 0);
	CHECK(strcmp(grid_way_name(r), "down") == 0);
	CHECK(!r.serpentine);

	l = layout(GRID_TL, false, true);
	CHECK(grid_rotate(N, l, 1, &r));
	CHECK(strcmp(grid_corner_name(r), "bl") == 0);
	CHECK(strcmp(grid_way_name(r), "up") == 0);
	CHECK(r.serpentine);
}

/*
 * A clockwise turn and a counter-clockwise one cancel out, two clockwise
 * turns make a half turn, and four make no turn.
 */
static void
test_rotate_back(void)
{
	struct grid_layout l, a, b, c;

	for (unsigned v = 0; v < 16; v++) {
		CHECK(grid_unpack((uint8_t)v, &l));
		CHECK(grid_rotate(N, l, 1, &a));
		CHECK(grid_rotate(N, a, 3, &b));
		CHECK(grid_pack(b) == v);
		CHECK(grid_rotate(N, a, 1, &b));
		CHECK(grid_rotate(N, l, 2, &c));
		CHECK(grid_pack(b) == grid_pack(c));
		CHECK(grid_rotate(N, b, 1, &c));
		CHECK(grid_rotate(N, c, 1, &a));
		CHECK(grid_pack(a) == v);
	}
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
	T_RUN(test_rotate_all);
	T_RUN(test_rotate_as_seen);
	T_RUN(test_rotate_names);
	T_RUN(test_rotate_back);
	return (t_done());
}
