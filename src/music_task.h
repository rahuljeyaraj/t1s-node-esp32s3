/*
 * SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The music sender: the node streams the track in its partition music to
 * music-rx on the Pi, paced in real time, again and again until it is
 * stopped. It is for the PLCA scene of qnx-demo-app, where the node's
 * music shares the bus with a large download from the laptop. The
 * console's "music" turns it on and off. music.h describes the track and
 * the packets.
 */

#ifndef MUSIC_TASK_H
#define MUSIC_TASK_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "music.h"

/* The sender's state, from music_get(). */
struct music_counts {
	bool on;
	struct music_track track; /* rate 0 while there is no track */
	uint32_t pos;		  /* the frame of the next packet */
	uint32_t sent;		  /* packets the network stack took */
	uint32_t refused;	  /* packets it had no room for */
	uint32_t stalls;	  /* times the sender fell 0.2 s behind */
};

esp_err_t music_set(bool on);
const char *music_get(struct music_counts *c);

#endif /* MUSIC_TASK_H */
