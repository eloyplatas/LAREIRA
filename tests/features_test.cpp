// Pruebas de las funciones v0.4 de Lareira
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>
#include <vector>
#include <cmath>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
using namespace lareira;

static int fails = 0;
static void check(bool ok, const char* what) { std::printf("  [%s] %s\n", ok ? " ok " : "FALLO", what); if (!ok) ++fails; }

struct Rig {
    std::unique_ptr<juce::AudioProcessor> p;
    LareiraProcessor* tp = nullptr;
    double sr = 48000.0; int B = 512; long pos = 0;
    double inFreq = 0.0; float inAmp = 0.3f;
    juce::AudioBuffer<float> buf { 2, 512 };
    std::vector<juce::MidiMessage> queue;
    std::vector<float> last;   // ultima salida (L)
    bool nan = false;
    void setP(const char* id, float v) { auto* q = tp->apvts.getParameter(id); q->setValueNotifyingHost(q->convertTo0to1(v)); }
    void note(int n, int ch = 1) { queue.push_back(juce::MidiMessage::noteOn(ch, n, (juce::uint8) 100)); queue.push_back(juce::MidiMessage::noteOff(ch, n)); }
    void noteOn(int n, int ch = 1) { queue.push_back(juce::MidiMessage::noteOn(ch, n, (juce::uint8) 100)); }
    void noteOff(int n, int ch = 1) { queue.push_back(juce::MidiMessage::noteOff(ch, n)); }
    void run(double secs) {
        const long N = (long) (secs * sr);
        last.clear();
        for (long k = 0; k < N; k += B) {
            buf.clear();
            for (int i = 0; i < B; ++i) {
                const double t = (pos + i) / sr;
                const float s = inFreq > 0 ? (float) (inAmp * std::sin(2 * M_PI * inFreq * t)) : 0.0f;
                buf.setSample(0, i, s); buf.setSample(1, i, s);
            }
            juce::MidiBuffer m;
            for (auto& q : queue) m.addEvent(q, 0);
            queue.clear();
            p->processBlock(buf, m);
            for (int i = 0; i < B; ++i) { const float v = buf.getSample(0, i); if (!std::isfinite(v)) nan = true; last.push_back(v); }
            pos += B;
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
    int st(int i) const { return tp->status[(size_t) i].state.load(); }
};

static std::unique_ptr<Rig> makeRig(std::function<void(Rig&)> pre = {})
{
    auto r = std::make_unique<Rig>();
    r->p.reset(createPluginFilter());
    r->tp = dynamic_cast<LareiraProcessor*>(r->p.get());
    r->setP("monitor", 0.0f);
    r->setP("midimode", 1.0f);       // looper seleccionado
    r->setP("sync", 0.0f);           // sin sincronia
    r->setP("quant", 0.0f);
    if (pre) pre(*r);
    r->p->setRateAndBufferSizeDetails(r->sr, r->B);
    r->p->prepareToPlay(r->sr, r->B);
    return r;
}

static void recordLoop(Rig& r, int loop, double freq, double len = 2.0)
{
    r.note(CnSelect1 + loop);
    r.inFreq = freq; r.note(CnRecord); r.run(len); r.note(CnRecord); r.run(0.05); r.inFreq = 0.0;
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    std::printf("1) PLAY/STOP: fundido, final de loop, doble pulsacion, ALL START/STOP\n");
    {
        auto r = makeRig();
        recordLoop(*r, 0, 220.0);
        r->run(0.5);
        const float base = r->rms();
        check(r->st(0) == StPlaying && base > 0.1f, "loop 1 grabado y sonando");
        r->setP("stopmode1", 1.0f); r->setP("fadetime", 1.0f);
        r->note(CnPlayStop); r->run(0.5);
        const float mid = r->rms(0.05);
        r->run(0.7);
        check(mid > 0.2f * base && mid < 0.8f * base, "fundido de salida a medio camino");
        check(r->rms(0.05) < 1e-4f && r->st(0) == StMuted, "parado y en mute al terminar el fundido");
        r->note(CnPlayStop); r->run(0.3);
        check(r->rms() > 0.8f * base, "PLAY vuelve a sonar");
        r->run(0.3);   // fuera de la ventana de doble pulsacion
        r->setP("stopmode1", 2.0f);
        r->note(CnPlayStop); r->run(0.1);
        check(r->tp->status[0].stopPending.load() && r->rms(0.05) > 0.5f * base, "parada al final: pendiente, sigue sonando");
        r->run(2.2);
        check(r->rms(0.1) < 1e-4f && !r->tp->status[0].stopPending.load(), "parada al final del loop ejecutada");
        r->note(CnPlayStop); r->run(0.5);
        r->note(CnPlayStop); r->run(0.02); r->note(CnPlayStop); r->run(0.1);
        check(r->rms(0.05) < 1e-4f, "doble pulsacion: parada inmediata");
        recordLoop(*r, 1, 330.0);
        r->setP("stopmode1", 0.0f);
        r->note(CnAllStartStop); r->run(0.4);      // el looper 2 suena -> ALL STOP
        check(r->rms(0.05) < 1e-4f && r->tp->status[1].stopped.load(), "ALL STOP para todo");
        r->note(CnAllStartStop); r->run(0.4);
        check(r->rms() > 0.1f && !r->tp->status[0].stopped.load() && !r->tp->status[1].stopped.load(), "ALL START arranca todo");
        r->note(CnSelect1);
        r->noteOn(CnRecord); r->run(1.0); r->noteOff(CnRecord); r->run(0.1);
        check(r->st(0) == StOff, "pulsacion larga de REC borra el loop");
        check(!r->nan, "sin NaN");
    }

    std::printf("2) Partes A/B\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("nparts", 1.0f); });
        check(r->tp->numParts.load() == 2, "2 partes por looper");
        recordLoop(*r, 0, 220.0);
        r->run(0.5);
        r->note(CnPartB); r->run(0.3);
        check(r->tp->status[0].part.load() == 0 && r->tp->status[0].pendingPart.load() == 1, "cambio a B pendiente hasta el final del loop");
        r->run(2.0);
        check(r->tp->status[0].part.load() == 1, "parte B activa tras la vuelta");
        r->inFreq = 330.0; r->note(CnRecord); r->run(2.0); r->note(CnRecord); r->run(0.05); r->inFreq = 0.0;
        r->run(0.6);
        check(std::abs(r->freq() - 330.0) < 3.0, "parte B suena a 330 Hz");
        r->note(CnPartA); r->run(2.2);
        check(r->tp->status[0].part.load() == 0 && std::abs(r->freq() - 220.0) < 3.0, "vuelta a parte A (220 Hz)");
        check(r->tp->status[0].partsUsed.load() == 3, "las dos partes tienen audio");
        check(!r->nan, "sin NaN");
    }

    std::printf("3) Secuencia de transposicion\n");
    {
        auto r = makeRig();
        recordLoop(*r, 0, 220.0);
        r->note(CnSeqRec); r->run(0.05);
        r->note(60); r->run(0.1); r->note(67); r->run(0.1); r->note(64); r->run(0.1);
        r->note(CnSeqRec); r->run(0.05);
        check(r->tp->status[0].seqOn.load() && r->tp->status[0].seqLen.load() == 3, "secuencia de 3 pasos grabada y en marcha");
        int seen[3] = {}; int lastStep = -1, changes = 0;
        for (int k = 0; k < 70; ++k) {
            r->run(0.1);
            const int s = r->tp->status[0].seqStep.load();
            if (s != lastStep) { ++changes; lastStep = s; }
            seen[juce::jlimit(0, 2, s)] = 1;
        }
        check(seen[0] && seen[1] && seen[2] && changes >= 3, "avanza un paso por vuelta");
        check(r->tp->status[0].wantSemis.load() == r->tp->status[0].seqSemis[(size_t) r->tp->status[0].seqStep.load()].load(), "transposicion = paso actual");
        r->note(CnSeqOnOff); r->run(0.1);
        check(!r->tp->status[0].seqOn.load(), "SEQ ON/OFF la para");
    }

    std::printf("4) Modo Cinta (varispeed), glide, pitch bend\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("tmode", 1.0f); });
        recordLoop(*r, 0, 220.0);
        r->note(72); r->run(1.0);   // +12
        check(r->tp->status[0].tape.load(), "lector de cinta activo");
        check(std::abs(r->freq() - 440.0) < 4.0, "cinta +12 = 440 Hz");
        r->queue.push_back(juce::MidiMessage::pitchWheel(1, 16383)); r->run(0.6);
        check(std::abs(r->freq() - 440.0 * std::pow(2.0, 2.0 / 12.0)) < 6.0, "pitch bend +2 semitonos");
        r->queue.push_back(juce::MidiMessage::pitchWheel(1, 8192));
        r->setP("glide", 500.0f);
        r->note(60); r->run(0.15);
        const double fMid = r->freq(0.05);
        r->run(1.0);
        check(fMid > 230.0 && fMid < 430.0, "glide: frecuencia intermedia durante el deslizamiento");
        check(std::abs(r->freq() - 220.0) < 3.0, "glide llega a 220 Hz");
        check(!r->nan, "sin NaN");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("glide", 400.0f); });
        recordLoop(*r, 0, 220.0);
        r->run(1.0);
        r->note(67); r->run(0.12);
        const double fMid = r->freq(0.05);
        r->run(1.5);
        check(fMid > 225.0 && fMid < 325.0, "glide en modo pitch: frecuencia intermedia");
        check(std::abs(r->freq() - 329.6) < 4.0, "glide en modo pitch llega a +7");
        r->setP("formant", 1.0f); r->run(1.0);
        check(std::abs(r->freq() - 329.6) < 4.0 && !r->nan, "formantes activados sin romper la afinacion");
    }

