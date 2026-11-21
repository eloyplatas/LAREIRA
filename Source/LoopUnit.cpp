#include "LoopUnit.h"
#include <cstring>
#include <cmath>
#include <algorithm>

extern LADSPA_Descriptor* create_sl_descriptor();
extern void cleanup_sl_descriptor(LADSPA_Descriptor*);
extern float g_sl_sample_secs;

using namespace SooperLooper;

namespace lareira {

LoopUnit::~LoopUnit() { release(); }

void LoopUnit::release()
{
    for (auto& h : inst) {
        if (h && desc) { desc->cleanup(h); }
        h = nullptr;
    }
    if (desc) { cleanup_sl_descriptor(desc); desc = nullptr; }
}

bool LoopUnit::init(double sampleRate, int maxBlk, float memorySecs, int index)
{
    release();
    sr = sampleRate;
    maxBlock = maxBlk;
    desc = create_sl_descriptor();
    if (!desc) return false;

    syncOutBuf.assign((size_t) maxBlock, 0.0f);
    dummyBuf.assign((size_t) maxBlock, 0.0f);

    std::memset(ports, 0, sizeof(ports));
    // valores por defecto de SooperLooper (looper.cpp)
    ports[DryLevel] = 0.0f;          // el monitor de entrada lo hace el procesador
    ports[WetLevel] = 1.0f;
    ports[Feedback] = 1.0f;
    ports[Rate] = 1.0f;
    ports[Multi] = -1.0f;
    ports[Sync] = 0.0f;
    ports[Quantize] = 0.0f;
    ports[UseRate] = 0.0f;
    ports[FadeSamples] = 64.0f;
    ports[PlaybackSync] = 0.0f;
    ports[UseSafetyFeedback] = 1.0f;
    ports[TriggerLatency] = 0.0f;
    ports[MuteQuantized] = 0.0f;
    ports[OverdubQuantized] = 0.0f;
    ports[RoundIntegerTempo] = 0.0f;
    ports[EighthPerCycleLoop] = 8.0f;
    ports[TempoInput] = 120.0f;
    ports[RedoTap] = 0.0f;
    ports[Round] = 0.0f;

    g_sl_sample_secs = memorySecs;
    for (unsigned int c = 0; c < 2; ++c) {
        inst[c] = desc->instantiate(desc, (unsigned long) sampleRate);
        if (!inst[c]) return false;
        sl_set_loop_index(inst[c], (unsigned int) index, c);
        for (unsigned long p = 0; p < LASTPORT; ++p)
            desc->connect_port(inst[c], p, &ports[p]);
        if (c > 0) {
            // el canal R sigue al L
            desc->connect_port(inst[c], Sync, &slaveSync);
            desc->connect_port(inst[c], SooperLooper::State, &slaveDummy);
            desc->connect_port(inst[c], LoopLength, &slaveDummy);
            desc->connect_port(inst[c], LoopPosition, &slaveDummy);
            desc->connect_port(inst[c], CycleLength, &slaveDummy);
            desc->connect_port(inst[c], LoopFreeMemory, &slaveDummy);
            desc->connect_port(inst[c], LoopMemory, &slaveDummy);
            desc->connect_port(inst[c], Waiting, &slaveDummy);
            desc->connect_port(inst[c], TrueRate, &slaveDummy);
            desc->connect_port(inst[c], NextState, &slaveDummy);
        }
        desc->activate(inst[c]);
    }
    return true;
}

void LoopUnit::command(int cmd)
{
    int next = (cmdTail + 1) & 15;
    if (next == cmdHead) return; // cola llena
    cmdQueue[cmdTail] = cmd;
    cmdTail = next;
}

void LoopUnit::process(const float* inL, const float* inR, float* outL, float* outR,
                       int n, const float* syncIn, bool syncSelf)
{
    if (!inst[0] || n <= 0) return;

    // puerto "multi": un comando se ve cuando su valor cambia (como Looper::run)
    if (cmdHead != cmdTail) {
        const int cmd = cmdQueue[cmdHead];
        if ((int) ports[Multi] == cmd) {
            ports[Multi] = -1.0f;           // diferir al siguiente ciclo
        } else {
            ports[Multi] = (float) cmd;
            cmdHead = (cmdHead + 1) & 15;
        }
    } else if (ports[Multi] >= 0.0f) {
        ports[Multi] = -1.0f;
    }

    const float userSync = ports[Sync];
    if (syncSelf) ports[Sync] = 0.0f;

    // el nucleo procesa en sitio: entrada y salida en el mismo buffer
    if (outL != inL) std::memcpy(outL, inL, sizeof(float) * (size_t) n);
    if (outR != inR) std::memcpy(outR, inR, sizeof(float) * (size_t) n);

    // canal L: sync de entrada externo, sync de salida propio
    desc->connect_port(inst[0], AudioInputPort, outL);
    desc->connect_port(inst[0], AudioOutputPort, outL);
    desc->connect_port(inst[0], SyncInputPort, const_cast<float*>(syncIn));
    desc->connect_port(inst[0], SyncOutputPort, syncOutBuf.data());
    desc->run(inst[0], (unsigned long) n);

    // canal R: sigue la sincronia del canal L
    desc->connect_port(inst[1], AudioInputPort, outR);
    desc->connect_port(inst[1], AudioOutputPort, outR);
    desc->connect_port(inst[1], SyncInputPort, syncOutBuf.data());
    desc->connect_port(inst[1], SyncOutputPort, dummyBuf.data());
    desc->run(inst[1], (unsigned long) n);

    ports[Sync] = userSync;
}

bool LoopUnit::hasLoop() const
{
    return inst[0] && sl_has_loop(inst[0]);
}

LoopView LoopUnit::view() const
{
    LoopView v;
    if (!inst[0] || !inst[1]) return v;
    auto* a = (const SooperLooperI*) inst[0];
    auto* b = (const SooperLooperI*) inst[1];
    const LoopChunk* la = a->headLoopChunk;
    const LoopChunk* lb = b->headLoopChunk;
    v.state = (int) ports[SooperLooper::State];
    if (!la || !lb || la->lLoopLength == 0) return v;
    v.unit = this;
    v.buf[0] = a->pSampleBuf;
    v.buf[1] = b->pSampleBuf;
    v.mask = a->lBufferSizeMask;
    v.start = la->lLoopStart;
    v.length = la->lLoopLength;
    v.pos = la->dCurrPos;
    v.rate = a->fCurrRate;
    v.chunkId = (uintptr_t) la;
    // ambos canales deben compartir geometria (siempre ocurre, pero comprobamos)
    v.valid = (lb->lLoopStart == la->lLoopStart && lb->lLoopLength == la->lLoopLength);
    return v;
}

bool LoopUnit::seek(double pos)
{
    if (!inst[0] || !inst[1]) return false;
    const int st = (int) ports[SooperLooper::State];
    if (st != StPlaying && st != StMuted && st != StOneShot && st != StPaused) return false;
    auto* a = (SooperLooperI*) inst[0];
    auto* b = (SooperLooperI*) inst[1];
    LoopChunk* la = a->headLoopChunk;
    LoopChunk* lb = b->headLoopChunk;
    if (!la || !lb || la->lLoopLength == 0 || la->lLoopLength != lb->lLoopLength) return false;
    const double L = (double) la->lLoopLength;
    double p = std::fmod(pos, L);
    if (p < 0) p += L;
    if (st == StPaused) { a->dPausedPos = p; b->dPausedPos = p; }
    la->dCurrPos = p;
    lb->dCurrPos = p;
    return true;
}

static inline float chunkSample(const SooperLooperI* ls, const LoopChunk* c, long q)
{
    for (int depth = 0; depth < 16 && c; ++depth) {
        const LoopChunk* src = c->srcloop;
        if (src && src != c) {
            if (c->frontfill && q >= (long) c->lMarkL && q <= (long) c->lMarkH) {
                if (!src->valid || src->lLoopLength == 0) return 0.0f;
                q = q % (long) src->lLoopLength; c = src; continue;
            }
            if (c->backfill && q >= (long) c->lMarkEndL && q <= (long) c->lMarkEndH) {
                if (!src->valid || src->lLoopLength == 0) return 0.0f;
                q = (long) ((unsigned long) (q + (long) c->lStartAdj - (long) c->lEndAdj) % src->lLoopLength);
                c = src; continue;
            }
        }
        break;
    }
    if (!c) return 0.0f;
    return ls->pSampleBuf[(c->lLoopStart + (unsigned long) q) & ls->lBufferSizeMask];
}

long LoopUnit::readRange(float* dl, float* dr, long count, long pos, int dir) const
{
    auto* a = (const SooperLooperI*) inst[0];
    auto* b = (const SooperLooperI*) inst[1];
    const LoopChunk* ca = a ? a->headLoopChunk : nullptr;
    const LoopChunk* cb = b ? b->headLoopChunk : nullptr;
    if (!ca || !cb || ca->lLoopLength == 0) {
        std::memset(dl, 0, sizeof(float) * (size_t) count);
        std::memset(dr, 0, sizeof(float) * (size_t) count);
        return pos;
    }
    const long len = (long) ca->lLoopLength;
    // camino rapido: chunk completamente relleno
    const bool simpleA = !(ca->frontfill || ca->backfill) || ca->srcloop == ca || !ca->srcloop;
    const bool simpleB = !(cb->frontfill || cb->backfill) || cb->srcloop == cb || !cb->srcloop;
    for (long i = 0; i < count; ++i) {
        if (simpleA) dl[i] = a->pSampleBuf[(ca->lLoopStart + (unsigned long) pos) & a->lBufferSizeMask];
        else dl[i] = chunkSample(a, ca, pos);
        if (simpleB) dr[i] = b->pSampleBuf[(cb->lLoopStart + (unsigned long) pos) & b->lBufferSizeMask];
        else dr[i] = chunkSample(b, cb, pos);
        pos += dir;
        if (pos >= len) pos = 0; else if (pos < 0) pos = len - 1;
    }
    return pos;
}

bool LoopUnit::loadAudio(const float* L, const float* R, long frames, bool muted)
{
    if (!inst[0] || !inst[1]) return false;
    const long freeSamps = (long) (((const SooperLooperI*) inst[0])->lBufferSize) - 1024;
    if (frames > freeSamps) frames = freeSamps;

    const int chunk = std::max(64, maxBlock);
    std::vector<float> in((size_t) chunk), out((size_t) chunk), sync((size_t) chunk, 0.0f);

    float saved[LASTPORT];
    std::memcpy(saved, ports, sizeof(ports));
    ports[TriggerThreshold] = 0.0f; ports[Sync] = 0.0f; ports[FadeSamples] = 0.0f;
    ports[InputLatency] = 0.0f; ports[OutputLatency] = 0.0f; ports[TriggerLatency] = 0.0f;
    ports[RoundIntegerTempo] = 0.0f; ports[Quantize] = 0.0f;
    const float savedSlave = slaveSync;
    slaveSync = 0.0f;

    auto runCmd = [&](int ch, float cmd) {
        ports[Multi] = cmd;
        desc->connect_port(inst[ch], AudioInputPort, in.data());
        desc->connect_port(inst[ch], AudioOutputPort, out.data());
        desc->connect_port(inst[ch], SyncInputPort, sync.data());
        desc->connect_port(inst[ch], SyncOutputPort, out.data());
        desc->run(inst[ch], 0);
    };
    // vaciar lo que hubiera
    for (int ch = 0; ch < 2; ++ch) { runCmd(ch, -1.0f); runCmd(ch, (float) CmdUndoAll); }
    for (int ch = 0; ch < 2; ++ch) { runCmd(ch, -1.0f); runCmd(ch, (float) CmdMuteOn); runCmd(ch, (float) CmdRecord); }

    for (long pos = 0; pos < frames; pos += chunk) {
        const int n = (int) std::min<long>(chunk, frames - pos);
        for (int ch = 0; ch < 2; ++ch) {
            const float* src = ch == 0 ? L : R;
            std::memcpy(in.data(), src + pos, sizeof(float) * (size_t) n);
            ports[Multi] = -1.0f;
            desc->connect_port(inst[ch], AudioInputPort, in.data());
            desc->connect_port(inst[ch], AudioOutputPort, out.data());
            desc->connect_port(inst[ch], SyncInputPort, sync.data());
            desc->connect_port(inst[ch], SyncOutputPort, out.data());
            desc->run(inst[ch], (unsigned long) n);
        }
    }
    for (int ch = 0; ch < 2; ++ch) {
        runCmd(ch, -1.0f);
        runCmd(ch, muted ? (float) CmdMuteOn : (float) CmdRecord);
    }

    const float st = ports[SooperLooper::State], ll = ports[LoopLength], lp = ports[LoopPosition];
    const float cl = ports[CycleLength], fm = ports[LoopFreeMemory], tm = ports[LoopMemory];
    std::memcpy(ports, saved, sizeof(ports));
    ports[SooperLooper::State] = st; ports[LoopLength] = ll; ports[LoopPosition] = lp;
    ports[CycleLength] = cl; ports[LoopFreeMemory] = fm; ports[LoopMemory] = tm;
    ports[Multi] = -1.0f;
    slaveSync = savedSlave;
    cmdHead = cmdTail = 0;
    return frames > 0;
}

unsigned long LoopUnit::readLoop(int ch, float* dst, unsigned long frames, unsigned long offset) const
{
    if (!inst[ch]) return 0;
    return sl_read_current_loop_audio(inst[ch], dst, frames, offset);
}

} // namespace lareira
