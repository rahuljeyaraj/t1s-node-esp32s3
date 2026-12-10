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
the bus sends in a UDP message. The grid shows this node's half of the
lanes: colours that flow to and from a CAN node's grid, one CAN frame
per column, through a gateway between the two buses. For tests of the
bus, the node can also stream a track of music from its flash to a
Raspberry Pi, and fill the bus with datagrams.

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
value of the ring" in the ring. The grid's default is 13, a
twentieth of full, so that it does not burn out white on camera. Up to
160 suits a chain fed from USB. The ring sits behind a diffuser and runs at
full brightness: its 8 pixels draw much less than the grid's 64. For a
brighter grid, give the chain its own 5 V supply and join its GND to
the XIAO's GND.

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

The upload also writes the partition table,
[partitions.csv](partitions.csv). Its partition `music` holds the track
of the console's `music`, which is written once on its own (see
"The music"). An upload of the firmware leaves the track in place.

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
| PLCA node ID | 2 | 0 is the coordinator, 255 turns PLCA off. The console's `plca` can keep another one in flash |
| PLCA node count | 8 | Used only by the coordinator |
| PLCA transmit opportunity timer | 32 bit times | The same on every node of the bus |
| UDP port for the ring's colour | 50010 | See [docs/frames.md](docs/frames.md) |
| Pixels in the ring | 8 | First in the chain |
| Pixels in the grid | 64 | After the ring |
| Brightest channel value | 13 | 1 to 255, for the grid. Higher only with a separate 5 V supply for the chain |
| Brightest channel value of the ring | 255 | 1 to 255 |
| Lane step in milliseconds | 125 | In the menu "Lanes". The same on the CAN node |
| The CAN node's grid stands right of this one | yes | In the menu "Lanes" |
| Destination MAC address of the IEEE 1722 packets | `91:e0:f0:00:01:00` | In the menu "Lanes". The gateway's `t1s_dst` |
| can_bus_id of the IEEE 1722 packets | 1 | In the menu "Lanes". The gateway's `bus_id` |
| Filler address and port | `192.0.2.99`, 50030 | In the menu "Bus filler". Where `fill` sends to. The address must resolve, and no node may take it |
| Music address and port | `192.0.2.1`, 50020 | In the menu "Music". Where `music` streams to: music-rx on the Pi |

Every node on a PLCA bus needs its own node ID, and exactly one node is
the coordinator, with ID 0. By default this node is a follower, so
another node on the bus must be the coordinator.

## What the pixels show

At start-up the whole chain shows red, then green, then blue, as a
self-test. Then the ring stays dark until a RING_SET lights it.

| Ring | Meaning |
|---|---|
| Dark | No RING_SET yet, or a RING_SET with black |
| The colour of a RING_SET | Another node on the bus set it (below) |
| Yellow | Link up, after a RING_SET asked for the link |
| Red | Link down, after a RING_SET asked for the link |
| Amber | The 10BASE-T1S interface did not start. The log says why |

What a RING_SET asks for stays until the next RING_SET. The grid stays
dark until the lanes run (below).

## The ring's colour over UDP

