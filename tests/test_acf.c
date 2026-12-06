/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Tests of the IEEE 1722 codec. The first packet is the example of
 * qnx-t1s-can-gateway's docs/wire-format.md, so the node and the gateway
 * agree on the bytes.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "acf.h"
#include "frames.h"
#include "t.h"

#define MAX_GOT 4

/* The frames acf_decode() handed out. */
struct got {
	int n;
	uint8_t bus[MAX_GOT];
	struct frame f[MAX_GOT];
};

static void
collect(void *arg, uint8_t bus_id, const struct frame *f)
{
	struct got *g = arg;

	if (g->n < MAX_GOT) {
		g->bus[g->n] = bus_id;
		g->f[g->n] = *f;
	}
	g->n++;
}

static enum acf_err
decode(const uint8_t *p, size_t len, struct got *g, struct acf_rx_stats *st)
{
	memset(g, 0, sizeof(*g));
	if (st != NULL)
		memset(st, 0, sizeof(*st));
	return (acf_decode(p, len, collect, g, st));
}

/* The gateway's example: 0x120, 02 07, from 02:00:00:00:00:01. */
static const uint8_t example[] = {
	0x82, 0x80, 0x0c, 0x10, /* NTSCF, length 12, seq */
	0x02, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, /* stream_id */
	0x04, 0x03,		/* CAN Brief, 3 quadlets */
	0x80, 0x01,		/* pad 2; bus 1 */
	0x00, 0x00, 0x01, 0x20, /* identifier */
	0x02, 0x07, 0x00, 0x00, /* data, pad */
};

static struct acf_tx
tx_example(void)
{
	struct acf_tx tx;

	tx.stream_id = 0x020000000001ULL << 16 | 1;
	tx.seq = 0x10;
	tx.bus_id = 1;
	return (tx);
}

static struct frame
frame(uint32_t id, uint8_t len, const uint8_t *data)
{
	struct frame f;

	memset(&f, 0, sizeof(f));
	f.id = id;
	f.len = len;
	memcpy(f.data, data, len);
	return (f);
}

static void
test_encode_example(void)
{
	const uint8_t d[] = { 0x02, 0x07 };
	uint8_t buf[ACF_PDU_MAX];
	struct acf_tx tx;
	struct frame f;
	size_t n;

	tx = tx_example();
	f = frame(0x120, sizeof(d), d);
	n = acf_encode(&tx, &f, buf, sizeof(buf));
	CHECK(n == sizeof(example));
	CHECK(memcmp(buf, example, sizeof(example)) == 0);
	CHECK(tx.seq == 0x11);
}

static void
test_decode_example(void)
{
	/* With Ethernet padding after the packet, which is ignored. */
	uint8_t buf[sizeof(example) + 20];
	struct acf_rx_stats st;
	struct got g;

	memset(buf, 0, sizeof(buf));
	memcpy(buf, example, sizeof(example));
	CHECK(decode(buf, sizeof(buf), &g, &st) == ACF_OK);
	CHECK(g.n == 1);
	CHECK(g.bus[0] == 1);
	CHECK(g.f[0].id == 0x120 && !g.f[0].ext && !g.f[0].fd);
	CHECK(g.f[0].len == 2);
	CHECK(g.f[0].data[0] == 0x02 && g.f[0].data[1] == 0x07);
	CHECK(st.unknown == 0 && st.remote == 0);
}

/* A lane column, five bytes: three pad bytes. */
static void
test_lane_frame(void)
{
	const uint8_t d[] = { 0x00, 0x05, 0x11, 0x22, 0x33 };
	const uint8_t want[] = {
		0x82,
		0x80,
		0x10,
		0x10,
		0x02,
		0x00,
		0x00,
		0x00,
		0x00,
		0x01,
		0x00,
		0x01,
		0x04,
		0x04,
		0xc0,
		0x01,
		0x00,
		0x00,
		0x01,
		0x50,
		0x00,
		0x05,
		0x11,
		0x22,
		0x33,
		0x00,
		0x00,
		0x00,
	};
	uint8_t buf[ACF_PDU_MAX];
	struct acf_tx tx;
	struct frame f;
	struct got g;
	size_t n;

	tx = tx_example();
	f = frame(FRAME_LANE_T1S, sizeof(d), d);
	n = acf_encode(&tx, &f, buf, sizeof(buf));
	CHECK(n == sizeof(want));
	CHECK(memcmp(buf, want, sizeof(want)) == 0);
	CHECK(decode(buf, n, &g, NULL) == ACF_OK);
	CHECK(g.n == 1 && g.f[0].id == FRAME_LANE_T1S && g.f[0].len == 5);
	CHECK(memcmp(g.f[0].data, d, sizeof(d)) == 0);
}

