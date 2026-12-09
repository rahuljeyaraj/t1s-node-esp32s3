/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The node's 10BASE-T1S interface. See t1s.h.
 *
 * The MAC-PHY needs a set-up time from CS_N going low to the first SCLK
 * edge (LAN8650/1 data sheet, SPI timing). The node gives the lan865x
 * component its own SPI functions, which drive chip select as a GPIO
 * and wait CONFIG_NODE_CS_SETUP_US before each transfer. The component
 * makes each OPEN Alliance TC6 transfer one SPI transaction, so chip
 * select frames each transfer as the protocol needs.
 *
 * Received frames reach the network stack through esp_eth's input path.
 * The node puts its own function there, which keeps the frames of one
 * EtherType (t1s_take()) and passes every other frame on to the stack.
 *
 * The PLCA node ID comes from the setting "PLCA node ID", unless the
 * console's "plca" stored another one in NVS. The PHY takes a new one at
 * once, so the node can leave and join PLCA while it runs.
 *
 * The lan865x component does not read the MAC-PHY's status registers,
 * so it does not see the chip stop sending. The node watches what the
 * component's transmit returns instead. When it refuses every frame for
 * lack of transmit credits for T1S_STALL_MS, or takes almost none of
 * many, a task pulses RESET_N and sets the chip up again, with the same
 * steps as at start-up.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_eth.h"
#include "esp_eth_mac_lan865x.h"
#include "esp_eth_phy_lan865x.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "t1s.h"

#define T1S_SPI_HOST  SPI2_HOST
#define T1S_SPI_QUEUE 4
#define T1S_TYPE_OFF  12 /* the EtherType, after the two addresses */
/* The PLCA node ID kept by the console, in the node's NVS namespace. */
#define T1S_NVS_SPACE "node"
#define T1S_NVS_PLCA  "plca_id"
/*
 * PLCA_STS, PLCA status, in MMD 31 at 0xCA03; bit 15, PST, is set while
 * the node sees the coordinator's BEACONs (OPEN Alliance TC14, LAN8650/1
 * data sheet 11.5.60). The PHY's MMD registers are reached through
 * MMDCTRL and MMDAD (IEEE 802.3 Clause 22, registers 13 and 14).
 */
#define T1S_MMD_MISC	 0x1f
#define T1S_PLCA_STS	 0xca03
#define T1S_PLCA_STS_PST 0x8000
#define T1S_MMDCTRL	 0x0d
#define T1S_MMDAD	 0x0e
#define T1S_MMDCTRL_DATA 0x4000 /* function: data, no post increment */
/*
 * The wait after the pulse on RESET_N, before the first SPI transfer.
 * The chip does not answer on SPI until its reset is done, and TC6 and
 * the LAN8650/1 data sheet give no reset time, so the wait covers it
 * many times over.
 */
#define T1S_RESET_WAIT_MS 50
/*
 * The stall watch. While the MAC-PHY waits for a busy bus, it holds its
 * frames and refuses new ones, so a short run of refused frames is
 * normal. A run of T1S_STALL_MS means the chip no longer sends. So does
 * a window of T1S_STALL_MS with at least T1S_STALL_REFUSED refused
 * frames and fewer than one in T1S_STALL_RATIO taken. A stalled chip
 * takes a frame now and then, which ends a run.
 */
#define T1S_STALL_MS	  2000
#define T1S_STALL_POLL_MS 500
#define T1S_STALL_REFUSED 100
#define T1S_STALL_RATIO	  100
#define T1S_STALL_STACK	  4096
#define T1S_STALL_PRIO	  5
/*
 * The wait between stopping the interface and the reset. When the
 * interface stops, the network stack takes its multicast groups out of
 * the MAC's filter over SPI. That takes a few milliseconds.
 */
#define T1S_STOP_WAIT_MS 100

static const char tag[] = "t1s";

static void (*link_fn)(bool up);

/* The interface, set once t1s_init() has started it. */
static esp_eth_handle_t t1s_eth;
static uint8_t t1s_addr[T1S_MAC_LEN];

