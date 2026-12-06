#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0
"""Sets and reads the node's ring over UDP, from any host on the bus.

The messages are described in docs/frames.md. Needs Python 3.8 or later
and nothing else.

  ring.py get                 print what the ring shows
  ring.py set ff8800          show a colour, as six hex digits
  ring.py link                show the link again
  ring.py sweep [-r 25] [-s 5]
                              go round the colour wheel, like a finger
                              dragging on it, and sum up the answers

Each command prints the node's answer, RING_STATE, and how long it took
to come back.
"""

import argparse
import colorsys
import select
import socket
import sys
import time

RING_SET = 1
RING_GET = 2
RING_STATE = 3
SHOWS_LINK = 0
SHOWS_COLOUR = 1
SHOWS = {SHOWS_LINK: "the link", SHOWS_COLOUR: "a colour"}


def ring_set(seq, shows, rgb):
    return bytes([RING_SET, seq >> 8 & 0xFF, seq & 0xFF, shows]) + bytes(rgb)


def ring_get(seq):
    return bytes([RING_GET, seq >> 8 & 0xFF, seq & 0xFF])


def decode(msg):
    """Returns (seq, shows, (r, g, b)) of a RING_STATE, or None."""
    if len(msg) < 7 or msg[0] != RING_STATE or msg[3] not in SHOWS:
        return None
    return (msg[1] << 8 | msg[2], msg[3], tuple(msg[4:7]))


def describe(state):
    seq, shows, rgb = state
    return "#%d: the ring shows %s, %02x%02x%02x" % ((seq, SHOWS[shows]) + rgb)


def ask(sock, node, msg, seq, timeout):
    """Sends msg and waits for the RING_STATE with sequence number seq."""
    t0 = time.monotonic()
    sock.sendto(msg, node)
    while True:
        left = timeout - (time.monotonic() - t0)
        if left <= 0 or not select.select([sock], [], [], left)[0]:
            sys.exit("no answer from %s:%d" % node)
        data, src = sock.recvfrom(64)
        state = decode(data)
        if src == node and state is not None and state[0] == seq:
            ms = (time.monotonic() - t0) * 1000
            print("%s (answered in %.1f ms)" % (describe(state), ms))
            return


def sweep(sock, node, rate, seconds):
    """
    Goes once round the wheel's rim in the given time, one RING_SET every
    1/rate s, without waiting for answers, as the app does while a finger
    drags. Then sums up the answers.
    """
    n = max(1, int(rate * seconds))
    sent = {}
    rtts = []
    t0 = time.monotonic()
    for i in range(n):
        due = t0 + i / rate
        while True:
            left = due - time.monotonic()
            if left <= 0:
                break
            if select.select([sock], [], [], left)[0]:
                take(sock, node, sent, rtts)
        r, g, b = colorsys.hsv_to_rgb(i / n, 1.0, 1.0)
        rgb = (round(r * 255), round(g * 255), round(b * 255))
        seq = i & 0xFFFF
        sent[seq] = time.monotonic()
        sock.sendto(ring_set(seq, SHOWS_COLOUR, rgb), node)
    end = time.monotonic() + 0.5
    while time.monotonic() < end:
        if select.select([sock], [], [], end - time.monotonic())[0]:
            take(sock, node, sent, rtts)
    span = (time.monotonic() - 0.5 - t0) * 1000
    print("sent %d RING_SET in %.0f ms, %d answered" % (n, span, len(rtts)))
    if rtts:
        rtts.sort()
        print("answers came back in %.1f to %.1f ms, median %.1f ms" %
              (rtts[0], rtts[-1], rtts[len(rtts) // 2]))


def take(sock, node, sent, rtts):
    data, src = sock.recvfrom(64)
    state = decode(data)
    if src == node and state is not None and state[0] in sent:
        rtts.append((time.monotonic() - sent.pop(state[0])) * 1000)


def main():
    ap = argparse.ArgumentParser(
        description="Set and read the ring of the 10BASE-T1S node.")
    ap.add_argument("-n", "--node", default="192.0.2.10",
                    help="the node's address (default 192.0.2.10)")
    ap.add_argument("-p", "--port", type=int, default=50010,
                    help="the node's UDP port (default 50010)")
    ap.add_argument("-b", "--bind", default="",
                    help="send from this local address, for example the "
                    "address of the adapter on the bus")
    ap.add_argument("-t", "--timeout", type=float, default=1.0,
                    help="seconds to wait for an answer (default 1)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("get", help="print what the ring shows")
    p = sub.add_parser("set", help="show a colour")
    p.add_argument("rgb", help="the colour, as six hex digits, e.g. ff8800")
    sub.add_parser("link", help="show the link again")
    p = sub.add_parser("sweep", help="go round the colour wheel")
    p.add_argument("-r", "--rate", type=float, default=25.0,
                   help="RING_SETs a second (default 25)")
    p.add_argument("-s", "--seconds", type=float, default=5.0,
                   help="how long one round takes (default 5)")
    a = ap.parse_args()

    node = (a.node, a.port)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((a.bind, 0))
    seq = int(time.monotonic() * 1000) & 0xFFFF
    if a.cmd == "get":
        ask(sock, node, ring_get(seq), seq, a.timeout)
    elif a.cmd == "set":
        try:
            v = bytes.fromhex(a.rgb)
        except ValueError:
            v = b""
        if len(v) != 3:
            sys.exit("the colour is six hex digits, such as ff8800")
        ask(sock, node, ring_set(seq, SHOWS_COLOUR, v), seq, a.timeout)
    elif a.cmd == "link":
        ask(sock, node, ring_set(seq, SHOWS_LINK, b"\0\0\0"), seq, a.timeout)
    else:
        sweep(sock, node, a.rate, a.seconds)


if __name__ == "__main__":
    main()
