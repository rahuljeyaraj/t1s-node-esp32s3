/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's UDP port. See udp.h.
 *
 * One task owns the socket. It takes each message, does what it asks,
 * and answers it before it takes the next, so the answer says what the
 * ring shows once the chain has the new colour. While RING_SETs come, the
 * task logs one line a second about them, so a drag on a colour wheel
 * does not flood the log.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "pixels.h"
#include "ring.h"
#include "sdkconfig.h"
#include "udp.h"

/* Message types, byte 0 (docs/frames.md). */
#define MSG_RING_SET   1
#define MSG_RING_GET   2
#define MSG_RING_STATE 3

/* The shortest message of each type, and the longest the node reads. */
#define RING_SET_LEN   7
#define RING_GET_LEN   3
#define RING_STATE_LEN 7
#define MSG_MAX	       64

#define UDP_TASK_STACK 4096
#define UDP_TASK_PRIO  5
/* The receive timeout, so that the summary is logged once RING_SETs stop. */
#define UDP_WAIT_MS 100
/* RING_SETs are summed up over this long. */
#define SUMMARY_US (1000 * 1000)
#define US_PER_MS  1000

static const char tag[] = "udp";

/* The RING_SETs since the last summary line. */
struct summary {
	uint32_t n;
	int64_t first_us;
	int64_t last_us;
	int64_t gap_min_us;
	int64_t gap_max_us;
	int64_t show_max_us;
	uint16_t seq;
	struct rgb c;
	char from[INET_ADDRSTRLEN];
};

static struct summary sum;
static uint32_t bad;

static uint16_t
get_be16(const uint8_t *p)
{
	return ((uint16_t)(p[0] << 8 | p[1]));
}

/* Logs the summary of the RING_SETs since the last one, and clears it. */
static void
summary_log(void)
{
	if (sum.n == 1)
		ESP_LOGI(tag,
		    "1 colour from %s, shown in %lld us; #%u %02x%02x%02x",
		    sum.from, sum.show_max_us, (unsigned)sum.seq, sum.c.r,
		    sum.c.g, sum.c.b);
	else if (sum.n > 1)
		ESP_LOGI(tag,
		    "%lu colours from %s in %lld ms, %lld to %lld ms apart, "
		    "each shown within %lld us; newest #%u %02x%02x%02x",
		    (unsigned long)sum.n, sum.from,
		    (sum.last_us - sum.first_us) / US_PER_MS,
		    sum.gap_min_us / US_PER_MS, sum.gap_max_us / US_PER_MS,
		    sum.show_max_us, (unsigned)sum.seq, sum.c.r, sum.c.g,
		    sum.c.b);
	memset(&sum, 0, sizeof(sum));
}

/* Adds one RING_SET, which came at t_us and was shown at done_us. */
static void
summary_add(int64_t t_us, int64_t done_us, uint16_t seq, struct rgb c,
    const struct sockaddr_in *from)
{
	int64_t gap;

	if (sum.n == 0) {
		sum.first_us = t_us;
		sum.gap_min_us = INT64_MAX;
	} else {
		gap = t_us - sum.last_us;
		if (gap < sum.gap_min_us)
			sum.gap_min_us = gap;
		if (gap > sum.gap_max_us)
			sum.gap_max_us = gap;
	}
	sum.n++;
	sum.last_us = t_us;
	if (done_us - t_us > sum.show_max_us)
		sum.show_max_us = done_us - t_us;
	sum.seq = seq;
	sum.c = c;
	inet_ntoa_r(from->sin_addr, sum.from, sizeof(sum.from));
}

/* Sends RING_STATE for the message with sequence number seq to to. */
static void
answer(int s, uint16_t seq, const struct sockaddr_in *to)
{
	struct ring_state rs;
	uint8_t out[RING_STATE_LEN];

	rs = ring_get();
	out[0] = MSG_RING_STATE;
	out[1] = (uint8_t)(seq >> 8);
	out[2] = (uint8_t)seq;
	out[3] = (uint8_t)rs.shows;
	out[4] = rs.c.r;
	out[5] = rs.c.g;
	out[6] = rs.c.b;
	if (sendto(s, out, sizeof(out), 0, (const struct sockaddr *)to,
		sizeof(*to)) != (ssize_t)sizeof(out))
		ESP_LOGW(tag, "RING_STATE not sent: errno %d", errno);
}

