#include "rattle.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <algorithm>

static const float kPi = 3.14159265358979f;

// a RIFF WAV: PCM 16/24/32-bit or IEEE float
static bool ReadWav(const wchar_t* path, std::vector<float>& out, int& channels, int& rateOut)
{
    FILE* f = _wfopen(path, L"rb");
    if (!f) return false;
    std::vector<uint8_t> b;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n > 0) { b.resize(n); fread(b.data(), 1, n, f); }
    fclose(f);
    if (b.size() < 12 || memcmp(b.data(), "RIFF", 4) || memcmp(b.data() + 8, "WAVE", 4)) return false;
    int fmt = 0, bits = 0; channels = 0; rateOut = 0;
    const uint8_t* data = nullptr; uint32_t dataLen = 0;
    for (size_t p = 12; p + 8 <= b.size();) {
        uint32_t len; memcpy(&len, b.data() + p + 4, 4);
        const uint8_t* c = b.data() + p + 8;
        if (p + 8 + len > b.size()) len = (uint32_t)(b.size() - p - 8);
        if (!memcmp(b.data() + p, "fmt ", 4) && len >= 16) {
            uint16_t t, ch, bi; uint32_t sr;
            memcpy(&t, c, 2); memcpy(&ch, c + 2, 2); memcpy(&sr, c + 4, 4); memcpy(&bi, c + 14, 2);
            if (t == 0xFFFE && len >= 26) memcpy(&t, c + 24, 2);     // extensible: the sub format
            fmt = t; channels = ch; rateOut = (int)sr; bits = bi;
        }
        else if (!memcmp(b.data() + p, "data", 4)) { data = c; dataLen = len; }
        p += 8 + len + (len & 1);
    }
    if (!data || channels <= 0 || rateOut <= 0) return false;
    int bytes = bits / 8;
    if (bytes <= 0) return false;
    size_t count = dataLen / bytes;
    out.resize(count);
    for (size_t i = 0; i < count; i++) {
        const uint8_t* s = data + i * bytes;
        float v = 0;
        if (fmt == 3 && bits == 32) memcpy(&v, s, 4);
        else if (fmt == 1 && bits == 16) { int16_t x; memcpy(&x, s, 2); v = x / 32768.0f; }
        else if (fmt == 1 && bits == 24) { int32_t x = (s[0] << 8) | (s[1] << 16) | (s[2] << 24); v = (x >> 8) / 8388608.0f; }
        else if (fmt == 1 && bits == 32) { int32_t x; memcpy(&x, s, 4); v = x / 2147483648.0f; }
        else return false;
        out[i] = v;
    }
    return true;
}

bool Rattle::Load(const wchar_t* wavPath, float outRate)
{
    clip.clear();
    std::vector<float> d; int ch = 0, sr = 0;
    if (!ReadWav(wavPath, d, ch, sr) || d.empty()) return false;
    clip = std::move(d); clipChannels = ch; clipRate = sr; clipFrames = (int)(clip.size() / ch);
    // its attack: the first frame at a tenth of its peak, less a millisecond (the recording's lead-in is late on the beat)
    float pk = 0;
    for (float x : clip) pk = std::max(pk, fabsf(x));
    clipStart = 0;
    for (int f = 0; f < clipFrames; f++) {
        float a = 0;
        for (int c = 0; c < ch; c++) a = std::max(a, fabsf(clip[f * ch + c]));
        if (a < pk * 0.1f) continue;
        clipStart = std::max(0, f - sr / 1000);
        break;
    }
    Setup(outRate);
    return true;
}

void Rattle::Setup(float sampleRate)
{
    rate = std::max(8000.0f, sampleRate);
    kLow = 1.0f - expf(-2.0f * kPi * 110.0f / rate);
    kLow3 = 1.0f - expf(-2.0f * kPi * 100.0f / rate);   // three of these: ~50 Hz; a voice at 150 Hz 15 dB down, mids 40+
    kUp = 1.0f - expf(-1.0f / (0.004f * rate));
    kDown = 1.0f - expf(-1.0f / (0.08f * rate));
    kFastDown = 1.0f - expf(-1.0f / (0.03f * rate));     // the beat's own shape
    kSlow = 1.0f - expf(-1.0f / (0.25f * rate));         // the bass line's level around it
    kLive = 1.0f - expf(-1.0f / (0.003f * rate));        // the hit's level eased in (no click, not late)
    fadeStep = 1.0f / (0.015f * rate);                   // an older hit cut in 15 ms
    kHot = expf(-1.0f / (4.0f * rate));                  // the long term bass peak lets go over ~4 s
    kLiveDown = 1.0f - expf(-1.0f / (std::max(0.005f, release) * rate));
    kLiveFast = 1.0f - expf(-1.0f / (0.12f * rate));    // adaptive: the metal fades out with the bass (~120 ms)
    kMean = 1.0f - expf(-1.0f / (2.5f * rate));          // the bass's average over ~2.5 s
    kMeanWarm = 1.0f - expf(-1.0f / (0.25f * rate));
    kShare = 1.0f - expf(-1.0f / (0.3f * rate));
    kPeakB = expf(-1.0f / (20.0f * rate));
    kPow40 = 1.0f - expf(-1.0f / (0.04f * rate));
    kPow = 1.0f - expf(-1.0f / (0.012f * rate));       // bass power over ~12 ms
    kHold = expf(-1.0f / (0.025f * rate));               // a bass cycle held (25 ms)
    step = clipRate / rate;
}

