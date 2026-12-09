/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The track and the packets of the music stream. See music.h.
 */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "music.h"

#define TRACK_VERSION  1
#define PACKET_VERSION 1

static uint32_t
get_le16(const uint8_t *p)
{
	return ((uint32_t)p[0] | (uint32_t)p[1] << 8);
}

static uint32_t
get_le32(const uint8_t *p)
{
	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

static void
put_be16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)v;
}

static void
put_be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

/*
 * Reads the track's header, the first MUSIC_TRACK_HDR bytes of a
 * partition of part_size bytes, into *t.
 */
enum music_track_err
music_track_parse(const uint8_t *hdr, size_t part_size, struct music_track *t)
{
	uint32_t rate, frames;

	if (memcmp(hdr, "MONO", 4) != 0)
		return (MUSIC_TRACK_NONE);
	if (get_le16(hdr + 4) != TRACK_VERSION)
		return (MUSIC_TRACK_VERSION);
	rate = get_le32(hdr + 8);
	if (rate != 44100 && rate != 48000)
		return (MUSIC_TRACK_RATE);
	frames = get_le32(hdr + 12);
	if (frames == 0 || part_size < MUSIC_TRACK_HDR ||
	    frames > (part_size - MUSIC_TRACK_HDR) / MUSIC_TRACK_FRAME)
		return (MUSIC_TRACK_SIZE);
	t->rate = rate;
	t->frames = frames;
	return (MUSIC_TRACK_OK);
}

const char *
music_track_err_name(enum music_track_err e)
{
	switch (e) {
	case MUSIC_TRACK_OK:
		return ("a track");
	case MUSIC_TRACK_NONE:
		return ("no track");
	case MUSIC_TRACK_VERSION:
		return ("a track of another version");
	case MUSIC_TRACK_RATE:
		return ("a track at a rate other than 44100 or 48000 Hz");
	case MUSIC_TRACK_SIZE:
		return ("a track longer than the partition");
	}
	return ("?");
}

/* The frames in each packet at rate: MUSIC_PACKET_MS of music. */
uint16_t
music_packet_frames(uint32_t rate)
{
	return ((uint16_t)(rate * MUSIC_PACKET_MS / 1000));
}

static void
put_hdr(uint8_t *buf, uint8_t flags, uint16_t id, uint16_t n, uint32_t seq,
    uint32_t rate)
{
	buf[0] = 'M';
	buf[1] = 'S';
	buf[2] = PACKET_VERSION;
	buf[3] = flags;
	put_be16(buf + 4, id);
	put_be16(buf + 6, n);
	put_be32(buf + 8, seq);
	put_be32(buf + 12, rate);
}

/*
 * Writes into buf the packet of stream id with sequence number seq: n
 * frames of the track *t, whose frames are at pcm, from frame pos on. At
 * the track's end it goes on from its start, so the track plays again
 * and again. Each frame goes into both channels. n is at most
 * MUSIC_MAX_FRAMES and pos below t->frames. Returns the packet's length.
 */
size_t
music_packet(uint8_t *buf, uint16_t id, uint32_t seq,
    const struct music_track *t, const uint8_t *pcm, uint32_t pos, uint16_t n)
{
	const uint8_t *src;
	uint8_t *dst;

	put_hdr(buf, 0, id, n, seq, t->rate);
	dst = buf + MUSIC_HDR;
	for (uint16_t i = 0; i < n; i++) {
		src = pcm + (size_t)pos * MUSIC_TRACK_FRAME;
		dst[0] = src[0];
		dst[1] = src[1];
		dst[2] = src[0];
		dst[3] = src[1];
		dst += MUSIC_FRAME;
		if (++pos == t->frames)
			pos = 0;
	}
	return (MUSIC_HDR + (size_t)n * MUSIC_FRAME);
}

/*
 * Writes into buf the last packet of stream id, which holds no frames,
 * with sequence number seq. Returns its length.
 */
size_t
music_packet_end(uint8_t *buf, uint16_t id, uint32_t seq, uint32_t rate)
{
	put_hdr(buf, MUSIC_FLAG_END, id, 0, seq, rate);
	return (MUSIC_HDR);
}