    std::printf("5) Armonizador\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("harm", 3.0f); x.setP("hkey", 0.0f); x.setP("hscale", 0.0f); });
        recordLoop(*r, 0, 220.0);
        r->note(62); r->run(1.5);   // Re en Do mayor -> Re menor (2,5,9)
        auto& S = r->tp->status[0];
        check(S.chordN.load() == 3 && S.chord[0].load() == 2 && S.chord[1].load() == 5 && S.chord[2].load() == 9, "triada diatonica de Re: +2 +5 +9");
        r->setP("harm", 4.0f); r->note(67); r->run(1.0);
        check(S.chordN.load() == 4 && S.chord[3].load() == 17, "septima de Sol: +7 +11 +14 +17");
        check(r->rms() > 0.05f && !r->nan, "acorde suena sin NaN");
    }

    std::printf("6) Modificadores\n");
    {
        auto r = makeRig();
        recordLoop(*r, 0, 220.0);
        r->run(0.5);
        const float base = r->rms();
        const char* names[] = { "win1", "stut1", "scr1", "filt1", "wear1", "tape1" };
        const float vals[] = { 2.0f, 1.0f, 1.0f, 0.8f, 1.0f, 1.0f };
        for (int k = 0; k < 6; ++k) {
            r->setP(names[k], vals[k]); r->run(1.5);
            const float v = r->rms(0.5);
            char t[96]; std::snprintf(t, sizeof t, "%s: salida %.3f (base %.3f), sin NaN", names[k], v, base);
            const bool ok = !r->nan && (k == 5 ? v < 0.02f : (k == 3 ? v < 0.9f * base : v > 0.02f));
            check(ok, t);
            r->setP(names[k], k == 3 ? 0.0f : 0.0f); r->run(1.0);
        }
        check(r->rms() > 0.8f * base, "vuelve al sonido original al quitar todo");
        r->setP("stutdiv1", 4.0f); r->note(CnStutter, 1); r->noteOn(CnStutter); r->run(0.6);
        check(r->tp->apvts.getRawParameterValue("stut1")->load() > 0.5f, "STUTTER por nota mientras se mantiene");
        r->noteOff(CnStutter); r->run(0.2);
        check(r->tp->apvts.getRawParameterValue("stut1")->load() < 0.5f, "se suelta al soltar la nota");
    }