void Rattle::Hit()
{
    checked = false;
    Start((float)clipStart);
    sinceHit = 0.0f;
}

void Rattle::Start(float at)
{
    int v = -1;
    for (int i = 0; i < Voices && v < 0; i++) if (!vOn[i]) v = i;
    if (v < 0) {
        v = 0;
        for (int i = 1; i < Voices; i++) if (vPos[i] > vPos[v]) v = i;
    }
    // the hits still playing fade out at once (one rattle on the beat, not a pile of them)
    for (int i = 0; i < Voices; i++) if (vOn[i]) vFade[i] = true;
    vOn[v] = true; vPos[v] = at; vGain[v] = 1.0f; vFade[v] = false;
}

void Rattle::Loop()
{
    for (int k = 0; k < Voices; k++) {
        if (!vOn[k] || vFade[k] || vPos[k] < clipFrames - step / fadeStep) continue;
        Start(std::min(clipFrames * 0.5f, clipStart + 0.1f * rate * step));
        return;
    }
}

bool Rattle::Playing() const
{
    for (int k = 0; k < Voices; k++) if (vOn[k] && !vFade[k]) return true;
    return false;
}

float Rattle::Voice(int c, int channels) const
{
    float sum = 0;
    for (int k = 0; k < Voices; k++) {
        if (!vOn[k]) continue;
        int p = (int)vPos[k];
        if (p >= clipFrames) continue;
        float x;
        if (clipChannels == 1) x = clip[p];
        else if (channels == 1) x = (clip[p * clipChannels] + clip[p * clipChannels + 1]) * 0.5f;
        else x = clip[p * clipChannels + std::min(c, clipChannels - 1)];
        sum += x * vGain[k];
    }
    return sum;
}

void Rattle::Advance()
{
    for (int k = 0; k < Voices; k++) {
        if (!vOn[k]) continue;
        vPos[k] += step;
        if (vFade[k] && (vGain[k] -= fadeStep) <= 0.0f) vOn[k] = false;
        if (vPos[k] >= clipFrames) vOn[k] = false;
    }
}

// The beat period from the autocorrelation of the bass onsets (85 to 180 BPM, leaning to ~125 so a half or double
// tempo loses), taken once the same period shows twice in a row.
void Rattle::Tempo()
{
    if (onsetCount < OnsetFrames / 2) return;
    const int n = onsetCount;
    float o[OnsetFrames], m = 0;
    for (int i = 0; i < n; i++) { o[i] = onset[(onsetPos - n + i + OnsetFrames) % OnsetFrames]; m += o[i]; }
    m /= n;
    float ac0 = 0;
    for (int i = 0; i < n; i++) { o[i] -= m; ac0 += o[i] * o[i]; }
    if (ac0 <= 1e-6f) return;
    int lo = (int)(6000.0f / 180), hi = (int)(6000.0f / 85);
    float best = 0; int bestL = 0;
    for (int L = lo; L <= hi; L++) {
        float ac = 0;
        for (int i = L; i < n; i++) ac += o[i] * o[i - L];
        float d = log2f(6000.0f / L / 125.0f) / 0.6f;
        float s = ac * expf(-0.5f * d * d);
        if (s > best) { best = s; bestL = L; }
    }
    if (!bestL || best / ac0 < 0.08f) { candidate = 0; return; }
    float period = bestL / 100.0f;
    if (candidate > 0 && fabsf(period - candidate) <= 0.08f * candidate) beat = beat > 0 && fabsf(period - beat) <= 0.08f * beat ? beat * 0.7f + period * 0.3f : period;
    candidate = period;
}

