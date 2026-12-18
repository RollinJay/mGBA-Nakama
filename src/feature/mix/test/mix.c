/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "util/test/suite.h"

#include "feature/mix/mix-private.h"

#include <mgba/feature/video-backend.h>
#include <mgba/gba/core.h>
#include <mgba/internal/gba/gba.h>
#include <mgba-util/audio-buffer.h>
#include <mgba-util/image.h>
#include <mgba-util/vfs.h>
#ifdef ENABLE_SCRIPTING
#include <mgba/script.h>
#endif

#include <math.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(PATH, MODE) _mkdir(PATH)
#endif

#define ROM_SIZE 0x10000
#define SONG_TABLE 0x1000
#define SONG_A 0x2000
#define SONG_B 0x2100
#define SONG_FX 0x2200
#define WAVE_MUSIC 0x3000
#define WAVE_FX 0x4000
#define WAVE_SIZE 1024

#define CONTEXT 0x02000000
#define PLAYER_MUSIC 0x02001000
#define PLAYER_FX 0x02001100
#define TRACKS_MUSIC 0x02002000
#define TRACKS_FX 0x02002800
#define PSG_CHANNELS 0x02003000
#define CHANNEL(X) (CONTEXT + 0x50 + (X) * 0x40)

#define MUSIC_TONE 1000
#define FX_TONE 3000
#define FILE_TONE 500
#define ENGINE_RATE 13379

static char _dir[256];

struct Test {
	struct mCore* core;
	struct mMix* mix;
	uint8_t* rom;
	mColor* pixels;
};

static void _put16(uint8_t* to, uint32_t value) {
	to[0] = value;
	to[1] = value >> 8;
}

static void _put32(uint8_t* to, uint32_t value) {
	_put16(to, value);
	_put16(to + 2, value >> 16);
}

static char* _file(const char* name) {
	static char path[512];
	snprintf(path, sizeof(path), "%s/%s", _dir, name);
	return path;
}

static void _writeText(const char* name, const char* text) {
	FILE* file = fopen(_file(name), "wb");
	assert_non_null(file);
	fputs(text, file);
	fclose(file);
}

static void _writeWav(const char* name, const int16_t* samples, size_t count, unsigned rate) {
	uint8_t header[44] = "RIFF";
	_put32(&header[4], 36 + count * 4);
	memcpy(&header[8], "WAVEfmt ", 8);
	_put32(&header[16], 16);
	_put16(&header[20], 1);
	_put16(&header[22], 2);
	_put32(&header[24], rate);
	_put32(&header[28], rate * 4);
	_put16(&header[32], 4);
	_put16(&header[34], 16);
	memcpy(&header[36], "data", 4);
	_put32(&header[40], count * 4);
	FILE* file = fopen(_file(name), "wb");
	assert_non_null(file);
	fwrite(header, 1, sizeof(header), file);
	fwrite(samples, 4, count, file);
	fclose(file);
}

static void _writeTone(const char* name, double tone, double seconds, unsigned rate) {
	size_t count = seconds * rate;
	int16_t* samples = malloc(count * 4);
	size_t i;
	for (i = 0; i < count; ++i) {
		samples[i * 2] = samples[i * 2 + 1] = 10000 * sin(2 * M_PI * tone * i / rate);
	}
	_writeWav(name, samples, count, rate);
	free(samples);
}

