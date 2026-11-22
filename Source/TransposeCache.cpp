#include "TransposeCache.h"
#include "rubberband/RubberBandStretcher.h"
#include <chrono>
#include <cmath>
#include <algorithm>

using RubberBand::RubberBandStretcher;

namespace lareira {

int RbConfig::flags(bool realtime) const
{
    using R = RubberBandStretcher;
    int o = realtime ? R::OptionProcessRealTime : R::OptionProcessOffline;
    o |= engine == 1 ? R::OptionEngineFaster : R::OptionEngineFiner;
    o |= window == 1 ? R::OptionWindowShort : (window == 2 ? R::OptionWindowLong : R::OptionWindowStandard);
    o |= transients == 1 ? R::OptionTransientsMixed : (transients == 2 ? R::OptionTransientsSmooth : R::OptionTransientsCrisp);
    o |= detector == 1 ? R::OptionDetectorPercussive : (detector == 2 ? R::OptionDetectorSoft : R::OptionDetectorCompound);
    o |= phase == 1 ? R::OptionPhaseIndependent : R::OptionPhaseLaminar;
    o |= smoothing == 1 ? R::OptionSmoothingOn : R::OptionSmoothingOff;
    if (realtime) o |= pitch == 1 ? R::OptionPitchHighQuality : (pitch == 2 ? R::OptionPitchHighSpeed : R::OptionPitchHighConsistency);
    o |= channels == 1 ? R::OptionChannelsApart : R::OptionChannelsTogether;
    o |= (formants || std::abs(formantSemis) > 0.01f) ? R::OptionFormantPreserved : R::OptionFormantShifted;
    o |= R::OptionThreadingNever;
    return o;
}

double RbConfig::formantScale() const
{
    return std::abs(formantSemis) > 0.01f ? std::pow(2.0, formantSemis / 12.0) : 0.0;
}

CacheBank::CacheBank()
{
    for (auto& s : slots) s.store(nullptr);
}

CacheBank::~CacheBank()
{
    for (auto& s : slots) s.store(nullptr);
}

void CacheBank::publish(uint64_t key, long len, bool stable)
{
    pubLen.store(len, std::memory_order_relaxed);
    pubStable.store(stable, std::memory_order_relaxed);
    pubKey.store(key, std::memory_order_release);
}

const CacheBuf* CacheBank::get(int semis) const
{
    if (semis < -kMaxS || semis > kMaxS || semis == 0) return nullptr;
    const uint64_t k = pubKey.load(std::memory_order_acquire);
    if (k == 0 || slotKey.load(std::memory_order_acquire) != k) return nullptr;
    const CacheBuf* b = slots[(size_t) (semis + kMaxS)].load(std::memory_order_acquire);
    if (!b || b->len != pubLen.load(std::memory_order_relaxed)) return nullptr;
    return b;
}

bool CacheBank::readyFor(int semis) const
{
    return get(semis) != nullptr;
}

void CacheBank::request(int semis)
{
    if (semis < -kMaxS || semis > kMaxS || semis == 0) return;
    const int b = semis + kMaxS;
    if (b < 64) reqLo.fetch_or(1ull << b, std::memory_order_relaxed);
    else reqHi.fetch_or(1ull << (b - 64), std::memory_order_relaxed);
}

void CacheBank::retireAll()
{
    const uint64_t stamp = blockCounter.load(std::memory_order_acquire);
    for (auto& s : slots) s.store(nullptr, std::memory_order_release);
    for (auto& o : owned) retired.push_back({ std::move(o), stamp });
    owned.clear();
    readyN.store(0);
}

void CacheBank::collect(bool force)
{
    // libera buffers que el hilo de audio ya no puede estar leyendo
    static thread_local uint64_t lastSeen = 0;
    static thread_local auto lastChange = std::chrono::steady_clock::now();
    const uint64_t now = blockCounter.load(std::memory_order_acquire);
    const auto t = std::chrono::steady_clock::now();
    if (now != lastSeen) { lastSeen = now; lastChange = t; }
    const bool audioIdle = (t - lastChange) > std::chrono::milliseconds(300);
    retired.erase(std::remove_if(retired.begin(), retired.end(), [&](const Retired& r) {
        return force || audioIdle || now >= r.stamp + 3;
    }), retired.end());
}

void CacheBank::clearAll()
{
    slotKey.store(0);
    for (auto& s : slots) s.store(nullptr);
    owned.clear();
    retired.clear();
    readyN.store(0);
    srcKey = 0;
}

bool CacheBank::renderOne(int semis, double sr)
{
    const long len = srcLen;
    const long P = std::min<long>(len, (long) (0.25 * sr));
    const long total = len + 2 * P;
    std::vector<float> inL((size_t) total), inR((size_t) total);
    for (long i = 0; i < total; ++i) {
        long idx = (i - P) % len; if (idx < 0) idx += len;
        inL[(size_t) i] = srcL[(size_t) idx];
        inR[(size_t) i] = srcR[(size_t) idx];
    }

    const RbConfig rc = config();
    RubberBandStretcher rb((size_t) sr, 2, rc.flags(false), 1.0, std::pow(2.0, semis / 12.0));
    if (rc.formantScale() > 0.0) rb.setFormantScale(rc.formantScale());
    const size_t chunk = 16384;
    rb.setExpectedInputDuration((size_t) total);
    rb.setMaxProcessSize(chunk);

    auto aborted = [&] { return pubKey.load(std::memory_order_acquire) != srcKey; };

    for (long pos = 0; pos < total; pos += (long) chunk) {
        const size_t n = (size_t) std::min<long>((long) chunk, total - pos);
        const float* ptr[2] = { inL.data() + pos, inR.data() + pos };
        rb.study(ptr, n, pos + (long) n >= total);
        if (aborted()) return false;
    }
    std::vector<float> outL((size_t) total + 16384, 0.0f), outR((size_t) total + 16384, 0.0f);
    long got = 0;
    auto drain = [&] {
        long av;
        while ((av = (long) rb.available()) > 0) {
            const long room = (long) outL.size() - got;
            if (room <= 0) { std::vector<float> d((size_t) av); float* dp[2] = { d.data(), d.data() }; rb.retrieve(dp, (size_t) av); continue; }
            const long take = std::min(av, room);
            float* op[2] = { outL.data() + got, outR.data() + got };
            rb.retrieve(op, (size_t) take);
            got += take;
        }
    };
    for (long pos = 0; pos < total; pos += (long) chunk) {
        const size_t n = (size_t) std::min<long>((long) chunk, total - pos);
        const float* ptr[2] = { inL.data() + pos, inR.data() + pos };
        rb.process(ptr, n, pos + (long) n >= total);
        drain();
        if (aborted()) return false;
    }
    drain();

    auto buf = std::make_unique<CacheBuf>();
    buf->len = len;
    buf->semis = semis;
    buf->L.resize((size_t) len);
    buf->R.resize((size_t) len);
    // cuerpo del loop y cierre de la costura con la continuacion tras el final
    const long xf = std::max<long>(1, std::min<long>(len / 4, (long) (0.010 * sr)));
    for (long i = 0; i < len; ++i) {
        float l = outL[(size_t) (P + i)], r = outR[(size_t) (P + i)];
        if (i < xf) {
            const float a = std::sin(1.5707963f * (float) i / (float) xf);
            const float b = std::cos(1.5707963f * (float) i / (float) xf);
            l = l * a + outL[(size_t) (P + len + i)] * b;
            r = r * a + outR[(size_t) (P + len + i)] * b;
        }
        buf->L[(size_t) i] = l;
        buf->R[(size_t) i] = r;
    }
    if (aborted()) return false;

    const size_t slot = (size_t) (semis + kMaxS);
    // si ya habia una version (no deberia), retirarla
    if (auto* old = slots[slot].load()) {
        for (auto it = owned.begin(); it != owned.end(); ++it)
            if (it->get() == old) { retired.push_back({ std::move(*it), blockCounter.load() }); owned.erase(it); break; }
    }
    slots[slot].store(buf.get(), std::memory_order_release);
    owned.push_back(std::move(buf));
    readyN.store((int) owned.size());
    return true;
}

bool CacheBank::work(double sr, int range, long maxVersions)
{
    collect(false);
    const uint64_t key = pubKey.load(std::memory_order_acquire);
    const long len = pubLen.load();
    if (!pubStable.load() || key == 0 || len <= 64) return false;

    if (key != srcKey) {
        // contenido nuevo: invalidar y copiar el loop
        slotKey.store(0, std::memory_order_release);
        retireAll();
        srcL.assign((size_t) len, 0.0f);
        srcR.assign((size_t) len, 0.0f);
        const LoopUnit* u = unit.load();
        if (!u) return false;
        reading.store(u);
        if (unit.load() == u) u->readRange(srcL.data(), srcR.data(), len, 0, 1);
        reading.store(nullptr);
        if (pubKey.load(std::memory_order_acquire) != key) { srcKey = 0; return true; }
        srcKey = key;
        srcLen = len;
        slotKey.store(key, std::memory_order_release);
        return true;
    }

    // elegir la siguiente transposicion: pedidas primero, luego por cercania
    range = std::min(range, kMaxS);
    int pick = -999;
    bool requested = false;
    const uint64_t lo = reqLo.load(), hi = reqHi.load();
    for (int b = 0; b < kN && pick == -999; ++b) {
        const bool bit = b < 64 ? ((lo >> b) & 1ull) : ((hi >> (b - 64)) & 1ull);
        if (!bit) continue;
        const int s = b - kMaxS;
        if (std::abs(s) > range || slots[(size_t) b].load()) {
            if (b < 64) reqLo.fetch_and(~(1ull << b)); else reqHi.fetch_and(~(1ull << (b - 64)));
            continue;
        }
        pick = s; requested = true;
    }
    if (pick == -999 && (long) owned.size() < maxVersions) {
        for (int d = 1; d <= range && pick == -999; ++d) {
            if (!slots[(size_t) (d + kMaxS)].load()) pick = d;
            else if (!slots[(size_t) (-d + kMaxS)].load()) pick = -d;
        }
    }
    if (pick == -999) return false;

    if (requested && (long) owned.size() >= maxVersions && !owned.empty()) {
        // sin sitio: expulsar la version mas lejana de 0
        size_t far = 0;
        for (size_t i = 1; i < owned.size(); ++i)
            if (std::abs(owned[i]->semis) > std::abs(owned[far]->semis)) far = i;
        slots[(size_t) (owned[far]->semis + kMaxS)].store(nullptr, std::memory_order_release);
        retired.push_back({ std::move(owned[far]), blockCounter.load() });
        owned.erase(owned.begin() + (long) far);
        readyN.store((int) owned.size());
    }

    rendering.store(pick);
    const bool ok = renderOne(pick, sr);
    rendering.store(-999);
    if (ok && requested) {
        const int b = pick + kMaxS;
        if (b < 64) reqLo.fetch_and(~(1ull << b)); else reqHi.fetch_and(~(1ull << (b - 64)));
    }
    return true;
}

// ---------------- hilo ----------------

void RenderThread::start(std::vector<CacheBank*> banks, double sampleRate)
{
    stop();
    work = std::move(banks);
    sr = sampleRate;
    quit = false;
    th = std::thread([this] { run(); });
}

void RenderThread::stop()
{
    quit = true;
    if (th.joinable()) th.join();
}

void RenderThread::run()
{
    while (!quit.load()) {
        bool did = false;
        for (auto& w : work) {
            if (quit.load()) break;
            const long len = std::max<long>(1, w->publishedLen());
            const long maxV = std::max<long>(1, budgetA.load() / (len * 2L * (long) sizeof(float)));
            did |= w->work(sr, rangeA.load(), maxV);
        }
        if (!did) std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

} // namespace lareira
