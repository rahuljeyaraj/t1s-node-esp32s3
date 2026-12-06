/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's console on the XIAO's USB port, with commands for tests on
 * the bus.
 */

#ifndef CONSOLE_H
#define CONSOLE_H

#include "esp_err.h"

esp_err_t console_start(void);

#endif /* CONSOLE_H */
