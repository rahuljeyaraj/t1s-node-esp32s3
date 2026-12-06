/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The lanes on the grid, on the bus: one task that runs the lanes
 * (lanes.h), takes their CAN frames out of IEEE 1722 packets from the
 * 10BASE-T1S interface, sends its own in packets of the same kind, and
 * shows the grid in the layout set from the console. It also shows the
 * patterns that make the grid's layout easy to see.
 *
 * Safe to call from any task once lanes_task_start() has run.
 */

#ifndef LANES_TASK_H
#define LANES_TASK_H

#include "esp_err.h"
#include "grid.h"

/* What the grid shows: the lanes, or a pattern. */
enum lanes_show {
	LANES_SHOW_LANES,
	/* The chain in its own order: its first pixel white, the rest of
	 * its first row red, the first pixel of its second row green. */
	LANES_SHOW_CHAIN,
	/* Through the layout: the top left pixel white, the rest of the
	 * top row red, the rest of the left column blue. */
	LANES_SHOW_CHECK,
};

void lanes_task_take(void);
esp_err_t lanes_task_start(void);
void lanes_task_show(enum lanes_show what);
struct grid_layout lanes_task_layout(void);
esp_err_t lanes_task_set_layout(struct grid_layout l);
void lanes_task_print(void);

#endif /* LANES_TASK_H */
