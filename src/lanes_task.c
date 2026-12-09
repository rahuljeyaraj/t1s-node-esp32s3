/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The lanes on the grid, on the bus. See lanes_task.h.
 *
 * Packets come in the MAC driver's receive task (t1s_take()). It decodes
 * them and puts each CAN frame in a queue. The lanes task owns the lanes
 * and the grid's pixels: it waits on the queue until the next lane step
 * is due, feeds the frames to the lanes, sends what they hand back, and
 * shows the grid when it changed. The console asks it for a pattern
 * through the same queue, so only this task draws the grid.
 *
 * The grid's layout is kept in NVS, so it stays set across resets.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "acf.h"
#include "bootloader_random.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "frames.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "grid.h"
#include "lanes.h"
#include "lanes_task.h"
#include "nvs.h"
#include "pixels.h"
#include "sdkconfig.h"
#include "t1s.h"

#define TASK_STACK 4096
#define TASK_PRIO  5
/* Frames waiting for the task; a lane step brings two or three. */
#define QUEUE_LEN 16
/* The task wakes at least this often, also with the lanes stopped. */
#define WAIT_MAX_MS 1000
/* The low 16 bits of the NTSCF stream_id, as the gateway's default. */
#define STREAM_INDEX 1
#define US_PER_MS    1000

#define NVS_SPACE    "node"
#define NVS_GRID     "grid"

static const char tag[] = "lanes";

static const struct rgb px_off = { 0, 0, 0 };
static const struct rgb px_white = { 255, 255, 255 };
static const struct rgb px_red = { 255, 0, 0 };
static const struct rgb px_green = { 0, 255, 0 };
static const struct rgb px_blue = { 0, 0, 255 };

/*
 * One thing for the task: a frame from the bus, a pattern to show, or a
 * new layout to draw the grid with.
 */
struct item {
	bool is_frame;
	bool same_show; /* draw again what is shown */
	enum lanes_show show;
	struct frame f;
};

/* Counted in the receive task; read by the console. */
struct rx_stats {
	uint32_t pkts;	    /* IEEE 1722 packets */
	uint32_t bad;	    /* packets acf_decode() refused */
	uint32_t other_bus; /* frames with another can_bus_id */
	uint32_t full;	    /* frames dropped, the queue was full */
	struct acf_rx_stats acf;
};

static QueueHandle_t queue;
static StaticQueue_t queue_mem;
static uint8_t queue_buf[QUEUE_LEN * sizeof(struct item)];

static uint8_t dst[T1S_MAC_LEN]; /* the IEEE 1722 group */
static uint8_t src[T1S_MAC_LEN]; /* the node's own address */
static struct rx_stats rx;

/* Guards the fields below, between the task and the console. */
static SemaphoreHandle_t lock;
static StaticSemaphore_t lock_mem;
static struct lanes lanes;
static struct grid_layout layout = GRID_LAYOUT_DEFAULT;
static enum lanes_show showing = LANES_SHOW_LANES;
static struct acf_tx tx;
static uint32_t tx_sent;
static uint32_t tx_err;
static esp_err_t tx_last_err = ESP_OK;

static uint32_t
now_ms(void)
{
	return ((uint32_t)(esp_timer_get_time() / US_PER_MS));
}

/* Reads a MAC address written as six hex bytes with colons. */
static bool
mac_parse(const char *str, uint8_t *mac)
{
	unsigned int b[T1S_MAC_LEN];
	char extra;

	if (sscanf(str, "%x:%x:%x:%x:%x:%x%c", &b[0], &b[1], &b[2], &b[3],
		&b[4], &b[5], &extra) != T1S_MAC_LEN)
		return (false);
	for (int i = 0; i < T1S_MAC_LEN; i++) {
		if (b[i] > UINT8_MAX)
			return (false);
		mac[i] = (uint8_t)b[i];
	}
	return (true);
}

/* acf_decode()'s callback, in the receive task. */
static void
on_acf_frame(void *arg, uint8_t bus_id, const struct frame *f)
{
	struct item it;

	(void)arg;
	if (bus_id != CONFIG_NODE_ACF_BUS_ID) {
		rx.other_bus++;
		return;
	}
	memset(&it, 0, sizeof(it));
	it.is_frame = true;
	it.f = *f;
	if (xQueueSend(queue, &it, 0) != pdTRUE)
		rx.full++;
}

