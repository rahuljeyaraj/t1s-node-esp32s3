# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "acf.c" "console.c" "fill.c" "grid.c" "lanes.c" "lanes_task.c"
         "main.c" "music.c" "music_task.c" "pixels.c" "ring.c" "t1s.c"
         "udp.c"
    INCLUDE_DIRS "."
    REQUIRES bootloader_support console esp_driver_gpio esp_driver_rmt
             esp_driver_spi esp_eth esp_event esp_hw_support esp_netif
             esp_partition esp_timer lwip nvs_flash)
