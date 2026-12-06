/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's start-up. The whole pixel chain shows red, green and blue
 * as a self-test, then the 10BASE-T1S interface comes up. From then on
 * the ring shows the link (ring.h), or a colour sent to the node's UDP
 * port, and the grid shows the lanes (lanes_task.h) once a LANE_CMD
 * starts them. The console on the USB port takes commands from then on.
 */

#include <stdbool.h>
#include <stdint.h>

#include "console.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lanes_task.h"
#include "nvs_flash.h"
#include "pixels.h"
#include "ring.h"
#include "t1s.h"
#include "udp.h"

#define SELFTEST_MS 300

static const char tag[] = "node";

static const struct rgb px_off = { 0, 0, 0 };
static const struct rgb px_red = { 255, 0, 0 };
static const struct rgb px_green = { 0, 255, 0 };
static const struct rgb px_blue = { 0, 0, 255 };

static TaskHandle_t main_task;

/* t1s_init()'s link callback: hands the new state to the main task. */
static void
on_link(bool up)
{
	xTaskNotify(main_task, up ? 1 : 0, eSetValueWithOverwrite);
}

static void
show(void)
{
	esp_err_t err;

	err = pixels_show();
	if (err != ESP_OK)
		ESP_LOGW(tag, "pixels: %s", esp_err_to_name(err));
}

static void
selftest(void)
{
	const struct rgb steps[] = { px_red, px_green, px_blue };

	for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
		pixels_fill(0, PIXELS_N, steps[i]);
		show();
		vTaskDelay(pdMS_TO_TICKS(SELFTEST_MS));
	}
	pixels_fill(0, PIXELS_N, px_off);
	show();
}

void
app_main(void)
{
	uint32_t up;
	esp_err_t cerr, err;

	main_task = xTaskGetCurrentTaskHandle();

	err = pixels_start();
	if (err != ESP_OK)
		ESP_LOGE(tag, "pixels: %s", esp_err_to_name(err));
	selftest();
	ring_link(RING_LINK_DOWN);

	/* The grid's layout is kept in NVS. A full or older NVS partition
	 * is erased and started afresh, as ESP-IDF's examples do. */
	err = nvs_flash_init();
	if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
	    err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		ESP_ERROR_CHECK(nvs_flash_erase());
		err = nvs_flash_init();
	}
	if (err != ESP_OK)
		ESP_LOGE(tag, "nvs: %s", esp_err_to_name(err));

	ESP_ERROR_CHECK(esp_netif_init());
	ESP_ERROR_CHECK(esp_event_loop_create_default());
	lanes_task_take();
	err = t1s_init(on_link);
	if (err == ESP_OK && udp_start() != ESP_OK)
		ESP_LOGE(tag, "the ring takes no colours over UDP");
	if (err == ESP_OK && lanes_task_start() != ESP_OK)
		ESP_LOGE(tag, "the grid shows no lanes");
	/* After the interface, so that the REPL's wait does not delay it. */
	cerr = console_start();
	if (cerr != ESP_OK)
		ESP_LOGE(tag, "console: %s", esp_err_to_name(cerr));
	if (err != ESP_OK) {
		ring_link(RING_LINK_FAILED);
		return;
	}

	for (;;) {
		if (xTaskNotifyWait(0, 0, &up, portMAX_DELAY) == pdTRUE)
			ring_link(up != 0 ? RING_LINK_UP : RING_LINK_DOWN);
	}
}