/*
 * One message of len bytes from from, which came at t_us. A message that
 * is too short or has a value docs/frames.md does not allow is dropped
 * and counted, without an answer. Types this node does not know are
 * dropped too, so that a newer sender's messages do no harm.
 */
static void
handle(int s, const uint8_t *m, ssize_t len, const struct sockaddr_in *from,
    int64_t t_us)
{
	struct rgb c;
	char addr[INET_ADDRSTRLEN];
	uint16_t seq;

	if (len >= RING_SET_LEN && m[0] == MSG_RING_SET &&
	    (m[3] == RING_SHOWS_LINK || m[3] == RING_SHOWS_COLOUR)) {
		seq = get_be16(&m[1]);
		c.r = m[4];
		c.g = m[5];
		c.b = m[6];
		if (m[3] == RING_SHOWS_COLOUR) {
			ring_colour(c);
			summary_add(t_us, esp_timer_get_time(), seq, c, from);
		} else {
			ring_show_link();
			ESP_LOGI(tag, "RING_SET #%u: show the link",
			    (unsigned)seq);
		}
		answer(s, seq, from);
		return;
	}
	if (len >= RING_GET_LEN && m[0] == MSG_RING_GET) {
		answer(s, get_be16(&m[1]), from);
		return;
	}
	bad++;
	inet_ntoa_r(from->sin_addr, addr, sizeof(addr));
	ESP_LOGW(tag,
	    "dropped a message from %s: type %u, %d bytes (%lu so far)", addr,
	    len > 0 ? m[0] : 0u, (int)len, (unsigned long)bad);
}

/* The task: takes messages until the node stops. */
static void
udp_task(void *arg)
{
	struct sockaddr_in from;
	uint8_t m[MSG_MAX];
	socklen_t from_len;
	ssize_t len;
	int s = (int)(intptr_t)arg;

	for (;;) {
		from_len = sizeof(from);
		len = recvfrom(s, m, sizeof(m), 0, (struct sockaddr *)&from,
		    &from_len);
		if (len >= 0 && from_len >= (socklen_t)sizeof(from))
			handle(s, m, len, &from, esp_timer_get_time());
		else if (len < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
			ESP_LOGW(tag, "recvfrom: errno %d", errno);
		if (sum.n != 0 &&
		    esp_timer_get_time() - sum.first_us >= SUMMARY_US)
			summary_log();
	}
}

/*
 * Opens the socket on CONFIG_NODE_UDP_PORT, on every interface, and
 * starts the task that serves it. Called once from app_main(), after the
 * interface has started. Returns ESP_OK, or ESP_FAIL after a log line
 * that says why.
 */
esp_err_t
udp_start(void)
{
	struct sockaddr_in addr;
	struct timeval tv = { .tv_sec = 0, .tv_usec = UDP_WAIT_MS * 1000 };
	int s;

	s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s < 0) {
		ESP_LOGE(tag, "socket: errno %d", errno);
		return (ESP_FAIL);
	}
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(CONFIG_NODE_UDP_PORT);
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
		ESP_LOGE(tag, "bind to port %d: errno %d", CONFIG_NODE_UDP_PORT,
		    errno);
		goto out_close;
	}
	if (setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) {
		ESP_LOGE(tag, "receive timeout: errno %d", errno);
		goto out_close;
	}
	if (xTaskCreate(udp_task, "udp", UDP_TASK_STACK, (void *)(intptr_t)s,
		UDP_TASK_PRIO, NULL) != pdPASS) {
		ESP_LOGE(tag, "no memory for the task");
		goto out_close;
	}
	ESP_LOGI(tag, "listening on port %d", CONFIG_NODE_UDP_PORT);
	return (ESP_OK);

out_close:
	close(s);
	return (ESP_FAIL);
}