/* The drivers under the interface, for the reset after a stall. */
static esp_eth_mac_t *t1s_mac_drv;
static esp_eth_phy_t *t1s_phy_drv;
/* The component's transmit, which t1s_transmit() calls. */
typedef esp_err_t mac_transmit_fn(esp_eth_mac_t *mac, uint8_t *buf,
    uint32_t len);
static mac_transmit_fn *mac_transmit;

/*
 * The refused frames since the last frame the chip took, and when the
 * first and the latest of them were refused. Under stall_lock: frames
 * come from the network stack's task and the lanes' task.
 */
static portMUX_TYPE stall_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t refused_n;
static TickType_t refused_first;
static TickType_t refused_last;
/* The frames taken and refused in the stall task's current window. */
static uint32_t win_taken;
static uint32_t win_refused;

/* The PLCA node ID in use, and whether it came from NVS. */
static uint8_t plca_id = CONFIG_NODE_PLCA_ID;
static bool plca_kept;

/* The frames t1s_take() asked for; set before t1s_init(), then read only. */
static uint16_t take_type;
static uint8_t take_group[T1S_MAC_LEN];
static t1s_frame_fn *take_fn;

/* The MAC-PHY on the SPI bus, with no hardware chip select. */
static spi_device_interface_config_t spi_dev = {
	.mode = 0,
	.clock_speed_hz = CONFIG_NODE_SPI_HZ,
	.spics_io_num = -1,
	.queue_size = T1S_SPI_QUEUE,
};

/* The context the component passes to the SPI functions below. */
struct cs_spi {
	spi_device_handle_t dev;
};

/*
 * eth_spi_custom_driver_config_t, init: makes the chip select pin an
 * output, high (not selected), and adds the MAC-PHY to the SPI bus.
 * Called by esp_eth_mac_new_lan865x(). Returns the context, or NULL.
 */
static void *
cs_spi_init(const void *arg)
{
	const spi_device_interface_config_t *dev = arg;
	gpio_config_t io = {
		.pin_bit_mask = 1ULL << CONFIG_NODE_PIN_SPI_CS,
		.mode = GPIO_MODE_OUTPUT,
	};
	struct cs_spi *s;

	s = calloc(1, sizeof(*s));
	if (s == NULL)
		return (NULL);
	/* Set the level first, so that the pin never drives low. */
	gpio_set_level(CONFIG_NODE_PIN_SPI_CS, 1);
	if (gpio_config(&io) != ESP_OK)
		goto out_free;
	if (spi_bus_add_device(T1S_SPI_HOST, dev, &s->dev) != ESP_OK)
		goto out_free;
	return (s);

out_free:
	free(s);
	return (NULL);
}

/* eth_spi_custom_driver_config_t, deinit. */
static esp_err_t
cs_spi_deinit(void *ctx)
{
	struct cs_spi *s = ctx;
	esp_err_t err;

	err = spi_bus_remove_device(s->dev);
	gpio_set_level(CONFIG_NODE_PIN_SPI_CS, 1);
	free(s);
	return (err);
}

/*
 * One full-duplex transfer of len bytes, framed by chip select. The
 * component holds its SPI lock around every call, so transfers never
 * overlap.
 */
static esp_err_t
cs_spi_xfer(struct cs_spi *s, void *rx, const void *tx, uint32_t len)
{
	spi_transaction_t t = {
		.length = 8 * len,
		.tx_buffer = tx,
		.rx_buffer = rx,
	};
	esp_err_t err;

	gpio_set_level(CONFIG_NODE_PIN_SPI_CS, 0);
	esp_rom_delay_us(CONFIG_NODE_CS_SETUP_US);
	err = spi_device_polling_transmit(s->dev, &t);
	gpio_set_level(CONFIG_NODE_PIN_SPI_CS, 1);
	return (err);
}

/*
 * eth_spi_custom_driver_config_t, read and write. TC6 has no separate
 * command or address phase. The component builds them into the data,
 * and a read sends its buffer while it receives into it.
 */
static esp_err_t
cs_spi_read(void *ctx, uint32_t cmd, uint32_t addr, void *data, uint32_t len)
{
	(void)cmd;
	(void)addr;
	return (cs_spi_xfer(ctx, data, data, len));
}

