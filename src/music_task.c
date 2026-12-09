/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The music sender. See music_task.h.
 *
 * The first "music" on the console finds the track in the partition
 * music and maps it into the address space, so the sender reads it as
 * memory. "music on" then starts a task that sends a packet of
 * MUSIC_PACKET_MS every MUSIC_PACKET_MS, to the settings "Music address"
 * and "Music port". The task works out from the clock which packets are
 * due and sends them, every tick. The network stack refuses a packet
 * when the MAC-PHY has no room for it. Such a packet is counted and not
 * sent again: the music goes on, and music-rx counts the packet lost.
 * When the task was held up for more than MUSIC_STALL_US, it counts a
 * stall and goes on from there, rather than sending the music it missed
 * all at once, as tools/music-send.py of qnx-demo-app does.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "music.h"
#include "music_task.h"
#include "sdkconfig.h"

/* The partition that holds the track. */
#define MUSIC_PART "music"

/* Behind by more than this, the sender counts a stall. */
#define MUSIC_STALL_US 200000

/* Below the lanes and the ring, which then go first, and above the
 * bus filler. */
#define MUSIC_TASK_STACK 4096
#define MUSIC_TASK_PRIO	 4

static const char tag[] = "music";

/*
 * The track, its frames as mapped, and why there is none. Set by
 * track_load() in the console task before the sender's task starts, and
 * not changed after.
 */
static struct music_track track;
static const uint8_t *pcm;
static char why[128];

static TaskHandle_t music_task_h;

/*
 * Whether the music is on, a count of the starts, and the counts since
 * the last start. Under music_lock: the console sets them and reads them
 * while the task sends.
 */
static portMUX_TYPE music_lock = portMUX_INITIALIZER_UNLOCKED;
static bool music_on;
static uint32_t music_gen;
static uint32_t music_pos;
static uint32_t music_sent;
static uint32_t music_refused;
static uint32_t music_stalls;

/*
 * Finds the track and maps it, once. Returns ESP_OK, or
 * ESP_ERR_NOT_FOUND after it wrote into why why there is no track.
 */
static esp_err_t
track_load(void)
{
	const esp_partition_t *part;
	esp_partition_mmap_handle_t h;
	enum music_track_err e;
	struct music_track t;
	uint8_t hdr[MUSIC_TRACK_HDR];
	const void *p;
	esp_err_t err;

	if (track.rate != 0)
		return (ESP_OK);
	part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
	    ESP_PARTITION_SUBTYPE_ANY, MUSIC_PART);
	if (part == NULL) {
		snprintf(why, sizeof(why),
		    "the partition table has no partition %s; flash the "
		    "firmware again",
		    MUSIC_PART);
		return (ESP_ERR_NOT_FOUND);
	}
	err = esp_partition_read(part, 0, hdr, sizeof(hdr));
	if (err != ESP_OK) {
		snprintf(why, sizeof(why), "the partition %s was not read: %s",
		    MUSIC_PART, esp_err_to_name(err));
		return (ESP_ERR_NOT_FOUND);
	}
	e = music_track_parse(hdr, part->size, &t);
	if (e != MUSIC_TRACK_OK) {
		snprintf(why, sizeof(why), "the partition %s holds %s",
		    MUSIC_PART, music_track_err_name(e));
		return (ESP_ERR_NOT_FOUND);
	}
	err = esp_partition_mmap(part, 0,
	    MUSIC_TRACK_HDR + (size_t)t.frames * MUSIC_TRACK_FRAME,
	    ESP_PARTITION_MMAP_DATA, &p, &h);
	if (err != ESP_OK) {
		snprintf(why, sizeof(why), "the track was not mapped: %s",
		    esp_err_to_name(err));
		return (ESP_ERR_NOT_FOUND);
	}
	pcm = (const uint8_t *)p + MUSIC_TRACK_HDR;
	track = t;
	why[0] = '\0';
	ESP_LOGI(tag, "a track of %lu frames at %lu Hz",
	    (unsigned long)t.frames, (unsigned long)t.rate);
	return (ESP_OK);
}

/* A stream ID from 1 to 0xffff, not last. */
static uint16_t
new_id(uint16_t last)
{
	uint16_t id;

	do
		id = (uint16_t)(esp_random() % 0xffff + 1);
	while (id == last);
	return (id);
}

