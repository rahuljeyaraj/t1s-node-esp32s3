/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The music: the track in the partition music, and the packets of the
 * music stream that carry it to music-rx on the Pi. Plain C, so the host
 * tests build it. music_task.h sends the packets.
 *
 * The track, as tools/music-image.py writes it. The numbers are
 * little-endian.
 *
 *	Byte	Size	Field
 *	0	4	"MONO"
 *	4	2	version, 1
 *	6	2	0
 *	8	4	sample rate in Hz, 44100 or 48000
 *	12	4	frames
 *	16		the frames, 16-bit mono PCM, 2 bytes each
 *
 * A packet of the stream, as docs/usage.md of qnx-demo-app describes it:
 * a 16-byte header, then the frames as 16-bit stereo PCM, little-endian,
 * left first. The numbers in the header are big-endian.
 *
 *	Byte	Size	Field
 *	0	2	"MS"
 *	2	1	version, 1
 *	3	1	flags; bit 0 is END, the sender's last packet
 *	4	2	stream ID, new each time the sender starts
 *	6	2	frames in the packet
 *	8	4	sequence number, 0 for the first packet
 *	12	4	sample rate in Hz
 *
 * The track is mono, so that it takes half the flash of a stereo one.
 * Each packet carries every frame twice, in the left and the right
 * channel.
 */

#ifndef MUSIC_H
#define MUSIC_H

#include <stddef.h>
#include <stdint.h>

/* The track's header, and the bytes of one of its frames. */
#define MUSIC_TRACK_HDR	  16
#define MUSIC_TRACK_FRAME 2

/* The packet's header, the bytes of one of its frames, the most frames
 * one packet holds, and the flag END. */
#define MUSIC_HDR	 16
#define MUSIC_FRAME	 4
#define MUSIC_MAX_FRAMES 364
#define MUSIC_FLAG_END	 0x01

/* The music in each packet: 5 ms, as tools/music-send.py sends it. */
#define MUSIC_PACKET_MS 5

/* The largest packet. */
#define MUSIC_PACKET_MAX (MUSIC_HDR + MUSIC_MAX_FRAMES * MUSIC_FRAME)

/* The track's sample rate and length, from music_track_parse(). */
struct music_track {
	uint32_t rate;
	uint32_t frames;
};

/* What music_track_parse() found. */
enum music_track_err {
	MUSIC_TRACK_OK,
	MUSIC_TRACK_NONE,    /* no "MONO": the partition holds no track */
	MUSIC_TRACK_VERSION, /* a version other than 1 */
	MUSIC_TRACK_RATE,    /* neither 44100 nor 48000 Hz */
	MUSIC_TRACK_SIZE,    /* no frames, or more than the partition holds */
};

enum music_track_err music_track_parse(const uint8_t *hdr, size_t part_size,
    struct music_track *t);
const char *music_track_err_name(enum music_track_err e);

uint16_t music_packet_frames(uint32_t rate);
size_t music_packet(uint8_t *buf, uint16_t id, uint32_t seq,
    const struct music_track *t, const uint8_t *pcm, uint32_t pos, uint16_t n);
size_t music_packet_end(uint8_t *buf, uint16_t id, uint32_t seq, uint32_t rate);

#endif /* MUSIC_H */
