/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests of the lanes. They follow the CAN node's tests of its lanes
 * (can-node-rp2350, tests/test_node.c), with the rows swapped: here the
 * outgoing lane is on top and the incoming one below.
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "frames.h"
#include "lanes.h"
#include "t.h"

#define LANE_MS 125
#define T0	1000
/* Any fixed seed, so the tests see the same colours on every run. */
#define SEED 0x2f6b1a47u

static const struct rgb black = { 0, 0, 0 };
static const struct rgb red = { 255, 0, 0 };
static const struct rgb teal = { 0, 128, 128 };

static bool
same(struct rgb a, struct rgb b)
{
	return (a.r == b.r && a.g == b.g && a.b == b.b);
}

static void
start_seed(struct lanes *l, bool can_right, uint32_t seed)
{
	struct lanes_conf c;

	memset(&c, 0, sizeof(c));
	c.lane_ms = LANE_MS;
	c.can_right = can_right;
	c.seed = seed;
	lanes_init(l, &c);
	(void)lanes_events(l);
	(void)lanes_dirty(l);
}

static void
start(struct lanes *l, bool can_right)
{
	start_seed(l, can_right, SEED);
}

static struct frame
frame(uint32_t id, uint8_t len, const uint8_t *data)
{
	struct frame f;

	memset(&f, 0, sizeof(f));
	f.id = id;
	f.len = len;
	memcpy(f.data, data, len);
	return (f);
}

static void
lane_cmd(struct lanes *l, uint32_t now, uint8_t run)
{
	struct frame f;

	f = frame(FRAME_LANE_CMD, 1, &run);
	lanes_rx(l, now, &f);
}

static void
lane_can(struct lanes *l, uint32_t now, uint8_t flags, uint8_t seq,
    struct rgb c)
{
	const uint8_t d[] = { flags, seq, c.r, c.g, c.b };
	struct frame f;

	f = frame(FRAME_LANE_CAN, sizeof(d), d);
	lanes_rx(l, now, &f);
}

static bool
all_dark(const struct lanes *l)
{
	struct rgb grid[LANES_GRID][LANES_GRID];

	lanes_render(l, grid);
	for (int y = 0; y < LANES_GRID; y++)
		for (int x = 0; x < LANES_GRID; x++)
			if (!same(grid[y][x], black))
				return (false);
	return (true);
}

/* Stopped at start-up: nothing to send, the grid dark. */
static void
test_start_state(void)
{
	struct lanes l;
	struct frame f;

	start(&l, true);
	CHECK(!l.on);
	CHECK(lanes_wait(&l, T0) == UINT32_MAX);
	lanes_tick(&l, T0 + 10 * LANE_MS);
	CHECK(!lanes_tx(&l, &f));
	CHECK(all_dark(&l));
}

/* Columns from the CAN node do nothing while the lanes stand still. */
static void
test_lanes_still(void)
{
	struct lanes l;
	struct frame f;

	start(&l, true);
	lane_can(&l, T0, 0, 0, teal);
	lane_can(&l, T0, LANE_SUBSTITUTE, 0, red);
	CHECK(l.stats.lane_idle == 2);
	CHECK(!l.sub);
	lanes_tick(&l, T0 + LANE_MS);
	CHECK(!lanes_tx(&l, &f));
	CHECK(all_dark(&l));
}

/* Other frames are counted, not taken. */
static void
test_other_frames(void)
{
	const uint8_t d[] = { 1 };
	struct lanes l;
	struct frame f;

	start(&l, true);
	f = frame(FRAME_LANE_T1S, sizeof(d), d);
	lanes_rx(&l, T0, &f);
	f = frame(0x7f0, sizeof(d), d);
	lanes_rx(&l, T0, &f);
	f = frame(FRAME_LANE_CMD, sizeof(d), d);
	f.ext = true;
	lanes_rx(&l, T0, &f);
	CHECK(l.stats.other == 3);
	CHECK(!l.on);
}

/*
 * The waves' colours, as README.md lists them: green, cyan, blue, violet,
 * purple and yellow.
 */
