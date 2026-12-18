/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "mix-private.h"

#ifdef ENABLE_SCRIPTING
#include <mgba/core/scripting.h>
#ifdef M_CORE_GBA
#include <mgba/gba/core.h>
#include <mgba/internal/gba/gba.h>
#endif
#include <mgba/internal/gba/widescreen.h>
#include <mgba/script.h>
#include <mgba-util/vfs.h>

mSCRIPT_DECLARE_STRUCT(mMix);

/* Matches: the game must be the same for every player, so a script can look but not touch */

static void _noVoid(struct mCore* core) {
	UNUSED(core);
}

static bool _noState(struct mCore* core, const void* state) {
	UNUSED(core);
	UNUSED(state);
	return false;
}

static bool _noExtraState(struct mCore* core, const struct mStateExtdata* state) {
	UNUSED(core);
	UNUSED(state);
	return false;
}

static bool _noFile(struct mCore* core, struct VFile* vf) {
	UNUSED(core);
	if (vf) {
		vf->close(vf);
	}
	return false;
}

static void _noBusWrite8(struct mCore* core, uint32_t address, uint8_t value) {
	UNUSED(core);
	UNUSED(address);
	UNUSED(value);
}

static void _noBusWrite16(struct mCore* core, uint32_t address, uint16_t value) {
	UNUSED(core);
	UNUSED(address);
	UNUSED(value);
}

static void _noBusWrite32(struct mCore* core, uint32_t address, uint32_t value) {
	UNUSED(core);
	UNUSED(address);
	UNUSED(value);
}

static void _noRawWrite8(struct mCore* core, uint32_t address, int segment, uint8_t value) {
	UNUSED(core);
	UNUSED(address);
	UNUSED(segment);
	UNUSED(value);
}

static void _noRawWrite16(struct mCore* core, uint32_t address, int segment, uint16_t value) {
	UNUSED(core);
	UNUSED(address);
	UNUSED(segment);
	UNUSED(value);
}

static void _noRawWrite32(struct mCore* core, uint32_t address, int segment, uint32_t value) {
	UNUSED(core);
	UNUSED(address);
	UNUSED(segment);
	UNUSED(value);
}

static bool _noWriteRegister(struct mCore* core, const char* name, int32_t in) {
	UNUSED(core);
	UNUSED(name);
	UNUSED(in);
	return false;
}

static bool _noSavedata(struct mCore* core, const void* sram, size_t size, bool writeback) {
	UNUSED(core);
	UNUSED(sram);
	UNUSED(size);
	UNUSED(writeback);
	return false;
}

// Reading through the bus can change some hardware
static uint32_t _quietRead8(struct mCore* core, uint32_t address) {
	return core->rawRead8(core, address, -1);
}

static uint32_t _quietRead16(struct mCore* core, uint32_t address) {
	return core->rawRead16(core, address, -1);
}

static uint32_t _quietRead32(struct mCore* core, uint32_t address) {
	return core->rawRead32(core, address, -1);
}

static struct mMix* _activeMix(void) {
	struct mScriptContext* context = mScriptActiveContext();
	struct mScriptValue* value = context ? mScriptContextGetGlobal(context, "mix") : NULL;
	return value ? value->value.opaque : NULL;
}

// The keys go to the player's input instead, which the match sends to everyone
static void _matchAddKeys(struct mCore* core, uint32_t keys) {
	UNUSED(core);
	struct mMix* mix = _activeMix();
	if (mix) {
		mix->keys |= keys;
		mix->keyFrames = 1 << 30;
	}
}

static void _matchClearKeys(struct mCore* core, uint32_t keys) {
	UNUSED(core);
	struct mMix* mix = _activeMix();
	if (mix) {
		mix->keys &= ~keys;
	}
}

static void _matchSetKeys(struct mCore* core, uint32_t keys) {
	_matchClearKeys(core, ~0);
	_matchAddKeys(core, keys);
}

