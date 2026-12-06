/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/* A pixel's colour. Plain C, shared by the firmware and the host tests. */

#ifndef RGB_H
#define RGB_H

#include <stdint.h>

/* A colour, each channel 0 to 255 before scaling. */
struct rgb {
	uint8_t r;
	uint8_t g;
	uint8_t b;
};

#endif /* RGB_H */
