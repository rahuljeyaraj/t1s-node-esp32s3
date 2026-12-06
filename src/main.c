/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's start-up. The whole pixel chain shows red, green and blue
 * as a self-test, then the 10BASE-T1S interface comes up. From then on
 * the ring shows the link: yellow when it is up, red when it is down, and
 * amber when the interface could not start. The console on the USB port
 * takes commands from then on.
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
#include "pixels.h"
#include "t1s.h"

#define SELFTEST_MS 300

static const char tag[] = "node";

static const struct rgb px_off = { 0, 0, 0 };
static const struct rgb px_red = { 255, 0, 0 };
static const struct rgb px_green = { 0, 255, 0 };
static const struct rgb px_blue = { 0, 0, 255 };
static const struct rgb px_amber = { 255, 96, 0 };
/* Less green than red: a WS2812's green looks brighter than its red. */
static const struct rgb px_yellow = { 255, 180, 0 };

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
ring(struct rgb c)
{
	pixels_fill(0, PIXELS_RING, c);
	show();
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
	ring(px_red);

	ESP_ERROR_CHECK(esp_netif_init());
	ESP_ERROR_CHECK(esp_event_loop_create_default());
	err = t1s_init(on_link);
	/* After the interface, so that the REPL's wait does not delay it. */
	cerr = console_start();
	if (cerr != ESP_OK)
		ESP_LOGE(tag, "console: %s", esp_err_to_name(cerr));
	if (err != ESP_OK) {
		ring(px_amber);
		return;
	}

	for (;;) {
		if (xTaskNotifyWait(0, 0, &up, portMAX_DELAY) == pdTRUE)
			ring(up != 0 ? px_yellow : px_red);
	}
}
