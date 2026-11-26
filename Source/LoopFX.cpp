#include "LoopFX.h"
#include "FastMath.h"
#include <cmath>
#include <algorithm>

namespace lareira {

static const int kDivs[] = { 2, 4, 8, 16, 32 };   // porciones por ciclo

// ---------------------------------------------------------------------------
// tablas
// ---------------------------------------------------------------------------
namespace {
struct HR { const char* name; double r; };
const HR kHR[kNumHeadRates] = {
    // regulares
    { "x1", 1.0 }, { "x1/2", 0.5 }, { "x1/4", 0.25 }, { "x1/8", 0.125 }, { "x1/3", 1.0 / 3.0 },
    { "x2/3", 2.0 / 3.0 }, { "x3/2", 1.5 }, { "x2", 2.0 }, { "x3", 3.0 }, { "x4", 4.0 },
    // irregulares
    { "x3/4", 0.75 }, { "x4/5", 0.8 }, { "x5/8", 0.625 }, { "x7/8", 0.875 }, { "x9/8", 1.125 },
    { "x5/4", 1.25 }, { "x4/3", 4.0 / 3.0 }, { "x5/3", 5.0 / 3.0 }, { "x7/4", 1.75 }, { "x5/2", 2.5 },
    // reverso regulares
    { "-x1", -1.0 }, { "-x1/2", -0.5 }, { "-x1/4", -0.25 }, { "-x1/8", -0.125 }, { "-x1/3", -1.0 / 3.0 },
    { "-x2/3", -2.0 / 3.0 }, { "-x3/2", -1.5 }, { "-x2", -2.0 }, { "-x3", -3.0 }, { "-x4", -4.0 },
    // reverso irregulares
    { "-x3/4", -0.75 }, { "-x4/5", -0.8 }, { "-x5/8", -0.625 }, { "-x7/8", -0.875 }, { "-x9/8", -1.125 },
    { "-x5/4", -1.25 }, { "-x4/3", -4.0 / 3.0 }, { "-x5/3", -5.0 / 3.0 }, { "-x7/4", -1.75 }, { "-x5/2", -2.5 },
};
const char* kStepLong[StStepCount] = { "-", "Silencio", "LP", "HP", "Repetir x4", "Reverso", "Lo-fi", "Octava abajo", "Stall",
    "Repetir x3", "Doble", "Repetir x8", "Barrido LP", "Banda", "Saturar", "Ring mod", "Eco", "Scratch", "Acelerar", "Gate x4", "Peine" };
const char* kStepShort[StStepCount] = { "-", "SIL", "LP", "HP", "REP4", "REV", "LOFI", "OCT-", "STALL", "REP3", "x2",
    "REP8", "SWEEP", "BP", "DRIVE", "RING", "ECO", "SCRT", "ACEL", "GATE", "PEINE" };
}
double headRate(int i) { return kHR[std::clamp(i, 0, kNumHeadRates - 1)].r; }
const char* headRateName(int i) { return kHR[std::clamp(i, 0, kNumHeadRates - 1)].name; }
const char* stepFxName(int t) { return kStepLong[std::clamp(t, 0, (int) StStepCount - 1)]; }
const char* stepFxShort(int t) { return kStepShort[std::clamp(t, 0, (int) StStepCount - 1)]; }

// ---------------------------------------------------------------------------
// matematica rapida para el bucle por muestra (precision de sobra para audio)
// ---------------------------------------------------------------------------
static inline float svfG(float fc, double sr) { return std::tan(3.14159265f * std::min(fc, (float) sr * 0.45f) / (float) sr); }
static inline void svfK(float& x, float& c1, float& c2, float g, bool hp)
{
    const float k = 1.4142135f;
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const float v3 = x - c2;
    const float v1 = a1 * c1 + a2 * v3;
    const float v2 = c2 + a2 * c1 + a3 * v3;
    c1 = 2.0f * v1 - c1; c2 = 2.0f * v2 - c2;
    x = hp ? (x - k * v1 - v2) : v2;
}

float LoopFX::rnd() { return (float) (rng() & 0xffffff) / 8388608.0f - 1.0f; }

static inline float readBuf(const std::vector<float>& b, long w, double d)
{
    const long m = (long) b.size() - 1;
    const double pos = (double) w - d;
    const double fl = std::floor(pos);
    const float fr = (float) (pos - fl);
    const long i0 = (long) fl;
    const float a = b[(size_t) (i0 & m)], c = b[(size_t) ((i0 + 1) & m)];
    return a + (c - a) * fr;
}

// SVF con salidas LP, BP y HP
static inline void svf3(float x, float& c1, float& c2, float fc, float k, double sr, float& lp, float& bp, float& hp)
{
    const float g = std::tan(3.14159265f * std::min(fc, (float) sr * 0.45f) / (float) sr);
    const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    const float v3 = x - c2;
    const float v1 = a1 * c1 + a2 * v3;
    const float v2 = c2 + a2 * c1 + a3 * v3;
    c1 = 2.0f * v1 - c1; c2 = 2.0f * v2 - c2;
    lp = v2; bp = v1; hp = x - k * v1 - v2;
}

static inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}

