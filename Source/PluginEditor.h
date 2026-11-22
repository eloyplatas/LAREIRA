// Lareira - interfaz: 4 tiras de looper, panel del looper seleccionado y panel global
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

class LareiraLook : public juce::LookAndFeel_V4
{
public:
    LareiraLook();
    void drawRotarySlider(juce::Graphics&, int x, int y, int w, int h, float pos,
                          float start, float end, juce::Slider&) override;
    juce::Font getTextButtonFont(juce::TextButton&, int h) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&,
                              bool over, bool down) override;
    void drawComboBox(juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    void drawLinearSlider(juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                          juce::Slider::SliderStyle, juce::Slider&) override;
};

// destino de MIDI learn de un control de la GUI
struct Learnable { juce::Component* comp; std::function<int()> target; };

// ---------------------------------------------------------------------------
// rejilla de controles: cada control se coloca en celdas (columna, fila) y se
// enlaza a un parametro (global o del looper seleccionado) o a una accion.
// Todo lo que se crea aqui queda registrado para MIDI learn.
// ---------------------------------------------------------------------------
class ParamGrid : public juce::Component
{
public:
    // fine = filas finas (16 px): los controles ocupan mas filas (mando 6, combo 3, boton 2)
    ParamGrid(LareiraProcessor& p, std::vector<Learnable>& learn, int cellW, int cellH, bool fine = false);
    ~ParamGrid() override;

    juce::Slider& knob(const juce::String& id, const juce::String& label, int gx, int gy, bool perLoop = true);
    juce::Slider& hslider(const juce::String& id, const juce::String& label, int gx, int gy, int gw, bool perLoop = true);
    juce::ComboBox& combo(const juce::String& id, const juce::String& label, int gx, int gy, int gw = 2, bool perLoop = true,
                          std::vector<std::pair<int, juce::String>> headings = {});
    juce::TextButton& toggle(const juce::String& id, const juce::String& text, int gx, int gy, int gw = 1, int gh = 1, bool perLoop = true);
    juce::TextButton& action(int action, const juce::String& text, int gx, int gy, int gw = 1, int gh = 1);
    juce::TextButton& momentary(int action, const juce::String& text, int gx, int gy, int gw = 1, int gh = 1);
    void section(const juce::String& text, int gx, int gy, int gw);
    void card(const juce::String& title, int gx, int gy, int gw, int gh, juce::Colour accent = juce::Colour());
    void setCentred(bool c) { centred = c; }
    int kH = 3, cH = 2, bH = 1, sH = 2;     // alturas por defecto (en filas)
    void note(const juce::String& text, int gx, int gy, int gw, int gh = 1);
    void place(juce::Component& c, int gx, int gy, int gw, int gh, std::function<int()> target = {}, const juce::String& label = {});

    void attach(int loop);
    int loop() const { return curLoop; }
    void refresh();
    std::vector<std::function<void()>> refreshers;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    LareiraProcessor& proc;
    std::vector<Learnable>& learn;
    int cw, ch;
    int ox = 0, oy = 0;
    bool centred = true;
    int curLoop = -1;
    struct Card { juce::String title; int gx, gy, gw, gh; juce::Colour accent; };
    std::vector<Card> cards;
    struct Item { juce::Component* c; int gx, gy, gw, gh; juce::String label; };
    struct Bind { int kind; juce::String id; juce::Component* c; };   // 0 slider, 1 combo, 2 boton
    struct Text { juce::String text; int gx, gy, gw, gh; bool header; };
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<Item> items;
    std::vector<Bind> loopBinds;
    std::vector<Text> texts;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sAtt, sAttL;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> cAtt, cAttL;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> bAtt, bAttL;
    juce::Rectangle<int> cell(int gx, int gy, int gw, int gh) const;
    std::function<int()> paramTargetFn(const juce::String& id, bool perLoop);
    juce::String firstId(const juce::String& id, bool perLoop) const { return perLoop ? id + "1" : id; }
};

// ---------------------------------------------------------------------------
class LoopStrip : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    LoopStrip(LareiraProcessor& p, int index, std::vector<Learnable>& learn);
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void refresh();
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int, int) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { dragOver = false; repaint(); }

private:
    LareiraProcessor& proc;
    int idx;
    juce::OwnedArray<juce::TextButton> cmdButtons;
    juce::Slider level, pan, feedback;
    juce::TextButton syncBtn { "SYNC" }, kbdButton { "TECLADO" }, selBtn;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> aLevel, aPan, aFb;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> aSync, aKbd;
    juce::Rectangle<int> waveArea, infoArea, semisArea, knobArea;
    std::vector<float> wave;
    int waveVersion = -1;
    double lastWaveTime = 0.0;
    float lastLen = 0.0f;
    bool dragOver = false;
    juce::String dropMsg;
    double dropMsgTime = 0.0;
    int seenMsg = 0; double msgT = 0.0; int lastPart = -1;
};

