/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "mix-private.h"

#include <mgba/feature/video-backend.h>
#ifdef M_CORE_GB
#include <mgba/internal/gb/gb.h>
#endif
#ifdef M_CORE_GBA
#include <mgba/gba/core.h>
#include <mgba/internal/gba/gba.h>
#include <mgba/internal/gba/widescreen.h>
#endif
#include <mgba-util/configuration.h>
#include <mgba-util/formatting.h>
#include <mgba-util/string.h>
#include <mgba-util/vfs.h>

#ifdef ENABLE_SCRIPTING
#include <mgba/script.h>
#endif

#include <ctype.h>

mLOG_DEFINE_CATEGORY(MIX, "Mixes", "feature.mix");

#define FRAME_CYCLES 280896
#define FREQUENCY 16777216
// Music is mastered louder than the GBA can get
#define BASE_VOLUME 0.7f
// Sounds no longer than this stay in memory
#define CACHED_SECONDS 15
#define MAX_SAVED_VOICES 8
#define SKIP_KEY 0x8 // Start, on both systems
#define PRESS_FRAMES 4

static const char* const _keyNames[] = { "a", "b", "select", "start", "right", "left", "up", "down", "r", "l" };

bool mMixCanPlayFiles(void) {
	return mMixMediaSupported();
}

/* mix.ini */

static char* _getString(const struct Configuration* config, const char* section, const char* key) {
	const char* value = ConfigurationGetValue(config, section, key);
	return value && *value ? strdup(value) : NULL;
}

static char* _join(const char* directory, const char* name) {
	if (name[0] == '/' || name[0] == '\\' || (name[0] && name[1] == ':')) {
		return strdup(name);
	}
	size_t size = strlen(directory) + strlen(name) + 2;
	char* path = malloc(size);
	snprintf(path, size, "%s%s%s", directory, PATH_SEP, name);
	return path;
}

char* mMixFile(const struct mMix* mix, const char* name) {
	return _join(mix->info.path, name);
}

static bool _readConfig(struct Configuration* config, const char* directory) {
	ConfigurationInit(config);
	char* path = _join(directory, "mix.ini");
	bool ok = ConfigurationRead(config, path);
	free(path);
	if (!ok) {
		ConfigurationDeinit(config);
	}
	return ok;
}

static void _loadInfo(struct mMixInfo* info, const struct Configuration* config, const char* path) {
	memset(info, 0, sizeof(*info));
	info->path = strdup(path);
	info->name = _getString(config, "mix", "name");
	info->author = _getString(config, "mix", "author");
	info->description = _getString(config, "mix", "description");
	info->games = _getString(config, "mix", "games");
	info->script = _getString(config, "mix", "script");
	info->patch = _getString(config, "mix", "patch");
	if (!info->name) {
		const char* name = path;
		const char* c;
		for (c = path; *c; ++c) {
			if ((*c == '/' || *c == '\\') && c[1]) {
				name = c + 1;
			}
		}
		info->name = strdup(name);
	}
}

bool mMixInfoLoad(struct mMixInfo* info, const char* path) {
	struct Configuration config;
	if (!_readConfig(&config, path)) {
		return false;
	}
	_loadInfo(info, &config, path);
	ConfigurationDeinit(&config);
	return true;
}

void mMixInfoDeinit(struct mMixInfo* info) {
	free(info->path);
	free(info->name);
	free(info->author);
	free(info->description);
	free(info->games);
	free(info->script);
	free(info->patch);
	memset(info, 0, sizeof(*info));
}

bool mMixInfoMatches(const struct mMixInfo* info, const struct mCore* core, uint32_t crc32) {
	if (!info->games) {
		return false;
	}
	struct mGameInfo game;
	memset(&game, 0, sizeof(game));
	core->getGameInfo(core, &game);
	const char* c = info->games;
	while (*c) {
		size_t length = strcspn(c, ", \t");
		if (length == 8) {
			char hex[9] = {0};
			memcpy(hex, c, 8);
			char* end;
			uint32_t value = strtoul(hex, &end, 16);
			if (!*end && value == crc32) {
				return true;
			}
		} else if (length == 4 && !strncasecmp(c, game.code, 4) && game.code[0]) {
			return true;
		}
		c += length;
		c += strspn(c, ", \t");
	}
	return false;
}

/* "file.ogg, volume=80, loop=1.5-20": calls back with the first part, then with each option */
static char* _splitOptions(const char* value, void (*option)(void* user, const char* key, const char* value), void* user) {
	char* copy = strdup(value);
	char* next = strchr(copy, ',');
	if (next) {
		*next++ = '\0';
	}
	rtrim(copy);
	while (next) {
		char* key = next;
		next = strchr(key, ',');
		if (next) {
			*next++ = '\0';
		}
		while (isspace((unsigned char) *key)) {
			++key;
		}
		rtrim(key);
		char* argument = strchr(key, '=');
		if (argument) {
			*argument++ = '\0';
			rtrim(key);
			while (isspace((unsigned char) *argument)) {
				++argument;
			}
		}
		if (*key) {
			option(user, key, argument ? argument : "yes");
		}
	}
	return copy;
}

static bool _isYes(const char* value) {
	return !strcasecmp(value, "yes") || !strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcmp(value, "1");
}

static float _percent(const char* value, float otherwise) {
	if (!value || !*value) {
		return otherwise;
	}
	float percent = strtof_u(value, NULL) / 100;
	return percent < 0 ? 0 : percent > 4 ? 4 : percent;
}

static void _songOption(void* user, const char* key, const char* value) {
	struct mMixSong* song = user;
	if (!strcasecmp(key, "volume")) {
		song->volume = _percent(value, 1);
	} else if (!strcasecmp(key, "resume")) {
		song->resume = _isYes(value);
	} else if (!strcasecmp(key, "loop")) {
		if (isdigit((unsigned char) *value)) {
			char* end;
			song->loop = MIX_LOOP_YES;
			song->loopStart = strtof_u(value, &end);
			if (*end == '-') {
				song->loopEnd = strtof_u(end + 1, NULL);
			}
		} else {
			song->loop = _isYes(value) ? MIX_LOOP_YES : MIX_LOOP_NO;
		}
	} else {
		mLOG(MIX, WARN, "mix.ini: a song has no option \"%s\"", key);
	}
}

