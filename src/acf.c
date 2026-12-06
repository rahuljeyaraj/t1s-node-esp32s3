/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * IEEE 1722 NTSCF + ACF CAN codec. See acf.h.
 *
 * The decoder takes bytes from the bus, so every read is checked against
 * the bytes the caller passed, and every length field against the bytes
 * left before it is used.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "acf.h"
#include "frames.h"

/*
 * IEEE 1722-2016 NTSCF header, version 0:
 *   byte 0      subtype
 *   byte 1      sv (1 bit), version (3), r (1), ntscf_data_length bits 10-8
 *   byte 2      ntscf_data_length bits 7-0
 *   byte 3      sequence_num
 *   bytes 4-11  stream_id
 * ntscf_data_length counts the bytes of ACF messages after the header.
 */
#define NTSCF_SUBTYPE	    0x82
#define NTSCF_SV	    0x80
#define NTSCF_VERSION_MASK  0x70
#define NTSCF_DATA_LEN_MASK 0x07ff
#define NTSCF_DATA_LEN_HI   8 /* bits 10-8 sit in byte 1 */

/*
 * IEEE 1722-2016 ACF message header: acf_msg_type (7 bits) and
 * acf_msg_length (9 bits, in quadlets, the whole message).
 */
#define MSG_TYPE_SHIFT 9
#define MSG_LEN_MASK   0x01ff
#define QUADLET	       4
#define MSG_CAN	       0x01 /* ACF CAN: with message_timestamp */
#define MSG_CAN_BRIEF  0x02 /* ACF CAN Brief: without it */

/*
 * ACF CAN and ACF CAN Brief:
 *   bytes 0-1   ACF message header
 *   byte 2      pad (2 bits), mtv, rtr, eff, brs, fdf, esi
 *   byte 3      reserved (3 bits), can_bus_id (5 bits)
 * ACF CAN then has an 8-byte message_timestamp. The 32-bit field after
 * it holds can_identifier in its low 29 bits. The payload follows, then
 * pad zero bytes up to the next quadlet.
 */
#define CAN_HDR_LEN	 16
#define CAN_ID_OFF	 12
#define CAN_BRIEF_ID_OFF 4
#define CAN_FLAGS_OFF	 2
#define CAN_BUS_OFF	 3
#define CAN_BUS_MASK	 0x1f
#define F_PAD_SHIFT	 6
#define F_RTR		 0x10
#define F_EFF		 0x08
#define F_BRS		 0x04
#define F_FDF		 0x02
#define CLASSIC_MAX	 8

static void
put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static uint16_t
get_be16(const uint8_t *p)
{
	return ((uint16_t)(p[0] << 8 | p[1]));
}

static uint32_t
get_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
	    (uint32_t)p[2] << 8 | (uint32_t)p[3]);
}

/*
 * True if len is a CAN FD payload length: 0 to 8, 12, 16, 20, 24, 32, 48
 * or 64 bytes. ACF carries the length in bytes, not as a DLC.
 */
static bool
fd_len_ok(size_t len)
{
	if (len <= CLASSIC_MAX)
		return (true);
	if (len <= 24)
		return (len % 4 == 0);
	return (len == 32 || len == 48 || len == FRAME_MAX);
}

/* True if f is a data frame that CAN or CAN FD can carry. */
static bool
frame_ok(const struct frame *f)
{
	if (f->id > (f->ext ? FRAME_EFF_MASK : FRAME_SFF_MASK))
		return (false);
	if (f->fd)
		return (fd_len_ok(f->len));
	return (!f->brs && f->len <= CLASSIC_MAX);
}

/*
 * Writes f as one NTSCF packet holding one ACF CAN Brief message, at buf
 * (the byte after the EtherType). Uses and then advances tx->seq.
 * Returns the bytes written, or 0 if f is not a valid frame, tx->bus_id
 * does not fit, or buflen is too small. ACF_PDU_MAX bytes are always
 * enough.
 */
size_t
acf_encode(struct acf_tx *tx, const struct frame *f, uint8_t *buf,
    size_t buflen)
{
	uint8_t *m;
	size_t mlen, pad, total;
	uint8_t flags;

	if (!frame_ok(f) || tx->bus_id > CAN_BUS_MASK)
		return (0);
	mlen = ACF_CAN_BRIEF_HDR_LEN + f->len;
	pad = (QUADLET - mlen % QUADLET) % QUADLET;
	mlen += pad;
	total = ACF_NTSCF_HDR_LEN + mlen;
	if (buflen < total)
		return (0);

	buf[0] = NTSCF_SUBTYPE;
	buf[1] = (uint8_t)(NTSCF_SV | mlen >> NTSCF_DATA_LEN_HI);
	buf[2] = (uint8_t)mlen;
	buf[3] = tx->seq;
	put_be32(buf + 4, (uint32_t)(tx->stream_id >> 32));
	put_be32(buf + 8, (uint32_t)tx->stream_id);

	m = buf + ACF_NTSCF_HDR_LEN;
	m[0] = (uint8_t)(MSG_CAN_BRIEF << 1 | (mlen / QUADLET) >> 8);
	m[1] = (uint8_t)(mlen / QUADLET);
	flags = (uint8_t)(pad << F_PAD_SHIFT);
	if (f->ext)
		flags |= F_EFF;
	if (f->fd)
		flags |= F_FDF;
	if (f->brs)
		flags |= F_BRS;
	m[CAN_FLAGS_OFF] = flags;
	m[CAN_BUS_OFF] = tx->bus_id;
	put_be32(m + CAN_BRIEF_ID_OFF, f->id);
	memcpy(m + ACF_CAN_BRIEF_HDR_LEN, f->data, f->len);
	memset(m + ACF_CAN_BRIEF_HDR_LEN + f->len, 0, pad);

	tx->seq++;
	return (total);
}

