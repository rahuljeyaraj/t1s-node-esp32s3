/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's UDP port, for the ring's colour. RING_SET sets what the ring
 * shows, RING_GET asks for it, and the node answers both with RING_STATE
 * to the sender. docs/frames.md describes each byte.
 */

#ifndef UDP_H
#define UDP_H

#include "esp_err.h"

esp_err_t udp_start(void);

#endif /* UDP_H */