static esp_err_t
cs_spi_write(void *ctx, uint32_t cmd, uint32_t addr, const void *data,
    uint32_t len)
{
	(void)cmd;
	(void)addr;
	return (cs_spi_xfer(ctx, NULL, data, len));
}

/* Reads a MAC address written as six hex bytes with colons. */
static esp_err_t
mac_parse(const char *str, uint8_t *mac)
{
	unsigned int b[T1S_MAC_LEN];
	char extra;

	if (sscanf(str, "%x:%x:%x:%x:%x:%x%c", &b[0], &b[1], &b[2], &b[3],
		&b[4], &b[5], &extra) != T1S_MAC_LEN)
		return (ESP_ERR_INVALID_ARG);
	for (int i = 0; i < T1S_MAC_LEN; i++) {
		if (b[i] > UINT8_MAX)
			return (ESP_ERR_INVALID_ARG);
		mac[i] = (uint8_t)b[i];
	}
	return (ESP_OK);
}

static esp_err_t
phy_ioctl(esp_eth_handle_t eth, int cmd, void *arg, const char *what)
{
	esp_err_t err;

	err = esp_eth_ioctl(eth, (esp_eth_io_cmd_t)cmd, arg);
	if (err != ESP_OK)
		ESP_LOGE(tag, "%s: %s", what, esp_err_to_name(err));
	return (err);
}

/*
 * PLCA (lan86xx_common README): every node needs its own ID and the same
 * transmit opportunity timer. Only the coordinator, ID 0, uses the node
 * count. Bursts stay off. PLCA is turned off before its settings change,
 * so that it never runs with half of them. ID T1S_PLCA_OFF leaves it off.
 */
static esp_err_t
plca_setup(esp_eth_handle_t eth, uint8_t id)
{
	bool on = id != T1S_PLCA_OFF;
	bool off = false;
	uint8_t count = CONFIG_NODE_PLCA_COUNT;
	uint8_t to = CONFIG_NODE_PLCA_TO;
	uint8_t burst = 0;
	esp_err_t err;

	err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_EN_PLCA, &off, "PLCA enable");
	if (err != ESP_OK)
		return (err);
	if (!on) {
		ESP_LOGI(tag, "PLCA off (CSMA/CD)");
		return (ESP_OK);
	}
	err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_PLCA_ID, &id, "PLCA ID");
	if (err != ESP_OK)
		return (err);
	err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_PLCA_TOT, &to, "PLCA TO timer");
	if (err != ESP_OK)
		return (err);
	err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_MAX_BURST_COUNT, &burst,
	    "PLCA burst");
	if (err != ESP_OK)
		return (err);
	if (id == 0) {
		err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_PLCA_NCNT, &count,
		    "PLCA node count");
		if (err != ESP_OK)
			return (err);
	}
	err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_EN_PLCA, &on, "PLCA enable");
	if (err != ESP_OK)
		return (err);
	if (id == 0)
		ESP_LOGI(tag, "PLCA coordinator, node ID 0, node count %u",
		    (unsigned)count);
	else
		ESP_LOGI(tag, "PLCA follower, node ID %u", (unsigned)id);
	return (ESP_OK);
}

/*
 * The PLCA node ID to start with: the one the console kept in NVS, or the
 * setting "PLCA node ID". Called from t1s_init(), after nvs_flash_init().
 */
static void
plca_load(void)
{
	nvs_handle_t h;
	uint8_t v;
	esp_err_t err;

	err = nvs_open(T1S_NVS_SPACE, NVS_READONLY, &h);
	if (err == ESP_OK) {
		err = nvs_get_u8(h, T1S_NVS_PLCA, &v);
		nvs_close(h);
	}
	if (err == ESP_OK) {
		plca_id = v;
		plca_kept = true;
		return;
	}
	if (err != ESP_ERR_NVS_NOT_FOUND)
		ESP_LOGW(tag, "PLCA node ID not read: %s",
		    esp_err_to_name(err));
	plca_id = CONFIG_NODE_PLCA_ID;
	plca_kept = false;
}