/* A ROM that does nothing, but has the data of a game with MP2K */
static uint8_t* _makeRom(void) {
	static const uint8_t songNumStart[] = {
		0x00, 0xB5, 0x00, 0x04, 0x07, 0x4A, 0x08, 0x49, 0x40, 0x0B, 0x40, 0x18, 0x83, 0x88, 0x59, 0x00,
		0xC9, 0x18, 0x89, 0x00, 0x89, 0x18, 0x0A, 0x68, 0x01, 0x68, 0x10, 0x1C, 0x00, 0xF0
	};
	uint8_t* rom = calloc(1, ROM_SIZE);
	_put32(&rom[0], 0xEA00002E); // to 0xC0
	memcpy(&rom[0xAC], "AMXE", 4);
	rom[0xB2] = 0x96;
	_put32(&rom[0xC0], 0xEAFFFFFE);
	memcpy(&rom[0x400], songNumStart, sizeof(songNumStart));
	_put32(&rom[0x428], 0x08000000 + SONG_TABLE);
	static const uint32_t songs[] = { SONG_A, SONG_B, SONG_FX };
	int i;
	for (i = 0; i < 3; ++i) {
		_put32(&rom[SONG_TABLE + i * 8], 0x08000000 + songs[i]);
		rom[songs[i]] = 1;
		_put32(&rom[songs[i] + 8], 0x08000000 + songs[i] + 0x40);
	}
	// Song A goes round. The GOTO's address must not be taken for commands.
	static const uint8_t loops[] = { 0xBC, 0x00, 0xB3, 0xB1, 0xB1, 0x00, 0x08, 0x98, 0xB2, 0x40, 0x20, 0x00, 0x08, 0xB1 };
	memcpy(&rom[SONG_A + 0x40], loops, sizeof(loops));
	static const uint8_t ends[] = { 0xBC, 0x00, 0xD0, 0x3C, 0x7F, 0x98, 0xB1 };
	memcpy(&rom[SONG_B + 0x40], ends, sizeof(ends));
	memcpy(&rom[SONG_FX + 0x40], ends, sizeof(ends));

	for (i = 0; i < 2; ++i) {
		uint8_t* wave = &rom[i ? WAVE_FX : WAVE_MUSIC];
		_put32(&wave[8], 0);
		_put32(&wave[12], WAVE_SIZE);
		int s;
		for (s = 0; s < WAVE_SIZE; ++s) {
			// 64 periods, so a tone is this many samples per second / 16
			wave[16 + s] = (int8_t) (100 * sin(2 * M_PI * s / 16));
		}
	}
	return rom;
}

static void _startSong(struct mCore* core, uint32_t player, uint32_t tracks, uint32_t header) {
	core->busWrite32(core, player, 0x08000000 + header);
	core->busWrite32(core, player + 0x4, 1);
	core->busWrite8(core, player + 0x8, 1);
	core->busWrite32(core, player + 0xC, 0);
	core->busWrite32(core, player + 0x2C, tracks);
	core->busWrite8(core, tracks, 0x80);
	core->busWrite8(core, tracks + 0x13, 64);
}

static void _startNote(struct mCore* core, int channel, uint32_t wave, uint32_t track, int tone) {
	core->busWrite8(core, CHANNEL(channel), 0x12);
	core->busWrite8(core, CHANNEL(channel) + 0xA, 0x80);
	core->busWrite8(core, CHANNEL(channel) + 0xB, 0x80);
	core->busWrite32(core, CHANNEL(channel) + 0x18, WAVE_SIZE);
	core->busWrite32(core, CHANNEL(channel) + 0x20, tone * 16);
	core->busWrite32(core, CHANNEL(channel) + 0x24, 0x08000000 + wave);
	core->busWrite32(core, CHANNEL(channel) + 0x2C, track);
}

static void _startEngine(struct mCore* core) {
	core->busWrite32(core, 0x03007FF0, CONTEXT);
	core->busWrite32(core, CONTEXT, MP2K_MAGIC);
	core->busWrite8(core, CONTEXT + 0xB, 7);
	core->busWrite32(core, CONTEXT + 0x14, ENGINE_RATE);
	core->busWrite32(core, CONTEXT + 0x1C, PSG_CHANNELS);
	core->busWrite32(core, CONTEXT + 0x24, PLAYER_MUSIC);
	core->busWrite32(core, PLAYER_MUSIC + 0x34, MP2K_MAGIC);
	core->busWrite32(core, PLAYER_MUSIC + 0x3C, PLAYER_FX);
	core->busWrite32(core, PLAYER_FX + 0x34, MP2K_MAGIC);
	core->busWrite16(core, 0x04000084, 0x80);
	core->busWrite16(core, 0x04000082, 0xA90E);
	core->busWrite16(core, 0x04000088, 0x4200);
}

