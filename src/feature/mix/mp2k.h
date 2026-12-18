/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef M_MIX_MP2K_H
#define M_MIX_MP2K_H

#include <mgba-util/common.h>

CXX_GUARD_START

#include <mgba/internal/gba/audio.h>

/* Watches MP2K, Nintendo's sound engine that most GBA games have, for mixes (doc/mixes.md):
 * which songs play, and how loud. It only reads the game's memory. For a song that is
 * replaced by something else, it takes the song's notes out of what is heard, and makes the
 * rest of the engine's sound itself, since the game has already mixed them together. */

#define MP2K_MAX_PLAYERS 16
#define MP2K_MAX_TRACKS 16
#define MP2K_MAX_SONGS 4096

struct GBA;

enum mMP2kSongState {
	MP2K_SONG_NONE = 0, // nothing, or it played to its end
	MP2K_SONG_PLAYING,
	MP2K_SONG_PAUSED,   // or stopped: the engine does not tell them apart
};

struct mMP2kPlayer {
	uint32_t address;
	uint32_t header;  // of the song
	int song;         // its number, or -1 if it isn't in the song table
	enum mMP2kSongState state;
	uint32_t clock;
	float volume;     // what the game set or is fading to, 0 to 1 or a little more
	uint32_t tracks;
	int trackCount;
	bool started;     // in this frame
	bool replaced;    // set by the caller
};

struct mMP2kVoice {
	bool active;
	bool muted;       // it belongs to a song that is replaced
	bool loops;
	bool compressed;
	bool reverse;
	uint32_t wave;
	uint32_t data;
	uint32_t size;
	uint32_t loopStart;
	double position;
	double step;      // in samples per second
	float left;
	float right;
	float targetLeft;
	float targetRight;
	int8_t block[64]; // of compressed sound, unpacked
	uint32_t blockIndex;
};

struct mMP2k {
	struct GBA* gba;
	bool active;      // the game has the engine, and it has started
	uint32_t context;

	uint32_t songTable;
	int songCount;
	bool tableSearched;

	struct mMP2kPlayer players[MP2K_MAX_PLAYERS];
	int nPlayers;

	struct mMP2kVoice voices[MP2K_MAX_SOUND_CHANNELS];
	bool anyReplaced;
	uint8_t mute;     // as in struct mAudioMixin
	float gainLeftA;
	float gainLeftB;
	float gainRightA;
	float gainRightB;
	uint8_t reverb;
	unsigned reverbFrames;
	float* echo;      // stereo
	size_t echoSize;
	size_t echoPosition;
};

void mMP2kInit(struct mMP2k*, struct GBA*);
void mMP2kDeinit(struct mMP2k*);
void mMP2kReset(struct mMP2k*);

/* Where the song table is, for a game where it isn't found by itself */
void mMP2kSetSongTable(struct mMP2k*, uint32_t address);

/* Reads what the players do; once per frame */
void mMP2kUpdate(struct mMP2k*);
/* Then, when the players' replaced fields are set, what is to be heard */
void mMP2kUpdateVoices(struct mMP2k*);

/* Adds the sound of the songs that are not replaced, if any is */
void mMP2kRender(struct mMP2k*, float* samples, size_t count, unsigned rate);

/* Whether a song goes on forever */
bool mMP2kSongLoops(struct mMP2k*, uint32_t header);
/* The header of a song, or 0 */
uint32_t mMP2kSongHeader(struct mMP2k*, int song);

CXX_GUARD_END

#endif
