/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The two lanes. lanes.h describes the interface and docs/frames.md the
 * frames.
 *
 * The outgoing lane moves one column every lane_ms: a new colour enters
 * at the far edge, and the column that leaves at the CAN node's edge
 * goes out as LANE_T1S, for the CAN node to take in. The incoming lane
 * moves one column for each LANE_CAN, so it moves in step with the CAN
 * node's grid.
 *
 * Ported from the CAN node's lanes (can-node-rp2350, src/node.c, the
 * same author, Apache-2.0), so that both halves behave alike.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "frames.h"
#include "lanes.h"
#include "rgb.h"

/*
 * New colours keep away from red, the colour of the gateway's substitute
 * frame, so a red column always means a source went quiet. Hues are in
 * degrees; red is 0.
 */
#define HUE_FIRST 30  /* the lowest hue used */
#define HUE_SPAN  300 /* hues used: HUE_FIRST to HUE_FIRST + HUE_SPAN - 1 */
/* Two columns in a row differ by at least this much, so each stands out. */
#define HUE_MIN_STEP 45

static const struct rgb off = { 0, 0, 0 };

/* True once now has reached when; correct across the counter wrapping. */
bool
lanes_due(uint32_t now, uint32_t when)
{
	return ((int32_t)(now - when) >= 0);
}

/* The next time of a timer with this period; if the node fell behind,
 * one period from now, so missed steps are not made up in a burst. */
static uint32_t
next_time(uint32_t now, uint32_t when, uint32_t period)
{
	when += period;
	if (lanes_due(now, when))
		when = now + period;
	return (when);
}

/* xorshift32 (Marsaglia, "Xorshift RNGs", 2003). */
static uint32_t
rnd(struct lanes *l)
{
	uint32_t x;

	x = l->rng;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	l->rng = x;
	return (x);
}

/* A fully saturated colour of the given hue, 0 to 359 degrees. */
static struct rgb
hue_rgb(uint16_t hue)
{
	struct rgb c;
	uint8_t up, down;

	up = (uint8_t)((hue % 60) * 255 / 60);
	down = (uint8_t)(255 - up);
	switch (hue / 60) {
	case 0:
		c = (struct rgb) { 255, up, 0 };
		break;
	case 1:
		c = (struct rgb) { down, 255, 0 };
		break;
	case 2:
		c = (struct rgb) { 0, 255, up };
		break;
	case 3:
		c = (struct rgb) { 0, down, 255 };
		break;
	case 4:
		c = (struct rgb) { up, 0, 255 };
		break;
	default:
		c = (struct rgb) { 255, 0, down };
		break;
	}
	return (c);
}

/* The colour of the next new column of the outgoing lane. */
static struct rgb
new_colour(struct lanes *l)
{
	uint32_t step;

	step = HUE_MIN_STEP + rnd(l) % (HUE_SPAN - 2 * HUE_MIN_STEP + 1);
	l->out_hue = (uint16_t)(HUE_FIRST +
	    (l->out_hue - HUE_FIRST + step) % HUE_SPAN);
	return (hue_rgb(l->out_hue));
}

/* Moves a lane one column on and puts c at the entry edge. Returns the
 * column that left at the other edge. */
static struct rgb
shift_in(struct rgb lane[LANES_GRID], struct rgb c)
{
	struct rgb gone;

	gone = lane[LANES_GRID - 1];
	memmove(&lane[1], &lane[0], (LANES_GRID - 1) * sizeof(lane[0]));
	lane[0] = c;
	return (gone);
}

static void
clear(struct lanes *l)
{
	for (int i = 0; i < LANES_GRID; i++) {
		l->in[i] = off;
		l->out[i] = off;
	}
	l->in_seq_ok = false;
	l->sub = false;
	l->out_now = false;
}

/* Starts the lanes stopped. seed starts the random colours; any value. */
void
lanes_init(struct lanes *l, const struct lanes_conf *conf, uint32_t seed)
{
	memset(l, 0, sizeof(*l));
	l->conf = *conf;
	l->out_hue = HUE_FIRST;
	l->rng = seed != 0 ? seed : 1;
	clear(l);
	l->dirty = true;
}

static void
bad_frame(struct lanes *l)
{
	l->stats.bad++;
	l->events |= LANES_EV_BAD;
}

static void
lane_cmd(struct lanes *l, uint32_t now, const struct frame *f)
{
	bool run;

	if (f->len < LANE_CMD_LEN || f->data[0] > 1) {
		bad_frame(l);
		return;
	}
	l->stats.lane_cmds++;
	run = f->data[0] == 1;
	/* A repeated command changes nothing, so a sender may repeat it. */
	if (run == l->on)
		return;
	l->on = run;
	clear(l);
	l->next_out_ms = now;
	l->events |= run ? LANES_EV_ON : LANES_EV_OFF;
	l->dirty = true;
}