/* CAN FD, a 29-bit identifier, and an empty payload, both ways. */
static void
test_round_trip(void)
{
	uint8_t buf[ACF_PDU_MAX], data[FRAME_MAX];
	struct acf_tx tx;
	struct frame f;
	struct got g;
	size_t n;

	for (int i = 0; i < FRAME_MAX; i++)
		data[i] = (uint8_t)i;
	tx = tx_example();
	f = frame(0x1abcdef0, FRAME_MAX, data);
	f.ext = true;
	f.fd = true;
	f.brs = true;
	n = acf_encode(&tx, &f, buf, sizeof(buf));
	CHECK(n == ACF_PDU_MAX);
	CHECK(decode(buf, n, &g, NULL) == ACF_OK);
	CHECK(g.n == 1 && g.f[0].id == 0x1abcdef0 && g.f[0].ext);
	CHECK(g.f[0].fd && g.f[0].brs && g.f[0].len == FRAME_MAX);
	CHECK(memcmp(g.f[0].data, data, FRAME_MAX) == 0);

	f = frame(0x7ff, 0, data);
	n = acf_encode(&tx, &f, buf, sizeof(buf));
	CHECK(n == ACF_NTSCF_HDR_LEN + ACF_CAN_BRIEF_HDR_LEN);
	CHECK(decode(buf, n, &g, NULL) == ACF_OK);
	CHECK(g.n == 1 && g.f[0].id == 0x7ff && g.f[0].len == 0);
}

static void
test_encode_refuses(void)
{
	const uint8_t d[FRAME_MAX] = { 0 };
	uint8_t buf[ACF_PDU_MAX];
	struct acf_tx tx;
	struct frame f;

	tx = tx_example();
	f = frame(0x800, 1, d); /* too large for 11 bits */
	CHECK(acf_encode(&tx, &f, buf, sizeof(buf)) == 0);
	f = frame(0x100, 9, d); /* classic, too long */
	CHECK(acf_encode(&tx, &f, buf, sizeof(buf)) == 0);
	f = frame(0x100, 1, d); /* bit rate switch without CAN FD */
	f.brs = true;
	CHECK(acf_encode(&tx, &f, buf, sizeof(buf)) == 0);
	f = frame(0x100, 9, d); /* not a CAN FD length */
	f.fd = true;
	CHECK(acf_encode(&tx, &f, buf, sizeof(buf)) == 0);
	f = frame(0x100, 2, d);
	CHECK(acf_encode(&tx, &f, buf, sizeof(example) - 1) == 0);
	tx.bus_id = 32;
	CHECK(acf_encode(&tx, &f, buf, sizeof(buf)) == 0);
	CHECK(tx.seq == 0x10);
}

/* An ACF CAN message (with a timestamp), an unknown type and a remote
 * frame, then a second CAN Brief message, in one packet. */
static void
test_several_messages(void)
{
	const uint8_t p[] = {
		0x82,
		0x80,
		0x2c,
		0x30,
		0x02,
		0x00,
		0x00,
		0x00,
		0x00,
		0x01,
		0x00,
		0x01,
		/* ACF CAN, 5 quadlets: timestamp, id 0x350, 3 bytes, pad 1 */
		0x02,
		0x05,
		0x40,
		0x02,
		0x01,
		0x02,
		0x03,
		0x04,
		0x05,
		0x06,
		0x07,
		0x08,
		0x00,
		0x00,
		0x03,
		0x50,
		0xaa,
		0xbb,
		0xcc,
		0x00,
		/* type 0x7f, 1 quadlet: skipped */
		0xfe,
		0x01,
		0x00,
		0x00,
		/* CAN Brief remote frame, 2 quadlets: skipped */
		0x04,
		0x02,
		0x10,
		0x01,
		0x00,
		0x00,
		0x02,
		0x50,
		/* CAN Brief, 3 quadlets: id 0x250, 1 byte, pad 3 */
		0x04,
		0x03,
		0xc0,
		0x03,
		0x00,
		0x00,
		0x02,
		0x50,
		0x01,
		0x00,
		0x00,
		0x00,
	};
	struct acf_rx_stats st;
	struct got g;

	CHECK(sizeof(p) == ACF_NTSCF_HDR_LEN + 0x2c);
	CHECK(decode(p, sizeof(p), &g, &st) == ACF_OK);
	CHECK(g.n == 2);
	CHECK(g.bus[0] == 2 && g.f[0].id == 0x350 && g.f[0].len == 3);
	CHECK(g.f[0].data[0] == 0xaa && g.f[0].data[2] == 0xcc);
	CHECK(g.bus[1] == 3 && g.f[1].id == 0x250 && g.f[1].len == 1);
	CHECK(g.f[1].data[0] == 0x01);
	CHECK(st.unknown == 1 && st.remote == 1);
}

