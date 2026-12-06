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
#include "sdkconfig.h"
#include "t1s.h"

#define T1S_SPI_HOST  SPI2_HOST
#define T1S_SPI_QUEUE 4
#define T1S_TYPE_OFF  12 /* the EtherType, after the two addresses */
/* The CONFIG_NODE_PLCA_ID that turns PLCA off. */
#define T1S_PLCA_OFF 255
/*
 * The wait after the pulse on RESET_N, before the first SPI transfer.
 * The chip does not answer on SPI until its reset is done, and TC6 and
 * the LAN8650/1 data sheet give no reset time, so the wait covers it
 * many times over.
 */
#define T1S_RESET_WAIT_MS 50

static const char tag[] = "t1s";

static void (*link_fn)(bool up);

/* The interface, set once t1s_init() has started it. */
static esp_eth_handle_t t1s_eth;
static uint8_t t1s_addr[T1S_MAC_LEN];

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
 * count. Bursts stay off.
 */
static esp_err_t
plca_setup(esp_eth_handle_t eth)
{
	bool on = CONFIG_NODE_PLCA_ID != T1S_PLCA_OFF;
	uint8_t id = CONFIG_NODE_PLCA_ID;
	uint8_t count = CONFIG_NODE_PLCA_COUNT;
	uint8_t to = CONFIG_NODE_PLCA_TO;
	uint8_t burst = 0;
	esp_err_t err;

	if (on) {
		err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_PLCA_ID, &id, "PLCA ID");
		if (err != ESP_OK)
			return (err);
		err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_PLCA_TOT, &to,
		    "PLCA TO timer");
		if (err != ESP_OK)
			return (err);
		err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_MAX_BURST_COUNT, &burst,
		    "PLCA burst");
		if (err != ESP_OK)
			return (err);
		if (id == 0) {
			err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_PLCA_NCNT,
			    &count, "PLCA node count");
			if (err != ESP_OK)
				return (err);
		}
	}
	err = phy_ioctl(eth, LAN86XX_ETH_CMD_S_EN_PLCA, &on, "PLCA enable");
	if (err != ESP_OK)
		return (err);
	if (on && id == 0)
		ESP_LOGI(tag, "PLCA coordinator, node ID 0, node count %u",
		    (unsigned)count);
	else if (on)
		ESP_LOGI(tag, "PLCA follower, node ID %u", (unsigned)id);
	else
		ESP_LOGI(tag, "PLCA off (CSMA/CD)");
	return (ESP_OK);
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

	err = esp_eth_ioctl(*ethp, ETH_CMD_S_MAC_ADDR, (void *)mac);
	if (err != ESP_OK)
		return (err);
	/*
	 * The MAC takes a multicast frame only if the group passes its hash
	 * filter (MAC_HRB and MAC_HRT).
	 */
	if (take_fn != NULL && (take_group[0] & 0x01) != 0) {
		err = esp_eth_ioctl(*ethp, ETH_CMD_ADD_MAC_FILTER, take_group);
		if (err != ESP_OK) {
			ESP_LOGE(tag, "multicast filter: %s",
			    esp_err_to_name(err));
			return (err);
		}
	}
	return (plca_setup(*ethp));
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
