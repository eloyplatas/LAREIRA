// Lareira - 4 loopers SooperLooper con transposicion por MIDI externo
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <climits>
#include <atomic>
#include "LoopUnit.h"
#include "PitchVoice.h"
#include "TransposeCache.h"
#include "LoopFX.h"
#include "TapeVoice.h"
#include "StretchVoice.h"
#include "ClockOut.h"
#include <mutex>
#include <thread>
#include <condition_variable>

namespace lareira {

constexpr int kNumLoops = 4;
constexpr int kMaxParts = 4;
constexpr int kSeqMax = 16;
constexpr int kNumPatterns = 3;       // grabadores de gestos
constexpr int kNumRecalls = 5;        // instantaneas de reproduccion
constexpr int kNumMemories = 5;       // memorias de todos los parametros
constexpr int kPatEvents = 4096;
// destinos especiales de MIDI learn
constexpr int kTgtStepBase = 2000;    // 2000 + loop*64 + carril*16 + paso
constexpr int kTgtTrimBase = 3000;    // 3000 + loop*2 + (0 inicio, 1 final)

// Mapa de notas de control (desplazamiento sobre "nota base de control")
enum CtrlNote {
    CnRecord = 0, CnOverdub, CnMultiply, CnInsert, CnReplace, CnReverse, CnMute,
    CnUndo, CnRedo, CnOneShot, CnTrigger, CnSubstitute,
    CnUndoAll = 12, CnPause, CnTransposeReset, CnMarkAll,
    CnSelect1 = 16, CnSelect2, CnSelect3, CnSelect4,
    CnMark1 = 20, CnMark2, CnMark3, CnMark4,
    CnPlayStop = 24, CnAllStartStop, CnSeqRec, CnSeqOnOff,
    CnStutter = 28, CnScramble, CnTapeStop, CnBounce,
    CnNextPart = 32, CnPartA, CnPartB, CnPartC, CnPartD,
    CnGate = 37, CnHalf, CnDouble, CnFixTempo, CnSlipBack, CnSlipFwd,
    CnMulti = 43, CnSusRec, CnSusOvr, CnSusMute, CnSusRev,
    CnCount = 48
};

// Acciones (para MIDI learn y la GUI). Por looper: id = loop * 64 + accion.
enum Action {
    AcRec = 0, AcOvr, AcMult, AcIns, AcRpl, AcRev, AcMute, AcUndo, AcRedo, AcOnce, AcTrig, AcSub,
    AcClear, AcPause, AcTr0, AcPlayStop, AcSeqRec, AcSeqOnOff, AcStutter, AcScramble, AcTapeStop,
    AcNextPart, AcMark, AcSelect, AcPartA, AcPartB, AcPartC, AcPartD,
    AcGate, AcHalf, AcDouble, AcFixTempo, AcSlipBack, AcSlipFwd, AcSlipZero,
    AcMul2, AcMul3, AcMul4, AcDiv2, AcDiv4, AcUndoEdit, AcLibNext, AcLibPrev,
    AcMulti, AcSusRec, AcSusOvr, AcSusMute, AcSusRev, AcSusRpl, AcSusHalf, AcVinyl, AcFreeze, AcStepOn,
    AcCueRec, AcStepClear, AcStepRand, AcResync, AcTrimApply, AcLockClear,
    AcResetParams,
    AcLoopCount,
    // globales: id = 1000 + accion
    AgAllStartStop = 1000, AgBounce, AgMarkAll, AgPartA, AgPartB, AgPartC, AgPartD, AgMetro,
    AgStoreA, AgStoreB, AgSceneA, AgSceneB,
    AgPat1, AgPatLast = AgPat1 + kNumPatterns - 1, AgRecall1, AgRecallLast = AgRecall1 + kNumRecalls - 1,
    AgRecallShift, AgRecallClear, AgPatStopAll, AgResyncAll,
    AgMem1, AgMemLast = AgMem1 + kNumMemories - 1, AgMemClear,
    // v0.8: vaciar un hueco concreto (menu del clic derecho)
    AgPatClr1, AgPatClrLast = AgPatClr1 + kNumPatterns - 1,
    AgRecClr1, AgRecClrLast = AgRecClr1 + kNumRecalls - 1,
    AgMemClr1, AgMemClrLast = AgMemClr1 + kNumMemories - 1,
    AgCount
};

struct LoopStatus {
    std::atomic<int> state { 0 };
    std::atomic<int> nextState { -1 };
    std::atomic<bool> waiting { false };
    std::atomic<float> lenSecs { 0.0f };
    std::atomic<float> posSecs { 0.0f };
    std::atomic<float> cycleSecs { 0.0f };
    std::atomic<int> semis { 0 };
    std::atomic<int> wantSemis { 0 };
    std::atomic<bool> priming { false };
    std::atomic<float> peak { 0.0f };
    std::atomic<int> loopVersion { 0 };
    std::atomic<int> chordN { 0 };
    std::array<std::atomic<int>, 4> chord {};
    std::atomic<int> cacheReady { 0 };
    std::atomic<int> cacheRendering { -999 };
    std::atomic<bool> fromCache { false };
    // nuevos
    std::atomic<int> part { 0 };            // parte activa
    std::atomic<int> pendingPart { -1 };
    std::atomic<int> partsUsed { 0 };       // bit por parte con audio
    std::atomic<bool> stopped { false };    // parado con PLAY/STOP
    std::atomic<bool> stopPending { false };
    std::atomic<int> countIn { 0 };         // tiempos de cuenta que quedan
    std::atomic<bool> seqRec { false }, seqOn { false };
    std::atomic<int> seqLen { 0 }, seqStep { 0 };
    std::array<std::atomic<int>, kSeqMax> seqSemis {};   // semitono principal de cada paso
    std::atomic<bool> tape { false };
    // v0.5
    std::atomic<float> factor { 1.0f };     // velocidad de reproduccion (tempo)
    std::atomic<bool> stretching { false }; // suena con cabezal propio (tempo distinto)
    std::atomic<bool> fixing { false };     // fijando el tempo / edicion en curso
    std::atomic<float> nativeBpm { 0.0f };
    std::atomic<int> libIndex { -1 };
    std::atomic<int> msg { 0 };             // ultimo aviso (ver describeMsg)
    std::atomic<int> msgCount { 0 };
    // v0.6
    std::atomic<int> wraps { 0 };            // vueltas contadas para la accion encadenada
    std::atomic<bool> frozen { false };
    std::atomic<int> stepNow { -1 };         // paso del secuenciador que suena
    std::atomic<float> recLeftSecs { 0.0f }; // grabacion de longitud fija: lo que falta
    // v0.7
    std::atomic<bool> cueOn { false };
    std::atomic<int> ovrLeft { 0 };          // overdub de N vueltas: vueltas que quedan
};

struct PatStatus {
    std::atomic<int> state { 0 };            // 0 vacio, 1 armado, 2 grabando, 3 sonando, 4 parado
    std::atomic<bool> overdub { false };
    std::atomic<float> progress { 0.0f };
    std::atomic<int> events { 0 };
};

struct MidiMap {
    int type = 0;        // 1 nota, 2 CC
    int chan = 0;        // 1..16
    int num = 0;
    int target = -1;     // >= 0 accion; <= -10: parametro indice (-10 - idx)
};

} // namespace lareira

