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

#include "console.h"
#include "esp_console.h"
#include "esp_err.h"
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