static void _protect(struct mMix* mix, struct mCore* saved) {
	struct mCore* core = mix->core;
	*saved = *core;
	if (!mix->options.online) {
		return;
	}
	core->reset = _noVoid;
	core->runFrame = _noVoid;
	core->runLoop = _noVoid;
	core->step = _noVoid;
	core->loadState = _noState;
	core->loadExtraState = _noExtraState;
	core->loadROM = _noFile;
	core->loadSave = _noFile;
	core->loadTemporarySave = _noFile;
	core->loadPatch = _noFile;
	core->busRead8 = _quietRead8;
	core->busRead16 = _quietRead16;
	core->busRead32 = _quietRead32;
	core->busWrite8 = _noBusWrite8;
	core->busWrite16 = _noBusWrite16;
	core->busWrite32 = _noBusWrite32;
	core->rawWrite8 = _noRawWrite8;
	core->rawWrite16 = _noRawWrite16;
	core->rawWrite32 = _noRawWrite32;
	core->writeRegister = _noWriteRegister;
	core->savedataRestore = _noSavedata;
	core->addKeys = _matchAddKeys;
	core->clearKeys = _matchClearKeys;
	core->setKeys = _matchSetKeys;
}

static void _unprotect(struct mMix* mix, const struct mCore* saved) {
	if (!mix->options.online) {
		return;
	}
	struct mCore* core = mix->core;
	core->reset = saved->reset;
	core->runFrame = saved->runFrame;
	core->runLoop = saved->runLoop;
	core->step = saved->step;
	core->loadState = saved->loadState;
	core->loadExtraState = saved->loadExtraState;
	core->loadROM = saved->loadROM;
	core->loadSave = saved->loadSave;
	core->loadTemporarySave = saved->loadTemporarySave;
	core->loadPatch = saved->loadPatch;
	core->busRead8 = saved->busRead8;
	core->busRead16 = saved->busRead16;
	core->busRead32 = saved->busRead32;
	core->busWrite8 = saved->busWrite8;
	core->busWrite16 = saved->busWrite16;
	core->busWrite32 = saved->busWrite32;
	core->rawWrite8 = saved->rawWrite8;
	core->rawWrite16 = saved->rawWrite16;
	core->rawWrite32 = saved->rawWrite32;
	core->writeRegister = saved->writeRegister;
	core->savedataRestore = saved->savedataRestore;
	core->addKeys = saved->addKeys;
	core->clearKeys = saved->clearKeys;
	core->setKeys = saved->setKeys;
	// Loading a state also sets the clock, even when the core doesn't take the state
	core->rtc = saved->rtc;
}

void mMixScriptTrigger(struct mMix* mix, const char* event, int nArgs, int a, int b) {
	if (!mix->script) {
		return;
	}
	struct mCore saved;
	_protect(mix, &saved);
	if (nArgs) {
		struct mScriptList args;
		mScriptListInit(&args, 2);
		*mScriptListAppend(&args) = mSCRIPT_MAKE_S32(a);
		if (nArgs > 1) {
			*mScriptListAppend(&args) = mSCRIPT_MAKE_S32(b);
		}
		mScriptContextTriggerCallback(mix->script, event, &args);
		mScriptListDeinit(&args);
	} else {
		mScriptContextTriggerCallback(mix->script, event, NULL);
	}
	_unprotect(mix, &saved);
}

/* The "mix" object */

static struct mScriptValue* _scriptPath(const struct mMix* mix, const char* name) {
	char* path = mMixFile(mix, name);
	struct mScriptValue* value = mScriptStringCreateFromUTF8(path);
	free(path);
	return value;
}

static bool _scriptPlayMusic(struct mMix* mix, const char* name, float volume, bool loop, float fade, float loopStart, float loopEnd) {
	mMixStopVoice(mix, mix->music, fade);
	struct mMixMediaOptions options = { .loop = loop, .loopStart = loopStart, .loopEnd = loopEnd };
	char* path = mMixFile(mix, name);
	mix->music = mMixPlay(mix, path, MIX_VOICE_MUSIC, volume, &options);
	free(path);
	struct mMixVoice* voice = mMixGetVoice(mix, mix->music);
	if (voice && fade > 0) {
		voice->fade = 0;
		voice->fadeStep = 1 / fade;
	}
	return voice;
}

static void _scriptStopMusic(struct mMix* mix, float fade) {
	mMixStopVoice(mix, mix->music, fade);
	mix->music = 0;
}

static void _scriptPauseMusic(struct mMix* mix, float fade) {
	mMixPauseVoice(mix, mix->music, fade);
}