static void _songInit(struct mMixSong* song) {
	memset(song, 0, sizeof(*song));
	song->volume = 1;
	song->loop = MIX_LOOP_AUTO;
	song->loopStart = -1;
	song->loopEnd = -1;
}

static void _loadSong(const char* key, const char* value, void* user) {
	struct mMix* mix = user;
	char* end;
	uint32_t number = strtoul(key, &end, 0);
	if (!*key || *end) {
		mLOG(MIX, WARN, "mix.ini: \"%s\" is not a song number", key);
		return;
	}
	struct mMixSong song;
	_songInit(&song);
	char* file = _splitOptions(value, _songOption, &song);
	if (*file && strcasecmp(file, "none") && strcasecmp(file, "silence")) {
		song.path = file;
	}
	mMixReplaceSong(mix, number, &song);
	free(file);
}

static uint32_t _parseKeys(const char* value) {
	uint32_t keys = 0;
	while (*value) {
		size_t length = strcspn(value, "+ ");
		size_t i;
		for (i = 0; i < sizeof(_keyNames) / sizeof(*_keyNames); ++i) {
			if (strlen(_keyNames[i]) == length && !strncasecmp(value, _keyNames[i], length)) {
				keys |= 1 << i;
			}
		}
		value += length;
		value += strspn(value, "+ ");
	}
	return keys;
}

static void _videoOption(void* user, const char* key, const char* value) {
	struct mMixVideo* video = user;
	if (!strcasecmp(key, "volume")) {
		video->volume = _percent(value, 1);
	} else if (!strcasecmp(key, "hold")) {
		video->hold = _isYes(value);
	} else if (!strcasecmp(key, "skip")) {
		video->skip = _isYes(value);
	} else if (!strcasecmp(key, "press")) {
		video->press = _parseKeys(value);
	} else {
		mLOG(MIX, WARN, "mix.ini: a video has no option \"%s\"", key);
	}
}

/* movies/opening.mp4 = song 12, hold=yes
 * movies/ending.mp4 = byte 0x02001234 5 */
static void _loadVideo(const char* key, const char* value, void* user) {
	struct mMix* mix = user;
	struct mMixVideo* video = calloc(1, sizeof(*video));
	video->hold = true;
	video->skip = true;
	video->volume = 1;
	char* when = _splitOptions(value, _videoOption, video);
	char what[8] = {0};
	char first[16] = {0};
	char second[16] = {0};
	int n = sscanf(when, "%7s %15s %15s", what, first, second);
	bool ok = false;
	if (n == 2 && !strcasecmp(what, "song")) {
		video->trigger = MIX_TRIGGER_SONG;
		video->song = strtol(first, NULL, 0);
		ok = true;
	} else if (n == 3) {
		video->trigger = MIX_TRIGGER_MEMORY;
		video->width = !strcasecmp(what, "byte") ? 1 : !strcasecmp(what, "half") ? 2 : !strcasecmp(what, "word") ? 4 : 0;
		video->address = strtoul(first, NULL, 0);
		video->value = strtoul(second, NULL, 0);
		ok = video->width;
	}
	free(when);
	if (!ok) {
		mLOG(MIX, WARN, "mix.ini: \"%s\" does not say when to play %s", value, key);
		free(video);
		return;
	}
	video->path = mMixFile(mix, key);
	video->next = mix->videos;
	mix->videos = video;
}

#ifdef M_CORE_GBA
static int _getInt(const struct Configuration* config, const char* section, const char* key) {
	const char* value = ConfigurationGetValue(config, section, key);
	return value ? strtol(value, NULL, 0) : 0;
}

static void _loadMargins(struct mMix* mix, const struct Configuration* config) {
	static const char* const sides[] = { "left", "right", "top", "bottom" };
	int i;
	for (i = 0; i < 4; ++i) {
		mix->margins[i] = _getInt(config, "widescreen", sides[i]);
		mix->hasMargins = mix->hasMargins || mix->margins[i];
		char key[4];
		snprintf(key, sizeof(key), "bg%i", i);
		const char* value = ConfigurationGetValue(config, "widescreen", key);
		mix->marginBg[i] = value && !_isYes(value) ? GBA_MARGIN_HIDE : GBA_MARGIN_SHOW;
	}
	const char* value = ConfigurationGetValue(config, "widescreen", "sprites");
	mix->marginObj = !value || _isYes(value);
}

static void _applyMargins(struct mMix* mix) {
	struct GBAMarginStyle* style = GBACoreMarginStyle(mix->core);
	if (!style) {
		return;
	}
	memset(style, 0, sizeof(*style));
	int i;
	for (i = 0; i < 4; ++i) {
		style->bg[i] = mix->marginBg[i];
	}
	style->hideObj = !mix->marginObj;
	GBACoreMarginStyleChanged(mix->core);
	if (!mix->hasMargins) {
		return;
	}
	struct GBAWidescreen margins = { mix->margins[0], mix->margins[1], mix->margins[2], mix->margins[3] };
	if (!GBAWidescreenIsValid(&margins)) {
		mLOG(MIX, WARN, "mix.ini: the screen can't be widened by %i, %i, %i and %i", margins.left, margins.right, margins.top, margins.bottom);
		return;
	}
	GBACoreSetMargins(mix->core, &margins);
}
#endif

/* Sounds in memory */

static void _soundDestroy(void* value) {
	struct mMixSound* sound = value;
	mMixSoundDeinit(sound);
	free(sound);
}

