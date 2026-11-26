#include "PluginProcessor.h"
#include "FastMath.h"
#include "PluginEditor.h"
#include <cmath>
#include <algorithm>
#include <climits>

using namespace lareira;
using APVTS = juce::AudioProcessorValueTreeState;

namespace { struct NoCapture { bool& f; bool old; explicit NoCapture(bool& x) : f(x), old(x) { f = true; } ~NoCapture() { f = old; } }; }
static const float kMemSecs[] = { 30.0f, 60.0f, 120.0f, 240.0f };
static const long kCacheMB[] = { 128, 256, 512, 1024 };

juce::String LareiraProcessor::noteName(int note)
{
    static const char* n[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (note < 0 || note > 127) return "-";
    return juce::String(n[note % 12]) + juce::String(note / 12 - 1);
}

// =====================================================================
// parametros
// =====================================================================

APVTS::ParameterLayout LareiraProcessor::createLayout()
{
    using namespace juce;
    APVTS::ParameterLayout l;
    auto pid = [](const String& id) { return ParameterID { id, 1 }; };
    auto pct = AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return String(juce::roundToInt(v * 100.0f)) + " %"; })
                                              .withValueFromStringFunction([](const String& t) { return t.getFloatValue() / 100.0f; });
    auto noteAttr = AudioParameterIntAttributes().withStringFromValueFunction([](int v, int) { return noteName(v); });

    l.add(std::make_unique<AudioParameterChoice>(pid("sync"), "Fuente de sincronia", StringArray { "Ninguna", "Tempo del host", "Loop 1" }, 2));
    l.add(std::make_unique<AudioParameterChoice>(pid("quant"), "Cuantizacion", StringArray { "Off", "Ciclo", "Corchea", "Loop" }, 1));
    l.add(std::make_unique<AudioParameterInt>(pid("eighths"), "Corcheas por ciclo", 1, 64, 8));
    l.add(std::make_unique<AudioParameterFloat>(pid("monitor"), "Monitor de entrada", NormalisableRange<float>(0.0f, 1.0f), 1.0f, pct));
    l.add(std::make_unique<AudioParameterChoice>(pid("quality"), "Ventana de analisis", StringArray { "Estandar", "Corta (menos latencia)", "Larga (solo R2)" }, 0));
    l.add(std::make_unique<AudioParameterInt>(pid("root"), "Nota raiz", 0, 127, 60, noteAttr));
    l.add(std::make_unique<AudioParameterInt>(pid("ctrlbase"), "Nota base de control", 0, 90, 0, noteAttr));
    l.add(std::make_unique<AudioParameterInt>(pid("keylow"), "Nota minima de transposicion", 0, 127, 48, noteAttr));
    l.add(std::make_unique<AudioParameterInt>(pid("range"), "Rango de transposicion", 1, 36, 24));
    l.add(std::make_unique<AudioParameterChoice>(pid("midimode"), "Modo MIDI",
          StringArray { "Canal 1-4 = Looper 1-4", "Looper seleccionado (omni)", "Teclado -> loops marcados" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("keymode"), "Modo de teclado", StringArray { "Latch", "Gate (legato)" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("memory"), "Memoria por looper", StringArray { "30 s", "60 s", "120 s", "240 s" }, 1));
    l.add(std::make_unique<AudioParameterChoice>(pid("poly"), "Polifonia", StringArray { "Mono", "Acordes (hasta 4)" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("cachemem"), "Memoria de cache", StringArray { "128 MB", "256 MB", "512 MB", "1 GB" }, 2));
    l.add(std::make_unique<AudioParameterBool>(pid("saveaudio"), "Guardar audio en el proyecto", true));
    // nuevos v0.4
    l.add(std::make_unique<AudioParameterChoice>(pid("tmode"), "Modo de transposicion", StringArray { "Pitch (duracion fija)", "Cinta (varispeed)" }, 0));
    l.add(std::make_unique<AudioParameterBool>(pid("formant"), "Preservar formantes", false));
    l.add(std::make_unique<AudioParameterFloat>(pid("glide"), "Glide", NormalisableRange<float>(0.0f, 2000.0f, 1.0f, 0.4f), 0.0f,
          AudioParameterFloatAttributes().withLabel("ms")));
    l.add(std::make_unique<AudioParameterInt>(pid("bendrange"), "Rango de pitch bend", 0, 12, 2));
    l.add(std::make_unique<AudioParameterChoice>(pid("harm"), "Armonizador",
          StringArray { "Off", "Terceras", "Quintas", "Triada", "Septima" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("hkey"), "Tonalidad",
          StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("hscale"), "Escala",
          StringArray { "Mayor", "Menor natural", "Menor armonica", "Dorica", "Mixolidia", "Pentatonica mayor", "Pentatonica menor" }, 0));
    l.add(std::make_unique<AudioParameterFloat>(pid("fadetime"), "Tiempo de fundido", NormalisableRange<float>(0.01f, 8.0f, 0.01f, 0.4f), 1.0f,
          AudioParameterFloatAttributes().withLabel("s")));
    l.add(std::make_unique<AudioParameterFloat>(pid("rthresh"), "Umbral de grabacion", NormalisableRange<float>(-70.0f, -6.0f, 0.5f), -70.0f,
          AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return v <= -69.9f ? String("Off") : String(v, 1) + " dB"; })));
    l.add(std::make_unique<AudioParameterChoice>(pid("countin"), "Cuenta previa", StringArray { "Off", "1 compas", "2 compases" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("nparts"), "Partes por looper", StringArray { "1", "2", "3", "4" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("seqadv"), "Secuencia avanza cada", StringArray { "Loop", "Ciclo" }, 0));
    l.add(std::make_unique<AudioParameterBool>(pid("defmap"), "Mapa MIDI por defecto", true));
    // nuevos v0.5
    l.add(std::make_unique<AudioParameterBool>(pid("tfollow"), "Seguir tempo del host", false));
    l.add(std::make_unique<AudioParameterChoice>(pid("fixmode"), "Fijar tempo", StringArray { "Automatico", "Al editar" }, 0));
    l.add(std::make_unique<AudioParameterBool>(pid("htransport"), "Seguir transporte del host", false));
    l.add(std::make_unique<AudioParameterBool>(pid("metro"), "Metronomo", false));
    l.add(std::make_unique<AudioParameterFloat>(pid("metrolevel"), "Nivel del metronomo", NormalisableRange<float>(-40.0f, 0.0f, 0.5f), -12.0f,
          AudioParameterFloatAttributes().withLabel("dB")));
    l.add(std::make_unique<AudioParameterBool>(pid("fitimport"), "Ajustar al compas al importar", true));
    l.add(std::make_unique<AudioParameterBool>(pid("group"), "Comandos a los marcados", false));
    // nuevos v0.6
    l.add(std::make_unique<AudioParameterChoice>(pid("multimode"), "Boton unico", StringArray { "REC > PLAY > OVR", "REC > OVR > PLAY" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("reclen"), "Longitud de grabacion",
          StringArray { "Libre", "1 compas", "2 compases", "4 compases", "8 compases", "16 compases" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("afterrec"), "Al terminar de grabar", StringArray { "Reproducir", "Overdub" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("kbdfunc"), "Funcion del teclado", StringArray { "Transponer", "Slices", "Cue (slices momentaneos)" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("nslices"), "Numero de slices", StringArray { "4", "8", "16", "32" }, 2));
    l.add(std::make_unique<AudioParameterChoice>(pid("midifb"), "Salida MIDI de estado", StringArray { "Off", "Notas (estilo APC)", "CC" }, 0));
    l.add(std::make_unique<AudioParameterInt>(pid("fbbase"), "Nota/CC base de la salida", 0, 124, 53));
    l.add(std::make_unique<AudioParameterBool>(pid("mixloops"), "Loops en la mezcla principal", true));
    l.add(std::make_unique<AudioParameterChoice>(pid("deltime"), "Tiempo del delay",
          StringArray { "1/32", "1/16 tresillo", "1/16", "1/8 tresillo", "1/8", "1/8 puntillo", "1/4 tresillo", "1/4", "1/4 puntillo",
                        "1/2", "1 compas", "Libre (ms)" }, 5));
    l.add(std::make_unique<AudioParameterFloat>(pid("delfb"), "Realimentacion del delay", NormalisableRange<float>(0.0f, 0.95f), 0.45f, pct));
    l.add(std::make_unique<AudioParameterFloat>(pid("revsize"), "Tamano de la reverb", NormalisableRange<float>(0.0f, 1.0f), 0.7f, pct));
    l.add(std::make_unique<AudioParameterFloat>(pid("xfade"), "Crossfader de escenas", NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
    // nuevos v0.7
    l.add(std::make_unique<AudioParameterChoice>(pid("patquant"), "Longitud de los gestos", StringArray { "Libre", "Ajustar a compases" }, 1));
    l.add(std::make_unique<AudioParameterBool>(pid("clockout"), "Salida de reloj MIDI", false));
    l.add(std::make_unique<AudioParameterChoice>(pid("clockmaster"), "Maestro del reloj", StringArray { "Tempo del host", "Loop 1", "Loop 2", "Loop 3", "Loop 4" }, 1));
    l.add(std::make_unique<AudioParameterInt>(pid("clockbeats"), "Tiempos por loop del reloj", 0, 64, 0,
          AudioParameterIntAttributes().withStringFromValueFunction([](int v, int) { return v == 0 ? String("Auto") : String(v); })));
    // v0.8: Rubber Band
    l.add(std::make_unique<AudioParameterChoice>(pid("rbengine"), "Motor de pitch", StringArray { "R3 (Finer, alta calidad)", "R2 (Faster, ligero)" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("rbpitch"), "Metodo de pitch", StringArray { "Alta consistencia", "Alta calidad", "Alta velocidad" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("rbtrans"), "Transitorios (R2)", StringArray { "Nitidos", "Mixtos", "Suaves" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("rbdetect"), "Detector (R2)", StringArray { "Compuesto", "Percusivo", "Suave" }, 0));
    l.add(std::make_unique<AudioParameterChoice>(pid("rbphase"), "Fase (R2)", StringArray { "Laminar", "Independiente" }, 0));
    l.add(std::make_unique<AudioParameterBool>(pid("rbsmooth"), "Suavizado (R2)", false));
    l.add(std::make_unique<AudioParameterChoice>(pid("rbchan"), "Canales", StringArray { "Juntos (estereo coherente)", "Separados" }, 0));
    l.add(std::make_unique<AudioParameterFloat>(pid("rbformant"), "Desplazar formantes", NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f,
          AudioParameterFloatAttributes().withLabel("st")));
    // v0.8: delay y reverb del mezclador
    l.add(std::make_unique<AudioParameterFloat>(pid("delms"), "Delay libre", NormalisableRange<float>(10.0f, 2000.0f, 1.0f, 0.45f), 375.0f,
          AudioParameterFloatAttributes().withLabel("ms")));
    l.add(std::make_unique<AudioParameterChoice>(pid("delmode"), "Modo del delay", StringArray { "Ping-pong", "Estereo", "Mono" }, 0));
    l.add(std::make_unique<AudioParameterFloat>(pid("deltone"), "Tono del delay", NormalisableRange<float>(0.0f, 1.0f), 0.65f, pct));
    l.add(std::make_unique<AudioParameterFloat>(pid("dellow"), "Corte de graves del delay", NormalisableRange<float>(20.0f, 1000.0f, 1.0f, 0.4f), 80.0f,
          AudioParameterFloatAttributes().withLabel("Hz")));
    l.add(std::make_unique<AudioParameterFloat>(pid("delmod"), "Modulacion del delay", NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
    l.add(std::make_unique<AudioParameterFloat>(pid("dellevel"), "Retorno del delay", NormalisableRange<float>(-40.0f, 6.0f, 0.1f), 0.0f,
          AudioParameterFloatAttributes().withLabel("dB")));
    l.add(std::make_unique<AudioParameterFloat>(pid("del2rev"), "Delay a la reverb", NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
    l.add(std::make_unique<AudioParameterFloat>(pid("revdamp"), "Amortiguacion de la reverb", NormalisableRange<float>(0.0f, 1.0f), 0.4f, pct));
    l.add(std::make_unique<AudioParameterFloat>(pid("revwidth"), "Anchura de la reverb", NormalisableRange<float>(0.0f, 1.0f), 1.0f, pct));
    l.add(std::make_unique<AudioParameterFloat>(pid("revpre"), "Predelay de la reverb", NormalisableRange<float>(0.0f, 250.0f, 1.0f), 0.0f,
          AudioParameterFloatAttributes().withLabel("ms")));
    l.add(std::make_unique<AudioParameterFloat>(pid("revlow"), "Corte de graves de la reverb", NormalisableRange<float>(20.0f, 1000.0f, 1.0f, 0.4f), 120.0f,
          AudioParameterFloatAttributes().withLabel("Hz")));
    l.add(std::make_unique<AudioParameterFloat>(pid("revhigh"), "Corte de agudos de la reverb", NormalisableRange<float>(1000.0f, 20000.0f, 1.0f, 0.4f), 12000.0f,
          AudioParameterFloatAttributes().withLabel("Hz")));
    l.add(std::make_unique<AudioParameterFloat>(pid("revlevel"), "Retorno de la reverb", NormalisableRange<float>(-40.0f, 6.0f, 0.1f), 0.0f,
          AudioParameterFloatAttributes().withLabel("dB")));
    l.add(std::make_unique<AudioParameterBool>(pid("revfreeze"), "Congelar la reverb", false));

    for (int i = 1; i <= kNumLoops; ++i) {
        auto s = String(i);
        l.add(std::make_unique<AudioParameterFloat>(pid("level" + s), "Nivel " + s, NormalisableRange<float>(-60.0f, 6.0f, 0.1f), 0.0f,
              AudioParameterFloatAttributes().withLabel("dB")));
        l.add(std::make_unique<AudioParameterFloat>(pid("pan" + s), "Pan " + s, NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
        l.add(std::make_unique<AudioParameterFloat>(pid("fb" + s), "Feedback " + s, NormalisableRange<float>(0.0f, 1.0f, 0.001f), 1.0f));
        l.add(std::make_unique<AudioParameterBool>(pid("lsync" + s), "Sync " + s, true));
        l.add(std::make_unique<AudioParameterInt>(pid("transp" + s), "Transposicion " + s, -36, 36, 0));
        l.add(std::make_unique<AudioParameterBool>(pid("kbd" + s), "Teclado " + s, true));
        l.add(std::make_unique<AudioParameterChoice>(pid("win" + s), "Ventana " + s, StringArray { "Off", "1/2", "1/4", "1/8", "1/16" }, 0));
        l.add(std::make_unique<AudioParameterFloat>(pid("winstart" + s), "Inicio ventana " + s, NormalisableRange<float>(0.0f, 0.999f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterBool>(pid("stut" + s), "Stutter " + s, false));
        l.add(std::make_unique<AudioParameterChoice>(pid("stutdiv" + s), "Stutter division " + s, StringArray { "1/2", "1/4", "1/8", "1/16", "1/32" }, 2));
        l.add(std::make_unique<AudioParameterBool>(pid("scr" + s), "Scramble " + s, false));
        l.add(std::make_unique<AudioParameterChoice>(pid("scrdiv" + s), "Scramble division " + s, StringArray { "1/2", "1/4", "1/8", "1/16", "1/32" }, 2));
        l.add(std::make_unique<AudioParameterBool>(pid("tape" + s), "Tape stop " + s, false));
        l.add(std::make_unique<AudioParameterFloat>(pid("tapetime" + s), "Tiempo tape stop " + s, NormalisableRange<float>(0.05f, 4.0f, 0.01f, 0.5f), 0.8f,
              AudioParameterFloatAttributes().withLabel("s")));
        l.add(std::make_unique<AudioParameterFloat>(pid("filt" + s), "Filtro " + s, NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("wear" + s), "Desgaste " + s, NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterBool>(pid("wearprog" + s), "Desgaste progresivo " + s, false));
        l.add(std::make_unique<AudioParameterChoice>(pid("startmode" + s), "Arranque " + s, StringArray { "Inmediato", "Fundido" }, 0));
        l.add(std::make_unique<AudioParameterChoice>(pid("stopmode" + s), "Parada " + s, StringArray { "Inmediata", "Fundido", "Al final del loop" }, 0));
        l.add(std::make_unique<AudioParameterInt>(pid("fine" + s), "Afinacion fina " + s, -50, 50, 0,
              AudioParameterIntAttributes().withLabel("cents")));
        l.add(std::make_unique<AudioParameterFloat>(pid("slip" + s), "Slip " + s, NormalisableRange<float>(-32.0f, 32.0f, 0.01f), 0.0f,
              AudioParameterFloatAttributes().withLabel("corcheas")));
        l.add(std::make_unique<AudioParameterChoice>(pid("speed" + s), "Tiempo " + s, StringArray { "Medio tiempo", "Normal", "Doble tiempo" }, 1));
        l.add(std::make_unique<AudioParameterBool>(pid("fbplay" + s), "Desvanecer al reproducir " + s, false));
        l.add(std::make_unique<AudioParameterBool>(pid("restart" + s), "Arrancar desde el principio " + s, false));
        l.add(std::make_unique<AudioParameterChoice>(pid("input" + s), "Entrada " + s,
              StringArray { "Entrada 1", "Entrada 2", "Entrada 3", "Entrada 4", "Loop 1", "Loop 2", "Loop 3", "Loop 4" }, 0));
        l.add(std::make_unique<AudioParameterChoice>(pid("pgroup" + s), "Grupo exclusivo " + s, StringArray { "Ninguno", "Grupo 1", "Grupo 2" }, 0));
        l.add(std::make_unique<AudioParameterInt>(pid("fan" + s), "Accion tras vueltas " + s, 0, 64, 0));
        l.add(std::make_unique<AudioParameterChoice>(pid("faact" + s), "Accion encadenada " + s,
              StringArray { "Parar", "Parte siguiente", "Parte A", "Parte B", "Parte C", "Parte D", "Siguiente looper (y parar)", "Arrancar siguiente looper" }, 0));
        l.add(std::make_unique<AudioParameterChoice>(pid("slicer" + s), "Slicer " + s, StringArray { "Off", "1/4", "1/8", "1/16", "Swing", "3-3-2" }, 0));
        l.add(std::make_unique<AudioParameterFloat>(pid("slicedepth" + s), "Profundidad slicer " + s, NormalisableRange<float>(0.0f, 1.0f), 1.0f, pct));
        l.add(std::make_unique<AudioParameterChoice>(pid("trem" + s), "Tremolo " + s, StringArray { "Off", "1/2 ciclo", "1/4 ciclo", "1/8 ciclo", "1 ciclo" }, 0));
        l.add(std::make_unique<AudioParameterFloat>(pid("tremdepth" + s), "Profundidad tremolo " + s, NormalisableRange<float>(0.0f, 1.0f), 0.6f, pct));
        l.add(std::make_unique<AudioParameterBool>(pid("trempan" + s), "Autopan " + s, false));
        auto isoAttr = AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return v <= -39.9f ? String("-inf") : String(v, 1) + " dB"; });
        l.add(std::make_unique<AudioParameterFloat>(pid("isolo" + s), "Graves " + s, NormalisableRange<float>(-40.0f, 6.0f, 0.1f), 0.0f, isoAttr));
        l.add(std::make_unique<AudioParameterFloat>(pid("isomid" + s), "Medios " + s, NormalisableRange<float>(-40.0f, 6.0f, 0.1f), 0.0f, isoAttr));
        l.add(std::make_unique<AudioParameterFloat>(pid("isohi" + s), "Agudos " + s, NormalisableRange<float>(-40.0f, 6.0f, 0.1f), 0.0f, isoAttr));
        l.add(std::make_unique<AudioParameterFloat>(pid("lofi" + s), "Lo-fi " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("delsend" + s), "Envio delay " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("revsend" + s), "Envio reverb " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterBool>(pid("freeze" + s), "Congelar " + s, false));
        l.add(std::make_unique<AudioParameterBool>(pid("stepon" + s), "Secuenciador de pasos " + s, false));
        // v0.7
        l.add(std::make_unique<AudioParameterFloat>(pid("wpos" + s), "Ventana libre: inicio " + s, NormalisableRange<float>(0.0f, 0.999f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("wlen" + s), "Ventana libre: longitud " + s, NormalisableRange<float>(0.01f, 1.0f, 0.0f, 0.6f), 1.0f,
              AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return v >= 0.999f ? String("Off") : String(juce::roundToInt(v * 100.0f)) + " %"; })
                                             .withValueFromStringFunction([](const String& t) { return t.getFloatValue() / 100.0f; })));
        l.add(std::make_unique<AudioParameterFloat>(pid("phase" + s), "Fase estereo " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("skew" + s), "Skew estereo " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterInt>(pid("ovrlaps" + s), "Overdub de N vueltas " + s, 0, 16, 0,
              AudioParameterIntAttributes().withStringFromValueFunction([](int v, int) { return v == 0 ? String("Off") : String(v); })));
        l.add(std::make_unique<AudioParameterChoice>(pid("resetbars" + s), "Reiniciar cada " + s,
              StringArray { "Off", "1 compas", "2 compases", "4 compases", "8 compases", "16 compases" }, 0));
        l.add(std::make_unique<AudioParameterFloat>(pid("autoprob" + s), "Efectos auto: probabilidad " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterChoice>(pid("autogrid" + s), "Efectos auto: rejilla " + s, StringArray { "1/16", "1/8", "1/4" }, 0));
        for (int k = 0; k < kNumStepFx; ++k)
            l.add(std::make_unique<AudioParameterBool>(pid("afx" + String(k + 1) + "_" + s), String("Auto ") + stepFxName(k + 1) + " " + s, k != 0 && k < 10));
        static const char* hk[] = { "A", "B", "C" };
        for (int h = 0; h < 3; ++h) {
            const String H = "h" + String(h + 1);
            l.add(std::make_unique<AudioParameterFloat>(pid(H + "lvl" + s), String("Cabezal ") + hk[h] + " nivel " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
            StringArray rates; for (int r = 0; r < kNumHeadRates; ++r) rates.add(headRateName(r));
            l.add(std::make_unique<AudioParameterChoice>(pid(H + "rate" + s), String("Cabezal ") + hk[h] + " velocidad " + s,
                  rates, h == 0 ? 0 : (h == 1 ? 1 : 20)));
            l.add(std::make_unique<AudioParameterFloat>(pid(H + "off" + s), String("Cabezal ") + hk[h] + " desfase " + s, NormalisableRange<float>(0.0f, 1.0f), 0.25f * (h + 1), pct));
            l.add(std::make_unique<AudioParameterFloat>(pid(H + "pan" + s), String("Cabezal ") + hk[h] + " pan " + s, NormalisableRange<float>(-1.0f, 1.0f, 0.01f), h == 0 ? -0.6f : (h == 1 ? 0.6f : 0.0f)));
        }
        l.add(std::make_unique<AudioParameterBool>(pid("cuerec" + s), "REC CUE " + s, false));
        // v0.8
        l.add(std::make_unique<AudioParameterFloat>(pid("hdry" + s), "Loop original " + s, NormalisableRange<float>(0.0f, 1.0f), 1.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("drive" + s), "Drive " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("filtres" + s), "Resonancia del filtro " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("chorus" + s), "Chorus " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("flanger" + s), "Flanger " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("ring" + s), "Ring mod " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("ringfreq" + s), "Frecuencia ring mod " + s, NormalisableRange<float>(20.0f, 2000.0f, 0.1f, 0.3f), 220.0f,
              AudioParameterFloatAttributes().withLabel("Hz")));
        l.add(std::make_unique<AudioParameterFloat>(pid("comp" + s), "Compresor " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("width" + s), "Ancho estereo " + s, NormalisableRange<float>(0.0f, 2.0f), 1.0f, pct));
        l.add(std::make_unique<AudioParameterBool>(pid("tapeon" + s), "Cinta " + s, false));
        l.add(std::make_unique<AudioParameterFloat>(pid("wow" + s), "Wow " + s, NormalisableRange<float>(0.0f, 1.0f), 0.3f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("wowrate" + s), "Velocidad del wow " + s, NormalisableRange<float>(0.1f, 4.0f, 0.01f, 0.5f), 0.6f,
              AudioParameterFloatAttributes().withLabel("Hz")));
        l.add(std::make_unique<AudioParameterFloat>(pid("flutter" + s), "Flutter " + s, NormalisableRange<float>(0.0f, 1.0f), 0.25f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("flutrate" + s), "Velocidad del flutter " + s, NormalisableRange<float>(2.0f, 20.0f, 0.1f, 0.6f), 8.0f,
              AudioParameterFloatAttributes().withLabel("Hz")));
        l.add(std::make_unique<AudioParameterFloat>(pid("tsat" + s), "Saturacion de cinta " + s, NormalisableRange<float>(0.0f, 1.0f), 0.35f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("thiss" + s), "Siseo " + s, NormalisableRange<float>(0.0f, 1.0f), 0.15f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("tage" + s), "Edad de la cinta " + s, NormalisableRange<float>(0.0f, 1.0f), 0.2f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("tdrop" + s), "Huecos " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("tdisint" + s), "Desintegracion " + s, NormalisableRange<float>(0.0f, 1.0f), 0.0f, pct));
        l.add(std::make_unique<AudioParameterFloat>(pid("tdisvel" + s), "Velocidad de desintegracion " + s, NormalisableRange<float>(0.0f, 1.0f), 0.5f, pct));
    }
    return l;
}

LareiraProcessor::LareiraProcessor()
    : AudioProcessor(BusesProperties()
          .withInput("Entrada", juce::AudioChannelSet::stereo(), true)
          .withInput("Entrada 2", juce::AudioChannelSet::stereo(), true)
          .withInput("Entrada 3", juce::AudioChannelSet::stereo(), true)
          .withInput("Entrada 4", juce::AudioChannelSet::stereo(), true)
          .withOutput("Mezcla", juce::AudioChannelSet::stereo(), true)
          .withOutput("Loop 1", juce::AudioChannelSet::stereo(), true)
          .withOutput("Loop 2", juce::AudioChannelSet::stereo(), true)
          .withOutput("Loop 3", juce::AudioChannelSet::stereo(), true)
          .withOutput("Loop 4", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "LAREIRA", createLayout())
{
    auto P = [this](const char* id) { return apvts.getRawParameterValue(id); };
    g.sync = P("sync"); g.quant = P("quant"); g.eighths = P("eighths"); g.monitor = P("monitor");
    g.quality = P("quality"); g.root = P("root"); g.ctrlbase = P("ctrlbase"); g.keylow = P("keylow");
    g.range = P("range"); g.midimode = P("midimode"); g.keymode = P("keymode"); g.memory = P("memory");
    g.poly = P("poly"); g.cachemem = P("cachemem"); g.saveaudio = P("saveaudio"); g.tmode = P("tmode");
    g.formant = P("formant"); g.glide = P("glide"); g.bendrange = P("bendrange"); g.harm = P("harm");
    g.hkey = P("hkey"); g.hscale = P("hscale"); g.fadetime = P("fadetime"); g.rthresh = P("rthresh");
    g.countin = P("countin"); g.nparts = P("nparts"); g.seqadv = P("seqadv"); g.defmap = P("defmap");
    g.tfollow = P("tfollow"); g.fixmode = P("fixmode"); g.htransport = P("htransport"); g.metro = P("metro");
    g.metrolevel = P("metrolevel"); g.fitimport = P("fitimport"); g.group = P("group");
    g.multimode = P("multimode"); g.reclen = P("reclen"); g.afterrec = P("afterrec"); g.kbdfunc = P("kbdfunc");
    g.nslices = P("nslices"); g.midifb = P("midifb"); g.fbbase = P("fbbase"); g.mixloops = P("mixloops");
    g.deltime = P("deltime"); g.delfb = P("delfb"); g.revsize = P("revsize"); g.xfade = P("xfade"); g.patquant = P("patquant");
    g.clockout = P("clockout"); g.clockmaster = P("clockmaster"); g.clockbeats = P("clockbeats");
    g.rbengine = P("rbengine"); g.rbpitch = P("rbpitch"); g.rbtrans = P("rbtrans"); g.rbdetect = P("rbdetect");
    g.rbphase = P("rbphase"); g.rbsmooth = P("rbsmooth"); g.rbchan = P("rbchan"); g.rbformant = P("rbformant");
    g.delms = P("delms"); g.delmode = P("delmode"); g.deltone = P("deltone"); g.dellow = P("dellow"); g.delmod = P("delmod");
    g.dellevel = P("dellevel"); g.del2rev = P("del2rev"); g.revdamp = P("revdamp"); g.revwidth = P("revwidth");
    g.revpre = P("revpre"); g.revlow = P("revlow"); g.revhigh = P("revhigh"); g.revlevel = P("revlevel"); g.revfreeze = P("revfreeze");
    for (int i = 0; i < kNumLoops; ++i) {
        auto s = juce::String(i + 1);
        auto Q = [this, &s](const char* id) { return apvts.getRawParameterValue(juce::String(id) + s); };
        auto& L = lp[(size_t) i];
        L.level = Q("level"); L.pan = Q("pan"); L.fb = Q("fb"); L.lsync = Q("lsync"); L.transp = Q("transp");
        L.kbd = Q("kbd"); L.win = Q("win"); L.winstart = Q("winstart"); L.stut = Q("stut"); L.stutdiv = Q("stutdiv");
        L.scr = Q("scr"); L.scrdiv = Q("scrdiv"); L.tape = Q("tape"); L.tapetime = Q("tapetime"); L.filt = Q("filt");
        L.wear = Q("wear"); L.wearprog = Q("wearprog"); L.startmode = Q("startmode"); L.stopmode = Q("stopmode");
        L.fine = Q("fine"); L.slip = Q("slip"); L.speed = Q("speed");
        L.fbplay = Q("fbplay"); L.restart = Q("restart"); L.input = Q("input"); L.pgroup = Q("pgroup");
        L.fan = Q("fan"); L.faact = Q("faact"); L.slicer = Q("slicer"); L.slicedepth = Q("slicedepth");
        L.trem = Q("trem"); L.tremdepth = Q("tremdepth"); L.trempan = Q("trempan"); L.isolo = Q("isolo");
        L.isomid = Q("isomid"); L.isohi = Q("isohi"); L.lofi = Q("lofi"); L.delsend = Q("delsend");
        L.revsend = Q("revsend"); L.freeze = Q("freeze"); L.stepon = Q("stepon");
        L.wpos = Q("wpos"); L.wlen = Q("wlen"); L.phase = Q("phase"); L.skew = Q("skew"); L.ovrlaps = Q("ovrlaps");
        L.resetbars = Q("resetbars"); L.autoprob = Q("autoprob"); L.autogrid = Q("autogrid"); L.cuerec = Q("cuerec");
        for (int k = 0; k < kNumStepFx; ++k) L.afx[k] = apvts.getRawParameterValue("afx" + juce::String(k + 1) + "_" + s);
        L.hdry = Q("hdry"); L.drive = Q("drive"); L.filtres = Q("filtres"); L.chorus = Q("chorus"); L.flanger = Q("flanger");
        L.ring = Q("ring"); L.ringfreq = Q("ringfreq"); L.comp = Q("comp"); L.width = Q("width");
        L.tapeon = Q("tapeon"); L.wow = Q("wow"); L.wowrate = Q("wowrate"); L.flutter = Q("flutter"); L.flutrate = Q("flutrate");
        L.tsat = Q("tsat"); L.thiss = Q("thiss"); L.tage = Q("tage"); L.tdrop = Q("tdrop"); L.tdisint = Q("tdisint"); L.tdisvel = Q("tdisvel");
        for (int h = 0; h < 3; ++h) {
            const juce::String H = "h" + juce::String(h + 1);
            L.hlvl[h] = apvts.getRawParameterValue(H + "lvl" + s); L.hrate[h] = apvts.getRawParameterValue(H + "rate" + s);
            L.hoff[h] = apvts.getRawParameterValue(H + "off" + s); L.hpan[h] = apvts.getRawParameterValue(H + "pan" + s);
        }
    }
    // p-locks vacios
    for (int i = 0; i < kNumLoops; ++i)
        for (int k = 0; k < 16; ++k) { stepSlice[(size_t) i][(size_t) k] = -1; stepPan[(size_t) i][(size_t) k] = -999; stepLvl[(size_t) i][(size_t) k] = -1; }
    for (auto& r : recallFull) r = false;
    for (auto& m : memFull) m = false;
    {
        auto ps = getParameters();
        memSkip.assign((size_t) ps.size(), 0);
        for (auto& m : mems) m.vals.assign((size_t) ps.size(), 0.0f);
        for (int k = 0; k < ps.size(); ++k)
            if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(ps[k]))
            {
                for (auto* id : { "memory", "nparts", "cachemem", "quality", "saveaudio", "defmap", "midifb", "fbbase", "ctrlbase", "midimode", "keylow",
                                  "rbengine", "rbpitch", "rbtrans", "rbdetect", "rbphase", "rbsmooth", "rbchan", "clockout", "clockmaster" })
                    if (w->paramID == id) memSkip[(size_t) k] = 1;
                // parametros de cada looper (para el reset por looper)
                const auto id = w->paramID;
                const auto last = id.getLastCharacter();
                if (last >= '1' && last <= '4' && !id.startsWith("kbd")) perLoopParams[(size_t) (last - '1')].push_back(k);
            }
    }
    // parametros que graban los gestos: los de cada looper y algunos globales
    {
        auto ps = getParameters();
        recordable.assign((size_t) ps.size(), 0);
        for (int k = 0; k < ps.size(); ++k) {
            auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(ps[k]);
            if (w == nullptr) continue;
            const auto id = w->paramID;
            const bool perLoop = id.getLastCharacter() >= '1' && id.getLastCharacter() <= '4'
                                 && !id.startsWith("kbd") && !id.startsWith("input") && !id.startsWith("cuerec");
            if (perLoop || id == "xfade" || id == "delfb" || id == "revsize" || id == "monitor" || id == "deltime"
                || id == "dellevel" || id == "revlevel" || id == "deltone" || id == "delmod" || id == "revfreeze" || id == "del2rev"
                || id == "revdamp" || id == "delms") recordable[(size_t) k] = 1;
            ps[k]->addListener(this);
        }
    }
    // parametros que forman las escenas A/B del crossfader
    for (int i = 1; i <= kNumLoops; ++i)
        for (auto* b : { "level", "pan", "fb", "filt", "wear", "lofi", "isolo", "isomid", "isohi", "tremdepth", "slicedepth",
                         "delsend", "revsend", "fine", "hdry", "drive", "chorus", "flanger", "ring", "comp", "width",
                         "wow", "flutter", "tsat", "tage", "h1lvl", "h2lvl", "h3lvl" })
            if (auto* prm = apvts.getParameter(juce::String(b) + juce::String(i))) sceneParams.push_back(prm);
    for (auto* b : { "delfb", "revsize", "dellevel", "revlevel", "deltone", "delmod", "revdamp" }) if (auto* prm = apvts.getParameter(b)) sceneParams.push_back(prm);
    sceneA.assign(sceneParams.size(), 0.0f); sceneB.assign(sceneParams.size(), 0.0f);
    for (int i = 0; i < kNumLoops; ++i) { recLeft[(size_t) i] = -1; fbLast[(size_t) i] = -1; for (auto& st : steps[(size_t) i]) st = 0; }
    for (int i = 0; i < kNumLoops; ++i) {
        for (int p = 0; p < kMaxParts; ++p) slots[(size_t) i][(size_t) p] = &units[(size_t) i][(size_t) p];
        spare[(size_t) i] = &units[(size_t) i][(size_t) kMaxParts];
        rtJob[(size_t) i] = 0;
        libReq[(size_t) i] = -100;
        trimA[(size_t) i] = 0.0f; trimB[(size_t) i] = 0.0f;
    }
    jobThread = std::thread([this] { jobRun(); });
}

LareiraProcessor::~LareiraProcessor()
{
    for (auto* p : getParameters()) p->removeListener(this);
    jobQuit = true;
    jobCv.notify_all();
    if (jobThread.joinable()) jobThread.join();
    renderer.stop();
}

bool LareiraProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
    const auto in = layouts.getMainInputChannelSet();
    if (in != juce::AudioChannelSet::stereo() && in != juce::AudioChannelSet::mono() && !in.isDisabled()) return false;
    for (int b = 1; b < layouts.inputBuses.size(); ++b) {
        const auto& set = layouts.inputBuses.getReference(b);
        if (!set.isDisabled() && set != juce::AudioChannelSet::stereo() && set != juce::AudioChannelSet::mono()) return false;
    }
    for (int b = 1; b < layouts.outputBuses.size(); ++b) {
        const auto& set = layouts.outputBuses.getReference(b);
        if (!set.isDisabled() && set != juce::AudioChannelSet::stereo()) return false;
    }
    return true;
}

// =====================================================================
// preparacion
// =====================================================================

void LareiraProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    const int mem = juce::jlimit(0, 3, (int) g.memory->load());
    const int np = juce::jlimit(1, kMaxParts, (int) g.nparts->load() + 1);
    const int newMax = juce::jmax(2048, samplesPerBlock);
    const bool needLoops = !prepared || sampleRate != sr || newMax > maxBlock || lastMem != mem || lastParts != np;

    renderer.stop();
    if (needLoops) {
        std::lock_guard<std::mutex> lk(loadMutex);
        for (auto& b : banks) b.clearAll();
        maxBlock = juce::jmax(newMax, maxBlock);
        const float secsPerPart = juce::jmax(8.0f, kMemSecs[mem] / (float) np);
        partSecs = secsPerPart;
        for (int i = 0; i < kNumLoops; ++i) {
            for (int p = 0; p < kMaxParts; ++p) {
                if (p < np) part(i, p).init(sampleRate, maxBlock, secsPerPart, i);
                else part(i, p).release();
                nativeBpm[(size_t) i][(size_t) p] = 0.0;
            }
            spare[(size_t) i]->init(sampleRate, maxBlock, secsPerPart, i);
            swaps[(size_t) i].state = 0;
            vp[(size_t) i] = VPlay();
            activePart[(size_t) i] = 0;
            pendingPart[(size_t) i] = -1;
        }
        lastMem = mem; lastParts = np;
        numParts = np;
        for (auto& f : fx) f.prepare(sampleRate, maxBlock, sampleRate > 50000.0 ? 22 : 21);
    }
    sr = sampleRate;
    const auto rc = rbCfg();
    for (auto& v : voices) {
        v.prepare(sampleRate, maxBlock, rc);
        v.setHostBlock(samplesPerBlock);
    }
    lastRb = rc; rbPrepared = true;
    for (auto& b : banks) b.setConfig(rc);
    for (auto& tv : tapes) for (auto& t : tv) t.prepare(maxBlock);
    for (auto& s : stretch) { s.prepare(sampleRate, maxBlock, rc); s.setHostBlock(samplesPerBlock); }
    preL.assign((size_t) (0.3 * sampleRate) + 16, 0.0f); preR.assign(preL.size(), 0.0f); prePos = 0;
    for (int c = 0; c < 2; ++c) { dTone[c] = dLow[c] = rLow[c] = rHigh[c] = 0.0f; }
    dCur = -1.0;
    vbuf.setSize(2, maxBlock, false, true, false);
    inBufs.setSize(2 * kNumLoops, maxBlock, false, true, false);
    sendDel.setSize(2, maxBlock, false, true, false);
    sendRev.setSize(2, maxBlock, false, true, false);
    dlL.assign((size_t) (4.5 * sampleRate), 0.0f); dlR.assign((size_t) (4.5 * sampleRate), 0.0f); dlPos = 0;
    reverb.setSampleRate(sampleRate); reverb.reset();
    for (int i = 0; i < kNumLoops; ++i) { recLeft[(size_t) i] = -1; sliceLeft[(size_t) i] = 0; vinylHold[(size_t) i] = 0; }
    syncVirt.assign((size_t) maxBlock, 0.0f);
    feedPrev.setSize(2 * kNumLoops, maxBlock, false, true, false);
    feedIn.setSize(2, maxBlock, false, true, false);
    for (auto& c : cue) c = Cue();
    for (auto& r : resetIdx) r = LLONG_MIN;
    for (auto& t : thruGain) t = 0.0f;
    for (auto& v : vp) { v.virt = false; v.w = 0.0f; v.xfLeft = 0; }

    loopOut.setSize(2 * kNumLoops, maxBlock, false, true, false);
    inCopy.setSize(2, maxBlock, false, true, false);
    dryBuf.setSize(2, maxBlock, false, true, false);
    coreCopy.setSize(2, maxBlock, false, true, false);
    tmpA.setSize(2, maxBlock, false, true, false);
    chunkMidi.ensureSize(4096);
    syncHost.assign((size_t) maxBlock, 0.0f);
    syncOnes.assign((size_t) maxBlock, 1.0f);
    tempoCounter = 0.0;
    lastUnitIndex = LLONG_MIN;
    for (int i = 0; i < kNumLoops; ++i) {
        levelCur[(size_t) i] = juce::Decibels::decibelsToGain(lp[(size_t) i].level->load(), -60.0f);
        panCur[(size_t) i] = lp[(size_t) i].pan->load();
        normCur[(size_t) i] = 1.0f;
    }
    monitorCur = g.monitor->load();
    applyPending();
    {
        std::vector<CacheBank*> w;
        for (int i = 0; i < kNumLoops; ++i) { banks[(size_t) i].unit = &act(i); w.push_back(&banks[(size_t) i]); }
        renderer.start(std::move(w), sampleRate);
    }
    prepared = true;
}

void LareiraProcessor::releaseResources() {}

lareira::RbConfig LareiraProcessor::rbCfg() const
{
    lareira::RbConfig c;
    c.engine = (int) g.rbengine->load(); c.window = (int) g.quality->load();
    c.transients = (int) g.rbtrans->load(); c.detector = (int) g.rbdetect->load();
    c.phase = (int) g.rbphase->load(); c.smoothing = g.rbsmooth->load() > 0.5f ? 1 : 0;
    c.pitch = (int) g.rbpitch->load(); c.channels = (int) g.rbchan->load();
    c.formants = g.formant->load() > 0.5f; c.formantSemis = g.rbformant->load();
    return c;
}

void LareiraProcessor::applyQualityIfChanged()
{
    if (!prepared) return;
    auto rc = rbCfg();
    // los formantes cambian en vivo; el resto de opciones obliga a rehacer los stretchers
    auto a = rc, b = lastRb;
    a.formants = b.formants = false; a.formantSemis = b.formantSemis = 0.0f;
    for (auto& bk : banks) bk.setConfig(rc);
    if (a == b) { lastRb = rc; return; }
    suspendProcessing(true);
    for (auto& v : voices) v.prepare(sr, maxBlock, rc);
    for (auto& s : stretch) s.prepare(sr, maxBlock, rc);
    lastRb = rc;
    suspendProcessing(false);
}

// =====================================================================
// colas GUI -> audio
// =====================================================================

void LareiraProcessor::sendCommand(int loop, int cmd)
{
    int s1, n1, s2, n2;
    cmdFifo.prepareToWrite(1, s1, n1, s2, n2);
    if (n1 > 0) { cmdLoopBuf[(size_t) s1] = loop; cmdBuf[(size_t) s1] = cmd; }
    else if (n2 > 0) { cmdLoopBuf[(size_t) s2] = loop; cmdBuf[(size_t) s2] = cmd; }
    cmdFifo.finishedWrite(n1 + n2);
}

void LareiraProcessor::sendAction(int actionId, bool on)
{
    int s1, n1, s2, n2;
    actFifo.prepareToWrite(1, s1, n1, s2, n2);
    if (n1 > 0) { actBuf[(size_t) s1] = actionId; actOn[(size_t) s1] = on ? 1 : 0; }
    else if (n2 > 0) { actBuf[(size_t) s2] = actionId; actOn[(size_t) s2] = on ? 1 : 0; }
    actFifo.finishedWrite(n1 + n2);
}

void LareiraProcessor::setParamFromAudio(const char* id, float norm)
{
    if (auto* prm = apvts.getParameter(id)) prm->setValueNotifyingHost(norm);
}

void LareiraProcessor::setMarked(int loop, bool on)
{
    static const char* ids[] = { "kbd1", "kbd2", "kbd3", "kbd4" };
    setParamFromAudio(ids[loop], on ? 1.0f : 0.0f);
}

// =====================================================================
// transporte: PLAY/STOP con fundidos, partes
// =====================================================================

void LareiraProcessor::startStop(int i, bool start, bool immediate)
{
    auto& T = tr[(size_t) i];
    auto& L = act(i);
    const float fade = juce::jmax(0.005f, g.fadetime->load());
    if (start) {
        const bool wasStopped = T.stopped || L.state() == StMuted || L.state() == StOffMuted || L.state() == StPaused;
        T.stopped = false; T.stopAtEnd = false; T.muteWhenSilent = false;
        vp[(size_t) i].wraps = 0;
        if (wasStopped && !suppressRestart && lp[(size_t) i].restart->load() > 0.5f && L.hasLoop()) {
            // arrancar desde el principio (en vez de donde iba el loop)
            if (vp[(size_t) i].virt) vp[(size_t) i].q = vp[(size_t) i].slipApplied;
            else L.seek(vp[(size_t) i].slipApplied);
        }
        startedLoop(i);
        const int st = L.state();
        if (st == StMuted || st == StOffMuted) L.command(CmdMuteOff);
        else if (st == StPaused) L.command(CmdPause);
        const bool fadeIn = !immediate && (int) lp[(size_t) i].startmode->load() == 1;
        T.gain = 0.0f; T.target = 1.0f;
        T.step = 1.0f / (float) ((fadeIn ? fade : 0.005f) * sr);
    } else {
        const int mode = immediate ? 0 : (int) lp[(size_t) i].stopmode->load();
        if (mode == 2) { T.stopAtEnd = true; return; }
        T.stopped = true; T.stopAtEnd = false;
        T.target = 0.0f;
        T.step = 1.0f / (float) ((mode == 1 ? fade : 0.005f) * sr);
        T.muteWhenSilent = true;
    }
}

void LareiraProcessor::setLoopParam(int loop, const char* base, float plainValue)
{
    if (auto* prm = apvts.getParameter(juce::String(base) + juce::String(loop + 1)))
        prm->setValueNotifyingHost(prm->convertTo0to1(plainValue));
}

void LareiraProcessor::stopAtEnd(int j)
{
    auto& T = tr[(size_t) j];
    if (!act(j).hasLoop() || T.stopped) return;
    T.stopAtEnd = true;
}

void LareiraProcessor::startedLoop(int i)
{
    // grupos exclusivos: los demas del grupo se paran al final de su vuelta
    const int grp = (int) lp[(size_t) i].pgroup->load();
    if (grp <= 0) return;
    for (int j = 0; j < kNumLoops; ++j)
        if (j != i && (int) lp[(size_t) j].pgroup->load() == grp) stopAtEnd(j);
}

void LareiraProcessor::triggerSlice(int i, int idx)
{
    const auto V = act(i).view();
    if (!V.valid || V.length < 256) return;
    static const int kN[] = { 4, 8, 16, 32 };
    const int nS = kN[juce::jlimit(0, 3, (int) g.nslices->load())];
    const int k = ((idx % nS) + nS) % nS;
    const double len = (double) V.length;
    jumpTo(i, k * len / nS + vp[(size_t) i].slipApplied);
    suppressRestart = true;
    startStop(i, true, true);
    suppressRestart = false;
    const bool gate = (int) g.keymode->load() == 1;
    const double fac = vp[(size_t) i].virt ? juce::jmax(0.05f, status[(size_t) i].factor.load()) : 1.0;
    sliceLeft[(size_t) i] = gate ? (long long) 1 << 40 : (long long) (len / nS / fac);
}

void LareiraProcessor::startCue(int i, int idx, int note)
{
    const auto V = act(i).view();
    if (!V.valid || V.length < 256) return;
    static const int kN[] = { 4, 8, 16, 32 };
    const int nS = kN[juce::jlimit(0, 3, (int) g.nslices->load())];
    const int k = ((idx % nS) + nS) % nS;
    auto& c = cue[(size_t) i];
    c.srcPos = (long) ((double) k * (double) V.length / nS + vp[(size_t) i].slipApplied) % (long) V.length;
    c.t0 = sampleClock; c.note = note; c.active = true;
    if (lp[(size_t) i].cuerec->load() > 0.5f && lp[(size_t) i].stepon->load() < 0.5f) setLoopParam(i, "stepon", 1.0f);
}

void LareiraProcessor::runFollow(int i)
{
    const int a = (int) lp[(size_t) i].faact->load();
    const int np = numParts.load();
    switch (a) {
        case 0: startStop(i, false, true); break;
        case 1: if (np > 1) requestPart(i, (activePart[(size_t) i] + 1) % np); break;
        case 2: case 3: case 4: case 5: requestPart(i, a - 2); break;
        case 6: case 7: {
            for (int d = 1; d < kNumLoops; ++d) {
                const int j = (i + d) % kNumLoops;
                if (!act(j).hasLoop()) continue;
                jumpTo(j, vp[(size_t) j].slipApplied);
                suppressRestart = true;
                startStop(j, true, true);
                suppressRestart = false;
                break;
            }
            if (a == 6) startStop(i, false, true);
            break;
        }
        default: break;
    }
}

void LareiraProcessor::requestPart(int i, int p)
{
    if (p < 0 || p >= numParts.load() || p == activePart[(size_t) i]) { pendingPart[(size_t) i] = -1; return; }
    pendingPart[(size_t) i] = p;
}

// =====================================================================
// MIDI
// =====================================================================

static int ctrlToCmd(int c)
{
    switch (c) {
        case CnRecord: return CmdRecord;   case CnOverdub: return CmdOverdub;
        case CnMultiply: return CmdMultiply; case CnInsert: return CmdInsert;
        case CnReplace: return CmdReplace;  case CnReverse: return CmdReverse;
        case CnMute: return CmdMute;        case CnUndo: return CmdUndo;
        case CnRedo: return CmdRedo;        case CnOneShot: return CmdOneShot;
        case CnTrigger: return CmdTrigger;  case CnSubstitute: return CmdSubstitute;
        case CnUndoAll: return CmdUndoAll;  case CnPause: return CmdPause;
        default: return -1;
    }
}

static int actionToCmd(int a)
{
    switch (a) {
        case AcRec: return CmdRecord; case AcOvr: return CmdOverdub; case AcMult: return CmdMultiply;
        case AcIns: return CmdInsert; case AcRpl: return CmdReplace; case AcRev: return CmdReverse;
        case AcMute: return CmdMute; case AcUndo: return CmdUndo; case AcRedo: return CmdRedo;
        case AcOnce: return CmdOneShot; case AcTrig: return CmdTrigger; case AcSub: return CmdSubstitute;
        case AcClear: return CmdUndoAll; case AcPause: return CmdPause;
        default: return -1;
    }
}

static int ctrlToAction(int c)
{
    switch (c) {
        case CnRecord: return AcRec; case CnOverdub: return AcOvr; case CnMultiply: return AcMult;
        case CnInsert: return AcIns; case CnReplace: return AcRpl; case CnReverse: return AcRev;
        case CnMute: return AcMute; case CnUndo: return AcUndo; case CnRedo: return AcRedo;
        case CnOneShot: return AcOnce; case CnTrigger: return AcTrig; case CnSubstitute: return AcSub;
        case CnUndoAll: return AcClear; case CnPause: return AcPause; case CnTransposeReset: return AcTr0;
        case CnPlayStop: return AcPlayStop; case CnSeqRec: return AcSeqRec; case CnSeqOnOff: return AcSeqOnOff;
        case CnStutter: return AcStutter; case CnScramble: return AcScramble; case CnTapeStop: return AcTapeStop;
        case CnNextPart: return AcNextPart;
        case CnGate: return AcGate; case CnHalf: return AcHalf; case CnDouble: return AcDouble;
        case CnFixTempo: return AcFixTempo; case CnSlipBack: return AcSlipBack; case CnSlipFwd: return AcSlipFwd;
        case CnMulti: return AcMulti; case CnSusRec: return AcSusRec; case CnSusOvr: return AcSusOvr;
        case CnSusMute: return AcSusMute; case CnSusRev: return AcSusRev;
        default: return -1;
    }
}

bool LareiraProcessor::isEditAction(int a) const
{
    return a == AcRec || a == AcOvr || a == AcMult || a == AcIns || a == AcRpl || a == AcSub;
}

void LareiraProcessor::postMsg(int i, int code)
{
    status[(size_t) i].msg = code;
    status[(size_t) i].msgCount = status[(size_t) i].msgCount.load() + 1;
}

juce::String LareiraProcessor::describeMsg(int code)
{
    switch (code) {
        case 1: return "quita medio/doble tiempo para editar";
        case 2: return "fijando el tempo...";
        case 3: return "no cabe en la memoria del looper";
        case 4: return "edicion aplicada";
        case 5: return "no hay nada que deshacer";
        case 6: return "biblioteca vacia o sin carpeta";
        case 7: return "no se pudo leer el fichero";
        case 8: return "espera: hay otra edicion en curso";
        default: return {};
    }
}

double LareiraProcessor::tempoFactor(int i) const
{
    const double nb = nativeBpm[(size_t) i][(size_t) activePart[(size_t) i]];
    if (g.tfollow->load() < 0.5f || nb <= 0.0) return 1.0;
    return curBpm / nb;
}

double LareiraProcessor::speedMul(int i) const
{
    const int s = (int) lp[(size_t) i].speed->load();
    return s == 0 ? 0.5 : (s == 2 ? 2.0 : 1.0);
}

void LareiraProcessor::jumpTo(int i, double pos)
{
    auto& v = vp[(size_t) i];
    const auto V = act(i).view();
    if (!V.valid || V.length == 0) return;
    if (!v.virt && v.w <= 0.0f) {
        // el stretcher hace su propio fundido; aqui solo el nucleo
        v.xfPos = V.pos;
        v.xfDir = V.rate < 0.0f ? -1 : 1;
        v.xfLeft = (long) (0.010 * sr);
        xfUnit[(size_t) i] = &act(i);
    }
    tr[(size_t) i].lastPos = -1;        // un salto no cuenta como vuelta
    if (v.virt) {
        double q = std::fmod(pos, (double) V.length);
        v.q = q < 0 ? q + V.length : q;
    } else act(i).seek(pos);
}

double LareiraProcessor::hostAlignedPos(int i, double ppq) const
{
    const auto V = act(i).view();
    if (!V.valid || V.length == 0) return 0.0;
    const double nb = nativeBpm[(size_t) i][(size_t) activePart[(size_t) i]];
    const double bpmRef = (g.tfollow->load() > 0.5f && nb > 0.0) ? nb : curBpm;
    const double beats = (double) V.length / sr * bpmRef / 60.0 / speedMul(i);
    if (beats <= 0.0) return 0.0;
    double f = std::fmod(ppq, beats) / beats;
    if (f < 0) f += 1.0;
    return f * (double) V.length + vp[(size_t) i].slipApplied;
}

void LareiraProcessor::doActionRouted(int i, int a, bool on)
{
    // los gestos graban las acciones (no las que se disparan desde dentro de otra)
    if (!applyingPattern && captureDepth == 0 && patAny.load()) capture(on ? 1 : 2, i * 64 + a, 0.0f);
    ++captureDepth;
    doActionRoutedImpl(i, a, on);
    --captureDepth;
}

void LareiraProcessor::doActionRoutedImpl(int i, int a, bool on)
{
    const bool groupable = !(a == AcSelect || a == AcMark || a == AcSeqRec || a == AcSeqOnOff
                             || (a >= AcPartA && a <= AcPartD) || a == AcNextPart || a == AcLibNext || a == AcLibPrev);
    if (!inGroup && groupable && g.group->load() > 0.5f && lp[(size_t) i].kbd->load() > 0.5f) {
        inGroup = true;
        for (int j = 0; j < kNumLoops; ++j) if (lp[(size_t) j].kbd->load() > 0.5f) doAction(j, a, on);
        inGroup = false;
        return;
    }
    doAction(i, a, on);
}

void LareiraProcessor::doAction(int i, int a, bool on)
{
    auto& L = lp[(size_t) i];
    static const char* speedIds[] = { "speed1", "speed2", "speed3", "speed4" };
    static const char* slipIds[] = { "slip1", "slip2", "slip3", "slip4" };
    if (a == AcSusRec || a == AcSusOvr || a == AcSusRpl) {
        const int st = act(i).state();
        if (on) {
            if (a == AcSusRec) doAction(i, AcRec, true);
            else if (a == AcSusOvr) { if (st != StOverdubbing) doAction(i, AcOvr, true); }
            else if (st != StReplacing) doAction(i, AcRpl, true);
        } else {
            if (a == AcSusRec) { if (countInLeft[(size_t) i] > 0) countInLeft[(size_t) i] = 0; else if (st == StRecording || st == StWaitStart) act(i).command(CmdRecord); }
            else if (a == AcSusOvr) { if (st == StOverdubbing) act(i).command(CmdOverdub); else if (vp[(size_t) i].pendingCmd == CmdOverdub) vp[(size_t) i].pendingCmd = -1; }
            else if (st == StReplacing) act(i).command(CmdReplace);
        }
        return;
    }
    if (a == AcSusMute) { if (act(i).hasLoop()) act(i).command(on ? CmdMuteOn : CmdMuteOff); return; }
    if (a == AcSusRev) { if (act(i).hasLoop()) act(i).command(CmdReverse); return; }
    if (a == AcSusHalf) { setLoopParam(i, "speed", on ? 0.0f : 1.0f); return; }
    if (a == AcFreeze) { setLoopParam(i, "freeze", on ? 1.0f : 0.0f); return; }
    if (a == AcGate) {
        // reproduccion momentanea: suena desde el principio mientras se mantiene
        if (!act(i).hasLoop()) return;
        if (on) {
            const int st = act(i).state();
            if (st == StMuted || st == StOffMuted) act(i).command(CmdMuteOff);
            if (vp[(size_t) i].virt) vp[(size_t) i].q = vp[(size_t) i].slipApplied;
            else if (!act(i).seek(vp[(size_t) i].slipApplied)) { act(i).command(CmdTrigger); vp[(size_t) i].slipApplied = 0.0; }
            startStop(i, true, true);
        } else startStop(i, false, true);
        return;
    }
    static const char* stutIds[] = { "stut1", "stut2", "stut3", "stut4" };
    static const char* scrIds[] = { "scr1", "scr2", "scr3", "scr4" };
    static const char* tapeIds[] = { "tape1", "tape2", "tape3", "tape4" };
    if (a == AcStutter) { setParamFromAudio(stutIds[i], on ? 1.0f : 0.0f); return; }   // mantener
    if (!on) return;
    const int cmd = actionToCmd(a);
    if (a == AcRec && act(i).state() == StOff && (int) g.countin->load() > 0 && countInLeft[(size_t) i] <= 0) {
        // cuenta previa antes de grabar un loop vacio
        const double spb = 60.0 * sr / juce::jmax(20.0, curBpm);
        countInLeft[(size_t) i] = (long long) std::llround(spb * curNum * (int) g.countin->load());
        return;
    }
    if (a == AcMulti) {
        // boton unico: REC -> PLAY -> OVR (o REC -> OVR -> PLAY)
        const int st = act(i).state();
        if (!act(i).hasLoop() || st == StOff || st == StOffMuted) { doAction(i, AcRec, true); return; }
        if (st == StRecording) { act(i).command((int) g.multimode->load() == 1 ? CmdOverdub : CmdRecord); return; }
        if (st == StWaitStart || st == StWaitStop) { act(i).command(CmdRecord); return; }
        if (st == StOverdubbing) { act(i).command(CmdOverdub); return; }
        if (tr[(size_t) i].stopped || st == StMuted || st == StPaused) { startStop(i, true, false); return; }
        doAction(i, AcOvr, true);
        return;
    }
    if (a == AcVinyl) { vinylHold[(size_t) i] = 3; return; }
    if (a == AcCueRec) { setLoopParam(i, "cuerec", L.cuerec->load() > 0.5f ? 0.0f : 1.0f); return; }
    if (a == AcStepClear || a == AcLockClear) {
        for (int k = 0; k < 16; ++k) {
            if (a == AcStepClear) steps[(size_t) i][(size_t) k] = 0;
            stepSlice[(size_t) i][(size_t) k] = -1; stepPan[(size_t) i][(size_t) k] = -999; stepLvl[(size_t) i][(size_t) k] = -1;
        }
        return;
    }
    if (a == AcStepRand) {
        for (auto& st : steps[(size_t) i]) st = rng7.nextInt(3) == 0 ? 1 + rng7.nextInt((int) StStepCount - 1) : 0;
        return;
    }
    if (a == AcResetParams) {
        // todos los parametros del looper a su valor por defecto (el audio no se toca)
        auto ps = getParameters();
        for (int idx : perLoopParams[(size_t) i])
            if (idx < ps.size()) {
                const float d = ps[idx]->getDefaultValue();
                if (std::abs(ps[idx]->getValue() - d) > 1e-6f) ps[idx]->setValueNotifyingHost(d);
            }
        for (int k = 0; k < 16; ++k) {
            steps[(size_t) i][(size_t) k] = 0;
            stepSlice[(size_t) i][(size_t) k] = -1; stepPan[(size_t) i][(size_t) k] = -999; stepLvl[(size_t) i][(size_t) k] = -1;
        }
        return;
    }
    if (a == AcResync) { if (act(i).hasLoop()) jumpTo(i, vp[(size_t) i].slipApplied); return; }
    if (a == AcTrimApply) {
        const float ta = trimA[(size_t) i].load(), tb = trimB[(size_t) i].load();
        if (ta > 0.0f || tb > 0.0f) juce::MessageManager::callAsync([this, i, ta, tb] { requestJob(i, JobTrim, ta, tb); });
        return;
    }
    if (a == AcStepOn) { setLoopParam(i, "stepon", L.stepon->load() > 0.5f ? 0.0f : 1.0f); return; }
    if (a == AcRec && (act(i).state() == StOff || !act(i).hasLoop())) startedLoop(i);
    if (cmd >= 0 && isEditAction(a) && act(i).hasLoop() && vp[(size_t) i].virt) {
        // editar con el loop sonando a otro tempo: primero se fija el tempo
        if (std::abs(speedMul(i) - 1.0) > 1e-6) { postMsg(i, 1); return; }
        vp[(size_t) i].pendingCmd = cmd;
        rtJob[(size_t) i] = JobFix;
        status[(size_t) i].fixing = true;
        postMsg(i, 2);
        return;
    }
    if (cmd >= 0) {
        if (cmd == CmdRecord || cmd == CmdOverdub || cmd == CmdUndoAll) { tr[(size_t) i].stopped = false; tr[(size_t) i].target = 1.0f; }
        act(i).command(cmd);
        return;
    }
    switch (a) {
        case AcTr0: resetKeys(i); break;
        case AcPlayStop: {
            const bool playing = !tr[(size_t) i].stopped && act(i).state() != StMuted && act(i).state() != StOffMuted
                                && act(i).state() != StPaused;
            startStop(i, !playing, false);
            break;
        }
        case AcSeqRec: {
            auto& s = seqs[(size_t) i];
            if (!s.rec) { s.rec = true; s.len = 0; s.on = false; }
            else { s.rec = false; if (s.len > 0) { s.on = true; s.cur = 0; s.lastPos = -1; s.lastCycle = -1; } }
            break;
        }
        case AcSeqOnOff: { auto& s = seqs[(size_t) i]; if (s.len > 0) { s.on = !s.on; s.cur = 0; } break; }
        case AcScramble: setParamFromAudio(scrIds[i], L.scr->load() > 0.5f ? 0.0f : 1.0f); break;
        case AcTapeStop: setParamFromAudio(tapeIds[i], L.tape->load() > 0.5f ? 0.0f : 1.0f); break;
        case AcNextPart: requestPart(i, (activePart[(size_t) i] + 1) % numParts.load()); break;
        case AcMark: setMarked(i, L.kbd->load() <= 0.5f); break;
        case AcSelect: selectedLoop = i; break;
        case AcPartA: case AcPartB: case AcPartC: case AcPartD: requestPart(i, a - AcPartA); break;
        case AcHalf: { auto* p = apvts.getParameter(speedIds[i]); setParamFromAudio(speedIds[i], (int) L.speed->load() == 0 ? p->convertTo0to1(1.0f) : 0.0f); break; }
        case AcDouble: { auto* p = apvts.getParameter(speedIds[i]); setParamFromAudio(speedIds[i], (int) L.speed->load() == 2 ? p->convertTo0to1(1.0f) : 1.0f); break; }
        case AcFixTempo: if (std::abs(tempoFactor(i) - 1.0) > 1e-4) { rtJob[(size_t) i] = JobFix; status[(size_t) i].fixing = true; postMsg(i, 2); } break;
        case AcSlipBack: case AcSlipFwd: case AcSlipZero: {
            auto* p = apvts.getParameter(slipIds[i]);
            const float v = a == AcSlipZero ? 0.0f : juce::jlimit(-32.0f, 32.0f, L.slip->load() + (a == AcSlipFwd ? 1.0f : -1.0f));
            setParamFromAudio(slipIds[i], p->convertTo0to1(v));
            break;
        }
        case AcMul2: rtJob[(size_t) i] = JobMul * 16 + 2; break;
        case AcMul3: rtJob[(size_t) i] = JobMul * 16 + 3; break;
        case AcMul4: rtJob[(size_t) i] = JobMul * 16 + 4; break;
        case AcDiv2: rtJob[(size_t) i] = JobDiv * 16 + 2; break;
        case AcDiv4: rtJob[(size_t) i] = JobDiv * 16 + 4; break;
        case AcUndoEdit: rtJob[(size_t) i] = JobUndo * 16; break;
        case AcLibNext: libReq[(size_t) i] = -2; break;
        case AcLibPrev: libReq[(size_t) i] = -3; break;
        default: break;
    }
}

void LareiraProcessor::doGlobal(int a, bool on)
{
    const bool meta = (a >= AgPat1 && a <= AgPatLast) || a == AgRecallShift || a == AgRecallClear || a == AgPatStopAll || a == AgMemClear
                   || (a >= AgPatClr1 && a <= AgMemClrLast);
    if (!meta && !applyingPattern && captureDepth == 0 && patAny.load()) capture(on ? 1 : 2, a, 0.0f);
    ++captureDepth;
    doGlobalImpl(a, on);
    --captureDepth;
}

void LareiraProcessor::doGlobalImpl(int a, bool on)
{
    if (a >= AgPat1 && a <= AgPatLast) { patPress(a - AgPat1, on); return; }
    if (a == AgRecallShift) { recallShift = on; return; }
    // recalls y memorias: pulsacion corta = recuperar (o guardar si esta vacio); larga = guardar
    if (a >= AgMem1 && a <= AgMemLast) {
        const int k = a - AgMem1;
        auto& P = memPress[(size_t) k];
        if (on) { P.downAt = sampleClock; P.saved = false; return; }
        if (!P.saved) {
            if (recallShift.load() || !mems[(size_t) k].full) { memStore(k); ++slotFlash[(size_t) (kNumRecalls + k)]; }
            else memApply(k);
        }
        P.downAt = -1; P.saved = false; memHold[(size_t) k] = 0.0f;
        return;
    }
    if (a >= AgRecall1 && a <= AgRecallLast) {
        const int k = a - AgRecall1;
        auto& P = recPress[(size_t) k];
        if (on) { P.downAt = sampleClock; P.saved = false; return; }
        if (!P.saved) {
            if (recallShift.load() || !recalls[(size_t) k].full) { recallStore(k); ++slotFlash[(size_t) k]; }
            else recallApply(k);
        }
        P.downAt = -1; P.saved = false; recallHold[(size_t) k] = 0.0f;
        return;
    }
    if (!on) return;
    if (a >= AgPatClr1 && a <= AgPatClrLast) {
        auto& P = pats[(size_t) (a - AgPatClr1)];
        P.state = 0; P.n = 0; P.next = 0; P.overdub = false; P.len = 0; P.pos = 0;
        return;
    }
    if (a >= AgRecClr1 && a <= AgRecClrLast) { const int k = a - AgRecClr1; recalls[(size_t) k].full = false; recallFull[(size_t) k] = false; return; }
    if (a >= AgMemClr1 && a <= AgMemClrLast) { const int k = a - AgMemClr1; mems[(size_t) k].full = false; memFull[(size_t) k] = false; return; }
    if (a == AgMemClear) { for (int k = 0; k < kNumMemories; ++k) { mems[(size_t) k].full = false; memFull[(size_t) k] = false; } return; }
    switch (a) {
        case AgRecallClear: for (int k = 0; k < kNumRecalls; ++k) { recalls[(size_t) k].full = false; recallFull[(size_t) k] = false; } break;
        case AgPatStopAll: for (auto& P : pats) { if (P.state == 3) { P.state = 4; P.overdub = false; } else if (P.state == 1 || P.state == 2) P.state = 0; } break;
        case AgResyncAll: for (int i = 0; i < kNumLoops; ++i) if (act(i).hasLoop()) jumpTo(i, vp[(size_t) i].slipApplied); break;
        case AgAllStartStop: {
            bool anyPlaying = false;
            for (int i = 0; i < kNumLoops; ++i) {
                const int st = act(i).state();
                if (act(i).hasLoop() && !tr[(size_t) i].stopped && st != StMuted && st != StOffMuted && st != StPaused) anyPlaying = true;
            }
            for (int i = 0; i < kNumLoops; ++i) if (act(i).hasLoop()) startStop(i, !anyPlaying, false);
            break;
        }
        case AgMarkAll: for (int i = 0; i < kNumLoops; ++i) setMarked(i, true); break;
        case AgMetro: setParamFromAudio("metro", g.metro->load() > 0.5f ? 0.0f : 1.0f); break;
        case AgStoreA: storeScene(0); break;
        case AgStoreB: storeScene(1); break;
        case AgSceneA: setParamFromAudio("xfade", 0.0f); break;
        case AgSceneB: setParamFromAudio("xfade", 1.0f); break;
        case AgPartA: case AgPartB: case AgPartC: case AgPartD:
            for (int i = 0; i < kNumLoops; ++i) requestPart(i, a - AgPartA);
            break;
        case AgBounce: {
            // el bounce mueve audio entre loopers: se hace en el hilo de mensajes
            juce::MessageManager::callAsync([this] { juce::String m; bounceMarked(m); lastLearnText = m; });
            break;
        }
        default: break;
    }
}

void LareiraProcessor::addToChord(int i, int note)
{
    auto& k = keys[(size_t) i];
    const int root = (int) g.root->load(), range = (int) g.range->load();
    for (int c = 0; c < k.chordN; ++c) if (k.chordNote[c] == note) return;
    if (k.chordN == 4) { for (int c = 0; c < 3; ++c) { k.chord[c] = k.chord[c + 1]; k.chordNote[c] = k.chordNote[c + 1]; } k.chordN = 3; }
    k.chord[k.chordN] = juce::jlimit(-range, range, note - root);
    k.chordNote[k.chordN] = note;
    ++k.chordN;
}

void LareiraProcessor::rebuildChordFromHeld(int i)
{
    auto& k = keys[(size_t) i];
    const int root = (int) g.root->load(), range = (int) g.range->load();
    const int harm = (int) g.harm->load();
    int order[128]; int n = 0;
    for (int x = 0; x < 128; ++x) if (k.held[x]) order[n++] = x;
    std::sort(order, order + n, [&k](int a, int b) { return k.held[a] > k.held[b]; });
    if (harm > 0) {
        // armonizador: el acorde sale de la nota mas reciente
        int notes[4]; int nn = 0;
        if (n > 0) nn = Harmony::build(order[0], (int) g.hkey->load(), (int) g.hscale->load(), harm, notes);
        k.chordN = nn;
        for (int c = 0; c < nn; ++c) { k.chordNote[c] = notes[c]; k.chord[c] = juce::jlimit(-range, range, notes[c] - root); }
        return;
    }
    k.chordN = juce::jmin(n, 4);
    for (int c = 0; c < k.chordN; ++c) { k.chordNote[c] = order[c]; k.chord[c] = juce::jlimit(-range, range, order[c] - root); }
}

void LareiraProcessor::handleNoteOn(int i, int note)
{
    auto& k = keys[(size_t) i];
    const int root = (int) g.root->load(), range = (int) g.range->load();
    const int harm = (int) g.harm->load();
    const bool poly = (int) g.poly->load() == 1 || harm > 0;
    const bool latch = (int) g.keymode->load() != 1;
    const bool wasHeld = k.anyHeld();
    k.held[note] = ++k.counter;
    k.midiSemis = juce::jlimit(-range, range, note - root);
    k.midiActive = true;
    if (harm > 0) {
        int notes[4];
        const int nn = Harmony::build(note, (int) g.hkey->load(), (int) g.hscale->load(), harm, notes);
        k.chordN = nn;
        for (int c = 0; c < nn; ++c) { k.chordNote[c] = notes[c]; k.chord[c] = juce::jlimit(-range, range, notes[c] - root); }
    } else if (poly) {
        if (latch) { if (!wasHeld) k.chordN = 0; addToChord(i, note); }
        else rebuildChordFromHeld(i);
    }
    // secuencia en grabacion: cada nota (o acorde, si llegan juntas) es un paso
    auto& s = seqs[(size_t) i];
    if (s.rec) {
        const bool sameStep = s.len > 0 && (sampleClock - s.lastNoteTime) < (long long) (0.06 * sr) && poly;
        if (!sameStep && s.len < kSeqMax) { s.stepN[s.len] = 0; ++s.len; }
        if (s.len > 0) {
            const int st = s.len - 1;
            if (harm > 0) { s.stepN[st] = k.chordN; for (int c = 0; c < k.chordN; ++c) s.step[st][c] = k.chord[c]; }
            else if (s.stepN[st] < 4) s.step[st][s.stepN[st]++] = juce::jlimit(-range, range, note - root);
        }
        s.lastNoteTime = sampleClock;
    }
    for (int c = 0; c < juce::jmax(1, k.chordN); ++c) banks[(size_t) i].request(poly ? k.chord[c] : k.midiSemis);
}

void LareiraProcessor::handleNoteOff(int i, int note)
{
    auto& k = keys[(size_t) i];
    k.held[note] = 0;
    if ((int) g.keymode->load() != 1) return;
    const bool poly = (int) g.poly->load() == 1 || (int) g.harm->load() > 0;
    if (poly) {
        rebuildChordFromHeld(i);
        if (k.chordN == 0) k.midiActive = false; else k.midiSemis = k.chord[0];
        return;
    }
    int best = 0, bn = -1;
    for (int x = 0; x < 128; ++x) if (k.held[x] > best) { best = k.held[x]; bn = x; }
    if (bn >= 0) k.midiSemis = juce::jlimit(-(int) g.range->load(), (int) g.range->load(), bn - (int) g.root->load());
    else k.midiActive = false;
}

void LareiraProcessor::resetKeys(int i)
{
    auto& k = keys[(size_t) i];
    k.midiActive = false; k.chordN = 0; k.bend = 0.0f;
    for (auto& h : k.held) h = 0;
}

void LareiraProcessor::handleMidi(const juce::MidiMessage& m, int)
{
    const int chan = m.getChannel();
    const bool noteOn = m.isNoteOn(), noteOff = m.isNoteOff(), cc = m.isController();
    if (noteOn) { lastMidiNote = m.getNoteNumber(); lastMidiChan = chan; midiCounter = midiCounter + 1; }

    // ---- MIDI learn: asignar ----
    if (learnMode.load() && learnTarget.load() != -1 && (noteOn || cc)) {
        MidiMap mm; mm.type = noteOn ? 1 : 2; mm.chan = chan;
        mm.num = noteOn ? m.getNoteNumber() : m.getControllerNumber();
        mm.target = learnTarget.load();
        {
            const juce::SpinLock::ScopedLockType sl(mapLock);
            int n = mapCount.load(), slot = n;
            for (int x = 0; x < n; ++x)
                if ((maps[(size_t) x].type == mm.type && maps[(size_t) x].chan == mm.chan && maps[(size_t) x].num == mm.num)
                    || maps[(size_t) x].target == mm.target) { slot = x; break; }
            if (slot < (int) maps.size()) { maps[(size_t) slot] = mm; if (slot == n) mapCount = n + 1; }
        }
        learnTarget = -1;
        learnVersion = learnVersion + 1;
        return;
    }

    // ---- MIDI learn: aplicar ----
    if (noteOn || noteOff || cc) {
        const int num = cc ? m.getControllerNumber() : m.getNoteNumber();
        const int type = cc ? 2 : 1;
        const int n = mapCount.load();
        for (int x = 0; x < n; ++x) {
            const auto mm = maps[(size_t) x];
            if (mm.type != type || mm.num != num || mm.chan != chan) continue;
            if (mm.target <= -10) {
                auto* prm = getParameters()[-10 - mm.target];
                if (prm) {
                    if (cc) prm->setValueNotifyingHost((float) m.getControllerValue() / 127.0f);
                    else if (noteOn) prm->setValueNotifyingHost(prm->getValue() > 0.5f ? 0.0f : 1.0f);
                }
            } else if (mm.target >= kTgtTrimBase) {
                // recorte: un CC marca el punto (0..95 % del loop)
                const int r = mm.target - kTgtTrimBase, li = juce::jlimit(0, kNumLoops - 1, r / 2);
                if (cc) {
                    const float v = (float) m.getControllerValue() / 127.0f * 0.95f * status[(size_t) li].lenSecs.load();
                    ((r % 2) == 0 ? trimA : trimB)[(size_t) li] = v;
                }
            } else if (mm.target >= kTgtStepBase) {
                // paso del secuenciador: nota = siguiente valor; CC = valor directo
                const int r = mm.target - kTgtStepBase;
                const int li = juce::jlimit(0, kNumLoops - 1, r / 64), lane = (r % 64) / 16, st = r % 16;
                if (cc) setStepLane(li, lane, st, (float) m.getControllerValue() / 127.0f);
                else if (noteOn) editStepLane(li, lane, st, 1, false);
            } else {
                const bool on = cc ? m.getControllerValue() >= 64 : noteOn;
                if (mm.target >= 1000) doGlobal(mm.target, on);
                else doActionRouted(mm.target / 64, mm.target % 64, on);
            }
            if (noteOn) { lastMidiResult = 7; }
            return;
        }
    }

    const int mode = (int) g.midimode->load();
    int loop;
    if (mode == 0) {
        if (chan < 1 || chan > kNumLoops) { if (noteOn) lastMidiResult = 3; return; }
        loop = chan - 1;
    } else loop = selectedLoop.load();
    bool target[kNumLoops] = {};
    if (mode == 2) { for (int i = 0; i < kNumLoops; ++i) target[i] = lp[(size_t) i].kbd->load() > 0.5f; }
    else target[loop] = true;

    if (m.isProgramChange()) {
        for (int i = 0; i < kNumLoops; ++i) if (target[i]) libReq[(size_t) i] = m.getProgramChangeNumber();
        return;
    }
    if (m.isPitchWheel()) {
        const float b = (float) (m.getPitchWheelValue() - 8192) / 8192.0f * (float) g.bendrange->load();
        for (int i = 0; i < kNumLoops; ++i) if (target[i]) keys[(size_t) i].bend = b;
        return;
    }

    const bool useDef = g.defmap->load() > 0.5f;
    if (noteOn || noteOff) {
        const int note = m.getNoteNumber();
        const int rel = note - (int) g.ctrlbase->load();
        if (useDef && rel >= 0 && rel < CnCount) {
            auto& pr = presses[(size_t) loop][(size_t) rel];
            if (noteOn) {
                lastMidiResult = 1; lastMidiMask = 1 << loop;
                if (rel >= CnSelect1 && rel <= CnSelect4) { selectedLoop = rel - CnSelect1; lastMidiResult = 5; return; }
                if (rel >= CnMark1 && rel <= CnMark4) { const int li = rel - CnMark1; setMarked(li, lp[(size_t) li].kbd->load() <= 0.5f); lastMidiResult = 5; return; }
                if (rel == CnMarkAll) { doGlobal(AgMarkAll, true); lastMidiResult = 5; return; }
                if (rel == CnAllStartStop) { doGlobal(AgAllStartStop, true); return; }
                if (rel == CnBounce) { doGlobal(AgBounce, true); return; }
                if (rel >= CnPartA && rel <= CnPartD) { doGlobal(AgPartA + (rel - CnPartA), true); return; }
                if (rel == CnTransposeReset) { for (int i = 0; i < kNumLoops; ++i) if (target[i]) resetKeys(i); return; }
                // doble pulsacion de PLAY/STOP: parada inmediata
                if (rel == CnPlayStop && sampleClock - pr.lastTap < (long long) (0.35 * sr)) {
                    startStop(loop, false, true); pr.lastTap = -1000000; pr.downAt = sampleClock; return;
                }
                pr.lastTap = sampleClock; pr.downAt = sampleClock;
                const int a = ctrlToAction(rel);
                if (a == AcSeqRec || a == AcSeqOnOff) { for (int i = 0; i < kNumLoops; ++i) if (target[i]) doAction(i, a, true); }
                else if (a >= 0) doActionRouted(loop, a, true);
            } else {
                // pulsacion larga de REC (> 0,8 s): borrar el loop
                if (rel == CnRecord && pr.downAt >= 0 && sampleClock - pr.downAt > (long long) (0.8 * sr))
                    doActionRouted(loop, AcClear, true);
                if (rel == CnStutter) doActionRouted(loop, AcStutter, false);
                if (rel == CnGate) doActionRouted(loop, AcGate, false);
                if (rel >= CnSusRec && rel <= CnSusRev) doActionRouted(loop, ctrlToAction(rel), false);
                pr.downAt = -1;
            }
            return;
        }
        if ((note >= (int) g.keylow->load() || !useDef) && (int) g.kbdfunc->load() == 2) {
            // modo cue: la tecla hace sonar su slice mientras se mantiene; el loop sigue corriendo debajo
            const int idx = note - (useDef ? (int) g.keylow->load() : 0);
            for (int i = 0; i < kNumLoops; ++i) {
                if (!target[i]) continue;
                if (noteOn) startCue(i, idx, note);
                else if (cue[(size_t) i].active && cue[(size_t) i].note == note) cue[(size_t) i].active = false;
            }
            if (noteOn) { lastMidiResult = 2; }
            return;
        }
        if ((note >= (int) g.keylow->load() || !useDef) && (int) g.kbdfunc->load() == 1) {
            // modo slices: cada tecla dispara una porcion del loop
            const int idx = note - (useDef ? (int) g.keylow->load() : 0);
            for (int i = 0; i < kNumLoops; ++i) {
                if (!target[i]) continue;
                if (noteOn) triggerSlice(i, idx);
                else if ((int) g.keymode->load() == 1 && sliceLeft[(size_t) i] > 0) { sliceLeft[(size_t) i] = 0; startStop(i, false, true); }
            }
            if (noteOn) { lastMidiResult = 2; }
            return;
        }
        if (note >= (int) g.keylow->load() || !useDef) {
            if (noteOn) {
                int mask = 0;
                for (int i = 0; i < kNumLoops; ++i) if (target[i]) { handleNoteOn(i, note); mask |= 1 << i; }
                lastMidiResult = mask ? 2 : 6; lastMidiMask = mask;
            } else {
                for (int i = 0; i < kNumLoops; ++i) if (target[i]) handleNoteOff(i, note);
            }
        } else if (noteOn) lastMidiResult = 4;
    } else if (m.isAllNotesOff() || m.isAllSoundOff()) {
        for (int i = 0; i < kNumLoops; ++i) {
            if (!target[i]) continue;
            for (auto& h : keys[(size_t) i].held) h = 0;
            if ((int) g.keymode->load() == 1) keys[(size_t) i].midiActive = false;
        }
    }
}

// =====================================================================
// sincronia
// =====================================================================

void LareiraProcessor::makeSync(int n, bool playing, double ppq, double bpm, int quant, int eighths)
{
    const double unitBeats = (quant == 2 ? 0.5 : 0.5 * eighths);
    std::fill(syncHost.begin(), syncHost.begin() + n, 0.0f);
    if (playing) {
        const double beatsPerSample = bpm / (60.0 * sr);
        for (int i = 0; i < n; ++i) {
            const double p = ppq + i * beatsPerSample;
            const long long u = (long long) std::floor(p / unitBeats + 1e-9);
            if (u != lastUnitIndex) { if (lastUnitIndex != LLONG_MIN) syncHost[(size_t) i] = 2.0f; lastUnitIndex = u; }
        }
        tempoCounter = 0.0;
    } else {
        const double unitSamples = unitBeats * 60.0 * sr / bpm;
        for (int i = 0; i < n; ++i) {
            tempoCounter += 1.0;
            if (tempoCounter >= unitSamples) { tempoCounter -= unitSamples; syncHost[(size_t) i] = 2.0f; }
        }
        lastUnitIndex = LLONG_MIN;
    }
}

void LareiraProcessor::applyLoopParams(double bpm)
{
    const float quant = (float) (int) g.quant->load();
    const float eighths = (float) (int) g.eighths->load();
    const float th = g.rthresh->load();
    const float thr = th <= -69.9f ? 0.0f : juce::Decibels::decibelsToGain(th);
    for (int i = 0; i < kNumLoops; ++i) {
        for (int p = 0; p < numParts.load(); ++p) {
            auto& L = part(i, p);
            L.setPort(SooperLooper::Quantize, quant);
            L.setPort(SooperLooper::EighthPerCycleLoop, eighths);
            L.setPort(SooperLooper::TempoInput, (float) bpm);
            L.setPort(SooperLooper::Feedback, lp[(size_t) i].fb->load());
            L.setPort(SooperLooper::Sync, lp[(size_t) i].lsync->load() > 0.5f ? 1.0f : 0.0f);
            L.setPort(SooperLooper::TriggerThreshold, thr);
            L.setPort(SooperLooper::UseFeedbackPlay, lp[(size_t) i].fbplay->load() > 0.5f ? 1.0f : 0.0f);
        }
    }
}

// =====================================================================
// render de un looper (transposicion, acordes, cinta) sobre un segmento
// =====================================================================

void LareiraProcessor::renderLoop(int i, const LoopView& V, float* L, float* R, int n,
                                    const int* list, int nl, float bend)
{
    auto& bk = banks[(size_t) i];
    const bool tapeMode = (int) g.tmode->load() == 1;
    const float glide = g.glide->load();
    const bool stOk = V.valid && (V.state == StPlaying || V.state == StOverdubbing || V.state == StReplacing
                      || V.state == StSubstitute || V.state == StOneShot || V.state == StMuted || V.state == StPaused);
    const float stGain = (V.state == StMuted || V.state == StPaused) ? 0.0f : 1.0f;
    const int dir = V.rate < 0.0f ? -1 : 1;
    const long len = (long) V.length;
    const long P0 = (len > 0) ? ((long) std::floor(std::fmod(V.pos, (double) len)) % len + len) % len : 0;
    const float step = (float) (1.0 / (0.015 * sr));

    coreCopy.copyFrom(0, 0, L, n);
    coreCopy.copyFrom(1, 0, R, n);

    if (tapeMode) {
        // lectores varispeed
        auto& tv = tapes[(size_t) i];
        const bool needTape = stOk && len > 64 && !(nl == 1 && list[0] == 0 && std::abs(bend) < 1e-3f
                              && std::all_of(tv.begin(), tv.end(), [](const TapeVoice& t) { return !t.active || std::abs(t.semis) < 1e-3f; }));
        voices[(size_t) i].reset();
        for (auto& x : xvoices[(size_t) i]) x = XVoice();
        status[(size_t) i].tape = needTape;
        if (needTape) {
            for (auto& t : tv) { bool keep = false; for (int c = 0; c < nl; ++c) if (t.active && std::abs(t.target - (float) list[c]) < 1e-3f) keep = true; if (!keep) t.gainTarget = 0.0f; }
            // glide en mono: reutilizar el lector que suena
            if (nl == 1 && glide > 0.0f) {
                TapeVoice* main = nullptr;
                for (auto& t : tv) if (t.active && (main == nullptr || t.gain > main->gain)) main = &t;
                if (main) { main->target = (float) list[0]; main->gainTarget = 1.0f; for (auto& t : tv) if (&t != main) t.gainTarget = 0.0f; }
            }
            for (int c = 0; c < nl; ++c) {
                bool have = false;
                for (auto& t : tv) if (t.active && std::abs(t.target - (float) list[c]) < 1e-3f && t.gainTarget > 0.0f) have = true;
                if (have) continue;
                for (auto& t : tv) if (!t.active) {
                    t.active = true; t.target = (float) list[c];
                    t.semis = (nl == 1 && glide > 0.0f) ? 0.0f : (float) list[c];
                    t.gain = 0.0f; t.gainTarget = 1.0f; t.pos = (double) P0; t.len = V.length;
                    break;
                }
            }
            std::fill(L, L + n, 0.0f); std::fill(R, R + n, 0.0f);
            const float gps = glide > 0.0f ? (float) (12.0 / (glide * 0.001 * sr)) : 1000.0f;
            for (auto& t : tv) { if (t.len != V.length) t.active = false; t.render(act(i), L, R, n, dir, gps, bend, stGain, step); }
        } else {
            for (auto& t : tv) { t.active = false; t.gain = 0.0f; }
        }
        const float nT = 1.0f / std::sqrt((float) juce::jmax(1, nl));
        if (needTape && nl > 1) for (int j = 0; j < n; ++j) { L[j] *= nT; R[j] *= nT; }
        return;
    }
    status[(size_t) i].tape = false;
    for (auto& t : tapes[(size_t) i]) { t.active = false; t.gain = 0.0f; }

    voices[(size_t) i].process(V, L, R, n, list[0], &bk, bend, glide);

    // voces extra del acorde (desde la cache; semitono 0 = salida del nucleo)
    auto& xs = xvoices[(size_t) i];
    for (auto& x : xs) { bool keep = false; for (int c = 1; c < nl; ++c) if (x.active && x.semis == list[c]) keep = true; if (!keep) x.target = 0.0f; }
    for (int c = 1; c < nl; ++c) {
        bool have = false;
        for (auto& x : xs) if (x.active && x.semis == list[c] && x.target > 0.0f) have = true;
        if (have) continue;
        for (auto& x : xs) if (!x.active || (x.target == 0.0f && x.semis == list[c])) {
            if (!x.active) x.gain = 0.0f;
            x.active = true; x.semis = list[c]; x.target = 1.0f; break;
        }
    }
    for (auto& x : xs) {
        if (!x.active) continue;
        const CacheBuf* b = (x.semis != 0) ? bk.get(x.semis) : nullptr;
        const bool srcOk = stOk && len > 0 && (x.semis == 0 || (b && b->len == len));
        if (!srcOk) { if (x.target <= 0.0f) x.active = false; x.gain = 0.0f; continue; }
        float gn = x.gain; long p = P0;
        const float tgt = x.target * stGain;
        for (int j = 0; j < n; ++j) {
            if (gn < tgt) gn = juce::jmin(tgt, gn + step); else if (gn > tgt) gn = juce::jmax(tgt, gn - step);
            const float ge = eqIn(gn);
            if (x.semis == 0) { L[j] += coreCopy.getSample(0, j) * ge; R[j] += coreCopy.getSample(1, j) * ge; }
            else { L[j] += b->L[(size_t) p] * ge; R[j] += b->R[(size_t) p] * ge; }
            p += dir; if (p >= len) p = 0; else if (p < 0) p = len - 1;
        }
        x.gain = gn;
        if (x.gain <= 0.0f && x.target <= 0.0f) x.active = false;
    }
    const float nT = 1.0f / std::sqrt((float) juce::jmax(1, nl));
    float nc = normCur[(size_t) i];
    const float dn = (nT - nc) / (float) juce::jmax(1, n);
    if (std::abs(nT - nc) > 1e-6f || nT != 1.0f)
        for (int j = 0; j < n; ++j) { nc += dn; L[j] *= nc; R[j] *= nc; }
    normCur[(size_t) i] = nT;
}

// =====================================================================
// audio
// =====================================================================

void LareiraProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    audioThread = std::this_thread::get_id();
    blockStartMs = juce::Time::getMillisecondCounterHiRes();
    const int total = buffer.getNumSamples();
    if (!prepared || total == 0) return;
    if (total > maxBlock) {
        for (int start = 0; start < total; start += maxBlock) {
            const int len = juce::jmin(maxBlock, total - start);
            juce::AudioBuffer<float> sub(buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, len);
            chunkMidi.clear();
            chunkMidi.addEvents(midi, start, len, -start);
            processChunk(sub, chunkMidi);
        }
    } else processChunk(buffer, midi);

    // la entrada MIDI no pasa a la salida; la salida lleva el estado de los loopers
    midi.clear();
    const int fbm = (int) g.midifb->load();
    if (fbm != fbModeLast) { for (auto& f : fbLast) f = -1; fbModeLast = fbm; }
    if (fbm > 0) {
        static const int kVel[] = { 0, 1, 2, 3, 4, 5 };
        const int base = (int) g.fbbase->load();
        for (int i = 0; i < kNumLoops; ++i) {
            const auto& S = status[(size_t) i];
            const int st = S.state.load();
            int code = 0;                                   // 0 vacio
            if (st == StRecording) code = 3;
            else if (st == StWaitStart || st == StWaitStop || S.countIn.load() > 0) code = 4;
            else if (st == StOverdubbing || st == StMultiplying || st == StInserting || st == StReplacing || st == StSubstitute) code = 2;
            else if (act(i).hasLoop()) code = (S.stopped.load() || st == StMuted || st == StPaused || st == StOffMuted) ? 5 : 1;
            if (code == fbLast[(size_t) i]) continue;
            fbLast[(size_t) i] = code;
            const int num = juce::jlimit(0, 127, base + i);
            if (fbm == 1) {
                if (kVel[code] > 0) midi.addEvent(juce::MidiMessage::noteOn(1, num, (juce::uint8) kVel[code]), 0);
                else midi.addEvent(juce::MidiMessage::noteOff(1, num), 0);
            } else midi.addEvent(juce::MidiMessage::controllerEvent(1, num, code * 21), 0);
        }
    }
    renderClock(midi, total);
}

// =====================================================================
// reloj MIDI de salida (24 pulsos por negra), con el host o un loop como maestro
// =====================================================================

void LareiraProcessor::clockEvent(juce::MidiBuffer& midi, const juce::MidiMessage& msg, int pos)
{
    midi.addEvent(msg, pos);                    // por si el host lo deja pasar
    clockOut.push(msg.getRawData()[0], blockStartMs + 1000.0 * pos / sr);   // al puerto MIDI elegido
}

void LareiraProcessor::renderClock(juce::MidiBuffer& midi, int n)
{
    const bool on = g.clockout->load() > 0.5f;
    const int m = juce::jlimit(0, kNumLoops, (int) g.clockmaster->load());
    bool running = false;
    double bpm = curBpm, target = -1.0;      // target: posicion en pulsos al final del bloque
    if (on) {
        if (m == 0) {
            running = hostWasPlaying;
            if (running) target = lastPpqEnd * 24.0;
        } else {
            const int i = m - 1;
            const auto& S = status[(size_t) i];
            const float L = S.lenSecs.load();
            const int st = S.state.load();
            const bool sounding = act(i).hasLoop() && L > 0.05f && !S.stopped.load()
                                  && (st == StPlaying || st == StOverdubbing || st == StReplacing || st == StSubstitute
                                      || st == StMultiplying || st == StInserting || st == StOneShot);
            if (sounding) {
                const int cb = (int) g.clockbeats->load();
                const int beats = cb > 0 ? cb : juce::jmax(1, (int) std::lround(L * curBpm / 60.0));
                const double fac = juce::jmax(0.05f, S.factor.load());
                bpm = juce::jlimit(20.0, 400.0, beats * 60.0 / L * fac);
                running = true;
                target = (double) S.posSecs.load() / L * beats * 24.0;
                const double total = beats * 24.0;
                // la posicion del loop vuelve a 0 en cada vuelta: llevar la cuenta continua
                if (clockLoopTicks >= 0.0) {
                    double base = std::floor(clockPhase / total) * total;
                    double cand = base + target;
                    if (cand < clockPhase - total * 0.5) cand += total;
                    else if (cand > clockPhase + total * 0.5) cand -= total;
                    target = cand;
                }
                clockLoopTicks = total;
            } else clockLoopTicks = -1.0;
        }
    }
    clockBpm = running ? (float) bpm : 0.0f;
    if (!running) {
        if (clockRunning) { clockEvent(midi, juce::MidiMessage::midiStop(), 0); clockRunning = false; }
        return;
    }
    const double tps = bpm * 24.0 / (60.0 * sr);        // pulsos por muestra
    if (!clockRunning) {
        clockEvent(midi, juce::MidiMessage::midiStart(), 0);
        clockRunning = true;
        clockPhase = target >= 0.0 ? target - tps * n : 0.0;
        if (m > 0) clockPhase = std::ceil(clockPhase - 1e-9);        // el primer pulso, ya
        clockNext = std::ceil(clockPhase - 1e-9);
    }
    for (int j = 0; j < n; ++j) {
        clockPhase += tps;
        while (clockPhase >= clockNext) { clockEvent(midi, juce::MidiMessage::midiClock(), j); clockNext += 1.0; }
    }
    // corregir la deriva respecto al maestro
    if (target >= 0.0 && std::abs(target - clockPhase) > 0.5) {
        clockPhase = target;
        clockNext = std::floor(clockPhase) + 1.0;
    }
}

void LareiraProcessor::processChunk(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const int total = buffer.getNumSamples();

    double bpm = 120.0, ppq = 0.0;
    bool playing = false, hasPpq = false;
    int num = 4;
    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto p = pos->getPpqPosition()) { ppq = *p; hasPpq = true; }
            if (auto ts = pos->getTimeSignature()) num = juce::jlimit(1, 16, ts->numerator);
            playing = pos->getIsPlaying();
        }
    }
    bpm = juce::jlimit(20.0, 400.0, bpm);
    playing = playing && hasPpq;
    curBpm = bpm; curNum = num;
    curBpmA = bpm;

    // seguir el transporte del host: parar/arrancar y alinear con la posicion del proyecto
    if (g.htransport->load() > 0.5f) {
        if (playing && !hostWasPlaying) {
            for (int i = 0; i < kNumLoops; ++i) {
                if (!act(i).hasLoop()) continue;
                jumpTo(i, hostAlignedPos(i, ppq));
                if (vp[(size_t) i].stoppedByHost) { startStop(i, true, false); vp[(size_t) i].stoppedByHost = false; }
            }
        } else if (!playing && hostWasPlaying) {
            for (int i = 0; i < kNumLoops; ++i)
                if (act(i).hasLoop() && !tr[(size_t) i].stopped) { startStop(i, false, true); vp[(size_t) i].stoppedByHost = true; }
        } else if (playing && expectPpq >= 0.0 && std::abs(ppq - expectPpq) > 0.05) {
            for (int i = 0; i < kNumLoops; ++i)
                if (act(i).hasLoop() && !tr[(size_t) i].stopped) jumpTo(i, hostAlignedPos(i, ppq));
        }
    }
    hostWasPlaying = playing;
    expectPpq = playing ? ppq + total * bpm / (60.0 * sr) : -1.0;
    lastPpqEnd = playing ? expectPpq : lastPpqEnd;

    applyLoopParams(bpm);
    { NoCapture nc(applyingPattern); applyScenes(); }
    const int range = (int) g.range->load();
    renderer.setParams(range, (kCacheMB[juce::jlimit(0, 3, (int) g.cachemem->load())] << 20) / kNumLoops);
    const bool formant = g.formant->load() > 0.5f;
    const float fShift = g.rbformant->load();
    const uint64_t rbHash = rbCfg().hash();
    for (int i = 0; i < kNumLoops; ++i) { voices[(size_t) i].setFormants(formant, fShift); banks[(size_t) i].formants = formant; }

    // colas desde la GUI
    {
        int s1, n1, s2, n2;
        cmdFifo.prepareToRead(cmdFifo.getNumReady(), s1, n1, s2, n2);
        for (int x = 0; x < n1; ++x) { const int li = cmdLoopBuf[(size_t) (s1 + x)], c = cmdBuf[(size_t) (s1 + x)];
            if (c == CmdRecord && act(li).state() == StOff && (int) g.countin->load() > 0) doAction(li, AcRec, true); else act(li).command(c); }
        for (int x = 0; x < n2; ++x) { const int li = cmdLoopBuf[(size_t) (s2 + x)], c = cmdBuf[(size_t) (s2 + x)];
            if (c == CmdRecord && act(li).state() == StOff && (int) g.countin->load() > 0) doAction(li, AcRec, true); else act(li).command(c); }
        cmdFifo.finishedRead(n1 + n2);
        actFifo.prepareToRead(actFifo.getNumReady(), s1, n1, s2, n2);
        auto run = [this](int id, bool on) { if (id >= 1000) doGlobal(id, on); else doActionRouted(id / 64, id % 64, on); };
        for (int x = 0; x < n1; ++x) run(actBuf[(size_t) (s1 + x)], actOn[(size_t) (s1 + x)] != 0);
        for (int x = 0; x < n2; ++x) run(actBuf[(size_t) (s2 + x)], actOn[(size_t) (s2 + x)] != 0);
        actFifo.finishedRead(n1 + n2);
    }
    // cambios de parametros hechos en la GUI mientras graba un gesto
    {
        const juce::SpinLock::ScopedTryLockType sl(capLock);
        if (sl.isLocked() && capN > 0) {
            for (int k = 0; k < capN; ++k) capture(capQueue[(size_t) k].kind, capQueue[(size_t) k].id, capQueue[(size_t) k].val);
            capN = 0;
        }
    }

    const int inChans = getTotalNumInputChannels();
    const int syncSrc = (int) g.sync->load();
    const int quant = (int) g.quant->load();
    const int eighths = (int) g.eighths->load();
    const bool poly = (int) g.poly->load() == 1 || (int) g.harm->load() > 0;
    const int seqAdv = (int) g.seqadv->load();

    // entrada seca y salida principal
    auto mainOut = getBusBuffer(buffer, false, 0);
    // entradas: principal + 3 opcionales (cada looper elige la suya); el monitor las suma
    (void) inChans;
    dryBuf.clear(0, 0, total); dryBuf.clear(1, 0, total);
    for (int b = 0; b < kNumLoops; ++b) {
        inBufs.clear(2 * b, 0, total); inBufs.clear(2 * b + 1, 0, total);
        if (b >= getBusCount(true)) continue;
        auto* bus = getBus(true, b);
        if (bus == nullptr || !bus->isEnabled()) continue;
        if (getChannelIndexInProcessBlockBuffer(true, b, 0) >= buffer.getNumChannels()) continue;
        auto bb = getBusBuffer(buffer, true, b);
        const int ch = bb.getNumChannels();
        if (ch <= 0) continue;
        for (int c = 0; c < 2; ++c) {
            inBufs.copyFrom(2 * b + c, 0, bb, juce::jmin(c, ch - 1), 0, total);
            dryBuf.addFrom(c, 0, inBufs, 2 * b + c, 0, total);
        }
    }
    std::array<juce::AudioBuffer<float>, kNumLoops> aux;
    for (int i = 0; i < kNumLoops; ++i)
        if (getBusCount(false) > i + 1 && getBus(false, i + 1)->isEnabled()
            && getChannelIndexInProcessBlockBuffer(false, i + 1, 1) < buffer.getNumChannels())
            aux[(size_t) i] = getBusBuffer(buffer, false, i + 1);
    for (int i = 0; i < kNumLoops; ++i) loopOut.clear(2 * i, 0, total), loopOut.clear(2 * i + 1, 0, total);

    float inPk = inputPeak.load() * 0.9f;
    tmpA.clear(0, 0, total);
    auto midiIt = midi.begin();
    int pos = 0;
    const double spb = 60.0 * sr / bpm;

    while (pos < total) {
        // eventos MIDI en esta posicion
        int segEnd = total;
        while (midiIt != midi.end()) {
            const auto md = *midiIt;
            if (md.samplePosition > pos) { segEnd = juce::jmin(total, md.samplePosition); break; }
            handleMidi(md.getMessage(), md.samplePosition);
            ++midiIt;
        }
        // gestos grabados: eventos que tocan ahora
        for (auto& P : pats)
            if (P.state == 3)
                while (P.next < P.n && P.ev[(size_t) P.next].t <= P.pos) { const auto e = P.ev[(size_t) P.next]; ++P.next; patFire(e); }
        {
            const long long pd = patNextDelta();
            if (pd != LLONG_MAX) segEnd = juce::jmin(segEnd, pos + (int) juce::jmin<long long>(pd, total));
        }
        const double beatNow = playing ? ppq + pos * bpm / (60.0 * sr) : beatClock;
        // estado de cada looper al principio del segmento: cambios en las fronteras del loop
        LoopView V[kNumLoops];
        for (int i = 0; i < kNumLoops; ++i) {
            V[i] = act(i).view();
            auto& v = vp[(size_t) i];
            if (!v.virt && v.w <= 0.0f) v.q = V[i].pos;
            const long len = (long) V[i].length;
            long P0 = 0;
            if (V[i].valid && len > 0) { P0 = ((long) std::floor(std::fmod(v.virt ? v.q : V[i].pos, (double) len)) % len + len) % len; }
            const int dir = V[i].rate < 0.0f ? -1 : 1;
            auto& T = tr[(size_t) i];
            const bool wrapped = V[i].valid && T.lastPos >= 0 && ((dir > 0 && P0 < T.lastPos) || (dir < 0 && P0 > T.lastPos));
            const bool sounding = V[i].valid && (V[i].state == StPlaying || V[i].state == StOverdubbing || V[i].state == StReplacing
                                  || V[i].state == StSubstitute || V[i].state == StOneShot);
            // accion encadenada: tras N vueltas
            if (wrapped && sounding && !T.stopped) {
                ++v.wraps;
                const int fan = (int) lp[(size_t) i].fan->load();
                if (fan > 0 && v.wraps >= fan) { v.wraps = 0; runFollow(i); }
            }
            status[(size_t) i].wraps = v.wraps;
            if (recLeft[(size_t) i] > 0) segEnd = juce::jmin(segEnd, pos + (int) juce::jmin<long long>(recLeft[(size_t) i], total));
            if (sliceLeft[(size_t) i] > 0) segEnd = juce::jmin(segEnd, pos + (int) juce::jmin<long long>(sliceLeft[(size_t) i], total));
            // edicion preparada en segundo plano: se cambia el loop sin cortes
            if (swaps[(size_t) i].state.load() == 2 && (swaps[(size_t) i].mode != 2 || wrapped || !sounding)) {
                doSwap(i);
                T.lastPos = -1;
                V[i] = act(i).view();
                continue;
            }
            // cambio de parte: al final del loop (o ya, si no suena)
            if (pendingPart[(size_t) i] >= 0 && (wrapped || !sounding)) {
                const int np = pendingPart[(size_t) i];
                pendingPart[(size_t) i] = -1;
                activePart[(size_t) i] = np;
                voices[(size_t) i].reset();
                for (auto& x : xvoices[(size_t) i]) x = XVoice();
                for (auto& t : tapes[(size_t) i]) t.active = false;
                auto& NL = act(i);
                if (NL.hasLoop()) { NL.command(CmdTrigger); if (NL.state() == StMuted || NL.state() == StOffMuted) NL.command(CmdMuteOff); }
                banks[(size_t) i].unit = &NL;
                v.virt = false; v.w = 0.0f; v.unit = nullptr; virtBusy[(size_t) i] = nullptr; v.slipApplied = 0.0; v.pendingCmd = -1;
                v.wraps = 0;
                T.lastPos = -1;
                V[i] = NL.view();
                ++editVersion[(size_t) i];
                continue;
            }
            // cabezal propio cuando el loop suena a otro tempo (seguir tempo / medio / doble)
            double fac = 1.0;
            {
                const bool canVirt = V[i].valid && len > 64 && (V[i].state == StPlaying || V[i].state == StMuted || V[i].state == StPaused)
                                  && std::fabs(std::fabs(V[i].rate) - 1.0f) < 1e-4f;
                const double f = tempoFactor(i) * speedMul(i);
                const bool wantVirt = canVirt && std::abs(f - 1.0) > 1e-4;
                if (wantVirt && !v.virt) {
                    if (v.w <= 0.0f || v.unit != &act(i)) { stretch[(size_t) i].reset(); v.q = V[i].pos; }
                    v.virt = true; v.unit = &act(i); virtBusy[(size_t) i] = v.unit;
                }
                else if (!wantVirt && v.virt) { v.virt = false; v.fOut = 1.0; if (canVirt) act(i).seek(v.q); V[i] = act(i).view(); }
                if (v.virt) { v.len = (long) V[i].length; v.dir = V[i].rate < 0.0f ? -1 : 1; }
                if (v.virt) fac = f;
                status[(size_t) i].factor = (float) fac;
                status[(size_t) i].stretching = v.virt;
                // slip: desplazamiento del loop en corcheas
                const bool seekable = V[i].valid && len > 0 && (V[i].state == StPlaying || V[i].state == StMuted || V[i].state == StPaused);
                if (seekable) {
                    const double Cs = status[(size_t) i].cycleSecs.load() * sr;
                    const double C = Cs > 1.0 ? Cs : (double) len;
                    const double target = (double) lp[(size_t) i].slip->load() * C / (double) juce::jmax(1, eighths);
                    if (std::abs(target - v.slipApplied) > 0.5) {
                        jumpTo(i, (v.virt ? v.q : V[i].pos) + (target - v.slipApplied));
                        v.slipApplied = target;
                        V[i] = act(i).view();
                    }
                }
                // comando que esperaba a fijar el tempo (el factor ya volvio a 1)
                if (v.pendingCmd >= 0 && !v.virt && swaps[(size_t) i].state.load() == 0 && rtJob[(size_t) i].load() == 0) {
                    act(i).command(v.pendingCmd); v.pendingCmd = -1; status[(size_t) i].fixing = false;
                }
            }
            // reiniciar cada N compases (vuelve al principio del loop)
            {
                static const int kRB[] = { 0, 1, 2, 4, 8, 16 };
                const int rb = kRB[juce::jlimit(0, 5, (int) lp[(size_t) i].resetbars->load())];
                if (rb > 0 && V[i].valid && len > 0) {
                    const double unit = (double) rb * juce::jmax(1, curNum);
                    const long long idx = (long long) std::floor(beatNow / unit + 1e-9);
                    if (resetIdx[(size_t) i] != LLONG_MIN && idx != resetIdx[(size_t) i] && sounding && !T.stopped) {
                        jumpTo(i, v.slipApplied);
                        V[i] = act(i).view();
                    }
                    resetIdx[(size_t) i] = idx;
                    const double toNext = ((double) (idx + 1) * unit - beatNow) * 60.0 * sr / bpm;
                    if (toNext > 0.5) segEnd = juce::jmin(segEnd, pos + (int) juce::jmin<double>(std::ceil(toNext), (double) total));
                } else resetIdx[(size_t) i] = LLONG_MIN;
            }
            // overdub de N vueltas: se cierra solo
            {
                const int stO = V[i].state;
                const int nlap = (int) lp[(size_t) i].ovrlaps->load();
                if (stO == StOverdubbing && prevOvrSt[(size_t) i] != StOverdubbing)
                    ovrCount[(size_t) i] = nlap > 0 ? (int) juce::jmin<long long>(INT_MAX, (long long) nlap * len) : 0;
                prevOvrSt[(size_t) i] = stO;
                if (stO == StOverdubbing && nlap > 0 && ovrCount[(size_t) i] > 0) {
                    segEnd = juce::jmin(segEnd, pos + juce::jmin(ovrCount[(size_t) i], total));
                    status[(size_t) i].ovrLeft = 1 + ovrCount[(size_t) i] / (int) juce::jmax(1L, len);
                } else status[(size_t) i].ovrLeft = 0;
            }
            // parada al final del loop
            if (T.stopAtEnd && (wrapped || !sounding)) { T.stopAtEnd = false; startStop(i, false, true); }
            // secuencia: avanza en cada vuelta o ciclo
            auto& s = seqs[(size_t) i];
            if (s.on && s.len > 0 && V[i].valid && len > 0) {
                const long C = (long) (status[(size_t) i].cycleSecs.load() * sr);
                if (seqAdv == 1 && C > 0 && C < len) {
                    const long cyc = P0 / C;
                    if (s.lastCycle >= 0 && cyc != s.lastCycle) s.cur = (s.cur + 1) % s.len;
                    s.lastCycle = cyc;
                } else if (wrapped) s.cur = (s.cur + 1) % s.len;
            }
            T.lastPos = (V[i].valid && len > 0) ? P0 : -1;
            // siguiente frontera de loop / ciclo: trocear para que los cambios caigan en su sitio
            if (V[i].valid && len > 0 && sounding) {
                long toB = dir > 0 ? len - P0 : P0 + 1;
                if (s.on && seqAdv == 1) {
                    const long C = (long) (status[(size_t) i].cycleSecs.load() * sr);
                    if (C > 0 && C < len) toB = juce::jmin(toB, dir > 0 ? C - (P0 % C) : (P0 % C) + 1);
                }
                if (fac != 1.0) toB = (long) std::ceil((double) toB / fac);
                if (toB > 0) segEnd = juce::jmin(segEnd, pos + (int) juce::jmin<long>(toB, total));
            }
            if (countInLeft[(size_t) i] > 0) segEnd = juce::jmin(segEnd, pos + (int) juce::jmin<long long>(countInLeft[(size_t) i], total));
        }
        segEnd = juce::jmin(segEnd, pos + maxBlock);
        if (segEnd <= pos) segEnd = juce::jmin(total, pos + 1);
        const int n = segEnd - pos;

        // entrada del segmento
        for (int c = 0; c < 2; ++c) inCopy.copyFrom(c, 0, dryBuf, c, pos, n);
        inPk = juce::jmax(inPk, inCopy.getMagnitude(0, n));
        makeSync(n, playing, ppq + pos * bpm / (60.0 * sr), bpm, quant, eighths);

        // cuenta previa (claqueta en la mezcla) y arranque de la grabacion
        for (int i = 0; i < kNumLoops; ++i) {
            auto& ci = countInLeft[(size_t) i];
            if (ci <= 0) continue;
            const long long beat = (long long) std::llround(spb);
            for (int j = 0; j < n; ++j) {
                const long long rem = ci - j;
                if (rem > 0 && beat > 0 && (rem % beat) == 0) {
                    clickLeft = (long long) (0.03 * sr); clickPhase = 0.0;
                    clickAccent = ((rem / beat) % juce::jmax(1, curNum)) == 0;
                }
            }
            ci -= n;
            status[(size_t) i].countIn = (int) juce::jmax(0LL, (ci + beat - 1) / juce::jmax(1LL, beat));
            if (ci <= 0) { ci = 0; act(i).command(CmdRecord); }
        }
        if (clickLeft > 0) {
            for (int j = 0; j < n && clickLeft > 0; ++j, --clickLeft) {
                const float env = (float) clickLeft / (float) (0.03 * sr);
                const float v = 0.35f * env * env * (float) std::sin(clickPhase);
                clickPhase += 2.0 * juce::MathConstants<double>::pi * (clickAccent ? 1600.0 : 1000.0) / sr;
                tmpA.setSample(0, pos + j, v);
            }
        }

        // metronomo continuo (a la mezcla)
        if (g.metro->load() > 0.5f) {
            const double bps = bpm / (60.0 * sr);
            const float lvl = juce::Decibels::decibelsToGain(g.metrolevel->load());
            for (int j = 0; j < n; ++j) {
                double beatPos;
                if (playing) beatPos = ppq + (pos + j) * bps;
                else { metroPhase += bps; beatPos = metroPhase; }
                const double prev = beatPos - bps;
                if (std::floor(beatPos) != std::floor(prev)) {
                    metroLeft = (long long) (0.03 * sr); metroPh = 0.0;
                    metroAccent = ((long long) std::floor(beatPos) % juce::jmax(1, curNum)) == 0;
                }
                if (metroLeft > 0) {
                    const float env = (float) metroLeft / (float) (0.03 * sr);
                    tmpA.addSample(0, pos + j, lvl * 0.5f * env * env * (float) std::sin(metroPh));
                    metroPh += 2.0 * juce::MathConstants<double>::pi * (metroAccent ? 1760.0 : 1100.0) / sr;
                    --metroLeft;
                }
            }
        }

        // sync virtual: el loop 1 suena con cabezal propio -> pulsos de ciclo desde ese cabezal
        bool useVirtSync = false;
        if (syncSrc == 2 && vp[0].virt && V[0].valid && V[0].length > 0) {
            useVirtSync = true;
            const double L0 = (double) V[0].length;
            double C0 = status[0].cycleSecs.load() * sr;
            if (C0 < 1.0 || C0 > L0) C0 = L0;
            const double f0 = status[0].factor.load();
            const int d0 = V[0].rate < 0.0f ? -1 : 1;
            auto wrapq = [L0](double x) { x = std::fmod(x, L0); return x < 0 ? x + L0 : x; };
            long prevIdx = (long) std::floor(wrapq(vp[0].q - d0 * f0) / C0);
            for (int j = 0; j < n; ++j) {
                const long idx = (long) std::floor(wrapq(vp[0].q + d0 * f0 * j) / C0);
                syncVirt[(size_t) j] = idx != prevIdx ? 2.0f : 0.0f;
                prevIdx = idx;
            }
        }

        for (int i = 0; i < kNumLoops; ++i) {
            const float* syncIn = syncOnes.data();
            bool self = false;
            if (syncSrc == 1) syncIn = syncHost.data();
            else if (syncSrc == 2) { if (i == 0) self = true; else syncIn = useVirtSync ? syncVirt.data() : act(0).syncOut(); }
            float* L = loopOut.getWritePointer(2 * i) + pos;
            float* R = loopOut.getWritePointer(2 * i + 1) + pos;
            const int bi = juce::jlimit(0, 2 * kNumLoops - 1, (int) lp[(size_t) i].input->load());
            const float* inL = inBufs.getReadPointer(0) + pos;
            const float* inR = inBufs.getReadPointer(1) + pos;
            if (bi < kNumLoops) { inL = inBufs.getReadPointer(2 * bi) + pos; inR = inBufs.getReadPointer(2 * bi + 1) + pos; }
            else {
                // entrada = salida de otro loop (los anteriores en este segmento; los siguientes, un bloque tarde)
                const int j = bi - kNumLoops;
                if (j < i) { inL = loopOut.getReadPointer(2 * j) + pos; inR = loopOut.getReadPointer(2 * j + 1) + pos; }
                else if (j > i) { inL = feedPrev.getReadPointer(2 * j) + pos; inR = feedPrev.getReadPointer(2 * j + 1) + pos; }
            }
            act(i).process(inL, inR, L, R, n, syncIn, self);
            // modo cue: un loop en mute sigue sonando por dentro (para tocar slices "a traves" del mute)
            auto& cu = cue[(size_t) i];
            if (cu.active && (!V[i].valid || V[i].length == 0)) cu.active = false;
            const bool renderMuted = (int) g.kbdfunc->load() == 2 && V[i].valid && V[i].length > 0 && act(i).hasLoop() && V[i].state == StMuted;
            LoopView Vr = V[i];
            if (renderMuted) {
                Vr.state = StPlaying;
                const long lenR = (long) V[i].length;
                const long P0r = ((long) std::floor(std::fmod(V[i].pos, (double) lenR)) % lenR + lenR) % lenR;
                act(i).readRange(L, R, n, P0r, V[i].rate < 0.0f ? -1 : 1);
            }
            // grabacion de longitud fija: se cierra sola al llegar a N compases
            {
                static const int kBars[] = { 0, 1, 2, 4, 8, 16 };
                const int nb = kBars[juce::jlimit(0, 5, (int) g.reclen->load())];
                const int stA = act(i).state();
                auto& rl = recLeft[(size_t) i];
                if (nb > 0 && stA == StRecording && prevRecState[(size_t) i] != StRecording) {
                    const double target = (double) nb * curNum * 60.0 / bpm * sr;
                    rl = (long long) std::llround(target - (double) act(i).posSecs() * sr);
                } else if (rl >= 0 && stA == StRecording) rl -= n;
                if (stA != StRecording) rl = -1;
                if (stA == StRecording && rl >= 0 && rl <= 0) {
                    act(i).command((int) g.afterrec->load() == 1 ? CmdOverdub : CmdRecord);
                    rl = -1;
                }
                prevRecState[(size_t) i] = stA;
                status[(size_t) i].recLeftSecs = rl > 0 ? (float) (rl / sr) : 0.0f;
            }

            // transposiciones a sonar en este segmento
            auto& k = keys[(size_t) i];
            auto& s = seqs[(size_t) i];
            int list[4]; int nl = 0;
            const int base = (int) lp[(size_t) i].transp->load();
            if (s.on && s.len > 0) {
                const int st = juce::jlimit(0, s.len - 1, s.cur);
                for (int c = 0; c < s.stepN[st] && nl < 4; ++c) list[nl++] = s.step[st][c];
                if (nl == 0) list[nl++] = 0;
                if (!poly) nl = 1;
            } else if (k.midiActive && poly && k.chordN > 0) {
                for (int c = 0; c < k.chordN; ++c) { bool dup = false; for (int d = 0; d < nl; ++d) if (list[d] == k.chord[c]) dup = true; if (!dup) list[nl++] = k.chord[c]; }
            } else {
                list[nl++] = juce::jlimit(-range, range, k.midiActive ? k.midiSemis : base);
            }
            std::sort(list, list + nl);
            for (int c = 0; c < nl; ++c) banks[(size_t) i].request(list[c]);

            // reproduccion: via normal (nucleo) y/o via con cabezal propio (otro tempo)
            auto& v = vp[(size_t) i];
            const float fine = (float) lp[(size_t) i].fine->load() * 0.01f;
            const bool runV = (v.virt || v.w > 0.0f) && v.unit != nullptr && v.len > 64;
            const double qStart = v.q;
            if (runV) {
                const double f = v.virt ? (double) status[(size_t) i].factor.load() : v.fOut;
                const int dv = v.dir;
                const float stg = renderMuted ? 1.0f : ((V[i].state == StMuted || V[i].state == StPaused) ? 0.0f : 1.0f);
                stretch[(size_t) i].setFormants(formant, fShift);
                stretch[(size_t) i].process(*v.unit, v.len, dv, v.q, f, (float) list[0] + k.bend + fine, stg,
                                            vbuf.getWritePointer(0), vbuf.getWritePointer(1), n);
                if (V[i].state != StPaused) {
                    const double Ld = (double) v.len;
                    double q = std::fmod(v.q + dv * f * n, Ld);
                    v.q = q < 0 ? q + Ld : q;
                }
            } else { v.w = 0.0f; v.unit = nullptr; virtBusy[(size_t) i] = nullptr; }
            if (!(v.virt && v.w >= 1.0f)) renderLoop(i, Vr, L, R, n, list, nl, k.bend + fine);
            if (runV) {
                const float wT = v.virt ? 1.0f : 0.0f;
                const float step = (float) (1.0 / (0.015 * sr));
                float w = v.w;
                const float* vl = vbuf.getReadPointer(0);
                const float* vr = vbuf.getReadPointer(1);
                for (int j = 0; j < n; ++j) {
                    if (w < wT) w = juce::jmin(wT, w + step); else if (w > wT) w = juce::jmax(wT, w - step);
                    const float a = eqOut(w), b = eqIn(w);
                    if (w >= 1.0f) { L[j] = vl[j]; R[j] = vr[j]; }
                    else { L[j] = L[j] * a + vl[j] * b; R[j] = R[j] * a + vr[j] * b; }
                }
                v.w = w;
                if (!v.virt && v.w <= 0.0f) { v.unit = nullptr; virtBusy[(size_t) i] = nullptr; }
            }
            // fundido de un salto (slip, alinear con el host, cambio de loop)
            if (v.xfLeft > 0 && xfUnit[(size_t) i] != nullptr) {
                const long xfN = (long) (0.010 * sr);
                const int cnt = (int) juce::jmin<long>(n, v.xfLeft);
                float* ol = coreCopy.getWritePointer(0);
                float* orr = coreCopy.getWritePointer(1);
                xfUnit[(size_t) i]->readRange(ol, orr, cnt, (long) v.xfPos, v.xfDir);
                for (int j = 0; j < cnt; ++j) {
                    const float a = (float) (v.xfLeft - j) / (float) xfN;   // peso de lo viejo
                    const float go = eqIn(a), gn = eqOut(a);
                    L[j] = L[j] * gn + ol[j] * go;
                    R[j] = R[j] * gn + orr[j] * go;
                }
                v.xfPos += (double) v.xfDir * cnt;
                v.xfLeft -= cnt;
            }

            // modificadores
            FXParams fp;
            const auto& Lp = lp[(size_t) i];
            fp.window = (int) Lp.win->load(); fp.windowStart = Lp.winstart->load();
            fp.stutter = Lp.stut->load() > 0.5f; fp.stutterDiv = (int) Lp.stutdiv->load();
            fp.scramble = Lp.scr->load() > 0.5f; fp.scrambleDiv = (int) Lp.scrdiv->load();
            fp.filter = Lp.filt->load(); fp.wear = Lp.wear->load(); fp.wearProgressive = Lp.wearprog->load() > 0.5f;
            fp.tapeStop = Lp.tape->load() > 0.5f; fp.tapeTime = Lp.tapetime->load();
            fp.slicer = (int) Lp.slicer->load(); fp.sliceDepth = Lp.slicedepth->load();
            fp.trem = (int) Lp.trem->load(); fp.tremDepth = Lp.tremdepth->load(); fp.tremPan = Lp.trempan->load() > 0.5f;
            auto dbg = [](float db) { return db <= -39.9f ? 0.0f : juce::Decibels::decibelsToGain(db); };
            fp.isoLo = dbg(Lp.isolo->load()); fp.isoMid = dbg(Lp.isomid->load()); fp.isoHi = dbg(Lp.isohi->load());
            fp.lofi = Lp.lofi->load();
            fp.vinyl = vinylHold[(size_t) i] > 0;
            fp.freeze = Lp.freeze->load() > 0.5f;
            fp.stepOn = Lp.stepon->load() > 0.5f;
            int stepArr[16];
            for (int k2 = 0; k2 < 16; ++k2) stepArr[k2] = steps[(size_t) i][(size_t) k2].load();
            fp.steps = stepArr;
            int sliceArr[16], panArr[16], lvlArr[16];
            for (int k2 = 0; k2 < 16; ++k2) {
                sliceArr[k2] = stepSlice[(size_t) i][(size_t) k2].load();
                panArr[k2] = stepPan[(size_t) i][(size_t) k2].load();
                lvlArr[k2] = stepLvl[(size_t) i][(size_t) k2].load();
            }
            fp.slices = sliceArr; fp.spans = panArr; fp.slvls = lvlArr;
            fp.autoProb = Lp.autoprob->load(); fp.autoGrid = (int) Lp.autogrid->load();
            fp.autoMask = 0;
            for (int k2 = 0; k2 < kNumStepFx; ++k2) if (Lp.afx[k2]->load() > 0.5f) fp.autoMask |= 1 << k2;
            fp.dry = Lp.hdry->load();
            fp.drive = Lp.drive->load(); fp.filtRes = Lp.filtres->load(); fp.chorus = Lp.chorus->load(); fp.flanger = Lp.flanger->load();
            fp.ring = Lp.ring->load(); fp.ringFreq = Lp.ringfreq->load(); fp.comp = Lp.comp->load(); fp.width = Lp.width->load();
            fp.tape.on = Lp.tapeon->load() > 0.5f;
            fp.tape.wow = Lp.wow->load(); fp.tape.wowRate = Lp.wowrate->load(); fp.tape.flutter = Lp.flutter->load(); fp.tape.flutRate = Lp.flutrate->load();
            fp.tape.sat = Lp.tsat->load(); fp.tape.hiss = Lp.thiss->load(); fp.tape.age = Lp.tage->load(); fp.tape.drop = Lp.tdrop->load();
            fp.tape.disint = Lp.tdisint->load(); fp.tape.disSpeed = Lp.tdisvel->load();
            fp.winPos = Lp.wpos->load(); fp.winLen = Lp.wlen->load();
            fp.phase = Lp.phase->load(); fp.skew = Lp.skew->load();
            for (int h = 0; h < 3; ++h) {
                fp.heads[h].lvl = Lp.hlvl[h]->load(); fp.heads[h].rate = (int) Lp.hrate[h]->load();
                fp.heads[h].off = Lp.hoff[h]->load(); fp.heads[h].pan = Lp.hpan[h]->load();
            }
            fp.cueOn = cu.active; fp.cueSrc = cu.srcPos; fp.cueElapsed = (long) (sampleClock - cu.t0);
            fp.cueRec = Lp.cuerec->load() > 0.5f;
            const long len = (long) V[i].length;
            const long P0 = (V[i].valid && len > 0) ? ((long) std::floor(std::fmod(runV && v.virt ? qStart : V[i].pos, (double) len)) % len + len) % len : 0;
            const long C = (long) (status[(size_t) i].cycleSecs.load() * sr);
            const bool sounding = V[i].valid && (V[i].state == StPlaying || V[i].state == StOverdubbing || V[i].state == StReplacing
                                  || V[i].state == StSubstitute || V[i].state == StOneShot || V[i].state == StMuted);
            const uint64_t keyNow = (uint64_t) V[i].chunkId ^ ((uint64_t) V[i].length << 20) ^ (uint64_t) editVersion[(size_t) i];
            fx[(size_t) i].process(L, R, n, P0, len, C, V[i].rate < 0.0f ? -1 : 1, sounding, fp, keyNow != lastKey[(size_t) i]);
            if (sliceLeft[(size_t) i] > 0) {
                sliceLeft[(size_t) i] -= n;
                if (sliceLeft[(size_t) i] <= 0) { sliceLeft[(size_t) i] = 0; startStop(i, false, true); }
            }
            status[(size_t) i].frozen = fx[(size_t) i].frozen();
            disint[(size_t) i] = fx[(size_t) i].disintegration();
            status[(size_t) i].cueOn = cu.active;
            if (fp.cueRec && cu.active)
                for (int k2 = 0; k2 < 16; ++k2) if (fx[(size_t) i].cueWrites[k2] >= 0) stepSlice[(size_t) i][(size_t) k2] = fx[(size_t) i].cueWrites[k2];
            // mute "a traves": solo suena el cue
            if (renderMuted) {
                float gm = thruGain[(size_t) i];
                const float tg = cu.active ? 1.0f : 0.0f, stp = (float) (1.0 / (0.004 * sr));
                for (int j = 0; j < n; ++j) { gm += juce::jlimit(-stp, stp, tg - gm); L[j] *= gm; R[j] *= gm; }
                thruGain[(size_t) i] = gm;
            } else thruGain[(size_t) i] = 0.0f;
            if (fp.stepOn && len > 0) {
                const long base = (C > 0 && C <= len) ? C : len;
                status[(size_t) i].stepNow = (int) juce::jmin<long>(15, (P0 % base) / juce::jmax<long>(16, base / 16));
            } else status[(size_t) i].stepNow = -1;
            lastKey[(size_t) i] = keyNow;

            // transporte (fundidos de PLAY/STOP)
            auto& T = tr[(size_t) i];
            if (!renderMuted && (T.gain != T.target || T.target < 1.0f)) {
                float gn = T.gain;
                for (int j = 0; j < n; ++j) {
                    if (gn < T.target) gn = juce::jmin(T.target, gn + T.step); else if (gn > T.target) gn = juce::jmax(T.target, gn - T.step);
                    L[j] *= gn; R[j] *= gn;
                }
                T.gain = gn;
                if (T.muteWhenSilent && T.gain <= 0.0f) {
                    T.muteWhenSilent = false;
                    const int st = act(i).state();
                    if (st != StMuted && st != StOffMuted) act(i).command(CmdMuteOn);
                }
                if (!T.stopped && T.gain >= 1.0f) T.gain = T.target = 1.0f;
            }
        }
        pos = segEnd;
        sampleClock += n;
        patAdvance(n);
        if (!playing) beatClock += n * bpm / (60.0 * sr);
        else beatClock = ppq + pos * bpm / (60.0 * sr);
        for (int i = 0; i < kNumLoops; ++i)
            if (ovrCount[(size_t) i] > 0 && act(i).state() == StOverdubbing && (int) lp[(size_t) i].ovrlaps->load() > 0) {
                ovrCount[(size_t) i] -= n;
                if (ovrCount[(size_t) i] <= 0) { ovrCount[(size_t) i] = 0; act(i).command(CmdOverdub); }
            }
    }
    // salida de cada loop para los que la graban (entrada "Loop N")
    feedPrev.clear();
    for (int c = 0; c < 2 * kNumLoops; ++c) feedPrev.copyFrom(c, 0, loopOut, c, 0, total);
    patStatusUpdate();
    slotTick();
    while (midiIt != midi.end()) { handleMidi((*midiIt).getMessage(), (*midiIt).samplePosition); ++midiIt; }
    inputPeak = inPk;

    // ---------- mezcla ----------
    sendDel.clear(0, 0, total); sendDel.clear(1, 0, total);
    sendRev.clear(0, 0, total); sendRev.clear(1, 0, total);
    const float monT = g.monitor->load();
    mainOut.clear();
    const float monStep = (monT - monitorCur) / (float) total;
    for (int c = 0; c < 2; ++c) {
        float m = monitorCur;
        auto* o = mainOut.getWritePointer(c);
        const auto* d = dryBuf.getReadPointer(c);
        for (int j = 0; j < total; ++j) { m += monStep; o[j] = d[j] * m; }
    }
    monitorCur = monT;

    for (int i = 0; i < kNumLoops; ++i) {
        float* L = loopOut.getWritePointer(2 * i);
        float* R = loopOut.getWritePointer(2 * i + 1);
        const float lvDb = lp[(size_t) i].level->load();
        const float lvT = lvDb <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain(lvDb);
        const float pnT = lp[(size_t) i].pan->load();
        float lv = levelCur[(size_t) i], pn = panCur[(size_t) i];
        const float dl = (lvT - lv) / (float) total, dp = (pnT - pn) / (float) total;
        float pk = 0.0f;
        for (int j = 0; j < total; ++j) {
            lv += dl; pn += dp;
            const float gl = lv * std::sqrt(0.5f * (1.0f - pn)) * 1.41421356f;
            const float gr = lv * std::sqrt(0.5f * (1.0f + pn)) * 1.41421356f;
            L[j] *= gl; R[j] *= gr;
            pk = juce::jmax(pk, std::abs(L[j]), std::abs(R[j]));
        }
        levelCur[(size_t) i] = lvT; panCur[(size_t) i] = pnT;
        if (g.mixloops->load() > 0.5f) {
            mainOut.addFrom(0, 0, L, total);
            mainOut.addFrom(1, 0, R, total);
        }
        {
            const float ds = lp[(size_t) i].delsend->load(), rs = lp[(size_t) i].revsend->load();
            if (ds > 0.0f) { sendDel.addFrom(0, 0, L, total, ds); sendDel.addFrom(1, 0, R, total, ds); }
            if (rs > 0.0f) { sendRev.addFrom(0, 0, L, total, rs); sendRev.addFrom(1, 0, R, total, rs); }
        }
        if (aux[(size_t) i].getNumChannels() >= 2) { aux[(size_t) i].copyFrom(0, 0, L, total); aux[(size_t) i].copyFrom(1, 0, R, total); }

        // estado para la GUI
        auto& S = status[(size_t) i];
        const auto& LU = act(i);
        const int stNow = LU.state();
        S.state = stNow; S.nextState = LU.nextState(); S.waiting = LU.waiting();
        S.lenSecs = LU.loopSecs(); S.posSecs = LU.posSecs(); S.cycleSecs = LU.cycleSecs();
        S.semis = status[(size_t) i].tape.load() ? (int) std::lround(tapes[(size_t) i][0].active ? tapes[(size_t) i][0].semis : 0.0f)
                                                : voices[(size_t) i].currentSemis();
        S.priming = voices[(size_t) i].isPriming();
        S.peak = juce::jmax(pk, S.peak.load() * 0.9f);
        S.part = activePart[(size_t) i];
        S.pendingPart = pendingPart[(size_t) i];
        int used = 0;
        for (int p = 0; p < numParts.load(); ++p) if (part(i, p).hasLoop()) used |= 1 << p;
        S.partsUsed = used;
        S.stopped = tr[(size_t) i].stopped;
        S.stopPending = tr[(size_t) i].stopAtEnd;
        if (countInLeft[(size_t) i] <= 0) S.countIn = 0;
        const auto& sq = seqs[(size_t) i];
        S.seqRec = sq.rec; S.seqOn = sq.on; S.seqLen = sq.len; S.seqStep = sq.cur;
        for (int x = 0; x < kSeqMax; ++x) S.seqSemis[(size_t) x] = x < sq.len && sq.stepN[x] > 0 ? sq.step[x][0] : 0;
        if (stNow != lastState[(size_t) i]) {
            if (lastState[(size_t) i] != StPlaying || stNow != StPlaying) S.loopVersion = S.loopVersion + 1;
            lastState[(size_t) i] = stNow;
        }

        // clave de contenido para la cache
        const auto V = LU.view();
        const bool editing = stNow == StRecording || stNow == StOverdubbing || stNow == StMultiplying
                          || stNow == StInserting || stNow == StReplacing || stNow == StSubstitute
                          || stNow == StWaitStop || stNow == StDelay;
        if (editing || !V.valid) { ++editVersion[(size_t) i]; samplesSinceEdit[(size_t) i] = 0; }
        else samplesSinceEdit[(size_t) i] += total;
        const uint64_t key = V.valid ? (((uint64_t) V.chunkId * 0x9E3779B97F4A7C15ull) ^ ((uint64_t) V.length << 20)
                                        ^ (uint64_t) editVersion[(size_t) i] ^ ((uint64_t) V.start << 7)
                                        ^ (rbHash * 0xC2B2AE3D27D4EB4Full)) | 1ull : 0ull;
        const bool stable = V.valid && !editing && samplesSinceEdit[(size_t) i] > (long long) (0.2 * sr);
        banks[(size_t) i].publish(key, V.valid ? (long) V.length : 0, stable);
        banks[(size_t) i].tick();

        int nl = 0; const auto& k = keys[(size_t) i];
        if (seqs[(size_t) i].on && seqs[(size_t) i].len > 0) {
            const auto& sq2 = seqs[(size_t) i];
            nl = sq2.stepN[sq2.cur];
            for (int c = 0; c < 4; ++c) S.chord[(size_t) c] = c < nl ? sq2.step[sq2.cur][c] : 0;
            S.wantSemis = nl > 0 ? sq2.step[sq2.cur][0] : 0;
        } else if (k.midiActive && poly && k.chordN > 0) {
            nl = k.chordN;
            for (int c = 0; c < 4; ++c) S.chord[(size_t) c] = c < nl ? k.chord[c] : 0;
            S.wantSemis = k.chord[0];
        } else {
            nl = 1;
            S.wantSemis = juce::jlimit(-range, range, k.midiActive ? k.midiSemis : (int) lp[(size_t) i].transp->load());
        }
        S.chordN = nl;
        S.cacheReady = banks[(size_t) i].readyCount();
        S.cacheRendering = banks[(size_t) i].renderingSemis();
        S.fromCache = voices[(size_t) i].playingFromCache();

        if (vinylHold[(size_t) i] > 0) --vinylHold[(size_t) i];
        // tempo de grabacion: se fija al cerrar un loop nuevo
        {
            auto& v = vp[(size_t) i];
            const int ap = activePart[(size_t) i];
            const int ps = v.prevState;
            if ((ps == StRecording || ps == StWaitStop) && stNow != StRecording && stNow != StWaitStop && LU.hasLoop()) {
                nativeBpm[(size_t) i][(size_t) ap] = curBpm;
                v.slipApplied = 0.0;
                static const char* slipIds[] = { "slip1", "slip2", "slip3", "slip4" };
                if (lp[(size_t) i].slip->load() != 0.0f) { NoCapture nc(applyingPattern); setParamFromAudio(slipIds[i], apvts.getParameter(slipIds[i])->convertTo0to1(0.0f)); }
            }
            if (!LU.hasLoop()) { nativeBpm[(size_t) i][(size_t) ap] = 0.0; v.slipApplied = 0.0; }
            v.prevState = stNow;
            S.nativeBpm = (float) nativeBpm[(size_t) i][(size_t) ap];
            // fijar el tempo automaticamente cuando lleva 2 s estable (sin transposicion sonando)
            const double tf = tempoFactor(i);
            if (std::abs(tf - v.lastFactor) < 1e-6) v.stable += total; else v.stable = 0;
            v.lastFactor = tf;
            const bool plain = nl <= 1 && S.wantSemis.load() == 0 && keys[(size_t) i].bend == 0.0f && lp[(size_t) i].fine->load() == 0.0f;
            if ((int) g.fixmode->load() == 0 && v.virt && std::abs(tf - 1.0) > 1e-4 && plain
                && swaps[(size_t) i].state.load() == 0 && rtJob[(size_t) i].load() == 0 && v.stable > (long long) (2.0 * sr)) {
                rtJob[(size_t) i] = JobFix;
                S.fixing = true;
            }
            S.fixing = jobsBusy[(size_t) i].load() > 0 || swaps[(size_t) i].state.load() != 0 || rtJob[(size_t) i].load() != 0
                       || v.pendingCmd >= 0 || libReq[(size_t) i].load() != -100;
        }
    }

    // envios: delay sincronizado y reverb, a la mezcla principal
    {
        static const double kBeats[] = { 0.125, 1.0 / 6.0, 0.25, 1.0 / 3.0, 0.5, 0.75, 2.0 / 3.0, 1.0, 1.5, 2.0, 0.0, 0.0 };
        const int dt = juce::jlimit(0, 11, (int) g.deltime->load());
        const long N = (long) dlL.size();
        double Dt = dt == 11 ? (double) g.delms->load() * 0.001 * sr
                             : (dt == 10 ? (double) curNum : kBeats[dt]) * 60.0 / bpm * sr;
        Dt = juce::jlimit(16.0, (double) N - 4.0 - 0.01 * sr, Dt);
        if (dCur < 0.0) dCur = Dt;
        const float fb = g.delfb->load();
        const int mode = (int) g.delmode->load();
        const float toneFc = 1500.0f * std::pow(12.0f, g.deltone->load());
        const float cT = std::exp(-2.0f * juce::MathConstants<float>::pi * toneFc / (float) sr);
        const float cL = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * g.dellow->load() / (float) sr);
        const double modD = (double) g.delmod->load() * 0.004 * sr;
        const float dlv = g.dellevel->load(), ret = dlv <= -39.9f ? 0.0f : juce::Decibels::decibelsToGain(dlv);
        const float d2r = g.del2rev->load();
        const bool inDel = sendDel.getMagnitude(0, total) > 0.0f || sendDel.getMagnitude(1, total) > 0.0f;
        if (inDel) delTail = (long) N;               // seguir leyendo la linea hasta que se vacie
        if (inDel || fb > 0.0f || delTail > 0) {
            delTail -= total;
            const float* il = sendDel.getReadPointer(0); const float* ir = sendDel.getReadPointer(1);
            auto rd = [N](const std::vector<float>& b, double pos) {
                while (pos < 0.0) pos += (double) N;
                long i0 = (long) pos; const float fr = (float) (pos - (double) i0);
                if (i0 >= N) i0 -= N;
                const long i1 = i0 + 1 < N ? i0 + 1 : 0;
                const float a = b[(size_t) i0], c = b[(size_t) i1];
                return a + (c - a) * fr;
            };
            for (int j = 0; j < total; ++j) {
                dCur += (Dt - dCur) * 0.0004;
                dModPh += 2.0 * juce::MathConstants<double>::pi * 0.45 / sr;
                if (dModPh > 2.0 * juce::MathConstants<double>::pi) dModPh -= 2.0 * juce::MathConstants<double>::pi;
                const double d = modD > 0.0 ? dCur + modD * (1.0 + std::sin(dModPh)) : dCur;
                const float ol = rd(dlL, (double) dlPos - d), orr = rd(dlR, (double) dlPos - d);
                float wl, wr;
                if (mode == 0) { wl = 0.5f * (il[j] + ir[j]) + fb * orr; wr = fb * ol; }
                else if (mode == 1) { wl = il[j] + fb * ol; wr = ir[j] + fb * orr; }
                else { wl = wr = 0.5f * (il[j] + ir[j]) + fb * 0.5f * (ol + orr); }
                // tono (LP) y corte de graves (HP) en lo que entra a la linea: cada repeticion se oscurece
                dTone[0] = wl + cT * (dTone[0] - wl); dTone[1] = wr + cT * (dTone[1] - wr);
                dLow[0] += cL * (dTone[0] - dLow[0]); dLow[1] += cL * (dTone[1] - dLow[1]);
                dlL[(size_t) dlPos] = juce::jlimit(-4.0f, 4.0f, dTone[0] - dLow[0]);
                dlR[(size_t) dlPos] = juce::jlimit(-4.0f, 4.0f, dTone[1] - dLow[1]);
                mainOut.addSample(0, j, ol * ret);
                mainOut.addSample(1, j, orr * ret);
                if (d2r > 0.0f) { sendRev.addSample(0, j, ol * ret * d2r); sendRev.addSample(1, j, orr * ret * d2r); }
                if (++dlPos >= N) dlPos = 0;
            }
        }
        // reverb: predelay, filtros de entrada y Freeverb
        {
            const long PN = (long) preL.size();
            const long pd = juce::jlimit(0L, PN - 2, (long) std::lround(g.revpre->load() * 0.001 * sr));
            const float cLo = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * g.revlow->load() / (float) sr);
            const float cHi = std::exp(-2.0f * juce::MathConstants<float>::pi * g.revhigh->load() / (float) sr);
            float* rl = sendRev.getWritePointer(0); float* rr = sendRev.getWritePointer(1);
            for (int j = 0; j < total; ++j) {
                preL[(size_t) prePos] = rl[j]; preR[(size_t) prePos] = rr[j];
                const long rp = (prePos - pd + PN) % PN;
                float xl = preL[(size_t) rp], xr = preR[(size_t) rp];
                prePos = (prePos + 1) % PN;
                rHigh[0] = xl + cHi * (rHigh[0] - xl); rHigh[1] = xr + cHi * (rHigh[1] - xr);
                rLow[0] += cLo * (rHigh[0] - rLow[0]); rLow[1] += cLo * (rHigh[1] - rLow[1]);
                rl[j] = rHigh[0] - rLow[0]; rr[j] = rHigh[1] - rLow[1];
            }
            juce::Reverb::Parameters rp;
            rp.roomSize = g.revsize->load(); rp.damping = g.revdamp->load(); rp.wetLevel = 1.0f; rp.dryLevel = 0.0f;
            rp.width = g.revwidth->load(); rp.freezeMode = g.revfreeze->load() > 0.5f ? 1.0f : 0.0f;
            reverb.setParameters(rp);
            reverb.processStereo(rl, rr, total);
            const float rlv = g.revlevel->load(), rg = rlv <= -39.9f ? 0.0f : juce::Decibels::decibelsToGain(rlv);
            mainOut.addFrom(0, 0, sendRev, 0, 0, total, rg);
            mainOut.addFrom(1, 0, sendRev, 1, 0, total, rg);
        }
    }

    // claqueta de la cuenta previa: suena aparte del monitor
    mainOut.addFrom(0, 0, tmpA, 0, 0, total);
    mainOut.addFrom(1, 0, tmpA, 0, 0, total);
}

// =====================================================================
// audio de los loops: leer, cargar, exportar, importar, bounce
// =====================================================================

bool LareiraProcessor::readLoopAudio(int loop, int part, juce::AudioBuffer<float>& out)
{
    const auto& U = this->part(loop, part);
    const auto v = U.view();
    if (!v.valid || v.length < 64) return false;
    out.setSize(2, (int) v.length);
    U.readRange(out.getWritePointer(0), out.getWritePointer(1), (long) v.length, 0, 1);
    return true;
}

static void resampleTo(std::vector<float>& x, double from, double to)
{
    if (from <= 0.0 || std::abs(from - to) < 0.5 || x.empty()) return;
    const double ratio = from / to;
    const int outN = (int) std::floor(x.size() / ratio);
    std::vector<float> y((size_t) outN);
    juce::WindowedSincInterpolator interp;
    interp.process(ratio, x.data(), y.data(), outN);
    x.swap(y);
}

void LareiraProcessor::applyPending()
{
    for (int i = 0; i < kNumLoops; ++i)
        for (int p = 0; p < kMaxParts; ++p) {
            auto& pa = pending[(size_t) i][(size_t) p];
            if (!pa.valid) continue;
            if (p >= numParts.load()) { pa = PendingAudio(); continue; }
            resampleTo(pa.L, pa.sr, sr);
            resampleTo(pa.R, pa.sr, sr);
            const long n = (long) juce::jmin(pa.L.size(), pa.R.size());
            if (p == activePart[(size_t) i]) {
                voices[(size_t) i].reset();
                for (auto& x : xvoices[(size_t) i]) x = XVoice();
            }
            part(i, p).loadAudio(pa.L.data(), pa.R.data(), n, pa.muted);
            nativeBpm[(size_t) i][(size_t) p] = pa.bpm;
            pa = PendingAudio();
        }
}

int LareiraProcessor::exportLoops(const juce::File& dir)
{
    dir.createDirectory();
    int count = 0;
    juce::WavAudioFormat wav;
    for (int i = 0; i < kNumLoops; ++i)
        for (int p = 0; p < numParts.load(); ++p) {
            juce::AudioBuffer<float> b;
            if (!readLoopAudio(i, p, b)) continue;
            juce::String name = "Lareira_loop" + juce::String(i + 1);
            if (numParts.load() > 1) name << "_" << juce::String::charToString((juce::juce_wchar) ('A' + p));
            auto f = dir.getChildFile(name + ".wav");
            f.deleteFile();
            std::unique_ptr<juce::OutputStream> os(f.createOutputStream().release());
            if (!os) continue;
            auto opts = juce::AudioFormatWriterOptions().withSampleRate(sr).withNumChannels(2).withBitsPerSample(24);
            if (auto w = wav.createWriterFor(os, opts)) { w->writeFromAudioSampleBuffer(b, 0, b.getNumSamples()); ++count; }
        }
    return count;
}

bool LareiraProcessor::importFile(int loop, const juce::File& file, juce::String& error)
{
    if (prepared) {
        juce::AudioFormatManager fm0;
        fm0.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r0(fm0.createReaderFor(file));
        if (!r0) { error = "Formato no reconocido"; return false; }
        requestJob(loop, JobFile, 0.0, 0.0, file.getFullPathName());
        return true;
    }
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(file));
    if (!r) { error = "Formato no reconocido"; return false; }
    const int n = (int) juce::jmin(r->lengthInSamples, (juce::int64) (r->sampleRate * 600.0));
    juce::AudioBuffer<float> b((int) juce::jmax(1u, r->numChannels), n);
    r->read(&b, 0, n, 0, true, true);
    auto& pa = pending[(size_t) loop][(size_t) activePart[(size_t) loop]];
    pa.L.assign(b.getReadPointer(0), b.getReadPointer(0) + n);
    const int rc = b.getNumChannels() > 1 ? 1 : 0;
    pa.R.assign(b.getReadPointer(rc), b.getReadPointer(rc) + n);
    pa.sr = r->sampleRate; pa.muted = false; pa.valid = true;
    if (prepared) { suspendProcessing(true); applyPending(); suspendProcessing(false); }
    return true;
}

bool LareiraProcessor::bounceMarked(juce::String& msg)
{
    // funde los loops marcados (boton TECLADO) en el primero de ellos
    std::vector<int> src;
    for (int i = 0; i < kNumLoops; ++i)
        if (lp[(size_t) i].kbd->load() > 0.5f && act(i).hasLoop()) src.push_back(i);
    if (src.size() < 2) { msg = "Bounce: marca (TECLADO) al menos dos loops con audio"; return false; }
    std::vector<juce::AudioBuffer<float>> bufs(src.size());
    long maxLen = 0;
    for (size_t k = 0; k < src.size(); ++k) {
        readLoopAudio(src[k], activePart[(size_t) src[k]], bufs[k]);
        maxLen = juce::jmax<long>(maxLen, bufs[k].getNumSamples());
    }
    std::vector<float> L((size_t) maxLen, 0.0f), R((size_t) maxLen, 0.0f);
    for (size_t k = 0; k < src.size(); ++k) {
        const float db = lp[(size_t) src[k]].level->load();
        const float gn = db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain(db);
        const long n = bufs[k].getNumSamples();
        if (n <= 0) continue;
        for (long j = 0; j < maxLen; ++j) {
            L[(size_t) j] += bufs[k].getSample(0, (int) (j % n)) * gn;
            R[(size_t) j] += bufs[k].getSample(1, (int) (j % n)) * gn;
        }
    }
    const int dst = src[0];
    suspendProcessing(true);
    act(dst).loadAudio(L.data(), R.data(), maxLen, false);
    for (size_t k = 1; k < src.size(); ++k) act(src[k]).command(CmdUndoAll);
    voices[(size_t) dst].reset();
    suspendProcessing(false);
    if (auto* prm = apvts.getParameter("level" + juce::String(dst + 1))) prm->setValueNotifyingHost(prm->convertTo0to1(0.0f));
    msg = "Bounce: " + juce::String((int) src.size()) + " loops fundidos en el looper " + juce::String(dst + 1);
    return true;
}

int LareiraProcessor::readWaveform(int loop, float* minMax, int numPoints)
{
    auto& L = act(loop);
    const float lenS = L.loopSecs();
    if (!L.hasLoop() || lenS <= 0.0f || sr <= 0.0) return 0;
    const unsigned long len = (unsigned long) (lenS * sr);
    float tmp[256];
    for (int p = 0; p < numPoints; ++p) {
        const unsigned long a = (unsigned long) ((double) p * len / numPoints);
        const unsigned long b = (unsigned long) ((double) (p + 1) * len / numPoints);
        const unsigned long cnt = juce::jmin<unsigned long>(256, b > a ? b - a : 1);
        const unsigned long got = L.readLoop(0, tmp, cnt, a);
        float mn = 0.0f, mx = 0.0f;
        for (unsigned long j = 0; j < got; ++j) { mn = juce::jmin(mn, tmp[j]); mx = juce::jmax(mx, tmp[j]); }
        minMax[2 * p] = mn; minMax[2 * p + 1] = mx;
    }
    return numPoints;
}

// =====================================================================
// trabajos en segundo plano: fijar tempo, recortar, multiplicar, dividir,
// deshacer, cargar ficheros y biblioteca. Se preparan en el loop de reserva
// y el hilo de audio los intercambia sin cortes.
// =====================================================================

void LareiraProcessor::requestJob(int loop, int type, double a, double b, const juce::String& path)
{
    {
        std::lock_guard<std::mutex> lk(jobMutex);
        guiJobs.push_back({ loop, type, a, b, path });
        jobsBusy[(size_t) loop] = jobsBusy[(size_t) loop].load() + 1;
    }
    status[(size_t) loop].fixing = true;
    jobCv.notify_all();
}

bool LareiraProcessor::hasBackup(int loop)
{
    std::lock_guard<std::mutex> lk(jobMutex);
    return backups[(size_t) loop].valid;
}

void LareiraProcessor::setLibraryFolder(const juce::File& dir)
{
    juce::Array<juce::File> files;
    if (dir.isDirectory())
        for (const auto& e : juce::RangedDirectoryIterator(dir, false, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"))
            files.add(e.getFile());
    struct Cmp { int compareElements(const juce::File& a, const juce::File& b) const { return a.getFileName().compareNatural(b.getFileName()); } } cmp;
    files.sort(cmp);
    std::lock_guard<std::mutex> lk(libMutex);
    libFolder = dir;
    libFiles = files;
}

juce::File LareiraProcessor::getLibraryFolder() { std::lock_guard<std::mutex> lk(libMutex); return libFolder; }
int LareiraProcessor::libraryCount() { std::lock_guard<std::mutex> lk(libMutex); return libFiles.size(); }
juce::String LareiraProcessor::libraryName(int loop) { std::lock_guard<std::mutex> lk(libMutex); return libNames[(size_t) loop]; }

void LareiraProcessor::storeScene(int which)
{
    const juce::SpinLock::ScopedLockType sl(sceneLock);
    auto& dst = which == 0 ? sceneA : sceneB;
    for (size_t k = 0; k < sceneParams.size(); ++k) dst[k] = sceneParams[k]->getValue();
    (which == 0 ? haveSceneA : haveSceneB) = true;
    lastXf = -1.0f;
}

void LareiraProcessor::applyScenes()
{
    if (!haveSceneA.load() || !haveSceneB.load()) return;
    const float xf = g.xfade->load();
    if (std::abs(xf - lastXf) < 0.002f) return;
    lastXf = xf;
    const juce::SpinLock::ScopedTryLockType sl(sceneLock);
    if (!sl.isLocked()) return;
    for (size_t k = 0; k < sceneParams.size(); ++k) {
        const float v = sceneA[k] + (sceneB[k] - sceneA[k]) * xf;
        if (std::abs(sceneParams[k]->getValue() - v) > 1e-4f) sceneParams[k]->setValueNotifyingHost(v);
    }
}

// cuantos tiempos tiene un loop: rejilla de tiempos que mejor coincide con los ataques
int LareiraProcessor::detectBeats(const std::vector<float>& x, double sr, int num)
{
    const int hop = 256;
    const long m = (long) x.size() / hop;
    if (m < 32) return 0;
    std::vector<float> e((size_t) m, 0.0f), o((size_t) m, 0.0f);
    for (long k = 0; k < m; ++k) {
        // energia en una ventana de 2048 muestras (varios periodos: sin rizado de tonos graves)
        double s = 0; const long c0 = k * hop - 896;
        for (int j = 0; j < 2048; ++j) { const long q = c0 + j; if (q < 0 || q >= (long) x.size()) continue; const float v = x[(size_t) q]; s += v * v; }
        e[(size_t) k] = (float) std::sqrt(s / 2048.0);
    }
    double mean = 0;
    for (long k = 1; k < m; ++k) { o[(size_t) k] = std::max(0.0f, e[(size_t) k] - e[(size_t) (k - 1)]); mean += o[(size_t) k]; }
    mean /= (double) m;
    if (mean <= 1e-9) return 0;
    const float eMax = *std::max_element(e.begin(), e.end());
    const double thr = std::max(3.0 * mean, 0.08 * (double) eMax);
    const double dur = (double) x.size() / sr;
    int best = 0; double bestScore = 0.0;
    for (int b = 1; b <= 64; ++b) {
        const double bpm = b * 60.0 / dur;
        if (bpm < 70.0 || bpm > 180.0) continue;
        double sc = 0; int hits = 0;
        for (int t = 0; t < b; ++t) {
            const long c = (long) std::llround((double) t * m / b);
            float mx = 0; for (long d = -2; d <= 2; ++d) { const long q = ((c + d) % m + m) % m; mx = std::max(mx, o[(size_t) q]); }
            sc += mx;
            if (mx > thr) ++hits;
        }
        if (hits * 2 < b) continue;           // la rejilla debe caer en ataques en al menos la mitad de los tiempos
        sc = sc / b / mean;
        if (b % num == 0) sc *= 1.05;           // preferir compases completos
        if (sc > bestScore * 1.02) { bestScore = sc; best = b; }
    }
    return bestScore > 2.0 ? best : 0;
}

bool LareiraProcessor::readFileFitted(const juce::File& f, std::vector<float>& L, std::vector<float>& R)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(f));
    if (!r) return false;
    const int n = (int) juce::jmin(r->lengthInSamples, (juce::int64) (r->sampleRate * 600.0));
    if (n < 64) return false;
    juce::AudioBuffer<float> b((int) juce::jmax(1u, r->numChannels), n);
    r->read(&b, 0, n, 0, true, true);
    L.assign(b.getReadPointer(0), b.getReadPointer(0) + n);
    const int rc = b.getNumChannels() > 1 ? 1 : 0;
    R.assign(b.getReadPointer(rc), b.getReadPointer(rc) + n);
    resampleTo(L, r->sampleRate, sr);
    resampleTo(R, r->sampleRate, sr);
    if (g.fitimport->load() > 0.5f) {
        // ajustar a un numero entero de compases al tempo actual (conserva el tono)
        const double bpm = curBpmA.load();
        const int num = juce::jmax(1, curNum);
        const double barSamples = 60.0 / bpm * num * sr;
        // tempo del fichero: numero de tiempos detectado por los ataques; si no, compases enteros
        std::vector<float> mono(L.size());
        for (size_t k = 0; k < L.size(); ++k) mono[k] = 0.5f * (L[k] + R[k]);
        const int beats = detectBeats(mono, sr, num);
        const double bars = juce::jmax(1.0, std::round((double) L.size() / barSamples));
        const long target = beats > 0 ? (long) std::llround(beats * 60.0 / bpm * sr) : (long) std::llround(bars * barSamples);
        if (std::abs(target - (long) L.size()) > 2) {
            std::vector<float> oL, oR;
            if (stretchOffline(L.data(), R.data(), (long) L.size(), target, sr, false, oL, oR)) { L.swap(oL); R.swap(oR); }
        }
    }
    return true;
}

bool LareiraProcessor::loadIntoSpare(int i, int p, const std::vector<float>& L, const std::vector<float>& R,
                                       double bpm, int mode, double offset, bool backup)
{
    const long n = (long) juce::jmin(L.size(), R.size());
    if (n < 64) return false;
    if ((double) n > (double) partSecs * sr - 2.0 * maxBlock) { postMsg(i, 3); return false; }
    auto& sw = swaps[(size_t) i];
    if (backup) {
        juce::AudioBuffer<float> cur;
        const bool ok = readLoopAudio(i, p, cur);
        std::lock_guard<std::mutex> lk(jobMutex);
        auto& b = backups[(size_t) i];
        if (ok) {
            b.L.assign(cur.getReadPointer(0), cur.getReadPointer(0) + cur.getNumSamples());
            b.R.assign(cur.getReadPointer(1), cur.getReadPointer(1) + cur.getNumSamples());
            b.bpm = nativeBpm[(size_t) i][(size_t) p]; b.part = p; b.valid = true;
        } else b.valid = false;
    }
    // la cache puede estar copiando todavia el loop de reserva (era el activo)
    for (int k = 0; k < 2000 && (banks[(size_t) i].reading.load() == spare[(size_t) i] || virtBusy[(size_t) i].load() == spare[(size_t) i]); ++k)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    {
        std::lock_guard<std::mutex> lk(loadMutex);
        if (!prepared) return false;
        spare[(size_t) i]->loadAudio(L.data(), R.data(), n, false);
    }
    juce::AudioBuffer<float> cur;
    sw.oldLen = (long) act(i).view().length;
    sw.part = p; sw.newLen = n; sw.bpm = bpm; sw.mode = mode; sw.offset = offset;
    sw.state = 2;
    return true;
}

void LareiraProcessor::doSwap(int i)
{
    auto& sw = swaps[(size_t) i];
    auto& v = vp[(size_t) i];
    const int ap = activePart[(size_t) i];
    if (sw.part != ap) { sw.state = 0; return; }       // cambiaron de parte: se descarta
    const auto Vold = act(i).view();
    const double oldPos = v.virt ? v.q : (Vold.valid ? Vold.pos : 0.0);
    const double oldLen = Vold.valid ? (double) Vold.length : 0.0;
    const bool wasSilent = !Vold.valid || tr[(size_t) i].stopped || Vold.state == StMuted || Vold.state == StOffMuted;
    // fundido desde el loop viejo: si sonaba estirado, la via virtual sigue sonando mientras se funde
    const bool ramp = v.virt || v.w > 0.0f;
    if (ramp) v.fOut = v.virt ? (double) status[(size_t) i].factor.load() : v.fOut;
    else if (Vold.valid) { v.xfPos = oldPos; v.xfDir = Vold.rate < 0.0f ? -1 : 1; v.xfLeft = (long) (0.010 * sr); xfUnit[(size_t) i] = &act(i); }
    std::swap(slots[(size_t) i][(size_t) ap], spare[(size_t) i]);
    auto& NU = act(i);
    banks[(size_t) i].unit = &NU;
    double np = 0.0;
    const double nl = (double) sw.newLen;
    if (sw.mode == 0 && oldLen > 0) np = oldPos * nl / oldLen;
    else if (sw.mode == 1) np = oldPos - sw.offset;
    if (nl > 0) { np = std::fmod(np, nl); if (np < 0) np += nl; }
    NU.seek(np);
    if (Vold.valid && Vold.rate < 0.0f) NU.command(CmdReverse);
    if (sw.mode == 3 || !Vold.valid) { tr[(size_t) i].stopped = false; tr[(size_t) i].gain = tr[(size_t) i].target = 1.0f; }
    else if (wasSilent) NU.command(CmdMuteOn);
    nativeBpm[(size_t) i][(size_t) ap] = sw.bpm;
    if (sw.mode >= 2) v.slipApplied = 0.0;
    v.virt = false;
    if (!ramp) { v.w = 0.0f; v.q = np; }
    voices[(size_t) i].reset();
    for (auto& x : xvoices[(size_t) i]) x = XVoice();
    for (auto& t : tapes[(size_t) i]) t.active = false;
    ++editVersion[(size_t) i];
    status[(size_t) i].loopVersion = status[(size_t) i].loopVersion + 1;
    if (v.pendingCmd >= 0) { NU.command(v.pendingCmd); v.pendingCmd = -1; }
    sw.state = 0;
    postMsg(i, 4);
}

void LareiraProcessor::runJob(const GuiJob& j)
{
    const int i = j.loop;
    if (!prepared || i < 0 || i >= kNumLoops) return;
    if (swaps[(size_t) i].state.load() != 0) { postMsg(i, 8); return; }
    const int p = activePart[(size_t) i];
    std::vector<float> L, R;
    auto current = [&](std::vector<float>& a, std::vector<float>& b) {
        juce::AudioBuffer<float> buf;
        if (!readLoopAudio(i, p, buf)) return false;
        a.assign(buf.getReadPointer(0), buf.getReadPointer(0) + buf.getNumSamples());
        b.assign(buf.getReadPointer(1), buf.getReadPointer(1) + buf.getNumSamples());
        return true;
    };
    const double nb = nativeBpm[(size_t) i][(size_t) p];
    switch (j.type) {
        case JobFix: {
            const double tf = tempoFactor(i);
            if (std::abs(tf - 1.0) < 1e-4 || !current(L, R)) { status[(size_t) i].fixing = false; return; }
            const long target = (long) std::llround((double) L.size() / tf);
            std::vector<float> oL, oR;
            if (!stretchOffline(L.data(), R.data(), (long) L.size(), target, sr, true, oL, oR)) return;
            loadIntoSpare(i, p, oL, oR, curBpmA.load(), 0, 0.0, false);
            break;
        }
        case JobTrim: {
            if (!current(L, R)) return;
            const long n = (long) L.size();
            const long a = juce::jlimit(0L, n - 64, (long) std::llround(j.a * sr));
            const long b = juce::jlimit(0L, n - a - 64, (long) std::llround(j.b * sr));
            if (a == 0 && b == 0) return;
            std::vector<float> oL(L.begin() + a, L.begin() + (n - b)), oR(R.begin() + a, R.begin() + (n - b));
            // fundidos cortos en los cortes
            const long fd = juce::jmin<long>((long) (0.003 * sr), (long) oL.size() / 4);
            for (long k = 0; k < fd; ++k) {
                const float gIn = (float) k / (float) fd;
                oL[(size_t) k] *= gIn; oR[(size_t) k] *= gIn;
                oL[oL.size() - 1 - (size_t) k] *= gIn; oR[oR.size() - 1 - (size_t) k] *= gIn;
            }
            loadIntoSpare(i, p, oL, oR, nb, 1, (double) a, true);
            trimA[(size_t) i] = 0.0f; trimB[(size_t) i] = 0.0f;
            break;
        }
        case JobMul: {
            if (!current(L, R)) return;
            const int k = juce::jlimit(2, 8, (int) j.a);
            std::vector<float> oL, oR;
            oL.reserve(L.size() * (size_t) k); oR.reserve(R.size() * (size_t) k);
            for (int r = 0; r < k; ++r) { oL.insert(oL.end(), L.begin(), L.end()); oR.insert(oR.end(), R.begin(), R.end()); }
            loadIntoSpare(i, p, oL, oR, nb, 1, 0.0, true);
            break;
        }
        case JobDiv: {
            if (!current(L, R)) return;
            const int k = juce::jlimit(2, 8, (int) j.a);
            const size_t m = L.size() / (size_t) k;
            if (m < 64) return;
            std::vector<float> oL(L.begin(), L.begin() + (long) m), oR(R.begin(), R.begin() + (long) m);
            loadIntoSpare(i, p, oL, oR, nb, 1, 0.0, true);
            break;
        }
        case JobUndo: {
            Backup b;
            {
                std::lock_guard<std::mutex> lk(jobMutex);
                b = backups[(size_t) i];
            }
            if (!b.valid || b.part != p) { postMsg(i, 5); status[(size_t) i].fixing = false; return; }
            // deshacer guarda lo actual: se puede rehacer pulsando otra vez
            loadIntoSpare(i, p, b.L, b.R, b.bpm, 1, 0.0, true);
            break;
        }
        case JobFile: case JobLib: {
            juce::File f(j.path);
            if (!readFileFitted(f, L, R)) { postMsg(i, 7); status[(size_t) i].fixing = false; return; }
            const auto V = act(i).view();
            const bool sounding = V.valid && !tr[(size_t) i].stopped && (V.state == StPlaying || V.state == StOverdubbing);
            if (loadIntoSpare(i, p, L, R, curBpmA.load(), sounding ? 2 : 3, 0.0, true)) {
                std::lock_guard<std::mutex> lk(libMutex);
                libNames[(size_t) i] = f.getFileNameWithoutExtension();
            }
            break;
        }
        default: break;
    }
}

void LareiraProcessor::jobRun()
{
    while (!jobQuit.load()) {
        std::vector<GuiJob> todo;
        {
            std::unique_lock<std::mutex> lk(jobMutex);
            jobCv.wait_for(lk, std::chrono::milliseconds(10));
            todo.swap(guiJobs);
        }
        if (jobQuit.load()) break;
        for (int i = 0; i < kNumLoops; ++i) {
            const int r = rtJob[(size_t) i].exchange(0);
            if (r == JobFix) { todo.push_back({ i, JobFix, 0, 0, {} }); jobsBusy[(size_t) i] = jobsBusy[(size_t) i].load() + 1; }
            else if (r >= 16) { todo.push_back({ i, r / 16, (double) (r % 16), 0, {} }); jobsBusy[(size_t) i] = jobsBusy[(size_t) i].load() + 1; }
            const int lr = libReq[(size_t) i].exchange(-100);
            if (lr != -100) {
                juce::File f; int idx = -1;
                {
                    std::lock_guard<std::mutex> lk(libMutex);
                    const int cnt = libFiles.size();
                    if (cnt > 0) {
                        const int curI = status[(size_t) i].libIndex.load();
                        if (lr == -2) idx = (curI + 1) % cnt;
                        else if (lr == -3) idx = curI <= 0 ? cnt - 1 : curI - 1;
                        else if (lr >= 0) idx = lr < cnt ? lr : -1;
                        if (idx >= 0) f = libFiles[idx];
                    }
                }
                if (idx >= 0) { status[(size_t) i].libIndex = idx; todo.push_back({ i, JobLib, 0, 0, f.getFullPathName() }); jobsBusy[(size_t) i] = jobsBusy[(size_t) i].load() + 1; }
                else postMsg(i, 6);
            }
        }
        for (auto& j : todo) {
            if (jobQuit.load()) break;
            runJob(j);
        }
        {
            std::lock_guard<std::mutex> lk(jobMutex);
            for (auto& j : todo) jobsBusy[(size_t) j.loop] = juce::jmax(0, jobsBusy[(size_t) j.loop].load() - 1);
        }
    }
}

// =====================================================================
// v0.7: grabadores de gestos, recalls, p-locks
// =====================================================================


void LareiraProcessor::parameterValueChanged(int index, float newValue)
{
    if (index < 0 || index >= (int) recordable.size() || !recordable[(size_t) index] || !patAny.load()) return;
    if (std::this_thread::get_id() == audioThread) {
        if (applyingPattern || captureDepth > 0) return;
        capture(0, index, newValue);
        return;
    }
    const juce::SpinLock::ScopedLockType sl(capLock);
    // el mismo parametro movido varias veces antes de que lo recoja el audio: vale el ultimo
    for (int k = capN - 1; k >= 0 && k >= capN - 8; --k)
        if (capQueue[(size_t) k].kind == 0 && capQueue[(size_t) k].id == index) { capQueue[(size_t) k].val = newValue; return; }
    if (capN < (int) capQueue.size()) capQueue[(size_t) capN++] = { 0, index, newValue };
}

void LareiraProcessor::patInsert(Pattern& P, const PatEv& e)
{
    if (P.n >= kPatEvents) return;
    int idx = P.n;
    while (idx > 0 && P.ev[(size_t) (idx - 1)].t > e.t) --idx;
    for (int k = P.n; k > idx; --k) P.ev[(size_t) k] = P.ev[(size_t) (k - 1)];
    P.ev[(size_t) idx] = e;
    ++P.n;
    if (P.state == 3 && idx >= P.next) P.next = idx + 1;      // ya ha pasado en esta vuelta
    else if (P.state == 3 && idx < P.next) ++P.next;
}

void LareiraProcessor::capture(int kind, int id, float val)
{
    for (auto& P : pats) {
        if (P.state == 1) { P.state = 2; P.t0 = sampleClock; P.n = 0; P.next = 0; patInsert(P, { 0, kind, id, val }); }
        else if (P.state == 2) patInsert(P, { sampleClock - P.t0, kind, id, val });
        else if (P.state == 3 && P.overdub && P.len > 0) patInsert(P, { P.pos, kind, id, val });
    }
}

void LareiraProcessor::patFire(const PatEv& e)
{
    NoCapture nc(applyingPattern);
    if (e.kind == 0) {
        auto ps = getParameters();
        if (e.id >= 0 && e.id < ps.size()) ps[e.id]->setValueNotifyingHost(e.val);
    } else {
        const bool on = e.kind == 1;
        if (e.id >= 1000) doGlobal(e.id, on);
        else doActionRouted(e.id / 64, e.id % 64, on);
    }
}

void LareiraProcessor::patPress(int k, bool on)
{
    auto& P = pats[(size_t) k];
    if (on) { P.downAt = sampleClock; return; }
    const long long held = P.downAt >= 0 ? sampleClock - P.downAt : 0;
    P.downAt = -1;
    if (held > (long long) (kLongPress * sr)) { P.n = 0; P.next = 0; P.overdub = false; P.len = 0; P.pos = 0; P.state = 1; return; }
    const bool dbl = sampleClock - P.lastTap < (long long) (0.4 * sr);
    P.lastTap = sampleClock;
    if (dbl && P.tapFrom == 3 && P.state == 4) { P.state = 3; P.overdub = true; P.tapFrom = 0; return; }   // doble toque: overdub
    P.tapFrom = P.state;
    switch (P.state) {
        case 0: P.state = 1; P.n = 0; P.overdub = false; break;
        case 1: P.state = 0; break;
        case 2: {
            if (P.n == 0) { P.state = 0; break; }
            const long long elapsed = sampleClock - P.t0;
            long long len = juce::jmax<long long>((long long) (0.05 * sr), elapsed);
            if ((int) g.patquant->load() == 1) {
                const double bar = curNum * 60.0 / juce::jmax(20.0, curBpm) * sr;
                len = (long long) std::llround(juce::jmax(1.0, std::round((double) len / bar)) * bar);
            }
            int keep = 0; while (keep < P.n && P.ev[(size_t) keep].t < len) ++keep;
            P.n = keep;
            P.len = len;
            P.pos = elapsed % len;
            P.next = 0; while (P.next < P.n && P.ev[(size_t) P.next].t < P.pos) ++P.next;
            P.state = 3; P.overdub = false;
            break;
        }
        case 3: if (P.overdub) { P.overdub = false; P.tapFrom = 0; } else P.state = 4; break;
        case 4: P.state = 3; P.pos = 0; P.next = 0; break;
        default: break;
    }
}

void LareiraProcessor::slotTick()
{
    const double need = kLongPress * sr;
    for (int k = 0; k < kNumRecalls; ++k) {
        auto& P = recPress[(size_t) k];
        if (P.downAt < 0) { recallHold[(size_t) k] = 0.0f; continue; }
        const double h = (double) (sampleClock - P.downAt);
        recallHold[(size_t) k] = (float) juce::jlimit(0.0, 1.0, h / need);
        if (!P.saved && h >= need) { recallStore(k); P.saved = true; ++slotFlash[(size_t) k]; }
    }
    for (int k = 0; k < kNumMemories; ++k) {
        auto& P = memPress[(size_t) k];
        if (P.downAt < 0) { memHold[(size_t) k] = 0.0f; continue; }
        const double h = (double) (sampleClock - P.downAt);
        memHold[(size_t) k] = (float) juce::jlimit(0.0, 1.0, h / need);
        if (!P.saved && h >= need) { memStore(k); P.saved = true; ++slotFlash[(size_t) (kNumRecalls + k)]; }
    }
    for (int k = 0; k < kNumPatterns; ++k) {
        const auto& P = pats[(size_t) k];
        patHold[(size_t) k] = P.downAt < 0 ? 0.0f : (float) juce::jlimit(0.0, 1.0, (double) (sampleClock - P.downAt) / need);
    }
}

long long LareiraProcessor::patNextDelta() const
{
    long long best = LLONG_MAX;
    for (const auto& P : pats) {
        if (P.state != 3 || P.len <= 0) continue;
        const long long d = P.next < P.n ? P.ev[(size_t) P.next].t - P.pos : P.len - P.pos;
        best = juce::jmin(best, juce::jmax<long long>(1, d));
    }
    return best;
}

void LareiraProcessor::patAdvance(int n)
{
    for (auto& P : pats) {
        if (P.state != 3 || P.len <= 0) continue;
        P.pos += n;
        if (P.pos >= P.len) { P.pos %= P.len; P.next = 0; }
    }
}

void LareiraProcessor::patStatusUpdate()
{
    bool any = false;
    for (int k = 0; k < kNumPatterns; ++k) {
        const auto& P = pats[(size_t) k];
        auto& S = patStat[(size_t) k];
        S.state = P.state; S.overdub = P.overdub; S.events = P.n;
        S.progress = P.state == 3 && P.len > 0 ? (float) ((double) P.pos / (double) P.len)
                   : (P.state == 2 ? (float) ((sampleClock - P.t0) / sr) : 0.0f);
        if (P.state == 1 || P.state == 2 || (P.state == 3 && P.overdub)) any = true;
    }
    patAny = any;
}

void LareiraProcessor::recallStore(int k)
{
    auto& R = recalls[(size_t) k];
    for (int i = 0; i < kNumLoops; ++i) {
        auto& l = R.l[(size_t) i];
        const auto V = act(i).view();
        l.has = act(i).hasLoop() && V.valid && V.length > 0;
        if (!l.has) continue;
        const double pos = vp[(size_t) i].virt ? vp[(size_t) i].q : V.pos;
        l.frac = std::fmod(pos, (double) V.length) / (double) V.length;
        l.stopped = tr[(size_t) i].stopped || V.state == StMuted || V.state == StPaused;
        l.rev = V.rate < 0.0f;
        const auto& L = lp[(size_t) i];
        l.speed = L.speed->load(); l.wpos = L.wpos->load(); l.wlen = L.wlen->load(); l.level = L.level->load();
    }
    R.full = true;
    recallFull[(size_t) k] = true;
}

void LareiraProcessor::recallApply(int k)
{
    const auto& R = recalls[(size_t) k];
    if (!R.full) return;
    for (int i = 0; i < kNumLoops; ++i) {
        const auto& l = R.l[(size_t) i];
        if (!l.has || !act(i).hasLoop()) continue;
        const auto V = act(i).view();
        if (!V.valid || V.length == 0) continue;
        setLoopParam(i, "speed", l.speed); setLoopParam(i, "wpos", l.wpos);
        setLoopParam(i, "wlen", l.wlen); setLoopParam(i, "level", l.level);
        if ((V.rate < 0.0f) != l.rev) act(i).command(CmdReverse);
        jumpTo(i, l.frac * (double) V.length);
        const bool playing = !tr[(size_t) i].stopped && V.state != StMuted && V.state != StPaused && V.state != StOffMuted;
        if (l.stopped && playing) startStop(i, false, true);
        else if (!l.stopped && !playing) { suppressRestart = true; startStop(i, true, true); suppressRestart = false; }
    }
}

void LareiraProcessor::memStore(int k)
{
    auto& M = mems[(size_t) k];
    auto ps = getParameters();
    if (M.vals.size() != (size_t) ps.size()) return;      // reservado en el constructor
    for (int x = 0; x < ps.size(); ++x) M.vals[(size_t) x] = ps[x]->getValue();
    for (int i = 0; i < kNumLoops; ++i)
        for (int s = 0; s < 16; ++s) {
            M.st[(size_t) i][(size_t) s] = steps[(size_t) i][(size_t) s].load();
            M.sl[(size_t) i][(size_t) s] = stepSlice[(size_t) i][(size_t) s].load();
            M.sp[(size_t) i][(size_t) s] = stepPan[(size_t) i][(size_t) s].load();
            M.sv[(size_t) i][(size_t) s] = stepLvl[(size_t) i][(size_t) s].load();
        }
    M.full = true;
    memFull[(size_t) k] = true;
}

void LareiraProcessor::memApply(int k)
{
    const auto& M = mems[(size_t) k];
    if (!M.full) return;
    auto ps = getParameters();
    for (int x = 0; x < ps.size() && x < (int) M.vals.size(); ++x)
        if (!memSkip[(size_t) x] && std::abs(ps[x]->getValue() - M.vals[(size_t) x]) > 1e-6f) ps[x]->setValueNotifyingHost(M.vals[(size_t) x]);
    for (int i = 0; i < kNumLoops; ++i)
        for (int s = 0; s < 16; ++s) {
            steps[(size_t) i][(size_t) s] = M.st[(size_t) i][(size_t) s];
            stepSlice[(size_t) i][(size_t) s] = M.sl[(size_t) i][(size_t) s];
            stepPan[(size_t) i][(size_t) s] = M.sp[(size_t) i][(size_t) s];
            stepLvl[(size_t) i][(size_t) s] = M.sv[(size_t) i][(size_t) s];
        }
}

int LareiraProcessor::stepLaneValue(int loop, int lane, int step) const
{
    const auto i = (size_t) juce::jlimit(0, kNumLoops - 1, loop);
    const auto k = (size_t) juce::jlimit(0, 15, step);
    switch (lane) {
        case 1: return stepSlice[i][k].load();
        case 2: return stepPan[i][k].load();
        case 3: return stepLvl[i][k].load();
        default: return steps[i][k].load();
    }
}

void LareiraProcessor::editStepLane(int loop, int lane, int step, int delta, bool clear)
{
    const auto i = (size_t) juce::jlimit(0, kNumLoops - 1, loop);
    const auto k = (size_t) juce::jlimit(0, 15, step);
    switch (lane) {
        case 0: { const int n = (int) StStepCount; steps[i][k] = clear ? 0 : ((steps[i][k].load() + delta) % n + n) % n; break; }
        case 1: { const int v = stepSlice[i][k].load(); stepSlice[i][k] = clear ? -1 : (((v + 1 + delta) % 17 + 17) % 17) - 1; break; }
        case 2: { const int v = stepPan[i][k].load(); stepPan[i][k] = clear ? -999 : juce::jlimit(-100, 100, (v == -999 ? 0 : v) + (v == -999 ? 0 : delta * 10)); break; }
        case 3: { const int v = stepLvl[i][k].load(); stepLvl[i][k] = clear ? -1 : juce::jlimit(0, 100, (v < 0 ? 100 : v) + (v < 0 ? 0 : delta * 10)); break; }
        default: break;
    }
}

void LareiraProcessor::setStepLane(int loop, int lane, int step, float norm)
{
    const auto i = (size_t) juce::jlimit(0, kNumLoops - 1, loop);
    const auto k = (size_t) juce::jlimit(0, 15, step);
    norm = juce::jlimit(0.0f, 1.0f, norm);
    switch (lane) {
        case 0: steps[i][k] = juce::roundToInt(norm * (float) (StStepCount - 1)); break;
        case 1: stepSlice[i][k] = juce::roundToInt(norm * 16.0f) - 1; break;
        case 2: stepPan[i][k] = juce::roundToInt(norm * 200.0f) - 100; break;
        case 3: stepLvl[i][k] = juce::roundToInt(norm * 100.0f); break;
        default: break;
    }
}

juce::String LareiraProcessor::stepLaneText(int lane, int v)
{
    switch (lane) {
        case 0: return stepFxShort(juce::jlimit(0, (int) StStepCount - 1, v));
        case 1: return v < 0 ? juce::String("-") : juce::String(v + 1);
        case 2: return v == -999 ? juce::String("-") : (v == 0 ? juce::String("C") : (v < 0 ? "L" + juce::String(-v) : "R" + juce::String(v)));
        case 3: return v < 0 ? juce::String("-") : juce::String(v) + "%";
        default: return {};
    }
}

// =====================================================================
// MIDI learn: descripciones
// =====================================================================

juce::String LareiraProcessor::describeTarget(int t) const
{
    static const char* names[] = { "REC", "OVR", "MULT", "INS", "RPL", "REV", "MUTE", "UNDO", "REDO", "ONCE", "TRIG", "SUB",
        "CLEAR", "PAUSA", "Transp. 0", "PLAY/STOP", "SEQ REC", "SEQ ON/OFF", "STUTTER", "SCRAMBLE", "TAPE STOP",
        "Parte siguiente", "Marcar", "Seleccionar", "Parte A", "Parte B", "Parte C", "Parte D",
        "GATE", "Medio tiempo", "Doble tiempo", "Fijar tempo", "Slip -1/8", "Slip +1/8", "Slip 0",
        "x2", "x3", "x4", "/2", "/4", "Deshacer edicion", "Biblioteca: siguiente", "Biblioteca: anterior",
        "Boton unico", "REC sostenido", "OVR sostenido", "MUTE sostenido", "REV sostenido", "RPL sostenido", "Medio tiempo sostenido",
        "Vinyl flick", "Congelar (mantener)", "Pasos on/off",
        "REC CUE", "Borrar pasos", "Pasos al azar", "Reiniciar (resync)", "Aplicar recorte", "Borrar p-locks",
        "Reset de parametros" };
    static_assert(sizeof(names) / sizeof(names[0]) == AcLoopCount, "faltan nombres de acciones");
    if (t <= -10) {
        auto params = const_cast<LareiraProcessor*>(this)->getParameters();
        const int idx = -10 - t;
        return idx < params.size() ? params[idx]->getName(40) : juce::String("?");
    }
    if (t >= kTgtTrimBase) {
        const int r = t - kTgtTrimBase;
        return juce::String((r % 2) == 0 ? "Recorte inicio" : "Recorte final") + " looper " + juce::String(r / 2 + 1);
    }
    if (t >= kTgtStepBase) {
        static const char* lanes[] = { "tipo", "slice", "pan", "nivel" };
        const int r = t - kTgtStepBase;
        return "Paso " + juce::String(r % 16 + 1) + " (" + lanes[(r % 64) / 16] + ") looper " + juce::String(r / 64 + 1);
    }
    if (t >= 1000) {
        static const char* gn[] = { "ALL START/STOP", "BOUNCE", "Marcar todos", "Parte A (todos)", "Parte B (todos)", "Parte C (todos)", "Parte D (todos)", "Metronomo",
            "Guardar escena A", "Guardar escena B", "Escena A", "Escena B" };
        if (t >= AgPat1 && t <= AgPatLast) return "Gesto " + juce::String(t - AgPat1 + 1);
        if (t >= AgRecall1 && t <= AgRecallLast) return "Recall " + juce::String(t - AgRecall1 + 1);
        if (t >= AgMem1 && t <= AgMemLast) return "Memoria " + juce::String(t - AgMem1 + 1);
        if (t == AgMemClear) return "Borrar memorias";
        if (t == AgRecallShift) return "GUARDAR (mantener)";
        if (t == AgRecallClear) return "Borrar recalls";
        if (t == AgPatStopAll) return "Parar todos los gestos";
        if (t == AgResyncAll) return "Reiniciar todos (resync)";
        if (t >= AgPatClr1 && t <= AgPatClrLast) return "Vaciar gesto " + juce::String(t - AgPatClr1 + 1);
        if (t >= AgRecClr1 && t <= AgRecClrLast) return "Vaciar recall " + juce::String(t - AgRecClr1 + 1);
        if (t >= AgMemClr1 && t <= AgMemClrLast) return "Vaciar memoria " + juce::String(t - AgMemClr1 + 1);
        return gn[juce::jlimit(0, 11, t - 1000)];
    }
    return juce::String(names[juce::jlimit(0, (int) AcLoopCount - 1, t % 64)]) + " looper " + juce::String(t / 64 + 1);
}

juce::String LareiraProcessor::describeMap(const MidiMap& m) const
{
    juce::String src = m.type == 1 ? "Nota " + noteName(m.num) : "CC " + juce::String(m.num);
    return src + " ch" + juce::String(m.chan) + " -> " + describeTarget(m.target);
}

std::vector<MidiMap> LareiraProcessor::getMaps() const
{
    std::vector<MidiMap> v;
    const int n = mapCount.load();
    for (int x = 0; x < n; ++x) v.push_back(maps[(size_t) x]);
    return v;
}

// mapas a XML: los parametros se guardan por su ID (no por indice), asi el mapa
// sigue valiendo aunque cambie la lista de parametros entre versiones
std::unique_ptr<juce::XmlElement> LareiraProcessor::mapsToXml() const
{
    auto mx = std::make_unique<juce::XmlElement>("MIDIMAP");
    mx->setAttribute("version", 2);
    auto params = const_cast<LareiraProcessor*>(this)->getParameters();
    for (auto& m : getMaps()) {
        auto* e = mx->createNewChildElement("MAP");
        e->setAttribute("type", m.type); e->setAttribute("chan", m.chan);
        e->setAttribute("num", m.num); e->setAttribute("target", m.target);
        if (m.target <= -10) {
            const int idx = -10 - m.target;
            if (idx < params.size())
                if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(params[idx])) e->setAttribute("param", w->paramID);
        }
        e->setAttribute("desc", describeTarget(m.target));
    }
    return mx;
}

int LareiraProcessor::mapsFromXml(const juce::XmlElement& mx)
{
    auto params = getParameters();
    std::vector<MidiMap> v;
    for (auto* e : mx.getChildIterator()) {
        if (!e->hasTagName("MAP")) continue;
        MidiMap m;
        m.type = e->getIntAttribute("type"); m.chan = e->getIntAttribute("chan");
        m.num = e->getIntAttribute("num"); m.target = e->getIntAttribute("target", -1);
        if (e->hasAttribute("param")) {
            const auto id = e->getStringAttribute("param");
            m.target = -1;
            for (int k = 0; k < params.size(); ++k)
                if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(params[k]))
                    if (w->paramID == id) { m.target = -10 - k; break; }
        }
        if (m.target == -1 || (m.type != 1 && m.type != 2)) continue;
        if ((int) v.size() >= (int) maps.size()) break;
        v.push_back(m);
    }
    {
        const juce::SpinLock::ScopedLockType sl(mapLock);
        for (size_t k = 0; k < v.size(); ++k) maps[k] = v[k];
        mapCount = (int) v.size();
    }
    learnVersion = learnVersion + 1;
    return (int) v.size();
}

bool LareiraProcessor::saveMidiMap(const juce::File& f) const
{
    auto x = mapsToXml();
    x->setAttribute("plugin", "Lareira");
    return x->writeTo(f);
}

bool LareiraProcessor::loadMidiMap(const juce::File& f, juce::String& err)
{
    auto x = juce::parseXML(f);
    if (x == nullptr || !x->hasTagName("MIDIMAP")) { err = "no es un mapa MIDI de Lareira"; return false; }
    mapsFromXml(*x);
    return true;
}

void LareiraProcessor::clearMaps()
{
    const juce::SpinLock::ScopedLockType sl(mapLock);
    mapCount = 0;
    learnVersion = learnVersion + 1;
}

// =====================================================================
// estado: "FRLP" v2 | xml (parametros + mapa MIDI) | partes con FLAC
// =====================================================================

void LareiraProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::MemoryOutputStream mo(destData, false);
    mo.writeInt(0x4152524c);
    mo.writeInt(2);
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    xml->addChildElement(mapsToXml().release());
    // secuencias
    auto* sx = xml->createNewChildElement("SEQS");
    for (int i = 0; i < kNumLoops; ++i) {
        auto* e = sx->createNewChildElement("SEQ");
        const auto& s = seqs[(size_t) i];
        juce::String steps;
        for (int x = 0; x < s.len; ++x) {
            if (x) steps << ";";
            for (int c = 0; c < s.stepN[x]; ++c) { if (c) steps << ","; steps << s.step[x][c]; }
        }
        e->setAttribute("steps", steps); e->setAttribute("on", s.on);
    }
    auto* tx = xml->createNewChildElement("TEMPOS");
    for (int i = 0; i < kNumLoops; ++i)
        for (int p = 0; p < kMaxParts; ++p)
            tx->setAttribute("t" + juce::String(i) + "_" + juce::String(p), nativeBpm[(size_t) i][(size_t) p]);
    xml->setAttribute("libfolder", getLibraryFolder().getFullPathName());
    xml->setAttribute("clockdev", clockOut.deviceId());
    xml->setAttribute("uiscale", (double) editorScale.load());
    {
        auto* sx2 = xml->createNewChildElement("STEPS");
        for (int i = 0; i < kNumLoops; ++i) {
            juce::String t; for (int k = 0; k < 16; ++k) { if (k) t << ","; t << steps[(size_t) i][(size_t) k].load(); }
            sx2->setAttribute("l" + juce::String(i), t);
        }
        auto* sc = xml->createNewChildElement("SCENES");
        const juce::SpinLock::ScopedLockType sl(sceneLock);
        juce::String a, b;
        for (size_t k = 0; k < sceneParams.size(); ++k) { if (k) { a << ","; b << ","; } a << sceneA[k]; b << sceneB[k]; }
        sc->setAttribute("a", a); sc->setAttribute("b", b);
        sc->setAttribute("hasA", haveSceneA.load()); sc->setAttribute("hasB", haveSceneB.load());
        // v0.7: p-locks, gestos y recalls
        auto* lx = xml->createNewChildElement("LOCKS");
        for (int i = 0; i < kNumLoops; ++i) {
            juce::String a, b, c;
            for (int k = 0; k < 16; ++k) {
                if (k) { a << ","; b << ","; c << ","; }
                a << stepSlice[(size_t) i][(size_t) k].load(); b << stepPan[(size_t) i][(size_t) k].load(); c << stepLvl[(size_t) i][(size_t) k].load();
            }
            lx->setAttribute("s" + juce::String(i), a); lx->setAttribute("p" + juce::String(i), b); lx->setAttribute("v" + juce::String(i), c);
        }
        auto* px = xml->createNewChildElement("PATTERNS");
        auto ps = getParameters();
        for (int k = 0; k < kNumPatterns; ++k) {
            const auto& P = pats[(size_t) k];
            if (P.state < 3 || P.n == 0) continue;
            auto* e = px->createNewChildElement("PAT");
            e->setAttribute("k", k); e->setAttribute("len", (double) P.len / sr); e->setAttribute("playing", P.state == 3);
            juce::String ev;
            for (int x = 0; x < P.n; ++x) {
                const auto& E = P.ev[(size_t) x];
                juce::String id;
                if (E.kind == 0) { auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(ps[E.id]); if (!w) continue; id = w->paramID; }
                else id = juce::String(E.id);
                ev << juce::String((double) E.t / sr, 6) << "|" << E.kind << "|" << id << "|" << E.val << ";";
            }
            e->setAttribute("ev", ev);
        }
        auto* mx2 = xml->createNewChildElement("MEMORIES");
        for (int k = 0; k < kNumMemories; ++k) {
            const auto& M = mems[(size_t) k];
            if (!M.full) continue;
            auto* e = mx2->createNewChildElement("M");
            e->setAttribute("k", k);
            juce::String v;
            for (int x = 0; x < ps.size() && x < (int) M.vals.size(); ++x)
                if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(ps[x])) v << w->paramID << "=" << M.vals[(size_t) x] << ";";
            e->setAttribute("v", v);
            juce::String st;
            for (int i = 0; i < kNumLoops; ++i) for (int q = 0; q < 16; ++q)
                st << M.st[(size_t) i][(size_t) q] << "," << M.sl[(size_t) i][(size_t) q] << "," << M.sp[(size_t) i][(size_t) q] << "," << M.sv[(size_t) i][(size_t) q] << ";";
            e->setAttribute("s", st);
        }
        auto* rx = xml->createNewChildElement("RECALLS");
        for (int k = 0; k < kNumRecalls; ++k) {
            const auto& R = recalls[(size_t) k];
            if (!R.full) continue;
            auto* e = rx->createNewChildElement("R");
            e->setAttribute("k", k);
            juce::String t;
            for (int i = 0; i < kNumLoops; ++i) {
                const auto& l = R.l[(size_t) i];
                t << (int) l.has << "," << (int) l.stopped << "," << (int) l.rev << "," << l.frac << "," << l.speed << "," << l.wpos << "," << l.wlen << "," << l.level << ";";
            }
            e->setAttribute("d", t);
        }
    }
    mo.writeString(xml->toString());
    const bool withAudio = g.saveaudio->load() > 0.5f;
    mo.writeInt(kNumLoops);
    mo.writeInt(kMaxParts);
    for (int i = 0; i < kNumLoops; ++i)
        for (int p = 0; p < kMaxParts; ++p) {
            juce::AudioBuffer<float> b;
            if (!withAudio || !prepared || p >= numParts.load() || !readLoopAudio(i, p, b)) { mo.writeBool(false); continue; }
            juce::MemoryBlock flac;
            {
                std::unique_ptr<juce::OutputStream> fs(new juce::MemoryOutputStream(flac, false));
                juce::FlacAudioFormat fmt;
                auto opts = juce::AudioFormatWriterOptions().withSampleRate(sr).withNumChannels(2).withBitsPerSample(24);
                if (auto w = fmt.createWriterFor(fs, opts)) w->writeFromAudioSampleBuffer(b, 0, b.getNumSamples());
            }
            const int st = part(i, p).state();
            mo.writeBool(true);
            mo.writeDouble(sr);
            mo.writeBool(st == StMuted || st == StOffMuted || st == StPaused);
            mo.writeInt64((juce::int64) flac.getSize());
            mo.write(flac.getData(), flac.getSize());
        }
}

void LareiraProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    juce::MemoryInputStream mi(data, (size_t) sizeInBytes, false);
    if (sizeInBytes < 8 || mi.readInt() != 0x4152524c) {
        std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
        if (xml && xml->hasTagName(apvts.state.getType())) apvts.replaceState(juce::ValueTree::fromXml(*xml));
        return;
    }
    const int version = mi.readInt();
    if (auto xml = juce::parseXML(mi.readString())) {
        if (auto* mx = xml->getChildByName("MIDIMAP")) {
            mapsFromXml(*mx);
            xml->removeChildElement(mx, true);
        }
        if (auto* sx = xml->getChildByName("SEQS")) {
            int i = 0;
            for (auto* e : sx->getChildIterator()) {
                if (i >= kNumLoops) break;
                auto& s = seqs[(size_t) i];
                s = Seq();
                auto stepsTxt = juce::StringArray::fromTokens(e->getStringAttribute("steps"), ";", "");
                for (auto& st : stepsTxt) {
                    if (s.len >= kSeqMax || st.isEmpty()) continue;
                    auto vals = juce::StringArray::fromTokens(st, ",", "");
                    s.stepN[s.len] = 0;
                    for (auto& v : vals) if (s.stepN[s.len] < 4) s.step[s.len][s.stepN[s.len]++] = v.getIntValue();
                    ++s.len;
                }
                s.on = e->getBoolAttribute("on") && s.len > 0;
                ++i;
            }
            xml->removeChildElement(sx, true);
        }
        double tempos[kNumLoops][kMaxParts] = {};
        if (auto* tx = xml->getChildByName("TEMPOS")) {
            for (int i = 0; i < kNumLoops; ++i)
                for (int p = 0; p < kMaxParts; ++p)
                    tempos[i][p] = tx->getDoubleAttribute("t" + juce::String(i) + "_" + juce::String(p), 0.0);
            xml->removeChildElement(tx, true);
        }
        for (int i = 0; i < kNumLoops; ++i) for (int p = 0; p < kMaxParts; ++p) pending[(size_t) i][(size_t) p].bpm = tempos[i][p];
        if (auto* sx2 = xml->getChildByName("STEPS")) {
            for (int i = 0; i < kNumLoops; ++i) {
                auto v = juce::StringArray::fromTokens(sx2->getStringAttribute("l" + juce::String(i)), ",", "");
                for (int k = 0; k < 16; ++k) steps[(size_t) i][(size_t) k] = k < v.size() ? juce::jlimit(0, (int) StStepCount - 1, v[k].getIntValue()) : 0;
            }
            xml->removeChildElement(sx2, true);
        }
        if (auto* sc = xml->getChildByName("SCENES")) {
            const juce::SpinLock::ScopedLockType sl(sceneLock);
            auto a = juce::StringArray::fromTokens(sc->getStringAttribute("a"), ",", "");
            auto b = juce::StringArray::fromTokens(sc->getStringAttribute("b"), ",", "");
            for (size_t k = 0; k < sceneParams.size(); ++k) {
                if ((int) k < a.size()) sceneA[k] = a[(int) k].getFloatValue();
                if ((int) k < b.size()) sceneB[k] = b[(int) k].getFloatValue();
            }
            haveSceneA = sc->getBoolAttribute("hasA"); haveSceneB = sc->getBoolAttribute("hasB");
            lastXf = -1.0f;
            xml->removeChildElement(sc, true);
        }
        if (auto* lx = xml->getChildByName("LOCKS")) {
            for (int i = 0; i < kNumLoops; ++i) {
                auto a = juce::StringArray::fromTokens(lx->getStringAttribute("s" + juce::String(i)), ",", "");
                auto b = juce::StringArray::fromTokens(lx->getStringAttribute("p" + juce::String(i)), ",", "");
                auto c = juce::StringArray::fromTokens(lx->getStringAttribute("v" + juce::String(i)), ",", "");
                for (int k = 0; k < 16; ++k) {
                    stepSlice[(size_t) i][(size_t) k] = k < a.size() ? juce::jlimit(-1, 15, a[k].getIntValue()) : -1;
                    stepPan[(size_t) i][(size_t) k] = k < b.size() ? b[k].getIntValue() : -999;
                    stepLvl[(size_t) i][(size_t) k] = k < c.size() ? juce::jlimit(-1, 100, c[k].getIntValue()) : -1;
                }
            }
            xml->removeChildElement(lx, true);
        }
        if (auto* px = xml->getChildByName("PATTERNS")) {
            suspendProcessing(true);
            for (auto& P : pats) { P.state = 0; P.n = 0; P.next = 0; P.pos = 0; P.overdub = false; }
            const double rate = sr > 0.0 ? sr : 48000.0;
            for (auto* e : px->getChildIterator()) {
                const int k = e->getIntAttribute("k", -1);
                if (k < 0 || k >= kNumPatterns) continue;
                auto& P = pats[(size_t) k];
                P.len = (long long) (e->getDoubleAttribute("len") * rate);
                for (auto& tok : juce::StringArray::fromTokens(e->getStringAttribute("ev"), ";", "")) {
                    auto f = juce::StringArray::fromTokens(tok, "|", "");
                    if (f.size() < 4 || P.n >= kPatEvents) continue;
                    PatEv E { (long long) (f[0].getDoubleValue() * rate), f[1].getIntValue(), -1, f[3].getFloatValue() };
                    if (E.kind == 0) { auto* prm = dynamic_cast<juce::AudioProcessorParameterWithID*>(apvts.getParameter(f[2])); if (!prm) continue; E.id = prm->getParameterIndex(); }
                    else E.id = f[2].getIntValue();
                    P.ev[(size_t) P.n++] = E;
                }
                if (P.n > 0 && P.len > 0) P.state = e->getBoolAttribute("playing") ? 3 : 4;
            }
            suspendProcessing(false);
            xml->removeChildElement(px, true);
        }
        if (auto* mx2 = xml->getChildByName("MEMORIES")) {
            for (auto& M : mems) M.full = false;
            for (auto* e : mx2->getChildIterator()) {
                const int k = e->getIntAttribute("k", -1);
                if (k < 0 || k >= kNumMemories) continue;
                auto& M = mems[(size_t) k];
                for (int x = 0; x < (int) M.vals.size(); ++x) M.vals[(size_t) x] = getParameters()[x]->getValue();
                for (auto& tok : juce::StringArray::fromTokens(e->getStringAttribute("v"), ";", "")) {
                    const auto id = tok.upToFirstOccurrenceOf("=", false, false);
                    if (auto* prm = dynamic_cast<juce::AudioProcessorParameterWithID*>(apvts.getParameter(id)))
                        M.vals[(size_t) prm->getParameterIndex()] = tok.fromFirstOccurrenceOf("=", false, false).getFloatValue();
                }
                auto rows = juce::StringArray::fromTokens(e->getStringAttribute("s"), ";", "");
                for (int r = 0; r < rows.size() && r < kNumLoops * 16; ++r) {
                    auto f = juce::StringArray::fromTokens(rows[r], ",", "");
                    if (f.size() < 4) continue;
                    const auto i = (size_t) (r / 16), q = (size_t) (r % 16);
                    M.st[i][q] = f[0].getIntValue(); M.sl[i][q] = f[1].getIntValue(); M.sp[i][q] = f[2].getIntValue(); M.sv[i][q] = f[3].getIntValue();
                }
                M.full = true;
            }
            for (int k = 0; k < kNumMemories; ++k) memFull[(size_t) k] = mems[(size_t) k].full;
            xml->removeChildElement(mx2, true);
        }
        if (auto* rx = xml->getChildByName("RECALLS")) {
            for (auto& R : recalls) R.full = false;
            for (auto* e : rx->getChildIterator()) {
                const int k = e->getIntAttribute("k", -1);
                if (k < 0 || k >= kNumRecalls) continue;
                auto& R = recalls[(size_t) k];
                auto rows = juce::StringArray::fromTokens(e->getStringAttribute("d"), ";", "");
                for (int i = 0; i < kNumLoops && i < rows.size(); ++i) {
                    auto f = juce::StringArray::fromTokens(rows[i], ",", "");
                    if (f.size() < 8) continue;
                    auto& l = R.l[(size_t) i];
                    l.has = f[0].getIntValue() != 0; l.stopped = f[1].getIntValue() != 0; l.rev = f[2].getIntValue() != 0;
                    l.frac = f[3].getDoubleValue(); l.speed = f[4].getFloatValue(); l.wpos = f[5].getFloatValue();
                    l.wlen = f[6].getFloatValue(); l.level = f[7].getFloatValue();
                }
                R.full = true;
            }
            for (int k = 0; k < kNumRecalls; ++k) recallFull[(size_t) k] = recalls[(size_t) k].full;
            xml->removeChildElement(rx, true);
        }
        {
            const auto cd = xml->getStringAttribute("clockdev");
            if (cd != clockOut.deviceId()) clockOut.open(cd);
            xml->removeAttribute("clockdev");
        }
        if (xml->hasAttribute("uiscale")) editorScale = (float) juce::jlimit(0.6, 2.0, xml->getDoubleAttribute("uiscale", 1.0));
        xml->removeAttribute("uiscale");
        const auto lf = xml->getStringAttribute("libfolder");
        if (lf.isNotEmpty() && juce::File::isAbsolutePath(lf)) setLibraryFolder(juce::File(lf));
        xml->removeAttribute("libfolder");
        if (xml->hasTagName(apvts.state.getType())) apvts.replaceState(juce::ValueTree::fromXml(*xml));
    }
    const int nl = mi.readInt();
    const int np = version >= 2 ? mi.readInt() : 1;
    bool any = false;
    for (int i = 0; i < nl; ++i)
        for (int p = 0; p < np; ++p) {
            if (!mi.readBool()) continue;
            const double fsr = mi.readDouble();
            const bool muted = mi.readBool();
            const auto size = (size_t) mi.readInt64();
            juce::MemoryBlock flac;
            mi.readIntoMemoryBlock(flac, (int) size);
            if (i >= kNumLoops || p >= kMaxParts) continue;
            juce::FlacAudioFormat fmt;
            std::unique_ptr<juce::AudioFormatReader> r(fmt.createReaderFor(new juce::MemoryInputStream(flac, false), true));
            if (!r) continue;
            const int n = (int) r->lengthInSamples;
            juce::AudioBuffer<float> b(2, n);
            r->read(&b, 0, n, 0, true, true);
            auto& pa = pending[(size_t) i][(size_t) p];
            pa.L.assign(b.getReadPointer(0), b.getReadPointer(0) + n);
            pa.R.assign(b.getReadPointer(1), b.getReadPointer(1) + n);
            pa.sr = fsr; pa.muted = muted; pa.valid = true;
            any = true;
        }
    if (prepared) {
        // si cambia el numero de partes hace falta reiniciar el audio
        const int npNow = juce::jlimit(1, kMaxParts, (int) g.nparts->load() + 1);
        if (npNow != lastParts) { suspendProcessing(true); prepareToPlay(sr, maxBlock); suspendProcessing(false); }
        else if (any) { suspendProcessing(true); applyPending(); suspendProcessing(false); }
    }
}

juce::AudioProcessorEditor* LareiraProcessor::createEditor()
{
    return new LareiraEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LareiraProcessor();
}
