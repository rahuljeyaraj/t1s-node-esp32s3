/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The WS2812 chain: the ring first, then the grid, on one data line.
 * Colours go into a frame and pixels_show() sends the whole frame. Every
 * colour is scaled so that no channel goes above CONFIG_NODE_PX_RING_LEVEL
 * in the ring and CONFIG_NODE_PX_LEVEL in the grid.
 *
 * Safe to call from any task once pixels_start() has run: a mutex guards
 * the frame, so one task can set the ring while another sets the grid.
 * Each task shows the frame after its own changes.
 */

#ifndef PIXELS_H
#define PIXELS_H

#include <stdint.h>

#include "esp_err.h"
#include "sdkconfig.h"

#define PIXELS_RING CONFIG_NODE_PX_RING
#define PIXELS_GRID CONFIG_NODE_PX_GRID
#define PIXELS_N    (PIXELS_RING + PIXELS_GRID)

/* A colour, each channel 0 to 255 before scaling. */
struct rgb {
	uint8_t r;
	uint8_t g;
	uint8_t b;
};

esp_err_t pixels_start(void);
void pixels_set(int i, struct rgb c);
void pixels_fill(int first, int n, struct rgb c);
esp_err_t pixels_show(void);

#endif /* PIXELS_H */