class LareiraProcessor : public juce::AudioProcessor, private juce::AudioProcessorParameter::Listener
{
public:
    LareiraProcessor();
    ~LareiraProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Lareira"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ---- hilo de mensajes ----
    void sendCommand(int loop, int cmd);              // comando del nucleo
    void sendAction(int actionId, bool on = true);    // accion Lareira (on=false: soltar)
    void applyQualityIfChanged();
    int exportLoops(const juce::File& dir);
    bool importFile(int loop, const juce::File& file, juce::String& error);
    int readWaveform(int loop, float* minMax, int numPoints);
    bool bounceMarked(juce::String& msg);

    // ediciones destructivas (hilo de mensajes; se hacen en segundo plano y se
    // intercambian en el hilo de audio sin cortes)
    enum JobType { JobNone = 0, JobFix, JobTrim, JobMul, JobDiv, JobUndo, JobFile, JobLib };
    void requestJob(int loop, int type, double a = 0.0, double b = 0.0, const juce::String& path = {});
    std::array<std::atomic<float>, lareira::kNumLoops> trimA {}, trimB {};   // vista previa del recorte (s)
    bool hasBackup(int loop);
    void setLibraryFolder(const juce::File& dir);
    juce::File getLibraryFolder();
    int libraryCount();
    juce::String libraryName(int loop);
    static juce::String describeMsg(int code);