/* What the game's sound engine does in a frame */
static void _runEngine(struct mCore* core) {
	int i;
	for (i = 0; i < 2; ++i) {
		uint32_t player = i ? PLAYER_FX : PLAYER_MUSIC;
		if (core->busRead32(core, player + 4) == 1) {
			core->busWrite32(core, player + 0xC, core->busRead32(core, player + 0xC) + 2);
		}
	}
	for (i = 0; i < 12; ++i) {
		if (!core->busRead8(core, CHANNEL(i))) {
			continue;
		}
		int32_t left = core->busRead32(core, CHANNEL(i) + 0x18);
		left -= core->busRead32(core, CHANNEL(i) + 0x20) * 280896. / 16777216 + 0.5;
		while (left <= 0) {
			left += WAVE_SIZE;
		}
		core->busWrite32(core, CHANNEL(i) + 0x18, left);
	}
}

/* How much of a tone there is, as its amplitude */
static double _tone(const int16_t* samples, size_t count, double tone, unsigned rate) {
	double re = 0;
	double im = 0;
	size_t i;
	for (i = 0; i < count; ++i) {
		double window = 1 - cos(2 * M_PI * i / count);
		re += samples[i * 2] * window * cos(2 * M_PI * tone * i / rate);
		im += samples[i * 2] * window * sin(2 * M_PI * tone * i / rate);
	}
	return 2 * sqrt(re * re + im * im) / count;
}

static size_t _run(struct Test* test, int frames, int16_t* out, size_t max) {
	size_t count = 0;
	struct mAudioBuffer* buffer = test->core->getAudioBuffer(test->core);
	mAudioBufferClear(buffer);
	int i;
	for (i = 0; i < frames; ++i) {
		_runEngine(test->core);
		test->core->runFrame(test->core);
		if (out) {
			count += mAudioBufferRead(buffer, &out[count * 2], max - count);
		} else {
			mAudioBufferClear(buffer);
		}
	}
	return count;
}

static void _open(struct Test* test, const char* ini, bool online) {
	memset(test, 0, sizeof(*test));
	test->rom = _makeRom();
	test->core = GBACoreCreate();
	assert_non_null(test->core);
	assert_true(test->core->init(test->core));
	mCoreInitConfig(test->core, NULL);
	test->core->opts.skipBios = true;
	test->core->opts.volume = 0x100;
	test->core->opts.useBios = false;
	mCoreConfigSetIntValue(&test->core->config, "gba.widescreen", 1);
	GBACoreAllowWidescreen(test->core, true);
	test->pixels = calloc(512 * 256, sizeof(mColor));
	test->core->setVideoBuffer(test->core, test->pixels, 512);
	test->core->setAudioBufferSize(test->core, 8192);
	struct VFile* vf = VFileFromConstMemory(test->rom, ROM_SIZE);
	assert_true(test->core->loadROM(test->core, vf));
	if (ini) {
		_writeText("mix.ini", ini);
		struct mMixOptions options = { .online = online };
		test->mix = mMixOpen(_dir, &options);
		assert_non_null(test->mix);
		mMixSetCore(test->mix, test->core);
	}
	test->core->reset(test->core);
	if (test->mix) {
		mMixStarted(test->mix);
	}
	test->core->runFrame(test->core);
	_startEngine(test->core);
}

static void _close(struct Test* test) {
	mMixClose(test->mix);
	mCoreConfigDeinit(&test->core->config);
	test->core->deinit(test->core);
	free(test->pixels);
	free(test->rom);
}

static void _waitForFiles(struct Test* test) {
	int i;
	for (i = 0; i < MIX_VOICES; ++i) {
		if (test->mix->voices[i].id && test->mix->voices[i].media) {
			mMixMediaWait(test->mix->voices[i].media);
		}
	}
}

M_TEST_SUITE_SETUP(Mix) {
	snprintf(_dir, sizeof(_dir), "mix-test-%u", (unsigned) time(NULL));
	assert_int_equal(mkdir(_dir, 0755), 0);
	_writeTone("music.wav", FILE_TONE, 3, 48000);
	_writeTone("short.wav", FILE_TONE, 0.5, 22050);
	return 0;
}

M_TEST_SUITE_TEARDOWN(Mix) {
	static const char* const files[] = { "music.wav", "short.wav", "ramp.wav", "movie.y4m", "main.lua", "mix.ini" };
	size_t i;
	for (i = 0; i < sizeof(files) / sizeof(*files); ++i) {
		remove(_file(files[i]));
	}
	rmdir(_dir);
	return 0;
}