static const struct rgb colours[] = {
	{ 0, 255, 0 },	 /* green */
	{ 0, 255, 255 }, /* cyan */
	{ 0, 0, 255 },	 /* blue */
	{ 96, 0, 255 },	 /* violet */
	{ 192, 0, 255 }, /* purple */
	{ 255, 200, 0 }, /* yellow */
};
#define COLOURS (int)(sizeof(colours) / sizeof(colours[0]))
/* The steps of test_lane_out(), eight waves. */
#define STEPS (8 * LANES_GRID)
/* The waves of test_wave_colours(), enough to see each colour often. */
#define WAVES 120

/* Column i of a wave: 255 * (0.5 - 0.5 * cos(2 pi (i + 0.5) / 8)). */
static unsigned
level(int i)
{
	const double pi = acos(-1.0);

	return ((unsigned)lround(
	    255.0 * (0.5 - 0.5 * cos(2.0 * pi * (i + 0.5) / LANES_GRID))));
}

static uint8_t
dim(uint8_t v, unsigned l)
{
	return ((uint8_t)((v * l + 127) / 255));
}

/*
 * The colour whose column i of a wave c is, an index into colours[], or
 * -1 if c is no such column.
 */
static int
colour_of(struct rgb c, int i)
{
	struct rgb k;
	unsigned l;

	l = level(i);
	for (int n = 0; n < COLOURS; n++) {
		k = colours[n];
		k = (struct rgb) { dim(k.r, l), dim(k.g, l), dim(k.b, l) };
		if (same(c, k))
			return (n);
	}
	return (-1);
}

/* The hue of c in degrees, 0 to 360; red is 0. */
static double
hue(struct rgb c)
{
	double r, g, b, max, min, h;

	r = c.r;
	g = c.g;
	b = c.b;
	max = fmax(r, fmax(g, b));
	min = fmin(r, fmin(g, b));
	if (max == min)
		return (0.0);
	if (max == r)
		h = 60.0 * (g - b) / (max - min);
	else if (max == g)
		h = 120.0 + 60.0 * (b - r) / (max - min);
	else
		h = 240.0 + 60.0 * (r - g) / (max - min);
	return (h < 0.0 ? h + 360.0 : h);
}

/* Red, orange or pink, below 45 or above 295 degrees: never in a wave. */
static bool
reddish(struct rgb c)
{
	return (hue(c) < 45.0 || hue(c) > 295.0);
}

/*
 * Each wave grows bright and fades over one grid's width: its brightest
 * channel follows the raised cosine, the same on both sides.
 */
static void
test_wave_shape(void)
{
	static const uint8_t want[] = { 10, 79, 176, 245, 245, 176, 79, 10 };
	struct lanes l;
	struct rgb c;
	uint8_t top;

	start(&l, true);
	lane_cmd(&l, T0, 1);
	for (int step = 0; step < 2 * LANES_GRID; step++) {
		lanes_tick(&l, T0 + (uint32_t)step * LANE_MS);
		c = l.out[0];
		top = c.r > c.g ? c.r : c.g;
		top = top > c.b ? top : c.b;
		CHECK(top == want[step % LANES_GRID]);
	}
}

/*
 * The outgoing lane: the next column of a wave enters at the far edge each
 * step, and the column leaving at the CAN node's edge goes out as
 * LANE_T1S, with the colour it had on the grid.
 */