    // v0.6: secuenciador de pasos (16 por looper) y escenas A/B
    std::array<std::array<std::atomic<int>, 16>, lareira::kNumLoops> steps {};
    std::atomic<bool> haveSceneA { false }, haveSceneB { false };
    void storeScene(int which);

    // v0.7: p-locks por paso (slice, pan, nivel)
    std::array<std::array<std::atomic<int>, 16>, lareira::kNumLoops> stepSlice {}, stepPan {}, stepLvl {};
    void editStepLane(int loop, int lane, int step, int delta, bool clear);   // carril: 0 tipo, 1 slice, 2 pan, 3 nivel
    void setStepLane(int loop, int lane, int step, float norm);              // desde un CC
    static juce::String stepLaneText(int lane, int value);
    int stepLaneValue(int loop, int lane, int step) const;
    // grabadores de gestos y recalls
    std::array<lareira::PatStatus, lareira::kNumPatterns> patStat;
    std::array<std::atomic<bool>, lareira::kNumRecalls> recallFull {};
    std::atomic<bool> recallShift { false };      // (compatibilidad) GUARDAR mantenido
    std::array<std::atomic<bool>, lareira::kNumMemories> memFull {};
    // v0.8: pulsacion larga = guardar; se marca para que la GUI lo muestre
    std::array<std::atomic<float>, lareira::kNumRecalls> recallHold {};
    std::array<std::atomic<float>, lareira::kNumMemories> memHold {};
    std::array<std::atomic<float>, lareira::kNumPatterns> patHold {};
    std::array<std::atomic<int>, lareira::kNumRecalls + lareira::kNumMemories> slotFlash {};   // contador de guardados
    static constexpr double kLongPress = 0.5;    // segundos
    // v0.8: mapas MIDI a fichero
    bool saveMidiMap(const juce::File& f) const;
    bool loadMidiMap(const juce::File& f, juce::String& err);
    std::unique_ptr<juce::XmlElement> mapsToXml() const;
    int mapsFromXml(const juce::XmlElement& x);
    std::array<std::atomic<float>, lareira::kNumLoops> disint {};   // desintegracion actual (GUI)
    std::atomic<float> clockBpm { 0.0f };
    std::atomic<float> editorScale { 1.0f };       // tamano de la ventana (se guarda con el proyecto)          // tempo del reloj MIDI que sale (0 = parado)
    bool setClockDevice(const juce::String& id) { return clockOut.open(id); }
    juce::String clockDevice() const { return clockOut.deviceId(); }
    lareira::ClockOut clockOut;

    // MIDI learn
    std::atomic<int> learnTarget { -1 };       // accion o parametro esperando MIDI
    std::atomic<bool> learnMode { false };
    std::atomic<int> learnVersion { 0 };
    juce::String describeTarget(int target) const;
    juce::String describeMap(const lareira::MidiMap& m) const;
    std::vector<lareira::MidiMap> getMaps() const;
    void clearMaps();
    juce::String lastLearnText;                 // solo GUI

    juce::AudioProcessorValueTreeState apvts;
    std::array<lareira::LoopStatus, lareira::kNumLoops> status;
    std::atomic<int> selectedLoop { 0 };
    std::atomic<int> lastMidiNote { -1 };
    std::atomic<int> lastMidiChan { -1 };
    std::atomic<int> lastMidiResult { 0 };
    std::atomic<int> lastMidiMask { 0 };
    std::atomic<int> midiCounter { 0 };
    std::atomic<float> inputPeak { 0.0f };
    std::atomic<int> numParts { 1 };

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static juce::String noteName(int note);

private:
    void processChunk(juce::AudioBuffer<float>&, juce::MidiBuffer&);
    void handleMidi(const juce::MidiMessage& m, int samplePos);
    void doAction(int loop, int action, bool on);
    void doGlobal(int action, bool on);
    void handleNoteOn(int loop, int note);
    void handleNoteOff(int loop, int note);
    void resetKeys(int loop);
    void setMarked(int loop, bool on);
    void setParamFromAudio(const char* id, float norm);
    void setLoopParam(int loop, const char* base, float plainValue);
    bool suppressRestart = false;
    void applyLoopParams(double bpm);
    void makeSync(int n, bool playing, double ppq, double bpm, int quant, int eighths);
    void startStop(int loop, bool start, bool immediate);
    void requestPart(int loop, int part);
    void renderLoop(int i, const lareira::LoopView& V, float* L, float* R, int n, const int* list, int nl, float bend);
    lareira::LoopUnit& act(int i) { return *slots[(size_t) i][(size_t) activePart[(size_t) i]]; }
    const lareira::LoopUnit& act(int i) const { return *slots[(size_t) i][(size_t) activePart[(size_t) i]]; }