M_TEST_DEFINE(info) {
	struct Test test;
	_open(&test, NULL, false);
	_writeText("mix.ini", "[mix]\nname=A mix\ngames = ABCD, amxe 01234567\n");
	struct mMixInfo info;
	assert_true(mMixInfoLoad(&info, _dir));
	assert_string_equal(info.name, "A mix");
	assert_null(info.script);
	assert_true(mMixInfoMatches(&info, test.core, 0));
	mMixInfoDeinit(&info);
	_writeText("mix.ini", "[mix]\ngames = ABCD,01234567\n");
	assert_true(mMixInfoLoad(&info, _dir));
	assert_string_equal(info.name, _dir);
	assert_false(mMixInfoMatches(&info, test.core, 0));
	assert_true(mMixInfoMatches(&info, test.core, 0x01234567));
	mMixInfoDeinit(&info);
	assert_false(mMixInfoLoad(&info, "no-such-folder"));
	_close(&test);
}

M_TEST_DEFINE(exactLoop) {
	if (!mMixCanPlayFiles()) {
		skip();
	}
	int16_t ramp[20000 * 2];
	int i;
	for (i = 0; i < 20000; ++i) {
		ramp[i * 2] = i;
		ramp[i * 2 + 1] = -i;
	}
	_writeWav("ramp.wav", ramp, 20000, 10000);
	struct mMixMediaOptions options = { .loop = true, .loopStart = 0.5, .loopEnd = 1.5 };
	struct mMixMedia* media = mMixMediaOpen(_file("ramp.wav"), &options);
	mMixMediaWait(media);
	assert_false(mMixMediaFailed(media));
	assert_int_equal(mMixMediaRate(media), 10000);
	int expected = 0;
	int total = 0;
	while (total < 60000) {
		int16_t samples[777 * 2];
		assert_int_equal(mMixMediaRead(media, samples, 777), 777);
		for (i = 0; i < 777; ++i) {
			assert_int_equal(samples[i * 2], expected);
			assert_int_equal(samples[i * 2 + 1], -expected);
			++expected;
			if (expected == 15000) {
				expected = 5000;
			}
		}
		total += 777;
	}
	mMixMediaClose(media);

	options.loop = false;
	media = mMixMediaOpen(_file("ramp.wav"), &options);
	int16_t* all = malloc(30000 * 4);
	assert_int_equal(mMixMediaRead(media, all, 30000), 20000);
	assert_memory_equal(all, ramp, sizeof(ramp));
	free(all);
	mMixMediaClose(media);

	media = mMixMediaOpen("no-such-file.ogg", &options);
	mMixMediaWait(media);
	assert_true(mMixMediaFailed(media));
	mMixMediaClose(media);
}

