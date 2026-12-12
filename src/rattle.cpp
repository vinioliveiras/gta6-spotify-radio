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
    slowStep = 1.0f / (0.2f * rate);                     // a kick's metal fades out over 200 ms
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
    // the spectrum's frames: the low band (30..150 Hz) and the band of a beater's click (180 Hz..3 kHz; the hats and
    // cymbals above it come on every off-beat and would vouch for any bass note)
    fps = rate / Hop;
    float bh = rate / Fft;
    loA = std::max(1, (int)lroundf(30.0f / bh)); loB = std::max(loA, (int)lroundf(150.0f / bh));
    hiA = std::max(loB + 1, (int)lroundf(180.0f / bh)); bins = std::min(Fft / 2, (int)lroundf(3000.0f / bh)) + 1;
    ring.assign(Fft, 0.0f); win.resize(Fft); magHist.assign((size_t)Past * bins, 0.0f);
    re.resize(Fft); im.resize(Fft); mag.assign(bins, 0.0f); harm.assign(bins, 0.0f); perc.assign(bins, 0.0f);
    for (int i = 0; i < Fft; i++) win[i] = 0.5f - 0.5f * cosf(2.0f * kPi * i / Fft);
    ringPos = hopN = histPos = 0;
    onsetPos = onsetCount = tempoTick = 0;
    beat = candidate = 0; gridOk = false;
}

