// Lareira - cache de transposiciones pre-renderizadas por looper.
//
// Un hilo de fondo renderiza con Rubber Band R3 OFFLINE (mejor calidad que el
// tiempo real) las versiones transpuestas del loop cuando el loop esta estable.
// El hilo de audio solo lee buffers ya terminados: cada buffer se publica con
// un puntero atomico y se libera unicamente cuando el hilo de audio ha pasado
// al menos dos bloques sin poder verlo (reclamacion por "epocas").
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <cstdint>
#include <cmath>
#include "LoopUnit.h"

namespace lareira {

// opciones de Rubber Band elegidas por el usuario (motor, ventana, transitorios...)
struct RbConfig {
    int engine = 0;        // 0 R3 (Finer), 1 R2 (Faster)
    int window = 0;        // 0 estandar, 1 corta, 2 larga
    int transients = 0;    // 0 nitidos (crisp), 1 mixtos, 2 suaves     (R2)
    int detector = 0;      // 0 compuesto, 1 percusivo, 2 suave          (R2)
    int phase = 0;         // 0 laminar, 1 independiente                 (R2)
    int smoothing = 0;     // 0 off, 1 on                                (R2)
    int pitch = 0;         // 0 alta consistencia, 1 alta calidad, 2 alta velocidad
    int channels = 0;      // 0 juntos, 1 separados
    bool formants = false; // conservar formantes
    float formantSemis = 0.0f;   // desplazar formantes (R3)
    int flags(bool realtime) const;
    double formantScale() const;  // 0 = automatico
    uint64_t hash() const {
        return (uint64_t) engine | ((uint64_t) window << 2) | ((uint64_t) transients << 4) | ((uint64_t) detector << 6)
             | ((uint64_t) phase << 8) | ((uint64_t) smoothing << 9) | ((uint64_t) channels << 10) | ((uint64_t) formants << 11)
             | ((uint64_t) (int) std::lround(formantSemis * 10.0f + 500.0f) << 12);
    }
    bool operator==(const RbConfig& o) const { return hash() == o.hash() && pitch == o.pitch; }
    bool operator!=(const RbConfig& o) const { return !(*this == o); }
};

struct CacheBuf {
    std::vector<float> L, R;
    long len = 0;
    int semis = 0;
};

class CacheBank {
public:
    static constexpr int kMaxS = 36;
    static constexpr int kN = 2 * kMaxS + 1;

    CacheBank();
    ~CacheBank();

    // ---------- hilo de audio ----------
    // clave del contenido actual del loop; stable = se puede cachear
    void publish(uint64_t key, long len, bool stable);
    // buffer listo para 'semis' y para la clave publicada (o nullptr)
    const CacheBuf* get(int semis) const;
    void request(int semis);           // pedir con prioridad
    void tick() { blockCounter.fetch_add(1, std::memory_order_release); }
    std::atomic<bool> formants { false };   // la clave publicada debe incluirlo
    void setConfig(const RbConfig& c) { const std::lock_guard<std::mutex> l(cfgMutex); cfg = c; }
    RbConfig config() const { const std::lock_guard<std::mutex> l(cfgMutex); return cfg; }

    // ---------- hilo de render ----------
    // hace una unidad de trabajo; devuelve true si hizo algo
    bool work(double sr, int range, long maxVersions);
    std::atomic<const LoopUnit*> unit { nullptr };      // loop activo (lo cambia el audio)
    std::atomic<const LoopUnit*> reading { nullptr };   // loop que se esta copiando ahora
    void clearAll();                    // solo con el audio parado

    // ---------- GUI ----------
    int readyCount() const { return readyN.load(); }
    bool readyFor(int semis) const;
    int renderingSemis() const { return rendering.load(); }
    long publishedLen() const { return pubLen.load(); }

private:
    bool renderOne(int semis, double sr);
    void retireAll();
    void collect(bool force);

    std::array<std::atomic<CacheBuf*>, kN> slots;
    std::atomic<uint64_t> slotKey { 0 };       // clave para la que valen los slots
    std::atomic<uint64_t> pubKey { 0 };        // clave publicada por el audio
    std::atomic<long> pubLen { 0 };
    std::atomic<bool> pubStable { false };
    std::atomic<uint64_t> reqLo { 0 }, reqHi { 0 };
    std::atomic<uint64_t> blockCounter { 0 };
    std::atomic<int> readyN { 0 };
    std::atomic<int> rendering { -999 };

    mutable std::mutex cfgMutex;
    RbConfig cfg;
    // solo hilo de render
    std::vector<std::unique_ptr<CacheBuf>> owned;
    struct Retired { std::unique_ptr<CacheBuf> buf; uint64_t stamp; };
    std::vector<Retired> retired;
    std::vector<float> srcL, srcR;
    uint64_t srcKey = 0;
    long srcLen = 0;
};

class RenderThread {
public:
    RenderThread() = default;
    ~RenderThread() { stop(); }
    void start(std::vector<CacheBank*> banks, double sr);
    void stop();
    void setParams(int range, long budgetBytesPerLoop) { rangeA = range; budgetA = budgetBytesPerLoop; }

private:
    void run();
    std::vector<CacheBank*> work;
    std::thread th;
    std::atomic<bool> quit { false };
    std::atomic<int> rangeA { 24 };
    std::atomic<long> budgetA { 128L << 20 };
    double sr = 48000.0;
};

} // namespace lareira