/* t1s_take()'s callback, in the receive task: one IEEE 1722 frame. */
static void
on_packet(const uint8_t *frame, size_t len)
{
	rx.pkts++;
	if (acf_decode(frame + T1S_HDR_LEN, len - T1S_HDR_LEN, on_acf_frame,
		NULL, &rx.acf) != ACF_OK)
		rx.bad++;
}

/* Sends one frame in one IEEE 1722 packet. Called with the lock held. */
static void
send(const struct frame *f)
{
	uint8_t pkt[T1S_HDR_LEN + ACF_PDU_MAX];
	size_t n, len;
	esp_err_t err;

	memcpy(pkt, dst, T1S_MAC_LEN);
	memcpy(pkt + T1S_MAC_LEN, src, T1S_MAC_LEN);
	pkt[2 * T1S_MAC_LEN] = (uint8_t)(ACF_ETHERTYPE >> 8);
	pkt[2 * T1S_MAC_LEN + 1] = (uint8_t)ACF_ETHERTYPE;
	n = acf_encode(&tx, f, pkt + T1S_HDR_LEN, sizeof(pkt) - T1S_HDR_LEN);
	if (n == 0) {
		tx_err++;
		tx_last_err = ESP_ERR_INVALID_ARG;
		return;
	}
	len = T1S_HDR_LEN + n;
	if (len < T1S_MIN_LEN) {
		memset(pkt + len, 0, T1S_MIN_LEN - len);
		len = T1S_MIN_LEN;
	}
	err = t1s_send(pkt, len);
	if (err == ESP_OK) {
		tx_sent++;
		return;
	}
	/* Logged once per run of the same error: a stopped interface fails
	 * every lane step. */
	if (err != tx_last_err)
		ESP_LOGW(tag, "LANE_T1S not sent: %s", esp_err_to_name(err));
	tx_err++;
	tx_last_err = err;
}

/* The grid pixel the viewer sees at column x and row y. */
static int
grid_pixel(unsigned x, unsigned y)
{
	return (PIXELS_RING + (int)grid_index(LANES_GRID, x, y, layout));
}

/* Draws what the grid shows now. Called with the lock held. */
static void
draw(void)
{
	struct rgb grid[LANES_GRID][LANES_GRID];
	esp_err_t err;

	pixels_fill(PIXELS_RING, PIXELS_GRID, px_off);
	switch (showing) {
	case LANES_SHOW_CHAIN:
		pixels_set(PIXELS_RING, px_white);
		pixels_fill(PIXELS_RING + 1, LANES_GRID - 1, px_red);
		pixels_set(PIXELS_RING + LANES_GRID, px_green);
		break;
	case LANES_SHOW_CHECK:
		for (unsigned i = 1; i < LANES_GRID; i++) {
			pixels_set(grid_pixel(i, 0), px_red);
			pixels_set(grid_pixel(0, i), px_blue);
		}
		pixels_set(grid_pixel(0, 0), px_white);
		break;
	default:
		lanes_render(&lanes, grid);
		for (unsigned y = 0; y < LANES_GRID; y++)
			for (unsigned x = 0; x < LANES_GRID; x++)
				pixels_set(grid_pixel(x, y), grid[y][x]);
		break;
	}
	err = pixels_show();
	if (err != ESP_OK)
		ESP_LOGW(tag, "pixels: %s", esp_err_to_name(err));
}

/* Logs what the lanes did. Called with the lock held. */
static void
log_events(void)
{
	uint32_t ev;

	ev = lanes_events(&lanes);
	if ((ev & LANES_EV_ON) != 0)
		ESP_LOGI(tag, "running");
	if ((ev & LANES_EV_OFF) != 0)
		ESP_LOGI(tag, "stopped");
	if ((ev & LANES_EV_SUB_ON) != 0)
		ESP_LOGI(tag,
		    "substitute from the gateway, filling with %02x%02x%02x",
		    lanes.sub_rgb.r, lanes.sub_rgb.g, lanes.sub_rgb.b);
	if ((ev & LANES_EV_SUB_OFF) != 0)
		ESP_LOGI(tag, "LANE_CAN flows again");
	if ((ev & LANES_EV_BAD) != 0)
		ESP_LOGW(tag,
		    "a frame of ours was too short or had a bad value "
		    "(%lu so far)",
		    (unsigned long)lanes.stats.bad);
}