    // partes: cada looper tiene hasta 4 loops (la memoria se reparte) + uno de
    // reserva donde se preparan las ediciones destructivas
    std::array<std::array<lareira::LoopUnit, lareira::kMaxParts + 1>, lareira::kNumLoops> units;
    std::array<std::array<lareira::LoopUnit*, lareira::kMaxParts>, lareira::kNumLoops> slots {};
    std::array<lareira::LoopUnit*, lareira::kNumLoops> spare {};
    lareira::LoopUnit& part(int i, int p) { return *slots[(size_t) i][(size_t) p]; }
    const lareira::LoopUnit& part(int i, int p) const { return *slots[(size_t) i][(size_t) p]; }
    std::array<int, lareira::kNumLoops> activePart {};
    std::array<int, lareira::kNumLoops> pendingPart {};

    std::array<lareira::PitchVoice, lareira::kNumLoops> voices;
    std::array<lareira::LoopView, lareira::kNumLoops> views;
    std::array<lareira::LoopFX, lareira::kNumLoops> fx;
    std::array<std::array<lareira::TapeVoice, 4>, lareira::kNumLoops> tapes;

    struct KeyState {
        int held[128] = {};
        int counter = 0;
        int midiSemis = 0;
        bool midiActive = false;
        int chord[4] = {};
        int chordNote[4] = {};
        int chordN = 0;
        float bend = 0.0f;
        bool anyHeld() const { for (int i = 0; i < 128; ++i) if (held[i]) return true; return false; }
    };
    std::array<KeyState, lareira::kNumLoops> keys;
    void rebuildChordFromHeld(int loop);
    void addToChord(int loop, int note);

    // secuencias de transposicion
    struct Seq {
        int step[lareira::kSeqMax][4] = {};
        int stepN[lareira::kSeqMax] = {};
        int len = 0;
        int cur = 0;
        bool rec = false, on = false;
        long long lastNoteTime = -1000000;
        long lastPos = -1;
        long lastCycle = -1;
    };
    std::array<Seq, lareira::kNumLoops> seqs;

    // transporte (PLAY/STOP con fundidos)
    struct Transport {
        float gain = 1.0f, target = 1.0f, step = 0.0f;
        bool stopped = false, stopAtEnd = false, muteWhenSilent = false;
        long lastPos = -1;
    };
    std::array<Transport, lareira::kNumLoops> tr;

    // cuenta previa
    std::array<long long, lareira::kNumLoops> countInLeft {};
    double clickPhase = 0.0;
    long long clickLeft = 0;
    bool clickAccent = false;
    long long beatCounter = 0;

    // pulsaciones (larga / doble)
    struct Press { long long downAt = -1; long long lastTap = -1000000; };
    std::array<std::array<Press, lareira::CnCount>, lareira::kNumLoops> presses;
    long long sampleClock = 0;

    // MIDI learn (fijo, sin reservar memoria en el hilo de audio)
    std::array<lareira::MidiMap, 512> maps;
    std::atomic<int> mapCount { 0 };
    juce::SpinLock mapLock;

    // carga de audio pendiente
    struct PendingAudio { std::vector<float> L, R; double sr = 0; double bpm = 0; bool muted = false; bool valid = false; };
    std::array<std::array<PendingAudio, lareira::kMaxParts>, lareira::kNumLoops> pending;
    void applyPending();
    bool readLoopAudio(int loop, int part, juce::AudioBuffer<float>& out);

    // acordes
    struct XVoice { int semis = 0; float gain = 0.0f, target = 0.0f; bool active = false; };
    std::array<std::array<XVoice, 3>, lareira::kNumLoops> xvoices {};
    std::array<float, lareira::kNumLoops> normCur {};
    juce::AudioBuffer<float> coreCopy, tmpA;