/* NULL for one that is too long or can't be played */
static const struct mMixSound* _cachedSound(struct mMix* mix, const char* path, bool load) {
	struct mMixCache* cache = &mix->cache;
	MutexLock(&cache->mutex);
	struct mMixSound* sound = HashTableLookup(&cache->sounds, path);
	MutexUnlock(&cache->mutex);
	if (!sound && load) {
		sound = calloc(1, sizeof(*sound));
		mMixSoundLoad(sound, path, CACHED_SECONDS);
		MutexLock(&cache->mutex);
		struct mMixSound* other = HashTableLookup(&cache->sounds, path);
		if (other) {
			_soundDestroy(sound);
			sound = other;
		} else {
			HashTableInsert(&cache->sounds, path, sound);
		}
		MutexUnlock(&cache->mutex);
	}
	return sound && sound->samples ? sound : NULL;
}

#ifndef DISABLE_THREADING
static THREAD_ENTRY _cacheThread(void* context) {
	struct mMix* mix = context;
	ThreadSetName("Mix sounds");
	mLogSetThreadLogger(mix->options.logger);
	size_t i;
	for (i = 0; i < mix->cache.nPaths; ++i) {
		MutexLock(&mix->cache.mutex);
		bool quit = mix->cache.quit;
		MutexUnlock(&mix->cache.mutex);
		if (quit) {
			break;
		}
		_cachedSound(mix, mix->cache.paths[i], true);
	}
	THREAD_EXIT(0);
}

static void _collectPath(uint32_t key, void* value, void* user) {
	UNUSED(key);
	struct mMixSong* song = value;
	struct mMix* mix = user;
	if (song->path && song->loop != MIX_LOOP_YES) {
		mix->cache.paths[mix->cache.nPaths] = strdup(song->path);
		++mix->cache.nPaths;
	}
}

static void _cacheStart(struct mMix* mix) {
	if (!TableSize(&mix->songs) || !mMixMediaSupported()) {
		return;
	}
	mix->cache.paths = calloc(TableSize(&mix->songs), sizeof(*mix->cache.paths));
	TableEnumerate(&mix->songs, _collectPath, mix);
	mix->cache.running = !ThreadCreate(&mix->cache.thread, _cacheThread, mix);
}
#endif

static void _cacheDeinit(struct mMix* mix) {
#ifndef DISABLE_THREADING
	if (mix->cache.running) {
		MutexLock(&mix->cache.mutex);
		mix->cache.quit = true;
		MutexUnlock(&mix->cache.mutex);
		ThreadJoin(&mix->cache.thread);
	}
#endif
	size_t i;
	for (i = 0; i < mix->cache.nPaths; ++i) {
		free(mix->cache.paths[i]);
	}
	free(mix->cache.paths);
	HashTableDeinit(&mix->cache.sounds);
	MutexDeinit(&mix->cache.mutex);
}

/* Voices */

struct mMixVoice* mMixGetVoice(struct mMix* mix, int id) {
	if (id <= 0) {
		return NULL;
	}
	struct mMixVoice* voice = &mix->voices[id % MIX_VOICES];
	return voice->id == id ? voice : NULL;
}

static void _freeVoice(struct mMixVoice* voice) {
	if (voice->ownsMedia) {
		mMixMediaClose(voice->media);
	}
	voice->id = 0;
	voice->media = NULL;
	voice->sound = NULL;
}

static struct mMixVoice* _newVoice(struct mMix* mix, enum mMixVoiceKind kind, float volume) {
	int i;
	for (i = 0; i < MIX_VOICES; ++i) {
		// Ids go up, so that one that has ended is not taken for another
		++mix->nextVoice;
		if (mix->nextVoice <= 0) {
			mix->nextVoice = 1;
		}
		struct mMixVoice* voice = &mix->voices[mix->nextVoice % MIX_VOICES];
		if (voice->id) {
			continue;
		}
		memset(voice, 0, sizeof(*voice));
		voice->id = mix->nextVoice;
		voice->kind = kind;
		voice->volume = volume;
		voice->fade = 1;
		voice->fadeTo = 1;
		voice->gameVolume = 1;
		voice->gameVolumeTo = 1;
		return voice;
	}
	mLOG(MIX, WARN, "Too many sounds at once");
	return NULL;
}

int mMixPlay(struct mMix* mix, const char* path, enum mMixVoiceKind kind, float volume, const struct mMixMediaOptions* options) {
	const struct mMixSound* sound = NULL;
	if (!options->loop) {
		sound = _cachedSound(mix, path, kind == MIX_VOICE_SOUND);
	}
	struct mMixVoice* voice = _newVoice(mix, kind, volume);
	if (!voice) {
		return 0;
	}
	if (sound) {
		voice->sound = sound;
		return voice->id;
	}
	voice->media = mMixMediaOpen(path, options);
	voice->ownsMedia = true;
	if (!voice->media) {
		_freeVoice(voice);
		return 0;
	}
	return voice->id;
}

static void _fadeVoice(struct mMixVoice* voice, float to, double time) {
	voice->fadeTo = to;
	// Never at once: that clicks
	voice->fadeStep = 1 / (time > 0.02 ? time : 0.02);
}

void mMixStopVoice(struct mMix* mix, int id, double fade) {
	struct mMixVoice* voice = mMixGetVoice(mix, id);
	if (!voice) {
		return;
	}
	if (voice->paused || !voice->started) {
		_freeVoice(voice);
		return;
	}
	voice->stopping = true;
	voice->pausing = false;
	_fadeVoice(voice, 0, fade);
}

void mMixPauseVoice(struct mMix* mix, int id, double fade) {
	struct mMixVoice* voice = mMixGetVoice(mix, id);
	if (!voice || voice->stopping || voice->paused) {
		return;
	}
	voice->pausing = true;
	_fadeVoice(voice, 0, fade);
}

void mMixResumeVoice(struct mMix* mix, int id, double fade) {
	struct mMixVoice* voice = mMixGetVoice(mix, id);
	if (!voice || voice->stopping) {
		return;
	}
	voice->pausing = false;
	voice->paused = false;
	_fadeVoice(voice, 1, fade);
}

