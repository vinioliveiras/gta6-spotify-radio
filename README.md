# Spotify Radio for GTA VI (VODKA)

A new radio station for GTA VI running on the [VODKA](https://github.com/skuza-oss/vodka) emulator: it plays
**your PC's Spotify** in the car, with a Brazilian **trunk-bass rattle** ("grave de porta-malas") that shakes in
time with the music's bass, and in **nightclubs** too.

- **A new station.** Spotify is added to the radio wheel; none of the wheel's stations are replaced.
- **Now playing.** The wheel shows the station as **Spotify**, the current song and artist, and the **album cover**
  as the station's icon (the Spotify logo when a song has no cover), updated when the track changes.
- **Play/pause with the radio.** Tuning in or turning the radio on plays Spotify; switching station or turning the
  radio off pauses it (`[station] playpause=0` turns this off).
- **Trunk rattle, only in vehicles.** A recorded rattle of a car's trunk plays on each kick and fades out with it;
  a new kick cuts the one before. On foot it stays off (`vehicleonly=0` plays it everywhere). Kicks are told from bass-line notes by a
  harmonic/percussive split of the spectrum (a kick's low thump comes with its beater's click) and by the song's
  own rhythm grid (the beat's phase and the sixteenth-note places where this song's kicks fall). It measures the
  bass against the song's own bass level, so Spotify's equalizer (bass boost) doesn't make it buzz all the time,
  and it stays quiet on vocals and parts with no bass.
- **Spotify stays quiet on your speakers** while the station is tuned in, and comes back when you switch station or
  leave the car.
- **Spotify in nightclubs.** Nightclubs, strip clubs and club bars play Spotify instead of their own mix, out of the
  place's speakers (distance, walls and echo as the game does them), with no trunk rattle, while Spotify plays: with
  Spotify paused or closed they play their own music. The mod never plays or pauses Spotify for a place. The mod comes with 14 nightclub stations; one the list misses
  still plays the game's music: inside it, press **Ctrl+Shift+C** to add it (**Ctrl+Shift+X** removes one). Or set
  `[places] mode=all` for every place with music (shops, bars) or `mode=off` for the car only.
- **No echo.** While the car's radio plays the Spotify station, nightclubs keep their own music, so driving past one
  doesn't play the same song twice.
- **Leaving the car by a nightclub** doesn't pause Spotify: it goes on in the nightclub.
- **Pauses out of earshot.** When neither the car's radio nor any nightclub can be heard, Spotify pauses after a moment
  (`[places] away`, 2 s; 0 = never) and plays again when a nightclub is heard. Spotify you play on the PC without the
  game's radio is left alone.
- **Closing the game pauses Spotify** if it was playing through the game (the station or a nightclub); `[station] pauseonexit=0`
  turns this off.
- **A parked car's radio** plays on however far you walk, so after `[places] away_car` seconds out of the car (20)
  it counts as out of earshot; Spotify plays again when you get back in.
- **DJ-style crossfade.** A nightclub's music and Spotify cross over (one goes down while the other comes up) over 6
  seconds instead of cutting; `[places] fade` sets the seconds (0 = a cut).

## Requirements

- **GTA VI**, the Xbox Series dump, running on **VODKA** (or another emulator that loads `.dll` mods from a `mods`
  folder next to its exe). Made and tested on VODKA v0.5.5 to v0.7.1 with game version 1.0.2.1. The mod finds what it needs in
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
| `[station]` | `volume` | `1.15` | Loudness of the station in the car (1 = as Spotify plays it). Peaks are rounded off, never clipped. |
| `[station]` | `playpause` | `1` | Play/pause Spotify when the station is tuned in/out or the radio turned on/off. |
| `[station]` | `pauseonexit` | `1` | Pause Spotify when the game closes (or crashes), if it was playing through the game. |
| `[eq]` | `on`, `preamp`, `60` … `15000` | flat | The station's own 6-band equalizer (dB, -12 to 12), applied before the rattle listens. |
| `[rattle]` | `on` | `1` | The trunk rattle on/off. |
| `[rattle]` | `level` | `2.7` | How loud the rattle is. |
| `[rattle]` | `hit` | `0.3` | How strong a bass hit must be to shake the trunk (lower = more sensitive). |
| `[rattle]` | `vehicleonly` | `1` | 1: the rattle only plays in a vehicle. 0: everywhere the station plays. |
| `[rattle]` | `hpss` | `1` | 1: a low rise needs a click, its grid place or a rise out of silence to count as a kick. 0: any bass rise. |
| `[rattle]` | `grid` | `1` | 1: learn each song's rhythm grid; a clickless rise off it is a bass note, not a kick. |
| `[rattle]` | `tempo` | `1` | 1: find each song's tempo (85-180 BPM), which the grid needs. |
| `[rattle]` | `adaptive` | `1` | 1: follow the beats relative to the song's own bass. 0: fixed levels (older behaviour). |
| `[rattle]` | `maxbpm` | `180` | `adaptive=0` only: the fastest tempo it follows, two rattles at least an eighth note apart. |
| `[places]` | `mode` | `clubs` | Spotify in places: `clubs` = the nightclubs in `clubs`, `all` = every place with music (shops, bars), `off` = the car only. |
| `[places]` | `volume` | `1.0` | Loudness of Spotify in places, against the station in the car. |
| `[places]` | `away` | `2` | Seconds after the music goes out of earshot (car radio and nightclubs) before Spotify pauses; 0 = never. |
| `[places]` | `away_car` | `20` | Seconds out of the car before its radio counts as out of earshot; 0 = only when the game stops it. |
| `[places]` | `fade` | `6` | Seconds a nightclub's music and Spotify take to cross over (0 = a cut, up to 20). |
| `[places]` | `clubs` | 14 stations | The nightclubs' stations (hex). Ctrl+Shift+C / Ctrl+Shift+X in game add / remove the one playing there. |

## Known limitations

- The station's icon (logo and album covers) needs game version 1.0.2.1; on other versions the icon stays blank and
  everything else still works.
- Song names use the game's UI font: Latin text is fine, Japanese/Chinese/emoji may not show.
- Places that play one of the wheel's own stations (some street bars, a radio on a counter) keep it: replacing that
  station would also change it in every car.
- The game keeps no names for the places' music, so nightclubs are known by their station (learned in game). Several
  places can share one station.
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
- **Icon:** our station borrows the icon of a station that is not on the wheel; once the wheel loads it, its
  texture slot gets a texture of ours (the logo, or the album cover decoded with WIC), made with the game's own
  texture factory over our pixels. This method comes from
  [c4k3ss/GTA-VI-Spotify-Radio](https://github.com/c4k3ss/GTA-VI-Spotify-Radio) (MIT).
- **Rattle:** `src/rattle.cpp`, a bass follower (lowpass, ~20 ms power, levels against the song's own bass average,
  a gate on the bass's share of the sound) driving a recorded trunk sample. Kicks come from a 1024-point spectrum
  every 256 samples: the 30-150 Hz rise, and an HPSS split (medians over time = harmonic, across bins =
  percussive) over 180 Hz-3 kHz for the click. A tempo tracker (autocorrelation of the onsets) and a beat-phase
  search give a sixteenth-note grid whose places are weighted by how often this song's onsets land there.
- **Vehicle only:** the radio's player emitter pointer is set while the player is in a vehicle; the rattle is off
  while it is null.
- **Places:** the game's places (nightclubs, bars, shops) play hidden stations, ones that are not on the wheel, through
  their own emitters. While such a station is audible it holds one of the radio's 8 submix slots, and the mod writes
  Spotify into that slot's `Radio_S` submix as it does for its own station (one capture block per mixer block, shared;
  the car's copy gets the rattle, the places' copy does not). Stations flagged for loading screens are left alone.

## Building

Visual Studio 2022 or newer (MSVC x64). Run `build.bat`; it makes `out\spotify-radio.dll`, plus:

- `out\preview.exe`: plays the station (Spotify + EQ + rattle) on your speakers outside the game. `R` toggles the
  rattle, Enter quits.
- `out\record.exe out.wav [seconds]`: records Spotify's sound as the station gets it, for tuning the rattle.

## Credits

The trunk sample is an original recording by the author. Capture and rattle code come from the author's OpenZ
project. The icon method (donor texture slot, texture over our own pixels) is adapted from c4k3ss's
[GTA-VI-Spotify-Radio](https://github.com/c4k3ss/GTA-VI-Spotify-Radio), MIT License, Copyright (c) 2026 c4k3ss.
Thanks to the VODKA/larp authors and to the VISE catalog (letilav0/VISE) for documenting the radio.
This project is not affiliated with Rockstar Games, Take-Two or Spotify; you need your own copy of the game.

MIT License.