static void
lane_in(struct lanes *l, uint32_t now, const struct frame *f)
{
	struct rgb c;
	uint8_t seq;

	if (!l->on) {
		l->stats.lane_idle++;
		return;
	}
	if (f->len < LANE_LEN) {
		bad_frame(l);
		return;
	}
	c = (struct rgb) { f->data[LANE_RGB], f->data[LANE_RGB + 1],
		f->data[LANE_RGB + 2] };

	if ((f->data[LANE_FLAGS] & LANE_SUBSTITUTE) != 0) {
		/*
		 * The gateway sends its timeout frame once. The lane goes on
		 * filling with it, one column per lane_ms, as if the frames
		 * still came, until a real column arrives.
		 */
		l->stats.substitutes++;
		if (!l->sub)
			l->events |= LANES_EV_SUB_ON;
		l->sub = true;
		l->sub_rgb = c;
		l->next_sub_ms = now + l->conf.lane_ms;
		l->in_seq_ok = false;
		(void)shift_in(l->in, c);
		l->dirty = true;
		return;
	}

	if (l->sub) {
		l->sub = false;
		l->events |= LANES_EV_SUB_OFF;
	}
	seq = f->data[LANE_SEQ];
	if (l->in_seq_ok && seq != l->in_seq)
		l->stats.lane_lost += (uint8_t)(seq - l->in_seq);
	l->in_seq = (uint8_t)(seq + 1);
	l->in_seq_ok = true;
	l->stats.lane_in++;
	(void)shift_in(l->in, c);
	l->dirty = true;
}

/* Takes one frame from the bus, at time now in milliseconds. */
void
lanes_rx(struct lanes *l, uint32_t now, const struct frame *f)
{
	if (f->ext) {
		l->stats.other++;
		return;
	}
	switch (f->id) {
	case FRAME_LANE_CMD:
		lane_cmd(l, now, f);
		break;
	case FRAME_LANE_CAN:
		lane_in(l, now, f);
		break;
	default:
		l->stats.other++;
		break;
	}
}

/* Runs the timers of the outgoing lane and the substitute. */
void
lanes_tick(struct lanes *l, uint32_t now)
{
	if (!l->on)
		return;
	if (lanes_due(now, l->next_out_ms)) {
		l->next_out_ms = next_time(now, l->next_out_ms,
		    l->conf.lane_ms);
		l->out_rgb = shift_in(l->out, new_colour(l));
		l->out_now = true;
		l->dirty = true;
	}
	if (l->sub && lanes_due(now, l->next_sub_ms)) {
		l->next_sub_ms = next_time(now, l->next_sub_ms,
		    l->conf.lane_ms);
		(void)shift_in(l->in, l->sub_rgb);
		l->dirty = true;
	}
}

/*
 * Returns the milliseconds from now until lanes_tick() has work, or
 * UINT32_MAX while the lanes are stopped.
 */
uint32_t
lanes_wait(const struct lanes *l, uint32_t now)
{
	uint32_t when;

	if (!l->on)
		return (UINT32_MAX);
	when = l->next_out_ms;
	if (l->sub && (int32_t)(l->next_sub_ms - when) < 0)
		when = l->next_sub_ms;
	return (lanes_due(now, when) ? 0 : when - now);
}

/*
 * Hands out the next frame to send. Returns false when there is none.
 * Call it until it returns false after lanes_rx() and lanes_tick().
 */
bool
lanes_tx(struct lanes *l, struct frame *f)
{
	memset(f, 0, sizeof(*f));
	if (!l->out_now)
		return (false);
	l->out_now = false;
	f->id = FRAME_LANE_T1S;
	f->len = LANE_LEN;
	f->data[LANE_FLAGS] = 0;
	f->data[LANE_SEQ] = l->out_seq++;
	f->data[LANE_RGB] = l->out_rgb.r;
	f->data[LANE_RGB + 1] = l->out_rgb.g;
	f->data[LANE_RGB + 2] = l->out_rgb.b;
	l->stats.lane_out++;
	return (true);
}

/* Returns true once after the grid changed. */
bool
lanes_dirty(struct lanes *l)
{
	bool d;

	d = l->dirty;
	l->dirty = false;
	return (d);
}

/*
 * Fills in the grid, grid[y][x] with x from the left and y from the top
 * as the viewer sees it. The outgoing lane leaves at the CAN node's edge
 * and the incoming lane enters there, so the two run in opposite
 * directions: with the CAN node's grid on the right, the top lane runs
 * right and the bottom lane runs left.
 */
void
lanes_render(const struct lanes *l, struct rgb grid[LANES_GRID][LANES_GRID])
{
	int x_in, x_out;

	for (int y = 0; y < LANES_GRID; y++)
		for (int x = 0; x < LANES_GRID; x++)
			grid[y][x] = off;
	if (!l->on)
		return;
	for (int p = 0; p < LANES_GRID; p++) {
		x_in = l->conf.can_right ? LANES_GRID - 1 - p : p;
		x_out = LANES_GRID - 1 - x_in;
		for (int r = 0; r < LANES_ROWS; r++) {
			grid[r][x_out] = l->out[p];
			grid[LANES_GRID - LANES_ROWS + r][x_in] = l->in[p];
		}
	}
}

/* Returns the LANES_EV_ bits since the last call, and clears them. */
uint32_t
lanes_events(struct lanes *l)
{
	uint32_t ev;

	ev = l->events;
	l->events = 0;
	return (ev);
}