static void _buildKernel(struct mMixVoice* voice) {
	// A windowed sinc, that also leaves out what the output's rate can't hold
	double cutoff = voice->outRate < voice->inRate ? voice->outRate / (double) voice->inRate : 1;
	int phase;
	for (phase = 0; phase <= MIX_PHASES; ++phase) {
		double sum = 0;
		int tap;
		for (tap = 0; tap < MIX_TAPS; ++tap) {
			double x = tap - (MIX_TAPS / 2 - 1) - phase / (double) MIX_PHASES;
			double sinc = fabs(x) < 1e-9 ? 1 : sin(M_PI * x * cutoff) / (M_PI * x * cutoff);
			double window = fabs(x) >= MIX_TAPS / 2 ? 0 : 0.5 + 0.5 * cos(M_PI * x / (MIX_TAPS / 2));
			voice->kernel[phase][tap] = sinc * window;
			sum += sinc * window;
		}
		for (tap = 0; tap < MIX_TAPS; ++tap) {
			voice->kernel[phase][tap] /= sum;
		}
	}
}

static void _readVoice(struct mMixVoice* voice) {
	int used = voice->position;
	if (used > voice->inputFill) {
		used = voice->inputFill;
	}
	memmove(voice->input, &voice->input[used * 2], (voice->inputFill - used) * 2 * sizeof(*voice->input));
	voice->inputFill -= used;
	voice->position -= used;
	int room = MIX_TAPS + MIX_CHUNK - voice->inputFill;
	if (room > MIX_CHUNK) {
		room = MIX_CHUNK;
	}

	int16_t samples[MIX_CHUNK * 2];
	const int16_t* from = samples;
	int count = 0;
	if (voice->sound) {
		size_t left = voice->sound->count - voice->soundPosition;
		count = left < (size_t) room ? (int) left : room;
		from = &voice->sound->samples[voice->soundPosition * 2];
		voice->soundPosition += count;
	} else if (!voice->ended) {
		count = mMixMediaRead(voice->media, samples, room);
	}
	float* to = &voice->input[voice->inputFill * 2];
	int i;
	for (i = 0; i < count * 2; ++i) {
		to[i] = from[i];
	}
	if (count < room) {
		// Let the last of it through the filter, then this is over
		memset(&to[count * 2], 0, (room - count) * 2 * sizeof(*to));
		if (voice->ended && !count) {
			voice->stopping = true;
			voice->fade = 0;
			voice->fadeTo = 0;
		}
		voice->ended = true;
	}
	voice->inputFill += room;
}

static float _approach(float value, float to, float step) {
	if (value < to) {
		value += step;
		return value > to ? to : value;
	}
	value -= step;
	return value < to ? to : value;
}

static bool _startVoice(struct mMixVoice* voice, unsigned rate) {
	if (!voice->started) {
		if (voice->media) {
			if (!mMixMediaReady(voice->media)) {
				return false;
			}
			voice->inRate = mMixMediaRate(voice->media);
		} else {
			voice->inRate = voice->sound->rate;
		}
		if (!voice->inRate && voice->forSong) {
			return false;
		}
		if (!voice->inRate) {
			// It can't be played, or is a video without sound
			voice->stopping = true;
			voice->fade = 0;
			voice->fadeTo = 0;
			voice->started = true;
			return false;
		}
		voice->started = true;
		// The first sample is at the filter's center
		voice->inputFill = MIX_TAPS / 2 - 1;
	}
	if (voice->outRate != rate) {
		voice->outRate = rate;
		_buildKernel(voice);
	}
	return true;
}

static void _renderVoice(struct mMix* mix, struct mMixVoice* voice, float* samples, size_t count, unsigned rate) {
	if (voice->paused || !_startVoice(voice, rate)) {
		return;
	}
	float gain = voice->volume * mix->volume * BASE_VOLUME;
	if (voice->kind != MIX_VOICE_VIDEO) {
		gain *= voice->kind == MIX_VOICE_MUSIC ? mix->musicVolume : mix->effectVolume;
	}
	float left = gain * (voice->pan > 0 ? 1 - voice->pan : 1);
	float right = gain * (voice->pan < 0 ? 1 + voice->pan : 1);
	double step = voice->inRate / (double) rate;
	float fadeStep = voice->fadeStep / rate;
	float gameStep = 30.f / rate;
	size_t i;
	for (i = 0; i < count; ++i) {
		while ((int) voice->position + MIX_TAPS > voice->inputFill) {
			_readVoice(voice);
		}
		int base = voice->position;
		float phase = (voice->position - base) * MIX_PHASES;
		int row = phase;
		float mixRows = phase - row;
		const float* a = voice->kernel[row];
		const float* b = voice->kernel[row + 1];
		const float* input = &voice->input[base * 2];
		float l = 0;
		float r = 0;
		int tap;
		for (tap = 0; tap < MIX_TAPS; ++tap) {
			float k = a[tap] + (b[tap] - a[tap]) * mixRows;
			l += input[tap * 2] * k;
			r += input[tap * 2 + 1] * k;
		}
		float level = voice->fade * voice->gameVolume;
		samples[i * 2] += l * left * level;
		samples[i * 2 + 1] += r * right * level;
		voice->position += step;
		voice->fade = _approach(voice->fade, voice->fadeTo, fadeStep);
		voice->gameVolume = _approach(voice->gameVolume, voice->gameVolumeTo, gameStep);
		if (voice->fade <= 0 && voice->fadeTo <= 0) {
			break;
		}
	}
}

static bool _videoActive(const struct mMix* mix) {
	return mix->video.media;
}

static void _renderVoices(struct mMix* mix, float* samples, size_t count, unsigned rate) {
	int i;
	for (i = 0; i < MIX_VOICES; ++i) {
		struct mMixVoice* voice = &mix->voices[i];
		if (!voice->id) {
			continue;
		}
		if (voice->kind == MIX_VOICE_MUSIC && _videoActive(mix)) {
			// A video has its own
			continue;
		}
		if (voice->kind == MIX_VOICE_VIDEO && !mix->video.started) {
			continue;
		}
		_renderVoice(mix, voice, samples, count, rate);
		if (voice->started && voice->fade <= 0 && voice->fadeTo <= 0) {
			if (voice->pausing) {
				voice->pausing = false;
				voice->paused = true;
			} else if (voice->stopping) {
				_freeVoice(voice);
			}
		}
	}
	if (mix->video.started && rate) {
		mix->video.time += count / (double) rate;
	}
}

