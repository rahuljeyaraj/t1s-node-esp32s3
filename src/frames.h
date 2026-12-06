/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The CAN frames of the lanes, which the node takes and sends inside
 * IEEE 1722 packets (acf.h). docs/frames.md describes each one. The
 * identifiers are those of the CAN node, can-node-rp2350, whose
 * docs/frames.md is the catalogue. All are classic CAN data frames with
 * 11-bit identifiers.
 *
 * Plain C, shared by the firmware and the host tests.
 */

#ifndef FRAMES_H
#define FRAMES_H

#include <stdbool.h>
#include <stdint.h>

/* Sent: the column leaving this node's grid, for the CAN node. */
#define FRAME_LANE_T1S 0x150
/* Taken: start or stop the lanes, from CAN through the gateway. */
#define FRAME_LANE_CMD 0x250
/* Taken: the column leaving the CAN node's grid, through the gateway. */
#define FRAME_LANE_CAN 0x350

/* LANE_CMD: byte 0 is 0 (stop) or 1 (run). */
#define LANE_CMD_LEN 1

/* LANE_T1S and LANE_CAN: flags, sequence number, colour. */
#define LANE_LEN   5
#define LANE_FLAGS 0
#define LANE_SEQ   1
#define LANE_RGB   2
/* Flag set only in the gateway's timeout frame: the source went quiet. */
#define LANE_SUBSTITUTE 0x01

/* The largest payload, that of a CAN FD frame. */
#define FRAME_MAX 64

/* The largest 11-bit and 29-bit identifiers. */
#define FRAME_SFF_MASK 0x7ffu
#define FRAME_EFF_MASK 0x1fffffffu

struct frame {
	uint32_t id;
	bool ext; /* 29-bit identifier */
	bool fd;  /* CAN FD frame */
	bool brs; /* CAN FD frame with bit rate switching */
	uint8_t len;
	uint8_t data[FRAME_MAX];
};

#endif /* FRAMES_H */