/* Keeps id in NVS, or, with keep false, removes the one kept there. */
static esp_err_t
plca_store(uint8_t id, bool keep)
{
	nvs_handle_t h;
	esp_err_t err;

	err = nvs_open(T1S_NVS_SPACE, NVS_READWRITE, &h);
	if (err != ESP_OK)
		return (err);
	if (keep)
		err = nvs_set_u8(h, T1S_NVS_PLCA, id);
	else {
		err = nvs_erase_key(h, T1S_NVS_PLCA);
		if (err == ESP_ERR_NVS_NOT_FOUND)
			err = ESP_OK;
	}
	if (err == ESP_OK)
		err = nvs_commit(h);
	nvs_close(h);
	return (err);
}

/* Reads PHY register reg of MMD 31 through MMDCTRL and MMDAD. */
static esp_err_t
mmd_misc_read(esp_eth_handle_t eth, uint16_t reg, uint32_t *val)
{
	uint32_t v;
	esp_eth_phy_reg_rw_data_t rw = { .reg_value_p = &v };
	esp_err_t err;

	rw.reg_addr = T1S_MMDCTRL;
	v = T1S_MMD_MISC;
	err = esp_eth_ioctl(eth, ETH_CMD_WRITE_PHY_REG, &rw);
	if (err != ESP_OK)
		return (err);
	rw.reg_addr = T1S_MMDAD;
	v = reg;
	err = esp_eth_ioctl(eth, ETH_CMD_WRITE_PHY_REG, &rw);
	if (err != ESP_OK)
		return (err);
	rw.reg_addr = T1S_MMDCTRL;
	v = T1S_MMDCTRL_DATA | T1S_MMD_MISC;
	err = esp_eth_ioctl(eth, ETH_CMD_WRITE_PHY_REG, &rw);
	if (err != ESP_OK)
		return (err);
	rw.reg_addr = T1S_MMDAD;
	err = esp_eth_ioctl(eth, ETH_CMD_READ_PHY_REG, &rw);
	if (err == ESP_OK)
		*val = v;
	return (err);
}

/*
 * The MAC driver's transmit, in place of the component's: calls it and
 * keeps count of the frames refused for lack of transmit credits
 * (ESP_ERR_NO_MEM) since the last frame the chip took.
 */
static esp_err_t
t1s_transmit(esp_eth_mac_t *mac, uint8_t *buf, uint32_t len)
{
	esp_err_t err;

	err = mac_transmit(mac, buf, len);
	taskENTER_CRITICAL(&stall_lock);
	if (err == ESP_OK) {
		refused_n = 0;
		win_taken++;
	} else if (err == ESP_ERR_NO_MEM) {
		refused_last = xTaskGetTickCount();
		if (refused_n++ == 0)
			refused_first = refused_last;
		win_refused++;
	}
	taskEXIT_CRITICAL(&stall_lock);
	return (err);
}

/*
 * Gives the MAC-PHY MAC address mac, the multicast group of t1s_take()
 * and PLCA, after the driver set it up.
 */
static esp_err_t
chip_setup(esp_eth_handle_t eth, const uint8_t *mac)
{
	esp_err_t err;

	err = esp_eth_ioctl(eth, ETH_CMD_S_MAC_ADDR, (void *)mac);
	if (err != ESP_OK)
		return (err);
	/*
	 * The MAC takes a multicast frame only if the group passes its hash
	 * filter (MAC_HRB and MAC_HRT).
	 */
	if (take_fn != NULL && (take_group[0] & 0x01) != 0) {
		err = esp_eth_ioctl(eth, ETH_CMD_ADD_MAC_FILTER, take_group);
		if (err != ESP_OK) {
			ESP_LOGE(tag, "multicast filter: %s",
			    esp_err_to_name(err));
			return (err);
		}
	}
	return (plca_setup(eth, plca_id));
}

/*
 * Sets up the SPI bus and the MAC-PHY, with MAC address mac and PLCA.
 * *absent is set when the driver could not be installed, which is what
 * happens when no MAC-PHY answers on the bus.
 */
