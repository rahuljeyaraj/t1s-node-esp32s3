<!--
SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
SPDX-License-Identifier: Apache-2.0
-->

# Messages

The node takes two UDP messages and sends one, on its UDP port: 50010 by
default, the setting "UDP port for the ring's colour". The messages are
this project's own, not a standard.

| Type | Name | From | To | Length |
|---|---|---|---|---|
| `1` | RING_SET | any node on the bus, such as the Pi's touch screen app | this node | 7 |
| `2` | RING_GET | any node on the bus | this node | 3 |
| `3` | RING_STATE | this node | the sender of a RING_SET or a RING_GET | 7 |

Byte 0 of each message is its type. A later version of the messages
adds new types and leaves these as they are. So a sender and a node of
different versions still understand the types they share.

A message may be longer than its length in the table. The node reads
only the bytes it needs. A shorter message, a value the tables below do
not allow, or a type the node does not know is dropped without an
answer, and the log counts it.

## Sequence number

Bytes 1 and 2 of each message are a sequence number, high byte first.
The sender picks it, for example one more for each message. The node
copies it into its answer, so the sender can pair each RING_STATE with
the message it answers. The node does not check it.

## RING_SET (type 1)

Sets what the ring shows.

| Byte | Meaning |
|---|---|
| 0 | `1` |
| 1 and 2 | Sequence number |
| 3 | `0` the link, `1` the colour in bytes 4 to 6 |
| 4 to 6 | The colour: red, green, blue, 0 to 255 each. Read only with `1` |

The node puts the colour on the ring, then answers with a RING_STATE.
The colour stays until the link next goes up or down, or a RING_SET with
`0` asks for the link again. The ring scales the colour by the setting
"Brightest channel value of the ring", as it does the link colours.

A sender that follows a finger on a colour wheel should send only the
newest colour, at a steady pace, not one message for each move of the
finger.

## RING_GET (type 2)

Asks what the ring shows. The node changes nothing and answers with a
RING_STATE.

| Byte | Meaning |
|---|---|
| 0 | `2` |
| 1 and 2 | Sequence number |

## RING_STATE (type 3)

What the ring shows, in answer to a RING_SET or a RING_GET. The node
sends it to the address and port the message came from.

| Byte | Meaning |
|---|---|
| 0 | `3` |
| 1 and 2 | The sequence number of the message it answers |
| 3 | `0` the link, `1` a colour from a RING_SET |
| 4 to 6 | The colour on the ring: red, green, blue, before the ring's brightness scaling |

With `0`, bytes 4 to 6 are the link colour, yellow `ffb400` while the
link is up.

A sender that shows the ring should take it from RING_STATE, not from
the RING_SET it sent. Then it shows what the node did. UDP does not send
a lost message again. When no RING_STATE comes, either the message or
the answer was lost.
