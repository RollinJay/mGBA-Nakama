/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef M_MIX_PRIVATE_H
#define M_MIX_PRIVATE_H

#include <mgba/feature/mix.h>

CXX_GUARD_START

#include <mgba/core/core.h>
#include <mgba/core/log.h>
#include <mgba/internal/gb/audio.h>
#include <mgba-util/table.h>
#include <mgba-util/threading.h>

#include "media.h"
#ifdef M_CORE_GBA
#include "mp2k.h"
#endif

mLOG_DECLARE_CATEGORY(MIX);

#define MIX_VOICES 48
#define MIX_TAPS 16
#define MIX_PHASES 64
#define MIX_CHUNK 256
#define MIX_PLAYERS 16

enum mMixLoop {
	MIX_LOOP_AUTO = -1, // as the game's song does
	MIX_LOOP_NO = 0,
	MIX_LOOP_YES = 1,
};

/* What is played in place of one of the game's songs */
struct mMixSong {
	char* path; // NULL for silence
	float volume;
	enum mMixLoop loop;
	double loopStart;
	double loopEnd;
	bool resume;
	int savedVoice;
	bool broken;
};

enum mMixTrigger {
	MIX_TRIGGER_SONG,
	MIX_TRIGGER_MEMORY,
};

struct mMixVideo {
	char* path;
	enum mMixTrigger trigger;
	int song;
	uint32_t address;
	int width;
	uint32_t value;
	bool armed;
	bool hold;
	bool skip;
	float volume;
	uint32_t press; // keys to press once it ends
	struct mMixVideo* next;
};

enum mMixVoiceKind {
	MIX_VOICE_SOUND,
	MIX_VOICE_MUSIC,
	MIX_VOICE_VIDEO,
};

struct mMixVoice {
	int id; // 0 when free
	enum mMixVoiceKind kind;
	struct mMixMedia* media;
	bool ownsMedia;
	const struct mMixSound* sound;
	size_t soundPosition;
	bool forSong;  // if it can't be played, the song's player takes it away
	bool started;
	bool paused;
	bool pausing;
	bool stopping;
	bool ended;    // the source has no more
	float volume;  // what the mix asked for
	float pan;     // -1 to 1
	float fade;    // 0 to 1
	float fadeTo;
	float fadeStep; // per second
	float gameVolume;
	float gameVolumeTo;

	unsigned inRate;
	unsigned outRate;
	float input[(MIX_TAPS + MIX_CHUNK) * 2];
	int inputFill;
	double position; // in input, of the first tap
	float kernel[MIX_PHASES + 1][MIX_TAPS];
};

struct mMixPlayer {
	uint32_t address;
	struct mMixSong* song;
	int voice;
	bool replaced;
	int idleFrames;
};

struct mMixCache {
	Thread thread;
	bool running;
	Mutex mutex;
	bool quit;
	struct Table sounds; // by path; a sound without samples can't be kept in memory
	char** paths;
	size_t nPaths;
};

struct mMix {
	struct mAudioMixin mixin;
	struct mMixInfo info;
	struct mMixOptions options;
	struct mCore* core;
	struct VideoBackend* backend;
	unsigned scale;
	float volume;
	float musicVolume;
	float effectVolume;

	struct mMixVoice voices[MIX_VOICES];
	int nextVoice;
	int music; // the voice that the script's music plays on
	struct mMixCache cache;

	struct Table songs;
	struct mMixVideo* videos;
	uint32_t songTable;
#ifdef M_CORE_GBA
	struct mMP2k mp2k;
	struct mMixPlayer players[MIX_PLAYERS];
	bool hasMargins;
	int margins[4]; // left, right, top, bottom
	int marginBg[4];
	bool marginObj;
#endif
	uint8_t scriptMute;
	bool hidden;

	struct {
		struct mMixMedia* media;
		int voice;
		bool started;
		bool hold;
		bool skip;
		uint32_t press;
		double time;
		bool wasPressed;
		bool leaving;   // over, but the key that skipped it is still down
		int leaveFrames;
		int width;
		int height;
		bool ended;     // the script has yet to hear about it
	} video;
	double holdRemainder;

	uint32_t keys;
	int keyFrames;

#ifdef ENABLE_SCRIPTING
	struct mScriptContext* script;
#endif
};

char* mMixFile(const struct mMix*, const char* name);

/* The voice's id, or 0 */
int mMixPlay(struct mMix*, const char* path, enum mMixVoiceKind kind, float volume, const struct mMixMediaOptions*);
struct mMixVoice* mMixGetVoice(struct mMix*, int id);
void mMixStopVoice(struct mMix*, int id, double fade);
void mMixPauseVoice(struct mMix*, int id, double fade);
void mMixResumeVoice(struct mMix*, int id, double fade);

bool mMixPlayVideo(struct mMix*, const char* path, bool hold, bool skip, float volume, uint32_t press);
void mMixStopVideo(struct mMix*);

void mMixReplaceSong(struct mMix*, uint32_t song, const struct mMixSong*);
void mMixRestoreSong(struct mMix*, uint32_t song);
void mMixPress(struct mMix*, uint32_t keys, int frames);

#ifdef ENABLE_SCRIPTING
void mMixScriptInit(struct mMix*);
void mMixScriptDeinit(struct mMix*);
/* Runs the callbacks for an event, with up to two numbers */
void mMixScriptTrigger(struct mMix*, const char* event, int nArgs, int a, int b);
#endif

CXX_GUARD_END

#endif