M_TEST_DEFINE(replaceMusicKeepEffects) {
	if (!mMixCanPlayFiles()) {
		skip();
	}
	struct Test test;
	_open(&test, "[mix]\ngames=AMXE\n[songs]\n0=music.wav\n", false);
	size_t max = 65536 * 2;
	int16_t* samples = malloc(max * 4);

	_startSong(test.core, PLAYER_MUSIC, TRACKS_MUSIC, SONG_A);
	_startNote(test.core, 0, WAVE_MUSIC, TRACKS_MUSIC, MUSIC_TONE);
	_startNote(test.core, 1, WAVE_FX, TRACKS_FX, FX_TONE);
	_run(&test, 2, NULL, 0);
	_startSong(test.core, PLAYER_FX, TRACKS_FX, SONG_FX);
	_run(&test, 2, NULL, 0);
	_waitForFiles(&test);
	_run(&test, 10, NULL, 0);

	struct mMixSongStatus songs[4];
	assert_int_equal(mMixGetSongs(test.mix, songs, 4), 2);
	assert_int_equal(songs[0].song, 0);
	assert_true(songs[0].playing);
	assert_true(songs[0].replaced);
	assert_int_equal(songs[1].song, 2);
	assert_false(songs[1].replaced);
	assert_int_equal(test.mix->mixin.mute & 0x30, 0x30);

	unsigned rate = test.core->audioSampleRate(test.core);
	size_t count = _run(&test, 60, samples, max);
	assert_true(count > rate * 0.9);
	double file = _tone(samples, count, FILE_TONE, rate);
	double fx = _tone(samples, count, FX_TONE, rate);
	double music = _tone(samples, count, MUSIC_TONE, rate);
	assert_float_equal(file, 7000, 150);
	// 100, at half volume, as GBAAudioSample has it
	assert_float_equal(fx, 100 * 0.5 * 4 * 48, 500);
	assert_true(music < 50);

	// The game turns its music down, as for a fade or a voice
	test.core->busWrite8(test.core, TRACKS_MUSIC + 0x13, 16);
	_run(&test, 10, NULL, 0);
	count = _run(&test, 60, samples, max);
	assert_float_equal(_tone(samples, count, FILE_TONE, rate), 7000 / 4, 50);

	// The file is 3 seconds long, and the song loops
	_run(&test, 240, NULL, 0);
	count = _run(&test, 30, samples, max);
	assert_true(_tone(samples, count, FILE_TONE, rate) > 1500);

	// The game pauses it
	test.core->busWrite32(test.core, PLAYER_MUSIC + 4, 0x80000001);
	_run(&test, 10, NULL, 0);
	count = _run(&test, 30, samples, max);
	assert_true(_tone(samples, count, FILE_TONE, rate) < 5);
	test.core->busWrite32(test.core, PLAYER_MUSIC + 4, 1);
	_run(&test, 10, NULL, 0);
	count = _run(&test, 30, samples, max);
	assert_true(_tone(samples, count, FILE_TONE, rate) > 1500);

	// A song that isn't replaced
	_startSong(test.core, PLAYER_MUSIC, TRACKS_MUSIC, SONG_B);
	_run(&test, 10, NULL, 0);
	assert_int_equal(mMixGetSongs(test.mix, songs, 4), 2);
	assert_int_equal(songs[0].song, 1);
	assert_false(songs[0].replaced);
	assert_int_equal(test.mix->mixin.mute, 0);
	count = _run(&test, 30, samples, max);
	assert_true(_tone(samples, count, FILE_TONE, rate) < 5);

	free(samples);
	_close(&test);
}

M_TEST_DEFINE(replaceEffect) {
	if (!mMixCanPlayFiles()) {
		skip();
	}
	struct Test test;
	_open(&test, "[mix]\ngames=AMXE\n[songs]\n2=short.wav, volume=50\n", false);
	int16_t* samples = malloc(65536 * 4);
	// Into memory, as it is short
	if (test.mix->cache.running) {
		ThreadJoin(&test.mix->cache.thread);
		test.mix->cache.running = false;
	}
	_startSong(test.core, PLAYER_FX, TRACKS_FX, SONG_FX);
	_startNote(test.core, 1, WAVE_FX, TRACKS_FX, FX_TONE);
	_run(&test, 3, NULL, 0);
	// The game's own ends long before
	test.core->busWrite32(test.core, PLAYER_FX + 4, 0x80000000);
	test.core->busWrite8(test.core, CHANNEL(1), 0);
	unsigned rate = test.core->audioSampleRate(test.core);
	size_t count = _run(&test, 20, samples, 65536);
	assert_float_equal(_tone(samples, count, FILE_TONE, rate), 3500, 100);
	assert_true(_tone(samples, count, FX_TONE, rate) < 20);
	_run(&test, 20, NULL, 0);
	count = _run(&test, 20, samples, 65536);
	assert_true(_tone(samples, count, FILE_TONE, rate) < 5);
	free(samples);
	_close(&test);
}

M_TEST_DEFINE(missingFile) {
	if (!mMixCanPlayFiles()) {
		skip();
	}
	struct Test test;
	_open(&test, "[mix]\ngames=AMXE\n[songs]\n0=missing.ogg\n", false);
	_startSong(test.core, PLAYER_MUSIC, TRACKS_MUSIC, SONG_A);
	_run(&test, 1, NULL, 0);
	_waitForFiles(&test);
	_run(&test, 5, NULL, 0);
	struct mMixSongStatus songs[4];
	assert_int_equal(mMixGetSongs(test.mix, songs, 4), 2);
	assert_false(songs[0].replaced);
	assert_int_equal(test.mix->mixin.mute, 0);
	_close(&test);
}