static void _process(struct mAudioMixin* mixin, struct mStereoSample* samples, size_t count, unsigned rate) {
	struct mMix* mix = (struct mMix*) mixin;
	if (mix->hidden) {
		return;
	}
	float mixed[64 * 2];
	float master = 1;
#ifdef M_CORE_GBA
	struct GBA* gba = mix->core->platform(mix->core) == mPLATFORM_GBA ? mix->core->board : NULL;
	if (gba) {
		master = gba->audio.masterVolume / 256.f;
	}
#endif
#ifdef M_CORE_GB
	if (mix->core->platform(mix->core) == mPLATFORM_GB) {
		master = ((struct GB*) mix->core->board)->audio.masterVolume / 256.f;
	}
#endif
	while (count) {
		size_t n = count < 64 ? count : 64;
		memset(mixed, 0, n * 2 * sizeof(*mixed));
		_renderVoices(mix, mixed, n, rate);
		size_t i;
		for (i = 0; i < n * 2; ++i) {
			mixed[i] *= master;
		}
#ifdef M_CORE_GBA
		if (gba && !_videoActive(mix) && !(mix->scriptMute & 0x30)) {
			mMP2kRender(&mix->mp2k, mixed, n, rate);
		}
#endif
		for (i = 0; i < n; ++i) {
			float left = samples[i].left + mixed[i * 2];
			float right = samples[i].right + mixed[i * 2 + 1];
			samples[i].left = left > 32767 ? 32767 : left < -32768 ? -32768 : left;
			samples[i].right = right > 32767 ? 32767 : right < -32768 ? -32768 : right;
		}
		samples += n;
		count -= n;
	}
}

static void _updateMute(struct mMix* mix) {
	mix->mixin.mute = mix->scriptMute;
#ifdef M_CORE_GBA
	mix->mixin.mute |= mix->mp2k.mute;
#endif
	if (_videoActive(mix)) {
		mix->mixin.mute = 0x3F;
	}
}

/* Videos */

bool mMixPlayVideo(struct mMix* mix, const char* path, bool hold, bool skip, float volume, uint32_t press) {
	mMixStopVideo(mix);
	struct mMixMediaOptions options = { .video = true, .loopStart = -1, .loopEnd = -1 };
	struct mMixMedia* media = mMixMediaOpen(path, &options);
	if (!media) {
		return false;
	}
	memset(&mix->video, 0, sizeof(mix->video));
	mix->video.media = media;
	mix->video.hold = hold && !mix->options.online;
	mix->video.skip = skip;
	mix->video.press = press;
	mix->video.wasPressed = true;
	struct mMixVoice* voice = _newVoice(mix, MIX_VOICE_VIDEO, volume);
	if (voice) {
		voice->media = media;
		mix->video.voice = voice->id;
	}
	_updateMute(mix);
	return true;
}

static void _hideVideo(struct mMix* mix) {
	if (!mix->backend || !mix->video.width) {
		return;
	}
	struct mRectangle none = {0};
	mix->backend->setLayerDimensions(mix->backend, VIDEO_LAYER_MOVIE, &none);
	mix->backend->setImageSize(mix->backend, VIDEO_LAYER_MOVIE, 0, 0);
	mix->video.width = 0;
}

void mMixStopVideo(struct mMix* mix) {
	if (!mix->video.media) {
		return;
	}
	struct mMixVoice* voice = mMixGetVoice(mix, mix->video.voice);
	if (voice) {
		_freeVoice(voice);
	}
	_hideVideo(mix);
	mMixMediaClose(mix->video.media);
	mix->video.media = NULL;
	mix->video.started = false;
	mix->video.ended = true;
	if (mix->video.press) {
		mMixPress(mix, mix->video.press, PRESS_FRAMES);
	}
	_updateMute(mix);
}

static void _updateVideo(struct mMix* mix) {
	if (!mix->video.media) {
		return;
	}
	uint32_t keys = mix->core->getKeys(mix->core);
	bool pressed = mix->video.skip && (keys & SKIP_KEY);
	if (mix->video.leaving) {
		// The game would take the key for its own
		if (!(keys & SKIP_KEY) || !--mix->video.leaveFrames) {
			mMixStopVideo(mix);
		}
		return;
	}
	if (!mix->video.started) {
		if (!mMixMediaReady(mix->video.media)) {
			return;
		}
		if (mMixMediaFailed(mix->video.media)) {
			mMixStopVideo(mix);
			return;
		}
		mix->video.started = true;
	}
	bool ended;
	const struct mMixPicture* picture = mMixMediaPicture(mix->video.media, mix->video.time, &ended);
	if (picture && picture->width && mix->backend) {
		if (mix->video.width != picture->width || mix->video.height != picture->height) {
			mix->video.width = picture->width;
			mix->video.height = picture->height;
			mix->backend->setImageSize(mix->backend, VIDEO_LAYER_MOVIE, picture->width, picture->height);
			struct mRectangle shown = { .width = 1, .height = 1 };
			mix->backend->setLayerDimensions(mix->backend, VIDEO_LAYER_MOVIE, &shown);
		}
		mix->backend->setImage(mix->backend, VIDEO_LAYER_MOVIE, picture->pixels);
	}
	if (ended) {
		mMixStopVideo(mix);
	} else if (pressed && !mix->video.wasPressed) {
		if (mix->video.hold) {
			_hideVideo(mix);
			struct mMixVoice* voice = mMixGetVoice(mix, mix->video.voice);
			if (voice) {
				_freeVoice(voice);
			}
			mix->video.leaving = true;
			mix->video.leaveFrames = 60;
		} else {
			mMixStopVideo(mix);
		}
	}
	mix->video.wasPressed = pressed;
}

static uint32_t _readMemory(struct mMix* mix, uint32_t address, int width) {
	switch (width) {
	case 1:
		return mix->core->rawRead8(mix->core, address, -1);
	case 2:
		return mix->core->rawRead16(mix->core, address, -1);
	default:
		return mix->core->rawRead32(mix->core, address, -1);
	}
}

