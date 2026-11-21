#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdio>
#include <cmath>
#include <vector>
// Prueba a traves del wrapper VST3 real: graba un loop, transpone por MIDI y mide la frecuencia.
static double peakFreq(const std::vector<float>& x, double sr) {
    // DFT fina 150-500 Hz
    double best = 0, bf = 0;
    for (double f = 150; f < 500; f += 0.5) {
        double re = 0, im = 0;
        for (size_t i = 0; i < x.size(); i += 2) { double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / x.size()); re += x[i] * w * std::cos(2 * M_PI * f * i / sr); im += x[i] * w * std::sin(2 * M_PI * f * i / sr); }
        double m = re * re + im * im; if (m > best) { best = m; bf = f; }
    }
    return bf;
}
int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI gui;
    const double sr = argc > 3 ? atof(argv[3]) : 48000.0; const int B = argc > 2 ? atoi(argv[2]) : 512;
    juce::VST3PluginFormat fmt;
    juce::OwnedArray<juce::PluginDescription> descs;
    fmt.findAllTypesForFile(descs, argv[1]);
    if (descs.isEmpty()) { std::printf("no se encontro plugin\n"); return 1; }
    juce::String err;
    auto inst = fmt.createInstanceFromDescription(*descs[0], sr, B, err);
    if (!inst) { std::printf("error: %s\n", err.toRawUTF8()); return 1; }
    inst->prepareToPlay(sr, B);
    std::printf("plugin %s  sr=%.0f bloque=%d  canales out=%d\n", inst->getName().toRawUTF8(), sr, B, inst->getTotalNumOutputChannels());
    for (auto* prm : inst->getParameters()) if (prm->getName(40).startsWith("Monitor")) prm->setValueNotifyingHost(0.0f);
    juce::AudioBuffer<float> b(juce::jmax(2, inst->getTotalNumOutputChannels()), B); juce::MidiBuffer m;
    std::vector<float> seg;
    const long N = (long) (9 * sr);
    for (long pos = 0; pos < N; pos += B) {
        b.clear();
        for (int s = 0; s < B; ++s) { double t = (pos + s) / sr; float v = t < 2.2 ? (float) (0.3 * std::sin(2 * M_PI * 220 * t)) : 0.0f; b.setSample(0, s, v); b.setSample(1, s, v); }
        m.clear();
        auto at = [&](double t, juce::MidiMessage msg) { long sp = (long) (t * sr); if (sp >= pos && sp < pos + B) m.addEvent(msg, (int) (sp - pos)); };
        at(0.1, juce::MidiMessage::noteOn(1, 0, (juce::uint8) 100)); at(0.15, juce::MidiMessage::noteOff(1, 0));
        at(2.1, juce::MidiMessage::noteOn(1, 0, (juce::uint8) 100)); at(2.15, juce::MidiMessage::noteOff(1, 0));
        at(4.0, juce::MidiMessage::noteOn(1, 67, (juce::uint8) 100)); at(4.3, juce::MidiMessage::noteOff(1, 67));
        inst->processBlock(b, m);
        double t = pos / sr;
        if (t >= 3.0 && t < 3.8) for (int s = 0; s < B; ++s) seg.push_back(b.getSample(0, s));
        if (t >= 6.0 && t < 6.8 && seg.size() == (size_t) 0) {}
        if (pos + B >= (long) (3.8 * sr) && pos < (long) (3.8 * sr)) { std::printf("antes de la nota: %.1f Hz (esperado 220)\n", peakFreq(seg, sr)); seg.clear(); }
        if (t >= 6.0 && t < 6.8) for (int s = 0; s < B; ++s) seg.push_back(b.getSample(0, s));
    }
    std::printf("tras nota G4 (+7): %.1f Hz (esperado %.1f)\n", peakFreq(seg, sr), 220 * std::pow(2.0, 7 / 12.0));
    inst->releaseResources();
    return 0;
}
