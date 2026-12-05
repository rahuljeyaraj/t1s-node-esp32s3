/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's 10BASE-T1S interface: the LAN8650/1 MAC-PHY on SPI, PLCA,
 * and a static IPv4 address on the ESP-IDF network stack, so that the
 * node answers ping.
 */

#ifndef T1S_H
#define T1S_H

#include <stdbool.h>

#include "esp_err.h"

esp_err_t t1s_start(void (*on_link)(bool up));

#endif /* T1S_H */
