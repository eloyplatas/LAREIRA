#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>
#include <vector>
#include <cmath>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
static void run(juce::AudioProcessor* p, double t0, double t1, double sr, int B, std::vector<float>* outL,
                std::vector<std::tuple<double,int,int>> ev = {}, bool input = true)
{
    juce::AudioBuffer<float> buf(p->getTotalNumOutputChannels() > 2 ? p->getTotalNumOutputChannels() : 2, B); juce::MidiBuffer midi;
    for (long pos = (long) (t0 * sr); pos < (long) (t1 * sr); pos += B) {
        buf.clear();
        if (input) for (int i = 0; i < B; ++i) { double t = (pos + i) / sr;
            float s = t < 2.2 ? (float) (0.3 * std::sin(2 * M_PI * 220 * t) * std::exp(-std::fmod(t, 0.25) / 0.1)) : 0.f;
            float s2 = (t > 2.5 && t < 4.7) ? (float) (0.3 * std::sin(2 * M_PI * 330 * t) * std::exp(-std::fmod(t, 0.5) / 0.2)) : 0.f;
            buf.setSample(0, i, s + s2); buf.setSample(1, i, 0.7f * (s + s2)); }
        midi.clear();
        for (auto& e : ev) { long sp = (long) (std::get<0>(e) * sr); if (sp >= pos && sp < pos + B) midi.addEvent(juce::MidiMessage::noteOn(std::get<1>(e), std::get<2>(e), (juce::uint8) 100), (int) (sp - pos)); }
        p->processBlock(buf, midi);
        if (outL) for (int i = 0; i < B; ++i) outL->push_back(buf.getSample(0, i) + buf.getSample(1, i) * 0.001f);
    }
}
int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const double sr = 48000; const int B = 512;
    std::unique_ptr<juce::AudioProcessor> a(createPluginFilter());
    auto* ta = dynamic_cast<LareiraProcessor*>(a.get());
    a->setRateAndBufferSizeDetails(sr, B); a->prepareToPlay(sr, B);
    ta->apvts.getParameter("monitor")->setValueNotifyingHost(0.0f);
    ta->apvts.getParameter("sync")->setValueNotifyingHost(0.0f);   // sin sync: loops independientes
    run(a.get(), 0, 6, sr, B, nullptr, { {0.1,1,0},{2.1,1,0},{2.6,2,0},{4.6,2,0} });
    std::printf("A: loop1 %.3f s, loop2 %.3f s\n", ta->status[0].lenSecs.load(), ta->status[1].lenSecs.load());
    juce::AudioBuffer<float> origL1, origL2;
    // referencia: contenido logico de los loops
    juce::MemoryBlock state;
    a->getStateInformation(state);
    std::printf("estado guardado: %.1f KB\n", state.getSize() / 1024.0);
    const int nexp = ta->exportLoops(juce::File("/tmp/lareira_exp"));
    std::printf("exportados %d WAV\n", nexp);

    // instancia nueva: estado ANTES de prepareToPlay (como REAPER al abrir)
    std::unique_ptr<juce::AudioProcessor> b(createPluginFilter());
    auto* tb = dynamic_cast<LareiraProcessor*>(b.get());
    b->setStateInformation(state.getData(), (int) state.getSize());
    b->setRateAndBufferSizeDetails(sr, B); b->prepareToPlay(sr, B);
    std::printf("B restaurado: loop1 %.3f s (estado %d), loop2 %.3f s (estado %d)\n",
        tb->status[0].lenSecs.load(), tb->status[0].state.load(), tb->status[1].lenSecs.load(), tb->status[1].state.load());
    run(b.get(), 0, 0.1, sr, B, nullptr, {}, false);
    std::printf("B tras un bloque: loop1 %.3f s (estado %d), loop2 %.3f s (estado %d)\n",
        tb->status[0].lenSecs.load(), tb->status[0].state.load(), tb->status[1].lenSecs.load(), tb->status[1].state.load());

    // comparar contenido: WAV exportados de A frente a exportados de B
    tb->exportLoops(juce::File("/tmp/lareira_exp_b"));
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    for (int i = 1; i <= 2; ++i) {
        std::unique_ptr<juce::AudioFormatReader> ra(fm.createReaderFor(juce::File("/tmp/lareira_exp/Lareira_loop" + juce::String(i) + ".wav")));
        std::unique_ptr<juce::AudioFormatReader> rb(fm.createReaderFor(juce::File("/tmp/lareira_exp_b/Lareira_loop" + juce::String(i) + ".wav")));
        if (!ra || !rb) { std::printf("loop %d: falta WAV\n", i); continue; }
        juce::AudioBuffer<float> x(2, (int) ra->lengthInSamples), y(2, (int) rb->lengthInSamples);
        ra->read(&x, 0, x.getNumSamples(), 0, true, true); rb->read(&y, 0, y.getNumSamples(), 0, true, true);
        double err = 0, en = 0; const int n = juce::jmin(x.getNumSamples(), y.getNumSamples());
        for (int c = 0; c < 2; ++c) for (int s = 0; s < n; ++s) { double d = x.getSample(c, s) - y.getSample(c, s); err += d * d; en += x.getSample(c, s) * x.getSample(c, s); }
        std::printf("loop %d: A %d muestras, B %d muestras, error relativo %.1f dB\n", i, x.getNumSamples(), y.getNumSamples(), 10 * std::log10(err / en + 1e-30));
    }
    // cargar un WAV en el loop 3
    juce::String e;
    const bool ok = tb->importFile(2, juce::File("/tmp/lareira_exp/Lareira_loop1.wav"), e);
    for (int k = 0; k < 300 && tb->status[2].lenSecs.load() <= 0.0f; ++k) { run(b.get(), 0, 0.02, sr, B, nullptr, {}, false); juce::Thread::sleep(10); }
    run(b.get(), 0, 0.2, sr, B, nullptr, {}, false);
    std::printf("import WAV en loop 3: %s  -> loop3 %.3f s estado %d\n", ok ? "ok" : e.toRawUTF8(), tb->status[2].lenSecs.load(), tb->status[2].state.load());
    // B suena: transponer el loop 1 restaurado
    std::vector<float> outb;
    run(b.get(), 0, 3, sr, B, &outb, { {0.5,1,67} }, false);
    double best = 0, bf = 0;
    for (double f = 300; f < 360; f += 0.5) { double re = 0, im = 0; for (size_t s = (size_t) (1.5 * sr); s < outb.size(); s += 3) { re += outb[s] * std::cos(2 * M_PI * f * s / sr); im += outb[s] * std::sin(2 * M_PI * f * s / sr); } if (re * re + im * im > best) { best = re * re + im * im; bf = f; } }
    std::printf("B loop restaurado transpuesto +7: pico %.1f Hz (esperado ~329.6)\n", bf);

    if (argc > 1) {
        std::unique_ptr<juce::AudioProcessorEditor> ed(tb->createEditor()); ed->setVisible(true);
        if (auto* te = dynamic_cast<LareiraEditor*>(ed.get())) te->refreshAll();
        auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.0f);
        juce::File out(argv[1]); out.deleteFile(); juce::FileOutputStream os(out); juce::PNGImageFormat().writeImageToStream(img, os);
    }
    return 0;
}
