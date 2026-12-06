<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# t1s-node-esp32s3

Firmware for a 10BASE-T1S node built from a Seeed Studio XIAO ESP32S3,
a MikroElektronika Two-Wire ETH Click and a chain of WS2812 pixels. The
node joins a 10BASE-T1S bus with PLCA and a static IPv4 address, so the
other nodes can ping it. The pixel chain is a ring followed by a grid.
The ring shows the state of the link, or a colour that another node on
the bus sends in a UDP message.

The firmware uses ESP-IDF and is built with PlatformIO. The MAC-PHY
driver is Espressif's
[`espressif/lan865x`](https://components.espressif.com/components/espressif/lan865x)
component, and the pixels use
[`espressif/led_strip`](https://components.espressif.com/components/espressif/led_strip).
Both are Apache-2.0 and are downloaded at build time.

## Hardware

| Part | Notes |
|---|---|
| Seeed Studio XIAO ESP32S3 | Powered and flashed over its USB-C port |
| MikroElektronika Two-Wire ETH Click | LAN8651 10BASE-T1S MAC-PHY on SPI |
| WS2812 chain | 8 pixels in a ring, then 64 in an 8 by 8 grid |

## Wiring

Wire GND first.

| XIAO pad | GPIO | Goes to |
|---|---|---|
| D8 | 7 | Click SCK |
| D9 | 8 | Click SDO (MISO) |
| D10 | 9 | Click SDI (MOSI) |
| D3 | 4 | Click CS |
| D1 | 2 | Click INT |
| D0 | 1 | Click RST |
| D2 | 3 | DIN of the first pixel of the ring. The ring's DOUT goes to the grid's DIN |
| 3V3 | | Click 3V3 |
| 5V | | Pixel chain 5 V |
| GND | | Click GND and pixel chain GND |

The Click's twisted pair goes to the 10BASE-T1S bus. Each end of the bus
needs a terminator.

D2 is a strapping pin of the ESP32-S3. The pixel chain's data line is
low at reset, which is what the chip wants there. D6 (GPIO43) is UART0
TX, where the chip's ROM prints its boot log at every reset, so nothing
is wired to it.

### Pixel power

The pixels draw their current from the XIAO's 5V pin, which comes from
USB. The firmware scales every colour so that no channel goes above the
setting "Brightest channel value" in the grid, and "Brightest channel
value of the ring" in the ring. The grid's default keeps the current
low. The ring sits behind a diffuser and runs at full brightness: its 8
pixels draw much less than the grid's 64. For a brighter grid, give the
chain its own 5 V supply and join its GND to the XIAO's GND.

### Chip select

The MAC-PHY needs a set-up time from chip select going low to the first
clock edge (LAN8650/1 data sheet, SPI timing). On the Two-Wire ETH
Click, transistor Q1, which drives the chip select LED, slows the chip
select edge down. The firmware drives chip select as a GPIO and waits a
set-up time before each transfer, so the edge has settled before the
clock starts.

## Building and flashing

Install [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html).
The first build downloads ESP-IDF and the components. Then, from the
top directory of the repository:

```sh
pio run                     # build
pio run -t upload           # flash over USB
pio device monitor          # the log
```

ESP-IDF does not build in a path that contains a space. Clone the
repository into a path without one.

## Settings

`pio run -t menuconfig` shows the settings in the menu "T1S node". The
defaults match the wiring above.

| Setting | Default | Notes |
|---|---|---|
| Pins | as in the wiring table | |
| SPI clock | 20 MHz | The LAN8650/1 takes at most 25 MHz |
| Chip select set-up time | 1 µs | |
| MAC address | `02:00:00:00:00:0a` | The MAC-PHY has none of its own. Give every node its own |
| IPv4 address and netmask | `192.0.2.10`, `255.255.255.0` | Static. There is no DHCP |
| PLCA node ID | 2 | 0 is the coordinator, 255 turns PLCA off |
| PLCA node count | 8 | Used only by the coordinator |
| PLCA transmit opportunity timer | 32 bit times | The same on every node of the bus |
| UDP port for the ring's colour | 50010 | See [docs/frames.md](docs/frames.md) |
| Pixels in the ring | 8 | First in the chain |
| Pixels in the grid | 64 | After the ring |
| Brightest channel value | 32 | 1 to 255, for the grid |
| Brightest channel value of the ring | 255 | 1 to 255 |

Every node on a PLCA bus needs its own node ID, and exactly one node is
the coordinator, with ID 0. By default this node is a follower, so
another node on the bus must be the coordinator.

## What the pixels show

At start-up the whole chain shows red, then green, then blue, as a
self-test. Then the ring shows the link.

| Ring | Meaning |
|---|---|
| Yellow | Link up |
| Red | Link down |
| Amber | The 10BASE-T1S interface did not start. The log says why |
| The colour of a RING_SET | Another node on the bus set it (below) |

A colour from a RING_SET stays until the link next goes up or down, or
a RING_SET asks for the link again. The grid stays dark.

## The ring's colour over UDP

The node takes RING_SET and RING_GET messages on UDP port 50010 and
answers each with a RING_STATE.
[docs/frames.md](docs/frames.md) describes them. RING_SET sets the
ring's colour, or puts the link colours back. RING_GET asks what the
ring shows. The touch screen app of
[qnx-demo-app](https://github.com/rahuljeyaraj/qnx-demo-app) sends them
from a colour wheel.

`tools/ring.py` sends them from any host on the bus. It needs Python 3.8
or later and nothing else.

```sh
python tools/ring.py get          # what the ring shows
python tools/ring.py set ff8800   # show orange
python tools/ring.py link         # show the link again
python tools/ring.py sweep        # go round the colour wheel, like a finger
```

Each command prints the node's answer. `sweep` sends a RING_SET at a
steady pace for a few seconds, without waiting for answers, and sums up
how many came back. `-n` gives the node's address when it is not
192.0.2.10, and `-h` lists the other options.

While RING_SETs come, the log has one line a second about them: how
many came and from where, how far apart, how long the longest took to
reach the pixels, and the newest colour. A message the node drops is
logged with its type and length.

## Console

The XIAO's USB port also takes commands, for tests on the bus. Open it
with `pio device monitor` or another serial terminal. The prompt is
`node>`. End each command with Enter.

| Command | What it does |
|---|---|
| `stop` | Stops the 10BASE-T1S interface. The node no longer sends or takes frames on the bus, as if it were unplugged, and the ring turns red |
| `start` | Starts the interface again. The ring turns yellow once the link is up |
| `help` | Lists the commands |

While the interface is stopped, the MAC-PHY keeps its settings and its
PLCA node ID, and the node stays powered. So `start` brings the node
back without a reset.

## Checking the node on the bus

Put the node on a bus with at least one other node, one of them the
PLCA coordinator. The ring turns yellow. From the other node:

```sh
ping 192.0.2.10
```

The check passes when every reply arrives. The first request after the
node starts can go unanswered while the other node resolves its address.

Then, from the same node:

```sh
python tools/ring.py set 00ff00
python tools/ring.py link
```

The check passes when the ring turns green, then yellow again, and each
command prints the node's answer.

If the ring stays amber and the log says that the MAC-PHY did not
answer on SPI, check the Click's 3V3 and GND, the CS and INT wires, and
that MISO and MOSI are not swapped.

## Licence

Apache-2.0. See [LICENSE](LICENSE). Every file carries an SPDX header or
is listed in [REUSE.toml](REUSE.toml).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Security problems go through
private reporting. See [SECURITY.md](SECURITY.md).