void LoopFX::prepare(double sampleRate, int maxBlock, int historyPow2)
{
    sr = sampleRate;
    const long size = 1L << historyPow2;
    hL.assign((size_t) size, 0.0f);
    hR.assign((size_t) size, 0.0f);
    mask = size - 1;
    xfLen = std::max(16, (int) (0.004 * sr));
    fzL.assign((size_t) (0.6 * sr), 0.0f); fzR.assign((size_t) (0.6 * sr), 0.0f);
    auto pow2 = [](double n) { long p = 1; while ((double) p < n) p <<= 1; return (size_t) p; };
    combL.assign(pow2(0.03 * sr), 0.0f); combR.assign(combL.size(), 0.0f);
    modL.assign(pow2(0.05 * sr), 0.0f); modR.assign(modL.size(), 0.0f);
    flL.assign(pow2(0.012 * sr), 0.0f); flR.assign(flL.size(), 0.0f);
    gLp700 = svfG(700.0f, sr); gHp2200 = svfG(2200.0f, sr);
    isoCA = 1.0f - std::exp(-2.0f * 3.14159265f * 250.0f / (float) sr);
    isoCB = 1.0f - std::exp(-2.0f * 3.14159265f * 2500.0f / (float) sr);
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
    stPost = 0.0f; stPostType = 0;
    for (int c = 0; c < 2; ++c) { swIc1[c] = swIc2[c] = 0.0f; tPre[c] = tDe[c] = tBump[c] = tHf[c] = tHiss[c] = 0.0f; drvLp[c] = 0.0f; }
    std::fill(combL.begin(), combL.end(), 0.0f); std::fill(combR.begin(), combR.end(), 0.0f);
    std::fill(modL.begin(), modL.end(), 0.0f); std::fill(modR.begin(), modR.end(), 0.0f);
    std::fill(flL.begin(), flL.end(), 0.0f); std::fill(flR.begin(), flR.end(), 0.0f);
    combW = modW = 0; compEnv = 0.0f; compGain = 1.0f; dryCur = 1.0f;
    tDropG = tDropT = 1.0f; tDropTimer = 0; disG = 1.0f; tapeAmt = 0.0f;
    wowN = wowNT = flutN = flutNT = 0.0f; noiseT = noiseT2 = 0;
    hfDrop = -1.0f; hfAge = -1.0f; fltLast = 1e9f; lfLast = -1.0f; compCnt = 0;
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
    if (contentChanged) { passCount = 0; lastSlice = -1; disSeed = (uint32_t) rng() | 1u; }
    // looper parado o vacio y en silencio desde hace un rato: no hay nada que procesar.
    // Se mantiene el historial en cero y el reloj interno avanzando (sin coste por efecto).
    if (!playing && !prm.freeze && fzGain <= 0.0f && stutterArm < 0 && !stutterOn) {
        bool silent = true;
        for (int j = 0; j < n && silent; ++j) silent = L[j] == 0.0f && R[j] == 0.0f;
        idleSamples = silent ? idleSamples + n : 0;
        if (silent && idleSamples > (long) (2.0 * sr)) {
            for (int j = 0; j < n; ++j) { hL[(size_t) ((w + j) & mask)] = 0.0f; hR[(size_t) ((w + j) & mask)] = 0.0f; }
            w += n;
            filtCur = prm.filter;
            for (auto& c : cueWrites) c = -2;
            return;
        }
    } else idleSamples = 0;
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
    // parametros efectivos de la cinta: la seccion CINTA (si esta encendida) y la macro de desgaste
    FXParams::Tape T = prm.tape;
    if (!T.on) { T.wow = T.flutter = T.sat = T.hiss = T.age = T.drop = T.disint = 0.0f; }
    {
        const float aW = wear * (prm.wearProgressive ? std::min(1.0f, passCount / 12.0f) : 1.0f);
        if (aW > 0.0f) {
            T.wow = std::max(T.wow, aW * 0.8f); T.flutter = std::max(T.flutter, aW * 0.5f);
            T.sat = std::max(T.sat, aW); T.age = std::max(T.age, aW); T.hiss = std::max(T.hiss, aW * 0.7f);
            T.drop = std::max(T.drop, std::max(0.0f, aW - 0.4f) * 1.2f);
        }
    }
    tapeAmt = (T.sat > 0.0f || T.hiss > 0.0f || T.age > 0.0f || T.drop > 0.0f || T.disint > 0.0f) ? 1.0f : 0.0f;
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
    const float cPreK = std::exp(-2.0f * 3.14159265f * 3000.0f / (float) sr);
    const float cBumpK = 1.0f - std::exp(-2.0f * 3.14159265f * 100.0f / (float) sr);
    const float cDrvLp = std::exp(-2.0f * 3.14159265f * (14000.0f - 8000.0f * prm.drive) / (float) sr);
    const float atkC = std::exp(-1.0f / (0.005f * (float) sr)), relC = std::exp(-1.0f / (0.15f * (float) sr));
    const float sweepFc0 = 6000.0f, sweepFc1 = 220.0f;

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
        if (canTime && prm.autoProb > 0.0f && (prm.autoMask & 0xfffff) != 0) {
            static const int kAG[] = { 16, 8, 4 };
            const long aS = std::max<long>(16, base / kAG[std::clamp(prm.autoGrid, 0, 2)]);
            const long ai = pc / aS + 4096 * (p / base);
            if (ai != autoIdx) {
                autoIdx = ai; autoType = StNone;
                if ((float) (rng() & 0xffff) / 65536.0f < prm.autoProb) {
                    int opts[kNumStepFx]; int no = 0;
                    for (int k = 0; k < kNumStepFx; ++k) if ((prm.autoMask >> k) & 1) opts[no++] = k + 1;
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
            case StRep8:   { const long Rp = std::max<long>(8, stS / 8); dT += (double) (stE - stE % Rp); cont = false; break; }
            case StScratch: {
                const double u = (double) stE / (double) stS;
                dT += 0.12 * (double) stS * (1.0 - fcos((float) (2.0 * M_PI * 2.0 * u))); cont = true;
                break;
            }
            case StAccel: dT -= 0.5 * (double) stE; if (dT < 0.0) dT += (double) loopLen; cont = true; break;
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

        // cinta: wow y flutter (modulacion del retardo de lectura)
        double dW = 0.0;
        if (T.wow > 0.0f || T.flutter > 0.0f) {
            wowPh2 += 2.0 * M_PI * T.wowRate / sr; if (wowPh2 > 2.0 * M_PI) wowPh2 -= 2.0 * M_PI;
            flutPh2 += 2.0 * M_PI * T.flutRate / sr; if (flutPh2 > 2.0 * M_PI) flutPh2 -= 2.0 * M_PI;
            if (--noiseT <= 0) { noiseT = (long) (sr / std::max(0.05f, T.wowRate)); wowNT = rnd(); }
            if (--noiseT2 <= 0) { noiseT2 = (long) (sr / std::max(1.0f, T.flutRate * 1.7f)); flutNT = rnd(); }
            wowN += (wowNT - wowN) * (float) (2.0 * M_PI * T.wowRate / sr);
            flutN += (flutNT - flutN) * (float) (2.0 * M_PI * T.flutRate * 1.7 / sr);
            const double aw = (double) T.wow * 0.006 * sr, af = (double) T.flutter * 0.00045 * sr;
            dW = aw * (1.0 + 0.7 * fsin((float) wowPh2) + 0.3 * wowN) + af * (1.0 + 0.6 * fsin((float) flutPh2) + 0.4 * flutN);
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
            const float ga = fsin(u * 1.5707963f), gb = fcos(u * 1.5707963f);
            yl = yl * ga + ol * gb; yr = yr * ga + orr * gb;
            if (++xfPos >= xfLen) xfActive = false;
        }
        if (xfR > 0) {
            const float u = 1.0f - (float) xfR / (float) xfLen;
            const float o = readFrac(hR, dMain + oldExtraR);
            yr = yr * fsin(u * 1.5707963f) + o * fcos(u * 1.5707963f);
            --xfR;
        }
        if (stallG < 1.0f) { yl *= stallG; yr *= stallG; }
        // eco por paso: copias del medio paso y del paso anterior
        if (stPost > 0.0f && stPostType == StEcho) {
            const double e1 = dMain + 0.5 * (double) stS16, e2 = dMain + (double) stS16;
            yl += stPost * (0.55f * readFrac(hL, e1) + 0.3f * readFrac(hL, e2));
            yr += stPost * (0.55f * readFrac(hR, e1 + extraR) + 0.3f * readFrac(hR, e2 + extraR));
        }
        // nivel del loop original (los cabezales se suman despues; el nivel del looper es el master)
        dryCur += std::clamp(std::clamp(prm.dry, 0.0f, 1.0f) - dryCur, -slew * 0.25f, slew * 0.25f);
        if (dryCur != 1.0f) { yl *= dryCur; yr *= dryCur; }

        // cabezales extra sobre el mismo loop (canon, octavas, reverso)
        if (canTime) {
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
                const double r = headRate(ri);
                H.d += 1.0 - r; H.oldD += 1.0 - r;
                while (H.d < lo) { H.oldD = H.d; H.d += (double) loopLen; H.xf = xfLen; }
                while (H.d >= hi) { H.oldD = H.d; H.d -= (double) loopLen; H.xf = xfLen; }
                float hl = readFrac(hL, H.d + dW), hr = readFrac(hR, H.d + dW);
                if (H.xf > 0) {
                    const float u = 1.0f - (float) H.xf / (float) xfLen;
                    const float a = fsin(u * 1.5707963f), b = fcos(u * 1.5707963f);
                    hl = hl * a + readFrac(hL, std::max(0.0, H.oldD) + dW) * b;
                    hr = hr * a + readFrac(hR, std::max(0.0, H.oldD) + dW) * b;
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

        // cinta: saturacion, golpe de cabeza, perdida de agudos, siseo, huecos y desintegracion
        if (tapeAmt > 0.0f) {
            float* io[2] = { &yl, &yr };
            // desintegracion: escamas fijas en posiciones del loop que crecen con las vueltas
            float disT = 1.0f;
            if (T.disint > 0.0f && canTime) {
                const float nP = 4.0f + (1.0f - std::clamp(T.disSpeed, 0.0f, 1.0f)) * 60.0f;
                const float D = T.disint * std::min(1.0f, (float) passCount / nP);
                const long segL = std::max<long>(64, (long) (0.03 * sr));
                const float u = (float) (hash32((uint32_t) (p / segL) * 2654435761u ^ disSeed) & 0xffff) / 65536.0f;
                disT = u < 0.55f * D ? 0.02f : (u < D ? 0.45f : 1.0f);
                disAge = D;
            } else disAge = 0.0f;
            disG += std::clamp(disT - disG, -slew * 0.6f, slew * 0.6f);
            const float age = std::max(T.age, disAge * 0.85f);
            // huecos (dropouts)
            if (T.drop > 0.0f) {
                if (--tDropTimer <= 0) {
                    tDropTimer = (long) (0.05 * sr);
                    const bool drop = ((float) (rng() & 0xffff) / 65536.0f) < T.drop * 0.3f;
                    tDropT = drop ? 0.05f + 0.45f * (float) (rng() & 0xff) / 255.0f : 1.0f;
                    if (drop) tDropTimer = (long) ((0.03 + 0.12 * ((rng() & 0xff) / 255.0)) * sr);
                }
            } else tDropT = 1.0f;
            tDropG += (tDropT - tDropG) * 0.004f / sc;
            const float drv = 1.0f + 4.0f * T.sat, bias = 0.15f * T.sat;
            const float tb = ftanh(bias);
            const float cPre = cPreK, cBump = cBumpK;
            if (std::abs(tDropG - hfDrop) > 0.002f || age != hfAge) {
                hfDrop = tDropG; hfAge = age;
                const float fcHf = 20000.0f * std::pow(0.12f, age) * (0.35f + 0.65f * tDropG);
                hfC = std::exp(-2.0f * 3.14159265f * fcHf / (float) sr);
            }
            const float cHf = hfC;
            for (int c = 0; c < 2; ++c) {
                float x = *io[c];
                if (T.sat > 0.0f) {
                    tPre[c] = x + cPre * (tPre[c] - x);
                    const float xe = x + (x - tPre[c]) * 1.2f * T.sat;          // pre-enfasis
                    float y = (ftanh(drv * xe + bias) - tb) / (1.0f + 0.6f * (drv - 1.0f));
                    tDe[c] = y + cPre * (tDe[c] - y);
                    y = y - (y - tDe[c]) * 0.55f * T.sat;                         // de-enfasis
                    tBump[c] += cBump * (y - tBump[c]);
                    x = y + tBump[c] * 0.4f * T.sat;                              // golpe de cabeza
                }
                if (age > 0.0f || tDropG < 0.999f) { tHf[c] = x + cHf * (tHf[c] - x); x = tHf[c]; }
                if (T.hiss > 0.0f) {
                    const float nz = rnd();
                    tHiss[c] += 0.25f * (nz - tHiss[c]);
                    x += (nz - tHiss[c]) * 0.006f * T.hiss * T.hiss;
                }
                *io[c] = x * tDropG * disG;
            }
        } else { disG = 1.0f; tDropG = 1.0f; }

        // filtro LP/HP (SVF de Zavalishin)
        filtCur += fStep;
        if (std::abs(filtCur) > 0.02f) {
            const bool hp = filtCur > 0.0f;
            const float amt = std::abs(filtCur);
            if (filtCur != fltLast) {
                fltLast = filtCur;
                fltG = svfG(hp ? 20.0f * std::pow(250.0f, amt) : 20000.0f * std::pow(0.01f, amt), sr);
            }
            const float g = fltG;
            const float k = 1.4142135f * (1.0f - 0.93f * std::clamp(prm.filtRes, 0.0f, 1.0f));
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
            const float cA = isoCA, cB = isoCB;
            float* io[2] = { &yl, &yr };
            for (int c = 0; c < 2; ++c) {
                isoA[c] += cA * (*io[c] - isoA[c]);
                isoB[c] += cB * (*io[c] - isoB[c]);
                if (prm.isoLo != 1.0f || prm.isoMid != 1.0f || prm.isoHi != 1.0f)
                    *io[c] = isoA[c] * prm.isoLo + (isoB[c] - isoA[c]) * prm.isoMid + (*io[c] - isoB[c]) * prm.isoHi;
            }
        }
        // drive
        if (prm.drive > 0.001f) {
            const float d = prm.drive, drv = 1.0f + 14.0f * d * d, b = 0.2f * d, tb = ftanh(b);
            const float mk = 1.0f / (0.9f * std::sqrt(drv));
            float* io[2] = { &yl, &yr };
            for (int c = 0; c < 2; ++c) {
                float y = (ftanh(drv * *io[c] + b) - tb) * mk;
                drvLp[c] = y + cDrvLp * (drvLp[c] - y);
                *io[c] = drvLp[c];
            }
        }
        // ring mod
        if (prm.ring > 0.001f) {
            ringPh += 2.0 * M_PI * std::clamp((double) prm.ringFreq, 5.0, 5000.0) / sr; if (ringPh > 2.0 * M_PI) ringPh -= 2.0 * M_PI;
            const float m = (1.0f - prm.ring) + prm.ring * fsin((float) ringPh);
            yl *= m; yr *= m;
        }
        // chorus y flanger (lineas cortas moduladas)
        if (prm.chorus > 0.001f || prm.flanger > 0.001f) {
            const long mm = (long) modL.size() - 1, fm = (long) flL.size() - 1;
            modL[(size_t) (modW & mm)] = yl; modR[(size_t) (modW & mm)] = yr;
            if (prm.chorus > 0.001f) {
                chPh += 2.0 * M_PI * 0.8 / sr; if (chPh > 2.0 * M_PI) chPh -= 2.0 * M_PI;
                const double dl = (0.012 + 0.004 * fsin((float) chPh)) * sr, dr = (0.012 + 0.004 * fcos((float) chPh)) * sr;
                const float tl = readBuf(modL, modW, dl), tr2 = readBuf(modR, modW, dr);
                const float c = prm.chorus;
                yl = yl * (1.0f - 0.35f * c) + tl * 0.65f * c;
                yr = yr * (1.0f - 0.35f * c) + tr2 * 0.65f * c;
            }
            if (prm.flanger > 0.001f) {
                flPh2 += 2.0 * M_PI * 0.22 / sr; if (flPh2 > 2.0 * M_PI) flPh2 -= 2.0 * M_PI;
                const double d = (0.0006 + 0.0045 * (0.5 + 0.5 * fsin((float) flPh2))) * sr;
                const float ol = readBuf(flL, modW, d), orr = readBuf(flR, modW, d);
                flL[(size_t) (modW & fm)] = yl + 0.65f * ol; flR[(size_t) (modW & fm)] = yr + 0.65f * orr;
                const float f = prm.flanger;
                yl = (yl + f * 0.8f * ol) / (1.0f + 0.4f * f);
                yr = (yr + f * 0.8f * orr) / (1.0f + 0.4f * f);
            }
            ++modW;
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
                const float gS = stFilt == 1 ? gLp700 : gHp2200;
                svfK(fl, sIc1[0], sIc2[0], gS, stFilt == 2);
                svfK(fr, sIc1[1], sIc2[1], gS, stFilt == 2);
                yl += (fl - yl) * stMix; yr += (fr - yr) * stMix;
            }
            yl *= stGate; yr *= stGate;
            // efectos de paso v0.8
            {
                const bool post = stType == StSweep || stType == StBand || stType == StDrive || stType == StRing
                               || stType == StEcho || stType == StGate4 || stType == StComb;
                if (post) stPostType = stType;
                stPost += std::clamp((post ? 1.0f : 0.0f) - stPost, -slew * 0.5f, slew * 0.5f);
                if (stPost > 0.0f) {
                    const float u = stS > 0 ? std::clamp((float) stE / (float) stS, 0.0f, 1.0f) : 0.0f;
                    float wl = yl, wr = yr;
                    switch (stPostType) {
                        case StSweep: {
                            const float fc = sweepFc0 * std::pow(sweepFc1 / sweepFc0, post ? u : 1.0f);
                            float lp, bp, hp;
                            svf3(wl, swIc1[0], swIc2[0], fc, 0.5f, sr, lp, bp, hp); wl = lp;
                            svf3(wr, swIc1[1], swIc2[1], fc, 0.5f, sr, lp, bp, hp); wr = lp;
                            break;
                        }
                        case StBand: {
                            float lp, bp, hp;
                            svf3(wl, swIc1[0], swIc2[0], 1200.0f, 0.35f, sr, lp, bp, hp); wl = bp * 0.9f;
                            svf3(wr, swIc1[1], swIc2[1], 1200.0f, 0.35f, sr, lp, bp, hp); wr = bp * 0.9f;
                            break;
                        }
                        case StDrive: wl = ftanh(6.0f * wl) * 0.55f; wr = ftanh(6.0f * wr) * 0.55f; break;
                        case StRing: {
                            stRingPh += 2.0 * M_PI * 280.0 / sr; if (stRingPh > 2.0 * M_PI) stRingPh -= 2.0 * M_PI;
                            const float m = fsin((float) stRingPh); wl *= m; wr *= m;
                            break;
                        }
                        case StGate4: {
                            const float ph = std::fmod(u * 4.0f, 1.0f);
                            const float g = ph < 0.5f ? 1.0f : 0.0f;
                            stG4 += std::clamp(g - stG4, -slew, slew);
                            wl *= stG4; wr *= stG4;
                            break;
                        }
                        case StComb: {
                            const long cm = (long) combL.size() - 1;
                            const double D = sr / 196.0;
                            const float ol = readBuf(combL, combW, D), orr = readBuf(combR, combW, D);
                            combL[(size_t) (combW & cm)] = wl + 0.78f * ol; combR[(size_t) (combW & cm)] = wr + 0.78f * orr;
                            ++combW;
                            wl = 0.5f * (wl + ol); wr = 0.5f * (wr + orr);
                            break;
                        }
                        default: break;   // eco: ya sumado en la lectura
                    }
                    if (stPostType != StEcho) { yl += (wl - yl) * stPost; yr += (wr - yr) * stPost; }
                }
            }
            // p-locks de pan y nivel
            const float pT = (stepsOn && prm.spans && prm.spans[si] > -999) ? std::clamp(prm.spans[si], -100, 100) * 0.01f : 0.0f;
            const float vT = (stepsOn && prm.slvls && prm.slvls[si] >= 0) ? std::clamp(prm.slvls[si], 0, 100) * 0.01f : 1.0f;
            lkPan += std::clamp(pT - lkPan, -slew, slew);
            lkLvl += std::clamp(vT - lkLvl, -slew, slew);
            if (std::abs(lkPan) > 1e-4f) {
                const float ang = (lkPan + 1.0f) * 0.78539816f;
                yl *= fcos(ang) * 1.4142135f; yr *= fsin(ang) * 1.4142135f;
            }
            if (lkLvl != 1.0f) { yl *= lkLvl; yr *= lkLvl; }
        }
        // lo-fi: reduccion de muestreo y de bits
        {
            const float a = std::max(prm.lofi, stLofi);
            if (a > 0.001f) {
                lfCount += 1.0f;
                if (lfCount >= 1.0f + a * 15.0f) { lfCount = 0.0f; lfHold[0] = yl; lfHold[1] = yr; }
                if (a != lfLast) { lfLast = a; lfQ = std::exp2(-(15.0f - a * 12.0f)); }
                const float q = lfQ;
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
                const float lfo = 0.5f - 0.5f * fcos((float) (2.0 * M_PI * ph));
                if (prm.tremPan) {
                    const float ang = (0.5f + (lfo - 0.5f) * prm.tremDepth) * 1.5707963f;
                    yl *= fcos(ang) * 1.4142135f; yr *= fsin(ang) * 1.4142135f;
                } else { const float g = 1.0f - prm.tremDepth * lfo; yl *= g; yr *= g; }
            }
        } else slGain = 1.0f;
        // compresor de un mando
        if (prm.comp > 0.001f) {
            const float x = std::max(std::abs(yl), std::abs(yr));
            compEnv = x > compEnv ? atkC * compEnv + (1.0f - atkC) * x : relC * compEnv + (1.0f - relC) * x;
            // la curva de ganancia se recalcula cada 8 muestras; el envolvente y el suavizado, en cada una
            if (--compCnt <= 0) {
                compCnt = 8;
                const float thrDb = -6.0f - 30.0f * prm.comp, ratio = 2.0f + 6.0f * prm.comp;
                const float eDb = 20.0f * std::log10(std::max(1e-6f, compEnv));
                const float over = std::max(0.0f, eDb - thrDb);
                const float grDb = over * (1.0f - 1.0f / ratio);
                const float mkDb = -thrDb * (1.0f - 1.0f / ratio) * 0.5f;
                compT = std::pow(10.0f, (mkDb - grDb) / 20.0f);
            }
            compGain += (compT - compGain) * 0.01f;
            yl *= compGain; yr *= compGain;
        } else compGain = 1.0f;
        // ancho estereo (M/S)
        if (std::abs(prm.width - 1.0f) > 0.001f) {
            const float m = 0.5f * (yl + yr), sd = 0.5f * (yl - yr) * std::clamp(prm.width, 0.0f, 2.0f);
            yl = m + sd; yr = m - sd;
        }
        // congelar: granos sobre los ultimos 250 ms
        {
            const float fT = prm.freeze && fzLen > 0 ? 1.0f : 0.0f;
            fzGain += std::clamp(fT - fzGain, -slew * 0.07f, slew * 0.07f);
            if (fzGain > 0.0f && fzLen > 0) {
                float gl = 0.0f, gr = 0.0f;
                for (auto& gr0 : grains) {
                    if (gr0.len <= 0) continue;
                    const float wnd = 0.5f - 0.5f * fcos(6.2831853f * (float) gr0.t / (float) gr0.len);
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
