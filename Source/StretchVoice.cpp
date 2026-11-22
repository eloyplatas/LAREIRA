#include "StretchVoice.h"
#include "rubberband/RubberBandStretcher.h"
#include <cmath>
#include <cstring>
#include <algorithm>

using RubberBand::RubberBandStretcher;

namespace lareira {

static constexpr int kChunk = 4096;
static constexpr long kReadyAvail = 256;

StretchVoice::StretchVoice() = default;
StretchVoice::~StretchVoice() = default;

double StretchVoice::wrapd(double p, double len)
{
    if (len <= 0) return 0.0;
    p = std::fmod(p, len);
    return p < 0 ? p + len : p;
}

void StretchVoice::prepare(double sampleRate, int maxBlk, const RbConfig& cfg)
{
    sr = sampleRate;
    maxBlock = std::max(1, maxBlk);
    formants = cfg.formants; formantSemis = cfg.formantSemis;
    const int opts = cfg.flags(true);
    for (auto& s : st) {
        s.rb = std::make_unique<RubberBandStretcher>((size_t) sampleRate, 2, opts, 1.0, 1.0);
        s.rb->setMaxProcessSize(kChunk);
        if (cfg.formantScale() > 0.0) s.rb->setFormantScale(cfg.formantScale());
        s.mode = Stream::Idle;
        s.gain = s.gainTarget = 0.0f;
    }
    // entrada necesaria hasta tener salida (peor caso razonable: estirar x0.5 y transponer)
    {
        RubberBandStretcher cal((size_t) sampleRate, 2, opts, 2.0, 1.5);
        cal.setMaxProcessSize(kChunk);
        std::vector<float> z(512, 0.0f), dump(kChunk, 0.0f);
        float* in[2] = { z.data(), z.data() };
        float* out[2] = { dump.data(), dump.data() };
        long fed = 0, drop = (long) cal.getStartDelay();
        while (fed < 1 << 20) {
            if (drop > 0 && cal.available() > 0) {
                const long d = std::min<long>(drop, std::min<long>((long) cal.available(), kChunk));
                cal.retrieve(out, (size_t) d); drop -= d; continue;
            }
            if (drop == 0 && (long) cal.available() >= kReadyAvail) break;
            cal.process(in, 512, false); fed += 512;
        }
        primeNeed = fed + 1024;
    }
    xfStep = (float) (1.0 / (0.015 * sampleRate));
    const size_t big = (size_t) std::max(kChunk, 8 * maxBlock) + 64;
    fl.assign(big, 0.0f); fr.assign(big, 0.0f);
    tl.assign(big, 0.0f); tr.assign(big, 0.0f);
    vl.assign(big, 0.0f); vr.assign(big, 0.0f);
    ol.assign(big, 0.0f); orr.assign(big, 0.0f);
    reset();
}

void StretchVoice::setFormants(bool on, float semis)
{
    if (on == formants && semis == formantSemis) return;
    formants = on; formantSemis = semis;
    const bool pres = on || std::fabs(semis) > 0.01f;
    const double sc = std::fabs(semis) > 0.01f ? std::pow(2.0, semis / 12.0) : 0.0;
    for (auto& s : st)
        if (s.rb) {
            s.rb->setFormantOption(pres ? RubberBandStretcher::OptionFormantPreserved
                                        : RubberBandStretcher::OptionFormantShifted);
            s.rb->setFormantScale(sc);
        }
}

void StretchVoice::reset()
{
    for (auto& s : st) { s.mode = Stream::Idle; s.gain = s.gainTarget = 0.0f; }
    wStream = 0.0f;
    sGain = 1.0f;
}

bool StretchVoice::streaming() const
{
    return (st[0].mode == Stream::Ready && st[0].gain > 0.0f) || (st[1].mode == Stream::Ready && st[1].gain > 0.0f);
}

void StretchVoice::feed(Stream& s, const LoopUnit& u, long count)
{
    float* ptr[2];
    while (count > 0) {
        const long c = std::min<long>(count, kChunk);
        s.fin = u.readRange(fl.data(), fr.data(), c, s.fin, s.dir);
        ptr[0] = fl.data(); ptr[1] = fr.data();
        s.rb->process(ptr, (size_t) c, false);
        count -= c;
    }
}

void StretchVoice::apply(Stream& s, double factor, float pitch)
{
    if (std::abs(factor - s.ratio) > 1e-9) { s.rb->setTimeRatio(1.0 / factor); s.ratio = factor; }
    if (std::abs(pitch - s.pitch) > 1e-5f) { s.rb->setPitchScale(std::pow(2.0, pitch / 12.0)); s.pitch = pitch; }
}

void StretchVoice::startPriming(Stream& s, const LoopUnit& u, long len, int dir, double ps, double factor, float pitch)
{
    s.rb->reset();
    s.ratio = factor; s.pitch = pitch;
    s.rb->setTimeRatio(1.0 / factor);
    s.rb->setPitchScale(std::pow(2.0, pitch / 12.0));
    s.mode = Stream::Priming;
    s.dir = dir; s.len = len;
    s.ps = ps;
    const long pad = (long) s.rb->getPreferredStartPad();
    s.fin = (long) std::lround(wrapd(ps - (double) dir * pad, (double) len));
    s.toDrop = (long) s.rb->getStartDelay();
    s.primed = false;
    s.gain = s.gainTarget = 0.0f;
    (void) u;
}

void StretchVoice::process(const LoopUnit& u, long len, int dir, double q, double factor, float pitch,
                           float stateGain, float* L, float* R, int n)
{
    factor = std::max(0.05, std::min(8.0, factor));
    const double Ld = (double) len;
    // ---- lector de reserva: varispeed sincronizado (siempre listo) ----
    {
        const double span = factor * n + 4.0;
        const long first = (long) std::floor(q) - (dir > 0 ? 1 : (long) std::ceil(span));
        const long cnt = std::min<long>((long) fl.size() - 8, (long) std::ceil(span) + 4);
        u.readRange(vl.data(), vr.data(), cnt, (long) std::lround(wrapd((double) first, Ld)), 1);
        for (int j = 0; j < n; ++j) {
            const double p = q + dir * factor * j;
            double rel = p - (double) first;
            // las lecturas son hacia delante desde 'first'
            if (rel < 1.0) rel = 1.0;
            if (rel > (double) cnt - 3) rel = (double) cnt - 3;
            const long i0 = (long) std::floor(rel);
            const float t = (float) (rel - i0);
            auto herm = [t](const float* x, long i) {
                const float xm1 = x[i - 1], x0 = x[i], x1 = x[i + 1], x2 = x[i + 2];
                const float c1 = 0.5f * (x1 - xm1);
                const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
                const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
                return ((c3 * t + c2) * t + c1) * t + x0;
            };
            L[j] = herm(vl.data(), i0);
            R[j] = herm(vr.data(), i0);
        }
    }

    // ---- streams del stretcher ----
    Stream& c = st[cur];
    Stream& o = st[1 - cur];
    for (auto& s : st) {
        if (s.mode == Stream::Idle) continue;
        if (s.len != len || s.dir != dir) { s.mode = Stream::Idle; s.gain = s.gainTarget = 0.0f; continue; }
        if (s.mode == Stream::Ready) {
            double d = std::fabs(s.mapped - q);
            d = std::min(d, Ld - d);
            if (d > 0.03 * sr) { s.gainTarget = 0.0f; s.mode = (s.gain > 0.0f) ? Stream::Ready : Stream::Idle; s.mapped = -1e12; }
        }
    }
    const bool curOk = c.mode == Stream::Ready && c.mapped > -1e11;
    const bool priming = o.mode == Stream::Priming || c.mode == Stream::Priming;
    const long F = std::max<long>(2048, (long) (4.0 * n * std::max(1.0, factor)));
    const long blocks = (long) std::ceil((double) primeNeed * std::max(1.0, factor) / (double) F);
    const long leadOut = (blocks + 2) * (long) std::max(n, hostBlock);
    if (!curOk && !priming && leadOut * factor < Ld) {
        Stream& slot = (c.mode == Stream::Ready) ? o : c;
        startPriming(slot, u, len, dir, wrapd(q + dir * factor * (double) leadOut, Ld), factor, pitch);
    }
    if (curOk) { apply(c, factor, pitch); c.gainTarget = 1.0f; }

    // priming con presupuesto por bloque
    for (auto& s : st) {
        if (s.mode != Stream::Priming || s.primed) continue;
        apply(s, factor, pitch);
        long budget = F;
        int guard = 0;
        while (guard++ < 256) {
            if (s.toDrop > 0 && s.rb->available() > 0) {
                const long d = std::min<long>(s.toDrop, std::min<long>((long) s.rb->available(), (long) tl.size()));
                float* ptr[2] = { tl.data(), tr.data() };
                s.rb->retrieve(ptr, (size_t) d);
                s.toDrop -= d;
                continue;
            }
            if (s.toDrop == 0 && (long) s.rb->available() >= kReadyAvail) { s.primed = true; break; }
            if (budget <= 0) break;
            long req = std::min(std::max<long>((long) s.rb->getSamplesRequired(), 256), budget);
            feed(s, u, req);
            budget -= req;
        }
    }

    // mezcla del stretcher
    std::fill(tl.begin(), tl.begin() + n, 0.0f);
    std::fill(tr.begin(), tr.begin() + n, 0.0f);
    bool any = false;
    for (int i = 0; i < 2; ++i) {
        Stream& s = st[i];
        int k = 0;
        if (s.mode == Stream::Priming && s.primed) {
            const double dist = wrapd((s.ps - q) * dir, Ld) / factor;   // muestras de salida
            if (dist < n) {
                k = (int) std::floor(dist);
                s.mode = Stream::Ready;
                s.mapped = s.ps;
                s.gainTarget = 1.0f;
                s.gain = 0.0f;
                if (st[1 - i].mode == Stream::Ready) st[1 - i].gainTarget = 0.0f;
                cur = i;
            } else if (dist * factor > Ld - 4.0 * n * factor) {
                s.mode = Stream::Idle;      // nos hemos pasado: se reintenta en el siguiente bloque
                continue;
            } else continue;
        }
        if (s.mode != Stream::Ready) continue;
        if (s.gain <= 0.0f && s.gainTarget <= 0.0f) { s.mode = Stream::Idle; continue; }
        float* ptr[2];
        long got = k;
        int guard = 0;
        std::fill(ol.begin(), ol.begin() + n, 0.0f);
        std::fill(orr.begin(), orr.begin() + n, 0.0f);
        while (got < n && guard++ < 64) {
            const long av = (long) s.rb->available();
            if (av <= 0) { feed(s, u, std::max<long>((long) s.rb->getSamplesRequired(), 256)); continue; }
            const long take = std::min<long>(av, n - got);
            ptr[0] = ol.data() + got; ptr[1] = orr.data() + got;
            s.rb->retrieve(ptr, (size_t) take);
            got += take;
        }
        s.mapped = wrapd(s.mapped + dir * factor * (double) (n - k), Ld);
        float g = s.gain;
        for (int j = k; j < n; ++j) {
            if (g < s.gainTarget) g = std::min(s.gainTarget, g + xfStep);
            else if (g > s.gainTarget) g = std::max(s.gainTarget, g - xfStep);
            const float ge = std::sin(g * 1.5707963f);
            tl[(size_t) j] += ol[(size_t) j] * ge;
            tr[(size_t) j] += orr[(size_t) j] * ge;
        }
        s.gain = g;
        any = true;
    }

    // reserva <-> stretcher, y estado (mute)
    const float wT = any ? 1.0f : 0.0f;
    float w = wStream, sg = sGain;
    for (int j = 0; j < n; ++j) {
        if (w < wT) w = std::min(wT, w + xfStep); else if (w > wT) w = std::max(wT, w - xfStep);
        if (sg < stateGain) sg = std::min(stateGain, sg + xfStep * 0.5f); else if (sg > stateGain) sg = std::max(stateGain, sg - xfStep * 0.5f);
        const float a = std::cos(w * 1.5707963f), b = std::sin(w * 1.5707963f);
        L[j] = (L[j] * a + tl[(size_t) j] * b) * sg;
        R[j] = (R[j] * a + tr[(size_t) j] * b) * sg;
    }
    wStream = w; sGain = sg;
}

// ---------------------------------------------------------------------

bool stretchOffline(const float* L, const float* R, long n, long target, double sr, bool circular,
                    std::vector<float>& outL, std::vector<float>& outR)
{
    if (n <= 16 || target <= 16) return false;
    const double ratio = (double) target / (double) n;
    const long P = circular ? std::min<long>(n, (long) (0.25 * sr)) : 0;
    const long total = n + 2 * P;
    std::vector<float> inL((size_t) total), inR((size_t) total);
    for (long i = 0; i < total; ++i) {
        long k = i - P;
        if (circular) { k %= n; if (k < 0) k += n; }
        else k = std::max(0L, std::min(n - 1, k));
        inL[(size_t) i] = L[k]; inR[(size_t) i] = R[k];
    }
    RubberBandStretcher rb((size_t) sr, 2,
        RubberBandStretcher::OptionProcessOffline | RubberBandStretcher::OptionEngineFiner, ratio, 1.0);
    const size_t chunk = 16384;
    rb.setExpectedInputDuration((size_t) total);
    rb.setMaxProcessSize(chunk);
    for (long pos = 0; pos < total; pos += (long) chunk) {
        const size_t c = (size_t) std::min<long>((long) chunk, total - pos);
        const float* ptr[2] = { inL.data() + pos, inR.data() + pos };
        rb.study(ptr, c, pos + (long) c >= total);
    }
    const long outTotal = (long) std::ceil(total * ratio) + 16384;
    std::vector<float> oL((size_t) outTotal, 0.0f), oR((size_t) outTotal, 0.0f);
    long got = 0;
    auto drain = [&] {
        long av;
        while ((av = (long) rb.available()) > 0) {
            const long room = outTotal - got;
            if (room <= 0) { std::vector<float> d((size_t) av); float* dp[2] = { d.data(), d.data() }; rb.retrieve(dp, (size_t) av); continue; }
            const long take = std::min(av, room);
            float* op[2] = { oL.data() + got, oR.data() + got };
            rb.retrieve(op, (size_t) take);
            got += take;
        }
    };
    for (long pos = 0; pos < total; pos += (long) chunk) {
        const size_t c = (size_t) std::min<long>((long) chunk, total - pos);
        const float* ptr[2] = { inL.data() + pos, inR.data() + pos };
        rb.process(ptr, c, pos + (long) c >= total);
        drain();
    }
    drain();
    const long off = (long) std::lround(P * ratio);
    outL.assign((size_t) target, 0.0f);
    outR.assign((size_t) target, 0.0f);
    for (long i = 0; i < target; ++i) {
        const long k = off + i;
        if (k < got) { outL[(size_t) i] = oL[(size_t) k]; outR[(size_t) i] = oR[(size_t) k]; }
    }
    if (circular) {
        // cerrar la costura con la continuacion tras el final
        const long xf = std::max<long>(1, std::min<long>(target / 4, (long) (0.010 * sr)));
        for (long i = 0; i < xf; ++i) {
            const long k = off + target + i;
            if (k >= got) break;
            const float a = std::sin(1.5707963f * (float) i / (float) xf), b = std::cos(1.5707963f * (float) i / (float) xf);
            outL[(size_t) i] = outL[(size_t) i] * a + oL[(size_t) k] * b;
            outR[(size_t) i] = outR[(size_t) i] * a + oR[(size_t) k] * b;
        }
    }
    return true;
}

} // namespace lareira