The node takes RING_SET and RING_GET messages on UDP port 50010 and
answers each with a RING_STATE.
[docs/frames.md](docs/frames.md) describes them. RING_SET sets the
ring's colour, or shows the link colours. RING_GET asks what the
ring shows. The touch screen app of
[qnx-demo-app](https://github.com/rahuljeyaraj/qnx-demo-app) sends them
from a colour wheel.

`tools/ring.py` sends them from any host on the bus. It needs Python 3.8
or later and nothing else.

```sh
python tools/ring.py get          # what the ring shows
python tools/ring.py set ff8800   # show orange
python tools/ring.py link         # show the link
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

## The lanes

The node's grid stands left of the grid of a CAN node with
[can-node-rp2350](https://github.com/rahuljeyaraj/can-node-rp2350), and
the two make one picture 16 pixels wide. The gateway
[t1s-gateway](https://github.com/rahuljeyaraj/qnx-t1s-can-gateway) on
the Pi joins the 10BASE-T1S bus and the CAN bus. While the lanes run,
colours flow across both grids.

- The top three rows are the outgoing lane. Every lane step, 125 ms,
  the next column of a wave enters at the left edge and the lane moves
  one column to the right. The column that leaves at the right edge
  goes to the CAN node as a LANE_T1S frame.
- The bottom three rows are the incoming lane. Each LANE_CAN frame from
  the CAN node enters at the right edge and moves the lane one column
  to the left.

The colours come in waves. A wave is one colour over 8 columns, the
width of one grid. It is dim at both ends and bright in the middle, so
the eye follows one colour from one grid to the other. Column `i` of a
wave, 0 to 7, has its colour at the brightness
`0.5 - 0.5 * cos(2 * pi * (i + 0.5) / 8)`, a raised cosine. Each wave
has one of six colours, green, cyan, blue, violet, purple or yellow.
The node picks it at random and never takes the colour of the wave
before. At start-up the node seeds its picks from the ESP32-S3's random
number generator. So every start gives another order of colours, and
the CAN node picks its own. No wave is red, orange or pink, because red
means that a node went quiet.

A LANE_T1S frame carries the column's colour at the wave's brightness,
so the CAN node and any screen that shows the frames show the same
wave. The first eight columns that leave are dark. They are the
columns of the empty lane.

LANE_CMD starts and stops the lanes, and stopping turns the grid off.
The touch screen app of
[qnx-demo-app](https://github.com/rahuljeyaraj/qnx-demo-app) sends it on
CAN every second while its page "Gateway" is shown, and the gateway
passes it to this node.

When the CAN node goes quiet for 500 ms, the gateway sends one LANE_CAN
in its place, with the substitute flag and the colour red. The incoming
lane then fills with red, one column per lane step, until a real column
comes. The CAN node does the same when this node goes quiet. So red
always means a node went quiet.

The frames are the CAN node's, and its `docs/frames.md` describes them.
On the 10BASE-T1S bus they travel in IEEE 1722 packets, which
[docs/frames.md](docs/frames.md#can-frames-over-ieee-1722) describes.
Each packet goes to the multicast address of the setting "Destination
MAC address of the IEEE 1722 packets", which the node also takes.

### The grid's layout

The grid is a chain of 64 pixels after the ring. Where the chain starts
and which way it runs depends on how the grid is mounted. The node
keeps the layout in flash and takes it from the console.

1. Type `grid`. The grid shows the chain pattern. White is on the
   chain's first pixel, red on the rest of its first row, and green on
   the first pixel of its second row.
2. Type `grid`, the corner of white (`tl`, `tr`, `bl` or `br`) and the
   way the red runs from there along an edge (`right`, `left`, `up` or
   `down`). Add `serp` when green sits at the far end of the red row,
   not next to white. For example `grid br up serp`.
3. The grid shows the check pattern. The layout is right when white is
   at the top left, red runs along the top and blue down the left side.
   `grid check` shows the pattern again.
4. `grid off` shows the lanes again.

A grid that shows the picture on its side or upside down needs no new
reading of the chain pattern. `grid rot` turns the picture a quarter
turn clockwise, as it is seen. `grid rot ccw` turns it a quarter turn
the other way, and `grid rot 180` half round. The node finds the layout
that shows the picture turned, keeps it in flash and prints it. The
grid goes on showing what it showed, turned.

The default layout is `tl right`. The CAN node takes the same command
on its serial port.

## Console

The XIAO's USB port also takes commands, for tests on the bus. Open it
with `pio device monitor` or another serial terminal. The prompt is
`node>`. End each command with Enter.

| Command | What it does |
|---|---|
| `stop` | Stops the 10BASE-T1S interface. The node no longer sends or takes frames on the bus, as if it were unplugged, and the ring turns red |
| `start` | Starts the interface again. The ring turns yellow once the link is up |
| `lanes` | Prints whether the lanes run, and the counts of their frames and packets |
| `grid` | Shows the grid's chain pattern, or sets the grid's layout (see "The grid's layout") |
| `grid rot [ccw \| 180]` | Turns the picture a quarter turn clockwise, a quarter turn the other way or half round, keeps the new layout in flash and prints it |
| `plca` | Shows whether PLCA is on, with which node ID, and whether the coordinator's BEACONs arrive |
| `plca off` | Turns PLCA off. The node uses CSMA/CD |
| `plca on` | Turns PLCA on with the setting "PLCA node ID" |
| `plca <ID>` | Turns PLCA on with node ID 0 to 254 |
| `fill <kbit/s>` | Sends 1472-byte UDP datagrams to the setting "Filler address" at this rate on the bus, 1 to 10000 kbit/s, headers included |
| `fill off` | Stops the datagrams |
| `fill` | Shows the rate, and the counts of datagrams sent and refused |
| `music on` | Streams the track in flash to the setting "Music address", from its beginning, again and again (see "The music") |
| `music off` | Stops the music |
| `music` | Shows whether the music is on, where it is in the track, and the counts of packets sent and refused |
| `help` | Lists the commands |

While the interface is stopped, the MAC-PHY keeps its settings and its
PLCA node ID, and the node stays powered. So `start` brings the node
back without a reset.

The MAC-PHY takes a change of `plca` at once, while the node runs. The
node keeps it in flash and uses it at the next start too. `plca on`
forgets it, and the node goes back to the setting. A node with PLCA
off still works on a bus with PLCA. It sends with CSMA/CD when the bus
is quiet.

`fill` keeps the bus busy, for tests of how the other nodes fare next
to a node that sends without pause. The datagrams go to an address that
no node takes. The Pi in
[qnx-demo-app](https://github.com/rahuljeyaraj/qnx-demo-app) answers
ARP for the default, 192.0.2.99, with a MAC address that nobody has, so
every MAC-PHY on the bus drops the frames. "sent" counts the datagrams
the network stack took, and "refused" the ones it had no room for. The
node gets about 5600 kbit/s through the SPI link to its MAC-PHY.

## The music

The node streams a track of music to music-rx, which plays it on the Pi
of [qnx-demo-app](https://github.com/rahuljeyaraj/qnx-demo-app). It
sends the same packets as that repository's `tools/music-send.py` on a
laptop, 5 ms of music in each, described in its `docs/usage.md`. So in
the demo's PLCA scene the node's music shares the bus with a large
download from the laptop.

The track is kept in the partition `music`, 6 MB from address
0x200000. It is mono, 16-bit, at 44100 or 48000 Hz, so the partition
holds 65 s of music at 48000 Hz. A stereo track of 38 s would not fit.
Each packet carries every frame in both channels.

Write the track once, from a WAV file of 16-bit PCM at 44100 or
48000 Hz, mono or stereo. First turn it into the partition's contents.
A stereo file is mixed down to mono:

```sh
python tools/music-image.py track.wav .pio/music.bin
```

Then close the serial monitor and write the file into the flash:

```sh
pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32s3 write_flash 0x200000 .pio/music.bin
```

esptool finds the node's port by itself. `--port COM6` before
`write_flash` names it. The node starts again afterwards.

Then, on the console:

```
node> music on
music: on, 0:00 of 0:38 at 48000 Hz to 192.0.2.1:50020, 0 sent, 0 refused, 0 stalls
node> music
music: on, 0:13 of 0:38 at 48000 Hz to 192.0.2.1:50020, 2646 sent, 0 refused, 0 stalls
node> music off
music: off, 0:14 of 0:38 at 48000 Hz, 2856 sent, 0 refused, 0 stalls
```

"sent" counts the packets the network stack took, and "refused" the
ones the MAC-PHY had no room for. A refused packet is not sent again.
The music goes on, and music-rx counts the packet lost. "stalls" counts
the times the node fell more than 0.2 s behind. It then goes on from
there, rather than sending all the music it missed at once. Without a
track, `music` says why, for example
`music: no track; the partition music holds no track`.

## When the MAC-PHY stops sending

The node watches the MAC-PHY. When the chip refuses every frame the
node tries to send for 2 s, or refuses at least 100 in 2 s and takes
fewer than one in a hundred, the node resets it and sets it up again,
as at start-up. This takes about a quarter of a second. The link goes down
and up again, so the ring turns red for a moment, then yellow. The log
on the serial port says `MAC-PHY refused N frames: reset`, then
`the MAC-PHY is set up again`.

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

With the gateway and the CAN node running, tap "Gateway" in the touch
screen app. The check passes when both grids fill with colours and
`lanes` on the console shows LANE_CAN and LANE_T1S going up, with
`lost 0`.

If the ring stays amber and the log says that the MAC-PHY did not
answer on SPI, check the Click's 3V3 and GND, the CS and INT wires, and
that MISO and MOSI are not swapped.

## Licence

Apache-2.0. See [LICENSE](LICENSE). Every file carries an SPDX header or
is listed in [REUSE.toml](REUSE.toml).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Security problems go through
private reporting. See [SECURITY.md](SECURITY.md).