static esp_err_t
eth_setup(const uint8_t *mac, esp_eth_handle_t *ethp, bool *absent)
{
	spi_bus_config_t bus = {
		.mosi_io_num = CONFIG_NODE_PIN_SPI_MOSI,
		.miso_io_num = CONFIG_NODE_PIN_SPI_MISO,
		.sclk_io_num = CONFIG_NODE_PIN_SPI_SCLK,
		.quadwp_io_num = -1,
		.quadhd_io_num = -1,
	};
	eth_lan865x_config_t lan = ETH_LAN865X_DEFAULT_CONFIG(T1S_SPI_HOST,
	    &spi_dev);
	eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
	eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
	esp_eth_mac_t *mac_drv;
	esp_eth_phy_t *phy_drv;
	esp_eth_config_t eth_cfg;
	esp_err_t err;

	lan.int_gpio_num = CONFIG_NODE_PIN_INT;
	lan.custom_spi_driver.config = &spi_dev;
	lan.custom_spi_driver.init = cs_spi_init;
	lan.custom_spi_driver.deinit = cs_spi_deinit;
	lan.custom_spi_driver.read = cs_spi_read;
	lan.custom_spi_driver.write = cs_spi_write;
	/*
	 * esp_eth_driver_install() pulses RESET_N, then sets up the MAC over
	 * SPI. An ESP32 reset does not reset the MAC-PHY, so the pulse also
	 * clears whatever an earlier run set up.
	 */
	phy_cfg.reset_gpio_num = CONFIG_NODE_PIN_RST;
	phy_cfg.post_hw_reset_delay_ms = T1S_RESET_WAIT_MS;

	/* The component takes the MAC-PHY's interrupt through this service. */
	err = gpio_install_isr_service(0);
	if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
		return (err);
	err = spi_bus_initialize(T1S_SPI_HOST, &bus, SPI_DMA_CH_AUTO);
	if (err != ESP_OK)
		return (err);

	mac_drv = esp_eth_mac_new_lan865x(&lan, &mac_cfg);
	if (mac_drv == NULL)
		return (ESP_FAIL);
	phy_drv = esp_eth_phy_new_lan865x(&phy_cfg);
	if (phy_drv == NULL)
		return (ESP_FAIL);
	mac_transmit = mac_drv->transmit;
	mac_drv->transmit = t1s_transmit;
	eth_cfg = (esp_eth_config_t)ETH_DEFAULT_CONFIG(mac_drv, phy_drv);
	err = esp_eth_driver_install(&eth_cfg, ethp);
	if (err != ESP_OK) {
		/*
		 * The component's receive task polls the MAC-PHY whenever its
		 * interrupt line reads low. Without a MAC-PHY it would log an
		 * error every second. Deleting the MAC stops the task and
		 * frees the SPI device.
		 */
		mac_drv->del(mac_drv);
		phy_drv->del(phy_drv);
		spi_bus_free(T1S_SPI_HOST);
		*absent = true;
		return (err);
	}
	t1s_mac_drv = mac_drv;
	t1s_phy_drv = phy_drv;
	return (chip_setup(*ethp, mac));
}

/*
 * esp_eth's input path, in the MAC driver's receive task: a frame of
 * take_type goes to take_fn, every other frame to the network stack. The
 * receiver of the buffer frees it.
 */
static esp_err_t
t1s_input(esp_eth_handle_t eth, uint8_t *buf, uint32_t len, void *priv)
{
	(void)eth;
	if (take_fn != NULL && len >= T1S_HDR_LEN &&
	    (buf[T1S_TYPE_OFF] << 8 | buf[T1S_TYPE_OFF + 1]) == take_type) {
		take_fn(buf, len);
		free(buf);
		return (ESP_OK);
	}
	return (esp_netif_receive(priv, buf, len, NULL));
}

