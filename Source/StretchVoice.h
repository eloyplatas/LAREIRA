// Lareira - reproduccion de un loop con su propio cabezal a otra velocidad
// conservando el tono (time-stretch en tiempo real con Rubber Band R3).
// Se usa cuando el tempo del host no es el tempo en que se grabo el loop,
// o en los modos medio tiempo / doble tiempo.
#pragma once

#include <memory>
#include <vector>
#include "LoopUnit.h"
#include "TransposeCache.h"

namespace RubberBand { class RubberBandStretcher; }

namespace lareira {

class StretchVoice {
public:
    StretchVoice();
    ~StretchVoice();

    // hilo no-RT
    void prepare(double sampleRate, int maxBlock, const RbConfig& cfg);
    void setFormants(bool on, float semis = 0.0f);
    void setHostBlock(int n) { hostBlock = n; }

    // hilo de audio.
    // q: posicion del loop (muestras) que corresponde a la primera muestra de salida
    // factor: muestras de loop consumidas por muestra de salida (>0)
    // pitch: transposicion en semitonos (puede ser fraccionaria)
    // stateGain: 0 = mute/pausa (fundido), 1 = suena
    // Escribe n muestras en L/R (sustituye su contenido).
    void process(const LoopUnit& u, long len, int dir, double q, double factor, float pitch,
                 float stateGain, float* L, float* R, int n);
    void reset();
    bool streaming() const;      // true si suena un stretcher (no el lector de reserva)

private:
    struct Stream {
        std::unique_ptr<RubberBand::RubberBandStretcher> rb;
        enum Mode { Idle, Priming, Ready } mode = Idle;
        double ps = 0.0;         // posicion del loop donde empieza la salida
        double mapped = 0.0;     // posicion del loop de la siguiente muestra de salida
        long fin = 0;            // siguiente muestra de entrada a alimentar
        long toDrop = 0;
        bool primed = false;
        int dir = 1;
        long len = 0;
        double ratio = 1.0;      // factor aplicado
        float pitch = 0.0f;
        float gain = 0.0f, gainTarget = 0.0f;
    };
    void startPriming(Stream& s, const LoopUnit& u, long len, int dir, double ps, double factor, float pitch);
    void feed(Stream& s, const LoopUnit& u, long count);
    void apply(Stream& s, double factor, float pitch);
    static double wrapd(double p, double len);

    Stream st[2];
    int cur = 0;
    double sr = 48000.0;
    int maxBlock = 0, hostBlock = 0;
    long primeNeed = 8192;
    float xfStep = 0.0f;
    float wStream = 0.0f;        // peso del stretcher frente al lector de reserva
    float sGain = 1.0f;
    bool formants = false;
    float formantSemis = 0.0f;
    std::vector<float> fl, fr, tl, tr, vl, vr, ol, orr;
};

// Estira (o encoge) un loop a 'target' muestras conservando el tono, con
// Rubber Band R3 offline. circular = el final enlaza con el principio.
bool stretchOffline(const float* L, const float* R, long n, long target, double sr, bool circular,
                    std::vector<float>& outL, std::vector<float>& outR);

} // namespace lareira