static void _checkVideos(struct mMix* mix) {
	struct mMixVideo* video;
	for (video = mix->videos; video; video = video->next) {
		if (video->trigger != MIX_TRIGGER_MEMORY) {
			continue;
		}
		bool now = _readMemory(mix, video->address, video->width) == video->value;
		if (now && video->armed && !mix->video.media) {
			mMixPlayVideo(mix, video->path, video->hold, video->skip, video->volume, video->press);
		}
		video->armed = !now;
	}
}

/* Songs */

static void _songDestroy(void* value) {
	struct mMixSong* song = value;
	free(song->path);
	free(song);
}

static void _forgetSong(struct mMix* mix, struct mMixSong* song) {
	mMixStopVoice(mix, song->savedVoice, 0.5);
#ifdef M_CORE_GBA
	int i;
	for (i = 0; i < MIX_PLAYERS; ++i) {
		if (mix->players[i].song == song) {
			mMixStopVoice(mix, mix->players[i].voice, 0.5);
			mix->players[i].song = NULL;
			mix->players[i].replaced = false;
		}
	}
#endif
}

void mMixReplaceSong(struct mMix* mix, uint32_t number, const struct mMixSong* from) {
	mMixRestoreSong(mix, number);
	struct mMixSong* song = malloc(sizeof(*song));
	*song = *from;
	song->path = from->path ? mMixFile(mix, from->path) : NULL;
	TableInsert(&mix->songs, number, song);
}

void mMixRestoreSong(struct mMix* mix, uint32_t number) {
	struct mMixSong* song = TableLookup(&mix->songs, number);
	if (song) {
		_forgetSong(mix, song);
		TableRemove(&mix->songs, number);
	}
}

#ifdef M_CORE_GBA
static struct mMixSong* _findSong(struct mMix* mix, const struct mMP2kPlayer* player, int* number) {
	struct mMixSong* song = NULL;
	*number = player->song;
	if (player->song >= 0) {
		song = TableLookup(&mix->songs, player->song);
		if (!song) {
			// A game can have the same song under more than one number
			struct TableIterator iter;
			if (TableIteratorStart(&mix->songs, &iter)) {
				do {
					uint32_t key = TableIteratorGetKey(&mix->songs, &iter);
					if (key < MP2K_MAX_SONGS && mMP2kSongHeader(&mix->mp2k, key) == player->header) {
						*number = key;
						song = TableIteratorGetValue(&mix->songs, &iter);
						break;
					}
				} while (TableIteratorNext(&mix->songs, &iter));
			}
		}
	}
	if (!song) {
		song = TableLookup(&mix->songs, player->header);
	}
	return song && !song->broken ? song : NULL;
}

static int _countSaved(struct mMix* mix) {
	int count = 0;
	struct TableIterator iter;
	if (TableIteratorStart(&mix->songs, &iter)) {
		do {
			struct mMixSong* song = TableIteratorGetValue(&mix->songs, &iter);
			if (mMixGetVoice(mix, song->savedVoice)) {
				++count;
			}
		} while (TableIteratorNext(&mix->songs, &iter));
	}
	return count;
}

static void _leaveSong(struct mMix* mix, struct mMixPlayer* player) {
	struct mMixVoice* voice = mMixGetVoice(mix, player->voice);
	if (voice && player->song && player->song->resume && !voice->stopping && _countSaved(mix) < MAX_SAVED_VOICES) {
		mMixPauseVoice(mix, player->voice, 0.05);
		player->song->savedVoice = player->voice;
	} else {
		mMixStopVoice(mix, player->voice, 0.05);
	}
	player->voice = 0;
	player->song = NULL;
	player->replaced = false;
}

static void _startSong(struct mMix* mix, struct mMixPlayer* player, struct mMP2kPlayer* from) {
	_leaveSong(mix, player);
	int number;
	struct mMixSong* song = _findSong(mix, from, &number);
	struct mMixVideo* video;
	for (video = mix->videos; video; video = video->next) {
		if (video->trigger == MIX_TRIGGER_SONG && (video->song == from->song || video->song == number) && !mix->video.media) {
			mMixPlayVideo(mix, video->path, video->hold, video->skip, video->volume, video->press);
		}
	}
	if (!song) {
		return;
	}
	player->song = song;
	player->replaced = true;
	player->idleFrames = 0;
	if (!song->path) {
		return;
	}
	if (mMixGetVoice(mix, song->savedVoice)) {
		player->voice = song->savedVoice;
		song->savedVoice = 0;
		mMixResumeVoice(mix, player->voice, 0.05);
		return;
	}
	struct mMixMediaOptions options = {
		.loop = song->loop == MIX_LOOP_AUTO ? mMP2kSongLoops(&mix->mp2k, from->header) : song->loop == MIX_LOOP_YES,
		.loopStart = song->loopStart,
		.loopEnd = song->loopEnd
	};
	player->voice = mMixPlay(mix, song->path, MIX_VOICE_MUSIC, song->volume, &options);
	if (!player->voice) {
		player->song = NULL;
		player->replaced = false;
		return;
	}
	struct mMixVoice* voice = mMixGetVoice(mix, player->voice);
	voice->forSong = true;
	voice->gameVolume = from->volume;
	voice->gameVolumeTo = from->volume;
}

