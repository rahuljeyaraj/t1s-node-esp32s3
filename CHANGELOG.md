<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0] - 2026-12-12

The first release.

### Added

- Firmware for a Seeed Studio XIAO ESP32S3 with a Two-Wire ETH Click
  (LAN8651) and a WS2812 chain of a ring and a grid.
- The node joins a 10BASE-T1S bus with PLCA, as a follower or as the
  coordinator, with a static IPv4 address, so other nodes can ping it.
- The pixel chain shows red, green and blue at start-up as a self-test.
  Then the ring stays dark until a RING_SET lights it, or shows amber
  when the interface did not start.
- Settings for the pins, the SPI clock, the chip select set-up time,
  the MAC and IPv4 addresses, PLCA, the pixel counts and the brightest
  channel values of the grid and the ring, in the menu "T1S node". The
  ring, behind a diffuser, runs at full brightness by default. The
  grid's brightest channel value is 13 by default, a twentieth of full,
  so that it does not burn out white on camera. Up to 160 suits a chain
  fed from USB.
- A console on the XIAO's USB port with the commands `stop` and
  `start`. They take the node off the bus and back while it stays
  powered, for tests of what the other nodes see.
- UDP messages for the ring's colour, described in `docs/frames.md`.
  RING_SET shows a colour on the ring, black for off, or the link:
  yellow when up, red when down. RING_GET asks what the ring shows. The
  node answers both with RING_STATE. What a RING_SET asks for stays
  until the next one. The grid is left alone.
- `tools/ring.py`, which sends the messages from any host on the bus,
  also as a steady stream like a finger on a colour wheel.
- The grid shows the node's half of the lanes, which flow to and from
  the grid of a CAN node (can-node-rp2350) through a gateway between
  the two buses. Every lane step the node sends one column as LANE_T1S
  and moves its incoming lane one column for each LANE_CAN. LANE_CMD
  starts and stops the lanes. The gateway's substitute frame fills the
  incoming lane with red until real columns come again.
- The outgoing lane is a train of waves: one colour over a grid's width,
  dim at both ends and bright in the middle (a raised cosine). Each wave
  takes one of green, cyan, blue, violet, purple and yellow at random,
  never the colour of the wave before. The ESP32-S3's random number
  generator seeds the picks at each start. No wave is red, orange or
  pink, so red still means a node went quiet. LANE_T1S carries each
  column at the wave's brightness.
- The lanes' CAN frames travel as IEEE 1722 packets (NTSCF with ACF CAN
  Brief) in raw Ethernet frames, EtherType 0x22F0, to a multicast
  address. The node takes them below the IP stack, so its UDP and ping
  work as before. The format is described in `docs/frames.md`.
- Settings in the menu "Lanes": the lane step, the side of the CAN
  node's grid, the destination address and the `can_bus_id` of the
  packets.
- Console commands `lanes`, which prints the counts of the lanes'
  frames and packets, and `grid`, which shows the grid's chain pattern
  and sets its layout as it is seen. `grid rot [ccw | 180]` turns the
  picture. The layout is kept in flash.
- Console command `plca`, which turns PLCA on or off, or gives the node
  another PLCA node ID, while the node runs. The node keeps the choice
  in flash. `plca` alone shows whether the coordinator's BEACONs arrive.
- A watch on the MAC-PHY. When the chip refuses every frame for 2 s,
  or at least 100 in 2 s while it takes fewer than one in a hundred,
  the node resets it and sets it up again, as at start-up. The link
  goes down and up again. The lan865x component reads none of the
  chip's status registers, so it does not see the chip stop sending.
- Console command `fill`, a bus filler. `fill <kbit/s>` sends UDP
  datagrams at that rate on the bus to an address that no node takes,
  for tests of how the other nodes fare next to a node that sends
  without pause. `fill` alone prints the counts of datagrams sent and
  refused. Settings in the menu "Bus filler".
- Console command `music`, which streams a track of music from the
  flash to music-rx of qnx-demo-app, in the packets of its music
  stream, again and again until `music off`. The track is mono and is
  kept in a partition of its own, `music`, of 6 MB, which holds 65 s at
  48000 Hz. `tools/music-image.py` turns a WAV file into the
  partition's contents. Settings in the menu "Music".
- The node's own partition table, `partitions.csv`, with the partition
  `music`. NVS stays where it was, so the node keeps its settings.
- Host tests of the IEEE 1722 codec, the lanes, the grid layout and the
  music's packets, run by CI.

[unreleased]: https://github.com/rahuljeyaraj/t1s-node-esp32s3/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/rahuljeyaraj/t1s-node-esp32s3/releases/tag/v0.1.0
