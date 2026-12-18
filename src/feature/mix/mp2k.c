/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "mp2k.h"

#include <mgba/internal/gba/gba.h>
#include <mgba-util/math.h>

#define CONTEXT_POINTER 0x03007FF0
#define CHANNEL_SIZE 0x40
#define TRACK_SIZE 0x50

#define STATUS_PAUSED 0x80000000
#define TRACK_EXISTS 0x80

#define CHANNEL_START 0x80
#define CHANNEL_STOP 0x40
#define CHANNEL_LOOP 0x10
#define CHANNEL_ON 0xC7

#define TYPE_FIXED 0x08
#define TYPE_REVERSE 0x10
#define TYPE_COMPRESSED 0x20

static_assert(offsetof(struct GBAMP2kContext, chans) == 0x50, "MP2K context mispacked");
static_assert(offsetof(struct GBAMP2kMusicPlayerInfo, intp) == 0x3C, "MP2K player mispacked");
static_assert(offsetof(struct GBAMP2kSoundChannel, track) == 0x2C, "MP2K channel mispacked");
static_assert(sizeof(struct GBAMP2kSoundChannel) == CHANNEL_SIZE, "MP2K channel mispacked");

// How m4aSongNumStart begins. The addresses of the player and song tables follow it.
static const uint8_t _songNumStart[] = {
	0x00, 0xB5, 0x00, 0x04, 0x07, 0x4A, 0x08, 0x49, 0x40, 0x0B, 0x40, 0x18, 0x83, 0x88, 0x59, 0x00,
	0xC9, 0x18, 0x89, 0x00, 0x89, 0x18, 0x0A, 0x68, 0x01, 0x68, 0x10, 0x1C, 0x00, 0xF0
};
#define SONG_TABLE_OFFSET 0x28

static const int8_t _deltas[16] = { 0, 1, 4, 9, 16, 25, 36, 49, -64, -49, -36, -25, -16, -9, -4, -1 };

static float _clamp(float value, float low, float high) {
	return value < low ? low : value > high ? high : value;
}

// Memory that can be read without side effects, or NULL
static const uint8_t* _memory(const struct GBA* gba, uint32_t address, uint32_t size) {
	const uint8_t* base;
	uint32_t limit;
	uint32_t offset = address & 0x00FFFFFF;
	switch (address >> 24) {
	case GBA_REGION_EWRAM:
		base = (const uint8_t*) gba->memory.wram;
		limit = GBA_SIZE_EWRAM;
		offset &= GBA_SIZE_EWRAM - 1;
		break;
	case GBA_REGION_IWRAM:
		base = (const uint8_t*) gba->memory.iwram;
		limit = GBA_SIZE_IWRAM;
		offset &= GBA_SIZE_IWRAM - 1;
		break;
	case GBA_REGION_ROM0:
	case GBA_REGION_ROM0_EX:
		base = (const uint8_t*) gba->memory.rom;
		limit = gba->memory.romSize;
		offset = address & 0x01FFFFFF;
		break;
	default:
		return NULL;
	}
	if (!base || offset >= limit || size > limit - offset) {
		return NULL;
	}
	return &base[offset];
}

static uint32_t _read32(const struct GBA* gba, uint32_t address) {
	const uint8_t* data = _memory(gba, address & ~3, 4);
	return data ? data[0] | (data[1] << 8) | (data[2] << 16) | ((uint32_t) data[3] << 24) : 0;
}

static uint8_t _read8(const struct GBA* gba, uint32_t address) {
	const uint8_t* data = _memory(gba, address, 1);
	return data ? *data : 0;
}

static bool _isRam(uint32_t address) {
	uint32_t region = address >> 24;
	return (region == GBA_REGION_EWRAM || region == GBA_REGION_IWRAM) && !(address & 3);
}

static bool _isRom(uint32_t address) {
	uint32_t region = address >> 24;
	return region == GBA_REGION_ROM0 || region == GBA_REGION_ROM0_EX;
}

void mMP2kInit(struct mMP2k* mp2k, struct GBA* gba) {
	memset(mp2k, 0, sizeof(*mp2k));
	mp2k->gba = gba;
}

void mMP2kDeinit(struct mMP2k* mp2k) {
	free(mp2k->echo);
	mp2k->echo = NULL;
	mp2k->echoSize = 0;
}

