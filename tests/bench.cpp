// Pruebas de las funciones v0.8 de Lareira
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>
#include <vector>
#include <cmath>
#include <thread>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
using namespace lareira;

static int fails = 0;
static void check(bool ok, const char* what) { std::printf("  [%s] %s\n", ok ? " ok " : "FALLO", what); if (!ok) ++fails; }

struct PH : juce::AudioPlayHead {
    double bpm = 120.0, ppq = 0.0; bool playing = false;
    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo p; p.setBpm(bpm); p.setPpqPosition(ppq); p.setIsPlaying(playing);
        p.setTimeSignature(TimeSignature { 4, 4 }); return p;
    }
};

struct Rig {
    std::unique_ptr<juce::AudioProcessor> p;
    LareiraProcessor* tp = nullptr;
    PH ph;
    double sr = 48000.0; int B = 512; long pos = 0;
    double inFreq = 0.0; bool burst = false; double burstStart = 0;
    juce::AudioBuffer<float> buf { 2, 512 };
    std::vector<juce::MidiMessage> queue;
    std::vector<float> last, lastR;
    bool nan = false;
    void setP(const char* id, float v) { auto* q = tp->apvts.getParameter(id); q->setValueNotifyingHost(q->convertTo0to1(v)); }
    void note(int n, int ch = 1) { queue.push_back(juce::MidiMessage::noteOn(ch, n, (juce::uint8) 100)); queue.push_back(juce::MidiMessage::noteOff(ch, n)); }
    void noteOn(int n) { queue.push_back(juce::MidiMessage::noteOn(1, n, (juce::uint8) 100)); }
    void noteOff(int n) { queue.push_back(juce::MidiMessage::noteOff(1, n)); }
    void run(double secs) {
        const long N = (long) (secs * sr);
        last.clear(); lastR.clear();
        for (long k = 0; k < N; k += B) {
            buf.clear();
            for (int i = 0; i < B; ++i) {
                const double t = (pos + i) / sr;
                float s = inFreq > 0 ? (float) (0.3 * std::sin(2 * M_PI * inFreq * t)) : 0.0f;
                if (burst && t >= burstStart && t < burstStart + 0.02) s += 0.9f;
                buf.setSample(0, i, s); buf.setSample(1, i, s);
            }
            juce::MidiBuffer m;
            for (auto& q : queue) m.addEvent(q, 0);
            queue.clear();
            p->processBlock(buf, m);
            for (int i = 0; i < B; ++i) { const float v = buf.getSample(0, i); if (!std::isfinite(v)) nan = true; last.push_back(v); lastR.push_back(buf.getSample(1, i)); }
            pos += B;
            if (ph.playing) ph.ppq += B * ph.bpm / 60.0 / sr;
        }
    }
    float rms(double fromEnd = 0.25) const {
        const size_t n = juce::jmin(last.size(), (size_t) (fromEnd * sr));
        double s = 0; for (size_t i = last.size() - n; i < last.size(); ++i) s += last[i] * last[i];
        return n ? (float) std::sqrt(s / n) : 0.0f;
    }
    double freq(double fromEnd = 0.5) const {
        const size_t n = juce::jmin(last.size(), (size_t) (fromEnd * sr));
        int zc = 0; size_t first = 0, lastZ = 0;
        for (size_t i = last.size() - n + 1; i < last.size(); ++i)
            if (last[i - 1] < 0 && last[i] >= 0) { if (!zc) first = i; lastZ = i; ++zc; }
        return zc > 1 ? (zc - 1) * sr / (double) (lastZ - first) : 0.0;
    }
    // instantes (s, relativos al inicio de 'last') donde la salida supera thr tras silencio
    std::vector<double> onsets(float thr = 0.5f) const {
        std::vector<double> o; long lastOn = -1000000;
        for (size_t i = 0; i < last.size(); ++i)
            if (std::abs(last[i]) > thr && (long) i - lastOn > (long) (0.3 * sr)) { o.push_back(i / sr); lastOn = (long) i; }
            else if (std::abs(last[i]) > thr) lastOn = (long) i;
        return o;
    }
    int st(int i) const { return tp->status[(size_t) i].state.load(); }
    // espera (en tiempo real) a que termine el trabajo en segundo plano
    void waitIdle(int i) {
        run(0.05);
        for (int k = 0; k < 400 && tp->status[(size_t) i].fixing.load(); ++k) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); run(0.02); }
        run(0.05);
    }
};

static std::unique_ptr<Rig> makeRig(std::function<void(Rig&)> pre = {})
{
    auto r = std::make_unique<Rig>();
    r->p.reset(createPluginFilter());
    r->tp = dynamic_cast<LareiraProcessor*>(r->p.get());
    r->p->setPlayHead(&r->ph);
    r->setP("monitor", 0.0f);
    r->setP("midimode", 1.0f);
    r->setP("sync", 0.0f);
    r->setP("quant", 0.0f);
    if (pre) pre(*r);
    r->p->setRateAndBufferSizeDetails(r->sr, r->B);
    r->p->prepareToPlay(r->sr, r->B);
    return r;
}

