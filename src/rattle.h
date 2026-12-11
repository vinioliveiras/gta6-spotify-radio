// The trunk rattle: a recorded loose-metal hit played on each onset of the music's bass, as loud as the bass is now,
// cut with it, looped on its buzz while a long bass note holds. Ported from the BassRattle of the OpenZ project (recorded path).
#pragma once
#include <vector>

class Rattle
{
public:
    // the recording (16-bit or float PCM WAV); false: missing, nothing is added
    bool Load(const wchar_t* wavPath, float outRate);
    void Setup(float sampleRate);
    // mixes the rattle into interleaved float samples
    void Process(float* data, int frames, int channels);
    bool Loaded() const { return !clip.empty(); }
    float Shake() const { return shake; }

    // tuning (OpenZ defaults)
    float recordedLevel = 1.6f;     // against the bass that drives it
    float release = 0.05f;          // s the hit fades out in once the bass under it stops
    float from = 0.035f, full = 0.16f;
    float hitAt = 0.3f, rearmAt = 0.15f;
    float onsetRatio = 1.35f, rearmRatio = 1.1f;
    float hotFrom = 0.3f;
    float minGap = 0.12f;
    bool tempo = true;               // follows the song's tempo: two rattles at least ~an eighth note apart
    bool adaptive = true;            // levels against the bass's own recent average (robust to equalizers)
    float meanTarget = 0.06f, meanFloor = 0.025f, quietBelow = 0.015f;
    // the bass's share of the whole sound over the last ~0.3 s: under shareFrom there is no bass to shake (a break, vocals,
    // a quiet hum lifted by the normalisation), full rattle from shareFull
    float shareFrom = 0.12f, shareFull = 0.25f;
    float peakShare = 0.35f, peakFloor = 0.03f;   // a hit reaches this share of the song's loud bass (raw level)
    float transientScale = 0.5f, sustainShare = 0.8f;
    int hits = 0;                    // (tests)
    float Live() const { return live; }
    float Bpm() const { return beat > 0 ? 60.0f / beat : 0; }

private:
    static const int Voices = 4;
    std::vector<float> clip;
    int clipChannels = 1, clipFrames = 0, clipStart = 0, clipRate = 44100;
    float step = 1.0f;

    float rate = 48000.0f;
    float peakB = 0.12f, kPeakB = 0;   /* starts at a typical loud bass, so a song that opens with a voice does not rattle */ 
    float rawA = 0, hitRaw = 0, minSince = 0, pow40 = 0, kPow40 = 0; bool checked = true; bool big = true; float gf_prev = 0, kLiveFast = 0, low = 0, low1 = 0, low2 = 0, kLow3 = 0, pow2 = 0, kPow = 0, env = 0, fast = 0, slow = 0, live = 0, hot = 0, mean = 0;
    float kLow = 0, kUp = 0, kDown = 0, kFastDown = 0, kSlow = 0, kLive = 0, kLiveDown = 0, kHot = 0, kMean = 0, kMeanWarm = 0, kHold = 0, hold = 0, kShare = 0, lowS = 0, allS = 0, fadeStep = 0, warm = 0;
    bool armed = true;
    float sinceHit = 10.0f, shake = 0.0f;
    bool vOn[Voices] = {};
    float vPos[Voices] = {}, vGain[Voices] = {};
    bool vFade[Voices] = {};

    // tempo: the bass's onsets 100 times a second over the last 6 s, their autocorrelation gives the beat
    static const int OnsetFrames = 600;
    float onset[OnsetFrames] = {};
    int onsetPos = 0, onsetCount = 0, frameN = 0, tempoTick = 0;
    float frameSum = 0, prevLog = 0, beat = 0, candidate = 0;
    void Tempo();

    void Hit();
    void Start(float at);
    void Loop();
    bool Playing() const;
    float Voice(int c, int channels) const;
    void Advance();
};
