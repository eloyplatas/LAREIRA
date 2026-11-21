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
#include "LoopUnit.h"

namespace lareira {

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
