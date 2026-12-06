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

#include <stdio.h>
#include <string.h>

#include "console.h"
#include "esp_console.h"
#include "esp_err.h"
#include "grid.h"
#include "lanes_task.h"
#include "t1s.h"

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
 * grid               the chain pattern, and how to read it
 * grid <corner> <way> [serp]
 *                    sets the layout, keeps it, and shows the check
 * grid check         the check pattern with the layout in use
 * grid off           the lanes again
 */
static int
cmd_grid(int argc, char **argv)
{
	struct grid_layout l;
	esp_err_t err;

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
	    .hint = "[check | off | <tl|tr|bl|br> <right|left|up|down> [serp]]",
	    .help = "Show the grid's chain pattern, or set the grid's layout "
		    "and keep it: the corner of the chain's first pixel, the "
		    "way its first row runs, and serp if every second row runs "
		    "back. check shows the layout in use, off the lanes again",
	    .func = cmd_grid,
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