static void
music_task(void *arg)
{
	static uint8_t buf[MUSIC_PACKET_MAX];
	struct sockaddr_in to;
	uint64_t done = 0, due, stall;
	int64_t start_us = 0, now;
	uint32_t seq = 0, pos = 0, gen, gen_seen = 0;
	uint16_t id = 0, n;
	size_t len;
	bool on, playing = false, ok;
	int s = (int)(intptr_t)arg;

	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_port = htons(CONFIG_NODE_MUSIC_PORT);
	to.sin_addr.s_addr = inet_addr(CONFIG_NODE_MUSIC_IP);
	n = music_packet_frames(track.rate);
	stall = (uint64_t)track.rate * MUSIC_STALL_US / 1000000;
	for (;;) {
		taskENTER_CRITICAL(&music_lock);
		on = music_on;
		gen = music_gen;
		taskEXIT_CRITICAL(&music_lock);

		/* Stopped, or started again: end the stream. */
		if (playing && (!on || gen != gen_seen)) {
			len = music_packet_end(buf, id, seq, track.rate);
			(void)sendto(s, buf, len, 0, (struct sockaddr *)&to,
			    sizeof(to));
			playing = false;
		}
		if (!on) {
			ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
			continue;
		}
		if (!playing) {
			playing = true;
			gen_seen = gen;
			id = new_id(id);
			seq = 0;
			pos = 0;
			done = 0;
			start_us = esp_timer_get_time();
		}

		/* Every packet whose time has come is due. */
		now = esp_timer_get_time();
		due = (uint64_t)(now - start_us) * track.rate / 1000000;
		if (due > done + stall) {
			start_us = now - (int64_t)(done * 1000000 / track.rate);
			due = done;
			taskENTER_CRITICAL(&music_lock);
			if (music_gen == gen)
				music_stalls++;
			taskEXIT_CRITICAL(&music_lock);
		}
		while (done <= due) {
			len = music_packet(buf, id, seq, &track, pcm, pos, n);
			ok = sendto(s, buf, len, 0, (struct sockaddr *)&to,
				 sizeof(to)) == (int)len;
			seq++;
			pos = (pos + n) % track.frames;
			done += n;
			/* Counted only while the counts are this start's. */
			taskENTER_CRITICAL(&music_lock);
			if (music_gen == gen) {
				if (ok)
					music_sent++;
				else
					music_refused++;
				music_pos = pos;
			}
			taskEXIT_CRITICAL(&music_lock);
		}
		vTaskDelay(1);
	}
}

/* Opens the socket and starts the task. Called from music_set(). */
static esp_err_t
music_start(void)
{
	int s;

	if (inet_addr(CONFIG_NODE_MUSIC_IP) == INADDR_NONE) {
		ESP_LOGE(tag, "bad music address setting '%s'",
		    CONFIG_NODE_MUSIC_IP);
		return (ESP_ERR_INVALID_ARG);
	}
	s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s < 0) {
		ESP_LOGE(tag, "socket: errno %d", errno);
		return (ESP_FAIL);
	}
	if (xTaskCreate(music_task, "music", MUSIC_TASK_STACK,
		(void *)(intptr_t)s, MUSIC_TASK_PRIO,
		&music_task_h) != pdPASS) {
		close(s);
		return (ESP_ERR_NO_MEM);
	}
	return (ESP_OK);
}

/*
 * Starts the track from its beginning as a new stream, with the counts
 * from 0, or stops it with the stream's last packet and keeps the
 * counts. A start while the music is on ends the stream that plays.
 *
 * Called from the console task. Returns ESP_OK, ESP_ERR_NOT_FOUND when
 * there is no track (music_get() says why), ESP_ERR_INVALID_ARG for a
 * bad address setting, or the error of the socket or the task, which
 * the first start makes.
 */
esp_err_t
music_set(bool on)
{
	esp_err_t err;

	if (on) {
		err = track_load();
		if (err != ESP_OK)
			return (err);
		if (music_task_h == NULL) {
			err = music_start();
			if (err != ESP_OK)
				return (err);
		}
	}
	taskENTER_CRITICAL(&music_lock);
	music_on = on;
	if (on) {
		music_gen++;
		music_pos = 0;
		music_sent = 0;
		music_refused = 0;
		music_stalls = 0;
	}
	taskEXIT_CRITICAL(&music_lock);
	if (music_task_h != NULL)
		xTaskNotifyGive(music_task_h);
	if (on)
		ESP_LOGI(tag, "on, to %s:%d", CONFIG_NODE_MUSIC_IP,
		    CONFIG_NODE_MUSIC_PORT);
	else
		ESP_LOGI(tag, "off");
	return (ESP_OK);
}

/*
 * Fills *c with the state and the counts since the last start. Finds
 * the track first, if no call did yet. Returns NULL, or while there is
 * no track a line that says why.
 *
 * Called from the console task.
 */
const char *
music_get(struct music_counts *c)
{
	bool found;

	found = track_load() == ESP_OK;
	taskENTER_CRITICAL(&music_lock);
	c->on = music_on;
	c->pos = music_pos;
	c->sent = music_sent;
	c->refused = music_refused;
	c->stalls = music_stalls;
	taskEXIT_CRITICAL(&music_lock);
	c->track = track;
	return (found ? NULL : why);
}