/* Attaches the interface to the network stack with a static address. */
static esp_err_t
netif_setup(esp_eth_handle_t eth)
{
	static esp_netif_ip_info_t ip;
	esp_netif_inherent_config_t base = ESP_NETIF_INHERENT_DEFAULT_ETH();
	esp_netif_config_t cfg = {
		.base = &base,
		.stack = ESP_NETIF_NETSTACK_DEFAULT_ETH,
	};
	esp_netif_t *netif;
	esp_err_t err;

	err = esp_netif_str_to_ip4(CONFIG_NODE_IP, &ip.ip);
	if (err == ESP_OK)
		err = esp_netif_str_to_ip4(CONFIG_NODE_NETMASK, &ip.netmask);
	if (err != ESP_OK) {
		ESP_LOGE(tag, "bad address setting '%s'/'%s'", CONFIG_NODE_IP,
		    CONFIG_NODE_NETMASK);
		return (err);
	}
	base.flags = (esp_netif_flags_t)(base.flags & ~ESP_NETIF_DHCP_CLIENT);
	base.ip_info = &ip;

	netif = esp_netif_new(&cfg);
	if (netif == NULL)
		return (ESP_FAIL);
	err = esp_netif_attach(netif, esp_eth_new_netif_glue(eth));
	if (err != ESP_OK || take_fn == NULL)
		return (err);
	/* After the attach, which set the path to the stack. */
	return (esp_eth_update_input_path(eth, t1s_input, netif));
}

/* ETH_EVENT handler, in the default event loop's task. */
static void
on_eth_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void)arg;
	(void)base;
	(void)data;
	switch (id) {
	case ETHERNET_EVENT_CONNECTED:
		ESP_LOGI(tag, "link up");
		link_fn(true);
		break;
	case ETHERNET_EVENT_DISCONNECTED:
		ESP_LOGW(tag, "link down");
		link_fn(false);
		break;
	default:
		break;
	}
}

/*
 * Returns true, with the number of refused frames in *n, when the chip
 * no longer sends: every frame the node tried to send over the last
 * T1S_STALL_MS or more was refused, or, with window_end, the window that
 * ends now holds T1S_STALL_REFUSED refused frames or more and fewer than
 * one in T1S_STALL_RATIO taken. window_end starts the next window. A
 * node with nothing to send is never taken as stalled.
 */
static bool
stall_seen(bool window_end, uint32_t *n)
{
	bool seen;

	taskENTER_CRITICAL(&stall_lock);
	*n = refused_n;
	seen = refused_n >= 2 &&
	    refused_last - refused_first >= pdMS_TO_TICKS(T1S_STALL_MS);
	if (window_end) {
		if (win_refused >= T1S_STALL_REFUSED &&
		    (uint64_t)win_taken * T1S_STALL_RATIO < win_refused) {
			seen = true;
			*n = win_refused;
		}
		win_taken = 0;
		win_refused = 0;
	}
	taskEXIT_CRITICAL(&stall_lock);
	return (seen);
}

static void
stall_clear(void)
{
	taskENTER_CRITICAL(&stall_lock);
	refused_n = 0;
	win_taken = 0;
	win_refused = 0;
	taskEXIT_CRITICAL(&stall_lock);
}

/*
 * Resets the MAC-PHY and sets it up again with the steps of start-up:
 * the pulse on RESET_N, the MAC and PHY drivers' set-up, then
 * chip_setup(). The interface is stopped meanwhile, so the link goes
 * down and comes up again.
 *
 * Returns ESP_OK, ESP_ERR_INVALID_STATE, doing nothing, when the
 * interface is stopped already (the console's "stop"), or the error of
 * the step that failed.
 */
static esp_err_t
chip_reset(void)
{
	esp_err_t err, start_err;

	err = esp_eth_stop(t1s_eth);
	stall_clear();
	if (err != ESP_OK)
		return (err);
	vTaskDelay(pdMS_TO_TICKS(T1S_STOP_WAIT_MS));
	err = t1s_phy_drv->reset_hw(t1s_phy_drv);
	if (err == ESP_OK)
		err = t1s_mac_drv->init(t1s_mac_drv);
	if (err == ESP_OK)
		err = t1s_phy_drv->init(t1s_phy_drv);
	if (err == ESP_OK)
		err = chip_setup(t1s_eth, t1s_addr);
	start_err = esp_eth_start(t1s_eth);
	return (err != ESP_OK ? err : start_err);
}

/*
 * The stall watch: resets the MAC-PHY when stall_seen(). A reset that
 * fails is tried again when the next frames are refused.
 */