    // cache
    std::array<lareira::CacheBank, lareira::kNumLoops> banks;
    lareira::RenderThread renderer;
    std::array<long long, lareira::kNumLoops> editVersion {}, samplesSinceEdit {};
    std::array<uint64_t, lareira::kNumLoops> lastKey {};
public:
    lareira::CacheBank& bank(int i) { return banks[(size_t) i]; }
private:
    // cola GUI -> audio (comandos del nucleo y acciones)
    juce::AbstractFifo cmdFifo { 256 };
    std::array<int, 256> cmdLoopBuf {}, cmdBuf {};
    juce::AbstractFifo actFifo { 256 };
    std::array<int, 256> actBuf {}, actOn {};

    juce::AudioBuffer<float> loopOut, inCopy, dryBuf;
    juce::MidiBuffer chunkMidi;
    std::vector<float> syncHost, syncOnes;

    double sr = 0.0;
    int maxBlock = 0;
    bool prepared = false;
    double tempoCounter = 0.0;
    long long lastUnitIndex = LLONG_MIN;
    int lastQuality = -1;
    int lastMem = -1, lastParts = -1;
    std::array<int, lareira::kNumLoops> lastState {};
    std::array<float, lareira::kNumLoops> levelCur {}, panCur {};
    float monitorCur = 1.0f;
    std::atomic<double> curBpmA { 120.0 };
    float partSecs = 60.0f;
    std::mutex loadMutex;
    double curBpm = 120.0;
    int curNum = 4;

    // punteros a parametros (cacheados: nada de buscar por nombre en el hilo de audio)
    // ---- v0.5: tempo, slip, transporte, trabajos ----
    struct VPlay {
        bool virt = false;          // cabezal propio (tempo distinto del de grabacion)
        double q = 0.0;             // posicion del cabezal propio
        float w = 0.0f;             // peso de la via virtual
        double lastFactor = 1.0;
        long long stable = 0;       // muestras con el mismo factor
        int pendingCmd = -1;        // comando esperando a fijar el tempo
        double slipApplied = 0.0;   // desplazamiento aplicado (muestras)
        long xfLeft = 0; double xfPos = 0.0; int xfDir = 1;   // fundido de salto
        bool stoppedByHost = false;
        int wraps = 0;
        int prevState = 0;
        const lareira::LoopUnit* unit = nullptr;   // loop que lee la via virtual
        long len = 0; int dir = 1;
        double fOut = 1.0;                      // factor durante el fundido de salida
    };
    std::array<std::atomic<const lareira::LoopUnit*>, lareira::kNumLoops> virtBusy {};
    std::array<VPlay, lareira::kNumLoops> vp;
    std::array<lareira::StretchVoice, lareira::kNumLoops> stretch;
    std::array<const lareira::LoopUnit*, lareira::kNumLoops> xfUnit {};
    std::array<std::array<double, lareira::kMaxParts>, lareira::kNumLoops> nativeBpm {};
    double tempoFactor(int i) const;
    double speedMul(int i) const;
    void jumpTo(int i, double pos);          // salto con fundido (inmediato)
    double hostAlignedPos(int i, double ppq) const;
    void postMsg(int i, int code);
    bool isEditAction(int a) const;
    void doActionRouted(int loop, int action, bool on);
    void doActionRoutedImpl(int loop, int action, bool on);
    void doGlobalImpl(int action, bool on);
    void startCue(int loop, int idx, int note);
    bool inGroup = false;
    bool hostWasPlaying = false;
    double lastPpq = 0.0, expectPpq = -1.0;
    double metroPhase = 0.0;
    long long metroLeft = 0; double metroPh = 0.0; bool metroAccent = false;
    std::vector<float> syncVirt;
    juce::AudioBuffer<float> vbuf;