static void _updateSongs(struct mMix* mix) {
	mMP2kUpdate(&mix->mp2k);
	int i;
	for (i = 0; i < mix->mp2k.nPlayers; ++i) {
		struct mMP2kPlayer* from = &mix->mp2k.players[i];
		struct mMixPlayer* player = &mix->players[i];
		if (player->address != from->address) {
			_leaveSong(mix, player);
			player->address = from->address;
		}
		if (from->started) {
			_startSong(mix, player, from);
		}

		struct mMixVoice* voice = mMixGetVoice(mix, player->voice);
		if (voice && voice->media && mMixMediaReady(voice->media) && mMixMediaFailed(voice->media)) {
			// Better the game's music than none
			player->song->broken = true;
			_leaveSong(mix, player);
			voice = NULL;
		}
		if (from->state == MP2K_SONG_PLAYING) {
			player->idleFrames = 0;
			if (voice && (voice->paused || voice->pausing)) {
				mMixResumeVoice(mix, voice->id, 0);
			}
		} else {
			if (player->idleFrames < 1000) {
				++player->idleFrames;
			}
			if (voice && from->state == MP2K_SONG_PAUSED) {
				mMixPauseVoice(mix, voice->id, 0.05);
			} else if (voice && voice->media && !voice->stopping && player->idleFrames == 1 && player->song &&
			           (player->song->loop == MIX_LOOP_YES || mMP2kSongLoops(&mix->mp2k, from->header))) {
				// What loops never ends by itself; the rest may play on
				mMixStopVoice(mix, voice->id, 0.1);
			}
		}
		if (voice) {
			voice->gameVolumeTo = from->volume;
		}
		// The last notes of a song take a moment to fade
		from->replaced = player->replaced && player->idleFrames < 120;
	}
	for (; i < MIX_PLAYERS; ++i) {
		if (mix->players[i].address) {
			_leaveSong(mix, &mix->players[i]);
			mix->players[i].address = 0;
		}
	}
	mMP2kUpdateVoices(&mix->mp2k);
}
#endif

int mMixGetSongs(const struct mMix* mix, struct mMixSongStatus* out, int max) {
#ifdef M_CORE_GBA
	if (!mix->core || !mix->mp2k.active) {
		return 0;
	}
	int i;
	for (i = 0; i < mix->mp2k.nPlayers && i < max; ++i) {
		const struct mMP2kPlayer* player = &mix->mp2k.players[i];
		out[i].player = i;
		out[i].song = player->song;
		out[i].header = player->header;
		out[i].playing = player->state == MP2K_SONG_PLAYING;
		out[i].replaced = mix->players[i].replaced;
	}
	return mix->mp2k.nPlayers;
#else
	UNUSED(mix);
	UNUSED(out);
	UNUSED(max);
	return 0;
#endif
}

/* The mix itself */

void mMixPress(struct mMix* mix, uint32_t keys, int frames) {
	if (mix->core && mix->keys) {
		mix->core->clearKeys(mix->core, mix->keys);
	}
	mix->keys = keys;
	mix->keyFrames = frames;
}

uint32_t mMixKeys(const struct mMix* mix) {
	return mix->keys;
}

static void _updateKeys(struct mMix* mix) {
	if (!mix->keys) {
		return;
	}
	if (!mix->keyFrames) {
		if (!mix->options.online) {
			mix->core->clearKeys(mix->core, mix->keys);
		}
		mix->keys = 0;
		return;
	}
	--mix->keyFrames;
	if (!mix->options.online) {
		mix->core->addKeys(mix->core, mix->keys);
	}
}

void mMixFrame(struct mMix* mix) {
	if (!mix->core) {
		return;
	}
	_updateKeys(mix);
#ifdef M_CORE_GBA
	if (mix->core->platform(mix->core) == mPLATFORM_GBA) {
		_updateSongs(mix);
	}
#endif
	_checkVideos(mix);
	_updateVideo(mix);
	_updateMute(mix);

#ifdef ENABLE_SCRIPTING
	if (mix->script) {
#ifdef M_CORE_GBA
		int i;
		for (i = 0; i < mix->mp2k.nPlayers; ++i) {
			if (mix->mp2k.players[i].started) {
				mMixScriptTrigger(mix, "song", 2, mix->mp2k.players[i].song, i);
			}
		}
#endif
		if (mix->video.ended) {
			mix->video.ended = false;
			mMixScriptTrigger(mix, "videoEnded", 0, 0, 0);
		}
		mMixScriptTrigger(mix, "frame", 0, 0, 0);
	}
#endif
}

static void _frameEnded(void* context) {
	struct mMix* mix = context;
	if (!mix->options.online) {
		mMixFrame(mix);
	}
}

static void _keysRead(void* context) {
#ifdef ENABLE_SCRIPTING
	struct mMix* mix = context;
	if (!mix->options.online) {
		mMixScriptTrigger(mix, "keysRead", 0, 0, 0);
	}
#else
	UNUSED(context);
#endif
}

struct mMix* mMixOpen(const char* path, const struct mMixOptions* options) {
	struct Configuration config;
	if (!_readConfig(&config, path)) {
		return NULL;
	}
	struct mMix* mix = calloc(1, sizeof(*mix));
	_loadInfo(&mix->info, &config, path);
	mix->options = *options;
	mix->mixin.process = _process;
	mix->scale = 1;
	mix->volume = 1;
	mix->musicVolume = _percent(ConfigurationGetValue(&config, "sound", "musicVolume"), 1);
	mix->effectVolume = _percent(ConfigurationGetValue(&config, "sound", "effectVolume"), 1);
	const char* songTable = ConfigurationGetValue(&config, "sound", "songTable");
	if (songTable) {
		mix->songTable = strtoul(songTable, NULL, 0);
	}
	TableInit(&mix->songs, 0, _songDestroy);
	MutexInit(&mix->cache.mutex);
	HashTableInit(&mix->cache.sounds, 0, _soundDestroy);
	ConfigurationEnumerate(&config, "songs", _loadSong, mix);
	ConfigurationEnumerate(&config, "videos", _loadVideo, mix);
#ifdef M_CORE_GBA
	_loadMargins(mix, &config);
#endif
	ConfigurationDeinit(&config);
#ifndef DISABLE_THREADING
	_cacheStart(mix);
#endif
	if (!mMixMediaSupported() && (TableSize(&mix->songs) || mix->videos)) {
		mLOG(MIX, WARN, "This build of mGBA was made without FFmpeg, so it can't play the files of a mix");
		TableClear(&mix->songs);
	}
	return mix;
}

void mMixClose(struct mMix* mix) {
	if (!mix) {
		return;
	}
	mMixSetCore(mix, NULL);
	TableDeinit(&mix->songs);
	while (mix->videos) {
		struct mMixVideo* next = mix->videos->next;
		free(mix->videos->path);
		free(mix->videos);
		mix->videos = next;
	}
	_cacheDeinit(mix);
	mMixInfoDeinit(&mix->info);
	free(mix);
}