// graba 2 s: golpe al principio (+ tono opcional)
static void recordBurstLoop(Rig& r, int loop, double tone = 0.0, double len = 2.0)
{
    r.note(CnSelect1 + loop); r.run(0.02);
    r.inFreq = tone; r.burst = true; r.burstStart = (r.pos + r.B) / r.sr;
    r.note(CnRecord); r.run(len); r.note(CnRecord); r.run(0.03);
    r.burst = false; r.inFreq = 0.0;
}


static std::vector<double> onsetsOf(const std::vector<float>& x, double sr, float thr = 0.5f)
{
    std::vector<double> o; long lastOn = -1000000;
    for (size_t i = 0; i < x.size(); ++i)
        if (std::abs(x[i]) > thr) { if ((long) i - lastOn > (long) (0.06 * sr)) o.push_back(i / sr); lastOn = (long) i; }
    return o;
}
static bool hasNear(const std::vector<double>& o, double t, double tol = 0.02)
{
    for (auto v : o) if (std::abs(v - t) < tol) return true;
    return false;
}
static juce::String list(const std::vector<double>& o)
{
    juce::String s; for (auto v : o) s << juce::String(v, 3) << " "; return s;
}
static void act(Rig& r, int id, bool on) { r.tp->sendAction(id, on); r.run(0.011); }
static void tap(Rig& r, int id) { act(r, id, true); act(r, id, false); }


// frecuencia por cruces por cero de un tramo de 'x'
static double zfreq(const std::vector<float>& x, size_t a, size_t b, double sr)
{
    int zc = 0; size_t first = 0, lastZ = 0;
    for (size_t i = a + 1; i < b && i < x.size(); ++i)
        if (x[i - 1] < 0 && x[i] >= 0) { if (!zc) first = i; lastZ = i; ++zc; }
    return zc > 1 ? (zc - 1) * sr / (double) (lastZ - first) : 0.0;
}
static float rmsOf(const std::vector<float>& x, size_t a, size_t b)
{
    double s = 0; size_t n = 0;
    for (size_t i = a; i < b && i < x.size(); ++i) { s += x[i] * x[i]; ++n; }
    return n ? (float) std::sqrt(s / n) : 0.0f;
}
// graba un tono continuo de 2 s en el looper
static void recordTone(Rig& r, int loop, double f, double len = 2.0)
{
    r.note(CnSelect1 + loop); r.run(0.02);
    r.inFreq = f; r.note(CnRecord); r.run(len); r.note(CnRecord); r.run(0.03); r.inFreq = 0.0;
}


int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    char t[256];
    const double secs = argc > 1 ? atof(argv[1]) : 10.0;
    const bool transpose = argc > 2 && atoi(argv[2]) != 0;
    std::printf("11) CPU con todo encendido\n");
    {
        auto r = makeRig();
        for (int i = 0; i < 4; ++i) {
            r->note(CnSelect1 + i); r->run(0.02);
            r->inFreq = 220.0 * (i + 1); r->note(CnRecord); r->run(2.0); r->note(CnRecord); r->inFreq = 0.0; r->run(0.05);
            const auto s = std::to_string(i + 1);
            for (int h = 1; h <= 3; ++h) { r->setP(("h" + std::to_string(h) + "lvl" + s).c_str(), 0.5f); r->setP(("h" + std::to_string(h) + "rate" + s).c_str(), (float) (h * 9)); }
            r->setP(("stepon" + s).c_str(), 1.0f); r->setP(("autoprob" + s).c_str(), 0.5f);
            for (auto* id : { "drive", "chorus", "flanger", "ring", "comp", "tdrop", "tdisint" }) r->setP((std::string(id) + s).c_str(), 0.5f);
            r->setP(("tapeon" + s).c_str(), 1.0f); r->setP(("filt" + s).c_str(), -0.3f); r->setP(("filtres" + s).c_str(), 0.5f);
            r->setP(("delsend" + s).c_str(), 0.3f); r->setP(("revsend" + s).c_str(), 0.3f);
            for (int k = 0; k < 16; ++k) r->tp->steps[(size_t) i][(size_t) k] = 11 + k % 10;
        }
        r->run(1.0);
        if (transpose) { r->noteOn(67); r->run(1.0); }
        const auto t0b = juce::Time::getMillisecondCounterHiRes(); (void) t0b;
        r->run(secs);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0b;
        std::snprintf(t, sizeof t, "4 loopers con cabezales, pasos nuevos, FX, cinta, delay y reverb: %.1f %% del tiempo real", ms / (10.0 * secs));
        check(!r->nan && ms / (10.0 * secs) < 60.0, t);
    }

    return 0;
}
