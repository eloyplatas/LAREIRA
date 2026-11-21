#include "LoopFX.h"
#include <cmath>
#include <algorithm>

namespace lareira {

static const int kDivs[] = { 2, 4, 8, 16, 32 };   // porciones por ciclo

void LoopFX::prepare(double sampleRate, int maxBlock, int historyPow2)
{
    sr = sampleRate;
    const long size = 1L << historyPow2;
    hL.assign((size_t) size, 0.0f);
    hR.assign((size_t) size, 0.0f);
    mask = size - 1;
    xfLen = std::max(16, (int) (0.004 * sr));
    fzL.assign((size_t) (0.6 * sr), 0.0f); fzR.assign((size_t) (0.6 * sr), 0.0f);
    (void) maxBlock;
    reset();
}

void LoopFX::reset()
{
    std::fill(hL.begin(), hL.end(), 0.0f);
    std::fill(hR.begin(), hR.end(), 0.0f);
    w = 0;
    curDelay = oldDelay = 0.0;
    xfActive = false;
    stutterOn = false; stutterArm = -1;
    lastSlice = -1;
    tapeRate = 1.0f; tapeStopping = false; tapeDelay = 0.0;
    passCount = 0; lastPos = -1;
    lpWear[0] = lpWear[1] = 0.0f;
    dropGain = dropTarget = 1.0f; dropTimer = 0;
    ic1[0] = ic1[1] = ic2[0] = ic2[1] = 0.0f;
    slGain = 1.0f; vinylT = -1; vinylDelay = 0.0; fzGain = 0.0f; fzPrev = false;
    stGate = 1.0f; stMix = 0.0f; stLofi = 0.0f;
    isoA[0] = isoA[1] = isoB[0] = isoB[1] = 0.0f;
    sIc1[0] = sIc1[1] = sIc2[0] = sIc2[1] = 0.0f;
    autoIdx = -1; autoType = StNone; lkPan = 0.0f; lkLvl = 1.0f; stallG = 1.0f;
    rCount = 0; extraR = oldExtraR = 0.0; xfR = 0;
    for (auto& h : hs) h = HeadS();
    for (auto& c : cueWrites) c = -2;
}

static inline void svf(float& x, float& c1, float& c2, float fc, double sr, bool hp)
{
    const float g = std::tan(3.14159265f * std::min(fc, (float) sr * 0.45f) / (float) sr);
    const float k = 1.4142135f;
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const float v3 = x - c2;
    const float v1 = a1 * c1 + a2 * v3;
    const float v2 = c2 + a2 * c1 + a3 * v3;
    c1 = 2.0f * v1 - c1;
    c2 = 2.0f * v2 - c2;
    x = hp ? (x - k * v1 - v2) : v2;
}

static const unsigned kSlicePat[] = { 0, 0xCCCC, 0xAAAA, 0, 0xDDDD, 0xC30C };

float LoopFX::readFrac(const std::vector<float>& h, double delay) const
{
    if (delay < 0.0) delay = 0.0;
    const double pos = (double) (w) - delay;      // w = muestra actual ya escrita
    const double fl = std::floor(pos);
    const float fr = (float) (pos - fl);
    const long i0 = (long) fl;
    const float a = h[(size_t) (i0 & mask)];
    const float b = h[(size_t) ((i0 + 1) & mask)];
    return fr <= 0.0f ? a : a + (b - a) * fr;
}

long LoopFX::targetDelay(long, long p, long L, long C, int dir, const FXParams& prm)
{
    auto dist = [&](long q) {
        long d = dir > 0 ? (p - q) : (q - p);
        d %= L; if (d < 0) d += L;
        return d;
    };
    const long base = (C > 0 && C <= L) ? C : L;
    if (stutterOn && stutterLen > 0) {
        long q = stutterStart + ((p - stutterStart) % stutterLen + stutterLen) % stutterLen;
        return dist(q % L);
    }
    if (prm.scramble) {
        const long S = std::max<long>(64, base / kDivs[std::clamp(prm.scrambleDiv, 0, 4)]);
        const long nS = std::max<long>(1, L / S);
        const long slice = p / S;
        if (slice != lastSlice) {
            lastSlice = slice;
            scrSlice = (long) (rng() % (unsigned) nS);
        }
        const long q = scrSlice * S + (p % S);
        return dist(q % L);
    }
    if (prm.winLen < 0.999f) {
        // ventana libre: inicio y longitud continuos (fraccion del loop)
        const long W = std::max<long>(64, (long) (std::max(0.002f, prm.winLen) * (float) L));
        const long s = (long) (std::clamp(prm.winPos, 0.0f, 0.999f) * (float) L);
        const long q = s + (((p - s) % W) + W) % W;
        return dist(q % L);
    }
    if (prm.window > 0) {
        const long W = std::max<long>(64, L >> std::clamp(prm.window, 1, 4));
        const long nW = std::max<long>(1, L / W);
        const long s = std::min<long>(nW - 1, (long) (prm.windowStart * (float) nW)) * W;
        const long q = s + (((p - s) % W) + W) % W;
        return dist(q % L);
    }
    return 0;
}

void LoopFX::process(float* L, float* R, int n, long loopPos, long loopLen, long cycleLen,
                     int dir, bool playing, const FXParams& prm, bool contentChanged)
{
    if (contentChanged) { passCount = 0; lastSlice = -1; }
    for (auto& c : cueWrites) c = -2;
    const bool canTime = playing && loopLen > 128 && loopLen < (mask + 1) - 8192;
    const long base = (cycleLen > 0 && cycleLen <= loopLen) ? cycleLen : loopLen;

    // stutter: se arma y arranca en la siguiente frontera de porcion
    if (prm.stutter && !stutterOn && stutterArm < 0 && canTime) {
        stutterArm = std::max<long>(64, base / kDivs[std::clamp(prm.stutterDiv, 0, 4)]);
    }
    if (!prm.stutter) { stutterOn = false; stutterArm = -1; }

    // filtro: objetivo suavizado por bloque
    const float fT = prm.filter;
    const float fStep = (fT - filtCur) / (float) std::max(1, n);

    const double tapeStep = 1.0 / std::max(0.05, (double) prm.tapeTime * sr);
    const float wear = std::clamp(prm.wear, 0.0f, 1.0f);
    const float sc = (float) (sr / 48000.0);

    // vinyl flick y congelar: flancos
    if (prm.vinyl && !vinylPrev && vinylT < 0) { vinylT = 0; vinylDelay = 0.0; }
    vinylPrev = prm.vinyl;
    if (prm.freeze && !fzPrev) {
        // captura de los ultimos 250 ms de la salida
        fzLen = std::min<long>((long) fzL.size(), (long) (0.25 * sr));
        for (long k = 0; k < fzLen; ++k) {
            fzL[(size_t) k] = hL[(size_t) ((w - fzLen + k) & mask)];
            fzR[(size_t) k] = hR[(size_t) ((w - fzLen + k) & mask)];
        }
        const long G = (long) (0.1 * sr);
        for (int g = 0; g < 4; ++g) { grains[g].len = G; grains[g].t = g * G / 4; grains[g].pos = (long) (rng() % (unsigned) std::max<long>(1, fzLen - G)); }
    }
    fzPrev = prm.freeze;
    const float slew = (float) (1.0 / (0.002 * sr));

    for (int j = 0; j < n; ++j) {
        hL[(size_t) (w & mask)] = L[j];
        hR[(size_t) (w & mask)] = R[j];

        long p = 0;
        if (canTime) {
            p = loopPos + (long) j * dir;
            p %= loopLen; if (p < 0) p += loopLen;
            // vueltas (para el desgaste progresivo)
            if (lastPos >= 0 && ((dir > 0 && p < lastPos) || (dir < 0 && p > lastPos))) passCount = std::min(passCount + 1, 64);
            lastPos = p;
            if (stutterArm > 0 && (p % stutterArm) == 0) {
                stutterOn = true; stutterStart = p; stutterLen = stutterArm; stutterArm = -1;
            }
        } else {
            stutterOn = false;
        }

        // rejilla de 16 pasos por ciclo
        int stType = StNone; long stE = 0, stS = 1; int si = 0; long pc = 0;
        const long stS16 = std::max<long>(16, base / 16);
        if (canTime) { pc = p % base; si = (int) std::min<long>(15, pc / stS16); }
        const bool stepsOn = prm.stepOn && prm.steps && canTime;
        if (stepsOn) { stS = stS16; stE = pc - si * stS16; stType = std::clamp(prm.steps[si], 0, (int) StStepCount - 1); }
        // efectos automaticos: en cada casilla, con cierta probabilidad, uno de los permitidos
        if (canTime && prm.autoProb > 0.0f && (prm.autoMask & 0x3ff) != 0) {
            static const int kAG[] = { 16, 8, 4 };
            const long aS = std::max<long>(16, base / kAG[std::clamp(prm.autoGrid, 0, 2)]);
            const long ai = pc / aS + 4096 * (p / base);
            if (ai != autoIdx) {
                autoIdx = ai; autoType = StNone;
                if ((float) (rng() & 0xffff) / 65536.0f < prm.autoProb) {
                    int opts[10]; int no = 0;
                    for (int k = 0; k < 10; ++k) if ((prm.autoMask >> k) & 1) opts[no++] = k + 1;
                    if (no > 0) autoType = opts[rng() % (unsigned) no];
                }
            }
            if (stType == StNone && autoType != StNone) { stType = autoType; stS = aS; stE = pc - (pc / aS) * aS; }
        } else { autoIdx = -1; autoType = StNone; }

        // retardo objetivo de lectura
        double dT = canTime ? (double) targetDelay(w, p, loopLen, base, dir, prm) : 0.0;
        bool cont = false;
        auto distL = [&](long q) { long d = dir > 0 ? (p - q) : (q - p); d %= loopLen; if (d < 0) d += loopLen; return (double) d; };
        if (canTime && prm.cueOn) {
            // cue: suena el slice tocado desde que se pulso (el loop sigue corriendo debajo)
            long q = (prm.cueSrc + prm.cueElapsed + j) % loopLen; if (q < 0) q += loopLen;
            dT = distL(q); cont = true; stType = StNone;
            if (prm.cueRec && cueWrites[si] == -2) {
                const long qs = (((q - (pc - si * stS16)) % base) + base) % base;
                cueWrites[si] = (int) (((qs + stS16 / 2) / stS16) % 16);
            }
        } else if (stepsOn && prm.slices && prm.slices[si] >= 0) {
            // p-lock de slice: este paso toca el paso de origen indicado
            const long q = (p - pc) + (long) std::clamp(prm.slices[si], 0, 15) * stS16 + (pc - si * stS16);
            dT = distL(((q % loopLen) + loopLen) % loopLen); cont = true;
        }
        stallG = 1.0f;
        switch (stType) {
            case StRepeat: { const long Rp = std::max<long>(8, stS / 4); dT += (double) (stE - stE % Rp); cont = false; break; }
            case StRep3:   { const long Rp = std::max<long>(8, stS / 3); dT += (double) (stE - stE % Rp); cont = false; break; }
            case StReverse: dT += 2.0 * stE; cont = true; break;
            case StOctDown: dT += 0.5 * stE; cont = true; break;
            case StStall: {
                const double u = (double) stE / (double) stS;
                dT += 0.5 * (double) stE * u; cont = true;
                stallG = (float) std::sqrt(std::max(0.0, 1.0 - u));
                break;
            }
            case StDouble: dT -= (double) stE; if (dT < 0.0) dT += (double) loopLen; cont = true; break;
            default: break;
        }
        if (cont && std::abs(dT - curDelay) <= 3.0) curDelay = dT;
        else if (std::abs(dT - curDelay) > 0.5) {
            oldDelay = curDelay; curDelay = dT; xfPos = 0; xfActive = true;
        }
        // vinyl flick: frenazo y giro hacia atras
        float vinylG = 1.0f;
        if (vinylT >= 0) {
            const double t = vinylT / sr, dur = 0.45;
            double v = t < 0.08 ? 1.0 - 3.0 * t / 0.08 : -2.0;
            vinylDelay += 1.0 - v;
            if (t > dur - 0.1) vinylG = (float) std::max(0.0, (dur - t) / 0.1);
            if (++vinylT > (long) (dur * sr)) {
                oldDelay = curDelay + vinylDelay; xfPos = 0; xfActive = true;
                vinylDelay = 0.0; vinylT = -1; vinylG = 0.0f;
            }
            vinylDelay = std::min(vinylDelay, (double) (mask - 16384));
        }

        // tape stop / start
        if (prm.tapeStop) {
            tapeStopping = true;
            tapeRate = (float) std::max(0.0, tapeRate - tapeStep);
        } else if (tapeStopping) {
            tapeRate = (float) std::min(1.0, tapeRate + tapeStep);
            if (tapeRate >= 1.0f) {
                // ya a velocidad normal: volver al tiempo real con un fundido
                oldDelay = curDelay + tapeDelay; xfPos = 0; xfActive = true;
                tapeDelay = 0.0; tapeStopping = false;
            }
        }
        if (tapeStopping) tapeDelay = std::min(tapeDelay + (1.0 - tapeRate), (double) (mask - 16384));

        // desgaste: cantidad efectiva
        const float a = wear * (prm.wearProgressive ? std::min(1.0f, passCount / 12.0f) : 1.0f);
        double dW = 0.0;
        if (a > 0.0f) {
            wowPh += 2.0 * M_PI * 0.55 / sr; if (wowPh > 2.0 * M_PI) wowPh -= 2.0 * M_PI;
            flPh += 2.0 * M_PI * 6.3 / sr; if (flPh > 2.0 * M_PI) flPh -= 2.0 * M_PI;
            dW = a * sc * (22.0 * (1.0 + std::sin(wowPh)) + 2.5 * (1.0 + std::sin(flPh)));
        }

        // canal derecho: fase (retraso fijo) y skew (loop propio mas corto que deriva)
        double eR = 0.0;
        if (canTime && (prm.phase > 0.0005f || prm.skew > 0.0005f)) {
            eR = (double) std::clamp(prm.phase, 0.0f, 1.0f) * (double) std::min(base, loopLen - 1);
            if (prm.skew > 0.0005f) {
                const long WR = std::max<long>(256, (long) ((1.0f - 0.5f * std::clamp(prm.skew, 0.0f, 1.0f)) * (float) loopLen));
                const long qR = rCount % WR;
                eR += distL(qR);
                ++rCount;
            } else rCount = 0;
            if (eR >= (double) loopLen) eR -= (double) loopLen;
        } else rCount = 0;
        if (std::abs(eR - extraR) > 0.5) { oldExtraR = extraR; extraR = eR; xfR = xfLen; }

        const double dMain = curDelay + tapeDelay + dW + vinylDelay;
        float yl = readFrac(hL, dMain), yr = readFrac(hR, dMain + extraR);
        if (xfActive) {
            const double dOld = oldDelay + tapeDelay + dW;
            const float ol = readFrac(hL, dOld), orr = readFrac(hR, dOld + extraR);
            const float u = (float) xfPos / (float) xfLen;
            const float ga = std::sin(u * 1.5707963f), gb = std::cos(u * 1.5707963f);
            yl = yl * ga + ol * gb; yr = yr * ga + orr * gb;
            if (++xfPos >= xfLen) xfActive = false;
        }
        if (xfR > 0) {
            const float u = 1.0f - (float) xfR / (float) xfLen;
            const float o = readFrac(hR, dMain + oldExtraR);
            yr = yr * std::sin(u * 1.5707963f) + o * std::cos(u * 1.5707963f);
            --xfR;
        }
        if (stallG < 1.0f) { yl *= stallG; yr *= stallG; }

        // cabezales extra sobre el mismo loop (canon, octavas, reverso)
        if (canTime) {
            static const double kRate[kNumHeadRates] = { 1.0, 0.5, 2.0, -1.0, -0.5, 1.5 };
            const double lo = (double) (xfLen + 16), hi = lo + (double) loopLen;
            for (int h = 0; h < 3; ++h) {
                auto& H = hs[h];
                const auto& HP = prm.heads[h];
                const float gT = std::clamp(HP.lvl, 0.0f, 1.0f);
                H.g += std::clamp(gT - H.g, -slew * 0.25f, slew * 0.25f);
                if (H.g <= 0.0f && gT <= 0.0f) { H.lastRate = -1; continue; }
                const int ri = std::clamp(HP.rate, 0, kNumHeadRates - 1);
                const float off = std::clamp(HP.off, 0.0f, 1.0f);
                if (H.lastRate != ri) {
                    H.d = lo + (double) off * (double) base; H.xf = 0; H.lastRate = ri; H.lastOff = off;
                    if (H.d >= hi) H.d -= (double) loopLen;
                } else if (std::abs(off - H.lastOff) > 1e-4f) {
                    H.oldD = H.d; H.xf = xfLen;
                    H.d += (double) (off - H.lastOff) * (double) base; H.lastOff = off;
                }
                const double r = kRate[ri];
                H.d += 1.0 - r; H.oldD += 1.0 - r;
                while (H.d < lo) { H.oldD = H.d; H.d += (double) loopLen; H.xf = xfLen; }
                while (H.d >= hi) { H.oldD = H.d; H.d -= (double) loopLen; H.xf = xfLen; }
                float hl = readFrac(hL, H.d), hr = readFrac(hR, H.d);
                if (H.xf > 0) {
                    const float u = 1.0f - (float) H.xf / (float) xfLen;
                    const float a = std::sin(u * 1.5707963f), b = std::cos(u * 1.5707963f);
                    hl = hl * a + readFrac(hL, std::max(0.0, H.oldD)) * b;
                    hr = hr * a + readFrac(hR, std::max(0.0, H.oldD)) * b;
                    --H.xf;
                }
                const float pn = std::clamp(HP.pan, -1.0f, 1.0f);
                yl += hl * H.g * (pn > 0.0f ? 1.0f - pn : 1.0f);
                yr += hr * H.g * (pn < 0.0f ? 1.0f + pn : 1.0f);
            }
        }
        if (tapeStopping) {
            const float g = std::sqrt(tapeRate);
            yl *= g; yr *= g;
        }
        yl *= vinylG; yr *= vinylG;

        if (a > 0.0f) {
            // saturacion
            const float drive = 1.0f + 2.5f * a;
            yl = std::tanh(yl * drive) / (1.0f + 0.9f * a);
            yr = std::tanh(yr * drive) / (1.0f + 0.9f * a);
            // oscurecimiento
            const float fc = 18000.0f * std::pow(2500.0f / 18000.0f, a);
            const float c = std::exp(-2.0f * 3.14159265f * fc / (float) sr);
            lpWear[0] = yl + c * (lpWear[0] - yl); yl = lpWear[0];
            lpWear[1] = yr + c * (lpWear[1] - yr); yr = lpWear[1];
            // siseo
            const float nz = a * a * 0.004f;
            yl += nz * ((float) (rng() & 0xffff) / 32768.0f - 1.0f);
            yr += nz * ((float) (rng() & 0xffff) / 32768.0f - 1.0f);
            // huecos (dropouts)
            if (--dropTimer <= 0) {
                dropTimer = (long) (0.05 * sr);
                const float prob = std::max(0.0f, a - 0.4f) * 0.25f;
                const bool drop = ((float) (rng() & 0xffff) / 65536.0f) < prob;
                dropTarget = drop ? 0.08f : 1.0f;
                if (drop) dropTimer = (long) ((0.03 + 0.09 * ((rng() & 0xff) / 255.0)) * sr);
            }
            dropGain += (dropTarget - dropGain) * 0.004f / sc;
            yl *= dropGain; yr *= dropGain;
        }

        // filtro LP/HP (SVF de Zavalishin)
        filtCur += fStep;
        if (std::abs(filtCur) > 0.02f) {
            const bool hp = filtCur > 0.0f;
            const float amt = std::abs(filtCur);
            const float fc = hp ? 20.0f * std::pow(250.0f, amt) : 20000.0f * std::pow(0.01f, amt);
            const float g = std::tan(3.14159265f * std::min(fc, (float) sr * 0.45f) / (float) sr);
            const float k = 1.4142135f;
            const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
            float* io[2] = { &yl, &yr };
            for (int c = 0; c < 2; ++c) {
                const float v0 = *io[c];
                const float v3 = v0 - ic2[c];
                const float v1 = a1 * ic1[c] + a2 * v3;
                const float v2 = ic2[c] + a2 * ic1[c] + a3 * v3;
                ic1[c] = 2.0f * v1 - ic1[c];
                ic2[c] = 2.0f * v2 - ic2[c];
                *io[c] = hp ? (v0 - k * v1 - v2) : v2;
            }
        }

        // isolator de 3 bandas
        {
            const float cA = 1.0f - std::exp(-2.0f * 3.14159265f * 250.0f / (float) sr);
            const float cB = 1.0f - std::exp(-2.0f * 3.14159265f * 2500.0f / (float) sr);
            float* io[2] = { &yl, &yr };
            for (int c = 0; c < 2; ++c) {
                isoA[c] += cA * (*io[c] - isoA[c]);
                isoB[c] += cB * (*io[c] - isoB[c]);
                if (prm.isoLo != 1.0f || prm.isoMid != 1.0f || prm.isoHi != 1.0f)
                    *io[c] = isoA[c] * prm.isoLo + (isoB[c] - isoA[c]) * prm.isoMid + (*io[c] - isoB[c]) * prm.isoHi;
            }
        }
        // pasos: silencio / filtros / lo-fi
        {
            const float gT = stType == StSilence ? 0.0f : 1.0f;
            stGate += std::clamp(gT - stGate, -slew, slew);
            const float mT = (stType == StLP || stType == StHP) ? 1.0f : 0.0f;
            if (stType == StLP) stFilt = 1; else if (stType == StHP) stFilt = 2;
            stMix += std::clamp(mT - stMix, -slew * 0.5f, slew * 0.5f);
            const float lT = stType == StLofi ? 0.85f : 0.0f;
            stLofi += std::clamp(lT - stLofi, -slew, slew);
            if (stMix > 0.0f && stFilt) {
                float fl = yl, fr = yr;
                svf(fl, sIc1[0], sIc2[0], stFilt == 1 ? 700.0f : 2200.0f, sr, stFilt == 2);
                svf(fr, sIc1[1], sIc2[1], stFilt == 1 ? 700.0f : 2200.0f, sr, stFilt == 2);
                yl += (fl - yl) * stMix; yr += (fr - yr) * stMix;
            }
            yl *= stGate; yr *= stGate;
            // p-locks de pan y nivel
            const float pT = (stepsOn && prm.spans && prm.spans[si] > -999) ? std::clamp(prm.spans[si], -100, 100) * 0.01f : 0.0f;
            const float vT = (stepsOn && prm.slvls && prm.slvls[si] >= 0) ? std::clamp(prm.slvls[si], 0, 100) * 0.01f : 1.0f;
            lkPan += std::clamp(pT - lkPan, -slew, slew);
            lkLvl += std::clamp(vT - lkLvl, -slew, slew);
            if (std::abs(lkPan) > 1e-4f) {
                const float ang = (lkPan + 1.0f) * 0.78539816f;
                yl *= std::cos(ang) * 1.4142135f; yr *= std::sin(ang) * 1.4142135f;
            }
            if (lkLvl != 1.0f) { yl *= lkLvl; yr *= lkLvl; }
        }
        // lo-fi: reduccion de muestreo y de bits
        {
            const float a = std::max(prm.lofi, stLofi);
            if (a > 0.001f) {
                lfCount += 1.0f;
                if (lfCount >= 1.0f + a * 15.0f) { lfCount = 0.0f; lfHold[0] = yl; lfHold[1] = yr; }
                const float q = std::pow(2.0f, -(15.0f - a * 12.0f));
                const float ol = std::round(lfHold[0] / q) * q, orr = std::round(lfHold[1] / q) * q;
                yl += (ol - yl) * std::min(1.0f, a * 4.0f); yr += (orr - yr) * std::min(1.0f, a * 4.0f);
            } else { lfHold[0] = yl; lfHold[1] = yr; }
        }
        // slicer (puerta ritmica) y tremolo / autopan, sobre el ciclo
        if (canTime && (prm.slicer > 0 || prm.trem > 0)) {
            const long pc = p % base;
            if (prm.slicer > 0) {
                bool on;
                if (prm.slicer == 3) { const long D = std::max<long>(8, base / 32); on = ((pc / D) % 2) == 0; }
                else { const long D = std::max<long>(8, base / 16); const int st = (int) std::min<long>(15, pc / D);
                       on = (kSlicePat[std::clamp(prm.slicer, 0, 5)] >> (15 - st)) & 1u; }
                const float gT = on ? 1.0f : 1.0f - prm.sliceDepth;
                slGain += std::clamp(gT - slGain, -slew, slew);
                yl *= slGain; yr *= slGain;
            }
            if (prm.trem > 0) {
                static const double kTr[] = { 1, 2, 4, 8, 1 };
                const double per = (double) base / (prm.trem == 4 ? 1.0 : kTr[std::clamp(prm.trem, 0, 4)]);
                const double ph = std::fmod((double) pc, per) / per;
                const float lfo = (float) (0.5 - 0.5 * std::cos(2.0 * M_PI * ph));
                if (prm.tremPan) {
                    const float ang = (0.5f + (lfo - 0.5f) * prm.tremDepth) * 1.5707963f;
                    yl *= std::cos(ang) * 1.4142135f; yr *= std::sin(ang) * 1.4142135f;
                } else { const float g = 1.0f - prm.tremDepth * lfo; yl *= g; yr *= g; }
            }
        } else slGain = 1.0f;
        // congelar: granos sobre los ultimos 250 ms
        {
            const float fT = prm.freeze && fzLen > 0 ? 1.0f : 0.0f;
            fzGain += std::clamp(fT - fzGain, -slew * 0.07f, slew * 0.07f);
            if (fzGain > 0.0f && fzLen > 0) {
                float gl = 0.0f, gr = 0.0f;
                for (auto& gr0 : grains) {
                    if (gr0.len <= 0) continue;
                    const float wnd = 0.5f - 0.5f * std::cos(6.2831853f * (float) gr0.t / (float) gr0.len);
                    const long k = std::min(fzLen - 1, gr0.pos + gr0.t);
                    gl += fzL[(size_t) k] * wnd; gr += fzR[(size_t) k] * wnd;
                    if (++gr0.t >= gr0.len) { gr0.t = 0; gr0.pos = (long) (rng() % (unsigned) std::max<long>(1, fzLen - gr0.len)); }
                }
                gl *= 0.5f; gr *= 0.5f;
                yl = yl * (1.0f - fzGain) + gl * fzGain;
                yr = yr * (1.0f - fzGain) + gr * fzGain;
            }
        }

        L[j] = yl; R[j] = yr;
        ++w;
    }
    filtCur = fT;
}

} // namespace lareira
