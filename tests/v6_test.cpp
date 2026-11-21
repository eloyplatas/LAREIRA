// Pruebas de las funciones v0.6 de Lareira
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
    std::vector<float> last;
    bool nan = false;
    void setP(const char* id, float v) { auto* q = tp->apvts.getParameter(id); q->setValueNotifyingHost(q->convertTo0to1(v)); }
    void note(int n, int ch = 1) { queue.push_back(juce::MidiMessage::noteOn(ch, n, (juce::uint8) 100)); queue.push_back(juce::MidiMessage::noteOff(ch, n)); }
    void noteOn(int n) { queue.push_back(juce::MidiMessage::noteOn(1, n, (juce::uint8) 100)); }
    void noteOff(int n) { queue.push_back(juce::MidiMessage::noteOff(1, n)); }
    void run(double secs) {
        const long N = (long) (secs * sr);
        last.clear();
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
            for (int i = 0; i < B; ++i) { const float v = buf.getSample(0, i); if (!std::isfinite(v)) nan = true; last.push_back(v); }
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

static double phaseOf(const std::vector<double>& on, double period)
{
    if (on.empty()) return -1;
    return std::fmod(on.back(), period);
}

static bool writeWav(const juce::File& f, double secs, double freq, double sr)
{
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os(f.createOutputStream().release());
    auto opts = juce::AudioFormatWriterOptions().withSampleRate(sr).withNumChannels(2).withBitsPerSample(24);
    auto w = wav.createWriterFor(os, opts);
    if (!w) return false;
    const int n = (int) (secs * sr);
    juce::AudioBuffer<float> b(2, n);
    for (int i = 0; i < n; ++i) { const float v = (float) (0.3 * std::sin(2 * M_PI * freq * i / sr)); b.setSample(0, i, v); b.setSample(1, i, v); }
    w->writeFromAudioSampleBuffer(b, 0, n);
    return true;
}


static double peakFreq(const std::vector<float>& x, double sr, double f1, double f2)
{
    double best = 0, bf = 0;
    for (double f = f1; f < f2; f += 0.5) {
        double re = 0, im = 0;
        for (size_t s = 0; s < x.size(); s += 2) { re += x[s] * std::cos(2 * M_PI * f * s / sr); im += x[s] * std::sin(2 * M_PI * f * s / sr); }
        if (re * re + im * im > best) { best = re * re + im * im; bf = f; }
    }
    return bf;
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    std::printf("1) Grabacion de longitud fija y boton unico\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("reclen", 2.0f); x.setP("afterrec", 0.0f); });   // 2 compases = 4 s a 120
        r->note(CnSelect1); r->run(0.02);
        r->inFreq = 220.0; r->note(CnMulti); r->run(5.0); r->inFreq = 0.0;
        char t[96]; std::snprintf(t, sizeof t, "REC con 2 compases: loop de %.3f s, estado %d", r->tp->status[0].lenSecs.load(), r->st(0));
        check(std::abs(r->tp->status[0].lenSecs.load() - 4.0f) < 0.002f && r->st(0) == StPlaying, t);
        r->note(CnMulti); r->run(0.3);
        check(r->st(0) == StOverdubbing, "boton unico: PLAY -> OVERDUB");
        r->note(CnMulti); r->run(0.3);
        check(r->st(0) == StPlaying, "boton unico: OVERDUB -> PLAY");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("reclen", 1.0f); x.setP("afterrec", 1.0f); });
        r->note(CnSelect1); r->run(0.02);
        r->inFreq = 220.0; r->note(CnRecord); r->run(2.5); r->inFreq = 0.0;
        check(std::abs(r->tp->status[0].lenSecs.load() - 2.0f) < 0.002f && r->st(0) == StOverdubbing, "1 compas y sigue en overdub");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("multimode", 1.0f); });
        r->note(CnSelect1); r->run(0.02);
        r->inFreq = 220.0; r->note(CnMulti); r->run(1.0); r->note(CnMulti); r->run(0.2);
        check(r->st(0) == StOverdubbing, "modo REC > OVR > PLAY: al cerrar entra en overdub");
    }

    std::printf("2) Funciones sostenidas\n");
    {
        auto r = makeRig();
        r->note(CnSelect1); r->run(0.02);
        r->inFreq = 220.0; r->noteOn(CnSusRec); r->run(1.5); r->noteOff(CnSusRec); r->run(0.2); r->inFreq = 0.0;
        check(r->st(0) == StPlaying && std::abs(r->tp->status[0].lenSecs.load() - 1.5f) < 0.03f, "REC mientras se mantiene (1,5 s)");
        r->noteOn(CnSusMute); r->run(0.3);
        check(r->st(0) == StMuted, "MUTE mientras se mantiene");
        r->noteOff(CnSusMute); r->run(0.3);
        check(r->st(0) == StPlaying, "al soltar vuelve a sonar");
        r->inFreq = 330.0; r->noteOn(CnSusOvr); r->run(0.5);
        check(r->st(0) == StOverdubbing, "OVR mientras se mantiene");
        r->noteOff(CnSusOvr); r->run(0.2); r->inFreq = 0.0;
        check(r->st(0) == StPlaying, "al soltar termina el overdub");
    }

    std::printf("3) Grupos exclusivos y acciones encadenadas\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("pgroup1", 1.0f); x.setP("pgroup2", 1.0f); x.setP("stopmode1", 0.0f); x.setP("stopmode2", 0.0f); });
        recordBurstLoop(*r, 0, 220.0);
        recordBurstLoop(*r, 1, 330.0);
        r->run(0.1);
        check(r->tp->status[0].stopPending.load() || r->tp->status[0].stopped.load(), "grabar el looper 2 programa la parada del 1 (mismo grupo)");
        r->run(2.2);
        check(r->tp->status[0].stopped.load() && !r->tp->status[1].stopped.load(), "al final de su vuelta el 1 se para; suena el 2");
        r->note(CnSelect1); r->note(CnPlayStop); r->run(2.2);
        check(!r->tp->status[0].stopped.load() && r->tp->status[1].stopped.load(), "arrancar el 1 para el 2");
    }
    {
        // modo serie: 1 -> 2 -> 1 ... cada uno 1 vuelta
        auto r = makeRig([](Rig& x) { for (auto* id : { "fan1", "fan2" }) x.setP(id, 1.0f); x.setP("faact1", 6.0f); x.setP("faact2", 6.0f); });
        recordBurstLoop(*r, 0, 220.0);
        recordBurstLoop(*r, 1, 330.0);
        r->run(4.5);     // la cadena ya esta en marcha: uno tras otro
        int seen1 = 0, seen2 = 0, both = 0;
        for (int k = 0; k < 40; ++k) {
            r->run(0.2);
            const bool a = !r->tp->status[0].stopped.load(), b = !r->tp->status[1].stopped.load();
            if (a && !b) ++seen1; if (b && !a) ++seen2; if (a && b) ++both;

        }
        char t[128]; std::snprintf(t, sizeof t, "modo serie: suena el 1 (%d), el 2 (%d), a la vez (%d)", seen1, seen2, both);
        check(seen1 > 10 && seen2 > 10 && both <= 2, t);
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("nparts", 1.0f); x.setP("fan1", 2.0f); x.setP("faact1", 1.0f); });
        recordBurstLoop(*r, 0, 220.0);
        r->run(4.5);
        check(r->tp->status[0].part.load() == 1, "tras 2 vueltas pasa a la parte B");
    }

    std::printf("4) Entradas separadas y salidas por looper\n");
    {
        auto r = std::make_unique<Rig>();
        r->p.reset(createPluginFilter());
        r->tp = dynamic_cast<LareiraProcessor*>(r->p.get());
        auto layout = r->p->getBusesLayout();
        for (auto& b : layout.inputBuses) b = juce::AudioChannelSet::stereo();
        check(r->p->setBusesLayout(layout), "4 entradas estereo + 5 salidas estereo");
        r->setP("monitor", 0.0f); r->setP("midimode", 1.0f); r->setP("sync", 0.0f); r->setP("quant", 0.0f);
        r->setP("input2", 2.0f);                       // el looper 2 graba de la entrada 3
        r->setP("mixloops", 0.0f);
        r->p->setRateAndBufferSizeDetails(r->sr, r->B); r->p->prepareToPlay(r->sr, r->B);
        const int nIn = r->p->getTotalNumInputChannels(), nOut = r->p->getTotalNumOutputChannels();
        juce::AudioBuffer<float> buf(juce::jmax(nIn, nOut), r->B);
        std::vector<std::vector<float>> outs((size_t) nOut);
        auto run = [&](double secs, double f1, double f3, int midiNote) {
            for (auto& o : outs) o.clear();
            for (long k = 0; k < (long) (secs * r->sr); k += r->B) {
                buf.clear();
                for (int i = 0; i < r->B; ++i) {
                    const double t = (r->pos + i) / r->sr;
                    const float a = f1 > 0 ? (float) (0.3 * std::sin(2 * M_PI * f1 * t)) : 0.0f;
                    const float c = f3 > 0 ? (float) (0.3 * std::sin(2 * M_PI * f3 * t)) : 0.0f;
                    buf.setSample(0, i, a); buf.setSample(1, i, a);    // entrada 1
                    buf.setSample(4, i, c); buf.setSample(5, i, c);    // entrada 3
                }
                juce::MidiBuffer m;
                if (midiNote >= 0 && k == 0) { m.addEvent(juce::MidiMessage::noteOn(1, midiNote, (juce::uint8) 100), 0); m.addEvent(juce::MidiMessage::noteOff(1, midiNote), 1); }
                r->p->processBlock(buf, m);
                for (int ch = 0; ch < nOut; ++ch) for (int i = 0; i < r->B; ++i) outs[(size_t) ch].push_back(buf.getSample(ch, i));
                r->pos += r->B;
            }
        };
        run(0.05, 0, 0, CnSelect1); run(0.05, 0, 0, CnRecord); run(1.0, 220, 440, -1); run(0.05, 0, 0, CnRecord);
        run(0.05, 0, 0, CnSelect2); run(0.05, 0, 0, CnRecord); run(1.0, 220, 440, -1); run(0.05, 0, 0, CnRecord);
        run(1.0, 0, 0, -1);
        auto rms = [](const std::vector<float>& x) { double s = 0; for (float v : x) s += v * v; return x.empty() ? 0.0 : std::sqrt(s / x.size()); };
        const double f1 = peakFreq(outs[2], r->sr, 150, 500), f2 = peakFreq(outs[4], r->sr, 150, 500);
        char t[128]; std::snprintf(t, sizeof t, "salida Loop 1: %.0f Hz (entrada 1), salida Loop 2: %.0f Hz (entrada 3)", f1, f2);
        check(std::abs(f1 - 220) < 2 && std::abs(f2 - 440) < 2, t);
        std::snprintf(t, sizeof t, "loops fuera de la mezcla: mezcla %.4f, Loop1 %.3f, Loop2 %.3f", rms(outs[0]), rms(outs[2]), rms(outs[4]));
        check(rms(outs[0]) < 1e-4 && rms(outs[2]) > 0.1 && rms(outs[4]) > 0.1, t);
    }

    std::printf("5) Desvanecer en reproduccion, reactivar desde el principio\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("fbplay1", 1.0f); x.setP("fb1", 0.5f); });
        recordBurstLoop(*r, 0, 220.0);
        r->run(0.5); const float a = r->rms(0.3);
        r->run(4.0); const float b = r->rms(0.3);
        char t[96]; std::snprintf(t, sizeof t, "feedback 0,5 en reproduccion: %.3f -> %.3f tras 2 vueltas", a, b);
        check(b < a * 0.4f && b > 0.0f, t);
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("restart1", 1.0f); x.setP("stopmode1", 0.0f); });
        recordBurstLoop(*r, 0);
        r->run(0.7);
        r->note(CnPlayStop); r->run(0.6);
        r->note(CnPlayStop); r->run(0.3);
        const auto o = r->onsets();
        check(!o.empty() && o[0] < 0.03, "al reactivar arranca desde el principio (golpe inmediato)");
    }

    std::printf("6) Efectos nuevos\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0, 220.0);
        r->run(0.5);
        r->run(2.005); const float base = r->rms(2.0);
        struct T { const char* id; float v; const char* what; int kind; };   // kind 0: baja, 1: no NaN y suena
        T tests[] = { { "slicer1", 2.0f, "slicer 1/8", 0 }, { "trem1", 2.0f, "tremolo", 0 }, { "isolo1", -40.0f, "isolator sin graves", 0 },
                      { "lofi1", 1.0f, "lo-fi", 1 } };
        for (auto& tt : tests) {
            r->setP(tt.id, tt.v); r->run(0.3); r->run(2.005);
            const float v = r->rms(2.0);
            char t[96]; std::snprintf(t, sizeof t, "%s: %.3f (base %.3f)", tt.what, v, base);
            check(!r->nan && (tt.kind == 0 ? v < 0.85f * base : v > 0.05f), t);
            r->setP(tt.id, tt.id[0] == 'i' ? 0.0f : 0.0f); r->run(0.5);
        }
        r->setP("trempan1", 1.0f); r->setP("trem1", 2.0f); r->run(1.0);
        check(!r->nan && r->rms() > 0.05f, "autopan");
        r->setP("trem1", 0.0f); r->setP("trempan1", 0.0f);
        r->tp->sendAction(AcVinyl); r->run(0.25);
        const float vmid = r->rms(0.1);
        r->run(0.6);
        check(!r->nan && r->rms(0.2) > 0.8f * base, "vinyl flick y vuelta al loop");
        (void) vmid;
        r->tp->sendAction(AcFreeze, true); r->run(1.0);
        check(r->tp->status[0].frozen.load() && r->rms(0.5) > 0.05f, "congelar: sigue sonando el grano");
        r->tp->sendAction(AcFreeze, false); r->run(0.5);
        check(!r->tp->status[0].frozen.load(), "soltar congelar");
    }
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0, 220.0);
        for (int k = 0; k < 16; ++k) r->tp->steps[0][(size_t) k] = (k % 2) ? StSilence : StNone;
        r->setP("stepon1", 1.0f); r->run(2.0);
        // en 2 s (un ciclo) la mitad de los pasos en silencio
        int quiet = 0; const size_t seg = r->last.size() / 64;
        for (int k = 0; k < 64; ++k) { double s = 0; for (size_t j = k * seg; j < (k + 1) * seg; ++j) s += r->last[j] * r->last[j]; if (std::sqrt(s / seg) < 0.05) ++quiet; }
        char t[96]; std::snprintf(t, sizeof t, "pasos alternos en silencio: %d de 64 tramos callados", quiet);
        check(quiet >= 26 && quiet <= 38, t);
        for (int k = 0; k < 16; ++k) r->tp->steps[0][(size_t) k] = StReverse + (k % 3);
        r->run(2.0);
        check(!r->nan && r->rms(1.0) > 0.05f, "pasos reverso / lo-fi / octava: sin NaN");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("delsend1", 1.0f); x.setP("revsend1", 0.6f); });
        recordBurstLoop(*r, 0, 220.0);
        r->run(0.5);
        r->setP("stopmode1", 0.0f); r->note(CnPlayStop); r->run(0.6);
        check(r->rms(0.3) > 0.005f, "delay y reverb siguen sonando tras parar el loop (colas)");
    }

    std::printf("7) Escenas A/B\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0, 220.0);
        r->tp->sendAction(AgStoreA); r->run(0.1);
        r->setP("level1", -24.0f); r->setP("filt1", 0.7f);
        r->tp->sendAction(AgStoreB); r->run(0.1);
        r->setP("xfade", 0.0f); r->run(0.5);
        check(std::abs(r->tp->apvts.getRawParameterValue("level1")->load()) < 0.2f, "crossfader en A: nivel 0 dB");
        r->setP("xfade", 1.0f); r->run(0.2);
        check(std::abs(r->tp->apvts.getRawParameterValue("level1")->load() + 24.0f) < 0.2f, "en B: -24 dB y filtro");
        r->setP("xfade", 0.5f); r->run(0.2);
        const float mid = r->tp->apvts.getRawParameterValue("level1")->load();
        check(mid < -5.0f && mid > -19.0f, "a medio camino: mezcla de las dos");
    }

    std::printf("8) Slices y salida MIDI de estado\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("kbdfunc", 1.0f); x.setP("nslices", 0.0f); });   // 4 slices
        recordBurstLoop(*r, 0);
        r->setP("stopmode1", 0.0f); r->note(CnPlayStop); r->run(0.5);
        r->note(48); r->run(0.8);          // slice 1 = principio: golpe inmediato y 0,5 s de sonido
        auto o = r->onsets();
        check(!o.empty() && o[0] < 0.03, "tecla 1: slice del principio (golpe)");
        check(r->rms(0.2) < 1e-3f, "el slice dura un cuarto del loop y se calla");
        r->note(49); r->run(0.3);
        o = r->onsets();
        check(o.empty(), "tecla 2: segundo slice, sin golpe");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("midifb", 1.0f); x.setP("fbbase", 53.0f); });
        r->note(CnSelect1); r->run(0.02);
        juce::MidiBuffer m; m.addEvent(juce::MidiMessage::noteOn(1, CnRecord, (juce::uint8) 100), 0);
        r->inFreq = 220.0;
        r->p->processBlock(r->buf, m);
        juce::MidiBuffer m2; r->p->processBlock(r->buf, m2);
        bool red = false; for (const auto md : m2) { auto mm = md.getMessage(); if (mm.isNoteOn() && mm.getNoteNumber() == 53 && mm.getVelocity() == 3) red = true; }
        for (const auto md : m) { auto mm = md.getMessage(); if (mm.isNoteOn() && mm.getNoteNumber() == 53 && mm.getVelocity() == 3) red = true; }
        check(red, "al grabar sale nota 53 con velocidad 3 (rojo APC)");
    }

    std::printf("9) Importar detectando el tempo\n");
    {
        auto dir = juce::File("/tmp/lareira_bpm"); dir.deleteRecursively(); dir.createDirectory();
        // 4 tiempos a 100 bpm (2,4 s) con golpes en cada tiempo
        juce::WavAudioFormat wav;
        auto f = dir.getChildFile("bombo100.wav");
        std::unique_ptr<juce::OutputStream> os(f.createOutputStream().release());
        auto opts = juce::AudioFormatWriterOptions().withSampleRate(48000.0).withNumChannels(2).withBitsPerSample(24);
        auto w = wav.createWriterFor(os, opts);
        const int n = (int) (2.4 * 48000);
        juce::AudioBuffer<float> b(2, n);
        for (int i = 0; i < n; ++i) {
            const double t = std::fmod(i / 48000.0, 0.6);
            const float v = (float) (0.8 * std::exp(-t * 18.0) * std::sin(2 * M_PI * 60.0 * t) + 0.05 * std::sin(2 * M_PI * 440 * i / 48000.0));
            b.setSample(0, i, v); b.setSample(1, i, v);
        }
        w->writeFromAudioSampleBuffer(b, 0, n); w.reset();
        auto r = makeRig();
        juce::String e;
        r->tp->importFile(0, f, e); r->waitIdle(0); r->run(0.2);
        char t[96]; std::snprintf(t, sizeof t, "4 tiempos a 100 bpm -> %.3f s a 120 bpm (esperado 2,000)", r->tp->status[0].lenSecs.load());
        check(std::abs(r->tp->status[0].lenSecs.load() - 2.0f) < 0.005f, t);
    }

    if (argc > 1) {
        auto r = makeRig([](Rig& x) { x.setP("fan2", 4.0f); x.setP("reclen", 3.0f); });
        recordBurstLoop(*r, 0, 220.0);
        recordBurstLoop(*r, 1, 330.0);
        for (int k = 0; k < 16; ++k) r->tp->steps[1][(size_t) k] = (k * 5) % 8;
        r->setP("stepon2", 1.0f);
        r->note(CnSelect2); r->run(0.7);
        std::unique_ptr<juce::AudioProcessorEditor> ed(r->tp->createEditor());
        ed->setVisible(true);
        const std::string page = argv[1];
        std::function<void(juce::Component*)> clickPage = [&](juce::Component* c) {
            for (auto* ch : c->getChildren()) {
                if (auto* bt = dynamic_cast<juce::TextButton*>(ch))
                    if (((page.find("pasos") != std::string::npos && bt->getButtonText() == "PASOS")
                        || (page.find("fx2") != std::string::npos && bt->getButtonText() == "FX")
                        || (page.find("flujo") != std::string::npos && bt->getButtonText() == "TIEMPO")) && bt->onClick) bt->onClick();
                clickPage(ch);
            }
        };
        clickPage(ed.get());
        if (auto* te = dynamic_cast<LareiraEditor*>(ed.get())) te->refreshAll();
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[1]); out.deleteFile(); juce::FileOutputStream os(out);
        juce::PNGImageFormat().writeImageToStream(img, os);
    }

    std::printf("\n%s (%d fallos)\n", fails ? "HAY FALLOS" : "TODO OK", fails);
    return fails ? 1 : 0;
}
