/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's 10BASE-T1S interface: the LAN8650/1 MAC-PHY on SPI, PLCA,
 * and a static IPv4 address on the ESP-IDF network stack, so that the
 * node answers ping. The interface can be stopped and started again, so
 * that the node leaves the bus while it stays powered.
 *
 * Frames of one EtherType can be taken below the network stack and
 * sent as whole Ethernet frames, for the lanes' IEEE 1722 packets.
 */

#ifndef T1S_H
#define T1S_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define T1S_MAC_LEN 6
/* Destination, source and EtherType. */
#define T1S_HDR_LEN 14
/* The shortest Ethernet frame, without its frame check sequence. */
#define T1S_MIN_LEN 60

/* Takes one whole Ethernet frame of len bytes, valid only during the call. */
typedef void t1s_frame_fn(const uint8_t *frame, size_t len);

void t1s_take(uint16_t ethertype, const uint8_t group[T1S_MAC_LEN],
    t1s_frame_fn *fn);
esp_err_t t1s_init(void (*on_link)(bool up));
esp_err_t t1s_stop(void);
esp_err_t t1s_start(void);
esp_err_t t1s_send(uint8_t *frame, size_t len);
esp_err_t t1s_mac(uint8_t mac[T1S_MAC_LEN]);

#endif /* T1S_H */