static void
stall_task(void *arg)
{
	unsigned polls = 0;
	uint32_t n;
	bool window_end;
	esp_err_t err;

	(void)arg;
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(T1S_STALL_POLL_MS));
		window_end = ++polls * T1S_STALL_POLL_MS >= T1S_STALL_MS;
		if (window_end)
			polls = 0;
		if (!stall_seen(window_end, &n))
			continue;
		polls = 0;
		ESP_LOGW(tag, "MAC-PHY refused %lu frames: reset",
		    (unsigned long)n);
		err = chip_reset();
		if (err == ESP_OK)
			ESP_LOGI(tag, "the MAC-PHY is set up again");
		else if (err != ESP_ERR_INVALID_STATE)
			ESP_LOGE(tag, "MAC-PHY reset: %s",
			    esp_err_to_name(err));
	}
}

/*
 * Asks for the frames of EtherType ethertype: t1s_input() hands each to
 * fn, in the MAC driver's receive task, instead of to the network stack.
 * fn must not block. A multicast group lets frames to that address
 * through the MAC's filter; a unicast one is ignored.
 *
 * Called once, before t1s_init().
 */
void
t1s_take(uint16_t ethertype, const uint8_t group[T1S_MAC_LEN], t1s_frame_fn *fn)
{
	take_type = ethertype;
	memcpy(take_group, group, T1S_MAC_LEN);
	take_fn = fn;
}

/*
 * Brings up the interface with the settings in the "10BASE-T1S" menu.
 * on_link is called with the new state every time the link goes up or
 * down. It runs in the default event loop's task, so it must not block.
 *
 * Called once at start-up, after esp_netif_init() and
 * esp_event_loop_create_default(). Returns ESP_OK, ESP_ERR_NOT_FOUND
 * when no MAC-PHY answered on SPI (no Click, or a wiring fault), or the
 * error of the step that failed. Nothing is retried.
 */
esp_err_t
t1s_init(void (*on_link)(bool up))
{
	uint8_t mac[T1S_MAC_LEN];
	esp_eth_handle_t eth = NULL;
	bool absent = false;
	esp_err_t err;

	link_fn = on_link;
	err = mac_parse(CONFIG_NODE_MAC, mac);
	if (err != ESP_OK) {
		ESP_LOGE(tag, "bad MAC address setting '%s'", CONFIG_NODE_MAC);
		return (err);
	}
	plca_load();
	err = eth_setup(mac, &eth, &absent);
	if (err != ESP_OK) {
		if (absent) {
			ESP_LOGE(tag, "the MAC-PHY did not answer on SPI (%s)",
			    esp_err_to_name(err));
			return (ESP_ERR_NOT_FOUND);
		}
		ESP_LOGE(tag, "MAC-PHY set-up: %s", esp_err_to_name(err));
		return (err);
	}
	err = netif_setup(eth);
	if (err != ESP_OK) {
		ESP_LOGE(tag, "network interface: %s", esp_err_to_name(err));
		return (err);
	}
	err = esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID,
	    on_eth_event, NULL);
	if (err != ESP_OK) {
		ESP_LOGE(tag, "link events: %s", esp_err_to_name(err));
		return (err);
	}
	err = esp_eth_start(eth);
	if (err != ESP_OK) {
		ESP_LOGE(tag, "start: %s", esp_err_to_name(err));
		return (err);
	}
	memcpy(t1s_addr, mac, T1S_MAC_LEN);
	t1s_eth = eth;
	ESP_LOGI(tag, "up: %s, MAC %s", CONFIG_NODE_IP, CONFIG_NODE_MAC);
	/* The interface works without the watch, so its failure is logged. */
	if (xTaskCreate(stall_task, "t1s_stall", T1S_STALL_STACK, NULL,
		T1S_STALL_PRIO, NULL) != pdPASS)
		ESP_LOGE(tag, "no stall watch: out of memory");
	return (ESP_OK);
}

/*
 * Stops the interface. esp_eth_stop() takes the link down, which turns
 * the MAC's receiver and transmitter off: the node sends nothing on the
 * bus and takes nothing from it, as if it were unplugged. The MAC-PHY
 * keeps its settings and its PLCA node ID. on_link is called with false.
 *
 * Called from any task after t1s_init(). Returns ESP_ERR_INVALID_STATE
 * when the interface did not start or is stopped already.
 */