static void _scriptResumeMusic(struct mMix* mix, float fade) {
	mMixResumeVoice(mix, mix->music, fade);
}

static void _scriptMusicVolume(struct mMix* mix, float volume, float fade) {
	struct mMixVoice* voice = mMixGetVoice(mix, mix->music);
	if (voice && !voice->stopping && !voice->pausing) {
		voice->fadeTo = volume;
		voice->fadeStep = 1 / (fade > 0.02f ? fade : 0.02f);
	}
}

static bool _scriptMusicPlaying(struct mMix* mix) {
	struct mMixVoice* voice = mMixGetVoice(mix, mix->music);
	return voice && !voice->paused && !voice->stopping;
}

static int32_t _scriptPlaySound(struct mMix* mix, const char* name, float volume, float pan) {
	struct mMixMediaOptions options = { .loopStart = -1, .loopEnd = -1 };
	char* path = mMixFile(mix, name);
	int id = mMixPlay(mix, path, MIX_VOICE_SOUND, volume, &options);
	free(path);
	struct mMixVoice* voice = mMixGetVoice(mix, id);
	if (voice) {
		voice->pan = pan < -1 ? -1 : pan > 1 ? 1 : pan;
	}
	return id;
}

static void _scriptStopSound(struct mMix* mix, int32_t id, float fade) {
	struct mMixVoice* voice = mMixGetVoice(mix, id);
	if (voice && voice->kind == MIX_VOICE_SOUND) {
		mMixStopVoice(mix, id, fade);
	}
}

static bool _scriptPlayVideo(struct mMix* mix, const char* name, bool hold, bool skip, float volume) {
	char* path = mMixFile(mix, name);
	bool ok = mMixPlayVideo(mix, path, hold, skip, volume, 0);
	free(path);
	return ok;
}

static bool _scriptVideoPlaying(struct mMix* mix) {
	return mix->video.media;
}

static double _scriptVideoTime(struct mMix* mix) {
	return mix->video.media ? mix->video.time : 0;
}

static void _scriptReplaceSong(struct mMix* mix, uint32_t number, const char* name, float volume, int32_t loop) {
	struct mMixSong song = {
		.path = name && *name ? (char*) name : NULL,
		.volume = volume,
		.loop = loop < 0 ? MIX_LOOP_AUTO : loop ? MIX_LOOP_YES : MIX_LOOP_NO,
		.loopStart = -1,
		.loopEnd = -1
	};
	mMixReplaceSong(mix, number, &song);
}

static int32_t _scriptSongPlaying(struct mMix* mix, int32_t player) {
	struct mMixSongStatus songs[MIX_PLAYERS];
	int count = mMixGetSongs(mix, songs, MIX_PLAYERS);
	return player >= 0 && player < count && songs[player].playing ? songs[player].song : -1;
}

static void _scriptPress(struct mMix* mix, int32_t key, int32_t frames) {
	if (key >= 0 && key < 32) {
		mMixPress(mix, 1u << key, frames);
	}
}

static void _scriptMute(struct mMix* mix, bool pcm, bool psg) {
	mix->scriptMute = (pcm ? 0x30 : 0) | (psg ? 0x0F : 0);
}

static bool _scriptSetMargins(struct mMix* mix, int32_t left, int32_t right, int32_t top, int32_t bottom) {
#ifdef M_CORE_GBA
	struct GBAWidescreen margins = { left, right, top, bottom };
	if (!GBAWidescreenIsValid(&margins)) {
		return false;
	}
	GBACoreSetMargins(mix->core, &margins);
	return true;
#else
	return false;
#endif
}

static struct GBAMarginStyle* _style(struct mMix* mix) {
#ifdef M_CORE_GBA
	return GBACoreMarginStyle(mix->core);
#else
	return NULL;
#endif
}

static void _styleChanged(struct mMix* mix) {
#ifdef M_CORE_GBA
	GBACoreMarginStyleChanged(mix->core);
#endif
}

