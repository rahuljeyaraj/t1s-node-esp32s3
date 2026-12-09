/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The bus filler. See fill.h.
 *
 * A task sends datagrams of FILL_PAYLOAD bytes to the settings "Filler
 * address" and "Filler port". Each takes FILL_BUS_BYTES on the bus, its
 * headers, frame check sequence, preamble and gap included, as
 * tools/bus-fill.py of qnx-demo-app counts them. The task works out from
 * the clock how many are due for the rate and sends them, a few at a time
 * every tick. The network stack refuses a datagram when the MAC-PHY has
 * no room for it. Such a datagram is counted and not sent again, so the
 * filler sends as much of the rate as the bus takes.
 *
 * The address must resolve, and no node may take it. The Pi in
 * qnx-demo-app answers ARP for it with a MAC address that nobody has, so
 * every MAC-PHY on the bus drops the frames.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fill.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"

/* The UDP payload, and the bytes each datagram takes on the bus. */
#define FILL_PAYLOAD   1472
#define FILL_BUS_BYTES 1538
/* At most this many datagrams in one tick, after the task fell behind. */
#define FILL_BURST 8

/* Below the node's other tasks, which then go first. */
#define FILL_TASK_STACK 4096
#define FILL_TASK_PRIO	2

static const char tag[] = "fill";

static TaskHandle_t fill_task_h;

/*
 * The rate, a count of its changes, and the counts since the last
 * change. Under fill_lock: the console sets the rate and reads the
 * counts while the task sends.
 */
static portMUX_TYPE fill_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t fill_kbit;
static uint32_t fill_gen;
static uint32_t fill_sent;
static uint32_t fill_refused;

/* The datagrams due after us microseconds at kbit_s kbit/s on the bus. */
static uint64_t
due_after(int64_t us, uint32_t kbit_s)
{
	return ((uint64_t)us * kbit_s / (FILL_BUS_BYTES * 8ULL * 1000));
}

static void
fill_task(void *arg)
{
	static uint8_t payload[FILL_PAYLOAD];
	struct sockaddr_in to;
	uint64_t done = 0, due;
	int64_t start_us = 0;
	uint32_t kbit, gen, gen_seen;
	bool ok;
	int s = (int)(intptr_t)arg;

	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_port = htons(CONFIG_NODE_FILL_PORT);
	to.sin_addr.s_addr = inet_addr(CONFIG_NODE_FILL_IP);
	gen_seen = 0;
	for (;;) {
		taskENTER_CRITICAL(&fill_lock);
		kbit = fill_kbit;
		gen = fill_gen;
		taskEXIT_CRITICAL(&fill_lock);
		if (kbit == 0) {
			ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
			continue;
		}
		if (gen != gen_seen) {
			gen_seen = gen;
			start_us = esp_timer_get_time();
			done = 0;
		}
		due = due_after(esp_timer_get_time() - start_us, kbit);
		if (due > done + FILL_BURST)
			done = due - FILL_BURST;
		while (done < due) {
			ok = sendto(s, payload, sizeof(payload), 0,
				 (struct sockaddr *)&to,
				 sizeof(to)) == (int)sizeof(payload);
			/* Counted only while the counts are this rate's. */
			taskENTER_CRITICAL(&fill_lock);
			if (fill_gen == gen && ok)
				fill_sent++;
			else if (fill_gen == gen)
				fill_refused++;
			taskEXIT_CRITICAL(&fill_lock);
			done++;
		}
		vTaskDelay(1);
	}
}

/* Opens the socket and starts the task. Called from fill_set(). */
static esp_err_t
fill_start(void)
{
	int s;

	if (inet_addr(CONFIG_NODE_FILL_IP) == INADDR_NONE) {
		ESP_LOGE(tag, "bad filler address setting '%s'",
		    CONFIG_NODE_FILL_IP);
		return (ESP_ERR_INVALID_ARG);
	}
	s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s < 0) {
		ESP_LOGE(tag, "socket: errno %d", errno);
		return (ESP_FAIL);
	}
	if (xTaskCreate(fill_task, "fill", FILL_TASK_STACK, (void *)(intptr_t)s,
		FILL_TASK_PRIO, &fill_task_h) != pdPASS) {
		close(s);
		return (ESP_ERR_NO_MEM);
	}
	return (ESP_OK);
}

/*
 * Sends at kbit_s kbit/s on the bus from now on, 1 to FILL_MAX_KBIT, or
 * stops with 0. The counts start again from 0 at each call.
 *
 * Called from the console task. Returns ESP_OK, ESP_ERR_INVALID_ARG for
 * a rate out of range or a bad address setting, or the error of the
 * socket or the task, which the first call makes.
 */
esp_err_t
fill_set(uint32_t kbit_s)
{
	esp_err_t err;

	if (kbit_s > FILL_MAX_KBIT)
		return (ESP_ERR_INVALID_ARG);
	if (fill_task_h == NULL && kbit_s != 0) {
		err = fill_start();
		if (err != ESP_OK)
			return (err);
	}
	taskENTER_CRITICAL(&fill_lock);
	fill_kbit = kbit_s;
	fill_gen++;
	fill_sent = 0;
	fill_refused = 0;
	taskEXIT_CRITICAL(&fill_lock);
	if (fill_task_h != NULL)
		xTaskNotifyGive(fill_task_h);
	if (kbit_s != 0)
		ESP_LOGI(tag, "%lu kbit/s to %s:%d", (unsigned long)kbit_s,
		    CONFIG_NODE_FILL_IP, CONFIG_NODE_FILL_PORT);
	else
		ESP_LOGI(tag, "off");
	return (ESP_OK);
}

/* Fills *c with the rate and the counts since the last fill_set(). */
void
fill_get(struct fill_counts *c)
{
	taskENTER_CRITICAL(&fill_lock);
	c->kbit_s = fill_kbit;
	c->sent = fill_sent;
	c->refused = fill_refused;
	taskEXIT_CRITICAL(&fill_lock);
}
