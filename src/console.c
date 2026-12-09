/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's console. See console.h.
 *
 * ESP-IDF's console (esp_console) reads command lines from the USB
 * Serial/JTAG controller in a task of its own, the REPL task, which runs
 * the commands. "help" lists them. The log goes to the same port.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "console.h"
#include "esp_console.h"
#include "esp_err.h"
#include "fill.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "grid.h"
#include "lanes.h"
#include "lanes_task.h"
#include "music_task.h"
#include "sdkconfig.h"
#include "t1s.h"

/* Time for the PHY to see a PLCA cycle before "plca" reads its status. */
#define PLCA_SETTLE_MS 100

/*
 * Turns the result of t1s_stop() or t1s_start() into the command's: 0 on
 * success, else 1 after a line that says why. state is what the
 * interface is already in when the command has nothing to do.
 */
static int
report(const char *cmd, const char *state, esp_err_t err)
{
	if (err == ESP_OK)
		return (0);
	if (err == ESP_ERR_INVALID_STATE)
		printf("%s: the interface did not start, or is %s already\n",
		    cmd, state);
	else
		printf("%s: %s\n", cmd, esp_err_to_name(err));
	return (1);
}

static int
cmd_stop(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	return (report("stop", "stopped", t1s_stop()));
}

static int
cmd_start(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	return (report("start", "running", t1s_start()));
}

static int
cmd_lanes(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	lanes_task_print();
	return (0);
}

static void
grid_print(const char *what, struct grid_layout l)
{
	printf("grid: %s %s %s%s\n", what, grid_corner_name(l),
	    grid_way_name(l), l.serpentine ? " serp" : "");
}

/*
 * grid rot [ccw | 180]
 *
 * Turns the picture a quarter turn clockwise, a quarter turn the other
 * way or a half turn, as the viewer sees it. The new layout is kept, and
 * the grid shows what it showed, turned.
 */
static int
cmd_grid_rot(int argc, char **argv)
{
	struct grid_layout l;
	unsigned turns;
	esp_err_t err;

	turns = 0;
	if (argc == 2)
		turns = 1;
	else if (argc == 3 && strcmp(argv[2], "180") == 0)
		turns = 2;
	else if (argc == 3 && strcmp(argv[2], "ccw") == 0)
		turns = 3;
	if (turns == 0) {
		printf(
		    "grid: rot turns the picture clockwise, rot ccw the other "
		    "way and rot 180 half round\n");
		return (1);
	}
	if (!grid_rotate(LANES_GRID, lanes_task_layout(), turns, &l)) {
		printf("grid: no layout shows that turn\n");
		return (1);
	}
	err = lanes_task_set_layout(l);
	grid_print("layout set to", l);
	if (err != ESP_OK) {
		printf("grid: not kept for the next start: %s\n",
		    esp_err_to_name(err));
		return (1);
	}
	return (0);
}

/*
 * grid               the chain pattern, and how to read it
 * grid <corner> <way> [serp]
 *                    sets the layout, keeps it, and shows the check
 * grid rot [ccw | 180]
 *                    turns the picture and keeps the layout
 * grid check         the check pattern with the layout in use
 * grid off           the lanes again
 */
static int
cmd_grid(int argc, char **argv)
{
	struct grid_layout l;
	esp_err_t err;

	if (argc >= 2 && strcmp(argv[1], "rot") == 0)
		return (cmd_grid_rot(argc, argv));
	if (argc == 1) {
		lanes_task_show(LANES_SHOW_CHAIN);
		grid_print("layout in use:", lanes_task_layout());
		printf(
		    "grid: the chain pattern. White is the chain's first "
		    "pixel, red the rest of its first row, green the first "
		    "pixel of its second row.\n"
		    "grid: type grid <corner of white: tl tr bl br> <way the "
		    "red runs: right left up down>, and serp if green is at "
		    "the end of the red row, not next to white.\n");
		return (0);
	}
	if (argc == 2 && strcmp(argv[1], "check") == 0) {
		lanes_task_show(LANES_SHOW_CHECK);
		grid_print("layout in use:", lanes_task_layout());
		printf("grid: right when white is at the top left, red runs "
		       "along the top and blue down the left side\n");
		return (0);
	}
	if (argc == 2 && strcmp(argv[1], "off") == 0) {
		lanes_task_show(LANES_SHOW_LANES);
		return (0);
	}
	if ((argc != 3 && argc != 4) ||
	    !grid_parse(argv[1], argv[2], argc == 4 ? argv[3] : NULL, &l)) {
		printf("grid: say the corner of white (tl tr bl br), the way "
		       "the red runs from it along an edge (right left up "
		       "down), and serp or nothing\n");
		return (1);
	}
	err = lanes_task_set_layout(l);
	lanes_task_show(LANES_SHOW_CHECK);
	grid_print("layout set to", l);
	if (err != ESP_OK) {
		printf("grid: not kept for the next start: %s\n",
		    esp_err_to_name(err));
		return (1);
	}
	printf("grid: right when white is at the top left, red runs along "
	       "the top and blue down the left side. grid off shows the "
	       "lanes again\n");
	return (0);
}

