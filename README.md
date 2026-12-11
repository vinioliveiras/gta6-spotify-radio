# Spotify Radio for GTA VI (VODKA)

A new radio station for GTA VI running on the [VODKA](https://github.com/skuza-oss/vodka) emulator: it plays
**your PC's Spotify** in the car, with a Brazilian **trunk-bass rattle** ("grave de porta-malas") that shakes in
time with the music's bass.

- **A new station.** Spotify is added to the radio wheel; none of the game's stations are replaced.
- **Now playing.** The wheel shows the current Spotify song and artist, updated when the track changes.
- **Trunk rattle.** A recorded rattle of a car's trunk plays on the kicks and bass notes. It measures the bass against
  the song's own bass level, so Spotify's equalizer (bass boost) doesn't make it buzz all the time, and it stays
  quiet on vocals and parts with no bass.
- **Spotify stays quiet on your speakers** while the station is tuned in, and comes back when you switch station or
  leave the car.

## Requirements

- **GTA VI**, the Xbox Series dump, running on **VODKA** (or another emulator that loads `.dll` mods from a `mods`
  folder next to its exe). Made and tested on VODKA v0.5.5 with game version 1.0.2.1. The mod finds what it needs in
  the game's code by byte patterns, so it also tries other versions; if something is not found, that part is
  turned off (it never guesses) and `spotify-radio.log` says what.
- **The Spotify desktop app for Windows** (not the web player): the mod captures the sound of `Spotify.exe`.
- **Windows 10 version 2004 or newer, or Windows 11** (per-app audio capture).

No ViceHook, Kerosene or Visual C++ redistributable needed: the DLL is self-contained. It works alongside them.

## Install

1. Download `spotify-radio.zip` from the [latest release](../../releases/latest).
2. Copy `spotify-radio.dll` and `rattle_long.wav` into the `mods` folder next to `vodka.exe`
   (create the folder if it doesn't exist).
3. Open Spotify and play something, then start the game. Get in a car and pick **Spotify** on the radio wheel.

Without `rattle_long.wav` the station plays without the trunk rattle.

## Settings

On the first start the mod writes `mods\spotify-radio.ini`. Changes apply within a second, also while playing.

| Section | Key | Default | What it does |
|---|---|---|---|
| `[station]` | `volume` | `1.5` | Loudness of the station in the car (1 = as Spotify plays it). Peaks are rounded off, never clipped. |
| `[eq]` | `on`, `preamp`, `60` … `15000` | flat | The station's own 6-band equalizer (dB, -12 to 12), applied before the rattle listens. |
| `[rattle]` | `on` | `1` | The trunk rattle on/off. |
| `[rattle]` | `level` | `1.6` | How loud the rattle is. |
| `[rattle]` | `hit` | `0.3` | How strong a bass hit must be to shake the trunk (lower = more sensitive). |
| `[rattle]` | `adaptive` | `1` | 1: follow the beats relative to the song's own bass. 0: fixed levels (older behaviour). |

## Known limitations

- The station's icon on the wheel is blank. The wheel draws station logos from the game's own UI files, one per
  original station, so a new station has none yet.
- Song names use the game's UI font: Latin text is fine, Japanese/Chinese/emoji may not show.
- If the game crashes while the station is on, Spotify may stay quiet on your speakers; the next start of the mod
  gives the volume back (a helper process also does this when the game exits).

## How it works

- **Audio:** per-process WASAPI loopback of the Spotify process tree (`src/wzspot.cpp`). While the station plays,
  Spotify's own session is turned down to -48 dB and the capture is scaled back up, so you only hear it through
  the car.
- **Station:** a copy of the first station's settings with its own name, appended to the game's station list while
  the list is built, so it's a real station on the wheel. Its sound is replaced at the game's radio submix.
- **Song text:** Windows' media session (SMTC) gives the song and artist; the wheel's song/artist text for our
  station is answered with them.
- **Rattle:** `src/rattle.cpp`, a bass follower (lowpass, ~20 ms power, onset detection against the song's own
  bass average, a gate on the bass's share of the sound) driving a recorded trunk sample.

## Building

Visual Studio 2022 or newer (MSVC x64). Run `build.bat`; it makes `out\spotify-radio.dll`, plus:

- `out\preview.exe`: plays the station (Spotify + EQ + rattle) on your speakers outside the game. `R` toggles the
  rattle, Enter quits.
- `out\record.exe out.wav [seconds]`: records Spotify's sound as the station gets it, for tuning the rattle.

## Credits

The trunk sample is an original recording by the author. Capture and rattle code come from the author's OpenZ
project. Thanks to the VODKA/larp authors and to the VISE catalog (letilav0/VISE) for documenting the radio.
This project is not affiliated with Rockstar Games, Take-Two or Spotify; you need your own copy of the game.

MIT License.
