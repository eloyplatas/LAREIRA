// Pruebas de las funciones v0.5 de Lareira (ideas del Electrix Repeater)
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

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    std::printf("1) Slip\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0);
        const double P = r->tp->status[0].lenSecs.load();
        auto clean = [](std::vector<double> o) { std::vector<double> c; for (double x : o) if (x > 0.05) c.push_back(x); return c; };
        r->run(4.0);
        const auto o1 = clean(r->onsets());
        const double t1 = r->pos / r->sr - 4.0;          // tiempo absoluto del inicio de la medida
        const double ph1 = std::fmod(t1 + o1.back(), P);
        r->setP("slip1", 2.0f);          // 2 corcheas de 8 por ciclo = 1/4 del loop
        r->run(4.0);
        const auto o2 = clean(r->onsets());
        const double t2 = r->pos / r->sr - 4.0;
        const double ph2 = std::fmod(t2 + o2.back(), P);
        const double adv = std::fmod(ph1 - ph2 + 2 * P, P);
        char t[128]; std::snprintf(t, sizeof t, "slip +2 corcheas adelanta el golpe %.3f s (esperado %.3f)", adv, P / 4);
        check(std::abs(adv - P / 4) < 0.005, t);
        check(o2.size() >= 2 && std::abs(o2[1] - o2[0] - P) < 0.005, "el loop sigue durando lo mismo");
        r->setP("slip1", 0.0f); r->run(4.0);
        const auto o3 = clean(r->onsets());
        const double ph3 = std::fmod(r->pos / r->sr - 4.0 + o3.back(), P);
        const double d3 = std::fmod(ph3 - ph1 + 2 * P, P);
        check(d3 < 0.005 || d3 > P - 0.005, "slip 0 vuelve a la posicion original");
        check(!r->nan, "sin NaN");
    }

    std::printf("2) Afinacion fina\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0, 220.0);
        r->setP("fine1", 50.0f); r->run(1.5);
        char t[96]; std::snprintf(t, sizeof t, "+50 cents: %.1f Hz (esperado 226.4)", r->freq());
        check(std::abs(r->freq() - 220.0 * std::pow(2.0, 0.5 / 12.0)) < 1.5, t);
    }

    std::printf("3) GATE (reproduccion momentanea)\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0, 220.0);
        r->setP("stopmode1", 0.0f);
        r->note(CnPlayStop); r->run(0.6);
        check(r->rms(0.1) < 1e-4f, "parado");
        r->noteOn(CnGate); r->run(0.6);
        const auto o = r->onsets();
        check(!o.empty() && o[0] < 0.03, "al pulsar suena desde el principio (golpe inmediato)");
        check(r->rms(0.2) > 0.1f, "suena mientras se mantiene");
        r->noteOff(CnGate); r->run(0.2);
        check(r->rms(0.1) < 1e-4f, "al soltar se calla");
    }

    std::printf("4) Seguir el transporte del host\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("htransport", 1.0f); });
        r->ph.playing = true; r->ph.ppq = 0.0;
        recordBurstLoop(*r, 0);
        r->run(1.0);
        r->ph.playing = false; r->run(0.5);
        check(r->rms(0.2) < 1e-4f && r->tp->status[0].stopped.load(), "al parar el host se paran los loops");
        r->ph.ppq = 2.0; r->ph.playing = true;   // a mitad de compas (loop de 4 tiempos = 2 s)
        r->run(2.5);
        const auto o = r->onsets();
        char t[128]; std::snprintf(t, sizeof t, "al arrancar en el tiempo 3 el golpe cae en el tiempo 1 siguiente (a %.3f s; esperado 1,0)", o.empty() ? -1.0 : o[0]);
        check(!o.empty() && std::abs(o[0] - 1.0) < 0.02, t);
        r->ph.ppq = 1.0; r->run(1.6);             // salto del cursor
        const auto o2 = r->onsets();
        check(!o2.empty() && std::abs(o2[0] - 1.5) < 0.03, "salto del cursor: se realinea");
    }

    std::printf("5) Seguir el tempo del host (time-stretch)\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("tfollow", 1.0f); x.setP("fixmode", 1.0f); });
        r->ph.playing = true;
        recordBurstLoop(*r, 0, 220.0);
        r->run(1.0);
        check(std::abs(r->tp->status[0].nativeBpm.load() - 120.0f) < 0.01f, "tempo de grabacion: 120");
        r->ph.bpm = 90.0;
        r->run(8.0);
        const auto o = r->onsets();
        check(r->tp->status[0].stretching.load(), "a 90 bpm suena estirado");
        double per = o.size() >= 2 ? o.back() - o[o.size() - 2] : 0;
        char t[128]; std::snprintf(t, sizeof t, "periodo del loop %.3f s (esperado 2,667)", per);
        check(std::abs(per - 2.0 * 120.0 / 90.0) < 0.02, t);
        // tono entre golpes
        std::vector<float> keep = r->last;
        r->last.assign(keep.begin() + (long) ((o.back() + 0.3) * r->sr), keep.begin() + (long) ((o.back() + 1.3) * r->sr));
        std::snprintf(t, sizeof t, "conserva el tono: %.1f Hz", r->freq(0.9));
        check(std::abs(r->freq(0.9) - 220.0) < 1.5, t);
        r->last = keep;
        // editar con el tempo cambiado (modo "al editar"): primero se fija el tempo
        r->note(CnOverdub); r->run(0.05); r->waitIdle(0); r->run(0.1);
        check(!r->tp->status[0].stretching.load() && std::abs(r->tp->status[0].lenSecs.load() - 2.005f * 120.0f / 90.0f) < 0.01f, "OVERDUB fija el tempo: loop de 2,67 s");
        check(r->st(0) == StOverdubbing, "y entra en overdub");
        r->note(CnOverdub); r->run(0.5);
        check(std::abs(r->tp->status[0].nativeBpm.load() - 90.0f) < 0.01f, "nuevo tempo de grabacion: 90");
        check(!r->nan, "sin NaN");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("tfollow", 1.0f); });
        r->ph.playing = true;
        recordBurstLoop(*r, 0, 220.0);
        r->ph.bpm = 150.0;
        r->run(1.0);
        check(r->tp->status[0].stretching.load(), "a 150 bpm suena estirado");
        r->run(2.2); r->waitIdle(0);
        char t[96]; std::snprintf(t, sizeof t, "fijado automatico a los 2 s: loop %.3f s (esperado 1,6)", r->tp->status[0].lenSecs.load());
        check(!r->tp->status[0].stretching.load() && std::abs(r->tp->status[0].lenSecs.load() - 2.005f * 120.0f / 150.0f) < 0.01f, t);
        r->run(3.3);
        const auto o = r->onsets();
        check(o.size() >= 2 && std::abs(o.back() - o[o.size() - 2] - 1.6) < 0.01, "periodo 1,6 s tras fijar");
    }

    std::printf("5b) Deriva, transposicion y clics con el tempo cambiado\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("tfollow", 1.0f); x.setP("fixmode", 1.0f); });
        r->ph.playing = true;
        recordBurstLoop(*r, 0);
        const double P = r->tp->status[0].lenSecs.load() * 120.0 / 97.0;
        r->ph.bpm = 97.0;
        r->run(1.0);
        r->run(40.0);
        const auto o = r->onsets();
        double worst = 0;
        for (size_t k = 1; k < o.size(); ++k) worst = std::max(worst, std::abs(std::fmod(o[k] - o[0] + P / 2, P) - P / 2));
        char t[128]; std::snprintf(t, sizeof t, "40 s a 97 bpm: %d golpes, desviacion maxima %.2f ms", (int) o.size(), worst * 1000.0);
        check(o.size() >= 14 && worst < 0.003, t);
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("tfollow", 1.0f); x.setP("fixmode", 1.0f); });
        r->ph.playing = true;
        recordBurstLoop(*r, 0, 220.0);
        r->ph.bpm = 100.0;
        r->note(67); r->run(3.0);
        std::vector<float> keep = r->last;
        const auto o = r->onsets();
        double st0 = 0.3; for (double x : o) if (x > 0.2 && x < 1.5) { st0 = x + 0.2; break; }
        r->last.assign(keep.begin() + (long) (st0 * r->sr), keep.begin() + (long) ((st0 + 1.0) * r->sr));
        char t[96]; std::snprintf(t, sizeof t, "+7 a 100 bpm: %.1f Hz (esperado 329.6)", r->freq(0.9));
        check(std::abs(r->freq(0.9) - 329.6) < 2.0, t);
    }
    {
        // clics: tono puro, cambios de slip, de tempo y fijado
        auto r = makeRig([](Rig& x) { x.setP("tfollow", 1.0f); });
        r->ph.playing = true;
        r->note(CnSelect1); r->run(0.02);
        r->inFreq = 220.0; r->note(CnRecord); r->run(2.0); r->note(CnRecord); r->run(0.05); r->inFreq = 0.0;
        r->run(1.0);
        std::vector<float> all;
        auto grab = [&](double secs) { r->run(secs); all.insert(all.end(), r->last.begin(), r->last.end()); };
        r->setP("slip1", 1.37f); grab(1.0);
        r->ph.bpm = 110.0; grab(1.5);
        r->setP("slip1", -0.6f); grab(1.0);
        grab(2.0);
        for (int k = 0; k < 60; ++k) { grab(0.02); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
        grab(1.0);
        r->ph.bpm = 120.0; grab(1.5);
        float md = 0; size_t mk = 0; for (size_t k = 1; k < all.size(); ++k) if (std::abs(all[k] - all[k - 1]) > md) { md = std::abs(all[k] - all[k - 1]); mk = k; }

        const float sine = (float) (2 * M_PI * 220.0 / r->sr * 0.3);
        char t[128]; std::snprintf(t, sizeof t, "salto maximo entre muestras %.4f (tono: %.4f)", md, sine);
        check(md < sine * 1.6f, t);
        check(std::abs(r->tp->status[0].nativeBpm.load() - 110.0f) < 0.01f, "fijado automatico a 110 durante la prueba");
    }

    {
        auto r = makeRig([](Rig& x) { x.setP("tfollow", 1.0f); x.setP("fixmode", 1.0f); });
        r->ph.playing = true;
        for (int l = 0; l < 4; ++l) recordBurstLoop(*r, l, 110.0 * (l + 1));
        r->ph.bpm = 93.0;
        r->run(1.0);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        r->run(10.0);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        char t[96]; std::snprintf(t, sizeof t, "CPU con 4 loopers estirados: %.1f%% del tiempo real", ms / 100.0);
        check(ms / 100.0 < 60.0, t);
    }

    std::printf("6) Medio tiempo / doble tiempo\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0, 220.0);
        r->note(CnHalf); r->run(9.0);
        auto o = r->onsets();
        double per = o.size() >= 2 ? o.back() - o[o.size() - 2] : 0;
        char t[96]; std::snprintf(t, sizeof t, "medio tiempo: periodo %.3f s (esperado 4)", per);
        check(std::abs(per - 4.0) < 0.02, t);
        r->note(CnHalf); r->note(CnDouble); r->run(3.0);
        o = r->onsets();
        per = o.size() >= 2 ? o.back() - o[o.size() - 2] : 0;
        std::snprintf(t, sizeof t, "doble tiempo: periodo %.3f s (esperado 1)", per);
        check(std::abs(per - 1.0) < 0.02, t);
        r->note(CnOverdub); r->run(0.2);
        check(r->st(0) != StOverdubbing, "no deja editar en doble tiempo (aviso)");
        r->note(CnDouble); r->run(1.0);
        check(!r->tp->status[0].stretching.load(), "vuelta a tiempo normal");
    }

    std::printf("7) Recortar, multiplicar, dividir, deshacer\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0, 220.0);
        const float L0 = r->tp->status[0].lenSecs.load();
        r->tp->requestJob(0, LareiraProcessor::JobTrim, 0.5, 0.0); r->waitIdle(0);
        char t[96]; std::snprintf(t, sizeof t, "recorte de 0,5 s: %.3f -> %.3f s", L0, r->tp->status[0].lenSecs.load());
        check(std::abs(r->tp->status[0].lenSecs.load() - (L0 - 0.5f)) < 0.002f, t);
        r->tp->requestJob(0, LareiraProcessor::JobUndo); r->waitIdle(0);
        check(std::abs(r->tp->status[0].lenSecs.load() - L0) < 0.002f, "deshacer edicion: longitud original");
        r->note(CnSelect1); r->tp->sendAction(AcMul3); r->waitIdle(0);
        check(std::abs(r->tp->status[0].lenSecs.load() - 3 * L0) < 0.002f, "x3");
        r->tp->sendAction(AcDiv2); r->waitIdle(0);
        check(std::abs(r->tp->status[0].lenSecs.load() - 1.5f * L0) < 0.002f, "/2");
        check(r->st(0) == StPlaying && r->rms() > 0.05f, "sigue sonando");
        r->note(CnOverdub); r->run(0.5); r->note(CnOverdub); r->run(0.2);
        check(r->st(0) == StPlaying, "el loop editado admite overdub");
        check(!r->nan, "sin NaN");
    }

    std::printf("8) Importar ajustado al compas y biblioteca\n");
    {
        auto dir = juce::File("/tmp/lareira_lib"); dir.deleteRecursively(); dir.createDirectory();
        auto r = makeRig();
        writeWav(dir.getChildFile("01_bajo.wav"), 1.9, 220.0, 48000.0);
        writeWav(dir.getChildFile("02_teclado.wav"), 4.3, 330.0, 44100.0);
        juce::String e;
        r->tp->importFile(0, dir.getChildFile("01_bajo.wav"), e); r->waitIdle(0); r->run(0.5);
        char t[96]; std::snprintf(t, sizeof t, "1,9 s a 120 bpm -> %.3f s (1 compas)", r->tp->status[0].lenSecs.load());
        check(std::abs(r->tp->status[0].lenSecs.load() - 2.0f) < 0.005f, t);
        check(std::abs(r->freq() - 220.0) < 1.0, "conserva el tono");
        r->tp->setLibraryFolder(dir);
        check(r->tp->libraryCount() == 2, "biblioteca con 2 ficheros");
        r->note(CnSelect2);
        r->queue.push_back(juce::MidiMessage::programChange(1, 1)); r->run(0.05); r->waitIdle(1);
        std::snprintf(t, sizeof t, "Program Change 1 -> looper 2: %s, %.3f s (2 compases)", r->tp->libraryName(1).toRawUTF8(), r->tp->status[1].lenSecs.load());
        check(r->tp->libraryName(1) == "02_teclado" && std::abs(r->tp->status[1].lenSecs.load() - 4.0f) < 0.005f, t);
        r->tp->sendAction(1 * 64 + AcLibNext); r->run(0.05); r->waitIdle(1); r->run(4.0);
        check(r->tp->libraryName(1) == "01_bajo" && r->tp->status[1].libIndex.load() == 0, "siguiente (vuelve al primero, al final del loop)");
        check(!r->nan, "sin NaN");
    }

    std::printf("9) Metronomo y comandos en grupo\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("metro", 1.0f); x.setP("metrolevel", -6.0f); });
        r->run(2.0);
        const auto o = r->onsets(0.1f);
        check(o.size() >= 3 && std::abs(o[1] - o[0] - 0.5) < 0.01, "clic cada 0,5 s a 120 bpm");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("group", 1.0f); });
        recordBurstLoop(*r, 0, 220.0);
        recordBurstLoop(*r, 1, 330.0);
        r->setP("kbd3", 0.0f); r->setP("kbd4", 0.0f);
        r->note(CnSelect1); r->note(CnMute); r->run(0.3);
        check(r->st(0) == StMuted && r->st(1) == StMuted, "MUTE en el looper 1 silencia los dos marcados");
    }

    if (argc > 1) {
        auto dir = juce::File("/tmp/lareira_lib");
        auto r = makeRig([](Rig& x) { x.setP("tfollow", 1.0f); x.setP("metro", 1.0f); x.setP("nparts", 1.0f); });
        r->ph.playing = true;
        recordBurstLoop(*r, 0, 220.0);
        recordBurstLoop(*r, 1, 330.0);
        r->tp->setLibraryFolder(dir);
        r->note(CnSelect3); r->queue.push_back(juce::MidiMessage::programChange(1, 1)); r->run(0.05); r->waitIdle(2);
        r->ph.bpm = 100.0; r->run(1.0);
        r->setP("slip2", 1.5f); r->setP("fine2", 12.0f);
        r->tp->trimA[1] = 0.25f; r->tp->trimB[1] = 0.5f;
        r->note(CnSelect2); r->run(0.3);
        std::unique_ptr<juce::AudioProcessorEditor> ed(r->tp->createEditor());
        ed->setVisible(true);
        std::function<void(juce::Component*)> clickPage = [&](juce::Component* c) {
            for (auto* ch : c->getChildren()) {
                if (auto* b = dynamic_cast<juce::TextButton*>(ch)) if (b->getButtonText() == "TIEMPO" && b->onClick) b->onClick();
                clickPage(ch);
            }
        };
        if (std::string(argv[1]).find("p2") != std::string::npos) clickPage(ed.get());
        if (auto* te = dynamic_cast<LareiraEditor*>(ed.get())) te->refreshAll();
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[1]); out.deleteFile(); juce::FileOutputStream os(out);
        juce::PNGImageFormat().writeImageToStream(img, os);
    }
    std::printf("\n%s (%d fallos)\n", fails ? "HAY FALLOS" : "TODO OK", fails);
    return fails ? 1 : 0;
}