esp_err_t
t1s_stop(void)
{
	if (t1s_eth == NULL)
		return (ESP_ERR_INVALID_STATE);
	return (esp_eth_stop(t1s_eth));
}

/*
 * Starts the interface again after t1s_stop(). esp_eth_start() reads the
 * link at once; when it is up, the MAC's receiver and transmitter are
 * turned on and on_link is called with true.
 *
 * Called from any task. Returns ESP_ERR_INVALID_STATE when the interface
 * did not start or is running already.
 */
esp_err_t
t1s_start(void)
{
	if (t1s_eth == NULL)
		return (ESP_ERR_INVALID_STATE);
	return (esp_eth_start(t1s_eth));
}

/*
 * Sends one whole Ethernet frame of len bytes, at least T1S_MIN_LEN, its
 * addresses and EtherType included. The MAC driver serializes it with
 * the network stack's frames.
 *
 * Called from any task. Returns ESP_OK, ESP_ERR_INVALID_STATE when the
 * interface did not start, is stopped or its link is down, or the
 * driver's error.
 */
esp_err_t
t1s_send(uint8_t *frame, size_t len)
{
	if (t1s_eth == NULL)
		return (ESP_ERR_INVALID_STATE);
	return (esp_eth_transmit(t1s_eth, frame, len));
}

/*
 * Copies the node's MAC address to mac. Returns ESP_ERR_INVALID_STATE
 * when the interface did not start.
 */
esp_err_t
t1s_mac(uint8_t mac[T1S_MAC_LEN])
{
	if (t1s_eth == NULL)
		return (ESP_ERR_INVALID_STATE);
	memcpy(mac, t1s_addr, T1S_MAC_LEN);
	return (ESP_OK);
}

/*
 * Fills *p with the PLCA node ID in use, where it comes from and, while
 * PLCA is on, whether the coordinator's BEACONs arrive.
 *
 * Called from the console task. Returns ESP_OK, or the driver's error
 * when PLCA_STS could not be read; *p is filled in either case.
 */
esp_err_t
t1s_plca_get(struct t1s_plca *p)
{
	uint32_t sts;
	esp_err_t err = ESP_OK;

	p->id = plca_id;
	p->kept = plca_kept;
	p->status_known = false;
	p->beacons = false;
	if (t1s_eth == NULL || plca_id == T1S_PLCA_OFF)
		return (ESP_OK);
	err = mmd_misc_read(t1s_eth, T1S_PLCA_STS, &sts);
	if (err == ESP_OK) {
		p->status_known = true;
		p->beacons = (sts & T1S_PLCA_STS_PST) != 0;
	}
	return (err);
}

/*
 * Keeps PLCA node ID id in NVS and gives it to the PHY at once. ID
 * T1S_PLCA_OFF turns PLCA off: the node uses CSMA/CD.
 *
 * Called from the console task. Returns ESP_OK, the NVS error, which
 * leaves everything as it was, ESP_ERR_INVALID_STATE when the interface
 * did not start (the ID is used at the next start), or the driver's
 * error.
 */
esp_err_t
t1s_plca_set(uint8_t id)
{
	esp_err_t err;

	err = plca_store(id, true);
	if (err != ESP_OK)
		return (err);
	plca_id = id;
	plca_kept = true;
	if (t1s_eth == NULL)
		return (ESP_ERR_INVALID_STATE);
	return (plca_setup(t1s_eth, id));
}

/*
 * Forgets the PLCA node ID kept in NVS and goes back to the setting
 * "PLCA node ID", at once.
 *
 * Called from the console task. Returns what t1s_plca_set() does.
 */
esp_err_t
t1s_plca_default(void)
{
	esp_err_t err;

	err = plca_store(0, false);
	if (err != ESP_OK)
		return (err);
	plca_id = CONFIG_NODE_PLCA_ID;
	plca_kept = false;
	if (t1s_eth == NULL)
		return (ESP_ERR_INVALID_STATE);
	return (plca_setup(t1s_eth, plca_id));
}
