// The station's own equalizer, on the music before the trunk rattle hears it: six bands like Spotify's (60 Hz low shelf,
// 150 / 400 / 1k / 2.4k peaks, 15k high shelf) and a preamp, in dB. Settings are swapped in whole, so the mixer
// thread never sees half of a change.
#pragma once
#include <atomic>

struct EqSettings
{
    static const int Bands = 6;
    float gainDb[Bands] = {};       // 60, 150, 400, 1000, 2400, 15000 Hz
    float preampDb = 0.0f;
    bool on = true;
};

class Eq
{
public:
    static constexpr float Freq[EqSettings::Bands] = { 60.0f, 150.0f, 400.0f, 1000.0f, 2400.0f, 15000.0f };
    void Set(const EqSettings& s, float rate);      // any thread
    void Process(float* data, int frames);          // interleaved stereo, the audio thread
private:
    struct Coefs { float b0, b1, b2, a1, a2; };
    struct Plan { Coefs c[EqSettings::Bands]; int active[EqSettings::Bands]; int n; float pre; bool on; };
    Plan plans[2] = {};
    std::atomic<int> cur{0};
    float z[EqSettings::Bands][2][2] = {};          // band, channel, state
};
