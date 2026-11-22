#include "PitchVoice.h"
#include "rubberband/RubberBandStretcher.h"
#include <cmath>
#include <cstring>
#include <algorithm>

using RubberBand::RubberBandStretcher;

namespace lareira {

static constexpr int kFeedChunk = 4096;
static constexpr long kReadyAvail = 256;

PitchVoice::PitchVoice() = default;
PitchVoice::~PitchVoice() = default;

long PitchVoice::wrap(long p, unsigned long len)
{
    if (len == 0) return 0;
    const long L = (long) len;
    p %= L;
    return p < 0 ? p + L : p;
}

void PitchVoice::prepare(double sampleRate, int maxBlk, const RbConfig& cfg)
{
    sr = sampleRate;
    maxBlock = std::max(1, maxBlk);
    rcfg = cfg;
    formants = cfg.formants; formantSemis = cfg.formantSemis;
    const int opts = cfg.flags(true);
    for (auto& s : st) {
        s.rb = std::make_unique<RubberBandStretcher>((size_t) sampleRate, 2, opts, 1.0, 1.0);
        s.rb->setMaxProcessSize(kFeedChunk);
        if (cfg.formantScale() > 0.0) s.rb->setFormantScale(cfg.formantScale());
        s.mode = Stream::Idle;
        s.gain = s.gainTarget = 0.0f;
    }
    pad = (int) st[0].rb->getPreferredStartPad();
    delay = (int) st[0].rb->getStartDelay();

    // calibrar cuanta entrada hace falta hasta tener salida util tras el priming
    {
        RubberBandStretcher cal((size_t) sampleRate, 2, opts, 1.0, 1.0);
        cal.setMaxProcessSize(kFeedChunk);
        cal.setPitchScale(1.5);
        std::vector<float> z(512, 0.0f), dump(kFeedChunk, 0.0f);
        float* in[2] = { z.data(), z.data() };
        float* out[2] = { dump.data(), dump.data() };
        long fed = 0, drop = delay;
        while (fed < 1 << 20) {
            if (drop > 0 && cal.available() > 0) {
                long d = std::min<long>(drop, std::min<long>((long) cal.available(), kFeedChunk));
                cal.retrieve(out, (size_t) d); drop -= d; continue;
            }
            if (drop == 0 && (long) cal.available() >= kReadyAvail) break;
            cal.process(in, 512, false); fed += 512;
        }
        primeNeed = fed + 512;
    }
    xfStep = (float) (1.0 / (0.015 * sampleRate));   // crossfades de 15 ms
    const size_t big = (size_t) std::max(kFeedChunk, maxBlock) + 16;
    fl.assign(big, 0.0f); fr.assign(big, 0.0f);
    tl.assign(big, 0.0f); tr.assign(big, 0.0f);
    ml.assign((size_t) maxBlock + 16, 0.0f); mr.assign((size_t) maxBlock + 16, 0.0f);
    wPitch = 0.0f;
    activeSemis = 0;
    cur = 0;
}

void PitchVoice::reset()
{
    for (auto& s : st) { s.mode = Stream::Idle; s.gain = s.gainTarget = 0.0f; }
    csActive = false; csGain = csTarget = 0.0f;
    wPitch = 0.0f;
    activeSemis = 0;
}

bool PitchVoice::isPriming() const
{
    return st[0].mode == Stream::Priming || st[1].mode == Stream::Priming;
}

void PitchVoice::feed(Stream& s, const LoopView& v, long count)
{
    float* ptr[2];
    while (count > 0) {
        const long c = std::min<long>(count, kFeedChunk);
        s.fin = v.unit->readRange(fl.data(), fr.data(), c, s.fin, s.dir);
        ptr[0] = fl.data(); ptr[1] = fr.data();
        s.rb->process(ptr, (size_t) c, false);
        count -= c;
    }
}

long PitchVoice::retrieveInto(Stream& s, float* L, float* R, long count)
{
    float* ptr[2] = { L, R };
    long got = 0;
    int guard = 0;
    while (got < count && guard++ < 64) {
        long avail = (long) s.rb->available();
        if (avail <= 0) {
            long req = (long) s.rb->getSamplesRequired();
            feed(s, *curView, std::max<long>(req, 256));
            continue;
        }
        const long take = std::min(avail, count - got);
        ptr[0] = L + got; ptr[1] = R + got;
        s.rb->retrieve(ptr, (size_t) take);
        got += take;
    }
    if (got < count) {
        std::memset(L + got, 0, sizeof(float) * (size_t) (count - got));
        std::memset(R + got, 0, sizeof(float) * (size_t) (count - got));
    }
    return got;
}

void PitchVoice::startPriming(Stream& s, const LoopView& v, int semis, long ps)
{
    s.rb->reset();
    s.rb->setPitchScale(std::pow(2.0, semis / 12.0));
    s.mode = Stream::Priming;
    s.semis = semis;
    s.dir = v.rate < 0.0f ? -1 : 1;
    s.len = v.length;
    s.start = v.start;
    s.ps = ps;
    // pad y retardo dependen de la escala de pitch: pedirlos ya fijada
    const long spad = (long) s.rb->getPreferredStartPad();
    s.fin = wrap(ps - (long) s.dir * spad, v.length);
    s.toFeed = 1;   // 1 = alimentando; 0 = listo para arrancar
    s.toDrop = (long) s.rb->getStartDelay();
    s.gain = s.gainTarget = 0.0f;
}

void PitchVoice::setFormants(bool on, float semis)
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

void PitchVoice::process(const LoopView& v, float* coreL, float* coreR, int n, int semis,
                         const CacheBank* bank, float bend, float glideMs)
{
    curView = &v;
    const int stt = v.state;
    const bool stateOk = stt == StPlaying || stt == StOverdubbing || stt == StReplacing
                      || stt == StSubstitute || stt == StOneShot || stt == StMuted
                      || stt == StPaused;
    const bool pitchable = v.valid && v.unit && stateOk && v.length > (unsigned long) 64
                        && std::fabs(std::fabs(v.rate) - 1.0f) < 1e-4f;
    const int dir = v.rate < 0.0f ? -1 : 1;
    const long P0 = pitchable ? wrap((long) std::floor(std::fmod(v.pos, (double) v.length)), v.length) : 0;
    // modo continuo (glide / pitch bend): un unico stretcher cuya escala se mueve
    const bool cont = pitchable && (bend != 0.0f || glideMs > 0.0f);
    const float P = (float) semis + bend;
    {
        Stream& c0 = st[cur];
        if (cont && c0.mode == Stream::Ready && c0.len == v.length && c0.dir == dir && c0.fout == P0) {
            float step = 1000.0f;
            if (glideMs > 0.0f) step = std::max(0.02f, std::abs(P - glideFrom)) * (float) n / (glideMs * 0.001f * (float) sr);
            if (std::abs(P - glideTo) > 1e-4f) { glideFrom = contPitch; glideTo = P; }
            if (contPitch < P) contPitch = std::min(P, contPitch + step);
            else if (contPitch > P) contPitch = std::max(P, contPitch - step);
            if (std::abs(contPitch - appliedPitch) > 1e-4f) {
                c0.rb->setPitchScale(std::pow(2.0, contPitch / 12.0));
                appliedPitch = contPitch;
            }
            c0.semis = (int) std::lround(contPitch);
        } else if (!cont) {
            contPitch = (c0.mode == Stream::Ready) ? (float) c0.semis : 0.0f;
            appliedPitch = contPitch; glideFrom = glideTo = contPitch;
        }
    }
    const bool contReady = cont && st[cur].mode == Stream::Ready;
    const bool want = pitchable && (semis != 0 || bend != 0.0f || (contReady && std::abs(contPitch) > 1e-3f));
    if (cont && !contReady) semis = (int) std::lround(P);   // arrancar el stretcher en el semitono entero

    // invalidar streams que ya no encajan con el loop (undo, longitud, reverse...)
    for (auto& s : st) {
        if (s.mode == Stream::Idle) continue;
        if (!pitchable || s.len != v.length || s.dir != dir) {
            s.mode = Stream::Idle; s.gain = s.gainTarget = 0.0f;
        } else if (s.mode == Stream::Ready && s.fout != P0) {
            s.mode = Stream::Idle; s.gain = s.gainTarget = 0.0f;   // salto del cabezal
        }
    }

    // presupuesto de alimentacion por bloque durante el priming
    const long F = std::max<long>(1024, 2L * n);
    const long need = primeNeed;
    const long blocks = (need + F - 1) / F;
    const long lead = (blocks + 1) * (long) std::max(n, hostBlock);
    lastStartLatency = (int) lead;

    if (want) {
        Stream& c = st[cur];
        Stream& o = st[1 - cur];
        const bool curOk = c.mode == Stream::Ready && (contReady || c.semis == semis);
        const bool primingOk = (o.mode == Stream::Priming && o.semis == semis)
                            || (c.mode == Stream::Priming && c.semis == semis);
        if (!curOk && !primingOk && (unsigned long) lead < v.length) {
            Stream& slot = (c.mode == Stream::Ready) ? o : c;
            startPriming(slot, v, semis, wrap(P0 + dir * lead, v.length));
        }
        if (curOk) {
            c.gainTarget = 1.0f;
            if (o.mode == Stream::Ready) o.gainTarget = 0.0f;
            csTarget = 0.0f;                       // el stretcher ya manda: soltar la cache
        } else if (bank && dir == 1 && bank->get(semis)) {
            // la cache tiene esta transposicion: suena YA mientras el stretcher se prepara
            if (!csActive || csSemis != semis) {
                const bool sounding = (csActive && csGain > 0.0f)
                    || (c.mode == Stream::Ready && c.gain > 0.0f) || (o.mode == Stream::Ready && o.gain > 0.0f);
                csActive = true; csSemis = semis;
                csGain = sounding ? 0.0f : 1.0f;   // si no suena nada, el fundido lo hace wPitch
                csTarget = 1.0f;
                if (c.mode == Stream::Ready) c.gainTarget = 0.0f;
                if (o.mode == Stream::Ready) o.gainTarget = 0.0f;
            }
        }
    } else {
        for (auto& s : st) if (s.mode == Stream::Priming) s.mode = Stream::Idle;
        csTarget = 0.0f;
    }

    // avanzar el priming (con presupuesto F de muestras alimentadas por bloque)
    for (int i = 0; i < 2; ++i) {
        Stream& s = st[i];
        if (s.mode != Stream::Priming) continue;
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
            if (s.toDrop == 0 && (long) s.rb->available() >= kReadyAvail) { s.toFeed = 0; break; }
            if (budget <= 0) break;
            long req = std::max<long>((long) s.rb->getSamplesRequired(), 256);
            req = std::min(req, budget);
            feed(s, v, req);
            budget -= req;
        }
    }