void mMP2kReset(struct mMP2k* mp2k) {
	mp2k->active = false;
	mp2k->nPlayers = 0;
	mp2k->anyReplaced = false;
	mp2k->mute = 0;
	memset(mp2k->voices, 0, sizeof(mp2k->voices));
	if (mp2k->echo) {
		memset(mp2k->echo, 0, mp2k->echoSize * 2 * sizeof(*mp2k->echo));
	}
}

static bool _isSongHeader(const struct GBA* gba, uint32_t header) {
	const uint8_t* data = _memory(gba, header, 8);
	return data && !(header & 3) && data[0] <= MP2K_MAX_TRACKS;
}

void mMP2kSetSongTable(struct mMP2k* mp2k, uint32_t address) {
	mp2k->tableSearched = true;
	mp2k->songTable = 0;
	mp2k->songCount = 0;
	if (!_isRom(address) || (address & 3)) {
		return;
	}
	int count = 0;
	while (count < MP2K_MAX_SONGS) {
		uint32_t header = _read32(mp2k->gba, address + count * 8);
		if (!_isRom(header) || !_isSongHeader(mp2k->gba, header)) {
			break;
		}
		++count;
	}
	if (count) {
		mp2k->songTable = address;
		mp2k->songCount = count;
	}
}

static void _findSongTable(struct mMP2k* mp2k) {
	mp2k->tableSearched = true;
	const uint8_t* rom = (const uint8_t*) mp2k->gba->memory.rom;
	size_t size = mp2k->gba->memory.romSize;
	if (!rom || size < SONG_TABLE_OFFSET + 4) {
		return;
	}
	size_t i;
	for (i = 0; i <= size - SONG_TABLE_OFFSET - 4; i += 4) {
		if (rom[i + 1] != 0xB5 || memcmp(&rom[i], _songNumStart, sizeof(_songNumStart))) {
			continue;
		}
		mMP2kSetSongTable(mp2k, _read32(mp2k->gba, GBA_BASE_ROM0 + i + SONG_TABLE_OFFSET));
		if (mp2k->songTable) {
			return;
		}
	}
}

uint32_t mMP2kSongHeader(struct mMP2k* mp2k, int song) {
	if (!mp2k->tableSearched) {
		_findSongTable(mp2k);
	}
	if (song < 0 || song >= mp2k->songCount) {
		return 0;
	}
	return _read32(mp2k->gba, mp2k->songTable + song * 8);
}

static int _songNumber(struct mMP2k* mp2k, uint32_t header) {
	int i;
	for (i = 0; i < mp2k->songCount; ++i) {
		if (_read32(mp2k->gba, mp2k->songTable + i * 8) == header) {
			return i;
		}
	}
	return -1;
}

bool mMP2kSongLoops(struct mMP2k* mp2k, uint32_t header) {
	const struct GBA* gba = mp2k->gba;
	int tracks = _read8(gba, header);
	int i;
	for (i = 0; i < tracks && i < MP2K_MAX_TRACKS; ++i) {
		uint32_t command = _read32(gba, header + 8 + i * 4);
		int limit;
		for (limit = 0; limit < 0x10000; ++limit) {
			const uint8_t* data = _memory(gba, command, 1);
			if (!data || *data == 0xB1) { // FINE
				break;
			}
			if (*data == 0xB2) { // GOTO
				return true;
			}
			++command;
			switch (*data) {
			case 0xB3: // PATT
				command += 4;
				break;
			case 0xB5: // REPT
				command += 5;
				break;
			case 0xB9: // MEMACC
				command += 3;
				break;
			}
		}
	}
	return false;
}

