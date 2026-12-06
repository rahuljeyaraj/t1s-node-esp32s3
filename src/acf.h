/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * IEEE 1722 codec for CAN frames on the 10BASE-T1S bus: an NTSCF
 * (non-time-synchronous control format) packet, version 0, holding ACF
 * CAN Brief messages, sent as raw Ethernet with EtherType 0x22F0. The
 * layout is that of IEEE 1722-2016. All fields are big-endian.
 *
 * The node sends one CAN frame per packet, in one ACF CAN Brief message.
 * It takes ACF CAN Brief and ACF CAN messages, several per packet.
 * docs/frames.md describes the packet.
 *
 * Ported from the codec of qnx-t1s-can-gateway (src/acf.c, the same
 * author, Apache-2.0), cut down to what the node needs: no UDP form, and
 * remote frames are skipped. The packets are the same, so the gateway
 * and the node understand each other.
 *
 * Plain C99 with standard headers only, so the host tests build it.
 */

#ifndef ACF_H
#define ACF_H

#include <stddef.h>
#include <stdint.h>

#include "frames.h"

/* EtherType of IEEE 1722 frames. */
#define ACF_ETHERTYPE 0x22f0

/* The NTSCF header, version 0. */
#define ACF_NTSCF_HDR_LEN 12
/* The ACF CAN Brief header, up to the payload. */
#define ACF_CAN_BRIEF_HDR_LEN 8

/*
 * The largest packet acf_encode() writes, after the EtherType: the NTSCF
 * header and one ACF CAN Brief message with a 64-byte payload, which
 * needs no pad.
 */
#define ACF_PDU_MAX (ACF_NTSCF_HDR_LEN + ACF_CAN_BRIEF_HDR_LEN + FRAME_MAX)

/* The sender's state for acf_encode(). */
struct acf_tx {
	uint64_t stream_id; /* source MAC << 16 | stream index */
	uint8_t seq;	    /* sequence_num of the next packet; wraps */
	uint8_t bus_id;	    /* can_bus_id, 0 to 31 */
};

/* acf_decode() results. */
enum acf_err {
	ACF_OK,
	ACF_SHORT,	/* shorter than the NTSCF header */
	ACF_NOT_NTSCF,	/* subtype is not NTSCF */
	ACF_VERSION,	/* NTSCF version is not 0 */
	ACF_LENGTH,	/* ntscf_data_length beyond the packet */
	ACF_MSG_LENGTH, /* acf_msg_length zero, too short or past the end */
	ACF_ID,		/* 11-bit identifier above 0x7ff */
	ACF_DLEN,	/* not a CAN or CAN FD payload length */
	ACF_FLAGS,	/* a remote frame in CAN FD format */
};

/* What acf_decode() counted besides the frames it handed out. */
struct acf_rx_stats {
	uint32_t unknown; /* messages of other ACF types, skipped */
	uint32_t remote;  /* remote frames, skipped */
};

/*
 * Called by acf_decode() once per CAN frame, with the message's
 * can_bus_id. f is valid only during the call.
 */
typedef void acf_frame_fn(void *arg, uint8_t bus_id, const struct frame *f);

size_t acf_encode(struct acf_tx *tx, const struct frame *f, uint8_t *buf,
    size_t buflen);
enum acf_err acf_decode(const uint8_t *buf, size_t len, acf_frame_fn *fn,
    void *arg, struct acf_rx_stats *st);

#endif /* ACF_H */