// ---------------------------------------------------------------------------
// panel del looper seleccionado: paginas MEZCLA, FX, TIEMPO, EDICION, PASOS, CABEZALES
class DetailPanel : public juce::Component
{
public:
    DetailPanel(LareiraProcessor& p, std::vector<Learnable>& learn);
    void paint(juce::Graphics&) override;
    void resized() override;
    void refresh();
    void setPage(int p);
    int currentLoop() const { return loop; }
    LareiraProcessor& processor() { return proc; }
    int lane = 0;                       // carril de los pasos: 0 tipo, 1 slice, 2 pan, 3 nivel

    struct StepCell : juce::Component {
        DetailPanel* owner = nullptr; int idx = 0;
        void paint(juce::Graphics&) override;
        void mouseDown(const juce::MouseEvent&) override;
        void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    };

private:
    LareiraProcessor& proc;
    int loop = -1, page = 0;
    juce::OwnedArray<ParamGrid> pages;
    juce::OwnedArray<juce::TextButton> tabs;
    StepCell cells[16];
    juce::TextButton laneBtn[4];
    juce::Slider trimA, trimB;
    juce::ToggleButton snap { "Ajustar a corcheas" };
    juce::Label libLabel;
    juce::TextButton resetBtn;
    std::vector<std::unique_ptr<juce::Component>> owned_;
    double snapTo(double secs) const;
};

// ---------------------------------------------------------------------------
// panel global: SINCRONIA, TECLADO, SISTEMA
class GlobalPanel : public juce::Component
{
public:
    GlobalPanel(LareiraProcessor& p, std::vector<Learnable>& learn, std::function<void(const juce::String&)> msg);
    void paint(juce::Graphics&) override;
    void resized() override;
    void refresh();
    void setPage(int p);
    void saveMapDialog();
    void loadMapDialog();

    struct Pad : juce::Component, juce::SettableTooltipClient {
        LareiraProcessor* proc = nullptr; int k = 0; int kind = 0; bool down = false;   // 0 gesto, 1 recall, 2 memoria
        int lastFlash = 0; double flashT = -1.0e9;
        void paint(juce::Graphics&) override;
        void mouseDown(const juce::MouseEvent&) override;
        void mouseUp(const juce::MouseEvent&) override;
    };

private:
    LareiraProcessor& proc;
    int page = 0;
    juce::OwnedArray<ParamGrid> pages;
    juce::OwnedArray<juce::TextButton> tabs;
    std::unique_ptr<juce::FileChooser> chooser;
    std::function<void(const juce::String&)> message;
    std::vector<std::unique_ptr<juce::Component>> owned_;
};

class LearnOverlay : public juce::Component
{
public:
    LearnOverlay(LareiraProcessor& p, std::vector<Learnable>& l, juce::Component& owner) : proc(p), learn(l), editor(owner) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
private:
    LareiraProcessor& proc;
    std::vector<Learnable>& learn;
    juce::Component& editor;
};

class LareiraEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit LareiraEditor(LareiraProcessor&);
    ~LareiraEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void refreshAll() { timerCallback(); }
    void showPage(int detailPage, int globalPage) { if (detailPage >= 0) detail->setPage(detailPage); if (globalPage >= 0) global->setPage(globalPage); }

private:
    void timerCallback() override;
    void layoutCanvas();
    void paintCanvas(juce::Graphics&);
    struct Canvas : juce::Component { std::function<void(juce::Graphics&)> painter; void paint(juce::Graphics& g) override { if (painter) painter(g); } };

    LareiraProcessor& proc;
    LareiraLook look;
    juce::TooltipWindow tips { this, 600 };
    Canvas canvas;
    bool sizeReady = false;
    int lastSeenCounter = 0;
    juce::uint32 lastMidiTime = 0;
    int lastLearnVersion = 0;
    juce::String barMsg;
    std::vector<Learnable> learnables;
    juce::OwnedArray<LoopStrip> strips;
    std::unique_ptr<DetailPanel> detail;
    std::unique_ptr<GlobalPanel> global;
    std::unique_ptr<ParamGrid> header, perf;
    GlobalPanel::Pad pPat[lareira::kNumPatterns], pRec[lareira::kNumRecalls], pMem[lareira::kNumMemories];
    std::unique_ptr<LearnOverlay> overlay;
    juce::TextButton bLearn { "MIDI LEARN" }, bMap { "MAPA MIDI" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LareiraEditor)
};
