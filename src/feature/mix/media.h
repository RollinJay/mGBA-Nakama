/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef M_MIX_MEDIA_H
#define M_MIX_MEDIA_H

#include <mgba-util/common.h>

CXX_GUARD_START

/* Sound and video files for mixes (doc/mixes.md), decoded with FFmpeg on a thread of their
 * own. Sound comes out as 16-bit stereo at the file's own rate. */

struct mMixMedia;

struct mMixMediaOptions {
	bool video;       // decode the picture too
	bool loop;
	// Where a loop goes, in seconds; below 0 for what the file says in its LOOPSTART and
	// LOOPLENGTH (or LOOPEND) tags, or else all of it
	double loopStart;
	double loopEnd;
};

struct mMixPicture {
	uint8_t* pixels; // R, G, B, A
	int width;
	int height;
	double time;
};

/* A whole sound in memory */
struct mMixSound {
	int16_t* samples;
	size_t count; // in stereo pairs
	unsigned rate;
};

bool mMixMediaSupported(void);

/* Starts to open a file; it never blocks. A file that can't be opened ends at once. */
struct mMixMedia* mMixMediaOpen(const char* path, const struct mMixMediaOptions*);
void mMixMediaClose(struct mMixMedia*);

/* Whether the file is open and there is something to play, or it failed */
bool mMixMediaReady(struct mMixMedia*);
/* Waits for that */
void mMixMediaWait(struct mMixMedia*);
bool mMixMediaFailed(struct mMixMedia*);
/* 0 when there is no sound; valid once ready */
unsigned mMixMediaRate(const struct mMixMedia*);
/* In seconds, 0 when unknown; valid once ready */
double mMixMediaDuration(const struct mMixMedia*);

/* Takes up to count stereo pairs. It waits for the decoder if that is behind, so fewer means
 * that the sound ended. */
size_t mMixMediaRead(struct mMixMedia*, int16_t* samples, size_t count);

/* The picture for a time in seconds, or NULL if it is the same as in the last call. It stays
 * valid until the next call. *ended is set once the last picture has been shown for its time. */
const struct mMixPicture* mMixMediaPicture(struct mMixMedia*, double time, bool* ended);

/* Loads a whole file, unless it plays for longer than maxSeconds */
bool mMixSoundLoad(struct mMixSound*, const char* path, double maxSeconds);
void mMixSoundDeinit(struct mMixSound*);

CXX_GUARD_END

#endif