static void _readPlayer(struct mMP2k* mp2k, struct mMP2kPlayer* player, uint32_t address) {
	const struct GBA* gba = mp2k->gba;
	if (player->address != address) {
		memset(player, 0, sizeof(*player));
		player->address = address;
		player->song = -1;
	}
	uint32_t header = _read32(gba, address + offsetof(struct GBAMP2kMusicPlayerInfo, songHeader));
	uint32_t status = _read32(gba, address + offsetof(struct GBAMP2kMusicPlayerInfo, status));
	uint32_t clock = _read32(gba, address + offsetof(struct GBAMP2kMusicPlayerInfo, clock));
	player->trackCount = _read8(gba, address + offsetof(struct GBAMP2kMusicPlayerInfo, trackCount));
	if (player->trackCount > MP2K_MAX_TRACKS) {
		player->trackCount = MP2K_MAX_TRACKS;
	}
	player->tracks = _read32(gba, address + offsetof(struct GBAMP2kMusicPlayerInfo, tracks));
	player->started = false;

	enum mMP2kSongState state = MP2K_SONG_NONE;
	if (header && (status & 0xFFFF) && _isSongHeader(gba, header)) {
		state = status & STATUS_PAUSED ? MP2K_SONG_PAUSED : MP2K_SONG_PLAYING;
	}
	if (header != player->header) {
		player->header = header;
		player->song = _songNumber(mp2k, header);
		player->started = state != MP2K_SONG_NONE;
	} else if (state == MP2K_SONG_PLAYING) {
		// The clock counts up from 0, also when the song loops
		player->started = player->state == MP2K_SONG_NONE || (clock < player->clock && clock < 24);
	}
	player->state = state;
	player->clock = clock;

	int volume = -1;
	int i;
	for (i = 0; i < player->trackCount; ++i) {
		uint32_t track = player->tracks + i * TRACK_SIZE;
		if (!(_read8(gba, track + offsetof(struct GBAMP2kMusicPlayerTrack, flags)) & TRACK_EXISTS)) {
			continue;
		}
		int x = _read8(gba, track + offsetof(struct GBAMP2kMusicPlayerTrack, volX));
		if (x > volume) {
			volume = x;
		}
	}
	if (volume >= 0) {
		player->volume = volume / 64.f;
	} else if (player->started) {
		player->volume = 1;
	}
}

void mMP2kUpdate(struct mMP2k* mp2k) {
	const struct GBA* gba = mp2k->gba;
	uint32_t context = _read32(gba, CONTEXT_POINTER);
	uint32_t magic = _isRam(context) ? _read32(gba, context) : 0;
	if (magic != MP2K_MAGIC && magic != MP2K_MAGIC + 1) {
		if (mp2k->active && (!_isRam(context) || magic - MP2K_MAGIC > 16)) {
			mMP2kReset(mp2k);
		}
		return;
	}
	if (!mp2k->tableSearched) {
		_findSongTable(mp2k);
	}
	mp2k->active = true;
	mp2k->context = context;

	int n = 0;
	uint32_t address = _read32(gba, context + offsetof(struct GBAMP2kContext, intp));
	while (n < MP2K_MAX_PLAYERS && _isRam(address)) {
		uint32_t id = _read32(gba, address + offsetof(struct GBAMP2kMusicPlayerInfo, magic));
		if (id != MP2K_MAGIC && id != MP2K_MAGIC + 1) {
			break;
		}
		_readPlayer(mp2k, &mp2k->players[n], address);
		++n;
		address = _read32(gba, address + offsetof(struct GBAMP2kMusicPlayerInfo, intp));
	}
	mp2k->nPlayers = n;
}

static const struct mMP2kPlayer* _trackPlayer(const struct mMP2k* mp2k, uint32_t track) {
	int i;
	for (i = 0; i < mp2k->nPlayers; ++i) {
		const struct mMP2kPlayer* player = &mp2k->players[i];
		if (track >= player->tracks && track < player->tracks + player->trackCount * TRACK_SIZE) {
			return player;
		}
	}
	return NULL;
}

