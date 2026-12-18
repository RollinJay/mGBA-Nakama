# Mixes

A *mix* is a folder of files that changes how a game looks and sounds, without changing the game: music and sound effects of your own in place of the game's, HD videos in place of its cutscenes, a wider screen, and sharp graphics on top. The idea is that of [melonMix](https://github.com/vitor251093/KHMelonMix) for the Nintendo DS, for Game Boy Advance games.

The game runs as it always did, and the mix is a layer over it. The same save works with and without the mix, and you can use a mix in an online match even when the other players don't have it.

mGBA comes without mixes, and a mix holds no part of the game. You need your own copy of the game, and the music and videos are yours to make or to find.

## Your first mix

1. Start the game in mGBA and open **Tools > Mixes...**.
2. Click **New mix...** and give it a name. mGBA makes a folder for it with a `mix.ini`, where every line is explained.
3. Click **Open folder**, and put your files in there, for example music in a folder `music`.
4. Open `mix.ini` in a text editor and add lines, as described below.
5. Click **Reload** in the Mixes window to hear and see the change. The game keeps running.

The Mixes window also chooses the mix for a game, or **None** for the game as it was, and remembers that. **Messages** tells what is wrong when a line in `mix.ini` or a file doesn't work.

To give a mix to someone, zip its folder. They unzip it into their own `mixes` folder, which is where **Open folder** leads.

## Music and sound effects

In the games that this works with, every song and sound effect has a number. While you play, **Playing now** in the Mixes window shows the numbers. Note the number when you hear the song that you want to replace, and write in `mix.ini`:

```ini
[songs]
12 = music/battle.ogg
87 = sounds/jump.wav
88 = none
```

Song 12 now plays from `music/battle.ogg`, and number 88 makes no sound. Songs without a line stay the game's own. When the game stops, pauses, fades or turns down a song, your file does the same.

Files can be ogg, opus, flac, mp3, wav, and most others that FFmpeg reads. Options go behind the file, with commas:

| Option | What it does |
|---|---|
| `volume=80` | Percent. The default is 100, and up to 400 makes a quiet file louder |
| `loop=12.5-95` | Plays from the start to second 95, then goes round from 12.5 to 95 |
| `loop=12.5` | The same, to the end of the file |
| `loop=yes`, `loop=no` | Goes round as a whole, or plays once. Without this, the file does what the game's song does |
| `resume=yes` | Goes on from where the song was when the game last left it, for example after a battle |

`musicVolume` and `effectVolume` under `[sound]` set how loud all of the mix's music and effects are.

**The original music of a game from another console.** For a GBA version of a Super Nintendo game, replace each song with a recording of the original. Seamless loops matter most: find the second where the loop begins and the second where it ends, and use `loop=`. Use ogg, flac or wav for these, as mp3 can add a little silence at the ends of a file.

### Which games this works with

mGBA finds the numbers in games that use the sound engine that Nintendo gave to developers, often called MP2K or Sappy. Many GBA games use it, but not all of them. If **Playing now** shows numbers while you play, it works. If it shows none:

