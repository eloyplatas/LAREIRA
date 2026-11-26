// Lareira - modo "cinta" (varispeed): lectores propios que recorren el loop a
// la velocidad de la nota (el tono y la duracion cambian juntos, como una cinta).
// Varios lectores = acordes en modo cinta, casi sin CPU.
#pragma once

#include <vector>
#include "FastMath.h"
#include <cmath>
#include "LoopUnit.h"

namespace lareira {

class TapeVoice {
public:
    void prepare(int maxBlock)
    {
        tmpL.assign((size_t) (maxBlock * 8 + 64), 0.0f);
        tmpR.assign((size_t) (maxBlock * 8 + 64), 0.0f);
    }
    bool active = false;
    float semis = 0.0f;        // transposicion actual (con glide)
    float target = 0.0f;       // objetivo
    float gain = 0.0f, gainTarget = 0.0f;
    double pos = 0.0;          // posicion en el loop (muestras)
    unsigned long len = 0;

    // suma la salida de este lector en L,R
    void render(const LoopUnit& unit, float* L, float* R, int n, int dir, float glidePerSample,
                float bend, float stateGain, float gainStep)
    {
        if (!active || len == 0) return;
        const long N = (long) len;
        for (int j = 0; j < n; ) {
            // trozos de hasta 64 muestras con velocidad casi constante
            const int cnt = std::min(64, n - j);
            if (semis < target) semis = std::min(target, semis + glidePerSample * cnt);
            else if (semis > target) semis = std::max(target, semis - glidePerSample * cnt);
            const double rate = dir * std::pow(2.0, (semis + bend) / 12.0);
            const double a = std::min(pos, pos + rate * cnt), b = std::max(pos, pos + rate * cnt);
            long lo = (long) std::floor(a) - 2;
            const long need = (long) std::ceil(b) + 3 - lo;
            long start = lo % N; if (start < 0) start += N;
            unit.readRange(tmpL.data(), tmpR.data(), std::min<long>(need, (long) tmpL.size()), start, 1);
            for (int k = 0; k < cnt; ++k) {
                const double x = pos - (double) lo;
                const long i = (long) std::floor(x);
                const float f = (float) (x - (double) i);
                const float l = herm(tmpL, i, f), r = herm(tmpR, i, f);
                if (gain < gainTarget * stateGain) gain = std::min(gainTarget * stateGain, gain + gainStep);
                else if (gain > gainTarget * stateGain) gain = std::max(gainTarget * stateGain, gain - gainStep);
                const float g = eqIn(gain);
                L[j + k] += l * g; R[j + k] += r * g;
                pos += rate;
            }
            pos = std::fmod(pos, (double) N); if (pos < 0) pos += (double) N;
            j += cnt;
        }
        if (gain <= 0.0f && gainTarget <= 0.0f) active = false;
    }

private:
    static float herm(const std::vector<float>& v, long i, float t)
    {
        const long n = (long) v.size();
        auto at = [&](long k) { return v[(size_t) std::max(0L, std::min(n - 1, k))]; };
        const float y0 = at(i - 1), y1 = at(i), y2 = at(i + 1), y3 = at(i + 2);
        const float c0 = y1, c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + c0;
    }
    std::vector<float> tmpL, tmpR;
};

// ---------------- armonizador por escala ----------------
struct Harmony {
    // escalas como mascaras de 12 bits (bit 0 = tonica)
    static int scaleMask(int s)
    {
        static const int m[] = {
            0b101010110101,  // mayor
            0b010110101101,  // menor natural
            0b100110101101,  // menor armonica
            0b011010101101,  // dorico
            0b011010110101,  // mixolidio
            0b001010010101,  // pentatonica mayor
            0b010010101001,  // pentatonica menor
        };
        return m[std::max(0, std::min(6, s))];
    }
    static bool inScale(int note, int key, int s) { return (scaleMask(s) >> (((note - key) % 12 + 12) % 12)) & 1; }
    // grados de la escala a partir de 'note' (ajustada a la escala hacia abajo)
    static int build(int note, int key, int s, int mode, int* out)
    {
        int root = note;
        for (int k = 0; k < 12 && !inScale(root, key, s); ++k) --root;
        auto up = [&](int from, int steps) {
            int x = from;
            for (int c = 0; c < steps; ) { ++x; if (inScale(x, key, s)) ++c; }
            return x;
        };
        int n = 0;
        out[n++] = root;
        switch (mode) {
            case 1: out[n++] = up(root, 2); break;                                   // terceras
            case 2: out[n++] = up(root, 4); break;                                   // quintas
            case 3: out[n++] = up(root, 2); out[n++] = up(root, 4); break;           // triada
            case 4: out[n++] = up(root, 2); out[n++] = up(root, 4); out[n++] = up(root, 6); break; // septima
            default: break;
        }
        return n;
    }
};

} // namespace lareira