/* The game must not notice: matches and savestates depend on it */
M_TEST_DEFINE(gameUnchanged) {
	struct Test plain;
	struct Test mixed;
	_open(&plain, NULL, false);
	_open(&mixed, "[mix]\ngames=AMXE\n[songs]\n0=music.wav\n2=none\n[widescreen]\nleft=40\nright=40\n", false);
	size_t size = plain.core->stateSize(plain.core);
	assert_int_equal(size, mixed.core->stateSize(mixed.core));
	void* a = calloc(1, size);
	void* b = calloc(1, size);
	int i;
	for (i = 0; i < 2; ++i) {
		struct mCore* core = i ? mixed.core : plain.core;
		_startSong(core, PLAYER_MUSIC, TRACKS_MUSIC, SONG_A);
		_startNote(core, 0, WAVE_MUSIC, TRACKS_MUSIC, MUSIC_TONE);
		// Something to hear from the Game Boy's channels
		core->busWrite16(core, 0x04000080, 0xFF77);
		core->busWrite16(core, 0x04000068, 0xF080);
		core->busWrite16(core, 0x0400006C, 0x8400);
		_run(i ? &mixed : &plain, 100, NULL, 0);
	}
	plain.core->saveState(plain.core, a);
	mixed.core->saveState(mixed.core, b);
	assert_memory_equal(a, b, size);
	unsigned width;
	unsigned height;
	mixed.core->currentVideoSize(mixed.core, &width, &height);
	assert_int_equal(width, 320);
	assert_int_equal(height, 160);
	assert_int_equal(mixed.core->busRead16(mixed.core, 0x04FFF792), plain.core->busRead16(plain.core, 0x04FFF792));
	free(a);
	free(b);
	_close(&plain);
	_close(&mixed);
}

static void _writeMovie(int frames) {
	FILE* file = fopen(_file("movie.y4m"), "wb");
	assert_non_null(file);
	fprintf(file, "YUV4MPEG2 W64 H36 F30:1 Ip A1:1 C420jpeg\n");
	int i;
	for (i = 0; i < frames; ++i) {
		fprintf(file, "FRAME\n");
		int p;
		for (p = 0; p < 64 * 36; ++p) {
			fputc(i * 8, file);
		}
		for (p = 0; p < 32 * 18 * 2; ++p) {
			fputc(128, file);
		}
	}
	fclose(file);
}

M_TEST_DEFINE(video) {
	if (!mMixCanPlayFiles()) {
		skip();
	}
	_writeMovie(20);
	struct mMixMediaOptions options = { .video = true, .loopStart = -1, .loopEnd = -1 };
	struct mMixMedia* media = mMixMediaOpen(_file("movie.y4m"), &options);
	mMixMediaWait(media);
	assert_false(mMixMediaFailed(media));
	bool ended = false;
	int shown = -1;
	int tries = 0;
	double time;
	for (time = 0; !ended && tries < 5000; ) {
		const struct mMixPicture* picture = mMixMediaPicture(media, time, &ended);
		if (picture) {
			++shown;
			assert_int_equal(picture->width, 64);
			assert_int_equal(picture->height, 36);
			assert_float_equal(picture->pixels[0], shown * 8 < 16 ? 0 : (shown * 8 - 16) * 255 / 219., 3);
			assert_int_equal(picture->pixels[3], 255);
			time = (shown + 1.001) / 30;
		}
		++tries;
		usleep(500);
	}
	assert_true(ended);
	assert_int_equal(shown, 19);
	mMixMediaClose(media);
}