    // mezcla transpuesta del bloque
    std::fill(ml.begin(), ml.begin() + n, 0.0f);
    std::fill(mr.begin(), mr.begin() + n, 0.0f);
    bool anyReady = false;

    for (int i = 0; i < 2; ++i) {
        Stream& s = st[i];
        int k = 0;
        if (s.mode == Stream::Priming && s.toFeed == 0 && s.toDrop == 0) {
            const long dist = wrap((s.ps - P0) * dir, v.length);
            if (dist < n) {
                // arranca dentro de este bloque, en la muestra k
                k = (int) dist;
                const bool otherSounding = (st[1 - i].mode == Stream::Ready && st[1 - i].gain > 0.0f)
                                        || (csActive && csGain > 0.0f);
                s.mode = Stream::Ready;
                s.fout = s.ps;
                contPitch = appliedPitch = glideFrom = glideTo = (float) s.semis;
                s.gainTarget = 1.0f;
                s.gain = otherSounding ? 0.0f : 1.0f;   // si no suena otro, el fundido lo hace wPitch
                if (otherSounding) st[1 - i].gainTarget = 0.0f;
                csTarget = 0.0f;                          // relevo cache -> stretcher
                cur = i;
            } else if (dist > (long) v.length - 4L * n) {
                // nos hemos pasado (no deberia ocurrir): reintentar
                startPriming(s, v, s.semis, wrap(P0 + dir * lead, v.length));
                continue;
            } else {
                continue;
            }
        }
        if (s.mode != Stream::Ready) continue;
        if (s.gain <= 0.0f && s.gainTarget <= 0.0f) { s.mode = Stream::Idle; continue; }

        const long cnt = n - k;
        std::memset(tl.data(), 0, sizeof(float) * (size_t) k);
        std::memset(tr.data(), 0, sizeof(float) * (size_t) k);
        retrieveInto(s, tl.data() + k, tr.data() + k, cnt);
        s.fout = wrap(s.fout + dir * cnt, v.length);

        float g = s.gain;
        for (int j = k; j < n; ++j) {
            if (g < s.gainTarget) g = std::min(s.gainTarget, g + xfStep);
            else if (g > s.gainTarget) g = std::max(s.gainTarget, g - xfStep);
            const float ge = std::sin(g * 1.5707963f);
            ml[(size_t) j] += tl[(size_t) j] * ge;
            mr[(size_t) j] += tr[(size_t) j] * ge;
        }
        s.gain = g;
        anyReady = true;
    }

