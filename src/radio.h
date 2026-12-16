// The Spotify station's sound: the user's own Spotify desktop app captured by per-process loopback (its own speakers
// ducked while the station is wanted), with the trunk rattle mixed in on its bass. 48 kHz stereo float.
#pragma once

namespace radio
{
    // starts the capture (Spotify.exe, looked for every second) and loads the rattle beside the module
    bool Start(const wchar_t* folder);
    void Stop();
    // whether the station is being listened to: ducks Spotify's own output while on, gives it back when off
    void SetListening(bool on);
    bool PauseOnExit();        // [station] pauseonexit: pause Spotify when the game closes, if it played through the game
    bool PlayPause();          // [station] playpause: Spotify plays when the station is tuned in, pauses when it is left
    // frames of 48 kHz stereo float into out: Spotify + rattle; silence where the capture had nothing
    void Render(float* out, int frames);
    // status for the log: bit0 app running, bit1 capture live, bit2 sound in the last second
    int Status();
    void SetRattle(bool on);
    void LogRattle();
    bool VehicleOnly();
    // the mixer's block: NextBlock reads the capture once; Block(true) is the car's sound (rattle), Block(false) the
    // sound for places (nightclubs, bars: no rattle, [places] volume); both stereo interleaved, valid until the next block
    void NextBlock(int frames);
    const float* Block(bool car);
    bool ClubsOn();            // [places] mode is not off
    float PlacesAwayCar();     // [places] away_car: seconds out of the car before its radio counts as out of earshot
    float PlacesAway();        // [places] away: seconds out of earshot before Spotify pauses (0 = never)
    float PlacesFade();        // [places] fade: seconds the music takes to cross over (0 = a cut)
    int PlacesGen();           // changes when the places settings change
    // whether a place's station (`place`: one of the hidden stations places play) gets Spotify: mode all = every
    // one, mode clubs = the listed nightclub stations
    bool ClubStation(uint32_t hash, bool place);
    // adds (or removes) stations to [places] clubs= and writes the ini; returns how many changed
    int LearnClubs(const uint32_t* hashes, int n, bool add, bool* had);   // had[i]: was listed before
}