M_TEST_DEFINE(videoHoldsGame) {
	if (!mMixCanPlayFiles()) {
		skip();
	}
	_writeMovie(30);
	struct Test test;
	_open(&test, "[mix]\ngames=AMXE\n[videos]\nmovie.y4m=byte 0x02004000 5, press=start+a\n", false);
	_run(&test, 3, NULL, 0);
	assert_false(mMixHoldsGame(test.mix));
	test.core->busWrite8(test.core, 0x02004000, 5);
	_run(&test, 1, NULL, 0);
	assert_true(mMixHoldsGame(test.mix));
	mMixMediaWait(test.mix->video.media);
	int frames = 0;
	int16_t samples[4096 * 2];
	while (mMixHoldsGame(test.mix) && frames < 600) {
		assert_true(mMixHoldFrame(test.mix, samples, 4096) > 500);
		++frames;
		usleep(1000);
	}
	// A second long
	assert_true(frames >= 58 && frames <= 64);
	_run(&test, 2, NULL, 0);
	assert_int_equal(test.core->getKeys(test.core), 0x9);
	_run(&test, 6, NULL, 0);
	assert_int_equal(test.core->getKeys(test.core), 0);
	// Only once, until it happens again
	assert_false(mMixHoldsGame(test.mix));
	test.core->busWrite8(test.core, 0x02004000, 0);
	_run(&test, 1, NULL, 0);
	test.core->busWrite8(test.core, 0x02004000, 5);
	_run(&test, 1, NULL, 0);
	assert_true(mMixHoldsGame(test.mix));
	_close(&test);

	// Nobody else in a match would wait
	_open(&test, "[mix]\ngames=AMXE\n[videos]\nmovie.y4m=byte 0x02004000 5\n", true);
	mMixFrame(test.mix);
	test.core->busWrite8(test.core, 0x02004000, 5);
	mMixFrame(test.mix);
	assert_non_null(test.mix->video.media);
	assert_false(mMixHoldsGame(test.mix));
	_close(&test);
}

#if defined(ENABLE_SCRIPTING) && defined(USE_LUA)
static int _global(struct Test* test, const char* name) {
	// Scripts here leave what they found in the game's memory or the mix's keys
	UNUSED(name);
	return test->core->busRead32(test->core, 0x02004010);
}

M_TEST_DEFINE(script) {
	_writeText("main.lua",
		"local n = 0\n"
		"callbacks:add('song', function(number, player)\n"
		"	emu:write32(0x02004010, 100 + number * 10 + player)\n"
		"end)\n"
		"callbacks:add('frame', function()\n"
		"	n = n + 1\n"
		"	if n == 5 then\n"
		"		assert(mix:setMargins(24, 24))\n"
		"		assert(not mix:setMargins(3, 0))\n"
		"		mix:marginBackground(1, 'tiles')\n"
		"		mix:setMarginTile(1, 2, 3, 0x1004)\n"
		"		mix:marginBlack(true)\n"
		"		mix:mute(true, false)\n"
		"		mix:press(C.GBA_KEY.START)\n"
		"		emu:write32(0x02004014, mix:songPlaying(0))\n"
		"	end\n"
		"end)\n");
	struct Test test;
	_open(&test, "[mix]\ngames=AMXE\nscript=main.lua\n", false);
	assert_non_null(mMixScriptContext(test.mix));
	_startSong(test.core, PLAYER_MUSIC, TRACKS_MUSIC, SONG_B);
	_run(&test, 2, NULL, 0);
	assert_int_equal(_global(&test, "song"), 110);
	_run(&test, 4, NULL, 0);
	assert_int_equal(test.core->busRead32(test.core, 0x02004014), 1);
	assert_int_equal(test.core->getKeys(test.core), 0x8);
	unsigned width;
	unsigned height;
	test.core->currentVideoSize(test.core, &width, &height);
	assert_int_equal(width, 288);
	assert_int_equal(test.mix->mixin.mute, 0x30);
	_close(&test);
}

M_TEST_DEFINE(scriptInMatch) {
	_writeText("main.lua",
		"callbacks:add('frame', function()\n"
		"	emu:write32(0x02004010, 5)\n"
		"	emu.memory.wram:write8(0x4010, 5)\n"
		"	emu:loadStateBuffer(emu:saveStateBuffer())\n"
		"	emu:reset()\n"
		"	emu:addKey(C.GBA_KEY.A)\n"
		"end)\n");
	struct Test test;
	_open(&test, "[mix]\ngames=AMXE\nscript=main.lua\n", true);
	uint32_t frame = test.core->frameCounter(test.core);
	assert_true(frame > 0);
	mMixFrame(test.mix);
	assert_int_equal(_global(&test, "none"), 0);
	assert_int_equal(test.core->frameCounter(test.core), frame);
	assert_int_equal(test.core->getKeys(test.core), 0);
	assert_int_equal(mMixKeys(test.mix), 1);
	// And the core works as before
	test.core->busWrite32(test.core, 0x02004010, 7);
	assert_int_equal(_global(&test, "none"), 7);
	_close(&test);
}
// As much of a window as scripts need
struct Window {
	struct VideoBackend d;
	struct mRectangle dimensions;
	int width;
	int height;
	const uint8_t* pixels;
};