// the magnitudes of the last Fft samples, windowed (bins 0..bins-1)
void Rattle::Spectrum()
{
    for (int i = 0; i < Fft; i++) { re[i] = ring[(ringPos + i) % Fft] * win[i]; im[i] = 0.0f; }
    for (int i = 1, j = 0; i < Fft; i++) {
        int bit = Fft >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (int len = 2; len <= Fft; len <<= 1) {
        float a = -2.0f * kPi / len, wr = cosf(a), wi = sinf(a);
        for (int i = 0; i < Fft; i += len) {
            float cr = 1.0f, ci = 0.0f;
            for (int k = 0; k < len / 2; k++) {
                int u = i + k, v = u + len / 2;
                float tr = re[v] * cr - im[v] * ci, ti = re[v] * ci + im[v] * cr;
                re[v] = re[u] - tr; im[v] = im[u] - ti; re[u] += tr; im[u] += ti;
                float nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
            }
        }
    }
    for (int b = 0; b < bins; b++) mag[b] = sqrtf(re[b] * re[b] + im[b] * im[b]);
}

static float Median(float* v, int n)
{
    std::nth_element(v, v + n / 2, v + n);
    return v[n / 2];
}

// one frame: the low band's rise, the percussive burst over the click band, a kick where both come together
void Rattle::Frame()
{
    Spectrum();
    std::copy(mag.begin(), mag.end(), magHist.begin() + (size_t)histPos * bins);
    histPos = (histPos + 1) % Past;
    float t[2 * Band + 1];
    float eLo = 0, eHi = 0;
    for (int b = loA; b <= loB; b++) eLo += mag[b] * mag[b];
    for (int b = hiA; b < bins; b++) {
        // HPSS: what holds over time (the median of the last frames) is harmonic, what spreads over frequency (the
        // median across neighbouring bins) is percussive; the soft mask keeps the percussive share
        float h[Past];
        for (int k = 0; k < Past; k++) h[k] = magHist[(size_t)k * bins + b];
        float H = Median(h, Past);
        int n = 0;
        for (int c = std::max(0, b - Band); c <= std::min(bins - 1, b + Band); c++) t[n++] = mag[c];
        float P = Median(t, n);
        float m = P * P / (P * P + H * H + 1e-12f);
        eHi += m * mag[b] * mag[b];
    }
    float lgLo = logf(eLo + 1e-9f), lgHi = logf(eHi + 1e-9f);
    // the low rise against the lowest of the last ~32 ms: the 21 ms window spreads a kick's attack over several frames,
    // and a kick over a bass floor rises less per frame than one out of silence
    float floorLo = loLog[0];
    for (int k = 1; k < 6; k++) floorLo = std::min(floorLo, loLog[k]);
    float dLo = lgLo - floorLo, dHi = lgHi - hiLog[2];
    for (int k = 6; k > 0; k--) loLog[k] = loLog[k - 1];
    loLog[0] = lgLo;
    for (int k = 2; k > 0; k--) hiLog[k] = hiLog[k - 1];
    hiLog[0] = lgHi;
    // the lowest low band 20..60 ms ago: a note that starts out of silence (an 808 that is the kick) against a line
    for (int k = 11; k > 0; k--) loMinHist[k] = loMinHist[k - 1];
    loMinHist[0] = lgLo;
    float before = loMinHist[4];
    for (int k = 5; k < 12; k++) before = std::min(before, loMinHist[k]);

    // thresholds over the song's last ~2 s
    float kA = 1.0f / (2.0f * fps);
    float pLo = std::max(0.0f, dLo), pHi = std::max(0.0f, dHi);
    loMean += (pLo - loMean) * kA; loSq += (pLo * pLo - loSq) * kA;
    hiMean += (pHi - hiMean) * kA; hiSq += (pHi * pHi - hiSq) * kA;
    // (capped: the huge rises of kicks out of silence must not lift it over the kicks that land on a bass floor)
    float thrLo = std::clamp(loMean + 1.5f * sqrtf(std::max(0.0f, loSq - loMean * loMean)), 0.5f, 0.9f);
    float thrHi = std::max(0.5f, hiMean + 2.5f * sqrtf(std::max(0.0f, hiSq - hiMean * hiMean)));

#ifdef RATTLE_TRACE
    if (dLo > 0.3f) printf("rise %.3f dLo %.2f thr %.2f loAgo %d\n", frameIdx / fps, dLo, thrLo, loAgo);
#endif
    if (dHi > thrHi) { if (hiAgo > 3) hiPeak = 0; hiAgo = 0; hiPeak = std::max(hiPeak, dHi); } else hiAgo++;
    static const int Wait = 3;            // frames a low rise waits for its click (~16 ms)
    // (a much stronger rise inside the refractory time is the real kick after a small lead-in: it starts over)
    if (dLo > thrLo && (loAgo > Wait + 19 || (loAgo > Wait && dLo > 2.0f * std::max(loPeak, thrLo)))) { loAgo = 0; loPeak = dLo; loBefore = before; loMin = lgLo - before; minLoAgo = 1; }
    else { loAgo++; if (loAgo <= Wait) { loPeak = std::max(loPeak, dLo); loMin = std::max(loMin, lgLo - loBefore); } }
    // a low rise is a kick when any of these vouches for it: a click with it, its place on this song's grid, a rise
    // out of near silence, or (no grid yet) nothing against it. Only a rise with no click, off the grid, over a
    // bass that is already sounding is a bass line's note
    if (minLoAgo && loAgo <= Wait) {
        bool click = hiAgo <= Wait;
        bool ready = grid && tempo && gridOk && frameIdx - gridSince >= (long long)(3.0f * fps) && gridTrust > 0.6f;
        bool placed = ready && OnGrid((double)(frameIdx - loAgo), loPeak / thrLo, thrLo);
        bool clean = loMin > 2.8f;
#ifdef RATTLE_TRACE
        printf("lo %.3f ago %d peak %.2f thr %.2f click %d placed %d clean %d (%.2f) ready %d\n", frameIdx / fps, loAgo, loPeak, thrLo, click, placed, clean, loMin, ready);
#endif
        // the grid's trust: how many sure kicks (a click or a rise out of silence) land on it. A wrong tempo (a half, a
        // dotted beat) puts them off it, and then it refuses nothing
        if ((click || clean) && gridOk && loAgo == 0) {
            double q = ((double)(frameIdx - loAgo) - gridOrigin) / (gridL / 4.0);
            float off = (float)(fabs(q - floor(q + 0.5)) * gridL / 4.0);
            gridTrust += ((off <= std::max(0.025f * fps, 0.3f * gridL / 4.0f) ? 1.0f : 0.0f) - gridTrust) * 0.1f;
        }
        if (click || placed || (loAgo == Wait && (clean || !ready))) { minLoAgo = 0; kicks++; kickLatch = 0.08f; }
        else if (loAgo == Wait) { minLoAgo = 0; offGrid++; }
    }

    // the tempo's onset signal: low rises, counted fully where a click comes with them
    float clickShare = std::clamp((hiAgo <= Wait ? hiPeak : 0.0f) / thrHi, 0.0f, 1.0f);
    float v = pLo * (0.25f + 0.75f * clickShare);
    Onset(v);
    // the bar's sixteenth places: where this song's onsets fall
    if (gridOk) {
        float dec = expf(-1.0f / (8.0f * fps));
        for (float& h : slotH) h *= dec;
        double q = (frameIdx - gridOrigin) / (gridL / 4.0);
        double n = floor(q + 0.5);
        float w = (float)std::max(0.0, 1.0 - fabs(q - n) * 2.0);
        int slot = (int)(((long long)n % 16 + 16) % 16);
        slotH[slot] += v * w;
    }
    frameIdx++;
}

// an onset at frame `at` against the grid: near a sixteenth this song's kicks use, or strong enough to stand alone
bool Rattle::OnGrid(double at, float strength, float)
{
    double q = (at - gridOrigin) / (gridL / 4.0);
    double n = floor(q + 0.5);
    float off = (float)(fabs(q - n) * gridL / 4.0);            // frames off the nearest sixteenth
    float tol = std::max(0.025f * fps, 0.3f * gridL / 4.0f);
    float hmax = 0;
    for (float h : slotH) hmax = std::max(hmax, h);
    int slot = (int)(((long long)n % 16 + 16) % 16);
#ifdef RATTLE_TRACE
    printf("t %.2f str %.2f off %.2f/%.2f slot %d rel %.2f\n", at / fps, strength, off, tol, slot, hmax > 0 ? slotH[slot] / hmax : -1.0f);
#endif
    if (off > tol) return strength >= 2.5f;
    if (hmax <= 0) return true;
    return slotH[slot] >= 0.2f * hmax || strength >= 1.8f;
}

void Rattle::Onset(float v)
{
    onset[onsetPos] = v;
    onsetPos = (onsetPos + 1) % OnsetFrames;
    if (onsetCount < OnsetFrames) onsetCount++;
    if (++tempoTick >= (int)(fps / 2)) { tempoTick = 0; Tempo(); }
}

// the beat's phase: the offset whose beats line up with the most onset over the last seconds
void Rattle::Phase()
{
    if (beat <= 0) { gridOk = false; return; }
    const int n = std::min(onsetCount, (int)(6.0f * fps));
    float L = beat * fps;
    float o[OnsetFrames];
    for (int i = 0; i < n; i++) o[i] = onset[(onsetPos - n + i + OnsetFrames) % OnsetFrames];
    int steps = (int)ceilf(L);
    float best = -1, sum = 0; int bestP = 0;
    for (int p = 0; p < steps; p++) {
        float sc = 0;
        for (float x = n - 1 - (float)p; x >= 1; x -= L) {
            int i = (int)lroundf(x);
            float a = i + 1 < n ? o[i + 1] : 0.0f, b = i + 2 < n ? o[i + 2] : 0.0f;
            sc += o[i] + 0.6f * (o[i - 1] + a) + 0.25f * ((i >= 2 ? o[i - 2] : 0.0f) + b);
        }
        sum += sc;
        if (sc > best) { best = sc; bestP = p; }
    }
    if (sum <= 0 || best < 1.3f * sum / steps) { gridOk = false; return; }
    double last = (double)frameIdx - 1;                 // the newest onset's frame
    double origin = last - bestP;
    bool same = gridOk && fabsf(L - gridL) <= 0.08f * gridL;
    if (same) origin += L * floor((gridOrigin - origin) / L + 0.5);   // the same bar's places: the nearest beat to the old one
    else { for (float& h : slotH) h = 0; gridSince = frameIdx; gridTrust = 0; }
    gridOrigin = origin; gridL = L; gridOk = true;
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
    for (int i = 0; i < Voices; i++) if (vOn[i]) { vFade[i] = true; vStep[i] = fadeStep; }
    vOn[v] = true; vPos[v] = at; vGain[v] = 1.0f; vFade[v] = false; vStep[v] = fadeStep;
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
        if (vFade[k] && (vGain[k] -= vStep[k]) <= 0.0f) vOn[k] = false;
        if (vPos[k] >= clipFrames) vOn[k] = false;
    }
}

