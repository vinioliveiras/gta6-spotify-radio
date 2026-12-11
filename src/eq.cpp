#include "eq.h"
#include <cmath>

static const float kPi = 3.14159265358979f;

void Eq::Set(const EqSettings& s, float rate)
{
    int next = 1 - cur.load();
    Plan& p = plans[next];
    p.n = 0;
    p.on = s.on;
    p.pre = powf(10.0f, s.preampDb / 20.0f);
    for (int i = 0; i < EqSettings::Bands; i++) {
        float g = s.gainDb[i];
        if (fabsf(g) < 0.05f) continue;
        float A = powf(10.0f, g / 40.0f);
        // shelves turn over above / below their band so the named frequency gets the whole gain
        float hz = i == 0 ? 105.0f : i == EqSettings::Bands - 1 ? 9000.0f : Freq[i];
        float w = 2.0f * kPi * hz / rate;
        float cw = cosf(w), sw = sinf(w);
        float b0, b1, b2, a0, a1, a2;
        if (i == 0 || i == EqSettings::Bands - 1) {
            // shelves (RBJ cookbook, slope 1)
            float alpha = sw / 2.0f * sqrtf(2.0f);
            float sa = 2.0f * sqrtf(A) * alpha;
            if (i == 0) {
                b0 = A * ((A + 1) - (A - 1) * cw + sa); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sa);
                a0 = (A + 1) + (A - 1) * cw + sa; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - sa;
            } else {
                b0 = A * ((A + 1) + (A - 1) * cw + sa); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sa);
                a0 = (A + 1) - (A - 1) * cw + sa; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - sa;
            }
        } else {
            // peaks, about an octave wide
            float alpha = sw / (2.0f * 1.0f);
            b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
            a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
        }
        Coefs& c = p.c[p.n];
        c = { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
        p.active[p.n++] = i;
    }
    cur.store(next);
}

void Eq::Process(float* data, int frames)
{
    const Plan& p = plans[cur.load()];
    if (!p.on) return;
    for (int f = 0; f < frames; f++) {
        for (int ch = 0; ch < 2; ch++) {
            float x = data[f * 2 + ch] * p.pre;
            for (int k = 0; k < p.n; k++) {
                const Coefs& c = p.c[k];
                float* s = z[p.active[k]][ch];
                // transposed direct form II
                float y = c.b0 * x + s[0];
                s[0] = c.b1 * x - c.a1 * y + s[1];
                s[1] = c.b2 * x - c.a2 * y;
                x = y;
            }
            data[f * 2 + ch] = x;
        }
    }
}