    // intercambio de loops preparados en segundo plano
    struct Swap {
        std::atomic<int> state { 0 };     // 0 nada, 1 preparando, 2 listo
        int part = 0;
        long newLen = 0, oldLen = 0;
        double bpm = 0.0;
        int mode = 0;                     // 0 posicion proporcional, 1 modulo, 2 al final del loop desde 0, 3 ya desde 0
        double offset = 0.0;              // restar a la posicion (recorte)
    };
    std::array<Swap, lareira::kNumLoops> swaps;
    std::array<std::atomic<int>, lareira::kNumLoops> rtJob {};
    std::array<std::atomic<int>, lareira::kNumLoops> jobsBusy {};
    // v0.6
    std::array<long long, lareira::kNumLoops> recLeft {};      // grabacion de longitud fija (-1 = no)
    std::array<long long, lareira::kNumLoops> sliceLeft {};    // slice sonando (muestras que quedan)
    std::array<int, lareira::kNumLoops> vinylHold {};
    std::array<int, lareira::kNumLoops> fbLast {};
    int fbModeLast = 0;
    std::array<int, lareira::kNumLoops> prevRecState {};
    void startedLoop(int i);
    void stopAtEnd(int i);
    void triggerSlice(int i, int idx);
    void runFollow(int i);
    void applyScenes();
    static int detectBeats(const std::vector<float>& L, double sr, int num);
    std::vector<juce::RangedAudioParameter*> sceneParams;
    std::vector<float> sceneA, sceneB;
    float lastXf = -1.0f;
    juce::SpinLock sceneLock;
    // envios: delay sincronizado y reverb
    std::vector<float> dlL, dlR; long dlPos = 0;
    juce::Reverb reverb;
    juce::AudioBuffer<float> sendDel, sendRev, inBufs;   // peticion desde el audio (tipo*16+arg)
    struct GuiJob { int loop, type; double a, b; juce::String path; };
    std::vector<GuiJob> guiJobs;
    std::mutex jobMutex;
    std::condition_variable jobCv;
    std::thread jobThread;
    std::atomic<bool> jobQuit { false };
    void jobRun();
    void runJob(const GuiJob& j);
    bool loadIntoSpare(int i, int part, const std::vector<float>& L, const std::vector<float>& R, double bpm, int mode, double offset, bool backup);
    void doSwap(int i);
    struct Backup { std::vector<float> L, R; double bpm = 0.0; int part = 0; bool valid = false; };
    std::array<Backup, lareira::kNumLoops> backups;
    std::mutex libMutex;
    juce::File libFolder;
    juce::Array<juce::File> libFiles;
    std::array<juce::String, lareira::kNumLoops> libNames;
    std::array<std::atomic<int>, lareira::kNumLoops> libReq {};
    bool readFileFitted(const juce::File& f, std::vector<float>& L, std::vector<float>& R);

    // ---- v0.7 ----
    // parametros grabables en los gestos y escucha de cambios
    void parameterValueChanged(int index, float newValue) override;
    void parameterGestureChanged(int, bool) override {}
    std::vector<char> recordable;
    struct PatEv { long long t; int kind; int id; float val; };     // kind 0 parametro, 1 accion on, 2 accion off
    struct SlotPress { long long downAt = -1; bool saved = false; };
    std::array<SlotPress, lareira::kNumRecalls> recPress;
    std::array<SlotPress, lareira::kNumMemories> memPress;
    void slotTick();
    std::array<std::vector<int>, lareira::kNumLoops> perLoopParams;
    lareira::RbConfig rbCfg() const;
    lareira::RbConfig lastRb;
    bool rbPrepared = false;
    // delay/reverb v0.8
    std::vector<float> preL, preR; long prePos = 0;
    float dTone[2] = { 0, 0 }, dLow[2] = { 0, 0 }, rLow[2] = { 0, 0 }, rHigh[2] = { 0, 0 };
    double dModPh = 0.0; double dCur = -1.0; long delTail = 0;
    struct Pattern {
        int state = 0; bool overdub = false;
        std::array<PatEv, lareira::kPatEvents> ev {};
        int n = 0, next = 0;
        long long len = 0, t0 = 0, pos = 0;
        long long downAt = -1, lastTap = -1000000; int tapFrom = 0;
    };
    std::array<Pattern, lareira::kNumPatterns> pats;
    std::atomic<bool> patAny { false };        // algun gestor armado o grabando/overdub
    bool applyingPattern = false;
    int captureDepth = 0;
    std::thread::id audioThread;
    juce::SpinLock capLock;
    struct CapEv { int kind, id; float val; };
    std::array<CapEv, 1024> capQueue {}; int capN = 0;
    void capture(int kind, int id, float val);
    void patPress(int k, bool on);
    void patInsert(Pattern& P, const PatEv& e);
    void patFire(const PatEv& e);
    long long patNextDelta() const;
    void patAdvance(int n);
    void patStatusUpdate();
    bool patWants() const;
    // recalls
    struct Recall { bool full = false; struct L { bool has = false, stopped = false, rev = false; double frac = 0; float speed = 1, wpos = 0, wlen = 1, level = 0; } l[lareira::kNumLoops]; };
    std::array<Recall, lareira::kNumRecalls> recalls;
    void recallStore(int k);
    void recallApply(int k);
    // memorias: todos los parametros (salvo los de sistema) + pasos y p-locks
    struct Memory { bool full = false; std::vector<float> vals; std::array<std::array<int, 16>, lareira::kNumLoops> st {}, sl {}, sp {}, sv {}; };
    std::array<Memory, lareira::kNumMemories> mems;
    std::vector<char> memSkip;
    void memStore(int k);
    void memApply(int k);
    // cue
    struct Cue { bool active = false; int note = -1; long srcPos = 0; long long t0 = 0; };
    std::array<Cue, lareira::kNumLoops> cue;
    std::array<float, lareira::kNumLoops> thruGain {};
    // overdub de N vueltas, reset por compases
    std::array<int, lareira::kNumLoops> ovrCount {}, prevOvrSt {};
    std::array<long long, lareira::kNumLoops> resetIdx {};
    double beatClock = 0.0;
    juce::Random rng7 { 7177 };
    // reloj MIDI
    void renderClock(juce::MidiBuffer& midi, int n);
    bool clockRunning = false;
    double blockStartMs = 0.0;
    void clockEvent(juce::MidiBuffer& midi, const juce::MidiMessage& msg, int pos);
    double clockPhase = 0.0, clockNext = 0.0, clockLoopTicks = -1.0, lastPpqEnd = 0.0;
    // alimentar un loop con la salida de otro
    juce::AudioBuffer<float> feedPrev, feedIn;