static void
plca_print(void)
{
	struct t1s_plca p;
	const char *from;
	esp_err_t err;

	err = t1s_plca_get(&p);
	from = p.kept ? "kept in flash" : "the setting PLCA node ID";
	if (p.id == T1S_PLCA_OFF) {
		printf("plca: off, CSMA/CD (%s)\n", from);
		return;
	}
	printf("plca: on, node ID %u (%s)", (unsigned)p.id, from);
	if (err != ESP_OK)
		printf(", PLCA status not read: %s\n", esp_err_to_name(err));
	else if (!p.status_known)
		printf(", the interface did not start\n");
	else if (p.beacons)
		printf(", BEACONs arrive\n");
	else
		printf(", no BEACONs: is the coordinator on?\n");
}

/*
 * plca               PLCA's state
 * plca on            PLCA with the setting's node ID; forgets a kept one
 * plca off           CSMA/CD, kept
 * plca <0..254>      PLCA with this node ID, kept
 */
static int
cmd_plca(int argc, char **argv)
{
	unsigned long id;
	char *end;
	esp_err_t err;

	if (argc == 1) {
		plca_print();
		return (0);
	}
	if (argc != 2) {
		printf("plca: say on, off or a node ID from 0 to 254\n");
		return (1);
	}
	if (strcmp(argv[1], "on") == 0) {
		if (CONFIG_NODE_PLCA_ID == T1S_PLCA_OFF) {
			printf(
			    "plca: the setting PLCA node ID is off; give the "
			    "node ID, for example plca 2\n");
			return (1);
		}
		err = t1s_plca_default();
	} else if (strcmp(argv[1], "off") == 0) {
		err = t1s_plca_set(T1S_PLCA_OFF);
	} else {
		id = strtoul(argv[1], &end, 10);
		if (end == argv[1] || *end != '\0' || id >= T1S_PLCA_OFF) {
			printf(
			    "plca: say on, off or a node ID from 0 to 254\n");
			return (1);
		}
		err = t1s_plca_set((uint8_t)id);
	}
	if (err == ESP_ERR_INVALID_STATE) {
		printf("plca: kept; the interface did not start, so it takes "
		       "the node ID at the next start\n");
		return (1);
	}
	if (err != ESP_OK) {
		printf("plca: %s\n", esp_err_to_name(err));
		return (1);
	}
	vTaskDelay(pdMS_TO_TICKS(PLCA_SETTLE_MS));
	plca_print();
	return (0);
}

static void
fill_print(void)
{
	struct fill_counts c;

	fill_get(&c);
	if (c.kbit_s == 0)
		printf("fill: off");
	else
		printf("fill: %lu kbit/s to %s:%d", (unsigned long)c.kbit_s,
		    CONFIG_NODE_FILL_IP, CONFIG_NODE_FILL_PORT);
	printf(", %lu sent, %lu refused\n", (unsigned long)c.sent,
	    (unsigned long)c.refused);
}

/*
 * fill               the filler's state and counts
 * fill <kbit/s>      send at this rate on the bus, 1 to FILL_MAX_KBIT
 * fill off           stop
 */
static int
cmd_fill(int argc, char **argv)
{
	unsigned long kbit;
	char *end;
	esp_err_t err;

	if (argc == 1) {
		fill_print();
		return (0);
	}
	if (argc != 2) {
		printf("fill: say off or a rate from 1 to %d kbit/s\n",
		    FILL_MAX_KBIT);
		return (1);
	}
	if (strcmp(argv[1], "off") == 0) {
		kbit = 0;
	} else {
		kbit = strtoul(argv[1], &end, 10);
		if (end == argv[1] || *end != '\0' || kbit == 0 ||
		    kbit > FILL_MAX_KBIT) {
			printf("fill: say off or a rate from 1 to %d kbit/s\n",
			    FILL_MAX_KBIT);
			return (1);
		}
	}
	err = fill_set((uint32_t)kbit);
	if (err != ESP_OK) {
		printf("fill: %s\n", esp_err_to_name(err));
		return (1);
	}
	fill_print();
	return (0);
}

