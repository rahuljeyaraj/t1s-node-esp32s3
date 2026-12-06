# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "console.c" "main.c" "pixels.c" "t1s.c"
    INCLUDE_DIRS "."
    REQUIRES console esp_driver_gpio esp_driver_rmt esp_driver_spi esp_eth
             esp_event esp_netif)
