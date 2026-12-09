/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/* Tests of the track's header and the music stream's packets. */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "music.h"
#include "t.h"

/* A track header as tools/music-image.py writes it. */
static void
track_hdr(uint8_t *h, uint16_t version, uint32_t rate, uint32_t frames)
{
	memcpy(h, "MONO", 4);
	h[4] = (uint8_t)version;
	h[5] = (uint8_t)(version >> 8);
	h[6] = 0;
	h[7] = 0;
	for (int i = 0; i < 4; i++) {
		h[8 + i] = (uint8_t)(rate >> (8 * i));
		h[12 + i] = (uint8_t)(frames >> (8 * i));
	}
}

static uint32_t
be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
	    (uint32_t)p[2] << 8 | p[3]);
}

static uint16_t
be16(const uint8_t *p)
{
	return ((uint16_t)(p[0] << 8 | p[1]));
}

static void
test_track_parse(void)
{
	uint8_t h[MUSIC_TRACK_HDR];
	struct music_track t;
	const size_t part = 0x600000;

	/* The 38.4 s demo track, and the longest the partition holds. */
	track_hdr(h, 1, 48000, 1843200);
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_OK);
	CHECK(t.rate == 48000 && t.frames == 1843200);
	track_hdr(h, 1, 44100, (part - MUSIC_TRACK_HDR) / 2);
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_OK);
	CHECK(t.rate == 44100);

	/* One frame more than it holds, none at all. */
	track_hdr(h, 1, 44100, (part - MUSIC_TRACK_HDR) / 2 + 1);
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_SIZE);
	track_hdr(h, 1, 48000, 0);
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_SIZE);
	track_hdr(h, 1, 48000, 1);
	CHECK(music_track_parse(h, 4, &t) == MUSIC_TRACK_SIZE);

	track_hdr(h, 2, 48000, 100);
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_VERSION);
	track_hdr(h, 0x0101, 48000, 100);
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_VERSION);
	track_hdr(h, 1, 32000, 100);
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_RATE);

	/* Erased flash, and a header with a wrong letter. */
	memset(h, 0xff, sizeof(h));
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_NONE);
	track_hdr(h, 1, 48000, 100);
	h[3] = 'o';
	CHECK(music_track_parse(h, part, &t) == MUSIC_TRACK_NONE);

	CHECK(strcmp(music_track_err_name(MUSIC_TRACK_NONE), "no track") == 0);
}

static void
test_packet_frames(void)
{
	CHECK(music_packet_frames(48000) == 240);
	CHECK(music_packet_frames(44100) == 220);
	CHECK(music_packet_frames(48000) <= MUSIC_MAX_FRAMES);
}

/* The header, and each mono frame in both channels, in order. */
static void
test_packet(void)
{
	uint8_t buf[MUSIC_PACKET_MAX];
	uint8_t pcm[2 * 300];
	struct music_track t = { 48000, 300 };
	size_t len;

	for (size_t i = 0; i < sizeof(pcm); i++)
		pcm[i] = (uint8_t)(i * 7 + 1);
	memset(buf, 0xee, sizeof(buf));
	len = music_packet(buf, 0xaf68, 0x01020304, &t, pcm, 10, 240);
	CHECK(len == MUSIC_HDR + 240 * MUSIC_FRAME);
	CHECK(len == 976);
	CHECK(buf[0] == 'M' && buf[1] == 'S');
	CHECK(buf[2] == 1);
	CHECK(buf[3] == 0);
	CHECK(be16(buf + 4) == 0xaf68);
	CHECK(be16(buf + 6) == 240);
	CHECK(be32(buf + 8) == 0x01020304);
	CHECK(be32(buf + 12) == 48000);
	for (size_t i = 0; i < 240; i++) {
		const uint8_t *f = buf + MUSIC_HDR + i * MUSIC_FRAME;
		const uint8_t *s = pcm + (10 + i) * 2;

		CHECK(f[0] == s[0] && f[1] == s[1]);
		CHECK(f[2] == s[0] && f[3] == s[1]);
	}
	/* Nothing written after the packet. */
	CHECK(buf[len] == 0xee);
}

/* At the track's end, the packet goes on from its start. */
static void
test_packet_wraps(void)
{
	uint8_t buf[MUSIC_PACKET_MAX];
	uint8_t pcm[2 * 100];
	struct music_track t = { 44100, 100 };
	uint32_t want;
	size_t len;

	for (size_t i = 0; i < 100; i++) {
		pcm[2 * i] = (uint8_t)i;
		pcm[2 * i + 1] = (uint8_t)(0x80 | i);
	}
	len = music_packet(buf, 1, 0, &t, pcm, 90, 220);
	CHECK(len == MUSIC_HDR + 220 * MUSIC_FRAME);
	for (size_t i = 0; i < 220; i++) {
		const uint8_t *f = buf + MUSIC_HDR + i * MUSIC_FRAME;

		want = (uint32_t)((90 + i) % 100);
		CHECK(f[0] == want && f[1] == (0x80 | want));
		CHECK(f[2] == want && f[3] == (0x80 | want));
	}
}

static void
test_packet_end(void)
{
	uint8_t buf[MUSIC_PACKET_MAX];
	size_t len;

	len = music_packet_end(buf, 0x1234, 77, 44100);
	CHECK(len == MUSIC_HDR);
	CHECK(buf[0] == 'M' && buf[1] == 'S' && buf[2] == 1);
	CHECK(buf[3] == MUSIC_FLAG_END);
	CHECK(be16(buf + 4) == 0x1234);
	CHECK(be16(buf + 6) == 0);
	CHECK(be32(buf + 8) == 77);
	CHECK(be32(buf + 12) == 44100);
}

int
main(void)
{
	T_RUN(test_track_parse);
	T_RUN(test_packet_frames);
	T_RUN(test_packet);
	T_RUN(test_packet_wraps);
	T_RUN(test_packet_end);
	return (t_done());
}