static void
test_lane_out(void)
{
	struct rgb grid[LANES_GRID][LANES_GRID];
	struct rgb entered[STEPS];
	struct lanes l;
	struct frame f;
	uint32_t t;
	struct rgb c;
	int k, wave_k;

	start(&l, true);
	t = T0 + 10;
	lane_cmd(&l, t, 1);
	CHECK(l.on);
	CHECK(lanes_events(&l) == LANES_EV_ON);
	CHECK(lanes_wait(&l, t) == 0);

	wave_k = -1;
	for (int step = 0; step < STEPS; step++) {
		lanes_tick(&l, t + (uint32_t)step * LANE_MS);
		CHECK(lanes_wait(&l, t + (uint32_t)step * LANE_MS) == LANE_MS);
		entered[step] = l.out[0];
		/* Each wave is one colour, another than the wave before. */
		k = colour_of(entered[step], step % LANES_GRID);
		CHECK(k >= 0);
		if (step % LANES_GRID == 0)
			CHECK(k != wave_k);
		else
			CHECK(k == wave_k);
		wave_k = k;
		CHECK(!reddish(entered[step]));
		CHECK(lanes_tx(&l, &f));
		CHECK(f.id == FRAME_LANE_T1S);
		CHECK(f.len == LANE_LEN && !f.fd && !f.ext);
		CHECK(f.data[LANE_FLAGS] == 0);
		CHECK(f.data[LANE_SEQ] == step);
		c = (struct rgb) { f.data[LANE_RGB], f.data[LANE_RGB + 1],
			f.data[LANE_RGB + 2] };
		/* The lane starts empty, so the first columns out are dark. */
		if (step < LANES_GRID)
			CHECK(same(c, black));
		else
			CHECK(same(c, entered[step - LANES_GRID]));
		CHECK(!lanes_tx(&l, &f));
	}
	CHECK(l.stats.lane_out == STEPS);

	/* With the CAN node on the right, the outgoing lane enters on the
	 * left, in the top rows, and runs right. */
	lanes_render(&l, grid);
	for (int r = 0; r < LANES_ROWS; r++) {
		CHECK(same(grid[r][0], entered[STEPS - 1]));
		CHECK(
		    same(grid[r][LANES_GRID - 1], entered[STEPS - LANES_GRID]));
	}
	/* The middle rows and the incoming lane stay dark. */
	for (int y = LANES_ROWS; y < LANES_GRID; y++)
		for (int x = 0; x < LANES_GRID; x++)
			CHECK(same(grid[y][x], black));

	/* Started again, the lanes start with the first column of a wave. */
	lane_cmd(&l, t + STEPS * LANE_MS, 0);
	lane_cmd(&l, t + STEPS * LANE_MS, 1);
	lanes_tick(&l, t + STEPS * LANE_MS);
	CHECK(colour_of(l.out[0], 0) >= 0);
}

/* The colours of the first n waves of lanes started with seed. */
static void
wave_order(uint32_t seed, int k[], int n)
{
	struct lanes l;
	uint32_t t;

	start_seed(&l, true, seed);
	t = T0;
	lane_cmd(&l, t, 1);
	for (int w = 0; w < n; w++) {
		for (int i = 0; i < LANES_GRID; i++) {
			lanes_tick(&l, t);
			t += LANE_MS;
		}
		k[w] = colour_of(l.out[0], LANES_GRID - 1);
	}
}

/*
 * The waves take every colour, each about as often as the others, and
 * never the colour of the wave before.
 */
static void
test_wave_colours(void)
{
	int k[WAVES], seen[COLOURS];

	memset(seen, 0, sizeof(seen));
	wave_order(SEED, k, WAVES);
	for (int w = 0; w < WAVES; w++) {
		CHECK(k[w] >= 0);
		if (k[w] < 0)
			return;
		seen[k[w]]++;
		if (w > 0)
			CHECK(k[w] != k[w - 1]);
	}
	/* WAVES / COLOURS of each is the mean. Half of it is plenty. */
	for (int n = 0; n < COLOURS; n++)
		CHECK(seen[n] >= WAVES / COLOURS / 2);
}

/*
 * The seed decides the order: the same seed gives the same colours,
 * another seed other colours. A seed of 0 still gives random colours,
 * not the palette in turn.
 */
static void
test_seeds(void)
{
	enum { N = 16 };
	int a[N], b[N];
	bool in_turn;

	wave_order(SEED, a, N);
	wave_order(SEED, b, N);
	CHECK(memcmp(a, b, sizeof(a)) == 0);
	wave_order(SEED + 1, b, N);
	CHECK(memcmp(a, b, sizeof(a)) != 0);

	wave_order(0, a, N);
	in_turn = true;
	for (int w = 1; w < N; w++) {
		CHECK(a[w] >= 0 && a[w] != a[w - 1]);
		if (a[w] != (a[w - 1] + 1) % COLOURS)
			in_turn = false;
	}
	CHECK(!in_turn);
}

/*
 * Stopped and started again, the lanes never start with the colour of
 * the last wave, whether it was cut short or whole.
 */