    // salida desde la cache
    if (csActive) {
        const CacheBuf* b = (bank && dir == 1) ? bank->get(csSemis) : nullptr;
        if (!b || !pitchable) {
            csActive = false; csGain = 0.0f;     // invalidada (edicion del loop)
        } else {
            long p = P0;
            float g = csGain;
            for (int j = 0; j < n; ++j) {
                if (g < csTarget) g = std::min(csTarget, g + xfStep);
                else if (g > csTarget) g = std::max(csTarget, g - xfStep);
                const float ge = std::sin(g * 1.5707963f);
                ml[(size_t) j] += b->L[(size_t) p] * ge;
                mr[(size_t) j] += b->R[(size_t) p] * ge;
                if (++p >= b->len) p = 0;
            }
            csGain = g;
            if (csGain <= 0.0f && csTarget <= 0.0f) csActive = false;
            else anyReady = true;
        }
    }

    // via transpuesta frente a la salida del nucleo
    const float wTarget = (want && anyReady) ? 1.0f : 0.0f;
    if (wPitch == 0.0f && wTarget == 0.0f) {
        activeSemis = 0;
        for (auto& s : st) if (s.mode == Stream::Ready) s.mode = Stream::Idle;
        return;   // la salida del nucleo pasa tal cual
    }
    // el estado de mute/pausa lo marca el nucleo: seguimos su envolvente
    // escalando la via transpuesta por el estado
    const float stateGain = (stt == StMuted || stt == StPaused) ? 0.0f : 1.0f;
    float w = wPitch;
    float sgPrev = lastStateGain;
    for (int j = 0; j < n; ++j) {
        if (w < wTarget) w = std::min(wTarget, w + xfStep);
        else if (w > wTarget) w = std::max(wTarget, w - xfStep);
        if (sgPrev < stateGain) sgPrev = std::min(stateGain, sgPrev + xfStep * 0.5f);
        else if (sgPrev > stateGain) sgPrev = std::max(stateGain, sgPrev - xfStep * 0.5f);
        const float a = std::cos(w * 1.5707963f), b = std::sin(w * 1.5707963f) * sgPrev;
        coreL[j] = coreL[j] * a + ml[(size_t) j] * b;
        coreR[j] = coreR[j] * a + mr[(size_t) j] * b;
    }
    wPitch = w;
    lastStateGain = sgPrev;
    activeSemis = (want && anyReady) ? (contReady ? (int) std::lround(contPitch) : semis) : 0;
}

} // namespace lareira
#include <cstdio>
void lareira::PitchVoice::debug() const {
    for (int i=0;i<2;i++){ auto&s=st[i]; std::printf("[%d] mode=%d semis=%d toFeed=%ld toDrop=%ld ps=%ld fout=%ld avail=%d g=%.2f | ", i,(int)s.mode,s.semis,s.toFeed,s.toDrop,s.ps,s.fout,(int)s.rb->available(),s.gain);}
    std::printf("w=%.2f pad=%d delay=%d\n", wPitch,pad,delay);
}