- If you know where the game's song table is, tell mGBA with `songTable = 0x08123456` under `[sound]`. Tools and lists of ROM hackers have the address for many games.
- Otherwise the game has an engine of its own. `[songs]` does nothing then, but a [script](#scripts) can still do it: it reads from the game's memory which music is on, silences the game's sound with `mix:mute`, and plays your file.

Game Boy and Game Boy Color games always need a script for music.

## Videos

A video plays over the whole window, at its own resolution, with its own sound. Each line names the video and says when it plays:

```ini
[videos]
movies/opening.mp4 = song 1
movies/ending.mp4 = byte 0x02001234 5, press=start
```

- `song 1` plays it when the game starts song 1. Cutscenes often have a song of their own, which makes this the easy way.
- `byte 0x02001234 5` plays it when the byte at that address of the game's memory becomes 5. `half` and `word` read 2 and 4 bytes. To find an address, use **Tools > Game state views > Search memory...**: look for a number that has one value before the cutscene and another during it.

The game waits while the video plays. The player can skip the video with Start. Options:

| Option | What it does |
|---|---|
| `press=start` | Presses this key in the game when the video is over, to skip the cutscene that it stands in for. Several keys: `press=a+start` |
| `hold=no` | Lets the game run on behind the video, for a video that is as long as the cutscene |
| `skip=no` | The player can't skip it |
| `volume=80` | Percent |

mp4 files with H.264 video and AAC sound work well. Video is decoded by the processor, so 1080p is fine on most computers and 4K may not be.

## A wider screen

```ini
[widescreen]
left = 40
right = 40
```

This is for Game Boy Advance games, not Game Boy ones. It adds 40 pixels on each side of the GBA's 240×160, which makes the picture 320×160. `top` and `bottom` add lines. Left and right go in steps of 8, and the whole picture can be at most 512×256.

The game doesn't know about the new space, so what is there depends on the game. The GBA keeps a map that is larger than its screen, and many games fill it ahead of the player; those look right at once. Others leave old tiles there, or make enemies appear only at the edge of the old screen. What helps:

- `bg0 = no` keeps a background out of the new space, and `bg1` to `bg3` the same for the others. Use it for menus and text boxes that repeat there. `sprites = no` does it for sprites.
- A script can change the width as you go, for example with none in menus, make the new space black, or put tiles there itself with `mix:setMarginTile`.
- A mix can come with a patch for the game, in IPS, UPS or BPS format, that makes the game fill the space: `patch = wide.bps` under `[mix]`. [widescreen.md](widescreen.md) tells how a patched game learns about it.

The wider screen needs mGBA's software renderer, which is the default (**Settings > Enhancements**).

## Scripts

What `mix.ini` can't do, a script in the [Lua](https://www.lua.org) language can. Put `script = main.lua` under `[mix]`. The script has all that [mGBA's scripts](https://mgba.io/docs/scripting.html) have, such as `emu` for the game's memory and `callbacks`, and an object `mix`:

| | |
|---|---|
| `mix:playMusic(file, volume, loop, fade, loopStart, loopEnd)` | Plays music. All but the file can be left out. Also `stopMusic(fade)`, `pauseMusic(fade)`, `resumeMusic(fade)`, `setMusicVolume(volume, fade)`, `musicPlaying()` |
| `mix:playSound(file, volume, pan)` | Plays a sound once, and returns a number for `stopSound(number, fade)` |
| `mix:replaceSong(number, file, volume, loop)` | As a line in `[songs]`. `restoreSong(number)` undoes it, `songPlaying(player)` tells which song is on |
| `mix:playVideo(file, hold, skip, volume)` | Plays a video. Also `stopVideo()`, `videoPlaying()`, `videoTime()` |
| `mix:mute(samples, tones)` | Silences the game's own sound |
| `mix:press(key, frames)` | Presses a key, such as `C.GBA_KEY.START` |
| `mix:setMargins(left, right, top, bottom)` | Changes the size of the picture |
| `mix:marginBackground(bg, how)` | `"show"`, `"hide"`, or `"tiles"` for tiles of the script's own |
| `mix:setMarginTile(bg, x, y, tile)`, `mix:clearMarginTiles(bg)` | Those tiles, in a map of 64 by 64 that scrolls with the background |
| `mix:marginSprites(show)`, `mix:marginBlack(black)` | Sprites, or nothing but black, in the new space |
| `mix:path(file)` | The full path of a file of the mix, for `image.load` |

Volumes go from 0 to 1 and times are in seconds. `callbacks:add` also knows `"song"`, which gets the number of a song that starts and the player that it is on, and `"videoEnded"`.

Music for a game with a sound engine of its own could look like this, with the addresses and numbers of that game:

```lua
local files = { [3] = "music/town.ogg", [4] = "music/battle.ogg" }
local last

callbacks:add("frame", function()
	local now = emu:read8(0x02001234)
	if now == last then return end
	last = now
	if files[now] then
		mix:mute(true, true)
		mix:playMusic(files[now], 1, true)
	else
		mix:mute(false, false)
		mix:stopMusic(0.5)
	end
end)
```

`mix:mute` silences the effects along with the music, as it can't tell them apart in such a game. If the game plays music as tones and effects as samples, or the other way round, mute only one of the two.

### Sharp graphics

`canvas:newLayer(width, height)` makes a picture over the game with the game's pixels. `canvas:newHDLayer(width, height)` makes one with more: it is drawn at the resolution of the window.

```lua
local box = canvas:newHDLayer(960, 240)
local picture = image.load(mix:path("pictures/box.png"))
box.image:drawImageOpaque(picture, 0, 0)
box:setSize(240, 60)        -- in the game's pixels
box:setPosition(0, 100)
box:update()
```

Load the picture on a line of its own, as here: `box.image` only lasts until the next call. There can be 8 HD layers. They are above videos too, which makes them good for subtitles.

## In online matches

A mix also works in mGBA's netplay window, for link cable games and the others. Each player has their own mix or none, and chooses it as usual, by starting the game once outside the match.

Every player's computer has to run exactly the same game, so in a match a mix can only watch it:

- What a script writes to the game's memory is ignored, and so are save states, resets and the like. Keys from `mix:press` and `press=` count as the player's own.
- The game can't wait for a video. It runs on behind it, as with `hold=no`, and gets the Start that skips the video too.
- A mix's patch isn't used. If a game needs one, all players put the patched game in the match's profile.

## What a mix can't do

- Replace single sprites or background tiles with HD ones, or draw the game itself at a higher resolution. Layers are on top of the whole picture.
- Show parts of a level that the game hasn't loaded, without a patch or a script that fills them in.

## For developers

| Path | What it is |
|---|---|
| `include/mgba/feature/mix.h`, `src/feature/mix/` | Mixes: the file, music and videos (`media.c`, with FFmpeg), the song numbers (`mp2k.c`), and the script object |
| `src/platform/qt/MixController.cpp`, `MixView.cpp` | Finding and choosing mixes, and the Mixes window |
| `src/platform/qt/netplay/NetplayRunner.cpp`, `MixLayers.cpp` | Mixes in matches |
| `res/mix-template.ini` | What **New mix...** starts from |
| `tools/mixes/testrom/` | `mixtest.gba`, a test program with two tunes, an effect and a "cutscene", with its source and build script |

The mix sees the game through hooks that do nothing without one, and mixes its sound into the game's output at the game's sample rate. Music and videos need a build with FFmpeg (`USE_FFMPEG`), and scripts one with Lua; the rest works without them.

`test-feature-mix-mix` holds the unit tests (build with `-DBUILD_SUITE=ON`). To check that a mix leaves a match alone, run the same match with and without it; the two traces must be the same files:

```
mgba-netplay-online-test --stress --frames 1500 --profile tools/netplay/profiles/mixtest-2p.ini --trace without.txt
mgba-netplay-online-test --stress --frames 1500 --profile tools/netplay/profiles/mixtest-2p.ini --trace with.txt --mix path/to/mix
```