    struct GP {
        std::atomic<float> *sync, *quant, *eighths, *monitor, *quality, *root, *ctrlbase, *keylow, *range,
            *midimode, *keymode, *memory, *poly, *cachemem, *saveaudio, *tmode, *formant, *glide, *bendrange,
            *harm, *hkey, *hscale, *fadetime, *rthresh, *countin, *nparts, *seqadv, *defmap,
            *tfollow, *fixmode, *htransport, *metro, *metrolevel, *fitimport, *group,
            *multimode, *reclen, *afterrec, *kbdfunc, *nslices, *midifb, *fbbase, *mixloops,
            *deltime, *delfb, *revsize, *xfade, *patquant, *clockout, *clockmaster, *clockbeats,
            *rbengine, *rbpitch, *rbtrans, *rbdetect, *rbphase, *rbsmooth, *rbchan, *rbformant,
            *delms, *delmode, *deltone, *dellow, *delmod, *dellevel, *del2rev,
            *revdamp, *revwidth, *revpre, *revlow, *revhigh, *revlevel, *revfreeze;
    } g {};
    struct LP {
        std::atomic<float> *level, *pan, *fb, *lsync, *transp, *kbd, *win, *winstart, *stut, *stutdiv,
            *scr, *scrdiv, *tape, *tapetime, *filt, *wear, *wearprog, *startmode, *stopmode,
            *fine, *slip, *speed,
            *fbplay, *restart, *input, *pgroup, *fan, *faact, *slicer, *slicedepth, *trem, *tremdepth, *trempan,
            *isolo, *isomid, *isohi, *lofi, *delsend, *revsend, *freeze, *stepon,
            *wpos, *wlen, *phase, *skew, *ovrlaps, *resetbars, *autoprob, *autogrid, *cuerec,
            *hdry, *drive, *filtres, *chorus, *flanger, *ring, *ringfreq, *comp, *width,
            *tapeon, *wow, *wowrate, *flutter, *flutrate, *tsat, *thiss, *tage, *tdrop, *tdisint, *tdisvel;
        std::atomic<float>* afx[lareira::kNumStepFx];
        std::atomic<float>* hlvl[3]; std::atomic<float>* hrate[3]; std::atomic<float>* hoff[3]; std::atomic<float>* hpan[3];
    };
    std::array<LP, lareira::kNumLoops> lp {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LareiraProcessor)
};