static void _updateVoice(struct mMP2k* mp2k, struct mMP2kVoice* voice, uint32_t address, int32_t engineRate) {
	const struct GBA* gba = mp2k->gba;
	uint8_t status = _read8(gba, address + offsetof(struct GBAMP2kSoundChannel, status));
	if (!(status & CHANNEL_ON) || (status & (CHANNEL_START | CHANNEL_STOP)) == (CHANNEL_START | CHANNEL_STOP)) {
		voice->active = false;
		return;
	}
	uint32_t track = _read32(gba, address + offsetof(struct GBAMP2kSoundChannel, track));
	if (track) {
		// A note that fades away after its track has let go of it keeps what it had
		const struct mMP2kPlayer* player = _trackPlayer(mp2k, track);
		voice->muted = player && player->replaced;
	}
	if (status & CHANNEL_START) {
		// The engine has not played any of this note yet
		voice->active = false;
		return;
	}

	uint32_t wave = _read32(gba, address + offsetof(struct GBAMP2kSoundChannel, waveData));
	uint32_t left = _read32(gba, address + offsetof(struct GBAMP2kSoundChannel, ct));
	uint32_t size = _read32(gba, wave + 0xC);
	uint8_t type = _read8(gba, address + offsetof(struct GBAMP2kSoundChannel, type));
	bool wasActive = voice->active && voice->wave == wave;
	bool compressed = type & TYPE_COMPRESSED;
	if (!size || left > size || !_memory(gba, wave, 16) ||
	    !_memory(gba, wave + 16, compressed ? (size + 63) / 64 * 33 : size)) {
		voice->active = false;
		return;
	}
	voice->wave = wave;
	voice->data = wave + 16;
	voice->size = size;
	voice->compressed = compressed;
	voice->reverse = type & TYPE_REVERSE;
	voice->loops = (status & CHANNEL_LOOP) && !voice->reverse;
	voice->loopStart = _read32(gba, wave + 8);
	if (voice->loopStart >= size) {
		voice->loops = false;
	}
	if (!wasActive) {
		voice->blockIndex = UINT32_MAX;
		voice->left = 0;
		voice->right = 0;
	}

	voice->step = type & TYPE_FIXED ? engineRate : (int32_t) _read32(gba, address + offsetof(struct GBAMP2kSoundChannel, freq));
	if (voice->step < 0 || voice->step > 1 << 20) {
		voice->step = 0;
	}

	// The game is now at the end of what it mixed for a frame, so it was this far at its start
	double frame = voice->step * VIDEO_TOTAL_LENGTH / GBA_ARM7TDMI_FREQUENCY;
	double position = (double) size - left - frame;
	if (position < 0) {
		double wrapped = position + size - voice->loopStart;
		position = wasActive && voice->loops && wrapped >= voice->loopStart ? wrapped : 0;
	} else if (voice->loops && wasActive && position < voice->loopStart && voice->position >= voice->loopStart) {
		position += size - voice->loopStart;
	}
	double drift = voice->position - position;
	if (voice->loops && fabs(drift) > (size - voice->loopStart) / 2.) {
		drift -= copysign(size - voice->loopStart, drift);
	}
	if (!wasActive || fabs(drift) > frame * 2 + 16) {
		voice->position = position;
	}

	voice->targetRight = _read8(gba, address + offsetof(struct GBAMP2kSoundChannel, envelopeRight)) / 256.f;
	voice->targetLeft = _read8(gba, address + offsetof(struct GBAMP2kSoundChannel, envelopeLeft)) / 256.f;
	if (!wasActive) {
		voice->left = voice->targetLeft;
		voice->right = voice->targetRight;
	}
	voice->active = true;
}

void mMP2kUpdateVoices(struct mMP2k* mp2k) {
	const struct GBA* gba = mp2k->gba;
	bool wasReplaced = mp2k->anyReplaced;
	mp2k->anyReplaced = false;
	mp2k->mute = 0;
	int i;
	for (i = 0; i < mp2k->nPlayers; ++i) {
		mp2k->anyReplaced = mp2k->anyReplaced || mp2k->players[i].replaced;
	}
	if (!mp2k->active || !mp2k->anyReplaced) {
		if (wasReplaced) {
			memset(mp2k->voices, 0, sizeof(mp2k->voices));
		}
		return;
	}

	// The Game Boy's channels belong to one note each
	uint32_t psg = _read32(gba, mp2k->context + offsetof(struct GBAMP2kContext, cgbChans));
	if (_isRam(psg)) {
		for (i = 0; i < 4; ++i) {
			uint32_t track = _read32(gba, psg + i * CHANNEL_SIZE + offsetof(struct GBAMP2kSoundChannel, track));
			const struct mMP2kPlayer* player = track ? _trackPlayer(mp2k, track) : NULL;
			if (player && player->replaced) {
				mp2k->mute |= 1 << i;
			}
		}
	}

	mp2k->mute |= 0x30;
	int32_t engineRate = _read32(gba, mp2k->context + offsetof(struct GBAMP2kContext, pcmFreq));
	for (i = 0; i < MP2K_MAX_SOUND_CHANNELS; ++i) {
		uint32_t address = mp2k->context + offsetof(struct GBAMP2kContext, chans) + i * CHANNEL_SIZE;
		_updateVoice(mp2k, &mp2k->voices[i], address, engineRate);
	}
	mp2k->reverb = _read8(gba, mp2k->context + offsetof(struct GBAMP2kContext, reverb)) & 0x7F;
	mp2k->reverbFrames = _read8(gba, mp2k->context + offsetof(struct GBAMP2kContext, pcmDmaPeriod));

	// The same scale as in GBAAudioSample, from a sample of 1
	const struct GBAAudio* audio = &gba->audio;
	float a = audio->forceDisableChA ? 0 : audio->volumeChA ? 4 : 2;
	float b = audio->forceDisableChB ? 0 : audio->volumeChB ? 4 : 2;
	float master = audio->masterVolume * 3 / 16.f;
	if (!audio->enable) {
		master = 0;
	}
	// The engine plays its right side on channel A
	mp2k->gainLeftA = audio->chALeft ? a * master : 0;
	mp2k->gainRightA = audio->chARight ? a * master : 0;
	mp2k->gainLeftB = audio->chBLeft ? b * master : 0;
	mp2k->gainRightB = audio->chBRight ? b * master : 0;
}

