/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The WS2812 chain on one RMT channel, through Espressif's led_strip
 * component. See pixels.h.
 */

#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "led_strip.h"
#include "pixels.h"
#include "sdkconfig.h"

/* WS2812 bits are 1.25 us long. 10 MHz gives the RMT 0.1 us steps. */
#define PIXELS_RMT_HZ (10 * 1000 * 1000)
#define PIXELS_MAX    255

static led_strip_handle_t strip;
static struct rgb frame[PIXELS_N];
/* Guards frame and strip. */
static SemaphoreHandle_t lock;
static StaticSemaphore_t lock_mem;

/*
 * Scales one channel so that PIXELS_MAX becomes level. A channel that is
 * on stays at least 1, so a dim colour keeps its hue: at a low level the
 * faded edge of a yellow wave would otherwise lose its green and show red.
 */
static uint32_t
scale(uint8_t v, uint32_t level)
{
	uint32_t s;

	s = (v * level + PIXELS_MAX / 2) / PIXELS_MAX;
	if (s == 0 && v != 0)
		s = 1;
	return (s);
}

/*
 * Sets up the RMT channel for the chain and turns every pixel off.
 * Called once at start-up, before any other pixels_ function. Returns
 * ESP_OK or the led_strip error.
 */
esp_err_t
pixels_start(void)
{
	led_strip_config_t sc = {
		.strip_gpio_num = CONFIG_NODE_PIN_PIXELS,
		.max_leds = PIXELS_N,
		.led_model = LED_MODEL_WS2812,
		.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
	};
	led_strip_rmt_config_t rc = {
		.clk_src = RMT_CLK_SRC_DEFAULT,
		.resolution_hz = PIXELS_RMT_HZ,
	};
	esp_err_t err;

	/* Static memory: this cannot fail. */
	lock = xSemaphoreCreateMutexStatic(&lock_mem);
	err = led_strip_new_rmt_device(&sc, &rc, &strip);
	if (err != ESP_OK) {
		strip = NULL;
		return (err);
	}
	return (led_strip_clear(strip));
}

/* Sets pixel i in the frame. An index outside the chain is ignored. */
void
pixels_set(int i, struct rgb c)
{
	pixels_fill(i, 1, c);
}

/*
 * Sets n pixels in the frame, from pixel first on. Indexes outside the
 * chain are ignored.
 */
void
pixels_fill(int first, int n, struct rgb c)
{
	xSemaphoreTake(lock, portMAX_DELAY);
	for (int i = first; i < first + n; i++) {
		if (i >= 0 && i < PIXELS_N)
			frame[i] = c;
	}
	xSemaphoreGive(lock);
}

/*
 * Sends the frame to the chain, and returns when the chain has it.
 * Returns ESP_OK, ESP_ERR_INVALID_STATE when pixels_start() failed, or
 * the led_strip error.
 */
esp_err_t
pixels_show(void)
{
	uint32_t level;
	esp_err_t err;

	if (strip == NULL)
		return (ESP_ERR_INVALID_STATE);
	xSemaphoreTake(lock, portMAX_DELAY);
	for (int i = 0; i < PIXELS_N; i++) {
		level = CONFIG_NODE_PX_LEVEL;
		if (i < PIXELS_RING)
			level = CONFIG_NODE_PX_RING_LEVEL;
		err = led_strip_set_pixel(strip, i, scale(frame[i].r, level),
		    scale(frame[i].g, level), scale(frame[i].b, level));
		if (err != ESP_OK)
			goto out_unlock;
	}
	err = led_strip_refresh(strip);
out_unlock:
	xSemaphoreGive(lock);
	return (err);
}