void Rattle::Process(float* data, int frames, int channels)
{
    if (clip.empty() || channels <= 0) return;
    float peak = 0;
    const float dt = 1.0f / rate;
    for (int i = 0; i < frames; i++) {
        float* fr = data + (size_t)i * channels;
        float mono = 0;
        for (int c = 0; c < channels; c++) mono += fr[c];
        mono /= channels;
        if (adaptive) {
            // a steeper lowpass: a one-pole lets the mids through at a sixth of their level, and the normalisation below
            // would lift a vocal or a snare into a "bass" onset
            low1 += (mono - low1) * kLow3; low2 += (low1 - low2) * kLow3; low += (low2 - low) * kLow3;
        } else low += (mono - low) * kLow;
        float a = fabsf(low);
        if (adaptive) {
            // power over ~20 ms, not the instant level: a click, a plosive or a snare's crack leaves a few ms of "low" out
            // of any lowpass, a kick or a bass note stays there for tens of ms
            pow2 += (low * low - pow2) * kPow;
            a = sqrtf(2.0f * pow2);
            // the song's loud bass over the last ~20 s: a hit must reach a good part of it. A voice's or a snare's
            // short low thump is a few times weaker than the kicks, even where it stands out of a quiet part
            peakB = a > peakB ? a : std::max(peakB * kPeakB, peakFloor);
            big = a >= peakShare * peakB;
            rawA = a;
            // the tempo: the bass's power rise over 10 ms frames
            frameSum += low * low;
            if (++frameN >= (int)(rate / 100)) {
                float lg = logf(frameSum / frameN + 1e-7f);
                onset[onsetPos] = std::max(0.0f, lg - prevLog);
                prevLog = lg;
                onsetPos = (onsetPos + 1) % OnsetFrames;
                if (onsetCount < OnsetFrames) onsetCount++;
                frameN = 0; frameSum = 0;
                if (++tempoTick >= 50) { tempoTick = 0; Tempo(); }
            }
            pow40 += (low * low - pow40) * kPow40;
            // a kick holds its low end for tens of ms; a voice's plosive or an effect's thump is gone in ~10 ms. 50 ms
            // after a hit, the bass must still be there, or the hit is cut short
            if (!checked && sinceHit >= 0.05f) {
                checked = true;
                if (sqrtf(2.0f * pow40) < 0.6f * peakShare * peakB) for (int k = 0; k < Voices; k++) if (vOn[k]) vFade[k] = true;
            }
        }
        lowS += (a - lowS) * kShare;
        allS += (fabsf(mono) - allS) * kShare;
        // a bass lifted far over the usual level (an app's equalizer): levels taken against its own long term peak
        if (adaptive) {
            // levels against the bass's own average over the last seconds: an equalizer (Spotify's, an app's) that lifts
            // the whole low end lifts the average with it, so the beats still rise and fall through from..full instead of
            // holding the rattle on all the time
            mean += (a - mean) * (warm < rate ? kMeanWarm : kMean);     // (the first second: a quick start)
            warm += 1.0f;
            a *= meanTarget / std::max(mean, meanFloor);
        } else {
            hot = a > hot ? a : hot * kHot;
            if (hot > hotFrom) a *= hotFrom / hot;
        }
        if (adaptive) {
            // held across a bass cycle (no 2x-frequency ripple from the rectified wave: a held note is one level, not
            // a train of little onsets)
            hold = a > hold ? a : hold * kHold;
            a = hold;
        }
        env += (a - env) * (a > env ? kUp : kDown);
        float g = (env - from) / (full - from);
        sinceHit += dt;
        fast += (a - fast) * (a > fast ? kUp : kFastDown);
        slow += (a - slow) * kSlow;
        float gc = std::clamp(g, 0.0f, 1.0f);
        peak = std::max(peak, gc);
        // adaptive: a new hit must rise well out of the lowest bass since the last one (a kick over a bass line does; a
        // long 808 that wobbles or glides does not: one note, one rattle)
        minSince = std::min(minSince, rawA);
        if ((gc < rearmAt || fast < slow * rearmRatio) && (!adaptive || rawA >= 2.5f * minSince)) armed = true;
        float gap = (adaptive && tempo && beat > 0) ? std::max(minGap, 0.45f * beat) : minGap;
        if (armed && big && gc >= hitAt && fast > slow * onsetRatio && sinceHit >= gap) { armed = false; hitRaw = rawA; minSince = rawA; Hit(); hits++; }
        else if (!adaptive && gc >= hitAt && sinceHit >= minGap && !Playing()) { Hit(); hits++; }     // a slow swell: it starts
        else if (live > (adaptive ? 0.1f : 0.01f)) Loop();                   // a long bass note: the buzz goes on
        if (adaptive && sinceHit > 0.03f && live < 0.08f && gf_prev <= 0.06f)                     // the bass is gone: the metal stops
            for (int k = 0; k < Voices; k++) if (vOn[k]) vFade[k] = true;     // (no ringing tail, no quiet loops)
        float gf = std::clamp((fast - from) / (full - from), 0.0f, 1.0f);
        if (adaptive) {
            // the metal shakes hardest on what is NEW in the bass (the kick over the line), and only a little under a
            // held note: the rattle beats with the music instead of buzzing on under a bass-heavy mix
            float tr = std::clamp((fast - slow) / (full * transientScale), 0.0f, 1.0f);
            gf = std::max(tr, gf * sustainShare);
        }
        live += (gf - live) * (gf > live ? kLive : adaptive ? std::max(kLiveDown, kLiveFast) : kLiveDown);
        gf_prev = gf;
        if (gf <= 0.0f && live < 0.01f) for (int k = 0; k < Voices; k++) vOn[k] = false;
        float quiet = 1.0f;
        if (adaptive) {
            float share = lowS / std::max(allS, 1e-6f);
            quiet = std::min(1.0f, mean / quietBelow) * std::clamp((share - shareFrom) / (shareFull - shareFrom), 0.0f, 1.0f);
        }
        for (int c = 0; c < channels; c++) {
            float rs = Voice(c, channels) * live * quiet * recordedLevel;
            rs /= 1.0f + 0.35f * fabsf(rs);        // soft saturation, never past 1
            fr[c] += rs;
        }
        Advance();
    }
    shake = peak;
}