// The beat period from the autocorrelation of the bass onsets (85 to 180 BPM, leaning to ~125 so a half or double
// tempo loses), taken once the same period shows twice in a row.
void Rattle::Tempo()
{
    if (onsetCount < (int)(3.0f * fps)) return;
    const int n = std::min(onsetCount, (int)(6.0f * fps));
    float o[OnsetFrames], m = 0;
    for (int i = 0; i < n; i++) { o[i] = onset[(onsetPos - n + i + OnsetFrames) % OnsetFrames]; m += o[i]; }
    m /= n;
    float ac0 = 0;
    for (int i = 0; i < n; i++) { o[i] -= m; ac0 += o[i] * o[i]; }
    if (ac0 <= 1e-6f) return;
    const float perMin = 60.0f * fps;
    int lo = (int)(perMin / 180), hi = (int)(perMin / 85);
    float best = 0; int bestL = 0;
    for (int L = lo; L <= hi; L++) {
        float ac = 0;
        for (int i = L; i < n; i++) ac += o[i] * o[i - L];
        float d = log2f(perMin / L / 125.0f) / 0.6f;
        float s = ac * expf(-0.5f * d * d);
        if (s > best) { best = s; bestL = L; }
    }
    if (!bestL || best / ac0 < 0.08f) { candidate = 0; Phase(); return; }
    float period = bestL / fps;
    if (candidate > 0 && fabsf(period - candidate) <= 0.08f * candidate) beat = beat > 0 && fabsf(period - beat) <= 0.08f * beat ? beat * 0.7f + period * 0.3f : period;
    candidate = period;
    if (percussive && grid) Phase();
}