const struct mMixInfo* mMixGetInfo(const struct mMix* mix) {
	return &mix->info;
}

static struct mAudioMixin** _mixinSlot(struct mCore* core) {
#ifdef M_CORE_GBA
	if (core->platform(core) == mPLATFORM_GBA) {
		return &((struct GBA*) core->board)->audio.psg.mixin;
	}
#endif
#ifdef M_CORE_GB
	if (core->platform(core) == mPLATFORM_GB) {
		return &((struct GB*) core->board)->audio.mixin;
	}
#endif
	return NULL;
}

void mMixSetCore(struct mMix* mix, struct mCore* core) {
	struct mCoreCallbacks callbacks = {
		.context = mix,
		.videoFrameEnded = _frameEnded,
		.keysRead = _keysRead
	};
	if (mix->core) {
		struct mCore* old = mix->core;
#ifdef ENABLE_SCRIPTING
		mMixScriptDeinit(mix);
#endif
		mMixStopVideo(mix);
		mMixPress(mix, 0, 0);
		int i;
		for (i = 0; i < MIX_VOICES; ++i) {
			if (mix->voices[i].id) {
				_freeVoice(&mix->voices[i]);
			}
		}
		old->removeCoreCallbacks(old, &callbacks);
		struct mAudioMixin** slot = _mixinSlot(old);
		if (slot && *slot == &mix->mixin) {
			*slot = NULL;
		}
#ifdef M_CORE_GBA
		mMP2kDeinit(&mix->mp2k);
		memset(mix->players, 0, sizeof(mix->players));
		struct GBAMarginStyle* style = GBACoreMarginStyle(old);
		if (style) {
			memset(style, 0, sizeof(*style));
			GBACoreMarginStyleChanged(old);
			GBACoreSetMargins(old, NULL);
		}
#endif
	}
	mix->core = core;
	if (!core) {
		return;
	}
#ifdef M_CORE_GBA
	if (core->platform(core) == mPLATFORM_GBA) {
		mMP2kInit(&mix->mp2k, core->board);
		if (mix->songTable) {
			mMP2kSetSongTable(&mix->mp2k, mix->songTable);
			if (!mix->mp2k.songTable) {
				mLOG(MIX, WARN, "mix.ini: there is no song table at 0x%08X", mix->songTable);
			}
		}
		_applyMargins(mix);
	}
#endif
	struct mAudioMixin** slot = _mixinSlot(core);
	if (slot) {
		*slot = &mix->mixin;
	}
	core->addCoreCallbacks(core, &callbacks);
}

void mMixSetVideoBackend(struct mMix* mix, struct VideoBackend* backend) {
	if (mix->backend == backend) {
		return;
	}
	_hideVideo(mix);
	mix->backend = backend;
	// So that the next picture is sent as if it were the first
	mix->video.width = 0;
#ifdef ENABLE_SCRIPTING
	if (mix->script) {
		mScriptCanvasUpdateBackend(mix->script, backend);
	}
#endif
}

void mMixSetVideoScale(struct mMix* mix, unsigned scale) {
	mix->scale = scale;
#ifdef ENABLE_SCRIPTING
	if (mix->script) {
		mScriptCanvasSetInternalScale(mix->script, scale);
	}
#endif
}

struct mScriptContext* mMixScriptContext(struct mMix* mix) {
#ifdef ENABLE_SCRIPTING
	return mix->script;
#else
	UNUSED(mix);
	return NULL;
#endif
}

bool mMixNeedsDebugger(const struct mMix* mix) {
	return mix->info.script;
}

void mMixSetVolume(struct mMix* mix, float volume) {
	mix->volume = volume;
}

void mMixStarted(struct mMix* mix) {
#ifdef ENABLE_SCRIPTING
	if (mix->info.script && !mix->script) {
		mMixScriptInit(mix);
	}
	mMixScriptTrigger(mix, "start", 0, 0, 0);
#else
	UNUSED(mix);
#endif
}

void mMixReset(struct mMix* mix) {
	mMixStopVideo(mix);
	mMixPress(mix, 0, 0);
	struct mMixVideo* video;
	for (video = mix->videos; video; video = video->next) {
		video->armed = false;
	}
#ifdef M_CORE_GBA
	int i;
	for (i = 0; i < MIX_PLAYERS; ++i) {
		_leaveSong(mix, &mix->players[i]);
	}
	mMP2kReset(&mix->mp2k);
#endif
	_updateMute(mix);
#ifdef ENABLE_SCRIPTING
	mMixScriptTrigger(mix, "reset", 0, 0, 0);
#endif
}

void mMixStopped(struct mMix* mix) {
#ifdef ENABLE_SCRIPTING
	mMixScriptTrigger(mix, "shutdown", 0, 0, 0);
#endif
	mMixSetCore(mix, NULL);
	mMixSetVideoBackend(mix, NULL);
}

bool mMixHoldsGame(const struct mMix* mix) {
	return mix->video.media && mix->video.hold;
}

size_t mMixHoldFrame(struct mMix* mix, int16_t* samples, size_t maxSamples) {
	unsigned rate = mix->core->audioSampleRate(mix->core);
	double exact = rate * (double) FRAME_CYCLES / FREQUENCY + mix->holdRemainder;
	size_t count = exact;
	mix->holdRemainder = exact - count;
	if (count > maxSamples) {
		count = maxSamples;
	}
	memset(samples, 0, count * 2 * sizeof(*samples));
	_process(&mix->mixin, (struct mStereoSample*) samples, count, rate);
	_updateVideo(mix);
#ifdef ENABLE_SCRIPTING
	if (mix->script) {
		mMixScriptTrigger(mix, "videoFrame", 0, 0, 0);
		mScriptCanvasUpdate(mix->script);
	}
#endif
	return count;
}

void mMixSetHidden(struct mMix* mix, bool hidden) {
	mix->hidden = hidden;
}
