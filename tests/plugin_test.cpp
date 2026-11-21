// Prueba offline del procesador Lareira: graba, sincroniza, transpone, overdub, reverse.
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>
#include <vector>
#include <cmath>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

struct Ev { double t; int ch; int note; bool on; };

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const double sr = 48000.0;
    const int B = argc > 1 ? atoi(argv[1]) : 512;
    std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
    auto* tp = dynamic_cast<LareiraProcessor*>(p.get());
    // activar salidas separadas
    auto layout = p->getBusesLayout();
    for (int b = 1; b < layout.outputBuses.size(); ++b) layout.outputBuses.getReference(b) = juce::AudioChannelSet::stereo();
    if (!p->setBusesLayout(layout)) std::printf("no se pudo activar buses aux\n");
    p->setRateAndBufferSizeDetails(sr, B);
    p->prepareToPlay(sr, B);

    // eventos: canal = looper. nota 0 = REC, 1 = OVR, 5 = REV, 14 = transp. 0
    std::vector<Ev> ev = {
        { 0.10, 1, 0, true }, { 0.10, 1, 0, false },
        { 2.10, 1, 0, true }, { 2.10, 1, 0, false },      // loop 1: 2.0 s
        { 4.00, 2, 0, true }, { 4.00, 2, 0, false },      // loop 2: sync a loop 1
        { 5.00, 2, 0, true }, { 5.00, 2, 0, false },
        { 7.00, 1, 67, true },                            // loop 1 +7 (latch)
        { 7.00, 2, 55, true },                            // loop 2 -5
        { 10.0, 1, 1, true }, { 10.0, 1, 1, false },      // overdub en loop 1 transpuesto
        { 12.0, 1, 1, true }, { 12.0, 1, 1, false },
        { 15.0, 1, 5, true }, { 15.0, 1, 5, false },      // reverse
        { 18.0, 1, 14, true }, { 18.0, 1, 14, false },    // transposicion a 0
        { 18.0, 2, 14, true }, { 18.0, 2, 14, false },
    };
    const double T = 21.0;
    const long N = (long) (T * sr);
    std::vector<float> mainL, l1, l2;
    mainL.reserve((size_t) N); l1.reserve((size_t) N); l2.reserve((size_t) N);
    juce::AudioBuffer<float> buf(p->getTotalNumOutputChannels() > 2 ? p->getTotalNumOutputChannels() : 2, B);
    juce::MidiBuffer midi;
    size_t ei = 0;
    double cpu = 0.0;
    for (long pos = 0; pos < N; pos += B) {
        const int n = (int) std::min<long>(B, N - pos);
        buf.setSize(buf.getNumChannels(), n, false, false, true);
        buf.clear();
        for (int i = 0; i < n; ++i) {
            const double t = (pos + i) / sr;
            float s = 0.0f;
            if (t < 2.3) s += (float) (std::exp(-std::fmod(t, 0.25) / 0.06) * (0.3 * std::sin(2 * M_PI * 220 * t) + 0.12 * std::sin(2 * M_PI * 440 * t)));
            if (t > 3.9 && t < 6.2) s += (float) (0.25 * std::sin(2 * M_PI * 330 * t) * std::exp(-std::fmod(t, 0.5) / 0.15));
            if (t > 10.0 && t < 12.2) s += (float) (0.2 * std::sin(2 * M_PI * 550 * t) * std::exp(-std::fmod(t, 0.5) / 0.1));
            buf.setSample(0, i, s); buf.setSample(1, i, s * 0.9f);
        }
        midi.clear();
        while (ei < ev.size() && (long) (ev[ei].t * sr) < pos + n) {
            const int off = (int) juce::jmax<long>(0, (long) (ev[ei].t * sr) - pos);
            midi.addEvent(ev[ei].on ? juce::MidiMessage::noteOn(ev[ei].ch, ev[ei].note, (juce::uint8) 100)
                                    : juce::MidiMessage::noteOff(ev[ei].ch, ev[ei].note), off);
            ++ei;
        }
        // monitor apagado para medir solo los loops
        if (pos == 0) { tp->apvts.getParameter("monitor")->setValueNotifyingHost(0.0f); }
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        p->processBlock(buf, midi);
        cpu += juce::Time::getMillisecondCounterHiRes() - t0;
        for (int i = 0; i < n; ++i) {
            mainL.push_back(buf.getSample(0, i));
            l1.push_back(buf.getNumChannels() > 2 ? buf.getSample(2, i) : 0.0f);
            l2.push_back(buf.getNumChannels() > 4 ? buf.getSample(4, i) : 0.0f);
        }
        if (pos % (long) (sr) < B)
            std::printf("t=%5.2f  L1 st=%2d len=%.3f semis=%+d | L2 st=%2d len=%.3f semis=%+d\n", pos / sr,
                        tp->status[0].state.load(), tp->status[0].lenSecs.load(), tp->status[0].semis.load(),
                        tp->status[1].state.load(), tp->status[1].lenSecs.load(), tp->status[1].semis.load());
    }
    std::printf("CPU: %.1f%% del tiempo real (bloque %d)\n", cpu / (T * 1000.0) * 100.0, B);
    auto dump = [](const char* f, std::vector<float>& v) { FILE* o = std::fopen(f, "wb"); std::fwrite(v.data(), 4, v.size(), o); std::fclose(o); };
    dump("/tmp/tl_main.raw", mainL); dump("/tmp/tl_l1.raw", l1); dump("/tmp/tl_l2.raw", l2);

    // captura de la GUI
    if (argc > 2) {
        std::unique_ptr<juce::AudioProcessorEditor> ed(tp->createEditor());
        ed->setVisible(true);
        for (auto* c : ed->getChildren()) c->setVisible(true);
        // dejar que el timer lea formas de onda
        if (auto* te = dynamic_cast<LareiraEditor*>(ed.get())) te->refreshAll();
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[2]);
        out.deleteFile();
        juce::FileOutputStream os(out);
        juce::PNGImageFormat().writeImageToStream(img, os);
        std::printf("GUI guardada en %s\n", argv[2]);
    }
    p->releaseResources();
    return 0;
}
