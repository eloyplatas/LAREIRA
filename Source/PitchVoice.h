// Lareira - transposicion en tiempo real de un looper con Rubber Band
// leyendo el loop POR DELANTE del cabezal: la latencia del stretcher queda
// compensada y la salida transpuesta va alineada con el loop original.
#pragma once

#include <memory>
#include <vector>
#include "LoopUnit.h"
#include "TransposeCache.h"

namespace RubberBand { class RubberBandStretcher; }

namespace lareira {

class PitchVoice {
public:
    PitchVoice();
    ~PitchVoice();

    // hilo no-RT
    void prepare(double sampleRate, int maxBlock, const RbConfig& cfg);

    // hilo de audio, una vez por bloque del host.
    // v: vista del loop ANTES de que el nucleo procese este bloque.
    // core: salida del nucleo (se sustituye por la mezcla final, en sitio).
    // semis: transposicion deseada (0 = sin transponer).
    void process(const LoopView& v, float* coreL, float* coreR, int n, int semis,
                 const CacheBank* bank = nullptr, float bend = 0.0f, float glideMs = 0.0f);
    void setFormants(bool on, float semis = 0.0f);   // en vivo
    void setHostBlock(int n) { hostBlock = n; }

    void reset();
    void debug() const;

    int  currentSemis() const { return activeSemis; }
    bool isPriming() const;
    int  latencySamples() const { return lastStartLatency; }

private:
    struct Stream {
        std::unique_ptr<RubberBand::RubberBandStretcher> rb;
        enum Mode { Idle, Priming, Ready } mode = Idle;
        int semis = 0;
        int dir = 1;
        unsigned long len = 0;
        unsigned long start = 0;
        long  fin = 0;        // proxima posicion del loop a alimentar
        long  fout = 0;       // posicion del loop del proximo sample de salida
        long  ps = 0;         // posicion de arranque (modo Priming)
        long  toFeed = 0;     // muestras que faltan por alimentar en Priming
        long  toDrop = 0;     // muestras de salida a descartar (start delay)
        float gain = 0.0f, gainTarget = 0.0f;
    };

    void startPriming(Stream& s, const LoopView& v, int semis, long ps);
    void feed(Stream& s, const LoopView& v, long count);
    long retrieveInto(Stream& s, float* L, float* R, long count);
    static long wrap(long p, unsigned long len);

    Stream st[2];
    int cur = 0;                  // stream que suena (o sonaba)
    double sr = 48000.0;
    int maxBlock = 0;
    int pad = 0, delay = 0;
    long primeNeed = 8192;
    float xfStep = 0.0f;          // paso de crossfade por muestra
    float wPitch = 0.0f;          // peso de la via transpuesta frente al nucleo
    int activeSemis = 0;
    int lastStartLatency = 0;
    float lastStateGain = 1.0f;
    bool formants = false;
    float formantSemis = 0.0f;
    RbConfig rcfg;
    int hostBlock = 0;
    float contPitch = 0.0f, appliedPitch = 0.0f, glideFrom = 0.0f, glideTo = 0.0f;
    // reproduccion desde la cache (arranque instantaneo de nota)
    bool csActive = false;
    int csSemis = 0;
    float csGain = 0.0f, csTarget = 0.0f;
public:
    bool playingFromCache() const { return csActive && csTarget > 0.0f; }
private:
    const LoopView* curView = nullptr;

    std::vector<float> fl, fr;    // buffers de alimentacion
    std::vector<float> tl, tr;    // salida temporal
    std::vector<float> ml, mr;    // mezcla transpuesta
};

} // namespace lareira
