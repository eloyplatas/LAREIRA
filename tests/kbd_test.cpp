// Prueba del modo "Teclado -> loops marcados"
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
    const double sr = 48000.0; const int B = 512;
    std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
    auto* tp = dynamic_cast<LareiraProcessor*>(p.get());
    p->setRateAndBufferSizeDetails(sr, B); p->prepareToPlay(sr, B);
    auto setP = [&](const char* id, float v01) { tp->apvts.getParameter(id)->setValueNotifyingHost(v01); };
    setP("midimode", 1.0f);   // 3 opciones: 1.0 = "Teclado -> loops marcados"
    setP("monitor", 0.0f);
    std::printf("modo MIDI: %s\n", tp->apvts.getParameter("midimode")->getCurrentValueAsText().toRawUTF8());
    // controles al looper seleccionado: E0(16) sel1, F0(17) sel2, F#0(18) sel3; REC = C-1(0)
    std::vector<Ev> ev = {
        {0.10,10,16,1},{0.10,10,0,1},{2.10,10,0,1},                 // loop 1
        {2.20,10,17,1},{2.30,10,0,1},{2.40,10,18,1},{2.50,10,0,1},  // rec loops 2 y 3 (sync)
        {4.50,10,17,1},{4.55,10,0,1},{4.60,10,18,1},{4.65,10,0,1},  // cerrar loops 2 y 3 (ya grabando)
        {7.0,10,21,1},                                              // A0: desmarcar loop 2
        {7.5,10,67,1},{7.6,10,67,0},                                // +7 -> loops 1,3,4
        {10.0,10,15,1},                                             // D#0: marcar todos
        {10.5,10,62,1},{10.6,10,62,0},                              // +2 -> todos
        {13.0,10,20,1},                                             // G#0: desmarcar loop 1
        {13.5,10,57,1},{13.6,10,57,0},                              // -3 -> loops 2,3,4 (1 se queda en +2)
        {16.0,10,14,1},                                             // D0: transp. 0 a los marcados
    };
    const double T = 18.5; const long N = (long) (T * sr);
    juce::AudioBuffer<float> buf(2, B); juce::MidiBuffer midi; size_t ei = 0;
    for (long pos = 0; pos < N; pos += B) {
        buf.clear();
        for (int i = 0; i < B; ++i) { const double t = (pos + i) / sr;
            float s = t < 2.25 ? (float) (0.3 * std::sin(2 * M_PI * 220 * t)) : (t < 5.2 ? (float) (0.3 * std::sin(2 * M_PI * 330 * t)) : 0.0f);
            buf.setSample(0, i, s); buf.setSample(1, i, s); }
        midi.clear();
        while (ei < ev.size() && (long) (ev[ei].t * sr) < pos + B) {
            const int off = (int) juce::jmax<long>(0, (long) (ev[ei].t * sr) - pos);
            midi.addEvent(ev[ei].on ? juce::MidiMessage::noteOn(ev[ei].ch, ev[ei].note, (juce::uint8) 100) : juce::MidiMessage::noteOff(ev[ei].ch, ev[ei].note), off);
            ++ei;
        }
        p->processBlock(buf, midi);
        const double t = pos / sr;
        for (double mark : {6.9, 9.9, 12.9, 15.9, 18.4})
            if (t <= mark && t + B / sr > mark) {
                std::printf("t=%4.1f  marcados:", mark);
                for (int i = 0; i < 4; ++i) std::printf(" %d", (int) tp->apvts.getRawParameterValue("kbd" + juce::String(i + 1))->load());
                std::printf("   transposicion:");
                for (int i = 0; i < 4; ++i) std::printf(" L%d=%+d", i + 1, tp->status[(size_t) i].wantSemis.load());
                std::printf("   (sonando:");
                for (int i = 0; i < 3; ++i) std::printf(" %+d", tp->status[(size_t) i].semis.load());
                std::printf(")  estados %d %d %d\n", tp->status[0].state.load(), tp->status[1].state.load(), tp->status[2].state.load());
            }
    }
    if (argc > 1) {
        std::unique_ptr<juce::AudioProcessorEditor> ed(tp->createEditor());
        ed->setVisible(true);
        if (auto* te = dynamic_cast<LareiraEditor*>(ed.get())) te->refreshAll();
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[1]); out.deleteFile(); juce::FileOutputStream os(out);
        juce::PNGImageFormat().writeImageToStream(img, os);
    }
    return 0;
}
