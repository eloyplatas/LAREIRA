// Lareira - modificadores por looper (estilo Blooper/MOOD), aplicados a la
// salida del looper (ya transpuesta). Todos los efectos de tiempo se reducen a
// leer un historial de la salida con un retardo objetivo:
//   - ventana / trimmer  : solo suena un tramo del loop, que se repite
//   - stutter            : repite el tramo que empieza al pulsar (cuantizado)
//   - scramble           : en cada porcion suena otra porcion al azar del loop
//   - tape stop/start    : la "cinta" frena hasta pararse y vuelve a arrancar
//   - desgaste           : wow/flutter, saturacion, oscurecimiento, siseo y
//                          huecos, que pueden ir aumentando con cada vuelta
//   - filtro             : LP (izquierda) / HP (derecha)
// Los saltos de lectura se cruzan con un fundido corto para evitar clics.
#pragma once

#include <vector>
#include <cstdint>
#include <random>

namespace lareira {

struct FXParams {
    int   window = 0;          // 0 off, 1 = 1/2, 2 = 1/4, 3 = 1/8, 4 = 1/16 del loop
    float windowStart = 0.0f;  // 0..1 del loop
    bool  stutter = false;     // mantener para repetir
    int   stutterDiv = 2;      // 0 = 1/4 ciclo ... (ver kDivs)
    bool  scramble = false;
    int   scrambleDiv = 2;
    float filter = 0.0f;       // -1 LP .. 0 off .. +1 HP
    float wear = 0.0f;         // 0..1
    bool  wearProgressive = false;
    bool  tapeStop = false;    // true = parada; false = en marcha
    float tapeTime = 0.8f;     // segundos
    // v0.6
    int   slicer = 0;          // 0 off, 1 1/4, 2 1/8, 3 1/16, 4 swing, 5 3-3-2
    float sliceDepth = 1.0f;
    int   trem = 0;            // 0 off, 1 = 1/2 ciclo, 2 = 1/4, 3 = 1/8, 4 = 1 ciclo
    float tremDepth = 0.5f;
    bool  tremPan = false;     // true = autopan
    float isoLo = 1.0f, isoMid = 1.0f, isoHi = 1.0f;   // ganancias lineales
    float lofi = 0.0f;         // 0..1
    bool  vinyl = false;       // flanco de subida = vinyl flick
    bool  freeze = false;
    bool  stepOn = false;
    const int* steps = nullptr;   // 16 pasos (ver StepType)
    // v0.7
    const int* slices = nullptr;  // p-lock de slice por paso (-1 = sin bloqueo; 0..15 = paso de origen)
    const int* spans = nullptr;   // p-lock de pan (-999 = sin bloqueo; -100..100)
    const int* slvls = nullptr;   // p-lock de nivel (-1 = sin bloqueo; 0..100)
    float autoProb = 0.0f;        // efectos automaticos: probabilidad por casilla
    int   autoGrid = 0;           // 0 = 1/16, 1 = 1/8, 2 = 1/4 del ciclo
    int   autoMask = 0;           // bit k = efecto (k + 1) permitido
    float winPos = 0.0f, winLen = 1.0f;   // ventana libre (fraccion del loop); winLen >= 0.999 = off
    float phase = 0.0f;           // canal derecho retrasado (fraccion del ciclo)
    float skew = 0.0f;            // canal derecho con loop mas corto (deriva)
    struct Head { float lvl = 0.0f, off = 0.0f, pan = 0.0f; int rate = 0; } heads[3];
    bool  cueOn = false;          // modo cue: suena el slice tocado
    long  cueSrc = 0;             // posicion de origen en el loop
    long  cueElapsed = 0;         // muestras desde que se pulso (al inicio del bloque)
    bool  cueRec = false;         // grabar el cue en los p-locks de slice
    // v0.8
    float dry = 1.0f;             // nivel del loop original frente a los cabezales
    float drive = 0.0f, filtRes = 0.0f, chorus = 0.0f, flanger = 0.0f;
    float ring = 0.0f, ringFreq = 220.0f, comp = 0.0f, width = 1.0f;
    struct Tape {
        bool  on = false;
        float wow = 0.0f, wowRate = 0.6f, flutter = 0.0f, flutRate = 8.0f;
        float sat = 0.0f, hiss = 0.0f, age = 0.0f, drop = 0.0f;
        float disint = 0.0f, disSpeed = 0.5f;
    } tape;
};

// 10 efectos por paso (y para los efectos automaticos)
enum StepType { StNone = 0, StSilence, StLP, StHP, StRepeat, StReverse, StLofi, StOctDown,
                StStall, StRep3, StDouble,
                StRep8, StSweep, StBand, StDrive, StRing, StEcho, StScratch, StAccel, StGate4, StComb,
                StStepCount };
constexpr int kNumStepFx = StStepCount - 1;      // 20 efectos (tambien los automaticos)
const char* stepFxName(int type);                // nombre largo (1..20)
const char* stepFxShort(int type);               // nombre corto para la rejilla (0..20)

// velocidades de lectura de los cabezales: regulares, irregulares y sus reversos
constexpr int kNumHeadRates = 40;
double headRate(int index);
const char* headRateName(int index);

class LoopFX {
public:
    void prepare(double sampleRate, int maxBlock, int historyPow2);
    void reset();

