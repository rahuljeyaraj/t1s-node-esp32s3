/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The bus filler: the node sends UDP datagrams at a steady rate to an
 * address that no node takes, and keeps the bus busy. It is for tests of
 * how the other nodes fare next to a node that sends without pause, with
 * PLCA and without. The console's "fill" turns it on and off.
 */

#ifndef FILL_H
#define FILL_H

#include <stdint.h>

#include "esp_err.h"

/* The highest rate in kbit/s on the bus: the whole bus. */
#define FILL_MAX_KBIT 10000

/* The filler's state, from fill_get(). */
struct fill_counts {
	uint32_t kbit_s;  /* the rate on the bus, or 0 while off */
	uint32_t sent;	  /* datagrams the network stack took */
	uint32_t refused; /* datagrams it refused, mostly for lack of room */
};

esp_err_t fill_set(uint32_t kbit_s);
void fill_get(struct fill_counts *c);

#endif /* FILL_H */