static int _sampleAt(struct mMP2k* mp2k, struct mMP2kVoice* voice, uint32_t index) {
	if (index >= voice->size) {
		if (!voice->loops) {
			return 0;
		}
		index = voice->loopStart + (index - voice->loopStart) % (voice->size - voice->loopStart);
	}
	if (voice->reverse) {
		index = voice->size - 1 - index;
	}
	if (!voice->compressed) {
		return (int8_t) _read8(mp2k->gba, voice->data + index);
	}
	uint32_t block = index / 64;
	if (block != voice->blockIndex) {
		const uint8_t* data = _memory(mp2k->gba, voice->data + block * 33, 33);
		if (!data) {
			return 0;
		}
		int8_t sample = data[0];
		voice->block[0] = sample;
		sample += _deltas[data[1] & 0xF];
		voice->block[1] = sample;
		int i;
		for (i = 1; i < 32; ++i) {
			sample += _deltas[data[i + 1] >> 4];
			voice->block[i * 2] = sample;
			sample += _deltas[data[i + 1] & 0xF];
			voice->block[i * 2 + 1] = sample;
		}
		voice->blockIndex = block;
	}
	return voice->block[index % 64];
}

void mMP2kRender(struct mMP2k* mp2k, float* samples, size_t count, unsigned rate) {
	if (!mp2k->anyReplaced || !rate) {
		return;
	}
	// Frames are this long
	size_t frame = rate * (VIDEO_TOTAL_LENGTH / (float) GBA_ARM7TDMI_FREQUENCY);
	size_t echoSize = frame * (mp2k->reverbFrames ? mp2k->reverbFrames : 1);
	if (mp2k->reverb && mp2k->echoSize != echoSize && mp2k->reverbFrames <= 32) {
		free(mp2k->echo);
		mp2k->echo = calloc(echoSize * 2, sizeof(*mp2k->echo));
		mp2k->echoSize = mp2k->echo ? echoSize : 0;
		mp2k->echoPosition = 0;
	}
	bool reverb = mp2k->reverb && mp2k->echo;
	float ramp = 1.f / frame;

	size_t i;
	for (i = 0; i < count; ++i) {
		float left = 0;
		float right = 0;
		int v;
		for (v = 0; v < MP2K_MAX_SOUND_CHANNELS; ++v) {
			struct mMP2kVoice* voice = &mp2k->voices[v];
			if (!voice->active) {
				continue;
			}
			if (!voice->muted) {
				uint32_t index = voice->position;
				float fraction = voice->position - index;
				float sample = _sampleAt(mp2k, voice, index);
				sample += (_sampleAt(mp2k, voice, index + 1) - sample) * fraction;
				left += sample * voice->left;
				right += sample * voice->right;
			}
			voice->left += _clamp(voice->targetLeft - voice->left, -ramp, ramp);
			voice->right += _clamp(voice->targetRight - voice->right, -ramp, ramp);
			voice->position += voice->step / rate;
			if (voice->position >= voice->size) {
				if (voice->loops) {
					voice->position -= voice->size - voice->loopStart;
				} else {
					voice->active = false;
				}
			}
		}
		if (reverb) {
			float* echo = &mp2k->echo[mp2k->echoPosition * 2];
			const float* next = &mp2k->echo[(mp2k->echoPosition + frame) % mp2k->echoSize * 2];
			float wet = (echo[0] + echo[1] + next[0] + next[1]) * mp2k->reverb / 512.f;
			left += wet;
			right += wet;
			echo[0] = left;
			echo[1] = right;
			mp2k->echoPosition = (mp2k->echoPosition + 1) % mp2k->echoSize;
		}
		left = _clamp(left, -128, 127);
		right = _clamp(right, -128, 127);
		samples[i * 2] += right * mp2k->gainLeftA + left * mp2k->gainLeftB;
		samples[i * 2 + 1] += right * mp2k->gainRightA + left * mp2k->gainRightB;
	}
}
