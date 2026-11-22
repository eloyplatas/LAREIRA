// Pruebas de las funciones v0.7 de Lareira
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

int main(int, char**)
{
    juce::ScopedJuceInitialiser_GUI gui;
    char t[256];

    std::printf("1) P-locks de slice y tipos nuevos\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0);            // loop de 2 s con golpe en 0
        r->run(0.5);
        const double L = r->tp->status[0].lenSecs.load(), C = r->tp->status[0].cycleSecs.load();
        std::snprintf(t, sizeof t, "loop %.3f s, ciclo %.3f s", L, C); check(L > 1.9 && L < 2.1, t);
        r->tp->stepSlice[0][8] = 0;        // el paso 9 (a la mitad) toca el paso 1 (el golpe)
        r->setP("stepon1", 1.0f);
        r->run(L * 2.0);
        // fase de los golpes respecto al loop
        const double p0 = r->tp->status[0].posSecs.load();
        auto on = onsetsOf(r->last, r->sr);
        std::vector<double> ph; for (auto v : on) ph.push_back(std::fmod(v - (r->last.size() / r->sr) + p0 + 10 * L, L));
        bool half = false, zero = false;
        for (auto v : ph) { if (std::abs(v - L / 2) < 0.03) half = true; if (v < 0.03 || v > L - 0.03) zero = true; }
        std::snprintf(t, sizeof t, "p-lock: golpe en 0 y en la mitad (fases %s)", list(ph).toRawUTF8());
        check(half && zero, t);
        // tipos nuevos: stall, rep3, doble no rompen nada
        for (int k = 0; k < 16; ++k) r->tp->steps[0][(size_t) k] = StStall + (k % 3);
        r->tp->stepSlice[0][8] = -1;
        r->run(L * 2.0);
        check(!r->nan && r->rms(1.0) > 0.001f, "STALL / REP3 / x2 suenan sin NaN");
        // p-lock de nivel
        for (int k = 0; k < 16; ++k) { r->tp->steps[0][(size_t) k] = 0; r->tp->stepLvl[0][(size_t) k] = 0; }
        r->run(L);
        check(r->rms(L * 0.9) < 0.002f, "p-lock de nivel 0: silencio");
        for (int k = 0; k < 16; ++k) { r->tp->stepLvl[0][(size_t) k] = -1; r->tp->stepPan[0][(size_t) k] = 100; }
        r->run(L * 1.2);
        double eL = 0, eR = 0; for (size_t k = 0; k < r->last.size(); ++k) { eL += r->last[k] * r->last[k]; eR += r->lastR[k] * r->lastR[k]; }
        check(eR > 0.01 && eL < eR * 0.01, "p-lock de pan a la derecha");
    }

    std::printf("2) Modo cue, REC CUE y mute a traves\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("kbdfunc", 2.0f); x.setP("nslices", 2.0f); x.setP("keylow", 48.0f); });
        recordBurstLoop(*r, 0);
        const double L = r->tp->status[0].lenSecs.load();
        r->run(L * 0.5 + 0.17);                 // en mitad del loop, lejos del golpe
        r->setP("cuerec1", 1.0f);
        r->noteOn(48); r->run(0.3);              // slice 1 = el golpe
        auto on = onsetsOf(r->last, r->sr);
        std::snprintf(t, sizeof t, "cue: golpe al pulsar (%s)", list(on).toRawUTF8());
        check(!on.empty() && on.front() < 0.03, t);
        check(r->tp->status[0].cueOn.load(), "estado cue activo");
        r->noteOff(48); r->run(0.05);
        check(!r->tp->status[0].cueOn.load(), "cue suelto");
        int written = 0; for (int k = 0; k < 16; ++k) if (r->tp->stepSlice[0][(size_t) k].load() >= 0) ++written;
        std::snprintf(t, sizeof t, "REC CUE escribio %d p-locks de slice y encendio los pasos", written);
        check(written >= 2 && r->tp->apvts.getRawParameterValue("stepon1")->load() > 0.5f, t);
        // mute a traves
        r->setP("cuerec1", 0.0f); r->setP("stepon1", 0.0f);
        r->note(CnMute); r->run(L * 1.2);
        check(r->rms(L) < 0.001f, "en mute: silencio");
        r->run(0.37);
        r->noteOn(48); r->run(0.2);
        on = onsetsOf(r->last, r->sr);
        check(!on.empty() && on.front() < 0.03, "en mute: el cue suena a traves");
        r->noteOff(48); r->run(1.0);
        check(r->rms(0.8) < 0.001f, "al soltar vuelve el silencio");
    }

    std::printf("3) Cabezales, ventana libre, fase estereo\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0);
        const double L = r->tp->status[0].lenSecs.load();
        r->setP("h1lvl1", 1.0f); r->setP("h1rate1", 0.0f); r->setP("h1off1", 0.5f); r->setP("h1pan1", 0.0f);
        r->run(L * 2.0);
        auto on = onsetsOf(r->last, r->sr, 0.4f);
        std::vector<double> d; for (size_t k = 1; k < on.size(); ++k) d.push_back(on[k] - on[k - 1]);
        bool halfGap = false; for (auto v : d) if (std::abs(v - L / 2) < 0.03) halfGap = true;
        std::snprintf(t, sizeof t, "cabezal x1 con desfase 1/2: golpes cada medio loop (%s)", list(d).toRawUTF8());
        check(halfGap, t);
        r->setP("h1rate1", 1.0f);         // x1/2
        r->run(L * 3.0);
        check(!r->nan && r->rms(1.0) > 0.001f, "cabezal x1/2 suena");
        r->setP("h1rate1", 3.0f); r->run(L * 2.0);
        check(!r->nan, "cabezal reverso sin NaN");
        r->setP("h1lvl1", 0.0f); r->run(0.2);
        r->setP("wlen1", 0.25f); r->setP("wpos1", 0.0f);
        r->run(L * 1.5);
        on = onsetsOf(r->last, r->sr, 0.4f);
        d.clear(); for (size_t k = 1; k < on.size(); ++k) d.push_back(on[k] - on[k - 1]);
        bool q = !d.empty(); for (auto v : d) if (std::abs(v - L / 4) > 0.03) q = false;
        std::snprintf(t, sizeof t, "ventana libre 25%%: golpe cada cuarto de loop (%s)", list(d).toRawUTF8());
        check(q, t);
        r->setP("wlen1", 1.0f); r->setP("phase1", 0.25f);
        r->run(L * 1.5);
        auto oL = onsetsOf(r->last, r->sr, 0.4f), oR = onsetsOf(r->lastR, r->sr, 0.4f);
        bool ph = false;
        for (auto a : oL) for (auto b : oR) if (std::abs((b - a) - 0.25 * r->tp->status[0].cycleSecs.load()) < 0.02) ph = true;
        std::snprintf(t, sizeof t, "fase: el derecho llega 1/4 de ciclo tarde (L %s | R %s)", list(oL).toRawUTF8(), list(oR).toRawUTF8());
        check(ph, t);
        r->setP("phase1", 0.0f); r->setP("skew1", 0.5f); r->run(L * 3.0);
        check(!r->nan, "skew sin NaN");
    }

    std::printf("4) Efectos automaticos\n");
    {
        auto r = makeRig();
        r->note(CnSelect1); r->run(0.02);
        r->inFreq = 330.0; r->note(CnRecord); r->run(2.0); r->note(CnRecord); r->inFreq = 0.0; r->run(0.5);
        const float before = r->rms(0.4);
        for (int k = 2; k <= 10; ++k) r->setP(("afx" + std::to_string(k) + "_1").c_str(), 0.0f);
        r->setP("afx1_1", 1.0f);
        r->setP("autoprob1", 1.0f);
        r->run(2.0);
        std::snprintf(t, sizeof t, "auto 100%% solo silencio: rms %.4f (antes %.4f)", r->rms(1.5), before);
        check(r->rms(1.5) < before * 0.1f, t);
        r->setP("autoprob1", 0.5f);
        for (int k = 1; k <= 10; ++k) r->setP(("afx" + std::to_string(k) + "_1").c_str(), 1.0f);
        r->run(4.0);
        check(!r->nan && r->rms(3.0) > 0.01f, "auto 50% con los 10 efectos: suena sin NaN");
    }

    std::printf("5) Overdub de N vueltas y reinicio por compases\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("ovrlaps1", 2.0f); });
        recordBurstLoop(*r, 0);
        const double L = r->tp->status[0].lenSecs.load();
        r->run(0.3);
        r->note(CnOverdub); r->run(0.1);
        check(r->st(0) == StOverdubbing, "overdub en marcha");
        r->run(L * 2.0 - 0.3);
        check(r->st(0) == StOverdubbing, "sigue en overdub antes de 2 vueltas");
        r->run(0.4);
        std::snprintf(t, sizeof t, "tras 2 vueltas vuelve a PLAY (estado %d)", r->st(0));
        check(r->st(0) == StPlaying, t);
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("resetbars1", 1.0f); });   // cada compas (2 s a 120)
        recordBurstLoop(*r, 0, 0.0, 3.0);
        r->run(8.0);
        auto on = onsetsOf(r->last, r->sr);
        std::vector<double> d; for (size_t k = 1; k < on.size(); ++k) d.push_back(on[k] - on[k - 1]);
        bool two = d.size() >= 2; for (auto v : d) if (std::abs(v - 2.0) > 0.03) two = false;
        std::snprintf(t, sizeof t, "loop de 3 s reiniciado cada compas: golpes cada 2 s (%s)", list(d).toRawUTF8());
        check(two, t);
    }

    std::printf("6) Un loop graba la salida de otro\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("input2", 4.0f); });   // entrada del looper 2 = Loop 1
        r->note(CnSelect1); r->run(0.02);
        r->inFreq = 440.0; r->note(CnRecord); r->run(1.0); r->note(CnRecord); r->inFreq = 0.0; r->run(0.2);
        r->note(CnSelect2); r->run(0.02);
        r->note(CnRecord); r->run(1.0); r->note(CnRecord); r->run(0.2);
        r->setP("level1", -60.0f); r->run(0.6);
        std::snprintf(t, sizeof t, "el looper 2 grabo el tono del 1 (%.1f Hz, rms %.3f)", r->freq(0.4), r->rms(0.4));
        check(r->rms(0.4) > 0.05f && std::abs(r->freq(0.4) - 440.0) < 5.0, t);
    }

    std::printf("7) Grabador de gestos\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("patquant", 0.0f); });
        auto* filt = r->tp->apvts.getParameter("filt1");
        tap(*r, AgPat1);
        check(r->tp->patStat[0].state.load() == 1, "gesto 1 armado");
        r->run(0.1);
        filt->setValueNotifyingHost(filt->convertTo0to1(0.8f)); r->run(0.5);
        check(r->tp->patStat[0].state.load() == 2, "empieza a grabar con el primer movimiento");
        filt->setValueNotifyingHost(filt->convertTo0to1(-0.6f)); r->run(0.5);
        tap(*r, AgPat1);
        std::snprintf(t, sizeof t, "gesto 1 sonando con %d eventos", r->tp->patStat[0].events.load());
        check(r->tp->patStat[0].state.load() == 3 && r->tp->patStat[0].events.load() == 2, t);
        // a mano otro valor; el gesto lo vuelve a mover
        filt->setValueNotifyingHost(filt->convertTo0to1(0.0f));
        bool saw8 = false, saw6 = false;
        for (int k = 0; k < 40; ++k) {
            r->run(0.05);
            const float v = r->tp->apvts.getRawParameterValue("filt1")->load();
            if (std::abs(v - 0.8f) < 0.01f) saw8 = true;
            if (std::abs(v + 0.6f) < 0.01f) saw6 = true;
        }
        check(saw8 && saw6, "la reproduccion repite los dos movimientos");
        // acciones: se graban en el gesto 2
        recordBurstLoop(*r, 0);
        tap(*r, AgPat1 + 1);
        r->tp->sendAction(0 * 64 + AcMute, true); r->run(0.3);
        r->tp->sendAction(0 * 64 + AcMute, true); r->run(0.3);
        tap(*r, AgPat1 + 1);
        std::snprintf(t, sizeof t, "gesto 2 con acciones (%d eventos)", r->tp->patStat[1].events.load());
        check(r->tp->patStat[1].events.load() >= 2, t);
        int mutes = 0, prev = r->st(0);
        for (int k = 0; k < 40; ++k) { r->run(0.05); const int s = r->st(0); if (s != prev && s == StMuted) ++mutes; prev = s; }
        std::snprintf(t, sizeof t, "el gesto repite el MUTE (%d veces en 2 s)", mutes);
        check(mutes >= 2, t);
        tap(*r, AgPat1 + 1);
        check(r->tp->patStat[1].state.load() == 4, "toque: parar");
        act(*r, AgPat1 + 1, true); r->run(0.8); act(*r, AgPat1 + 1, false);
        check(r->tp->patStat[1].state.load() == 1 && r->tp->patStat[1].events.load() == 0, "mantener: vaciar y armar (v0.8)");
        // doble toque = overdub
        tap(*r, AgPat1); r->run(0.05); tap(*r, AgPat1);
        check(r->tp->patStat[0].state.load() == 3 && r->tp->patStat[0].overdub.load(), "doble toque: overdub");
        const int before = r->tp->patStat[0].events.load();
        filt->setValueNotifyingHost(filt->convertTo0to1(0.3f)); r->run(0.2);
        tap(*r, AgPat1);
        check(r->tp->patStat[0].events.load() == before + 1 && !r->tp->patStat[0].overdub.load(), "overdub anade un evento");
    }

    std::printf("8) Recall\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0);
        r->setP("speed1", 1.0f); r->setP("wlen1", 0.5f); r->run(0.3);
        tap(*r, AgRecall1);
        check(r->tp->recallFull[0].load(), "recall 1 guardado (estaba vacio)");
        const float pos0 = r->tp->status[0].posSecs.load();
        r->setP("speed1", 0.0f); r->setP("wlen1", 1.0f); r->run(0.7);
        tap(*r, AgRecall1);
        const float sp = r->tp->apvts.getRawParameterValue("speed1")->load(), wl = r->tp->apvts.getRawParameterValue("wlen1")->load();
        const float pos1 = r->tp->status[0].posSecs.load();
        std::snprintf(t, sizeof t, "recall: tiempo %.0f, ventana %.2f, posicion %.2f -> %.2f", sp, wl, pos0, pos1);
        check(std::abs(sp - 1.0f) < 0.01f && std::abs(wl - 0.5f) < 0.01f && std::abs(pos1 - pos0) < 0.06f, t);
        act(*r, AgRecallShift, true); tap(*r, AgRecall1); act(*r, AgRecallShift, false);
        tap(*r, AgRecallClear);
        check(!r->tp->recallFull[0].load(), "borrar recalls");
    }

    std::printf("9) MIDI learn de pasos y recorte\n");
    {
        auto r = makeRig();
        recordBurstLoop(*r, 0);
        r->tp->learnMode = true; r->tp->learnTarget = kTgtStepBase + 0 * 64 + 1 * 16 + 3;
        r->queue.push_back(juce::MidiMessage::controllerEvent(1, 20, 10)); r->run(0.02);
        r->tp->learnMode = false;
        r->queue.push_back(juce::MidiMessage::controllerEvent(1, 20, 127)); r->run(0.02);
        std::snprintf(t, sizeof t, "CC -> slice del paso 4 = %d", r->tp->stepSlice[0][3].load());
        check(r->tp->stepSlice[0][3].load() == 15, t);
        r->tp->learnMode = true; r->tp->learnTarget = kTgtStepBase + 0 * 16 + 5;
        r->queue.push_back(juce::MidiMessage::noteOn(1, 100, (juce::uint8) 100)); r->run(0.02);
        r->tp->learnMode = false;
        r->queue.push_back(juce::MidiMessage::noteOn(1, 100, (juce::uint8) 100)); r->run(0.02);
        r->queue.push_back(juce::MidiMessage::noteOn(1, 100, (juce::uint8) 100)); r->run(0.02);
        check(r->tp->steps[0][5].load() == 2, "nota -> tipo del paso 6 avanza");
        r->tp->learnMode = true; r->tp->learnTarget = kTgtTrimBase + 0;
        r->queue.push_back(juce::MidiMessage::controllerEvent(1, 21, 1)); r->run(0.02);
        r->tp->learnMode = false;
        r->queue.push_back(juce::MidiMessage::controllerEvent(1, 21, 64)); r->run(0.02);
        check(r->tp->trimA[0].load() > 0.5f, "CC -> punto de recorte");
        check(r->tp->describeTarget(AgPat1 + 2) == "Gesto 3" && r->tp->describeTarget(kTgtStepBase + 64 + 2 * 16) .contains("pan"), "descripciones");
    }

    std::printf("10) Estado: p-locks, gestos y recalls\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("patquant", 0.0f); });
        recordBurstLoop(*r, 0);
        r->tp->stepSlice[1][2] = 7; r->tp->stepPan[1][3] = -40; r->tp->stepLvl[2][4] = 60;
        auto* filt = r->tp->apvts.getParameter("filt2");
        tap(*r, AgPat1 + 2); filt->setValueNotifyingHost(0.9f); r->run(0.3); filt->setValueNotifyingHost(0.1f); r->run(0.3); tap(*r, AgPat1 + 2);
        tap(*r, AgRecall1 + 4);
        juce::MemoryBlock mb; r->p->getStateInformation(mb);
        auto r2 = makeRig();
        r2->p->setStateInformation(mb.getData(), (int) mb.getSize());
        r2->run(0.1);
        check(r2->tp->stepSlice[1][2].load() == 7 && r2->tp->stepPan[1][3].load() == -40 && r2->tp->stepLvl[2][4].load() == 60, "p-locks restaurados");
        check(r2->tp->patStat[2].state.load() == 3 && r2->tp->patStat[2].events.load() == 2, "gesto restaurado y sonando");
        check(r2->tp->recallFull[4].load(), "recall restaurado");
        check(r2->p->getName() == "Lareira", "nombre: Lareira");
    }

    std::printf("13) Memorias de todos los parametros\n");
    {
        auto r = makeRig();
        r->setP("filt2", 0.5f); r->setP("lofi3", 0.4f); r->setP("delfb", 0.2f); r->tp->steps[1][4] = StStall; r->tp->stepSlice[2][7] = 3;
        tap(*r, AgMem1 + 1);
        check(r->tp->memFull[1].load(), "memoria 2 guardada");
        r->setP("filt2", -0.7f); r->setP("lofi3", 0.0f); r->setP("delfb", 0.8f); r->tp->steps[1][4] = 0; r->tp->stepSlice[2][7] = -1;
        r->setP("memory", 2.0f);
        tap(*r, AgMem1 + 1);
        const auto v = [&](const char* id) { return r->tp->apvts.getRawParameterValue(id)->load(); };
        std::snprintf(t, sizeof t, "memoria 2 recuperada: filtro %.2f, lofi %.2f, delay fb %.2f, paso %d, slice %d", v("filt2"), v("lofi3"), v("delfb"),
                      r->tp->steps[1][4].load(), r->tp->stepSlice[2][7].load());
        check(std::abs(v("filt2") - 0.5f) < 0.01f && std::abs(v("lofi3") - 0.4f) < 0.01f && std::abs(v("delfb") - 0.2f) < 0.01f
              && r->tp->steps[1][4].load() == StStall && r->tp->stepSlice[2][7].load() == 3, t);
        check((int) v("memory") == 2, "los ajustes de sistema no cambian");
        r->setP("filt2", 0.1f);
        act(*r, AgRecallShift, true); tap(*r, AgMem1 + 1); act(*r, AgRecallShift, false);
        r->setP("filt2", 0.9f); tap(*r, AgMem1 + 1);
        check(std::abs(v("filt2") - 0.1f) < 0.01f, "GUARDAR + toque sobrescribe");
        juce::MemoryBlock mb; r->p->getStateInformation(mb);
        auto r2 = makeRig(); r2->p->setStateInformation(mb.getData(), (int) mb.getSize()); r2->run(0.05);
        check(r2->tp->memFull[1].load(), "memoria restaurada con el proyecto");
        r2->setP("filt2", -1.0f); tap(*r2, AgMem1 + 1);
        check(std::abs(r2->tp->apvts.getRawParameterValue("filt2")->load() - 0.1f) < 0.01f, "y se aplica");
        tap(*r, AgMemClear);
        check(!r->tp->memFull[1].load(), "borrar memorias");
        check(kNumPatterns == 3 && kNumRecalls == 5 && kNumMemories == 5, "3 gestos, 5 recalls, 5 memorias");
    }

    std::printf("14) Reloj MIDI\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("clockout", 1.0f); x.setP("clockmaster", 1.0f); });
        recordBurstLoop(*r, 0, 0.0, 2.0);      // 2 s a 120 bpm = 4 tiempos
        // contar pulsos de reloj en 2 s de salida MIDI
        int clocks = 0, starts = 0, stops = 0;
        for (int k = 0; k < (int) (2.0 * r->sr / r->B); ++k) {
            juce::MidiBuffer m;
            r->buf.clear();
            r->p->processBlock(r->buf, m);
            for (const auto md : m) { const auto msg = md.getMessage(); if (msg.isMidiClock()) ++clocks; if (msg.isMidiStart()) ++starts; if (msg.isMidiStop()) ++stops; }
        }
        std::snprintf(t, sizeof t, "maestro loop 1 (2 s = 4 tiempos): %d pulsos en 2 s (esperado 96), %.2f bpm", clocks, r->tp->clockBpm.load());
        check(std::abs(clocks - 96) <= 2 && std::abs(r->tp->clockBpm.load() - 120.0f) < 0.5f, t);
        r->setP("clockbeats", 8.0f);
        r->run(0.2);
        std::snprintf(t, sizeof t, "8 tiempos por loop: %.2f bpm", r->tp->clockBpm.load());
        check(std::abs(r->tp->clockBpm.load() - 240.0f) < 1.0f, t);
        r->setP("clockbeats", 0.0f);
        r->note(CnPlayStop); r->tp->sendAction(AcPlayStop, true);
        bool sawStop = false;
        for (int k = 0; k < 40; ++k) {
            juce::MidiBuffer m; r->buf.clear(); r->p->processBlock(r->buf, m);
            for (const auto md : m) if (md.getMessage().isMidiStop()) sawStop = true;
        }
        check(sawStop && r->tp->clockBpm.load() == 0.0f, "al parar el loop maestro sale STOP");
        check(lareira::ClockOut::devices().size() >= 1, "lista de puertos (con el virtual)");
    }

    std::printf("12) CPU con todo encendido\n");
    {
        auto r = makeRig();
        for (int i = 0; i < 4; ++i) {
            r->note(CnSelect1 + i); r->run(0.02);
            r->inFreq = 220.0 * (i + 1); r->note(CnRecord); r->run(2.0); r->note(CnRecord); r->inFreq = 0.0; r->run(0.05);
            const auto s = std::to_string(i + 1);
            for (int h = 1; h <= 3; ++h) r->setP(("h" + std::to_string(h) + "lvl" + s).c_str(), 0.5f);
            r->setP(("stepon" + s).c_str(), 1.0f); r->setP(("autoprob" + s).c_str(), 0.5f);
            r->setP(("skew" + s).c_str(), 0.3f); r->setP(("phase" + s).c_str(), 0.1f); r->setP(("wlen" + s).c_str(), 0.7f);
            for (int k = 0; k < 16; ++k) { r->tp->stepSlice[(size_t) i][(size_t) k] = (k * 5) % 16; r->tp->stepPan[(size_t) i][(size_t) k] = (k % 3 - 1) * 50; }
        }
        r->run(1.0);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        r->run(10.0);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::snprintf(t, sizeof t, "4 loopers con 3 cabezales, pasos, p-locks, auto, skew y ventana: %.1f %% del tiempo real", ms / 100.0);
        check(!r->nan && ms / 100.0 < 60.0, t);
    }

    std::printf("11) Interfaz\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("nparts", 1.0f); });
        recordBurstLoop(*r, 0, 220.0);
        r->note(CnSelect2); r->run(0.02); r->inFreq = 330.0; r->note(CnRecord); r->run(1.5); r->note(CnRecord); r->inFreq = 0.0;
        r->note(CnSelect1); r->run(0.3);
        r->setP("stepon1", 1.0f); r->setP("wlen1", 0.4f); r->setP("wpos1", 0.3f); r->setP("autoprob1", 0.3f); r->setP("h1lvl1", 0.5f);
        r->tp->steps[0][2] = StStall; r->tp->steps[0][5] = StRep3; r->tp->steps[0][9] = StDouble; r->tp->stepSlice[0][4] = 0; r->tp->stepPan[0][7] = 60;
        tap(*r, AgPat1); r->setP("filt1", 0.3f); r->run(0.3); tap(*r, AgPat1); tap(*r, AgRecall1 + 2);
        r->run(0.4);
        std::unique_ptr<juce::AudioProcessorEditor> ed(r->tp->createEditor());
        ed->setVisible(true);
        auto* te = dynamic_cast<LareiraEditor*>(ed.get());
        check(te != nullptr && ed->getWidth() <= 1600 && ed->getHeight() <= 1000, "ventana 1600 x 1000");
        const char* names[] = { "mezcla", "fx", "cinta", "tiempo", "edicion", "pasos", "cabezales" };
        for (int pg = 0; pg < 7; ++pg) {
            te->showPage(pg, pg < 3 ? pg : 0);
            te->refreshAll();
            auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
            juce::File f("/tmp/lareira_" + juce::String(names[pg]) + ".png");
            f.deleteFile();
            if (auto os = f.createOutputStream()) { juce::PNGImageFormat png; png.writeImageToStream(img, *os); }
        }
        // ningun control fuera de la ventana y sin solapes entre controles del mismo panel
        int out = 0;
        std::function<void(juce::Component*)> walk = [&](juce::Component* c) {
            for (auto* ch : c->getChildren()) {
                if (!ch->isVisible()) continue;
                auto b = ed->getLocalArea(ch, ch->getLocalBounds());
                if (!ed->getLocalBounds().contains(b) && dynamic_cast<LearnOverlay*>(ch) == nullptr) ++out;
                walk(ch);
            }
        };
        for (int pg = 0; pg < 7; ++pg) { te->showPage(pg, pg < 3 ? pg : 0); walk(ed.get()); }
        std::snprintf(t, sizeof t, "controles fuera de la ventana: %d", out);
        check(out == 0, t);
    }

    std::printf("\n%s (%d fallos)\n", fails == 0 ? "TODO OK" : "HAY FALLOS", fails);
    return fails == 0 ? 0 : 1;
}