static void
lanes_task(void *arg)
{
	struct item it;
	struct frame f;
	uint32_t now, wait;
	bool got, redraw;

	(void)arg;
	redraw = true;
	for (;;) {
		xSemaphoreTake(lock, portMAX_DELAY);
		wait = lanes_wait(&lanes, now_ms());
		xSemaphoreGive(lock);
		if (wait > WAIT_MAX_MS)
			wait = WAIT_MAX_MS;
		got = xQueueReceive(queue, &it, pdMS_TO_TICKS(wait)) == pdTRUE;

		xSemaphoreTake(lock, portMAX_DELAY);
		now = now_ms();
		if (got && it.is_frame)
			lanes_rx(&lanes, now, &it.f);
		else if (got) {
			if (!it.same_show)
				showing = it.show;
			redraw = true;
		}
		lanes_tick(&lanes, now);
		while (lanes_tx(&lanes, &f))
			send(&f);
		if (lanes_dirty(&lanes) && showing == LANES_SHOW_LANES)
			redraw = true;
		if (redraw)
			draw();
		redraw = false;
		log_events();
		xSemaphoreGive(lock);
	}
}

/*
 * Asks the 10BASE-T1S interface for the IEEE 1722 frames. Called once
 * from app_main(), before t1s_init().
 */
void
lanes_task_take(void)
{
	queue = xQueueCreateStatic(QUEUE_LEN, sizeof(struct item), queue_buf,
	    &queue_mem);
	if (!mac_parse(CONFIG_NODE_ACF_DST, dst)) {
		ESP_LOGE(tag, "bad destination setting '%s'",
		    CONFIG_NODE_ACF_DST);
		return;
	}
	t1s_take(ACF_ETHERTYPE, dst, on_packet);
}

/* Reads the grid's layout from NVS; the default when none is stored. */
static void
layout_load(void)
{
	nvs_handle_t h;
	uint8_t v;
	esp_err_t err;

	err = nvs_open(NVS_SPACE, NVS_READONLY, &h);
	if (err == ESP_OK) {
		err = nvs_get_u8(h, NVS_GRID, &v);
		nvs_close(h);
	}
	if (err == ESP_OK && grid_unpack(v, &layout))
		return;
	if (err != ESP_ERR_NVS_NOT_FOUND)
		ESP_LOGW(tag, "grid layout not read: %s", esp_err_to_name(err));
	layout = GRID_LAYOUT_DEFAULT;
}

/*
 * Starts the task with the lanes stopped and the grid dark. Called once
 * from app_main(), after t1s_init() succeeded and nvs_flash_init().
 * Returns ESP_OK, or ESP_FAIL after a log line that says why.
 */
esp_err_t
lanes_task_start(void)
{
	struct lanes_conf conf;
	uint64_t id;

	if (queue == NULL || t1s_mac(src) != ESP_OK) {
		ESP_LOGE(tag, "no 10BASE-T1S interface");
		return (ESP_FAIL);
	}
	lock = xSemaphoreCreateMutexStatic(&lock_mem);
	layout_load();
	id = 0;
	for (int i = 0; i < T1S_MAC_LEN; i++)
		id = id << 8 | src[i];
	tx.stream_id = id << 16 | STREAM_INDEX;
	tx.bus_id = CONFIG_NODE_ACF_BUS_ID;
	memset(&conf, 0, sizeof(conf));
	conf.lane_ms = CONFIG_NODE_LANE_MS;
#ifdef CONFIG_NODE_CAN_RIGHT
	conf.can_right = true;
#endif
	/*
	 * Without Wi-Fi or Bluetooth, esp_random() gives true random numbers
	 * only while the internal entropy source is on. The node uses no
	 * radio and no ADC, so it may turn the source on here. Each start
	 * then gives the waves another order of colours.
	 */
	bootloader_random_enable();
	conf.seed = esp_random();
	bootloader_random_disable();
	lanes_init(&lanes, &conf);
	if (xTaskCreate(lanes_task, "lanes", TASK_STACK, NULL, TASK_PRIO,
		NULL) != pdPASS) {
		ESP_LOGE(tag, "no memory for the task");
		return (ESP_FAIL);
	}
	ESP_LOGI(tag, "waiting for LANE_CMD; packets to %s, grid %s %s%s",
	    CONFIG_NODE_ACF_DST, grid_corner_name(layout),
	    grid_way_name(layout), layout.serpentine ? " serp" : "");
	return (ESP_OK);
}

