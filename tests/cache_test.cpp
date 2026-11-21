// Prueba a velocidad real: cache de transposiciones, latencia de nota, acordes.
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include <cstdio>
#include <vector>
#include <cmath>
#include <thread>
#include <chrono>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
struct Ev { double t; int ch; int note; bool on; };
int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    const double sr = 48000.0; const int B = 512;
    std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
    auto* tp = dynamic_cast<LareiraProcessor*>(p.get());
    p->setRateAndBufferSizeDetails(sr, B); p->prepareToPlay(sr, B);
    tp->apvts.getParameter("monitor")->setValueNotifyingHost(0.0f);
    std::vector<Ev> ev = {
        {0.10,1,0,1},{0.12,1,0,0},{2.10,1,0,1},{2.12,1,0,0},     // loop 1 de 2 s
        {8.00,1,67,1},{8.20,1,67,0},                              // +7 (deberia salir de la cache)
        {11.0,1,14,1},                                            // transposicion 0
        // 12.0: acorde do-mi-sol en modo acordes (latch)
        {12.0,1,60,1},{12.0,1,64,1},{12.0,1,67,1},{12.3,1,60,0},{12.3,1,64,0},{12.3,1,67,0},
        {16.0,1,62,1},{16.0,1,65,1},{16.0,1,69,1},{16.3,1,62,0},{16.3,1,65,0},{16.3,1,69,0}, // re-fa-la
    };
    const double T = 19.0; const long N = (long) (T * sr);
    std::vector<float> out; out.reserve((size_t) N);
    juce::AudioBuffer<float> buf(2, B); juce::MidiBuffer midi; size_t ei = 0;
    double cpu = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (long pos = 0; pos < N; pos += B) {
        const double t = pos / sr;
        if (t >= 11.5 && tp->apvts.getRawParameterValue("poly")->load() < 0.5f)
            tp->apvts.getParameter("poly")->setValueNotifyingHost(1.0f);
        buf.clear();
        for (int i = 0; i < B; ++i) { const double tt = (pos + i) / sr;
            float s = tt < 2.2 ? (float) (std::exp(-std::fmod(tt, 0.5) / 0.3) * (0.25 * std::sin(2 * M_PI * 220 * tt) + 0.08 * std::sin(2 * M_PI * 440 * tt))) : 0.0f;
            buf.setSample(0, i, s); buf.setSample(1, i, s); }
        midi.clear();
        while (ei < ev.size() && (long) (ev[ei].t * sr) < pos + B) {
            const int off = (int) juce::jmax<long>(0, (long) (ev[ei].t * sr) - pos);
            midi.addEvent(ev[ei].on ? juce::MidiMessage::noteOn(ev[ei].ch, ev[ei].note, (juce::uint8) 100) : juce::MidiMessage::noteOff(ev[ei].ch, ev[ei].note), off);
            ++ei;
        }
        auto c0 = std::chrono::steady_clock::now();
        p->processBlock(buf, midi);
        cpu += std::chrono::duration<double>(std::chrono::steady_clock::now() - c0).count();
        for (int i = 0; i < B; ++i) out.push_back(buf.getSample(0, i));
        if (std::fmod(t, 1.0) < B / sr)
            std::printf("t=%5.2f cache listas=%2d renderizando=%4d  sonando=%+d  desde cache=%d\n", t,
                tp->status[0].cacheReady.load(), tp->status[0].cacheRendering.load(), tp->status[0].semis.load(), (int) tp->status[0].fromCache.load());
        // ritmo de tiempo real
        std::this_thread::sleep_until(t0 + std::chrono::microseconds((long long) ((pos + B) / sr * 1e6)));
    }
    std::printf("CPU del hilo de audio: %.1f%%\n", cpu / T * 100.0);
    FILE* f = std::fopen("/tmp/cache_out.raw", "wb"); std::fwrite(out.data(), 4, out.size(), f); std::fclose(f);
    p->releaseResources();
    return 0;
}
