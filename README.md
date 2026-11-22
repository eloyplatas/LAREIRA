# Lareira

**Four loopers you can transpose from a MIDI keyboard** · VST3 · version 0.8 (Linux)
**Cuatro loopers transponibles desde un teclado MIDI** · VST3 · versión 0.8 (Linux)

![Lareira](docs/lareira.png)

[English](#english) · [Castellano](#castellano)

---

## English

Lareira is a plug-in with four synchronized stereo loopers built on the core of **SooperLooper** (Jesse Chappell). Each loop can be **transposed from a MIDI keyboard without changing its length**, so it always stays in time: single notes, chords of up to four notes, harmonized chords or transposition sequences. Transposition uses Rubber Band (R3 or R2, with all its options exposed), reads the loop ahead of the playhead so the output stays aligned, and caches every key in the background for instant note changes.

Around that idea there is a complete live instrument:

- **Looper core**: record, overdub, multiply, insert, replace, substitute, reverse, undo/redo, once, trigger, pause, with cycle quantization and sync to loop 1 or to the host.
- **Live transport**: PLAY/STOP with fades, parts A–D per looper, exclusive groups, chained actions, single-button mode, fixed-length recording, overdub for N turns, count-in, record threshold.
- **Tempo**: loops follow the host tempo without changing pitch; half/double time, slip, resync, restart every N bars, follow host transport.
- **Effects**: stutter, scramble, tape stop, vinyl, freeze, slicer, tremolo/autopan, 3-band isolator, resonant filter, drive, chorus, flanger, ring mod, compressor, stereo width, lo-fi, rhythmic and free windows, stereo phase and skew.
- **Tape model** (optional): wow and flutter with drift, saturation with head bump, hiss, age, dropouts and Basinski-style **disintegration**.
- **Mixer delay and reverb**, fully editable (synced/free time, modes, tone, modulation, predelay, filters, freeze).
- **Step sequencer** with 20 effects per step and **p-locks** (slice, pan, level), probabilistic automatic effects, **cue mode** with recording and play-through-mute.
- **Three extra heads** per looper with **40 speeds** (regular, irregular and reversed), mixed with the original loop: canons, octaves, just chords, polyrhythms.
- **Per-looper reset** of all parameters.
- **3 gesture recorders, 5 recalls, 5 memories** (tap = recall, long press = store) and A/B scenes with crossfader.
- **Resampling**: a looper can record another looper's output.
- **Everything over MIDI**: MIDI learn on every control, MIDI maps saved/loaded as files, default note map, MIDI status output for controllers, and **MIDI clock output** with the host or a loop as master (to a system MIDI port or a virtual port).
- **DAW integration**: audio saved inside the project, WAV export, one output per looper, loop library with Program Change.
- **Resizable interface** (60–200 %).

### Install

Version 0.8 is published for **Linux** (`release/Lareira-0.8-linux-x86_64-vst3.zip`). The code still builds on Windows and macOS (see the CI artifacts); official 0.8 packages for those systems will come later.


Download the zip for your system from [Releases](../../releases) (or from the latest [build](../../actions) artifacts), or use the files in [`release/`](release/).

| System | Folder |
|---|---|
| Linux | `~/.vst3/` |
| Windows | `C:\Program Files\Common Files\VST3\` |
| macOS | `~/Library/Audio/Plug-Ins/VST3/` — unsigned: run `xattr -cr ~/Library/Audio/Plug-Ins/VST3/Lareira.vst3` once |

The Linux binary needs glibc 2.38 or later (Ubuntu 24.04, Debian 13, Fedora 39 or newer).

### Manual

- [Complete manual (English, PDF)](docs/Lareira_manual_EN.pdf)
- [Manual completo (castellano, PDF)](docs/Lareira_manual_ES.pdf)

### Build

```
git clone --depth 1 --branch 9.0.6 https://github.com/juce-framework/JUCE.git ../JUCE
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=../JUCE
cmake --build build --config Release --target Lareira_VST3
```

On Linux you need: `libasound2-dev libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libfreetype-dev libfontconfig1-dev`.
Offline tests: add `-DLAREIRA_TESTS=ON` and run the `Lareira*Test` programs.
The GitHub workflow builds Linux, Windows and macOS (universal) VST3s on every push and publishes a release for every `v*` tag.

---

## Castellano

Lareira es un plugin con cuatro loopers estéreo sincronizados, construidos sobre el núcleo de **SooperLooper** (Jesse Chappell). Cada loop se puede **transponer desde un teclado MIDI sin cambiar su duración**, así que siempre sigue a tempo: notas sueltas, acordes de hasta cuatro notas, acordes armonizados o secuencias de transposición. La transposición usa Rubber Band (R3 o R2, con todas sus opciones a la vista), lee el loop por delante del cabezal para que la salida quede alineada y prepara en segundo plano todas las tonalidades para que los cambios de nota sean instantáneos.

Alrededor de esa idea hay un instrumento de directo completo:

- **Núcleo de looper**: record, overdub, multiply, insert, replace, substitute, reverse, undo/redo, once, trigger y pausa, con cuantización por ciclos y sincronía con el loop 1 o con el host.
- **Transporte de directo**: PLAY/STOP con fundidos, partes A–D por looper, grupos exclusivos, acciones encadenadas, botón único, grabación de N compases, overdub de N vueltas, cuenta previa y umbral de grabación.
- **Tempo**: los loops siguen el tempo del host sin cambiar de tono; medio y doble tiempo, slip, resync, reinicio cada N compases y seguimiento del transporte.
- **Efectos**: stutter, scramble, tape stop, vinyl, congelar, slicer, trémolo/autopan, aislador de 3 bandas, filtro con resonancia, drive, chorus, flanger, ring mod, compresor, ancho estéreo, lo-fi, ventanas rítmica y libre, fase y skew estéreo.
- **Modelo de cinta** (opcional): wow y flutter con deriva, saturación con golpe de cabeza, siseo, edad, huecos y **desintegración** al estilo Basinski.
- **Delay y reverb del mezclador** editables a fondo (tiempo sincronizado o libre, modos, tono, modulación, predelay, filtros, congelar).
- **Secuenciador de pasos** con 20 efectos por paso y **p-locks** (slice, pan, nivel), efectos automáticos por probabilidad y **modo cue** con grabación y mute a través.
- **Tres cabezales extra** por looper con **40 velocidades** (regulares, irregulares y reversas), mezclados con el loop original: cánones, octavas, acordes justos, polirritmias.
- **Reset de parámetros** por looper.
- **3 grabadores de gestos, 5 recalls, 5 memorias** (toque = recuperar, pulsación larga = guardar) y escenas A/B con crossfader.
- **Remuestreo**: un looper puede grabar la salida de otro.
- **Todo por MIDI**: MIDI learn en cualquier control, mapas MIDI que se guardan y cargan como ficheros, mapa de notas por defecto, salida MIDI de estado para controladores y **salida de reloj MIDI** con el host o un loop como maestro (a un puerto MIDI del sistema o a un puerto virtual).
- **Integración con el DAW**: audio guardado en el proyecto, exportación WAV, una salida por looper y biblioteca de loops con Program Change.
- **Interfaz redimensionable** (60–200 %).

### Instalación

La versión 0.8 se publica para **Linux** (`release/Lareira-0.8-linux-x86_64-vst3.zip`). El código sigue compilando en Windows y macOS (artefactos del CI); los paquetes oficiales 0.8 para esos sistemas llegarán más adelante.


Descarga el zip de tu sistema desde [Releases](../../releases) (o de los artefactos del último [build](../../actions)), o usa los ficheros de [`release/`](release/).

| Sistema | Carpeta |
|---|---|
| Linux | `~/.vst3/` |
| Windows | `C:\Program Files\Common Files\VST3\` |
| macOS | `~/Library/Audio/Plug-Ins/VST3/` — sin firmar: ejecuta una vez `xattr -cr ~/Library/Audio/Plug-Ins/VST3/Lareira.vst3` |

El binario de Linux necesita glibc 2.38 o posterior (Ubuntu 24.04, Debian 13, Fedora 39 o más recientes).

### Manual

- [Manual completo (castellano, PDF)](docs/Lareira_manual_ES.pdf)
- [Complete manual (English, PDF)](docs/Lareira_manual_EN.pdf)

### Compilar

```
git clone --depth 1 --branch 9.0.6 https://github.com/juce-framework/JUCE.git ../JUCE
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=../JUCE
cmake --build build --config Release --target Lareira_VST3
```

En Linux hace falta: `libasound2-dev libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libfreetype-dev libfontconfig1-dev`.
Pruebas offline: añade `-DLAREIRA_TESTS=ON` y ejecuta los programas `Lareira*Test`.
El workflow de GitHub compila los VST3 de Linux, Windows y macOS (universal) en cada push y publica una release con cada etiqueta `v*`.

---

## License / Licencia

GPL v3. Includes / incluye SooperLooper (Jesse Chappell, GPL v2+) and / y Rubber Band Library (Breakfast Quay, GPL v2+); uses / usa JUCE (GPL v3).
© Eloy Platas