/*
 * Decodes one ACF CAN or ACF CAN Brief message of mlen bytes at m, mlen
 * already checked against the bytes left, and hands the frame to fn.
 * Returns ACF_OK or why the message is malformed.
 */
static enum acf_err
decode_can(const uint8_t *m, size_t mlen, unsigned type, acf_frame_fn *fn,
    void *arg, struct acf_rx_stats *st)
{
	struct frame f;
	size_t hdr, id_off, pad, dlen;
	uint8_t flags;

	/* The timestamp of ACF CAN is not used. */
	hdr = type == MSG_CAN ? CAN_HDR_LEN : ACF_CAN_BRIEF_HDR_LEN;
	id_off = type == MSG_CAN ? CAN_ID_OFF : CAN_BRIEF_ID_OFF;
	flags = m[CAN_FLAGS_OFF];
	pad = flags >> F_PAD_SHIFT;
	if (mlen < hdr + pad)
		return (ACF_MSG_LENGTH);
	dlen = mlen - hdr - pad;

	memset(&f, 0, sizeof(f));
	f.id = get_be32(m + id_off) & FRAME_EFF_MASK;
	f.ext = (flags & F_EFF) != 0;
	if (!f.ext && f.id > FRAME_SFF_MASK)
		return (ACF_ID);
	if ((flags & F_FDF) != 0) {
		if (dlen > FRAME_MAX || !fd_len_ok(dlen))
			return (ACF_DLEN);
		if ((flags & F_RTR) != 0)
			return (ACF_FLAGS);
		f.fd = true;
		f.brs = (flags & F_BRS) != 0;
	} else {
		if (dlen > CLASSIC_MAX)
			return (ACF_DLEN);
		if ((flags & F_RTR) != 0) {
			if (dlen != 0)
				return (ACF_DLEN);
			if (st != NULL)
				st->remote++;
			return (ACF_OK);
		}
	}
	f.len = (uint8_t)dlen;
	memcpy(f.data, m + hdr, dlen);
	fn(arg, m[CAN_BUS_OFF] & CAN_BUS_MASK, &f);
	return (ACF_OK);
}

/*
 * Decodes one packet of len bytes at buf (the byte after the EtherType).
 * Bytes after ntscf_data_length, such as Ethernet padding, are ignored.
 * Calls fn once per CAN data frame, in order. Messages of other ACF
 * types and remote frames are skipped and counted in *st, if st is not
 * NULL. Stops at the first malformed message: the frames before it have
 * been handed out, none after it. Returns ACF_OK or the first error, and
 * never reads outside buf[0..len).
 */
enum acf_err
acf_decode(const uint8_t *buf, size_t len, acf_frame_fn *fn, void *arg,
    struct acf_rx_stats *st)
{
	const uint8_t *m;
	size_t left, mlen;
	unsigned type;
	enum acf_err err;

	if (len < ACF_NTSCF_HDR_LEN)
		return (ACF_SHORT);
	if (buf[0] != NTSCF_SUBTYPE)
		return (ACF_NOT_NTSCF);
	if ((buf[1] & NTSCF_VERSION_MASK) != 0)
		return (ACF_VERSION);
	left = get_be16(buf + 1) & NTSCF_DATA_LEN_MASK;
	if (left > len - ACF_NTSCF_HDR_LEN)
		return (ACF_LENGTH);

	m = buf + ACF_NTSCF_HDR_LEN;
	while (left > 0) {
		/* A message is a whole number of quadlets. */
		if (left < QUADLET)
			return (ACF_MSG_LENGTH);
		type = get_be16(m) >> MSG_TYPE_SHIFT;
		mlen = (size_t)(get_be16(m) & MSG_LEN_MASK) * QUADLET;
		/* A zero length would never move on. */
		if (mlen == 0 || mlen > left)
			return (ACF_MSG_LENGTH);
		if (type == MSG_CAN || type == MSG_CAN_BRIEF) {
			err = decode_can(m, mlen, type, fn, arg, st);
			if (err != ACF_OK)
				return (err);
		} else if (st != NULL)
			st->unknown++;
		m += mlen;
		left -= mlen;
	}
	return (ACF_OK);
}