static void _scriptMarginBackground(struct mMix* mix, int32_t bg, const char* how) {
	struct GBAMarginStyle* style = _style(mix);
	if (!style || bg < 0 || bg > 3) {
		return;
	}
	uint8_t layer = GBA_MARGIN_SHOW;
	if (!strcmp(how, "hide")) {
		layer = GBA_MARGIN_HIDE;
	} else if (!strcmp(how, "tiles")) {
		layer = GBA_MARGIN_MAP;
	}
	if (style->bg[bg] != layer) {
		style->bg[bg] = layer;
		_styleChanged(mix);
	}
}

static void _scriptMarginSprites(struct mMix* mix, bool show) {
	struct GBAMarginStyle* style = _style(mix);
	if (style && style->hideObj == show) {
		style->hideObj = !show;
		_styleChanged(mix);
	}
}

static void _scriptMarginBlack(struct mMix* mix, bool black) {
	struct GBAMarginStyle* style = _style(mix);
	if (style && style->black != black) {
		style->black = black;
		_styleChanged(mix);
	}
}

static void _scriptMarginTile(struct mMix* mix, int32_t bg, int32_t x, int32_t y, int32_t tile) {
	struct GBAMarginStyle* style = _style(mix);
	if (!style || bg < 0 || bg > 3) {
		return;
	}
	uint16_t* entry = &style->map[bg][(y & (GBA_MARGIN_MAP_SIZE - 1)) * GBA_MARGIN_MAP_SIZE + (x & (GBA_MARGIN_MAP_SIZE - 1))];
	uint16_t value = tile < 0 ? GBA_MARGIN_MAP_EMPTY : tile;
	if (*entry != value) {
		*entry = value;
		_styleChanged(mix);
	}
}

static void _scriptClearMarginTiles(struct mMix* mix, int32_t bg) {
	struct GBAMarginStyle* style = _style(mix);
	if (!style || bg < 0 || bg > 3) {
		return;
	}
	memset(style->map[bg], 0xFF, sizeof(style->map[bg]));
	_styleChanged(mix);
}

mSCRIPT_DECLARE_STRUCT_C_METHOD(mMix, WSTR, path, _scriptPath, 1, CHARP, name);
mSCRIPT_DECLARE_STRUCT_METHOD_WITH_DEFAULTS(mMix, BOOL, playMusic, _scriptPlayMusic, 6, CHARP, file, F32, volume, BOOL, loop, F32, fade, F32, loopStart, F32, loopEnd);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD_WITH_DEFAULTS(mMix, stopMusic, _scriptStopMusic, 1, F32, fade);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD_WITH_DEFAULTS(mMix, pauseMusic, _scriptPauseMusic, 1, F32, fade);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD_WITH_DEFAULTS(mMix, resumeMusic, _scriptResumeMusic, 1, F32, fade);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD_WITH_DEFAULTS(mMix, setMusicVolume, _scriptMusicVolume, 2, F32, volume, F32, fade);
mSCRIPT_DECLARE_STRUCT_METHOD(mMix, BOOL, musicPlaying, _scriptMusicPlaying, 0);
mSCRIPT_DECLARE_STRUCT_METHOD_WITH_DEFAULTS(mMix, S32, playSound, _scriptPlaySound, 3, CHARP, file, F32, volume, F32, pan);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD_WITH_DEFAULTS(mMix, stopSound, _scriptStopSound, 2, S32, id, F32, fade);
mSCRIPT_DECLARE_STRUCT_METHOD_WITH_DEFAULTS(mMix, BOOL, playVideo, _scriptPlayVideo, 4, CHARP, file, BOOL, hold, BOOL, skip, F32, volume);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, stopVideo, mMixStopVideo, 0);
mSCRIPT_DECLARE_STRUCT_METHOD(mMix, BOOL, videoPlaying, _scriptVideoPlaying, 0);
mSCRIPT_DECLARE_STRUCT_METHOD(mMix, F64, videoTime, _scriptVideoTime, 0);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD_WITH_DEFAULTS(mMix, replaceSong, _scriptReplaceSong, 4, U32, song, CHARP, file, F32, volume, S32, loop);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, restoreSong, mMixRestoreSong, 1, U32, song);
mSCRIPT_DECLARE_STRUCT_METHOD_WITH_DEFAULTS(mMix, S32, songPlaying, _scriptSongPlaying, 1, S32, player);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD_WITH_DEFAULTS(mMix, press, _scriptPress, 2, S32, key, S32, frames);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, mute, _scriptMute, 2, BOOL, samples, BOOL, tones);
mSCRIPT_DECLARE_STRUCT_METHOD_WITH_DEFAULTS(mMix, BOOL, setMargins, _scriptSetMargins, 4, S32, left, S32, right, S32, top, S32, bottom);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, marginBackground, _scriptMarginBackground, 2, S32, bg, CHARP, how);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, marginSprites, _scriptMarginSprites, 1, BOOL, show);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, marginBlack, _scriptMarginBlack, 1, BOOL, black);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, setMarginTile, _scriptMarginTile, 4, S32, bg, S32, x, S32, y, S32, tile);
mSCRIPT_DECLARE_STRUCT_VOID_METHOD(mMix, clearMarginTiles, _scriptClearMarginTiles, 1, S32, bg);

