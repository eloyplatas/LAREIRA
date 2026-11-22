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

int main(int, char**)
{
    juce::ScopedJuceInitialiser_GUI gui;
    char t[256];

    std::printf("1) Cabezales: loop original, master y velocidades\n");
    {
        auto r = makeRig();
        recordTone(*r, 0, 440.0);
        r->run(0.5);
        const float base = r->rms(0.4);
        r->setP("hdry1", 0.0f); r->run(0.3);
        const float none = r->rms(0.2);
        r->setP("h1lvl1", 1.0f); r->setP("h1rate1", 0.0f); r->setP("h1off1", 0.5f); r->run(0.4);
        const float headOnly = r->rms(0.2);
        r->setP("level1", -12.0f); r->run(0.3);
        const float master = r->rms(0.2);
        std::snprintf(t, sizeof t, "loop %.3f, sin original %.4f, solo cabezal %.3f, master -12 dB %.3f", base, none, headOnly, master);
        check(base > 0.1f && none < 0.005f && headOnly > 0.1f && std::abs(master / headOnly - 0.251f) < 0.05f, t);
        r->setP("level1", 0.0f);
        struct RC { int idx; double ratio; const char* nm; } rc[] = {
            { 1, 0.5, "x1/2" }, { 7, 2.0, "x2" }, { 10, 0.75, "x3/4" }, { 15, 1.25, "x5/4" }, { 20, 1.0, "-x1" },
            { 4, 1.0 / 3.0, "x1/3" }, { 19, 2.5, "x5/2" }, { 33, 0.875, "-x7/8" } };
        for (auto& c : rc) {
            r->setP("h1rate1", (float) c.idx); r->run(0.6);
            const double f = zfreq(r->last, r->last.size() - (size_t) (0.25 * r->sr), r->last.size(), r->sr);
            std::snprintf(t, sizeof t, "cabezal %s (%s): %.1f Hz (esperado %.1f)", c.nm, headRateName(c.idx), f, 440.0 * c.ratio);
            check(std::abs(f - 440.0 * c.ratio) < 440.0 * c.ratio * 0.03 && !r->nan, t);
        }
        check(kNumHeadRates == 40 && headRate(0) == 1.0 && headRate(20) == -1.0, "40 velocidades (regulares, irregulares y reversos)");
    }

    std::printf("2) Reset de parametros por looper\n");
    {
        auto r = makeRig();
        r->setP("filt2", 0.6f); r->setP("h2lvl2", 0.7f); r->setP("tapeon2", 1.0f); r->setP("drive2", 0.5f); r->setP("level2", -10.0f);
        r->setP("filt1", 0.4f);
        r->tp->steps[1][3] = StEcho; r->tp->stepSlice[1][4] = 5;
        r->tp->sendAction(1 * 64 + AcResetParams, true); r->tp->sendAction(1 * 64 + AcResetParams, false); r->run(0.05);
        const auto v = [&](const char* id) { return r->tp->apvts.getRawParameterValue(id)->load(); };
        std::snprintf(t, sizeof t, "looper 2: filtro %.2f, cabezal B %.2f, cinta %.0f, drive %.2f, nivel %.1f; pasos %d/%d",
                      v("filt2"), v("h2lvl2"), v("tapeon2"), v("drive2"), v("level2"), r->tp->steps[1][3].load(), r->tp->stepSlice[1][4].load());
        check(v("filt2") == 0.0f && v("h2lvl2") == 0.0f && v("tapeon2") == 0.0f && v("drive2") == 0.0f && v("level2") == 0.0f
              && r->tp->steps[1][3].load() == 0 && r->tp->stepSlice[1][4].load() == -1, t);
        check(std::abs(v("filt1") - 0.4f) < 0.01f, "el looper 1 no cambia");
        check(r->tp->describeTarget(64 + AcResetParams).contains("Reset"), "accion con nombre (MIDI learn)");
    }

    std::printf("3) Opciones de Rubber Band\n");
    {
        struct Cfg { float eng, win, pitch, trans, det, ph, ch; const char* nm; } cfgs[] = {
            { 0, 0, 0, 0, 0, 0, 0, "R3 estandar" }, { 0, 1, 1, 0, 0, 0, 1, "R3 corta, alta calidad, canales separados" },
            { 1, 0, 0, 2, 1, 1, 0, "R2 suave, percusivo, fase independiente" }, { 1, 2, 2, 1, 2, 0, 0, "R2 larga, alta velocidad" } };
        for (auto& c : cfgs) {
            auto r = makeRig();
            recordTone(*r, 0, 220.0);
            r->setP("rbengine", c.eng); r->setP("quality", c.win); r->setP("rbpitch", c.pitch); r->setP("rbtrans", c.trans);
            r->setP("rbdetect", c.det); r->setP("rbphase", c.ph); r->setP("rbchan", c.ch); r->setP("rbsmooth", c.eng);
            r->tp->applyQualityIfChanged();
            r->run(0.3);
            r->noteOn(72); r->run(1.6);
            const double f = r->freq(0.5);
            std::snprintf(t, sizeof t, "%s: +12 -> %.1f Hz (esperado 440)", c.nm, f);
            check(std::abs(f - 440.0) < 12.0 && !r->nan, t);
            r->noteOff(72); r->run(0.1);
        }
        auto r = makeRig();
        recordTone(*r, 0, 220.0);
        r->setP("rbformant", 5.0f); r->noteOn(67); r->run(1.5);
        std::snprintf(t, sizeof t, "formantes desplazados +5: sigue transponiendo (%.1f Hz, esperado 330)", r->freq(0.5));
        check(std::abs(r->freq(0.5) - 329.6) < 10.0 && !r->nan, t);
        lareira::RbConfig a, b; b.engine = 1;
        check(a != b && a.flags(true) != b.flags(true), "configuraciones distintas -> banderas distintas");
    }

    std::printf("4) 20 efectos por paso\n");
    {
        auto r = makeRig();
        recordTone(*r, 0, 330.0);
        r->setP("stepon1", 1.0f);
        r->run(0.3);
        const float dry = r->rms(0.5);
        int okN = 0;
        for (int ty = 1; ty < StStepCount; ++ty) {
            for (int k = 0; k < 16; ++k) r->tp->steps[0][(size_t) k] = (k % 2 == 0) ? ty : 0;
            r->run(1.0);
            const float v = r->rms(0.9);
            const bool ok = !r->nan && std::isfinite(v) && (ty == StSilence ? v < dry : v > 0.01f);
            std::snprintf(t, sizeof t, "  %-13s rms %.3f", stepFxName(ty), v);
            if (!ok) check(false, t); else ++okN;
        }
        std::snprintf(t, sizeof t, "%d de %d efectos suenan sin NaN", okN, (int) StStepCount - 1);
        check(okN == StStepCount - 1 && kNumStepFx == 20, t);
        for (int k = 0; k < 16; ++k) r->tp->steps[0][(size_t) k] = 0;
        // automaticos con los 10 nuevos
        for (int k = 1; k <= 20; ++k) r->setP(("afx" + std::to_string(k) + "_1").c_str(), k > 10 ? 1.0f : 0.0f);
        r->setP("autoprob1", 1.0f); r->run(2.0);
        check(!r->nan && r->rms(1.5) > 0.01f, "efectos automaticos con los efectos nuevos");
    }

    std::printf("5) Seccion FX: drive, resonancia, chorus, flanger, ring, compresor, ancho\n");
    {
        auto r = makeRig();
        recordTone(*r, 0, 330.0);
        r->run(0.3);
        const float dry = r->rms(0.4);
        struct F { const char* id; float v; const char* nm; } fs[] = {
            { "drive1", 0.8f, "drive" }, { "chorus1", 1.0f, "chorus" }, { "flanger1", 1.0f, "flanger" }, { "ring1", 1.0f, "ring mod" },
            { "comp1", 1.0f, "compresor" } };
        for (auto& f : fs) {
            r->setP(f.id, f.v); r->run(0.6);
            const float v = r->rms(0.4);
            double diff = 0; for (size_t i = r->last.size() - 4800; i < r->last.size(); ++i) diff += std::abs(r->last[i] - 0.0f);
            std::snprintf(t, sizeof t, "%s: rms %.3f (seco %.3f)", f.nm, v, dry);
            check(!r->nan && v > 0.01f && std::abs(v - dry) > 0.002f, t);
            r->setP(f.id, 0.0f); r->run(0.2);
        }
        r->setP("filt1", -0.5f); r->setP("filtres1", 1.0f); r->run(0.5);
        check(!r->nan && r->rms(0.3) > 0.0f, "filtro con resonancia maxima estable");
        r->setP("filt1", 0.0f); r->setP("filtres1", 0.0f);
        r->setP("phase1", 0.3f); r->setP("width1", 0.0f); r->run(0.5);
        float md = 0; for (size_t i = r->last.size() - 4800; i < r->last.size(); ++i) md = juce::jmax(md, std::abs(r->last[i] - r->lastR[i]));
        std::snprintf(t, sizeof t, "ancho 0 %%: L = R (diferencia max %.5f)", md);
        check(md < 1e-4f, t);
    }

    std::printf("6) Cinta: wow/flutter, saturacion y desintegracion\n");
    {
        auto r = makeRig();
        recordTone(*r, 0, 440.0);
        r->run(0.5);
        auto spread = [&]() {
            double lo = 1e9, hi = 0;
            for (int w = 0; w < 16; ++w) {
                const size_t a = r->last.size() - (size_t) ((16 - w) * 0.1 * r->sr), b = a + (size_t) (0.1 * r->sr);
                const double f = zfreq(r->last, a, b, r->sr); lo = std::min(lo, f); hi = std::max(hi, f);
            }
            return hi - lo;
        };
        r->run(1.7); const double s0 = spread();
        r->setP("tapeon1", 1.0f); r->setP("wow1", 1.0f); r->setP("flutter1", 1.0f); r->run(1.7);
        const double s1 = spread();
        std::snprintf(t, sizeof t, "variacion de tono: sin cinta %.1f Hz, con wow+flutter %.1f Hz", s0, s1);
        check(s0 < 5.0 && s1 > s0 + 6.0 && !r->nan, t);
        r->setP("wow1", 0.0f); r->setP("flutter1", 0.0f); r->setP("tapeon1", 0.0f); r->run(0.3);
        // desintegracion rapida: tras varias vueltas faltan trozos
        r->setP("tapeon1", 1.0f); r->setP("tsat1", 0.0f); r->setP("thiss1", 0.0f); r->setP("tage1", 0.0f);
        r->setP("tdisint1", 1.0f); r->setP("tdisvel1", 1.0f);
        r->run(2.0); const float e1 = r->rms(2.0);
        r->run(10.0); const float e2 = r->rms(2.0);
        std::snprintf(t, sizeof t, "desintegracion: energia %.3f -> %.3f tras 5 vueltas mas (estado %.0f %%)", e1, e2, r->tp->disint[0].load() * 100.0f);
        check(e2 < e1 * 0.8f && r->tp->disint[0].load() > 0.9f && !r->nan, t);
        // las escamas caen siempre en el mismo sitio (dos vueltas iguales)
        r->run(2.0); std::vector<float> a1(r->last.end() - 96000, r->last.end());
        r->run(2.0); std::vector<float> a2(r->last.end() - 96000, r->last.end());
        float ea = 0, eb = 0; for (size_t i = 0; i < a1.size(); i += 480) { ea += std::abs(rmsOf(a1, i, i + 480)); eb += std::abs(rmsOf(a2, i, i + 480)); }
        std::snprintf(t, sizeof t, "escamas fijas en el loop: energia por vuelta %.2f / %.2f", ea, eb);
        check(std::abs(ea - eb) < 0.1f * ea + 0.01f, t);
        // la macro de desgaste sigue funcionando sin la cinta encendida
        r->setP("tapeon1", 0.0f); r->setP("wear1", 1.0f); r->run(1.0);
        check(!r->nan && r->rms(0.5) > 0.01f, "macro de desgaste (sin cinta)");
    }

    std::printf("7) Delay y reverb del mezclador\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0);
        r->setP("delsend1", 1.0f); r->setP("deltime", 11.0f); r->setP("delms", 250.0f); r->setP("delfb", 0.0f);
        r->setP("delmode", 2.0f);
        r->run(1.0); r->run(2.0);
        auto o = onsetsOf(r->last, r->sr, 0.2f);
        bool echo = false; for (size_t k = 1; k < o.size(); ++k) if (std::abs((o[k] - o[k - 1]) - 0.25) < 0.02) echo = true;
        std::snprintf(t, sizeof t, "delay libre 250 ms: golpes %s", list(o).toRawUTF8());
        check(echo, t);
        r->setP("dellevel", -40.0f); r->run(1.0); r->run(2.0);
        o = onsetsOf(r->last, r->sr, 0.2f);
        check(o.size() == 1, "retorno del delay a -inf: solo el golpe");
        r->setP("delsend1", 0.0f);
        auto rt = makeRig();
        recordTone(*rt, 0, 330.0, 1.0);
        rt->run(0.5); const float dryT = rt->rms(0.4);
        rt->setP("revsend1", 1.0f); rt->setP("revsize", 0.9f); rt->run(1.5);
        const float withRev = rt->rms(0.4);
        rt->setP("revlevel", -40.0f); rt->run(1.0);
        const float noRev = rt->rms(0.4);
        std::snprintf(t, sizeof t, "reverb: seco %.3f, con reverb %.3f, retorno a -inf %.3f", dryT, withRev, noRev);
        check(std::abs(withRev - dryT) > 0.01f && std::abs(noRev - dryT) < 0.003f, t);
        r->setP("revlevel", 0.0f); r->setP("revpre", 200.0f); r->setP("revlow", 500.0f); r->setP("revhigh", 3000.0f);
        r->setP("revdamp", 0.9f); r->setP("revwidth", 0.2f); r->setP("revfreeze", 1.0f); r->setP("deltone", 0.1f); r->setP("delmod", 1.0f);
        r->run(1.0);
        check(!r->nan, "todos los ajustes de delay y reverb, sin NaN");
    }

    std::printf("8) Mapas MIDI a fichero\n");
    {
        auto r = makeRig();
        auto learnTo = [&](int target, juce::MidiMessage m) { r->tp->learnMode = true; r->tp->learnTarget = target; r->queue.push_back(m); r->run(0.02); r->tp->learnMode = false; };
        int filtIdx = -1; { auto ps = r->p->getParameters(); for (int k = 0; k < ps.size(); ++k) if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(ps[k])) if (w->paramID == "filt3") filtIdx = k; }
        learnTo(-10 - filtIdx, juce::MidiMessage::controllerEvent(2, 74, 10));
        learnTo(AgMem1 + 2, juce::MidiMessage::noteOn(10, 36, (juce::uint8) 100));
        learnTo(2 * 64 + AcResetParams, juce::MidiMessage::noteOn(10, 38, (juce::uint8) 100));
        const int n = (int) r->tp->getMaps().size();
        juce::File f = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("lareira_test.lareiramidi");
        check(n == 3 && r->tp->saveMidiMap(f) && f.existsAsFile(), "3 asignaciones guardadas");
        r->tp->clearMaps();
        juce::String err;
        auto r2 = makeRig();
        const bool ok = r2->tp->loadMidiMap(f, err);
        auto m2 = r2->tp->getMaps();
        std::snprintf(t, sizeof t, "cargadas %d: %s", (int) m2.size(), m2.size() ? r2->tp->describeMap(m2[0]).toRawUTF8() : "-");
        check(ok && m2.size() == 3 && m2[0].target == -10 - filtIdx && m2[1].target == AgMem1 + 2, t);
        r2->queue.push_back(juce::MidiMessage::controllerEvent(2, 74, 127)); r2->run(0.05);
        check(r2->tp->apvts.getRawParameterValue("filt3")->load() > 0.95f, "el CC cargado mueve el filtro 3");
        // un mapa con un indice de parametro distinto se corrige por el ID
        auto x = juce::parseXML(f);
        for (auto* e : x->getChildIterator()) if (e->hasAttribute("param")) e->setAttribute("target", -10);
        x->writeTo(f);
        r2->tp->loadMidiMap(f, err);
        check(r2->tp->getMaps()[0].target == -10 - filtIdx, "el parametro se busca por su ID");
        check(!r2->tp->loadMidiMap(juce::File("/nonexistent.lareiramidi"), err), "fichero inexistente: error");
        f.deleteFile();
    }

    std::printf("9) Gestos, recall y memorias: pulsacion larga guarda, corta recupera\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0);
        r->setP("filt1", 0.3f);
        act(*r, AgMem1, true); r->run(0.7); act(*r, AgMem1, false);
        check(r->tp->memFull[0].load() && r->tp->slotFlash[(size_t) kNumRecalls].load() == 1, "pulsacion larga: memoria 1 guardada");
        r->setP("filt1", -0.6f);
        tap(*r, AgMem1);
        check(std::abs(r->tp->apvts.getRawParameterValue("filt1")->load() - 0.3f) < 0.01f, "toque corto: memoria recuperada");
        r->setP("filt1", 0.8f);
        act(*r, AgMem1, true); r->run(0.3);
        check(r->tp->memHold[0].load() > 0.4f && r->tp->memHold[0].load() < 1.0f, "progreso de la pulsacion visible");
        r->run(0.4); act(*r, AgMem1, false);
        r->setP("filt1", 0.0f); tap(*r, AgMem1);
        check(std::abs(r->tp->apvts.getRawParameterValue("filt1")->load() - 0.8f) < 0.01f, "pulsacion larga sobrescribe");
        tap(*r, AgMemClr1);
        check(!r->tp->memFull[0].load(), "vaciar memoria 1 (clic derecho)");
        // recall
        tap(*r, AgRecall1 + 1);
        check(r->tp->recallFull[1].load(), "recall vacio + toque: guarda");
        act(*r, AgRecall1 + 1, true); r->run(0.7); act(*r, AgRecall1 + 1, false);
        check(r->tp->slotFlash[1].load() == 2, "recall: pulsacion larga guarda otra vez");
        tap(*r, AgRecClr1 + 1);
        check(!r->tp->recallFull[1].load(), "vaciar recall 2");
        // gesto: pulsacion larga = volver a grabar
        tap(*r, AgPat1); r->setP("filt1", 0.5f); r->run(0.3); tap(*r, AgPat1);
        check(r->tp->patStat[0].state.load() == 3, "gesto sonando");
        act(*r, AgPat1, true); r->run(0.7); act(*r, AgPat1, false);
        check(r->tp->patStat[0].state.load() == 1 && r->tp->patStat[0].events.load() == 0, "pulsacion larga: gesto vacio y armado");
        tap(*r, AgPatClr1);
        check(r->tp->patStat[0].state.load() == 0, "vaciar gesto");
    }

    std::printf("10) Interfaz redimensionable\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("nparts", 1.0f); });
        recordBurstLoop(*r, 0, 220.0);
        r->note(CnSelect2); r->run(0.02); r->inFreq = 330.0; r->note(CnRecord); r->run(1.5); r->note(CnRecord); r->inFreq = 0.0;
        r->note(CnSelect1); r->run(0.3);
        r->setP("stepon1", 1.0f); r->setP("wlen1", 0.4f); r->setP("wpos1", 0.3f); r->setP("autoprob1", 0.3f); r->setP("h1lvl1", 0.5f);
        r->setP("tapeon1", 1.0f); r->setP("tdisint1", 0.4f); r->setP("chorus1", 0.3f);
        r->tp->steps[0][2] = StStall; r->tp->steps[0][5] = StEcho; r->tp->steps[0][9] = StComb; r->tp->steps[0][12] = StScratch; r->tp->stepSlice[0][4] = 0;
        tap(*r, AgPat1); r->setP("filt1", 0.3f); r->run(0.3); tap(*r, AgPat1); tap(*r, AgRecall1 + 2); tap(*r, AgMem1 + 4);
        r->run(0.4);
        std::unique_ptr<juce::AudioProcessorEditor> ed(r->tp->createEditor());
        ed->setVisible(true);
        auto* te = dynamic_cast<LareiraEditor*>(ed.get());
        std::printf("     tamano inicial %d x %d, escala guardada %.2f\n", ed->getWidth(), ed->getHeight(), r->tp->editorScale.load());
        check(te != nullptr && ed->getWidth() == 1600 && ed->getHeight() == 1000, "ventana 1600 x 1000 a escala 1");
        check(ed->isResizable(), "redimensionable");
        const char* dn[] = { "mezcla", "fx", "cinta", "tiempo", "edicion", "pasos", "cabezales" };
        const char* gn[] = { "sincronia", "teclado", "motor", "efectos", "sistema" };
        for (int pg = 0; pg < 7; ++pg) {
            te->showPage(pg, pg < 5 ? pg : 0);
            te->refreshAll();
            auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
            juce::File f("/tmp/lareira8_" + juce::String(dn[pg]) + (pg < 5 ? juce::String("_") + gn[pg] : juce::String()) + ".png");
            f.deleteFile();
            if (auto os = f.createOutputStream()) { juce::PNGImageFormat png; png.writeImageToStream(img, *os); }
        }
        // ningun control fuera de la ventana de diseno, en todas las paginas
        int out = 0; juce::String outNames;
        auto* canvas = ed->getChildComponent(0);
        for (auto* c : ed->getChildren()) if (c->getWidth() == 1600 && c->getHeight() == 1000) canvas = c;
        std::function<void(juce::Component*)> walk = [&](juce::Component* c) {
            for (auto* ch : c->getChildren()) {
                if (!ch->isVisible()) continue;
                auto b = canvas->getLocalArea(ch, ch->getLocalBounds());
                if (!canvas->getLocalBounds().contains(b) && dynamic_cast<LearnOverlay*>(ch) == nullptr) { ++out; outNames << ch->getName() << "(" << b.toString() << ") "; }
                walk(ch);
            }
        };
        for (int pg = 0; pg < 7; ++pg) { te->showPage(pg, pg < 5 ? pg : 0); walk(canvas); }
        std::snprintf(t, sizeof t, "controles fuera de la ventana: %d %s", out, outNames.substring(0, 120).toRawUTF8());
        check(out == 0, t);
        // solapes entre controles de una misma pagina
        int overl = 0;
        std::function<void(juce::Component*)> ov = [&](juce::Component* c) {
            auto kids = c->getChildren();
            for (int a = 0; a < kids.size(); ++a) {
                if (!kids[a]->isVisible() || dynamic_cast<LearnOverlay*>(kids[a])) continue;
                for (int b = a + 1; b < kids.size(); ++b)
                    if (kids[b]->isVisible() && !dynamic_cast<LearnOverlay*>(kids[b]) && kids[a]->getBounds().intersects(kids[b]->getBounds())) {
                        if (dynamic_cast<ParamGrid*>(c) != nullptr) { ++overl; std::printf("     solape: %s / %s\n", kids[a]->getBounds().toString().toRawUTF8(), kids[b]->getBounds().toString().toRawUTF8()); }
                    }
                ov(kids[a]);
            }
        };
        for (int pg = 0; pg < 7; ++pg) { te->showPage(pg, pg < 5 ? pg : 0); ov(canvas); }
        std::snprintf(t, sizeof t, "solapes dentro de las paginas: %d", overl);
        check(overl == 0, t);
        ed->setSize(1200, 750);
        std::printf("     tras setSize: %d x %d\n", ed->getWidth(), ed->getHeight());
        const auto tr = canvas->getTransform();
        std::snprintf(t, sizeof t, "a 1200 x 750 el contenido se escala x%.2f", tr.mat00);
        check(std::abs(tr.mat00 - 0.75f) < 0.01f, t);
        auto small = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        { juce::File f("/tmp/lareira8_pequena.png"); f.deleteFile(); if (auto os = f.createOutputStream()) { juce::PNGImageFormat png; png.writeImageToStream(small, *os); } }
        juce::MemoryBlock mb; r->p->getStateInformation(mb);
        auto r2 = makeRig(); r2->p->setStateInformation(mb.getData(), (int) mb.getSize());
        std::unique_ptr<juce::AudioProcessorEditor> ed2(r2->tp->createEditor());
        std::snprintf(t, sizeof t, "el tamano se recupera con el proyecto: %d x %d", ed2->getWidth(), ed2->getHeight());
        check(ed2->getWidth() == 1200 && ed2->getHeight() == 750, t);
    }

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
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        r->run(10.0);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::snprintf(t, sizeof t, "4 loopers con cabezales, pasos nuevos, FX, cinta, delay y reverb: %.1f %% del tiempo real", ms / 100.0);
        check(!r->nan && ms / 100.0 < 60.0, t);
    }

    std::printf("\n%s (%d fallos)\n", fails == 0 ? "TODO OK" : "HAY FALLOS", fails);
    return fails == 0 ? 0 : 1;
}