static void
test_restart_colour(void)
{
	struct lanes l;
	uint32_t t;
	int last, k;

	for (uint32_t seed = 1; seed <= 20; seed++) {
		for (int n = 1; n <= LANES_GRID; n++) {
			start_seed(&l, true, seed);
			t = T0;
			lane_cmd(&l, t, 1);
			for (int i = 0; i < n; i++) {
				lanes_tick(&l, t);
				t += LANE_MS;
			}
			last = colour_of(l.out[0], n - 1);
			lane_cmd(&l, t, 0);
			lane_cmd(&l, t, 1);
			lanes_tick(&l, t);
			k = colour_of(l.out[0], 0);
			CHECK(last >= 0 && k >= 0);
			CHECK(k != last);
		}
	}
}

/* The incoming lane moves one column per LANE_CAN and counts gaps. */
static void
test_lane_in(void)
{
	struct rgb grid[LANES_GRID][LANES_GRID];
	const struct rgb a = { 0, 0, 255 }, b = { 0, 255, 0 };
	const int bottom = LANES_GRID - LANES_ROWS;
	struct lanes l;

	start(&l, true);
	lane_cmd(&l, T0, 1);
	lane_can(&l, T0 + 1, 0, 7, a);
	lane_can(&l, T0 + 2, 0, 8, b);
	CHECK(l.stats.lane_in == 2);
	CHECK(l.stats.lane_lost == 0);
	/* With the CAN node on the right, it enters there and runs left. */
	lanes_render(&l, grid);
	for (int r = bottom; r < LANES_GRID; r++) {
		CHECK(same(grid[r][LANES_GRID - 1], b));
		CHECK(same(grid[r][LANES_GRID - 2], a));
		CHECK(same(grid[r][LANES_GRID - 3], black));
	}
	/* Two columns missing. */
	lane_can(&l, T0 + 3, 0, 11, a);
	CHECK(l.stats.lane_lost == 2);
	/* The sequence number wraps. */
	lane_can(&l, T0 + 4, 0, 12, a);
	l.in_seq = 255;
	lane_can(&l, T0 + 5, 0, 255, a);
	lane_can(&l, T0 + 6, 0, 0, a);
	CHECK(l.stats.lane_lost == 2);

	/* With the CAN node on the left, the incoming lane enters there. */
	start(&l, false);
	lane_cmd(&l, T0, 1);
	lane_can(&l, T0 + 1, 0, 0, a);
	lanes_render(&l, grid);
	CHECK(same(grid[bottom][0], a));
	CHECK(same(grid[bottom][LANES_GRID - 1], black));
}

/* A column too short to read is bad, and is not taken. */
static void
test_lane_in_bad(void)
{
	const uint8_t d[] = { 0, 1, 2, 3 };
	struct lanes l;
	struct frame f;

	start(&l, true);
	lane_cmd(&l, T0, 1);
	(void)lanes_events(&l);
	f = frame(FRAME_LANE_CAN, sizeof(d), d);
	lanes_rx(&l, T0 + 1, &f);
	CHECK(l.stats.bad == 1);
	CHECK(l.stats.lane_in == 0);
	CHECK(lanes_events(&l) == LANES_EV_BAD);
}

/*
 * The gateway's substitute frame comes once; the lane goes on filling
 * with it each step until a real column comes.
 */
static void
test_substitute(void)
{
	const struct rgb a = { 0, 0, 255 };
	struct lanes l;
	uint32_t t;

	start(&l, true);
	t = T0;
	lane_cmd(&l, t, 1);
	lane_can(&l, t, 0, 0, a);
	(void)lanes_events(&l);

	t += 500;
	lane_can(&l, t, LANE_SUBSTITUTE, 0, red);
	CHECK(l.sub);
	CHECK(lanes_events(&l) == LANES_EV_SUB_ON);
	CHECK(same(l.in[0], red));
	CHECK(same(l.in[1], a));
	for (int step = 1; step < LANES_GRID; step++)
		lanes_tick(&l, t + (uint32_t)step * LANE_MS);
	for (int p = 0; p < LANES_GRID; p++)
		CHECK(same(l.in[p], red));
	CHECK(l.stats.substitutes == 1);
	CHECK(l.stats.lane_in == 1);

	/* A real column ends it; the red moves on with the next ones. */
	t += LANES_GRID * LANE_MS;
	lane_can(&l, t, 0, 40, a);
	CHECK(!l.sub);
	CHECK(lanes_events(&l) == LANES_EV_SUB_OFF);
	CHECK(same(l.in[0], a));
	CHECK(same(l.in[1], red));
	lanes_tick(&l, t + 4 * LANE_MS);
	CHECK(same(l.in[0], a));
	CHECK(same(l.in[2], red));
	/* The jump in sequence numbers across the gap is not a loss. */
	lane_can(&l, t + 5, 0, 41, a);
	CHECK(l.stats.lane_lost == 0);
}