static void _setLayerDimensions(struct VideoBackend* v, enum VideoLayer layer, const struct mRectangle* dimensions) {
	if (layer == VIDEO_LAYER_HD0) {
		((struct Window*) v)->dimensions = *dimensions;
	}
}

static void _setImageSize(struct VideoBackend* v, enum VideoLayer layer, int width, int height) {
	if (layer == VIDEO_LAYER_HD0) {
		((struct Window*) v)->width = width;
		((struct Window*) v)->height = height;
	}
}

static void _imageSize(struct VideoBackend* v, enum VideoLayer layer, int* width, int* height) {
	*width = layer == VIDEO_LAYER_HD0 ? ((struct Window*) v)->width : 0;
	*height = layer == VIDEO_LAYER_HD0 ? ((struct Window*) v)->height : 0;
}

static void _setImage(struct VideoBackend* v, enum VideoLayer layer, const void* pixels) {
	if (layer == VIDEO_LAYER_HD0) {
		((struct Window*) v)->pixels = pixels;
	}
}

M_TEST_DEFINE(scriptPicture) {
	struct mImage* picture = mImageCreate(96, 24, mCOLOR_ABGR8);
	mImageSetPixel(picture, 5, 6, 0xFF112233);
	assert_true(mImageSave(picture, _file("box.png"), NULL));
	mImageDestroy(picture);
	// The example in doc/mixes.md
	_writeText("main.lua",
		"local box = canvas:newHDLayer(96, 24)\n"
		"local picture = image.load(mix:path('box.png'))\n"
		"box.image:drawImageOpaque(picture, 0, 0)\n"
		"box:setSize(24, 6)\n"
		"box:setPosition(0, 100)\n"
		"box:update()\n"
		// box.image is gone by the time that the picture is there: an error, not a crash
		"assert(not pcall(function() box.image:drawImageOpaque(image.load(mix:path('box.png')), 0, 0) end))\n"
		"emu:write32(0x02004010, 9)\n");
	struct Window window = {
		.d = {
			.setLayerDimensions = _setLayerDimensions,
			.setImageSize = _setImageSize,
			.imageSize = _imageSize,
			.setImage = _setImage,
		},
	};
	struct Test test;
	_open(&test, NULL, false);
	_writeText("mix.ini", "[mix]\ngames=AMXE\nscript=main.lua\n");
	struct mMixOptions options = {0};
	test.mix = mMixOpen(_dir, &options);
	mMixSetCore(test.mix, test.core);
	mMixSetVideoScale(test.mix, 2);
	mMixSetVideoBackend(test.mix, &window.d);
	mMixStarted(test.mix);
	assert_int_equal(test.core->busRead32(test.core, 0x02004010), 9);
	_run(&test, 2, NULL, 0);
	assert_int_equal(window.width, 96);
	assert_int_equal(window.height, 24);
	assert_int_equal(window.dimensions.y, 200);
	assert_int_equal(window.dimensions.width, 48);
	assert_non_null(window.pixels);
	const uint8_t* pixel = &window.pixels[(6 * 96 + 5) * 4];
	assert_int_equal(pixel[0] | pixel[1] << 8 | pixel[2] << 16, 0x332211);
	_close(&test);
	assert_int_equal(window.width, 0);
}
#endif

M_TEST_SUITE_DEFINE_SETUP_TEARDOWN(Mix,
	cmocka_unit_test(info),
	cmocka_unit_test(exactLoop),
	cmocka_unit_test(replaceMusicKeepEffects),
	cmocka_unit_test(replaceEffect),
	cmocka_unit_test(missingFile),
	cmocka_unit_test(gameUnchanged),
	cmocka_unit_test(video),
	cmocka_unit_test(videoHoldsGame),
#if defined(ENABLE_SCRIPTING) && defined(USE_LUA)
	cmocka_unit_test(script),
	cmocka_unit_test(scriptInMatch),
	cmocka_unit_test(scriptPicture),
#endif
)