mSCRIPT_DEFINE_STRUCT(mMix)
	mSCRIPT_DEFINE_CLASS_DOCSTRING(
		"The mix that the script belongs to. File names are from the mix's folder. Volumes go from 0 to 1, "
		"or above to make a quiet file louder, and times are in seconds."
	)
	mSCRIPT_DEFINE_DOCSTRING("Get the full path of a file of the mix, for example for image.load")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, path)
	mSCRIPT_DEFINE_DOCSTRING("Play music, in place of any that playMusic started before. Returns whether there is such a file")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, playMusic)
	mSCRIPT_DEFINE_DOCSTRING("Stop the music that playMusic started")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, stopMusic)
	mSCRIPT_DEFINE_DOCSTRING("Pause the music that playMusic started")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, pauseMusic)
	mSCRIPT_DEFINE_DOCSTRING("Go on with the music from where it was paused")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, resumeMusic)
	mSCRIPT_DEFINE_DOCSTRING("Change how loud the music is, for example while someone speaks")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, setMusicVolume)
	mSCRIPT_DEFINE_DOCSTRING("Whether music that playMusic started is playing")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, musicPlaying)
	mSCRIPT_DEFINE_DOCSTRING("Play a sound once, with pan from -1 for left to 1 for right. Returns a number for stopSound")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, playSound)
	mSCRIPT_DEFINE_DOCSTRING("Stop a sound that playSound started")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, stopSound)
	mSCRIPT_DEFINE_DOCSTRING(
		"Play a video over the whole window. With hold the game waits for it to end, except in an online match; "
		"with skip the player can end it with Start"
	)
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, playVideo)
	mSCRIPT_DEFINE_DOCSTRING("End the video")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, stopVideo)
	mSCRIPT_DEFINE_DOCSTRING("Whether a video is playing")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, videoPlaying)
	mSCRIPT_DEFINE_DOCSTRING("How far the video is")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, videoTime)
	mSCRIPT_DEFINE_DOCSTRING(
		"Play a file in place of one of the game's songs or sound effects from the next time it starts, or nothing "
		"if the file is \"\". loop is 1, 0, or -1 to do as the game's song does"
	)
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, replaceSong)
	mSCRIPT_DEFINE_DOCSTRING("Undo replaceSong, or a line in mix.ini")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, restoreSong)
	mSCRIPT_DEFINE_DOCSTRING("The number of the song that one of the game's music players is playing, or -1")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, songPlaying)
	mSCRIPT_DEFINE_DOCSTRING("Press a key, see C.GBA_KEY, for some frames")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, press)
	mSCRIPT_DEFINE_DOCSTRING(
		"Silence the game's own sound: its recorded samples, its Game Boy style tones, or both. What the mix plays "
		"is still heard"
	)
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, mute)
	mSCRIPT_DEFINE_DOCSTRING("Show this many more pixels on each side of the screen. left and right go in steps of 8. Returns false if the result is too large")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, setMargins)
	mSCRIPT_DEFINE_DOCSTRING(
		"How a background is drawn beside the game's screen: \"show\" for what the game has there, \"hide\" for "
		"nothing, or \"tiles\" for those from setMarginTile"
	)
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, marginBackground)
	mSCRIPT_DEFINE_DOCSTRING("Whether sprites are drawn beside the game's screen")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, marginSprites)
	mSCRIPT_DEFINE_DOCSTRING("Whether there is nothing but black beside the game's screen, for example in menus")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, marginBlack)
	mSCRIPT_DEFINE_DOCSTRING(
		"Put a tile in a background's own 64x64 map for beside the screen. It scrolls with the background. tile has the "
		"format of the GBA's maps, or is -1 for none"
	)
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, setMarginTile)
	mSCRIPT_DEFINE_DOCSTRING("Take all tiles out of a background's map for beside the screen")
	mSCRIPT_DEFINE_STRUCT_METHOD(mMix, clearMarginTiles)
