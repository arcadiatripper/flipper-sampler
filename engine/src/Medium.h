// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace flipper
{
// The file worker and the rack use the same pair of heads. No delay or buffers.
// One shared surface drives both channels. The input and the surface pass through
// the same bandwidth limit so a scratch cannot float above the record's top end.
class Medium
{
    struct Head
    {
        float bass {}, top {}, edge {}, dust {}, air {};
    } head[2];
    uint32_t state = 1;
    float dt {}, bassK {}, highK {}, dullK {}, edgeK {}, airK {}, bodyK {}, dcK {}, dropK {}, recover {};
    float body {}, dc {}, speck {}, drift {}, gap {}, depth {}, side {};
    double revolution {};
    float random()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state >> 8) * (1.0f / 16777216.0f);
    }
    float bipolar() { return 2 * random() - 1; }
    static float follow (float& y, float x, float k) { return y += k * (x - y); }

public:
    void seed (uint32_t s) { state = s | 1u; }

    void prepare (double sr, uint32_t s = 0x883fc519u)
    {
        *this = Medium {};
        seed (s);
        dt = (float) (1.0 / sr);
        auto pole = [sr] (double hz) { return (float) -std::expm1 (-6.28318530718 * hz / sr); };
        bassK = pole (155);
        highK = pole (7900);
        dullK = pole (2300);
        edgeK = pole (10200);
        airK = pole (950);
        bodyK = pole (360);
        dcK = pole (46);
        dropK = pole (38);
        recover = 1 - pole (3.8);
        drift = (float) std::sqrt (sr / 48000.0);
    }

    void run (float& l, float& r, bool tape, float amount, float reference)
    {
        const float a = amount, wear = a * a;
        float floor = 0, tick = 0;
        if (tape)
        {
            // Rounded losses, strongest in the treble, with unequal contact at the two edges.
            if (random() < dt * (0.5f + 3 * wear))
                depth = 0.25f + 0.7f * random(), side = 0.4f * bipolar();
            depth *= recover;
            follow (gap, depth, dropK);
        }
        else
        {
            // A quiet, continuous groove. Tilt the probability of small marks once per turn.
            revolution += dt / 1.8;
            if (revolution >= 1) revolution -= 1;
            const float patch = (float) (4 * revolution * (1 - revolution));
            const float n = bipolar() * drift;
            const float grain = follow (body, n, bodyK);
            floor = (grain - follow (dc, grain, dcK)) * 0.080f + 0.009f * n;
            if (random() < dt * (32 + 175 * wear) * (0.48f + patch))
            {
                const float size = random();
                speck = bipolar() * (0.035f + 0.32f * size * size * size);
                if (random() < 0.045f) speck *= 1.9f;
                side = 0.45f * bipolar();
            }
            tick = speck * (1 + 0.7f * bipolar());
            speck *= 1 - bodyK;
        }
        const float drive = a * (tape ? 2.8f : 1.75f);
        const float surface = reference * wear * (0.45f + 0.55f * a);
        const float mid = 0.5f * (l + r);
        for (int c = 0; c < 2; ++c)
        {
            auto& h = head[c];
            float& x = c ? r : l;
            const float pan = c ? 1 - side : 1 + side;
            const float loss = tape ? gap * pan * wear : 0;
            const float bass = follow (h.bass, x, bassK);
            const float v = x + a * ((tape ? 0.14f : 0.075f) * bass + (tape ? 0.12f : 0.07f) * (mid - x));
            const float sat = v * (1 + wear * (tape ? 0.09f : 0.04f)) / std::sqrt (1 + drive * drive * v * v);
            const float white = bipolar() * drift;
            const float hiss = white - follow (h.air, white, airK);
            const float dust = follow (h.dust, tick * pan, dullK);
            const float bed = tape ? 0.042f * hiss : floor + 0.008f * white + 2.0f * (tick * pan - dust);
            const float signal = sat * (1 - 0.23f * loss) + surface * bed;
            const float soften = std::min (1.0f, wear * (tape ? 0.68f : 0.35f) + loss);
            const float high = follow (h.top, signal, highK + (dullK - highK) * soften);
            const float edge = follow (h.edge, high, edgeK);
            x = signal + a * (edge - signal);
        }
    }
};
}
