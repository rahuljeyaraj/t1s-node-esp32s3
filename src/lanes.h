/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The two lanes on the grid, apart from the hardware. The grid is one
 * half of a strip of two grids side by side; the CAN node's grid is the
 * other half. The top rows carry the outgoing lane, from this node to the
 * CAN node, and the bottom rows the incoming lane, from the CAN node.
 * Each column that crosses from one grid to the other is one CAN frame,
 * which the gateway passes between the buses. docs/frames.md describes
 * the frames.
 *
 * The logic mirrors the CAN node's (can-node-rp2350, src/node.c): the
 * same frames, lane step, colours and substitute, with the lanes' rows
 * swapped. lanes_task.c feeds it frames and the time, sends the frames
 * it hands back and shows its grid. The host tests in tests/ run the
 * same code.
 *
 * Plain C99, shared by the firmware and the host tests.
 */

#ifndef LANES_H
#define LANES_H

#include <stdbool.h>
#include <stdint.h>

#include "frames.h"
#include "rgb.h"

/* The grid is LANES_GRID by LANES_GRID pixels. */
#define LANES_GRID 8
/* Rows of each lane: the outgoing lane on top, the incoming one below. */
#define LANES_ROWS 3

/* Events for the log, read and cleared with lanes_events(). */
#define LANES_EV_ON	 0x01 /* the lanes started */
#define LANES_EV_OFF	 0x02 /* the lanes stopped */
#define LANES_EV_SUB_ON	 0x04 /* the incoming lane fills with the substitute */
#define LANES_EV_SUB_OFF 0x08 /* the incoming lane flows again */
#define LANES_EV_BAD	 0x10 /* a frame of ours was too short or wrong */

struct lanes_conf {
	uint32_t lane_ms; /* time of one lane step */
	bool can_right;	  /* the CAN node's grid is right of this one */
	uint32_t seed;	  /* seeds the waves' random colours */
};

struct lanes_stats {
	uint32_t lane_cmds;   /* LANE_CMD frames taken */
	uint32_t lane_in;     /* LANE_CAN columns taken */
	uint32_t lane_lost;   /* LANE_CAN columns missing from the sequence */
	uint32_t lane_idle;   /* LANE_CAN frames while the lanes stood still */
	uint32_t substitutes; /* substitute frames taken */
	uint32_t lane_out;    /* LANE_T1S columns handed out to send */
	uint32_t bad;	      /* frames of ours too short or with a bad value */
	uint32_t other;	      /* frames with other identifiers */
};

struct lanes {
	struct lanes_conf conf;
	bool on;
	/*
	 * One colour per grid column in the order the columns flow: [0] is
	 * the column at the edge where they enter.
	 */
	struct rgb in[LANES_GRID];  /* from the CAN node */
	struct rgb out[LANES_GRID]; /* made here, to the CAN node */
	bool in_seq_ok;		    /* in_seq holds the next expected number */
	uint8_t in_seq;
	bool sub; /* filling the incoming lane with sub_rgb */
	struct rgb sub_rgb;
	uint32_t next_sub_ms;
	uint32_t next_out_ms;
	bool out_now;	    /* LANE_T1S is due, with out_rgb */
	struct rgb out_rgb; /* the column that left the grid */
	uint8_t out_seq;
	uint8_t out_wave; /* the colour of the wave that enters */
	uint8_t out_step; /* that wave's columns already in */
	uint32_t rand;	  /* picks the next wave's colour */

	struct lanes_stats stats;
	uint32_t events;
	bool dirty; /* the grid changed */
};

void lanes_init(struct lanes *l, const struct lanes_conf *conf);
void lanes_rx(struct lanes *l, uint32_t now, const struct frame *f);
void lanes_tick(struct lanes *l, uint32_t now);
uint32_t lanes_wait(const struct lanes *l, uint32_t now);
bool lanes_tx(struct lanes *l, struct frame *f);
bool lanes_dirty(struct lanes *l);
void lanes_render(const struct lanes *l,
    struct rgb grid[LANES_GRID][LANES_GRID]);
uint32_t lanes_events(struct lanes *l);
bool lanes_due(uint32_t now, uint32_t when);

#endif /* LANES_H */