/* Prints frames at rate as minutes and seconds. */
static void
print_mmss(uint32_t frames, uint32_t rate)
{
	uint32_t s = frames / rate;

	printf("%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void
music_print(void)
{
	struct music_counts c;
	const char *why;

	why = music_get(&c);
	if (why != NULL) {
		printf("music: no track; %s\n", why);
		return;
	}
	printf("music: %s, ", c.on ? "on" : "off");
	print_mmss(c.pos, c.track.rate);
	printf(" of ");
	print_mmss(c.track.frames, c.track.rate);
	printf(" at %lu Hz", (unsigned long)c.track.rate);
	if (c.on)
		printf(" to %s:%d", CONFIG_NODE_MUSIC_IP,
		    CONFIG_NODE_MUSIC_PORT);
	printf(", %lu sent, %lu refused, %lu stalls\n", (unsigned long)c.sent,
	    (unsigned long)c.refused, (unsigned long)c.stalls);
}

/*
 * music              the state and the counts
 * music on           the track from its beginning, again and again
 * music off          stop
 */
static int
cmd_music(int argc, char **argv)
{
	esp_err_t err;
	bool on;

	if (argc == 1) {
		music_print();
		return (0);
	}
	if (argc != 2 ||
	    (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0)) {
		printf("music: say on or off\n");
		return (1);
	}
	on = strcmp(argv[1], "on") == 0;
	err = music_set(on);
	if (err == ESP_ERR_NOT_FOUND) {
		music_print();
		return (1);
	}
	if (err != ESP_OK) {
		printf("music: %s\n", esp_err_to_name(err));
		return (1);
	}
	music_print();
	return (0);
}

static const esp_console_cmd_t cmds[] = {
	{
	    .command = "stop",
	    .help = "Stop the 10BASE-T1S interface: the node sends and takes "
		    "nothing on the bus, as if it were unplugged",
	    .func = cmd_stop,
	},
	{
	    .command = "start",
	    .help = "Start the 10BASE-T1S interface again",
	    .func = cmd_start,
	},
	{
	    .command = "lanes",
	    .help = "Print the lanes' state and the counts of their frames",
	    .func = cmd_lanes,
	},
	{
	    .command = "grid",
	    .hint = "[check | off | rot [ccw | 180] | <tl|tr|bl|br> "
		    "<right|left|up|down> [serp]]",
	    .help =
		"Show the grid's chain pattern, or set the grid's layout "
		"and keep it: the corner of the chain's first pixel, the "
		"way its first row runs, and serp if every second row runs "
		"back. rot turns the picture a quarter turn clockwise, rot "
		"ccw the other way and rot 180 half round, and keeps the "
		"layout. check shows the layout in use, off the lanes again",
	    .func = cmd_grid,
	},
	{
	    .command = "plca",
	    .hint = "[on | off | <0..254>]",
	    .help =
		"Show PLCA's state, or turn PLCA on with the setting's node "
		"ID, off (CSMA/CD), or on with another node ID. The node "
		"takes it at once and keeps it for the next start",
	    .func = cmd_plca,
	},
	{
	    .command = "fill",
	    .hint = "[off | <kbit/s>]",
	    .help = "Show the bus filler's state and counts, or send UDP "
		    "datagrams to the setting Filler address at this rate on "
		    "the bus, 1 to 10000 kbit/s, or stop",
	    .func = cmd_fill,
	},
	{
	    .command = "music",
	    .hint = "[on | off]",
	    .help = "Show the music's state and counts, or stream the track "
		    "in flash to the setting Music address from its "
		    "beginning, again and again, or stop",
	    .func = cmd_music,
	},
};

/*
 * Starts the REPL task on the USB Serial/JTAG controller with the
 * commands above. The REPL first asks the terminal whether it takes
 * escape sequences and waits up to 500 ms for the answer.
 *
 * Called once from app_main(). Returns ESP_OK or the error of the step
 * that failed.
 */
esp_err_t
console_start(void)
{
	esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
	esp_console_dev_usb_serial_jtag_config_t dev_cfg =
	    ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
	esp_console_repl_t *repl;
	esp_err_t err;

	repl_cfg.prompt = "node>";
	err = esp_console_new_repl_usb_serial_jtag(&dev_cfg, &repl_cfg, &repl);
	if (err != ESP_OK)
		return (err);
	for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
		err = esp_console_cmd_register(&cmds[i]);
		if (err != ESP_OK)
			return (err);
	}
	return (esp_console_start_repl(repl));
}