mSCRIPT_DEFINE_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, playMusic)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_F32(1),
	mSCRIPT_VAL(BOOL, true),
	mSCRIPT_F32(0),
	mSCRIPT_F32(-1),
	mSCRIPT_F32(-1)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, stopMusic)
	mSCRIPT_F32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, pauseMusic)
	mSCRIPT_F32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, resumeMusic)
	mSCRIPT_F32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, setMusicVolume)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_F32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, playSound)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_F32(1),
	mSCRIPT_F32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, stopSound)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_F32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, playVideo)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_VAL(BOOL, true),
	mSCRIPT_VAL(BOOL, true),
	mSCRIPT_F32(1)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, replaceSong)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_F32(1),
	mSCRIPT_S32(-1)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, songPlaying)
	mSCRIPT_S32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, press)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_S32(4)
mSCRIPT_DEFINE_DEFAULTS_END;

mSCRIPT_DEFINE_STRUCT_BINDING_DEFAULTS(mMix, setMargins)
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_NO_DEFAULT,
	mSCRIPT_S32(0),
	mSCRIPT_S32(0)
mSCRIPT_DEFINE_DEFAULTS_END;

void mMixScriptInit(struct mMix* mix) {
	char* path = mMixFile(mix, mix->info.script);
	struct VFile* vf = VFileOpen(path, O_RDONLY);
	if (!vf) {
		mLOG(MIX, ERROR, "Can't open %s", path);
		free(path);
		return;
	}
	vf->close(vf);

	struct mScriptContext* script = calloc(1, sizeof(*script));
	mix->script = script;
	mScriptContextInit(script);
	mScriptContextAttachStdlib(script);
	mScriptContextAttachCanvas(script);
	mScriptContextAttachImage(script);
	mScriptContextAttachInput(script);
#ifdef USE_JSON_C
	mScriptContextAttachStorage(script);
#endif
	mScriptContextRegisterEngines(script);
	mScriptContextAttachLogger(script, mix->options.logger);
	struct mScriptValue* value = mScriptValueAlloc(mSCRIPT_TYPE_MS_S(mMix));
	value->value.opaque = mix;
	mScriptContextSetGlobal(script, "mix", value);
	mScriptContextSetDocstring(script, "mix", "The mix that the script belongs to, an instance of struct::mMix");
	mScriptCanvasUpdateBackend(script, mix->backend);
	mScriptCanvasSetInternalScale(script, mix->scale);
	if (mix->options.setupScript) {
		mix->options.setupScript(script, mix->options.user);
	}
	mScriptContextAttachCoreQuietly(script, mix->core);

	struct mCore saved;
	_protect(mix, &saved);
	if (!mScriptContextLoadFile(script, path)) {
		mLOG(MIX, ERROR, "There is a mistake in %s", path);
		struct TableIterator iter;
		if (HashTableIteratorStart(&script->engines, &iter)) {
			do {
				struct mScriptEngineContext* engine = HashTableIteratorGetValue(&script->engines, &iter);
				const char* error = engine->getError(engine);
				if (error && mix->options.logger) {
					mLogExplicit(mix->options.logger, _mLOG_CAT_MIX, mLOG_ERROR, "%s", error);
				}
			} while (HashTableIteratorNext(&script->engines, &iter));
		}
	}
	_unprotect(mix, &saved);
	free(path);
}

void mMixScriptDeinit(struct mMix* mix) {
	if (!mix->script) {
		return;
	}
	mScriptContextDetachCore(mix->script);
#ifdef USE_JSON_C
	mScriptStorageFlushAll(mix->script);
#endif
	mScriptContextDeinit(mix->script);
	free(mix->script);
	mix->script = NULL;
}
#endif