void Rattle::Process(float* data, int frames, int channels)
{
    if (clip.empty() || channels <= 0) return;
    fps = (adaptive && percussive) ? rate / Hop : 100.0f;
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
            if (percussive) {
                ring[ringPos] = mono; ringPos = (ringPos + 1) % Fft;
                if (++hopN >= Hop) { hopN = 0; Frame(); }
                kickLatch -= dt;
            }
            // the tempo: the bass's power rise over 10 ms frames
            else if ((frameSum += low * low), ++frameN >= (int)(rate / 100)) {
                float lg = logf(frameSum / frameN + 1e-7f);
                float v = std::max(0.0f, lg - prevLog);
                prevLog = lg;
                frameN = 0; frameSum = 0;
                Onset(v);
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
        // adaptive: no spacing rule between rattles, only 100 ms so one kick does not fire twice
        float gap = adaptive ? 0.1f : minGap;
        bool onsetNow = (adaptive && percussive) ? kickLatch > 0 : fast > slow * onsetRatio;
        // with the spectrum's kicks (one event per kick), the old re-arm rule is not needed: under a bass that never
        // drops between kicks (an 808 line) it skipped every other kick
        bool ready = (adaptive && percussive) ? true : armed;
#ifdef RATTLE_TRACE
        if (kickLatch > 0 && kickLatch <= dt * 1.5f) { if (!big) blkBig++; else if (gc < hitAt) blkLevel++; else if (sinceHit < gap) blkGap++; }
#endif
        if (ready && big && gc >= hitAt && onsetNow && sinceHit >= gap) { armed = false; kickLatch = 0; hitRaw = rawA; minSince = rawA; Hit(); hits++; }
        else if (!adaptive && gc >= hitAt && sinceHit >= minGap && !Playing()) { Hit(); hits++; }     // a slow swell: it starts
        else if (!adaptive && live > 0.01f) Loop();     // (old detector) a long bass note: the buzz goes on; adaptive: one rattle per kick, no tail
        // adaptive: the metal follows the kick and then fades out smoothly: once its low end has dropped to a third of
        // its peak (or 0.5 s after the hit), the hit fades over ~200 ms instead of ringing through the recording's tail
        if (adaptive && Playing()) hitRaw = std::max(hitRaw, rawA);      // the kick's peak
        if (adaptive && sinceHit > 0.06f && (rawA < 0.35f * hitRaw || sinceHit > 0.5f))
            for (int k = 0; k < Voices; k++) if (vOn[k] && !vFade[k]) { vFade[k] = true; vStep[k] = slowStep; }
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
