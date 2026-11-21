// Lareira - salida del reloj MIDI a un puerto MIDI (VST3 no admite mensajes de reloj
// en su salida de eventos). El hilo de audio deja los mensajes con su instante en una
// cola sin bloqueos; un hilo propio los envia a su hora.
#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <atomic>
#include <mutex>

namespace lareira {

class ClockOut : private juce::Thread
{
public:
    ClockOut() : juce::Thread("Lareira clock") {}
    ~ClockOut() override { stopThread(500); close(); }

    static constexpr const char* kVirtualId = "virtual";

    // dispositivos: (id, nombre). Incluye el puerto virtual donde el sistema lo permite.
    static juce::Array<juce::MidiDeviceInfo> devices()
    {
        juce::Array<juce::MidiDeviceInfo> d;
       #if JUCE_LINUX || JUCE_MAC || JUCE_BSD
        d.add({ "Lareira clock (puerto virtual)", kVirtualId });
       #endif
        for (auto& x : juce::MidiOutput::getAvailableDevices()) d.add(x);
        return d;
    }

    // hilo de mensajes
    bool open(const juce::String& id)
    {
        std::lock_guard<std::mutex> lk(m);
        out.reset();
        current = {};
        if (id.isEmpty()) return true;
        if (id == kVirtualId) {
           #if JUCE_LINUX || JUCE_MAC || JUCE_BSD
            out = juce::MidiOutput::createNewDevice("Lareira clock");
           #endif
        } else out = juce::MidiOutput::openDevice(id);
        if (out == nullptr) return false;
        current = id;
        if (!isThreadRunning()) startThread(juce::Thread::Priority::high);
        return true;
    }
    void close() { std::lock_guard<std::mutex> lk(m); out.reset(); current = {}; }
    juce::String deviceId() const { return current; }
    bool isOpen() const { return out != nullptr; }

    // hilo de audio: mensaje de un byte (F8, FA, FC) a enviar en el instante dado (ms)
    void push(juce::uint8 byte, double timeMs)
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite(1, s1, n1, s2, n2);
        if (n1 > 0) { bytes[(size_t) s1] = byte; times[(size_t) s1] = timeMs; }
        else if (n2 > 0) { bytes[(size_t) s2] = byte; times[(size_t) s2] = timeMs; }
        fifo.finishedWrite(n1 + n2);
    }

private:
    void run() override
    {
        while (!threadShouldExit()) {
            const double now = juce::Time::getMillisecondCounterHiRes();
            int s1, n1, s2, n2;
            fifo.prepareToRead(fifo.getNumReady(), s1, n1, s2, n2);
            int done = 0;
            auto sendRange = [&](int start, int count) {
                for (int k = 0; k < count; ++k) {
                    if (times[(size_t) (start + k)] > now) return false;
                    std::lock_guard<std::mutex> lk(m);
                    if (out) out->sendMessageNow(juce::MidiMessage(bytes[(size_t) (start + k)]));
                    ++done;
                }
                return true;
            };
            if (sendRange(s1, n1)) sendRange(s2, n2);
            fifo.finishedRead(done);
            juce::Thread::sleep(1);
        }
    }

    juce::AbstractFifo fifo { 4096 };
    std::array<juce::uint8, 4096> bytes {};
    std::array<double, 4096> times {};
    std::unique_ptr<juce::MidiOutput> out;
    juce::String current;
    std::mutex m;
};

} // namespace lareira