    std::printf("7) MIDI learn\n");
    {
        auto r = makeRig();
        recordLoop(*r, 0, 220.0);
        r->tp->learnMode = true; r->tp->learnTarget = 0 * 64 + AcPlayStop;
        r->queue.push_back(juce::MidiMessage::controllerEvent(5, 20, 127)); r->run(0.05);
        check(r->tp->getMaps().size() == 1, "CC20 asignado");
        r->tp->learnMode = false;
        r->setP("stopmode1", 0.0f);
        r->queue.push_back(juce::MidiMessage::controllerEvent(5, 20, 0));
        r->queue.push_back(juce::MidiMessage::controllerEvent(5, 20, 127)); r->run(0.2);
        check(r->rms(0.05) < 1e-4f, "CC20 hace PLAY/STOP");
        // CC -> parametro
        r->tp->learnMode = true;
        int idx = -1; auto ps = r->tp->getParameters();
        for (int k = 0; k < ps.size(); ++k) if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(ps[k])) if (w->paramID == "filt1") idx = k;
        r->tp->learnTarget = -10 - idx;
        r->queue.push_back(juce::MidiMessage::controllerEvent(5, 21, 64)); r->run(0.05);
        r->tp->learnMode = false;
        r->queue.push_back(juce::MidiMessage::controllerEvent(5, 21, 0)); r->run(0.05);
        check(std::abs(r->tp->apvts.getRawParameterValue("filt1")->load() + 1.0f) < 0.01f, "CC21 mueve el filtro");
        juce::MemoryBlock mb; r->p->getStateInformation(mb);
        auto r2 = makeRig(); r2->p->setStateInformation(mb.getData(), (int) mb.getSize());
        check(r2->tp->getMaps().size() == 2, "el mapa MIDI se guarda con el proyecto");
        std::printf("     %s\n", r2->tp->describeMap(r2->tp->getMaps()[0]).toRawUTF8());
    }

    std::printf("8) Cuenta previa y umbral\n");
    {
        auto r = makeRig([](Rig& x) { x.setP("countin", 1.0f); });
        r->note(CnSelect2); r->note(CnRecord); r->run(0.2);
        check(r->tp->status[1].countIn.load() > 0 && r->st(1) == StOff, "cuenta previa en marcha (sin grabar)");
        check(r->rms(0.2) > 0.01f, "claqueta audible");
        r->run(1.9);
        check(r->st(1) == StRecording, "graba tras 1 compas (2 s a 120 bpm)");
    }
    {
        auto r = makeRig([](Rig& x) { x.setP("rthresh", -30.0f); x.setP("lsync3", 0.0f); });
        r->note(CnSelect3); r->note(CnRecord); r->run(0.5);
        check(r->st(2) == StWaitStart, "con umbral espera senal");
        r->inFreq = 220.0; r->run(0.3);
        check(r->st(2) == StRecording, "empieza a grabar al superar el umbral");
    }

    std::printf("9) Bounce\n");
    {
        auto r = makeRig();
        recordLoop(*r, 0, 220.0);
        recordLoop(*r, 1, 330.0);
        r->setP("kbd3", 0.0f); r->setP("kbd4", 0.0f);
        juce::String msg; const bool ok = r->tp->bounceMarked(msg);
        r->run(0.5);
        std::printf("     %s\n", msg.toRawUTF8());
        check(ok && r->st(0) == StPlaying && r->st(1) == StOff, "dos loops fundidos en el looper 1, looper 2 vacio");
        check(r->rms() > 0.2f, "el looper 1 contiene la mezcla");
    }

    if (argc > 1) {
        auto r = makeRig([](Rig& x) { x.setP("nparts", 1.0f); x.setP("harm", 3.0f); });
        recordLoop(*r, 0, 220.0);
        r->note(CnPartB); r->run(2.2);
        r->inFreq = 330.0; r->note(CnRecord); r->run(2.0); r->note(CnRecord); r->run(0.05); r->inFreq = 0.0;
        recordLoop(*r, 1, 165.0);
        r->note(CnSeqRec); r->note(60); r->run(0.1); r->note(65); r->run(0.1); r->note(67); r->run(0.1); r->note(CnSeqRec);
        r->run(2.5);
        r->setP("wear2", 0.4f);
        r->tp->learnMode = true; r->tp->learnTarget = 1 * 64 + AcPlayStop;
        r->queue.push_back(juce::MidiMessage::controllerEvent(1, 64, 127)); r->run(0.05);
        r->tp->learnTarget = 1 * 64 + AcStutter;
        r->tp->learnMode = std::string(argv[1]).find("learn") != std::string::npos;
        std::unique_ptr<juce::AudioProcessorEditor> ed(r->tp->createEditor());
        ed->setVisible(true);
        if (auto* te = dynamic_cast<LareiraEditor*>(ed.get())) te->refreshAll();
        for (auto* c : ed->getChildren()) if (auto* b = dynamic_cast<juce::TextButton*>(c)) if (b->getButtonText() == "MIDI LEARN" && r->tp->learnMode.load()) { b->setToggleState(true, juce::dontSendNotification); b->onClick(); r->tp->learnTarget = 1 * 64 + AcStutter; }
        if (auto* te = dynamic_cast<LareiraEditor*>(ed.get())) te->refreshAll();
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[1]); out.deleteFile(); juce::FileOutputStream os(out);
        juce::PNGImageFormat().writeImageToStream(img, os);
    }
    std::printf("\n%s (%d fallos)\n", fails ? "HAY FALLOS" : "TODO OK", fails);
    return fails ? 1 : 0;
}
