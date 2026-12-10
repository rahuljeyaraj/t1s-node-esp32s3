/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * What the ring shows. See ring.h.
 */

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pixels.h"
#include "ring.h"

static const char tag[] = "ring";

static const struct rgb px_red = { 255, 0, 0 };
static const struct rgb px_amber = { 255, 96, 0 };
/* Less green than red: a WS2812's green looks brighter than its red. */
static const struct rgb px_yellow = { 255, 180, 0 };

/*
 * Guards the fields below, and keeps the frame and the state in step:
 * a task holds it from choosing the colour until the chain has it.
 */
static SemaphoreHandle_t lock;
static StaticSemaphore_t lock_mem;
static enum ring_link link_now = RING_LINK_DOWN;
/* Dark from start-up on: a RING_SET lights the ring. */
static struct ring_state now = { RING_SHOWS_COLOUR, { 0, 0, 0 } };

/* Takes the lock, creating it at the first call. */
static void
ring_lock(void)
{
	/* The first call comes from app_main(), before any other task. */
	if (lock == NULL)
		lock = xSemaphoreCreateMutexStatic(&lock_mem);
	xSemaphoreTake(lock, portMAX_DELAY);
}

static struct rgb
link_colour(enum ring_link link)
{
	switch (link) {
	case RING_LINK_UP:
		return (px_yellow);
	case RING_LINK_FAILED:
		return (px_amber);
	default:
		return (px_red);
	}
}

/* Puts c on the ring and shows the frame. Called with the lock held. */
static void
put(enum ring_shows shows, struct rgb c)
{
	esp_err_t err;

	now.shows = shows;
	now.c = c;
	pixels_fill(0, PIXELS_RING, c);
	err = pixels_show();
	if (err != ESP_OK)
		ESP_LOGW(tag, "pixels: %s", esp_err_to_name(err));
}

/*
 * The link went up or down, or the interface did not start. A ring that
 * shows the link shows the change. A ring that shows a colour keeps it,
 * unless the interface did not start: then no RING_SET can come, so the
 * ring shows amber. Called from the main task.
 */
void
ring_link(enum ring_link link)
{
	ring_lock();
	link_now = link;
	if (now.shows == RING_SHOWS_LINK || link == RING_LINK_FAILED)
		put(RING_SHOWS_LINK, link_colour(link));
	xSemaphoreGive(lock);
}

/* Shows the link until a RING_SET sets a colour. Called from any task. */
void
ring_show_link(void)
{
	ring_lock();
	put(RING_SHOWS_LINK, link_colour(link_now));
	xSemaphoreGive(lock);
}

/*
 * Shows the colour c until the next RING_SET. Black turns the ring off.
 * Called from any task.
 */
void
ring_colour(struct rgb c)
{
	ring_lock();
	put(RING_SHOWS_COLOUR, c);
	xSemaphoreGive(lock);
}

/* Returns what the ring shows now. Called from any task. */
struct ring_state
ring_get(void)
{
	struct ring_state s;

	ring_lock();
	s = now;
	xSemaphoreGive(lock);
	return (s);
}
