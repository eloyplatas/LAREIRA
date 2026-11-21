// Lareira - un looper estereo basado en el nucleo de SooperLooper
// (plugin.cc de Jesse Chappell, GPL v2 o posterior).
#pragma once

#include <vector>
#include <cstdint>
#include "../core/ladspa.h"
#include "../core/plugin.hpp"

namespace lareira {

// Comandos (mismos valores que Event::command_t / MULTI_* del nucleo)
enum Cmd {
    CmdUndo = 0, CmdRedo = 1, CmdReplace = 2, CmdReverse = 3, CmdScratch = 4,
    CmdRecord = 5, CmdOverdub = 6, CmdMultiply = 7, CmdInsert = 8, CmdMute = 9,
    CmdDelay = 10, CmdOneShot = 14, CmdTrigger = 15, CmdSubstitute = 16,
    CmdUndoAll = 17, CmdRedoAll = 18, CmdMuteOn = 19, CmdMuteOff = 20,
    CmdPause = 21
};

// Estados (valores de LooperState)
enum State {
    StOff = 0, StWaitStart = 1, StRecording = 2, StWaitStop = 3, StPlaying = 4,
    StOverdubbing = 5, StMultiplying = 6, StInserting = 7, StReplacing = 8,
    StDelay = 9, StMuted = 10, StScratching = 11, StOneShot = 12,
    StSubstitute = 13, StPaused = 14, StOffMuted = 20
};

// Vista de solo lectura del loop actual, para el lector adelantado del pitch
class LoopUnit;

struct LoopView {
    const LoopUnit* unit = nullptr;
    const float* buf[2] = { nullptr, nullptr };
    unsigned long mask = 0;
    unsigned long start = 0;     // lLoopStart
    unsigned long length = 0;    // lLoopLength
    double pos = 0.0;            // dCurrPos
    float rate = 1.0f;           // fCurrRate (-1 = reverse)
    int state = StOff;
    bool valid = false;
    uintptr_t chunkId = 0;       // identidad del chunk de cabeza (cambia con undo/redo/overdub)
};

class LoopUnit {
public:
    LoopUnit() = default;
    ~LoopUnit();

    bool init(double sampleRate, int maxBlock, float memorySecs, int index);
    void release();

    // comando momentaneo (se aplica al principio del siguiente process)
    void command(int cmd);
    void setPort(int port, float v) { ports[port] = v; }
    float getPort(int port) const { return ports[port]; }

    // n <= maxBlock. syncIn: buffer de sincronia de entrada (n muestras)
    // syncSelf: este loop es la fuente de sync (no sincroniza consigo mismo)
    void process(const float* inL, const float* inR, float* outL, float* outR,
                 int n, const float* syncIn, bool syncSelf);

    const float* syncOut() const { return syncOutBuf.data(); }

    int state() const { return (int) ports[SooperLooper::State]; }
    int nextState() const { return (int) ports[SooperLooper::NextState]; }
    bool waiting() const { return ports[SooperLooper::Waiting] != 0.0f; }
    float loopSecs() const { return ports[SooperLooper::LoopLength]; }
    float posSecs() const { return ports[SooperLooper::LoopPosition]; }
    float cycleSecs() const { return ports[SooperLooper::CycleLength]; }
    float freeSecs() const { return ports[SooperLooper::LoopFreeMemory]; }
    bool hasLoop() const;

    LoopView view() const;

    // mueve el cabezal de reproduccion (solo en estados de reproduccion/mute).
    // Devuelve false si el estado no lo permite.
    bool seek(double pos);

    // lectura del loop "logico" (resuelve las zonas aun no copiadas de un
    // chunk nuevo de overdub/replace leyendo de su chunk de origen).
    // Devuelve la posicion siguiente. Hilo de audio.
    long readRange(float* dl, float* dr, long count, long pos, int dir) const;

    // carga audio en el loop grabandolo a traves del nucleo (como load_loop de
    // SooperLooper). Llamar SOLO con el audio detenido o bajo el lock de proceso.
    bool loadAudio(const float* L, const float* R, long frames, bool muted);

    // lectura de la forma de onda (hilo de UI; solo aproximado)
    unsigned long readLoop(int ch, float* dst, unsigned long frames, unsigned long offset) const;

private:
    LADSPA_Descriptor* desc = nullptr;
    LADSPA_Handle inst[2] = { nullptr, nullptr };
    float ports[SooperLooper::LASTPORT] = {};
    float slaveSync = 1.0f;
    float slaveDummy = 0.0f;
    std::vector<float> syncOutBuf, dummyBuf;
    int cmdQueue[16];
    int cmdHead = 0, cmdTail = 0;
    double sr = 48000.0;
    int maxBlock = 0;
};

} // namespace lareira