/* lanes_wait() takes the substitute's timer when it is due first. */
static void
test_wait(void)
{
	struct lanes l;

	start(&l, true);
	lane_cmd(&l, T0, 1);
	lanes_tick(&l, T0);
	CHECK(lanes_wait(&l, T0) == LANE_MS);
	lane_can(&l, T0 + 50, LANE_SUBSTITUTE, 0, red);
	CHECK(lanes_wait(&l, T0 + 50) == LANE_MS - 50);
	lanes_tick(&l, T0 + LANE_MS);
	CHECK(lanes_wait(&l, T0 + LANE_MS) == 50);
	CHECK(lanes_wait(&l, T0 + 10 * LANE_MS) == 0);
}

/* Stop clears the grid and the frames; a repeated run changes nothing. */
static void
test_lane_cmd(void)
{
	const uint8_t bad[] = { 3 };
	struct lanes l;
	struct frame f;

	start(&l, true);
	lane_cmd(&l, T0, 1);
	lanes_tick(&l, T0);
	CHECK(lanes_tx(&l, &f));
	lane_can(&l, T0, 0, 0, teal);
	(void)lanes_events(&l);

	lane_cmd(&l, T0 + 1, 1);
	CHECK(same(l.in[0], teal));
	CHECK(lanes_events(&l) == 0);
	CHECK(l.stats.lane_cmds == 2);

	f = frame(FRAME_LANE_CMD, sizeof(bad), bad);
	lanes_rx(&l, T0 + 2, &f);
	CHECK(l.stats.bad == 1);
	CHECK(lanes_events(&l) == LANES_EV_BAD);
	CHECK(l.on);
	f = frame(FRAME_LANE_CMD, 0, bad);
	lanes_rx(&l, T0 + 2, &f);
	CHECK(l.stats.bad == 2);
	CHECK(lanes_events(&l) == LANES_EV_BAD);

	lanes_tick(&l, T0 + LANE_MS);
	lane_cmd(&l, T0 + LANE_MS, 0);
	CHECK(!l.on);
	CHECK(lanes_events(&l) == LANES_EV_OFF);
	/* The column made before the stop is not sent after it. */
	CHECK(!lanes_tx(&l, &f));
	lanes_tick(&l, T0 + 10 * LANE_MS);
	CHECK(!lanes_tx(&l, &f));
	CHECK(all_dark(&l));
}

/* A late tick does not make up the missed steps in a burst. */
static void
test_late_tick(void)
{
	struct lanes l;
	struct frame f;
	int n;

	start(&l, true);
	lane_cmd(&l, T0, 1);
	lanes_tick(&l, T0);
	(void)lanes_tx(&l, &f);
	lanes_tick(&l, T0 + 10 * LANE_MS);
	n = 0;
	while (lanes_tx(&l, &f))
		n++;
	CHECK(n == 1);
	CHECK(lanes_wait(&l, T0 + 10 * LANE_MS) == LANE_MS);
}

static void
test_due(void)
{
	CHECK(lanes_due(100, 100));
	CHECK(!lanes_due(99, 100));
	CHECK(lanes_due(5, 0xfffffff0u));
	CHECK(!lanes_due(0xfffffff0u, 5));
}

int
main(void)
{
	T_RUN(test_start_state);
	T_RUN(test_lanes_still);
	T_RUN(test_other_frames);
	T_RUN(test_wave_shape);
	T_RUN(test_lane_out);
	T_RUN(test_wave_colours);
	T_RUN(test_seeds);
	T_RUN(test_restart_colour);
	T_RUN(test_lane_in);
	T_RUN(test_lane_in_bad);
	T_RUN(test_substitute);
	T_RUN(test_wait);
	T_RUN(test_lane_cmd);
	T_RUN(test_late_tick);
	T_RUN(test_due);
	return (t_done());
}
