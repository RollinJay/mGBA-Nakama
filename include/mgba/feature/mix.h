/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef M_MIX_H
#define M_MIX_H

#include <mgba-util/common.h>

CXX_GUARD_START

/* Mixes (doc/mixes.md): folders that add their own music, sounds, videos, wider screen and
 * scripts to a game, as a layer on top of it. The game runs unchanged, so its savestates and
 * online matches do too.
 *
 * Everything here is called on the thread that runs the core, or while that is stopped. */

struct mCore;
struct mCoreThread;
struct mLogger;
struct mScriptContext;
struct VideoBackend;

/* What a mix's mix.ini says about it */
struct mMixInfo {
	char* path;
	char* name;
	char* author;
	char* description;
	char* games;  // codes or CRC32s, separated by commas or spaces
	char* script; // a file name or NULL
	char* patch;  // a file name or NULL
};

/* Reads the mix.ini in a folder. Without one it returns false. */
bool mMixInfoLoad(struct mMixInfo*, const char* path);
void mMixInfoDeinit(struct mMixInfo*);
/* Whether a mix is for the game that a core has loaded. crc32 is that of the unpatched ROM. */
bool mMixInfoMatches(const struct mMixInfo*, const struct mCore*, uint32_t crc32);

struct mMixOptions {
	/* The core is part of a match, so that the mix must not change it: writes to the game
	 * do nothing, and the game can't be held during a video. */
	bool online;
	struct mLogger* logger;  // for the script's console and files that are loaded ahead, or NULL
	/* Called to add to the script's context before the script runs */
	void (*setupScript)(struct mScriptContext*, void* user);
	void* user;
};

struct mMix;

/* NULL when there is no mix in the folder */
struct mMix* mMixOpen(const char* path, const struct mMixOptions*);
void mMixClose(struct mMix*);
const struct mMixInfo* mMixGetInfo(const struct mMix*);

/* Puts the mix on a core that has its game loaded. The core must be taken away, with NULL,
 * before it is destroyed. */
void mMixSetCore(struct mMix*, struct mCore*);
void mMixSetVideoBackend(struct mMix*, struct VideoBackend*);
/* Pixels on a side for each of the game's, which script coordinates are in */
void mMixSetVideoScale(struct mMix*, unsigned scale);
/* The script's context, or NULL when the mix has no script */
struct mScriptContext* mMixScriptContext(struct mMix*);
/* Whether the script wants to be told when the game gets to an address, which takes a debugger */
bool mMixNeedsDebugger(const struct mMix*);

/* Volume of everything the mix plays, 1 for what its files have */
void mMixSetVolume(struct mMix*, float volume);

/* For the thread that runs the core. The thread calls these itself once the mix is in its
 * mix field. The script runs from mMixStarted on, as it can draw from its first line.
 * mMixStopped takes the core and the video backend away. */
void mMixStarted(struct mMix*);
void mMixReset(struct mMix*);
void mMixStopped(struct mMix*);
/* Whether a video is to be shown in place of the next frame */
bool mMixHoldsGame(const struct mMix*);
/* Makes the sound of one frame of it, and returns how many samples that is */
size_t mMixHoldFrame(struct mMix*, int16_t* samples, size_t maxSamples);

/* For matches. Between frames that are shown, the game may go back and play some again; these
 * are not to be heard, and the mix only looks at the ones that are shown. */
void mMixSetHidden(struct mMix*, bool hidden);
void mMixFrame(struct mMix*);
/* The keys that the mix holds down */
uint32_t mMixKeys(const struct mMix*);

/* What plays, for people who make mixes */
struct mMixSongStatus {
	int player;
	int song;        // -1 when the number is not known
	uint32_t header;
	bool playing;
	bool replaced;
};
/* Returns how many of the game's music players there are, 0 if its sound engine is not known */
int mMixGetSongs(const struct mMix*, struct mMixSongStatus* out, int max);

/* Whether this build can play sound and video files */
bool mMixCanPlayFiles(void);

CXX_GUARD_END

#endif