/* A copy of the example with byte i set to v, decoded. */
static enum acf_err
decode_changed(size_t i, uint8_t v, struct got *g)
{
	uint8_t p[sizeof(example)];

	memcpy(p, example, sizeof(p));
	p[i] = v;
	return (decode(p, sizeof(p), g, NULL));
}

static void
test_malformed(void)
{
	struct got g;

	CHECK(decode(example, ACF_NTSCF_HDR_LEN - 1, &g, NULL) == ACF_SHORT);
	CHECK(decode_changed(0, 0x00, &g) == ACF_NOT_NTSCF);
	CHECK(decode_changed(1, 0x90, &g) == ACF_VERSION);
	/* ntscf_data_length past the end of the packet. */
	CHECK(decode_changed(2, 0x10, &g) == ACF_LENGTH);
	/* acf_msg_length 0, and past ntscf_data_length. */
	CHECK(decode_changed(13, 0x00, &g) == ACF_MSG_LENGTH);
	CHECK(decode_changed(13, 0x04, &g) == ACF_MSG_LENGTH);
	/* pad 3 and the 8-byte header leave a payload of 1. */
	CHECK(decode_changed(14, 0xc0, &g) == ACF_OK && g.f[0].len == 1);
	/* An 11-bit identifier above 0x7ff. */
	CHECK(decode_changed(18, 0x08, &g) == ACF_ID);
	/* CAN FD with 2 bytes is fine; a CAN FD remote frame is not. */
	CHECK(decode_changed(14, 0x82, &g) == ACF_OK && g.f[0].fd);
	CHECK(decode_changed(14, 0x92, &g) == ACF_FLAGS);
	/* A remote frame with data. */
	CHECK(decode_changed(14, 0x90, &g) == ACF_DLEN);
	CHECK(g.n == 0);
}

/* A classic frame longer than 8 bytes, and a CAN FD one of 9. */
static void
test_bad_lengths(void)
{
	uint8_t p[ACF_NTSCF_HDR_LEN + 20];
	struct got g;

	memset(p, 0, sizeof(p));
	memcpy(p, example, ACF_NTSCF_HDR_LEN);
	p[2] = 20;
	p[12] = 0x04;
	p[13] = 0x05;
	p[14] = 0xc0; /* pad 3: 9 bytes */
	p[19] = 0x20;
	CHECK(decode(p, sizeof(p), &g, NULL) == ACF_DLEN);
	p[14] = 0xc2;
	CHECK(decode(p, sizeof(p), &g, NULL) == ACF_DLEN);
	p[14] = 0x02; /* CAN FD, 12 bytes */
	CHECK(decode(p, sizeof(p), &g, NULL) == ACF_OK && g.f[0].len == 12);
}

/* Every cut of a packet, in a buffer of exactly that size. The address
 * sanitizer stops the test on a read past the end. */
static void
test_every_cut(void)
{
	uint8_t *p;
	struct got g;

	for (size_t len = 0; len <= sizeof(example); len++) {
		p = malloc(len == 0 ? 1 : len);
		CHECK(p != NULL);
		if (p == NULL)
			return;
		memcpy(p, example, len);
		if (len < sizeof(example))
			CHECK(decode(p, len, &g, NULL) != ACF_OK);
		else
			CHECK(decode(p, len, &g, NULL) == ACF_OK);
		free(p);
	}
}

int
main(void)
{
	T_RUN(test_encode_example);
	T_RUN(test_decode_example);
	T_RUN(test_lane_frame);
	T_RUN(test_round_trip);
	T_RUN(test_encode_refuses);
	T_RUN(test_several_messages);
	T_RUN(test_malformed);
	T_RUN(test_bad_lengths);
	T_RUN(test_every_cut);
	return (t_done());
}