    // L,R en sitio. loopPos: posicion del cabezal del nucleo al inicio del bloque.
    // loopLen/cycleLen en muestras (0 = sin loop). dir = +1 / -1.
    // playing: el loop esta sonando (no grabando ni vacio).
    void process(float* L, float* R, int n, long loopPos, long loopLen, long cycleLen,
                 int dir, bool playing, const FXParams& p, bool contentChanged);

    bool tapeStopped() const { return tapeRate <= 0.0f && tapeStopping; }
    int  passes() const { return passCount; }

private:
    float readFrac(const std::vector<float>& h, double delay) const;
    long  targetDelay(long t, long p, long L, long C, int dir, const FXParams& prm);

    double sr = 48000.0;
    std::vector<float> hL, hR;
    long mask = 0;
    long w = 0;                 // tiempo absoluto (muestras escritas)
    // lectura con crossfade
    double curDelay = 0.0, oldDelay = 0.0;
    int xfLen = 144, xfPos = 0;
    bool xfActive = false;
    // stutter / scramble
    bool stutterOn = false;
    long stutterStart = 0, stutterLen = 0, stutterArm = -1;
    long lastSlice = -1, scrSlice = 0;
    std::mt19937 rng { 12345 };
    // tape stop
    float tapeRate = 1.0f;
    bool tapeStopping = false;
    double tapeDelay = 0.0;
    // desgaste
    int passCount = 0;
    long lastPos = -1;
    float lpWear[2] = { 0, 0 };
    float dropGain = 1.0f, dropTarget = 1.0f;
    long dropTimer = 0;
    // filtro SVF (TPT)
    float ic1[2] = { 0, 0 }, ic2[2] = { 0, 0 };
    float filtCur = 0.0f;
    // v0.6
    float slGain = 1.0f;
    float isoA[2] = { 0, 0 }, isoB[2] = { 0, 0 };
    float lfHold[2] = { 0, 0 }; float lfCount = 0.0f;
    long vinylT = -1; double vinylDelay = 0.0; bool vinylPrev = false;
    std::vector<float> fzL, fzR; long fzLen = 0; bool fzPrev = false; float fzGain = 0.0f;
    struct Grain { long pos = 0, len = 0, t = 0; } grains[4];
    float stGate = 1.0f, stMix = 0.0f, stLofi = 0.0f; int stFilt = 0;
    float sIc1[2] = { 0, 0 }, sIc2[2] = { 0, 0 };
    // v0.7
    long autoIdx = -1; int autoType = 0;
    float lkPan = 0.0f, lkLvl = 1.0f, stallG = 1.0f;
    long rCount = 0; double extraR = 0.0, oldExtraR = 0.0; int xfR = 0;
    struct HeadS { double d = 0.0, oldD = 0.0; int xf = 0; float lastOff = -1.0f; int lastRate = -1; float g = 0.0f; } hs[3];
    // v0.8: efectos nuevos por paso
    float stPost = 0.0f, stG4 = 1.0f; int stPostType = 0;
    float swIc1[2] = { 0, 0 }, swIc2[2] = { 0, 0 };
    double ringPh = 0.0, stRingPh = 0.0;
    std::vector<float> combL, combR; long combW = 0;
    float dryCur = 1.0f;
    // v0.8: seccion FX
    std::vector<float> modL, modR; long modW = 0; double chPh = 0.0, flPh2 = 0.0;
    std::vector<float> flL, flR;
    float compEnv = 0.0f, compGain = 1.0f;
    float drvLp[2] = { 0, 0 };
    // v0.8: cinta
    double wowPh2 = 0.0, flutPh2 = 0.0;
    float wowN = 0.0f, wowNT = 0.0f, flutN = 0.0f, flutNT = 0.0f; long noiseT = 0, noiseT2 = 0;
    float tPre[2] = { 0, 0 }, tDe[2] = { 0, 0 }, tBump[2] = { 0, 0 }, tHf[2] = { 0, 0 }, tHiss[2] = { 0, 0 };
    float tDropG = 1.0f, tDropT = 1.0f; long tDropTimer = 0;
    float disG = 1.0f; uint32_t disSeed = 1;
    float tapeAmt = 0.0f, disAge = 0.0f;
    // coeficientes en cache (se recalculan solo cuando cambian)
    float gLp700 = 0.0f, gHp2200 = 0.0f, isoCA = 0.0f, isoCB = 0.0f;
    float hfDrop = -1.0f, hfAge = -1.0f, hfC = 0.0f;
    float fltLast = 1e9f, fltG = 0.0f, lfLast = -1.0f, lfQ = 1.0f, compT = 1.0f;
    int compCnt = 0;
    long idleSamples = 0;
    float rnd();
public:
    bool frozen() const { return fzGain > 0.0f; }
    float disintegration() const { return disAge; }
    int cueWrites[16] = {};       // salida: paso -> paso de origen grabado por el cue (-2 = nada)
};

} // namespace lareira