/* Asks the task to draw the grid: what, or what it shows if same. */
static void
draw_later(bool same, enum lanes_show what)
{
	struct item it;

	if (queue == NULL)
		return;
	memset(&it, 0, sizeof(it));
	it.same_show = same;
	it.show = what;
	(void)xQueueSend(queue, &it, portMAX_DELAY);
}

/* Shows the lanes or a pattern on the grid. Called from any task. */
void
lanes_task_show(enum lanes_show what)
{
	draw_later(false, what);
}

/* The grid's layout in use. Called from any task. */
struct grid_layout
lanes_task_layout(void)
{
	struct grid_layout l;

	if (lock == NULL)
		return (layout);
	xSemaphoreTake(lock, portMAX_DELAY);
	l = layout;
	xSemaphoreGive(lock);
	return (l);
}

/*
 * Uses the layout l from now on, draws what the grid shows with it, and
 * stores it in NVS. Called from any task. Returns ESP_OK or the NVS
 * error; the layout is used either way.
 */
esp_err_t
lanes_task_set_layout(struct grid_layout l)
{
	nvs_handle_t h;
	esp_err_t err;

	if (lock != NULL)
		xSemaphoreTake(lock, portMAX_DELAY);
	layout = l;
	if (lock != NULL)
		xSemaphoreGive(lock);
	draw_later(true, LANES_SHOW_LANES);
	err = nvs_open(NVS_SPACE, NVS_READWRITE, &h);
	if (err != ESP_OK)
		return (err);
	err = nvs_set_u8(h, NVS_GRID, grid_pack(l));
	if (err == ESP_OK)
		err = nvs_commit(h);
	nvs_close(h);
	return (err);
}

/* Prints the lanes' state and counters, for the console's "lanes". */
void
lanes_task_print(void)
{
	struct lanes_stats st;
	struct rx_stats r;
	uint32_t sent, err;
	bool on, sub;

	if (lock == NULL) {
		printf("lanes: not started\n");
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	st = lanes.stats;
	on = lanes.on;
	sub = lanes.sub;
	sent = tx_sent;
	err = tx_err;
	xSemaphoreGive(lock);
	r = rx;

	printf("lanes %s%s, lane step %d ms\n", on ? "running" : "stopped",
	    sub ? " (substitute)" : "", CONFIG_NODE_LANE_MS);
	printf("in: LANE_CMD %lu, LANE_CAN %lu (lost %lu, while stopped %lu, "
	       "substitute %lu), bad %lu, other %lu\n",
	    (unsigned long)st.lane_cmds, (unsigned long)st.lane_in,
	    (unsigned long)st.lane_lost, (unsigned long)st.lane_idle,
	    (unsigned long)st.substitutes, (unsigned long)st.bad,
	    (unsigned long)st.other);
	printf("out: LANE_T1S %lu, sent %lu, not sent %lu\n",
	    (unsigned long)st.lane_out, (unsigned long)sent,
	    (unsigned long)err);
	printf("packets: %lu, bad %lu, other bus %lu, other types %lu, "
	       "remote %lu, queue full %lu\n",
	    (unsigned long)r.pkts, (unsigned long)r.bad,
	    (unsigned long)r.other_bus, (unsigned long)r.acf.unknown,
	    (unsigned long)r.acf.remote, (unsigned long)r.full);
}
