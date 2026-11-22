#include "PluginEditor.h"

using namespace lareira;

namespace {
const juce::Colour kBg      { 0xff111215 };
const juce::Colour kPanel   { 0xff1a1c21 };
const juce::Colour kPanel2  { 0xff262930 };
const juce::Colour kCard    { 0xff1f2228 };
const juce::Colour kLine    { 0xff2e3139 };
const juce::Colour kText    { 0xffdedbd4 };
const juce::Colour kDim     { 0xff80838b };
const juce::Colour kAccent  { 0xffe8b04a };
const juce::Colour kLoopCol[4] = { juce::Colour(0xffe8b04a), juce::Colour(0xff4ab8e0), juce::Colour(0xffb48be8), juce::Colour(0xffe8795a) };
juce::String U(const char* t) { return juce::String::fromUTF8(t); }
constexpr int kDesignW = 1600, kDesignH = 1000;

juce::Colour stateColour(int st)
{
    switch (st) {
        case StRecording:   return juce::Colour(0xffe5484d);
        case StWaitStart:
        case StWaitStop:    return juce::Colour(0xffd9a13b);
        case StPlaying:     return juce::Colour(0xff46a758);
        case StOverdubbing: return juce::Colour(0xffe5793b);
        case StMultiplying: return juce::Colour(0xffa06ee0);
        case StInserting:   return juce::Colour(0xff6e8ae0);
        case StReplacing:
        case StSubstitute:  return juce::Colour(0xffd65db1);
        case StOneShot:     return juce::Colour(0xff3bb7c4);
        case StMuted:
        case StOffMuted:
        case StPaused:      return juce::Colour(0xff5b5e66);
        default:            return juce::Colour(0xff3a3d44);
    }
}

juce::String stateName(int st)
{
    switch (st) {
        case StOff:         return "VACIO";
        case StWaitStart:   return "ESPERA REC";
        case StRecording:   return "GRABANDO";
        case StWaitStop:    return "ESPERA FIN";
        case StPlaying:     return "PLAY";
        case StOverdubbing: return "OVERDUB";
        case StMultiplying: return "MULTIPLY";
        case StInserting:   return "INSERT";
        case StReplacing:   return "REPLACE";
        case StDelay:       return "DELAY";
        case StMuted:       return "MUTE";
        case StScratching:  return "SCRATCH";
        case StOneShot:     return "ONE SHOT";
        case StSubstitute:  return "SUBSTITUTE";
        case StPaused:      return "PAUSA";
        case StOffMuted:    return "VACIO (MUTE)";
        default:            return "-";
    }
}

struct CmdDef { const char* label; int action; int ctrl; const char* tip; };
const CmdDef kCmds[] = {
    { "REC",   AcRec,      CnRecord,     "Grabar (pulsacion larga por MIDI: borrar)" },
    { "OVR",   AcOvr,      CnOverdub,    "Overdub" },
    { "MULT",  AcMult,     CnMultiply,   "Multiply" },
    { "INS",   AcIns,      CnInsert,     "Insert" },
    { "RPL",   AcRpl,      CnReplace,    "Replace" },
    { "SUB",   AcSub,      CnSubstitute, "Substitute" },
    { "REV",   AcRev,      CnReverse,    "Reverse" },
    { "MUTE",  AcMute,     CnMute,       "Mute" },
    { "UNDO",  AcUndo,     CnUndo,       "Undo (tambien 'peel': quita capas una a una)" },
    { "REDO",  AcRedo,     CnRedo,       "Redo" },
    { "ONCE",  AcOnce,     CnOneShot,    "One shot" },
    { "TRIG",  AcTrig,     CnTrigger,    "Trigger" },
    { "PAUSA", AcPause,    CnPause,      "Pausa" },
    { "CLEAR", AcClear,    CnUndoAll,    "Borrar el loop" },
    { "PLAY",  AcPlayStop, CnPlayStop,   "PLAY/STOP con el modo de arranque/parada del looper (doble pulsacion: parada inmediata)" },
    { "SEQ",   AcSeqRec,   CnSeqRec,     "SEQ REC: graba una secuencia de transposiciones (una nota por paso); pulsar otra vez para reproducirla" },
};

const juce::Colour kOn { 0xff4a3c22 };     // fondo discreto de un interruptor encendido

void styleToggle(juce::TextButton& b)
{
    b.setClickingTogglesState(true);
    b.setColour(juce::TextButton::buttonOnColourId, kOn);
    b.setColour(juce::TextButton::textColourOnId, kAccent);
}

int paramTarget(LareiraProcessor& p, const juce::String& id)
{
    auto ps = p.getParameters();
    for (int k = 0; k < ps.size(); ++k)
        if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*>(ps[k]))
            if (w->paramID == id) return -10 - k;
    return -1;
}
} // namespace

// ---------------- look ----------------

LareiraLook::LareiraLook()
{
    setColour(juce::ResizableWindow::backgroundColourId, kBg);
    setColour(juce::ComboBox::backgroundColourId, kPanel2);
    setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff34373e));
    setColour(juce::ComboBox::textColourId, kText);
    setColour(juce::ComboBox::arrowColourId, kAccent);
    setColour(juce::PopupMenu::backgroundColourId, kPanel);
    setColour(juce::PopupMenu::textColourId, kText);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, kAccent.withAlpha(0.3f));
    setColour(juce::Label::textColourId, kDim);
    setColour(juce::Slider::textBoxTextColourId, kText);
    setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour(juce::Label::outlineColourId, juce::Colours::transparentBlack);
    setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    setColour(juce::Slider::thumbColourId, kAccent);
    setColour(juce::Slider::trackColourId, kAccent.withAlpha(0.6f));
    setColour(juce::Slider::backgroundColourId, kPanel2);
    setColour(juce::TextButton::buttonColourId, kPanel2);
    setColour(juce::TextButton::textColourOffId, kText);
    setColour(juce::ToggleButton::textColourId, kText);
    setColour(juce::ToggleButton::tickColourId, kAccent);
    setColour(juce::Slider::rotarySliderFillColourId, kAccent);
    setColour(juce::TooltipWindow::backgroundColourId, kPanel2);
    setColour(juce::TooltipWindow::textColourId, kText);
    setColour(juce::TooltipWindow::outlineColourId, kLine);
}

void LareiraLook::drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float>(0, 0, (float) w, (float) h).reduced(0.5f);
    g.setColour(kPanel2.darker(0.15f));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(box.hasKeyboardFocus(true) ? kAccent.withAlpha(0.6f) : kLine);
    g.drawRoundedRectangle(r, 5.0f, 1.0f);
    juce::Path p;
    const float cx = (float) w - 12.0f, cy = (float) h * 0.5f;
    p.addTriangle(cx - 4.0f, cy - 2.0f, cx + 4.0f, cy - 2.0f, cx, cy + 3.0f);
    g.setColour(kAccent.withAlpha(box.isEnabled() ? 0.9f : 0.3f));
    g.fillPath(p);
}

void LareiraLook::positionComboBoxText(juce::ComboBox& box, juce::Label& l)
{
    l.setBounds(6, 1, box.getWidth() - 26, box.getHeight() - 2);
    l.setFont(getComboBoxFont(box));
}

void LareiraLook::drawLinearSlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                   juce::Slider::SliderStyle st, juce::Slider& s)
{
    if (st != juce::Slider::LinearHorizontal) { LookAndFeel_V4::drawLinearSlider(g, x, y, w, h, pos, 0, 0, st, s); return; }
    const float cy = (float) y + (float) h * 0.5f;
    auto track = juce::Rectangle<float>((float) x, cy - 2.0f, (float) w, 4.0f);
    g.setColour(kLine); g.fillRoundedRectangle(track, 2.0f);
    const auto col = s.findColour(juce::Slider::rotarySliderFillColourId);
    g.setColour(col); g.fillRoundedRectangle(track.withRight(pos), 2.0f);
    g.setColour(kText); g.fillEllipse(pos - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    g.setColour(col); g.drawEllipse(pos - 6.0f, cy - 6.0f, 12.0f, 12.0f, 1.5f);
}

void LareiraLook::drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos,
                                     float start, float end, juce::Slider& s)
{
    auto r = juce::Rectangle<float>((float) x, (float) y, (float) w, (float) h).reduced(3.0f);
    const float d = juce::jmin(r.getWidth(), r.getHeight());
    r = r.withSizeKeepingCentre(d, d);
    const float ang = start + pos * (end - start);
    const auto col = s.findColour(juce::Slider::rotarySliderFillColourId);
    const float rad = d * 0.5f - 2.0f;
    juce::Path bg, fg;
    bg.addCentredArc(r.getCentreX(), r.getCentreY(), rad, rad, 0, start, end, true);
    // arco desde el centro si el parametro es bipolar (pan, filtro...)
    const bool bip = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float a0 = bip ? start + (float) s.valueToProportionOfLength(0.0) * (end - start) : start;
    fg.addCentredArc(r.getCentreX(), r.getCentreY(), rad, rad, 0, juce::jmin(a0, ang), juce::jmax(a0, ang), true);
    g.setColour(kLine);
    g.strokePath(bg, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(s.isEnabled() ? col : kDim);
    g.strokePath(fg, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    // cuerpo
    const auto body = r.reduced(d * 0.2f);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff353943), body.getCentreX(), body.getY(),
                                           juce::Colour(0xff1f2227), body.getCentreX(), body.getBottom(), false));
    g.fillEllipse(body);
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.drawEllipse(body, 1.0f);
    juce::Point<float> c = r.getCentre();
    const float pr = body.getWidth() * 0.5f - 3.0f;
    g.setColour(kText);
    g.drawLine(c.x + pr * 0.35f * std::sin(ang), c.y - pr * 0.35f * std::cos(ang), c.x + pr * std::sin(ang), c.y - pr * std::cos(ang), 2.0f);
}

juce::Font LareiraLook::getTextButtonFont(juce::TextButton&, int h)
{
    return juce::Font(juce::FontOptions(juce::jmin(11.5f, h * 0.48f), juce::Font::bold));
}

juce::Font LareiraLook::getComboBoxFont(juce::ComboBox& c)
{
    return juce::Font(juce::FontOptions(juce::jmin(12.5f, c.getHeight() * 0.6f)));
}

juce::Font LareiraLook::getPopupMenuFont()
{
    return juce::Font(juce::FontOptions(13.0f));
}

void LareiraLook::drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour& col,
                                         bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced(1.0f);
    auto c = col;
    if (down) c = c.brighter(0.3f); else if (over) c = c.brighter(0.1f);
    g.setGradientFill(juce::ColourGradient(c.brighter(0.07f), r.getX(), r.getY(), c.darker(0.12f), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(juce::Colours::white.withAlpha(b.getToggleState() ? 0.0f : 0.045f));
    g.drawRoundedRectangle(r.reduced(0.5f), 5.0f, 1.0f);
    if (b.getToggleState()) { g.setColour(b.findColour(juce::TextButton::textColourOnId).withAlpha(0.55f)); g.drawRoundedRectangle(r.reduced(0.5f), 5.0f, 1.0f); }
}


// =====================================================================
// rejilla de controles
// =====================================================================

ParamGrid::ParamGrid(LareiraProcessor& p, std::vector<Learnable>& l, int cellW, int cellH, bool fine)
    : proc(p), learn(l), cw(cellW), ch(cellH)
{
    if (fine) { kH = 6; cH = 3; bH = 2; sH = 3; oy = 8; }
}

ParamGrid::~ParamGrid()
{
    sAttL.clear(); cAttL.clear(); bAttL.clear();
    sAtt.clear(); cAtt.clear(); bAtt.clear();
}

juce::Rectangle<int> ParamGrid::cell(int gx, int gy, int gw, int gh) const
{
    return juce::Rectangle<int>(ox + gx * cw, oy + gy * ch, gw * cw, gh * ch).reduced(5, ch <= 18 ? 2 : 3);
}

std::function<int()> ParamGrid::paramTargetFn(const juce::String& id, bool perLoop)
{
    auto& P = proc;
    if (perLoop) return [&P, id] { return paramTarget(P, id + juce::String(P.selectedLoop.load() + 1)); };
    return [&P, id] { return paramTarget(P, id); };
}

void ParamGrid::place(juce::Component& c, int gx, int gy, int gw, int gh, std::function<int()> target, const juce::String& label)
{
    addAndMakeVisible(c);
    items.push_back({ &c, gx, gy, gw, gh, label });
    if (target) learn.push_back({ &c, target });
}

juce::Slider& ParamGrid::knob(const juce::String& id, const juce::String& label, int gx, int gy, bool perLoop)
{
    auto* s = new juce::Slider();
    owned.emplace_back(s);
    s->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    s->setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    s->setTextBoxStyle(juce::Slider::TextBoxBelow, false, cw - 4, 14);
    if (auto* prm = proc.apvts.getParameter(firstId(id, perLoop))) s->setTooltip(prm->getName(60).trimCharactersAtEnd(" 1"));
    place(*s, gx, gy, 1, kH, paramTargetFn(id, perLoop), label);
    if (perLoop) loopBinds.push_back({ 0, id, s });
    else sAtt.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(proc.apvts, id, *s));
    return *s;
}

juce::Slider& ParamGrid::hslider(const juce::String& id, const juce::String& label, int gx, int gy, int gw, bool perLoop)
{
    auto* s = new juce::Slider();
    owned.emplace_back(s);
    s->setSliderStyle(juce::Slider::LinearHorizontal);
    s->setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    s->setTextBoxStyle(juce::Slider::TextBoxRight, false, 52, 18);
    place(*s, gx, gy, gw, label.isEmpty() ? bH : sH, id.isNotEmpty() ? paramTargetFn(id, perLoop) : std::function<int()>(), label);
    if (id.isNotEmpty()) {
        if (perLoop) loopBinds.push_back({ 0, id, s });
        else sAtt.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(proc.apvts, id, *s));
    }
    return *s;
}

juce::ComboBox& ParamGrid::combo(const juce::String& id, const juce::String& label, int gx, int gy, int gw, bool perLoop,
                                 std::vector<std::pair<int, juce::String>> headings)
{
    auto* c = new juce::ComboBox();
    owned.emplace_back(c);
    if (auto* prm = dynamic_cast<juce::AudioParameterChoice*>(proc.apvts.getParameter(firstId(id, perLoop)))) {
        size_t h = 0;
        for (int k = 0; k < prm->choices.size(); ++k) {
            while (h < headings.size() && headings[h].first == k) c->addSectionHeading(headings[h++].second);
            c->addItem(prm->choices[k], k + 1);
        }
        if (auto* prm2 = proc.apvts.getParameter(firstId(id, perLoop))) c->setTooltip(prm2->getName(60).trimCharactersAtEnd(" 1"));
    }
    place(*c, gx, gy, gw, cH, paramTargetFn(id, perLoop), label);
    if (perLoop) loopBinds.push_back({ 1, id, c });
    else cAtt.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(proc.apvts, id, *c));
    return *c;
}

juce::TextButton& ParamGrid::toggle(const juce::String& id, const juce::String& text, int gx, int gy, int gw, int gh, bool perLoop)
{
    auto* b = new juce::TextButton(text);
    owned.emplace_back(b);
    styleToggle(*b);
    if (auto* prm = proc.apvts.getParameter(firstId(id, perLoop))) b->setTooltip(prm->getName(60).trimCharactersAtEnd(" 1"));
    place(*b, gx, gy, gw, gh * bH, paramTargetFn(id, perLoop));
    if (perLoop) loopBinds.push_back({ 2, id, b });
    else bAtt.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(proc.apvts, id, *b));
    return *b;
}

juce::TextButton& ParamGrid::action(int a, const juce::String& text, int gx, int gy, int gw, int gh)
{
    auto* b = new juce::TextButton(text);
    owned.emplace_back(b);
    auto& P = proc;
    std::function<int()> tgt = a >= 1000 ? std::function<int()>([a] { return a; })
                                         : std::function<int()>([&P, a] { return P.selectedLoop.load() * 64 + a; });
    b->onClick = [this, a] { const int id = a >= 1000 ? a : proc.selectedLoop.load() * 64 + a; proc.sendAction(id, true); proc.sendAction(id, false); };
    b->setTooltip(proc.describeTarget(a >= 1000 ? a : a).upToLastOccurrenceOf(" looper", false, false));
    place(*b, gx, gy, gw, gh * bH, tgt);
    return *b;
}

juce::TextButton& ParamGrid::momentary(int a, const juce::String& text, int gx, int gy, int gw, int gh)
{
    auto* b = new juce::TextButton(text);
    owned.emplace_back(b);
    auto& P = proc;
    std::function<int()> tgt = a >= 1000 ? std::function<int()>([a] { return a; })
                                         : std::function<int()>([&P, a] { return P.selectedLoop.load() * 64 + a; });
    auto state = std::make_shared<std::pair<bool, int>>(false, 0);
    b->onStateChange = [this, b, a, state] {
        const bool down = b->isDown();
        if (down == state->first) return;
        state->first = down;
        if (down) state->second = a >= 1000 ? a : proc.selectedLoop.load() * 64 + a;
        proc.sendAction(state->second, down);
    };
    b->setTooltip(proc.describeTarget(a).upToLastOccurrenceOf(" looper", false, false) + " (mantener)");
    place(*b, gx, gy, gw, gh * bH, tgt);
    return *b;
}

void ParamGrid::section(const juce::String& text, int gx, int gy, int gw) { texts.push_back({ text, gx, gy, gw, 1, true }); }
void ParamGrid::card(const juce::String& title, int gx, int gy, int gw, int gh, juce::Colour accent) { cards.push_back({ title, gx, gy, gw, gh, accent }); }
void ParamGrid::note(const juce::String&, int, int, int, int) {}   // sin textos largos en la ventana: la ayuda va en el manual y en los tooltips

void ParamGrid::attach(int l)
{
    if (l == curLoop) return;
    curLoop = l;
    sAttL.clear(); cAttL.clear(); bAttL.clear();
    const auto s = juce::String(l + 1);
    for (auto& b : loopBinds) {
        if (b.kind == 0) sAttL.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(proc.apvts, b.id + s, *static_cast<juce::Slider*>(b.c)));
        else if (b.kind == 1) cAttL.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(proc.apvts, b.id + s, *static_cast<juce::ComboBox*>(b.c)));
        else bAttL.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(proc.apvts, b.id + s, *static_cast<juce::Button*>(b.c)));
    }
}

void ParamGrid::refresh() { for (auto& f : refreshers) f(); }

void ParamGrid::resized()
{
    int maxX = 0;
    for (auto& it : items) maxX = juce::jmax(maxX, it.gx + it.gw);
    for (auto& t : texts) maxX = juce::jmax(maxX, t.gx + t.gw);
    for (auto& c : cards) maxX = juce::jmax(maxX, c.gx + c.gw);
    ox = centred ? juce::jmax(0, (getWidth() - maxX * cw) / 2) : 0;
    for (auto& it : items) {
        auto r = cell(it.gx, it.gy, it.gw, it.gh);
        if (it.label.isNotEmpty()) r.removeFromTop(13);
        if (dynamic_cast<juce::ComboBox*>(it.c) != nullptr) r = r.withHeight(juce::jmin(r.getHeight(), 24));
        it.c->setBounds(r);
    }
}

void ParamGrid::paint(juce::Graphics& g)
{
    for (auto& c : cards) {
        auto r = juce::Rectangle<int>(ox + c.gx * cw, oy + c.gy * ch - (oy > 0 ? 6 : 0), c.gw * cw, c.gh * ch + (oy > 0 ? 6 : 0)).reduced(2, 1).toFloat();
        g.setColour(kCard);
        g.fillRoundedRectangle(r, 8.0f);
        g.setColour(kLine.withAlpha(0.6f));
        g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.0f);
        if (c.title.isNotEmpty()) {
            const auto col = c.accent.isTransparent() ? kAccent : c.accent;
            g.setColour(col.withAlpha(0.9f));
            const float ty = oy > 0 ? 3.0f : 4.0f;
            g.fillRoundedRectangle(r.getX() + 10.0f, r.getY() + ty + 3.0f, 3.0f, 9.0f, 1.5f);
            g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
            auto up = c.title.toUpperCase();
            const char* lo[] = { "\xc3\xa1", "\xc3\xa9", "\xc3\xad", "\xc3\xb3", "\xc3\xba", "\xc3\xb1" };
            const char* hi[] = { "\xc3\x81", "\xc3\x89", "\xc3\x8d", "\xc3\x93", "\xc3\x9a", "\xc3\x91" };
            for (int q = 0; q < 6; ++q) up = up.replace(juce::String::fromUTF8(lo[q]), juce::String::fromUTF8(hi[q]));
            g.drawText(up, juce::Rectangle<float>(r.getX() + 18.0f, r.getY() + ty, r.getWidth() - 24.0f, 15.0f), juce::Justification::centredLeft);
        }
    }
    for (auto& t : texts) {
        auto r = cell(t.gx, t.gy, t.gw, t.gh);
        if (t.header) {
            g.setColour(kAccent.withAlpha(0.85f));
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            const int tw = juce::GlyphArrangement::getStringWidthInt(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)), t.text.toUpperCase());
            g.drawText(t.text.toUpperCase(), r, juce::Justification::centredLeft);
            g.setColour(kPanel2);
            g.fillRect(r.getX() + tw + 8, r.getCentreY(), juce::jmax(0, r.getWidth() - tw - 8), 1);
        } else {
            g.setColour(kDim);
            g.setFont(juce::FontOptions(11.0f));
            g.drawFittedText(t.text, r.reduced(2, 0), juce::Justification::centredLeft, juce::jmax(1, r.getHeight() / 13));
        }
    }
    g.setColour(kDim);
    g.setFont(juce::FontOptions(10.5f));
    for (auto& it : items) {
        if (it.label.isEmpty()) continue;
        auto r = cell(it.gx, it.gy, it.gw, it.gh).removeFromTop(13);
        g.drawText(it.label, r, it.gw == 1 ? juce::Justification::centred : juce::Justification::centredLeft, true);
    }
}

// =====================================================================
// tira de looper
// =====================================================================

LoopStrip::LoopStrip(LareiraProcessor& p, int index, std::vector<Learnable>& learn) : proc(p), idx(index)
{
    for (const auto& c : kCmds) {
        auto* b = cmdButtons.add(new juce::TextButton(c.label));
        const int id = idx * 64 + c.action;
        b->onClick = [this, id] { proc.sendAction(id, true); };
        b->setTooltip(juce::String(c.tip) + "   MIDI: " + LareiraProcessor::noteName(
            (int) proc.apvts.getRawParameterValue("ctrlbase")->load() + c.ctrl));
        addAndMakeVisible(b);
        learn.push_back({ b, [id] { return id; } });
    }
    auto knob = [this](juce::Slider& s) {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 56, 14);
        addAndMakeVisible(s);
    };
    knob(level); knob(pan); knob(feedback);
    level.setNumDecimalPlacesToDisplay(1);
    pan.setNumDecimalPlacesToDisplay(2);
    feedback.setNumDecimalPlacesToDisplay(2);
    for (auto* b : { &syncBtn, &kbdButton }) { styleToggle(*b); addAndMakeVisible(b); }
    syncBtn.setTooltip("Sincronia del looper (con la fuente de sincronia global)");
    kbdButton.setTooltip("Marca el looper: lo transpone el teclado en el modo 'Teclado -> loops marcados', entra en el BOUNCE y recibe los comandos de grupo");
    selBtn.setButtonText(juce::String(idx + 1));
    selBtn.setTooltip("Seleccionar el looper " + juce::String(idx + 1));
    selBtn.onClick = [this] { proc.selectedLoop = idx; };
    addAndMakeVisible(selBtn);
    auto s = juce::String(idx + 1);
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    using BA = juce::AudioProcessorValueTreeState::ButtonAttachment;
    aLevel = std::make_unique<SA>(proc.apvts, "level" + s, level);
    aPan = std::make_unique<SA>(proc.apvts, "pan" + s, pan);
    aFb = std::make_unique<SA>(proc.apvts, "fb" + s, feedback);
    aSync = std::make_unique<BA>(proc.apvts, "lsync" + s, syncBtn);
    aKbd = std::make_unique<BA>(proc.apvts, "kbd" + s, kbdButton);
    auto& P = proc;
    learn.push_back({ &level, [&P, s] { return paramTarget(P, "level" + s); } });
    learn.push_back({ &pan, [&P, s] { return paramTarget(P, "pan" + s); } });
    learn.push_back({ &feedback, [&P, s] { return paramTarget(P, "fb" + s); } });
    learn.push_back({ &syncBtn, [&P, s] { return paramTarget(P, "lsync" + s); } });
    learn.push_back({ &kbdButton, [i = idx] { return i * 64 + AcMark; } });
    learn.push_back({ &selBtn, [i = idx] { return i * 64 + AcSelect; } });
}

void LoopStrip::mouseDown(const juce::MouseEvent&) { proc.selectedLoop = idx; }

void LoopStrip::resized()
{
    auto r = getLocalBounds().reduced(12, 8).withTrimmedLeft(4);
    auto bottom = r.removeFromBottom(28);
    r.removeFromBottom(8);
    infoArea = r.removeFromLeft(84);
    selBtn.setBounds(infoArea.getX(), infoArea.getY(), 34, 30);
    knobArea = r.removeFromRight(186);
    auto tg = r.removeFromRight(96).reduced(10, 0);
    const int th = 24, gap = 8, y0 = tg.getCentreY() - th - gap / 2;
    syncBtn.setBounds(tg.getX(), y0, tg.getWidth(), th);
    kbdButton.setBounds(tg.getX(), y0 + th + gap, tg.getWidth(), th);
    semisArea = r.removeFromRight(72);
    waveArea = r.reduced(8, 0);
    auto kn = knobArea.withTrimmedTop(14);
    level.setBounds(kn.removeFromLeft(62).reduced(2, 0));
    pan.setBounds(kn.removeFromLeft(62).reduced(2, 0));
    feedback.setBounds(kn.removeFromLeft(62).reduced(2, 0));
    const int n = juce::jmax(1, cmdButtons.size());
    const int bw = bottom.getWidth() / n;
    for (int i = 0; i < cmdButtons.size(); ++i) cmdButtons[i]->setBounds(bottom.getX() + i * bw + 2, bottom.getY(), bw - 4, bottom.getHeight());
}

void LoopStrip::refresh()
{
    auto& S = proc.status[(size_t) idx];
    cmdButtons[14]->setColour(juce::TextButton::buttonColourId,
        S.stopped.load() ? juce::Colour(0xff5b5e66) : (S.stopPending.load() ? juce::Colour(0xffd9a13b) : kPanel2));
    cmdButtons[15]->setColour(juce::TextButton::buttonColourId,
        S.seqRec.load() ? juce::Colour(0xffe5484d) : (S.seqOn.load() ? juce::Colour(0xff46a758) : kPanel2));
    const bool sel = proc.selectedLoop.load() == idx;
    selBtn.setColour(juce::TextButton::buttonColourId, sel ? kLoopCol[idx].withAlpha(0.28f) : kPanel2);
    selBtn.setColour(juce::TextButton::textColourOffId, kLoopCol[idx]);
    const double now = juce::Time::getMillisecondCounterHiRes();
    const int ver = S.loopVersion.load();
    const float len = S.lenSecs.load();
    const bool editing = S.state == StOverdubbing || S.state == StReplacing || S.state == StSubstitute;
    const bool partChanged = lastPart != S.part.load();
    lastPart = S.part.load();
    if (ver != waveVersion || len != lastLen || partChanged || (editing && now - lastWaveTime > 400.0)) {
        const int pts = juce::jmax(16, waveArea.getWidth());
        wave.assign((size_t) pts * 2, 0.0f);
        if (proc.readWaveform(idx, wave.data(), pts) == 0) wave.clear();
        waveVersion = ver; lastLen = len; lastWaveTime = now;
    }
    repaint();
}

bool LoopStrip::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (auto& f : files)
        if (f.endsWithIgnoreCase(".wav") || f.endsWithIgnoreCase(".aif") || f.endsWithIgnoreCase(".aiff")
            || f.endsWithIgnoreCase(".flac") || f.endsWithIgnoreCase(".ogg") || f.endsWithIgnoreCase(".mp3"))
            return true;
    return false;
}

void LoopStrip::filesDropped(const juce::StringArray& files, int, int)
{
    dragOver = false;
    juce::String err;
    if (files.size() > 0 && proc.importFile(idx, juce::File(files[0]), err))
        dropMsg = "cargado: " + juce::File(files[0]).getFileName();
    else
        dropMsg = "no se pudo cargar: " + err;
    dropMsgTime = juce::Time::getMillisecondCounterHiRes();
    repaint();
}

void LoopStrip::paint(juce::Graphics& g)
{
    auto& S = proc.status[(size_t) idx];
    const int st = S.state.load();
    const bool sel = proc.selectedLoop.load() == idx;
    const float len = S.lenSecs.load();
    const auto sfx = juce::String(idx + 1);
    auto P = [this, &sfx](const char* id) { return proc.apvts.getRawParameterValue(juce::String(id) + sfx)->load(); };

    const auto lc = kLoopCol[idx];
    g.setColour(kPanel);
    g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2.0f), 9.0f);
    g.setColour(lc.withAlpha(sel ? 0.95f : 0.45f));
    g.fillRoundedRectangle(4.0f, 12.0f, 3.5f, (float) getHeight() - 24.0f, 1.75f);
    if (sel) { g.setColour(lc.withAlpha(0.65f)); g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(2.5f), 9.0f, 1.5f); }

    // info: partes, estado, longitud
    auto r = infoArea.withTrimmedLeft(40);
    const int np = proc.numParts.load();
    if (np > 1) {
        const int actP = S.part.load(), pend = S.pendingPart.load(), used = S.partsUsed.load();
        auto pr = r.removeFromTop(16);
        for (int p = 0; p < np; ++p) {
            auto b = pr.removeFromLeft(9).toFloat();
            g.setColour(p == actP ? kAccent : ((used >> p) & 1) ? juce::Colour(0xff4a4e57) : kPanel2);
            g.fillRoundedRectangle(b.reduced(0.5f, 3.0f), 2.0f);
            if (p == pend) { g.setColour(kAccent); g.drawRoundedRectangle(b.reduced(0.5f, 3.0f), 2.0f, 1.0f); }
        }
    } else r.removeFromTop(16);
    auto info = infoArea.withTrimmedTop(38);
    auto badge = info.removeFromTop(20).withWidth(76);
    const bool stopped = S.stopped.load();
    g.setColour(stopped ? juce::Colour(0xff5b5e66) : stateColour(st));
    g.fillRoundedRectangle(badge.toFloat(), 4.0f);
    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawFittedText(stopped && st != StOff ? juce::String("STOP") : stateName(st), badge, juce::Justification::centred, 1);
    g.setColour(kDim);
    g.setFont(juce::FontOptions(11.0f));
    g.drawText(len > 0 ? juce::String(len, 2) + " s" : "--", info.removeFromTop(16), juce::Justification::centredLeft);
    {
        const float pk = juce::jlimit(0.0f, 1.0f, S.peak.load());
        auto m = info.removeFromTop(6).withWidth(76).toFloat();
        g.setColour(kPanel2); g.fillRoundedRectangle(m, 2.0f);
        g.setColour(pk > 0.98f ? juce::Colour(0xffe5484d) : kAccent.withAlpha(0.8f));
        g.fillRoundedRectangle(m.withWidth(m.getWidth() * pk), 2.0f);
    }

    // forma de onda
    g.setColour(kBg);
    g.fillRoundedRectangle(waveArea.toFloat(), 6.0f);
    g.setColour(kLine.withAlpha(0.5f));
    g.drawRoundedRectangle(waveArea.toFloat().reduced(0.5f), 6.0f, 1.0f);
    const int pts = (int) wave.size() / 2;
    const auto wa = waveArea;
    if (pts > 0) {
        const float cy = (float) wa.getCentreY(), hh = wa.getHeight() * 0.45f;
        g.setColour((st == StPlaying || st == StOff ? lc : stateColour(st)).withAlpha(stopped ? 0.35f : 0.75f));
        for (int x = 0; x < wa.getWidth() && x < pts; ++x) {
            const float mn = juce::jlimit(-1.0f, 1.0f, wave[(size_t) (2 * x)]);
            const float mx = juce::jlimit(-1.0f, 1.0f, wave[(size_t) (2 * x + 1)]);
            g.drawVerticalLine(wa.getX() + x, cy - mx * hh, cy - mn * hh + 1.0f);
        }
        const float cyc = S.cycleSecs.load();
        if (cyc > 0.0f && len > cyc * 1.5f) {
            g.setColour(kDim.withAlpha(0.5f));
            for (float t = cyc; t < len - 1e-3f; t += cyc)
                g.drawVerticalLine(wa.getX() + (int) (t / len * wa.getWidth()), (float) wa.getY(), (float) wa.getBottom());
        }
    }
    if (len > 0.0f) {
        // recorte, ventana libre y pasos
        const float ta = proc.trimA[(size_t) idx].load(), tb = proc.trimB[(size_t) idx].load();
        g.setColour(juce::Colours::black.withAlpha(0.55f));
        if (ta > 0.0f) g.fillRect(wa.withWidth((int) (ta / len * wa.getWidth())));
        if (tb > 0.0f) { const int w = (int) (tb / len * wa.getWidth()); g.fillRect(wa.withTrimmedLeft(wa.getWidth() - w)); }
        const float wl = P("wlen");
        if (wl < 0.999f) {
            const float wp = P("wpos");
            g.setColour(juce::Colour(0xff3bb7c4).withAlpha(0.18f));
            const int x0 = wa.getX() + (int) (wp * wa.getWidth()), w = juce::jmax(2, (int) (wl * wa.getWidth()));
            g.fillRect(x0, wa.getY(), juce::jmin(w, wa.getRight() - x0), wa.getHeight());
            if (x0 + w > wa.getRight()) g.fillRect(wa.getX(), wa.getY(), x0 + w - wa.getRight(), wa.getHeight());
        }
        const int sn = S.stepNow.load();
        if (sn >= 0) {
            const float cyc = S.cycleSecs.load() > 0.0f ? juce::jmin(S.cycleSecs.load(), len) : len;
            const float cw = cyc / len * wa.getWidth() / 16.0f;
            g.setColour(kAccent.withAlpha(0.22f));
            g.fillRect((float) wa.getX() + sn * cw, (float) wa.getBottom() - 5.0f, cw - 1.0f, 4.0f);
        }
    }
    {
        const auto nm = proc.libraryName(idx);
        if (nm.isNotEmpty()) { g.setColour(kDim); g.setFont(juce::FontOptions(10.0f)); g.drawText(nm, wa.reduced(6, 3).removeFromTop(12), juce::Justification::centredRight); }
    }
    if (len > 0.0f && !S.stretching.load()) {
        const float x = wa.getX() + juce::jlimit(0.0f, 1.0f, S.posSecs.load() / len) * wa.getWidth();
        g.setColour(juce::Colours::white.withAlpha(0.85f));
        g.drawVerticalLine((int) x, (float) wa.getY(), (float) wa.getBottom());
    } else if (st == StRecording) {
        g.setColour(stateColour(st));
        g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        g.drawText("grabando " + juce::String(S.posSecs.load(), 1) + " s", wa, juce::Justification::centred);
    }

    // avisos (arriba a la izquierda de la onda)
    {
        juce::String note; juce::Colour nc = kAccent;
        if (S.msgCount.load() != seenMsg) { seenMsg = S.msgCount.load(); msgT = juce::Time::getMillisecondCounterHiRes(); }
        const bool showMsg = juce::Time::getMillisecondCounterHiRes() - msgT < 2500.0 && S.msg.load() != 0;
        if (S.cueOn.load()) { note = "CUE"; nc = juce::Colour(0xff3bb7c4); }
        else if (S.recLeftSecs.load() > 0.0f) { note = "faltan " + juce::String(S.recLeftSecs.load(), 1) + " s"; nc = juce::Colour(0xffe5484d); }
        else if (S.ovrLeft.load() > 0) { note = "overdub: " + juce::String(S.ovrLeft.load()) + " vuelta(s)"; nc = stateColour(StOverdubbing); }
        else if (S.frozen.load()) note = "congelado";
        else if (S.fixing.load()) note = "trabajando...";
        else if (showMsg) note = LareiraProcessor::describeMsg(S.msg.load());
        else if (S.stretching.load()) note = "tempo x" + juce::String(S.factor.load(), 2);
        else if (S.countIn.load() > 0) { note = "cuenta: " + juce::String(S.countIn.load()); nc = juce::Colour(0xffe5484d); }
        else if (S.stopPending.load()) note = "para al final";
        else if (S.pendingPart.load() >= 0) note = "parte " + juce::String::charToString((juce::juce_wchar) ('A' + S.pendingPart.load())) + " al final";
        else if (S.waiting.load()) note = st == StWaitStart ? "esperando senal/sync" : "esperando sync";
        else if (S.tape.load()) { note = "cinta (varispeed)"; nc = kDim; }
        else if ((int) P("fan") > 0) { note = "vuelta " + juce::String(S.wraps.load() + 1) + "/" + juce::String((int) P("fan")); nc = kDim; }
        if (note.isNotEmpty()) {
            g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
            auto nr = wa.reduced(6, 3).removeFromTop(13);
            g.setColour(kBg.withAlpha(0.7f)); g.fillRect(nr.withWidth(juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(), note) + 6));
            g.setColour(nc); g.drawText(note, nr.translated(3, 0), juce::Justification::centredLeft);
        }
        // insignias de lo que esta activo
        juce::StringArray tags;
        if (P("stepon") > 0.5f) tags.add("PASOS");
        if (P("autoprob") > 0.0f) tags.add("AUTO");
        if (P("h1lvl") + P("h2lvl") + P("h3lvl") > 0.0f) tags.add("CAB");
        if (P("resetbars") > 0.5f) tags.add("RST");
        if ((int) P("input") >= kNumLoops) tags.add("<-L" + juce::String((int) P("input") - kNumLoops + 1));
        if (tags.size() > 0) {
            g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
            g.setColour(kDim);
            g.drawText(tags.joinIntoString(" "), wa.reduced(6, 3).removeFromBottom(12), juce::Justification::centredRight);
        }
    }

    // transposicion
    auto fmt = [](int v) { return v > 0 ? "+" + juce::String(v) : juce::String(v); };
    auto sa = semisArea;
    const int sem = S.semis.load(), want = S.wantSemis.load();
    const int cn = S.chordN.load();
    if (cn > 1) {
        juce::String t;
        for (int c = 0; c < cn && c < 4; ++c) t << (c ? " " : "") << fmt(S.chord[(size_t) c].load());
        g.setColour(kAccent);
        g.setFont(juce::FontOptions(cn > 3 ? 12.0f : 15.0f, juce::Font::bold));
        g.drawFittedText(t, sa.removeFromTop(sa.getHeight() - 28), juce::Justification::centred, 2);
    } else {
        g.setColour(sem != 0 ? kAccent : kText);
        g.setFont(juce::FontOptions(26.0f, juce::Font::bold));
        g.drawText(fmt(sem), sa.removeFromTop(sa.getHeight() - 28), juce::Justification::centred);
    }
    g.setFont(juce::FontOptions(10.0f));
    g.setColour(kDim);
    if (cn <= 1 && want != sem && !S.tape.load()) g.drawText("-> " + juce::String(want) + (S.priming.load() ? " ..." : ""), sa.removeFromTop(14), juce::Justification::centred);
    else g.drawText(S.tape.load() ? "cinta" : S.fromCache.load() ? "cache" : (cn > 1 ? "acorde" : "semitonos"), sa.removeFromTop(14), juce::Justification::centred);
    {
        const int cr = S.cacheReady.load();
        g.setColour(cr > 0 ? juce::Colour(0xff46a758).withAlpha(0.85f) : kDim);
        g.drawText("cache " + juce::String(cr), sa.removeFromTop(14), juce::Justification::centred);
    }

    if (dragOver) {
        g.setColour(kAccent.withAlpha(0.18f)); g.fillRoundedRectangle(wa.toFloat(), 5.0f);
        g.setColour(kAccent); g.drawText("soltar para cargar en el looper " + sfx, wa, juce::Justification::centred);
    } else if (dropMsg.isNotEmpty() && juce::Time::getMillisecondCounterHiRes() - dropMsgTime < 3000.0) {
        g.setColour(kAccent); g.drawText(dropMsg, wa.reduced(8).removeFromBottom(16), juce::Justification::centredLeft);
    }

    g.setColour(kDim);
    g.setFont(juce::FontOptions(10.5f));
    g.drawText("Nivel", knobArea.getX(), knobArea.getY(), 62, 12, juce::Justification::centred);
    g.drawText("Pan", knobArea.getX() + 62, knobArea.getY(), 62, 12, juce::Justification::centred);
    g.drawText("Feedback", knobArea.getX() + 124, knobArea.getY(), 62, 12, juce::Justification::centred);
}

// =====================================================================
// panel del looper seleccionado
// =====================================================================

static const char* kDetailTabs[] = { "MEZCLA", "FX", "CINTA", "TIEMPO", "EDICI\xc3\x93N", "PASOS", "CABEZALES" };

DetailPanel::DetailPanel(LareiraProcessor& p, std::vector<Learnable>& learn) : proc(p)
{
    const int CW = 90, CH = 16;
    for (int k = 0; k < 7; ++k) {
        auto* t = tabs.add(new juce::TextButton(U(kDetailTabs[k])));
        t->setColour(juce::TextButton::buttonOnColourId, kOn);
        t->setColour(juce::TextButton::textColourOnId, kAccent);
        t->onClick = [this, k] { setPage(k); };
        addAndMakeVisible(t);
        auto* g = pages.add(new ParamGrid(proc, learn, CW, CH, true));
        addChildComponent(g);
    }
    auto& P = proc;
    // reset de parametros del looper (cabecera)
    resetBtn.setButtonText("RESET");
    resetBtn.setTooltip(U("Reset de parámetros: devuelve todos los parámetros del looper (y sus pasos) a su valor por defecto. El audio no se toca."));
    resetBtn.onClick = [this] { const int id = proc.selectedLoop.load() * 64 + AcResetParams; proc.sendAction(id, true); proc.sendAction(id, false); };
    addAndMakeVisible(resetBtn);
    learn.push_back({ &resetBtn, [&P] { return P.selectedLoop.load() * 64 + AcResetParams; } });

    // ---- MEZCLA ----
    {
        auto& G = *pages[0];
        G.card(U("Nivel, afinación, dinámica y envíos"), 0, 0, 8, 8);
        G.knob("level", "Nivel", 0, 1); G.knob("pan", "Pan", 1, 1); G.knob("fb", "Feedback", 2, 1); G.knob("transp", "Transp.", 3, 1);
        G.knob("fine", "Fina", 4, 1); G.knob("comp", "Compresor", 5, 1); G.knob("delsend", "Env. delay", 6, 1); G.knob("revsend", "Env. reverb", 7, 1);
        G.card("Aislador", 0, 8, 4, 8);
        G.knob("isolo", "Graves", 0, 9); G.knob("isomid", "Medios", 1, 9); G.knob("isohi", "Agudos", 2, 9); G.knob("lofi", "Lo-fi", 3, 9);
        G.card(U("Estéreo"), 4, 8, 4, 8);
        G.knob("phase", "Fase", 4, 9); G.knob("skew", "Skew", 5, 9); G.knob("width", "Ancho", 6, 9);
        G.card("Entrada y transporte", 0, 16, 8, 9);
        G.combo("input", "Entrada que graba", 0, 17); G.combo("startmode", "Arranque", 2, 17); G.combo("stopmode", "Parada", 4, 17); G.combo("pgroup", "Grupo exclusivo", 6, 17);
        G.toggle("lsync", "SYNC", 0, 21); G.toggle("kbd", "TECLADO", 1, 21); G.toggle("restart", "DESDE EL INICIO", 2, 21, 2);
        G.toggle("fbplay", "DESVANECER", 4, 21, 2);
        auto& play = G.action(AcPlayStop, "PLAY/STOP", 6, 21, 2);
        G.refreshers.push_back([&P, &play] { play.setColour(juce::TextButton::buttonColourId, P.status[(size_t) P.selectedLoop.load()].stopped.load() ? juce::Colour(0xff5b5e66) : kPanel2); });
    }
    // ---- FX ----
    {
        auto& G = *pages[1];
        G.card(U("Filtro, saturación y modulación"), 0, 0, 8, 8);
        G.knob("filt", "Filtro LP|HP", 0, 1); G.knob("filtres", "Resonancia", 1, 1); G.knob("drive", "Drive", 2, 1);
        G.knob("chorus", "Chorus", 3, 1); G.knob("flanger", "Flanger", 4, 1); G.knob("ring", "Ring mod", 5, 1); G.knob("ringfreq", "Frec. ring", 6, 1);
        G.knob("tremdepth", U("Prof. trémolo"), 7, 1);
        G.card("Ritmo y movimiento", 0, 8, 8, 12);
        auto& stut = G.momentary(AcStutter, "STUTTER", 0, 10); G.combo("stutdiv", U("División"), 1, 9);
        G.toggle("scr", "SCRAMBLE", 3, 10); G.combo("scrdiv", U("División"), 4, 9);
        G.action(AcVinyl, "VINYL", 6, 10);
        auto& frz = G.momentary(AcFreeze, "CONGELAR", 7, 10);
        G.toggle("tape", "TAPE STOP", 0, 14); G.knob("tapetime", "Tiempo", 1, 13);
        G.combo("slicer", "Slicer", 2, 13); G.knob("slicedepth", "Prof.", 4, 13);
        G.combo("trem", U("Trémolo"), 5, 13); G.toggle("trempan", "AUTOPAN", 7, 14);
        G.card("Ventanas", 0, 20, 8, 8);
        G.combo("win", U("Ventana rítmica"), 0, 21); G.knob("winstart", "Inicio", 2, 21);
        G.knob("wpos", "Libre: inicio", 4, 21); G.knob("wlen", "Libre: long.", 5, 21);
        G.refreshers.push_back([&P, &stut, &frz] {
            const auto s = juce::String(P.selectedLoop.load() + 1);
            const bool on = P.apvts.getRawParameterValue("stut" + s)->load() > 0.5f;
            stut.setColour(juce::TextButton::buttonColourId, on ? kOn : kPanel2);
            stut.setColour(juce::TextButton::textColourOffId, on ? kAccent : kText);
            frz.setColour(juce::TextButton::buttonColourId, P.status[(size_t) P.selectedLoop.load()].frozen.load() ? kOn : kPanel2);
        });
    }
    // ---- CINTA ----
    {
        auto& G = *pages[2];
        G.card(U("Cinta: wow, flutter y saturación"), 0, 0, 8, 8);
        auto& on = G.toggle("tapeon", "CINTA", 0, 3);
        on.setTooltip(U("Enciende el modelo de cinta (wow, flutter, saturación, siseo, edad, huecos y desintegración)"));
        std::vector<juce::Component*> tk {
            &G.knob("wow", "Wow", 1, 1), &G.knob("wowrate", "Vel. wow", 2, 1), &G.knob("flutter", "Flutter", 3, 1), &G.knob("flutrate", "Vel. flutter", 4, 1),
            &G.knob("tsat", U("Saturación"), 5, 1), &G.knob("thiss", "Siseo", 6, 1), &G.knob("tage", "Edad", 7, 1) };
        G.card(U("Degradación del loop"), 0, 8, 8, 8);
        tk.push_back(&G.knob("tdrop", "Huecos", 0, 9)); tk.push_back(&G.knob("tdisint", U("Desintegración"), 1, 9)); tk.push_back(&G.knob("tdisvel", "Velocidad", 2, 9));
        G.refreshers.push_back([&P, tk] {
            const bool on = P.apvts.getRawParameterValue("tapeon" + juce::String(P.selectedLoop.load() + 1))->load() > 0.5f;
            for (auto* c : tk) c->setAlpha(on ? 1.0f : 0.4f);
        });
        G.knob("wear", U("Desgaste rápido"), 4, 9); G.toggle("wearprog", "PROGRESIVO", 5, 11, 2);
        auto* dl = new juce::Label();
        dl->setFont(juce::FontOptions(11.0f, juce::Font::bold));
        dl->setColour(juce::Label::textColourId, kDim);
        dl->setJustificationType(juce::Justification::centredLeft);
        G.place(*dl, 5, 13, 3, 2);
        owned_.emplace_back(dl);
        G.refreshers.push_back([&P, dl] {
            const int l = P.selectedLoop.load();
            const float d = P.disint[(size_t) l].load();
            dl->setText(d > 0.0005f ? U("desintegrado ") + juce::String(juce::roundToInt(d * 100.0f)) + " %" : juce::String(), juce::dontSendNotification);
        });
        G.card("Paradas de cinta", 0, 16, 8, 8);
        G.toggle("tape", "TAPE STOP", 0, 19); G.knob("tapetime", "Tiempo", 1, 17); G.action(AcVinyl, "VINYL", 2, 19);
        G.knob("filt", "Filtro LP|HP", 4, 17); G.knob("lofi", "Lo-fi", 5, 17);
    }
    // ---- TIEMPO ----
    {
        auto& G = *pages[3];
        G.card(U("Velocidad y posición"), 0, 0, 8, 12);
        G.combo("speed", "Tiempo", 0, 1);
        G.action(AcHalf, "1/2", 2, 2); G.action(AcDouble, "x2", 3, 2);
        G.momentary(AcGate, "GATE", 4, 2);
        auto& fix = G.action(AcFixTempo, "FIJAR TEMPO", 5, 2, 2);
        G.action(AcResync, "RESYNC", 7, 2);
        G.knob("slip", "Slip", 0, 5);
        G.action(AcSlipBack, "<", 1, 7); G.action(AcSlipFwd, ">", 2, 7); G.action(AcSlipZero, "0", 3, 7);
        G.card("Automatismos", 0, 12, 8, 8);
        G.combo("resetbars", "Reiniciar cada", 0, 13); G.knob("ovrlaps", "OVR vueltas", 2, 13); G.knob("fan", "Encadenar", 3, 13);
        G.combo("faact", U("Acción encadenada"), 4, 13, 4);
        G.card(U("Secuencia de transposición y partes"), 0, 20, 8, 9);
        auto& sr = G.action(AcSeqRec, "SEQ REC", 0, 21, 2); auto& so = G.action(AcSeqOnOff, "SEQ ON/OFF", 2, 21, 2);
        auto& nx = G.action(AcNextPart, "PARTE SIG.", 4, 21, 2);
        juce::TextButton* pb[4];
        for (int k = 0; k < kMaxParts; ++k) pb[k] = &G.action(AcPartA + k, juce::String::charToString((juce::juce_wchar) ('A' + k)), k, 24);
        G.refreshers.push_back([&P, &fix, &sr, &so, &nx, pb] {
            const auto& S = P.status[(size_t) P.selectedLoop.load()];
            fix.setColour(juce::TextButton::buttonColourId, S.stretching.load() ? juce::Colour(0xffd9a13b) : kPanel2);
            sr.setColour(juce::TextButton::buttonColourId, S.seqRec.load() ? juce::Colour(0xffe5484d) : kPanel2);
            so.setColour(juce::TextButton::buttonColourId, S.seqOn.load() ? juce::Colour(0xff46a758) : kPanel2);
            const int np = P.numParts.load();
            nx.setEnabled(np > 1);
            for (int k = 0; k < kMaxParts; ++k) {
                pb[k]->setEnabled(k < np);
                const bool on = k == S.part.load();
                pb[k]->setColour(juce::TextButton::buttonColourId, on ? kOn : kPanel2);
                pb[k]->setColour(juce::TextButton::textColourOffId, on || k == S.pendingPart.load() ? kAccent : kText);
            }
        });
    }
    // ---- EDICION ----
    {
        auto& G = *pages[4];
        G.card("Recorte", 0, 0, 8, 8);
        for (auto* t : { &trimA, &trimB }) {
            t->setSliderStyle(juce::Slider::LinearHorizontal);
            t->setTextBoxStyle(juce::Slider::TextBoxRight, false, 60, 18);
            t->setRange(0.0, 0.95, 0.0);
            t->textFromValueFunction = [this](double v) {
                const float len = loop >= 0 ? proc.status[(size_t) loop].lenSecs.load() : 0.0f;
                return juce::String(snapTo(v * len), 2) + " s";
            };
            t->onValueChange = [this] {
                if (loop < 0) return;
                const float len = proc.status[(size_t) loop].lenSecs.load();
                proc.trimA[(size_t) loop] = (float) snapTo(trimA.getValue() * len);
                proc.trimB[(size_t) loop] = (float) snapTo(trimB.getValue() * len);
            };
        }
        G.place(trimA, 0, 1, 4, 3, [&P] { return kTgtTrimBase + P.selectedLoop.load() * 2; }, "Recortar inicio");
        G.place(trimB, 4, 1, 4, 3, [&P] { return kTgtTrimBase + P.selectedLoop.load() * 2 + 1; }, "Recortar final");
        snap.setToggleState(true, juce::dontSendNotification);
        snap.onClick = [this] { trimA.onValueChange(); trimA.updateText(); trimB.updateText(); };
        G.place(snap, 0, 5, 3, 2);
        G.action(AcTrimApply, "RECORTAR", 3, 5, 2);
        G.card("Multiplicar y dividir", 0, 8, 8, 5);
        G.action(AcMul2, "x2", 0, 10); G.action(AcMul3, "x3", 1, 10); G.action(AcMul4, "x4", 2, 10);
        G.action(AcDiv2, "/2", 3, 10); G.action(AcDiv4, "/4", 4, 10);
        auto& und = G.action(AcUndoEdit, U("DESHACER EDICIÓN"), 5, 10, 3);
        G.card("Biblioteca", 0, 13, 8, 5);
        G.action(AcLibPrev, "<", 0, 15); G.action(AcLibNext, ">", 1, 15);
        libLabel.setFont(juce::FontOptions(11.0f));
        libLabel.setColour(juce::Label::textColourId, kDim);
        G.place(libLabel, 2, 15, 6, 2);
        G.card("Mantener pulsado", 0, 18, 8, 5);
        G.momentary(AcSusRec, "REC", 0, 20); G.momentary(AcSusOvr, "OVR", 1, 20); G.momentary(AcSusMute, "MUTE", 2, 20);
        G.momentary(AcSusRev, "REV", 3, 20); G.momentary(AcSusRpl, "RPL", 4, 20); G.momentary(AcSusHalf, "1/2", 5, 20);
        G.action(AcMulti, U("BOTÓN ÚNICO"), 6, 20, 2);
        G.refreshers.push_back([this, &und] {
            und.setEnabled(proc.hasBackup(loop));
            const int cnt = proc.libraryCount();
            const auto nm = proc.libraryName(loop);
            libLabel.setText(cnt == 0 ? U("Elige carpeta en SISTEMA > BIBLIOTECA...")
                                      : "(" + juce::String(cnt) + " ficheros) " + (nm.isEmpty() ? juce::String("-") : nm), juce::dontSendNotification);
            if (!trimA.isMouseButtonDown()) { const float len = proc.status[(size_t) loop].lenSecs.load(); if (len > 0.0f) trimA.setValue(proc.trimA[(size_t) loop].load() / len, juce::dontSendNotification); trimA.updateText(); }
            if (!trimB.isMouseButtonDown()) { const float len = proc.status[(size_t) loop].lenSecs.load(); if (len > 0.0f) trimB.setValue(proc.trimB[(size_t) loop].load() / len, juce::dontSendNotification); trimB.updateText(); }
        });
    }
    // ---- PASOS ----
    {
        auto& G = *pages[5];
        static const char* ln[] = { "TIPO", "SLICE", "PAN", "NIVEL" };
        for (int k = 0; k < 4; ++k) {
            laneBtn[k].setButtonText(ln[k]);
            laneBtn[k].setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff1f4a50));
            laneBtn[k].setColour(juce::TextButton::textColourOnId, juce::Colour(0xff6fd6e0));
            laneBtn[k].onClick = [this, k] { lane = k; for (int j = 0; j < 4; ++j) laneBtn[j].setToggleState(j == k, juce::dontSendNotification); for (auto& c : cells) c.repaint(); };
            laneBtn[k].setToggleState(k == 0, juce::dontSendNotification);
            G.place(laneBtn[k], k, 0, 1, 2);
        }
        G.toggle("stepon", "PASOS ON", 4, 0); G.toggle("cuerec", "REC CUE", 5, 0);
        G.action(AcStepRand, "AL AZAR", 6, 0); G.action(AcStepClear, "BORRAR", 7, 0);
        for (int k = 0; k < 16; ++k) {
            cells[k].owner = this; cells[k].idx = k;
            G.place(cells[k], k % 8, 3 + (k / 8) * 5, 1, 5, [this, k] { return kTgtStepBase + proc.selectedLoop.load() * 64 + lane * 16 + k; });
        }
        G.action(AcLockClear, "BORRAR P-LOCKS", 0, 13, 2);
        G.card(U("Efectos automáticos"), 0, 16, 8, 10);
        G.knob("autoprob", "Probabilidad", 0, 17); G.combo("autogrid", "Rejilla", 1, 17, 2);
        for (int k = 0; k < kNumStepFx; ++k)
            G.toggle("afx" + juce::String(k + 1) + "_", stepFxShort(k + 1), 3 + k % 5, 17 + (k / 5) * 2).setTooltip(U("Efecto automático: ") + stepFxName(k + 1));
        G.refreshers.push_back([this] { for (auto& c : cells) c.repaint(); });
    }
    // ---- CABEZALES ----
    {
        auto& G = *pages[6];
        G.card(U("Mezcla: loop original + cabezales → nivel del looper"), 0, 0, 8, 7);
        G.knob("hdry", "Loop original", 0, 1); G.knob("h1lvl", "Cabezal A", 1, 1); G.knob("h2lvl", "Cabezal B", 2, 1); G.knob("h3lvl", "Cabezal C", 3, 1);
        auto& mst = G.knob("level", "Nivel (master)", 5, 1);
        mst.setColour(juce::Slider::rotarySliderFillColourId, juce::Colours::white.withAlpha(0.85f));
        static const char* hn[] = { "Cabezal A", "Cabezal B", "Cabezal C" };
        static const juce::uint32 hc[] = { 0xff4ab8e0, 0xffb48be8, 0xffe8795a };
        const std::vector<std::pair<int, juce::String>> heads { { 0, "Regulares" }, { 10, "Irregulares" }, { 20, "Reverso: regulares" }, { 30, "Reverso: irregulares" } };
        for (int h = 0; h < 3; ++h) {
            const juce::String H = "h" + juce::String(h + 1);
            const int y = 7 + h * 8;
            G.card(hn[h], 0, y, 8, 8, juce::Colour(hc[h]));
            G.knob(H + "lvl", "Nivel", 0, y + 1).setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(hc[h]));
            G.combo(H + "rate", "Velocidad de lectura", 1, y + 2, 2, true, heads);
            G.knob(H + "off", "Desfase", 3, y + 1).setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(hc[h]));
            G.knob(H + "pan", "Pan", 4, y + 1).setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(hc[h]));
        }
    }

    setPage(0);
}

void DetailPanel::setPage(int p)
{
    page = juce::jlimit(0, pages.size() - 1, p);
    for (int k = 0; k < pages.size(); ++k) { pages[k]->setVisible(k == page); tabs[k]->setToggleState(k == page, juce::dontSendNotification); }
    repaint();
}

double DetailPanel::snapTo(double secs) const
{
    if (!snap.getToggleState() || loop < 0) return secs;
    const auto& S = proc.status[(size_t) loop];
    const double eighths = juce::jmax(1.0f, proc.apvts.getRawParameterValue("eighths")->load());
    double cyc = S.cycleSecs.load();
    if (cyc <= 0.0) cyc = S.lenSecs.load();
    const double e = cyc / eighths;
    return e > 0.0 ? std::round(secs / e) * e : secs;
}

void DetailPanel::resized()
{
    auto r = getLocalBounds().reduced(10, 8);
    auto top = r.removeFromTop(30);
    top.removeFromLeft(108);
    resetBtn.setBounds(top.removeFromRight(64).reduced(2, 2));
    top.removeFromRight(6);
    const int tw = top.getWidth() / juce::jmax(1, tabs.size());
    for (auto* t : tabs) t->setBounds(top.removeFromLeft(tw).reduced(2, 0));
    r.removeFromTop(10);
    for (auto* g : pages) g->setBounds(r);
}

void DetailPanel::refresh()
{
    const int l = juce::jlimit(0, kNumLoops - 1, proc.selectedLoop.load());
    if (l != loop) { loop = l; for (auto* g : pages) g->attach(l); repaint(); }
    pages[page]->refresh();
}

void DetailPanel::paint(juce::Graphics& g)
{
    g.setColour(kPanel);
    g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2.0f), 9.0f);
    const auto col = kLoopCol[juce::jlimit(0, 3, loop)];
    g.setColour(col);
    g.fillRoundedRectangle(16.0f, 13.0f, 4.0f, 20.0f, 2.0f);
    g.setFont(juce::FontOptions(17.0f, juce::Font::bold));
    g.drawText("LOOPER " + juce::String(loop + 1), 26, 8, 90, 30, juce::Justification::centredLeft);
}

void DetailPanel::StepCell::paint(juce::Graphics& g)
{
    static const juce::uint32 cols[StStepCount] = { 0xff25282e, 0xff5b5e66, 0xff3b6ec4, 0xff3bb7c4, 0xffe5793b, 0xffd65db1, 0xffa06ee0, 0xff46a758,
                                         0xffc4523b, 0xffe5a03b, 0xff6ec43b,
                                         0xffc47a3b, 0xff3b8fc4, 0xff7a3bc4, 0xffc43b5a, 0xff3bc49a, 0xff8a9a3b, 0xffc43ba0, 0xff3bc45a, 0xff9a6e4a, 0xff4a7a9a };
    auto& P = owner->processor();
    const int l = juce::jmax(0, owner->currentLoop());
    const int lane = owner->lane;
    const int t = juce::jlimit(0, (int) StStepCount - 1, P.steps[(size_t) l][(size_t) idx].load());
    const int v = P.stepLaneValue(l, lane, idx);
    const bool now = P.status[(size_t) l].stepNow.load() == idx;
    auto r = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(lane == 0 ? juce::Colour(cols[t]) : kPanel2);
    g.fillRoundedRectangle(r, 3.0f);
    if (lane == 2 && v != -999) {
        g.setColour(juce::Colour(0xff3bb7c4).withAlpha(0.7f));
        const float cx = r.getCentreX(), w = r.getWidth() * 0.5f * (float) v / 100.0f;
        g.fillRect(juce::Rectangle<float>(juce::jmin(cx, cx + w), r.getBottom() - 12.0f, std::abs(w) + 1.0f, 8.0f));
    } else if (lane == 3 && v >= 0) {
        g.setColour(juce::Colour(0xff3bb7c4).withAlpha(0.45f));
        g.fillRoundedRectangle(r.withTop(r.getBottom() - r.getHeight() * (float) v / 100.0f), 3.0f);
    } else if (lane == 1 && v >= 0) {
        g.setColour(juce::Colour(0xff3bb7c4).withAlpha(0.6f));
        g.fillRoundedRectangle(r, 3.0f);
    }
    if (now) { g.setColour(juce::Colours::white); g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 2.0f); }
    const bool empty = (lane == 0 && t == 0) || (lane == 1 && v < 0) || (lane == 2 && v == -999) || (lane == 3 && v < 0);
    g.setColour(empty ? kDim : juce::Colours::white);
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText(LareiraProcessor::stepLaneText(lane, v), getLocalBounds(), juce::Justification::centred);
    g.setColour(kDim.withAlpha(0.8f)); g.setFont(juce::FontOptions(9.0f));
    g.drawText(juce::String(idx + 1), getLocalBounds().reduced(4, 2), juce::Justification::topLeft);
    if (lane != 0 && t != 0) { g.setColour(juce::Colour(cols[t])); g.fillRect(r.getX() + 3.0f, r.getBottom() - 4.0f, r.getWidth() - 6.0f, 2.5f); }
}

void DetailPanel::StepCell::mouseDown(const juce::MouseEvent& e)
{
    auto& P = owner->processor();
    const int l = juce::jmax(0, owner->currentLoop());
    if (e.mods.isAltDown()) P.editStepLane(l, owner->lane, idx, 0, true);
    else P.editStepLane(l, owner->lane, idx, e.mods.isRightButtonDown() ? -1 : 1, false);
    repaint();
}

void DetailPanel::StepCell::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    auto& P = owner->processor();
    const int l = juce::jmax(0, owner->currentLoop());
    P.editStepLane(l, owner->lane, idx, w.deltaY > 0 ? 1 : -1, false);
    repaint();
}

// =====================================================================
// panel global
// =====================================================================

static const char* kGlobalTabs[] = { "SINCRON\xc3\x8d" "A Y GRABACI\xc3\x93N", "TECLADO Y TRANSPOSICI\xc3\x93N", "MOTOR DE PITCH (RUBBER BAND)",
                                     "DELAY Y REVERB", "SISTEMA, MIDI Y RELOJ" };

GlobalPanel::GlobalPanel(LareiraProcessor& p, std::vector<Learnable>& learn, std::function<void(const juce::String&)> msg)
    : proc(p), message(std::move(msg))
{
    const int CW = 82, CH = 16;
    for (int k = 0; k < 5; ++k) {
        auto* t = tabs.add(new juce::TextButton(U(kGlobalTabs[k])));
        t->setColour(juce::TextButton::buttonOnColourId, kOn);
        t->setColour(juce::TextButton::textColourOnId, kAccent);
        t->onClick = [this, k] { setPage(k); };
        addAndMakeVisible(t);
        addChildComponent(pages.add(new ParamGrid(proc, learn, CW, CH, true)));
    }
    // ---- sincronia y grabacion ----
    {
        auto& G = *pages[0];
        G.card(U("Sincronía y tempo"), 0, 0, 10, 11);
        G.combo("sync", U("Sincronía"), 0, 1, 2, false); G.combo("quant", "Cuantizar", 2, 1, 2, false);
        G.combo("fixmode", "Fijar tempo", 4, 1, 2, false); G.combo("countin", "Cuenta previa", 6, 1, 2, false);
        G.knob("eighths", "Corch./ciclo", 8, 1, false); G.knob("metrolevel", U("Metrónomo"), 9, 1, false);
        G.toggle("tfollow", "SEGUIR TEMPO DEL HOST", 0, 5, 3, 1, false); G.toggle("htransport", "SEGUIR TRANSPORTE", 3, 5, 3, 1, false);
        G.toggle("metro", U("METRÓNOMO"), 6, 5, 2, 1, false);
        G.toggle("group", "COMANDOS A MARCADOS", 0, 8, 3, 1, false); G.toggle("fitimport", "AJUSTAR AL IMPORTAR", 3, 8, 3, 1, false);
        G.card(U("Grabación"), 10, 0, 9, 11);
        G.combo("reclen", "Grabar", 10, 1, 2, false); G.combo("afterrec", "Tras grabar", 12, 1, 2, false);
        G.combo("multimode", U("Botón único"), 14, 1, 3, false); G.combo("nparts", "Partes", 17, 1, 2, false);
        G.combo("seqadv", "SEQ avanza", 10, 5, 2, false);
        G.knob("rthresh", "Umbral REC", 12, 4, false); G.knob("fadetime", "Fundido", 13, 4, false);
    }
    // ---- teclado y transposicion ----
    {
        auto& G = *pages[1];
        G.card("Teclado MIDI", 0, 0, 10, 11);
        G.combo("midimode", "Modo MIDI", 0, 1, 3, false); G.combo("keymode", "Teclas", 3, 1, 2, false);
        G.combo("poly", U("Polifonía"), 5, 1, 2, false); G.combo("kbdfunc", "El teclado hace", 7, 1, 3, false);
        G.knob("root", U("Raíz"), 0, 4, false); G.knob("range", "Rango", 1, 4, false); G.knob("keylow", "Teclas desde", 2, 4, false);
        G.knob("ctrlbase", "Base control", 3, 4, false); G.knob("bendrange", "Bend", 4, 4, false); G.knob("glide", "Glide", 5, 4, false);
        G.combo("nslices", "Slices", 6, 5, 2, false);
        auto& dm = G.toggle("defmap", "MAPA MIDI POR DEFECTO", 8, 6, 2, 1, false);
        G.card(U("Transposición y armonizador"), 10, 0, 9, 11);
        G.combo("tmode", U("Transposición"), 10, 1, 3, false); G.combo("harm", "Armonizador", 13, 1, 2, false);
        G.combo("hkey", "Tono", 15, 1, 2, false); G.combo("hscale", "Escala", 17, 1, 2, false);
        G.toggle("formant", "FORMANTES", 10, 6, 2, 1, false);
        G.knob("rbformant", "Formantes +/-", 12, 4, false);
        G.refreshers.push_back([this, &dm] {
            const int base = (int) proc.apvts.getRawParameterValue("ctrlbase")->load();
            auto N = [base](int o) { return LareiraProcessor::noteName(base + o); };
            juce::String t;
            t << "Mapa por defecto: REC " << N(0) << " OVR " << N(1) << " MULT " << N(2) << " INS " << N(3) << " RPL " << N(4) << " REV " << N(5)
              << " MUTE " << N(6) << " UNDO " << N(7) << " REDO " << N(8) << " CLEAR " << N(12) << " Tr.0 " << N(14)
              << "  Sel " << N(16) << "-" << N(19) << " Marcar " << N(20) << "-" << N(23) << "  PLAY " << N(24) << " ALL " << N(25)
              << " SEQ " << N(26) << "/" << N(27) << " STUT " << N(28) << " SCR " << N(29) << " TAPE " << N(30) << " BOUNCE " << N(31)
              << " Partes " << N(32) << "-" << N(36) << " GATE " << N(37) << " 1/2 " << N(38) << " x2 " << N(39) << " FIJAR " << N(40)
              << " SLIP " << N(41) << "/" << N(42) << " UNICO " << N(43) << " mantener " << N(44) << "-" << N(47) << ". PC = biblioteca.";
            dm.setTooltip(t);
        });
    }
    // ---- motor de pitch ----
    {
        auto& G = *pages[2];
        G.card("Rubber Band", 0, 0, 10, 11);
        G.combo("rbengine", "Motor", 0, 1, 3, false); G.combo("quality", "Ventana", 3, 1, 3, false);
        G.combo("rbpitch", U("Método de pitch"), 6, 1, 2, false); G.combo("rbchan", "Canales", 8, 1, 2, false);
        G.toggle("formant", "FORMANTES", 0, 6, 2, 1, false);
        G.knob("rbformant", "Formantes +/-", 2, 4, false);
        G.card(U("Opciones del motor R2"), 10, 0, 9, 11);
        auto& t1 = G.combo("rbtrans", "Transitorios", 10, 1, 2, false);
        auto& t2 = G.combo("rbdetect", "Detector", 12, 1, 2, false);
        auto& t3 = G.combo("rbphase", "Fase", 14, 1, 2, false);
        auto& t4 = G.toggle("rbsmooth", "SUAVIZADO", 16, 2, 2, 1, false);
        G.refreshers.push_back([this, &t1, &t2, &t3, &t4] {
            const bool r2 = proc.apvts.getRawParameterValue("rbengine")->load() > 0.5f;
            for (juce::Component* c : { (juce::Component*) &t1, (juce::Component*) &t2, (juce::Component*) &t3, (juce::Component*) &t4 })
                c->setEnabled(r2), c->setAlpha(r2 ? 1.0f : 0.4f);
        });
    }
    // ---- delay y reverb ----
    {
        auto& G = *pages[3];
        G.card("Delay", 0, 0, 10, 11);
        G.combo("deltime", "Tiempo", 0, 1, 2, false); G.combo("delmode", "Modo", 0, 5, 2, false);
        G.knob("delms", "Libre (ms)", 2, 1, false); G.knob("delfb", U("Realimentación"), 3, 1, false);
        G.knob("deltone", "Tono", 4, 1, false); G.knob("dellow", "Corte graves", 5, 1, false);
        G.knob("delmod", U("Modulación"), 6, 1, false); G.knob("del2rev", "A la reverb", 7, 1, false);
        G.knob("dellevel", "Retorno", 8, 1, false);
        G.card("Reverb", 10, 0, 9, 11);
        G.knob("revsize", U("Tamaño"), 10, 1, false); G.knob("revdamp", U("Amortiguación"), 11, 1, false);
        G.knob("revwidth", "Anchura", 12, 1, false); G.knob("revpre", "Predelay", 13, 1, false);
        G.knob("revlow", "Corte graves", 14, 1, false); G.knob("revhigh", "Corte agudos", 15, 1, false);
        G.knob("revlevel", "Retorno", 16, 1, false);
        G.toggle("revfreeze", "CONGELAR", 17, 3, 2, 1, false);
    }
    // ---- sistema, midi y reloj ----
    {
        auto& G = *pages[4];
        G.card("Sistema", 0, 0, 7, 11);
        G.combo("memory", "Memoria por looper", 0, 1, 2, false); G.combo("cachemem", U("Caché"), 2, 1, 2, false);
        G.knob("monitor", "Monitor", 4, 1, false);
        G.toggle("saveaudio", "GUARDAR AUDIO", 0, 5, 2, 1, false);
        G.toggle("mixloops", "LOOPS EN LA MEZCLA", 2, 5, 2, 1, false);
        auto* lib = new juce::TextButton("BIBLIOTECA...");
        auto* exp = new juce::TextButton("EXPORTAR WAV");
        G.place(*lib, 0, 8, 2, 2); G.place(*exp, 2, 8, 2, 2);
        lib->setTooltip("Carpeta de loops: Program Change N carga el fichero N en el looper (al final de su vuelta)");
        exp->setTooltip("Exporta los loops a WAV 24 bit (Lareira_loop1.wav ..., con _A/_B... si hay partes)");
        lib->onClick = [this] {
            chooser = std::make_unique<juce::FileChooser>("Carpeta de la biblioteca de loops", proc.getLibraryFolder());
            chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                [this](const juce::FileChooser& fc) {
                    auto dir = fc.getResult();
                    if (dir == juce::File()) return;
                    proc.setLibraryFolder(dir);
                    message("Biblioteca: " + juce::String(proc.libraryCount()) + " ficheros en " + dir.getFileName());
                });
        };
        exp->onClick = [this] {
            chooser = std::make_unique<juce::FileChooser>("Carpeta para exportar los loops",
                juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Lareira"));
            chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                [this](const juce::FileChooser& fc) {
                    auto dir = fc.getResult();
                    if (dir == juce::File()) return;
                    const int n = proc.exportLoops(dir);
                    message(juce::String(n) + " loop(s) exportados a " + dir.getFullPathName());
                });
        };
        owned_.emplace_back(lib); owned_.emplace_back(exp);

        G.card("MIDI", 7, 0, 6, 11);
        G.combo("midifb", "Salida MIDI de estado", 7, 1, 3, false); G.knob("fbbase", "Nota/CC base", 10, 1, false);
        auto* sv = new juce::TextButton("GUARDAR MAPA...");
        auto* ld = new juce::TextButton("CARGAR MAPA...");
        auto* cl = new juce::TextButton("BORRAR MAPA");
        G.place(*sv, 7, 7, 3, 2); G.place(*ld, 10, 7, 3, 2); G.place(*cl, 7, 9, 3, 2);
        sv->setTooltip(U("Guarda las asignaciones de MIDI learn en un fichero .lareiramidi"));
        ld->setTooltip(U("Carga un fichero de asignaciones de MIDI learn (sustituye a las actuales)"));
        sv->onClick = [this] { saveMapDialog(); };
        ld->onClick = [this] { loadMapDialog(); };
        cl->onClick = [this] { proc.clearMaps(); message("Mapa MIDI borrado"); };
        owned_.emplace_back(sv); owned_.emplace_back(ld); owned_.emplace_back(cl);

        G.card("Reloj MIDI", 13, 0, 6, 11);
        G.combo("clockmaster", "Maestro del reloj", 13, 1, 3, false);
        auto& cb = G.hslider("clockbeats", "Tiempos por loop", 16, 1, 3, false);
        cb.setTextBoxStyle(juce::Slider::TextBoxRight, false, 44, 18);
        auto* dev = new juce::ComboBox();
        dev->setTextWhenNothingSelected("(sin puerto)");
        dev->setTooltip("Puerto MIDI por el que sale el reloj (VST3 no deja pasar el reloj por la salida MIDI del plugin)");
        auto fillDevs = [this, dev] {
            dev->clear(juce::dontSendNotification);
            dev->addItem("(sin puerto)", 1);
            auto ds = lareira::ClockOut::devices();
            for (int k = 0; k < ds.size(); ++k) {
                dev->addItem(ds[k].name, k + 2);
                if (ds[k].identifier == proc.clockDevice()) dev->setSelectedId(k + 2, juce::dontSendNotification);
            }
            if (proc.clockDevice().isEmpty()) dev->setSelectedId(1, juce::dontSendNotification);
        };
        fillDevs();
        dev->onChange = [this, dev] {
            auto ds = lareira::ClockOut::devices();
            const int k = dev->getSelectedId() - 2;
            const bool ok = proc.setClockDevice(k >= 0 && k < ds.size() ? ds[k].identifier : juce::String());
            if (!ok) message("No se pudo abrir el puerto MIDI del reloj");
        };
        G.place(*dev, 13, 5, 4, 3, {}, "Puerto del reloj");
        auto* rescan = new juce::TextButton("BUSCAR");
        rescan->setTooltip("Volver a buscar puertos MIDI");
        rescan->onClick = fillDevs;
        G.place(*rescan, 17, 6, 2, 2);
        G.toggle("clockout", "RELOJ MIDI", 13, 8, 2, 1, false).setTooltip("Envia reloj MIDI (24 ppq, start/stop) con el tempo del host o de un loop");
        auto* bpmL = new juce::Label();
        bpmL->setFont(juce::FontOptions(11.5f, juce::Font::bold));
        bpmL->setColour(juce::Label::textColourId, kAccent);
        G.place(*bpmL, 15, 8, 4, 2);
        G.refreshers.push_back([this, bpmL] {
            const float b = proc.clockBpm.load();
            const bool on = proc.apvts.getRawParameterValue("clockout")->load() > 0.5f;
            bpmL->setText(!on ? juce::String() : (b > 0.0f ? "Reloj: " + juce::String(b, 2) + " bpm" : juce::String("Reloj: parado")), juce::dontSendNotification);
        });
        owned_.emplace_back(dev); owned_.emplace_back(rescan); owned_.emplace_back(bpmL);
    }
    setPage(0);
}

void GlobalPanel::saveMapDialog()
{
    chooser = std::make_unique<juce::FileChooser>("Guardar mapa MIDI",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Lareira").getChildFile("mapa.lareiramidi"), "*.lareiramidi");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
        [this](const juce::FileChooser& fc) {
            auto f = fc.getResult();
            if (f == juce::File()) return;
            if (!f.hasFileExtension("lareiramidi")) f = f.withFileExtension("lareiramidi");
            f.getParentDirectory().createDirectory();
            message(proc.saveMidiMap(f) ? "Mapa MIDI guardado: " + f.getFileName() : juce::String("No se pudo guardar el mapa MIDI"));
        });
}

void GlobalPanel::loadMapDialog()
{
    chooser = std::make_unique<juce::FileChooser>("Cargar mapa MIDI",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Lareira"), "*.lareiramidi;*.xml");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            auto f = fc.getResult();
            if (f == juce::File()) return;
            juce::String err;
            if (proc.loadMidiMap(f, err)) message("Mapa MIDI cargado: " + juce::String((int) proc.getMaps().size()) + " asignaciones");
            else message("No se pudo cargar: " + err);
        });
}

void GlobalPanel::setPage(int p)
{
    page = juce::jlimit(0, pages.size() - 1, p);
    for (int k = 0; k < pages.size(); ++k) { pages[k]->setVisible(k == page); tabs[k]->setToggleState(k == page, juce::dontSendNotification); }
}

void GlobalPanel::resized()
{
    auto r = getLocalBounds().reduced(6, 4);
    auto r0 = getLocalBounds().reduced(10, 8);
    r = r0;
    auto top = r.removeFromTop(28);
    const int tw = top.getWidth() / juce::jmax(1, tabs.size());
    for (auto* t : tabs) t->setBounds(top.removeFromLeft(tw).reduced(2, 0));
    r.removeFromTop(8);
    for (auto* g : pages) g->setBounds(r);
}

void GlobalPanel::refresh() { pages[page]->refresh(); }

void GlobalPanel::paint(juce::Graphics& g)
{
    g.setColour(kPanel);
    g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2.0f), 7.0f);
}

void GlobalPanel::Pad::paint(juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced(2.0f);
    const bool blink = (juce::Time::getMillisecondCounter() / 250) % 2 == 0;
    juce::Colour bg = kPanel2, fg = kDim;
    float prog = -1.0f, hold = 0.0f;
    if (kind == 0) {
        const auto& S = proc->patStat[(size_t) k];
        switch (S.state.load()) {
            case 1: bg = blink ? juce::Colour(0xff6a2b2e) : kPanel2; fg = juce::Colour(0xffe5484d); break;
            case 2: bg = juce::Colour(0xffe5484d); fg = juce::Colours::white; break;
            case 3: bg = S.overdub.load() ? stateColour(StOverdubbing) : juce::Colour(0xff2f6b3a); fg = juce::Colours::white; prog = S.progress.load(); break;
            case 4: bg = juce::Colour(0xff3a3d44); fg = kText; break;
            default: break;
        }
        hold = proc->patHold[(size_t) k].load();
    } else {
        const bool full = kind == 1 ? proc->recallFull[(size_t) k].load() : proc->memFull[(size_t) k].load();
        bg = full ? (kind == 1 ? juce::Colour(0xff2c4f6e) : juce::Colour(0xff5a3f6e)) : kPanel2;
        fg = full ? juce::Colours::white : kDim;
        hold = kind == 1 ? proc->recallHold[(size_t) k].load() : proc->memHold[(size_t) k].load();
        const int fl = proc->slotFlash[(size_t) (kind == 1 ? k : kNumRecalls + k)].load();
        if (fl != lastFlash) { lastFlash = fl; flashT = juce::Time::getMillisecondCounterHiRes(); }
    }
    if (down) bg = bg.brighter(0.2f);
    g.setGradientFill(juce::ColourGradient(bg.brighter(0.08f), r.getX(), r.getY(), bg.darker(0.15f), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);
    // pulsacion larga: se llena el borde; al guardar, destello
    if (hold > 0.0f) {
        g.setColour(kAccent.withAlpha(0.25f + 0.5f * hold));
        g.fillRoundedRectangle(r.withTop(r.getBottom() - r.getHeight() * hold), 6.0f);
    }
    const double since = juce::Time::getMillisecondCounterHiRes() - flashT;
    if (since < 450.0) { g.setColour(kAccent.withAlpha((float) (1.0 - since / 450.0))); g.drawRoundedRectangle(r.reduced(1.0f), 6.0f, 2.5f); }
    if (prog >= 0.0f) { g.setColour(juce::Colours::white.withAlpha(0.35f)); g.fillRect(r.getX() + 4.0f, r.getBottom() - 5.0f, (r.getWidth() - 8.0f) * prog, 2.5f); }
    g.setColour(fg);
    g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
    g.drawText(juce::String(k + 1), r, juce::Justification::centred);
}

static int padAction(int kind, int k) { return (kind == 0 ? AgPat1 : kind == 1 ? AgRecall1 : AgMem1) + k; }
static int padClear(int kind, int k) { return (kind == 0 ? AgPatClr1 : kind == 1 ? AgRecClr1 : AgMemClr1) + k; }
void GlobalPanel::Pad::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) {
        juce::PopupMenu m;
        const juce::String what = kind == 0 ? "gesto" : (kind == 1 ? "recall" : "memoria");
        if (kind != 0) m.addItem(1, "Guardar en " + what + " " + juce::String(k + 1));
        else m.addItem(1, "Grabar de nuevo el gesto " + juce::String(k + 1));
        m.addItem(2, "Vaciar " + what + " " + juce::String(k + 1));
        auto* pr = proc; const int kk = k, kd = kind;
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this), [pr, kk, kd](int r) {
            if (r == 2) { pr->sendAction(padClear(kd, kk), true); pr->sendAction(padClear(kd, kk), false); }
            if (r == 1) {
                if (kd == 0) { pr->sendAction(padClear(kd, kk), true); pr->sendAction(padClear(kd, kk), false); pr->sendAction(padAction(kd, kk), true); pr->sendAction(padAction(kd, kk), false); }
                else { pr->recallShift = true; pr->sendAction(padAction(kd, kk), true); pr->sendAction(padAction(kd, kk), false);
                       juce::Timer::callAfterDelay(200, [pr] { pr->recallShift = false; }); }
            }
        });
        return;
    }
    down = true; proc->sendAction(padAction(kind, k), true); repaint();
}
void GlobalPanel::Pad::mouseUp(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || !down) return;
    down = false; proc->sendAction(padAction(kind, k), false); repaint();
}

// =====================================================================
// MIDI learn
// =====================================================================

static bool visibleIn(juce::Component* c, juce::Component* top)
{
    for (; c != nullptr && c != top; c = c->getParentComponent()) if (!c->isVisible()) return false;
    return c == top;
}

void LearnOverlay::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colours::black.withAlpha(0.35f));
    const int tgt = proc.learnTarget.load();
    auto maps = proc.getMaps();
    for (auto& l : learn) {
        if (!visibleIn(l.comp, &editor)) continue;
        auto b = getLocalArea(l.comp, l.comp->getLocalBounds()).toFloat().expanded(1.0f);
        const int t = l.target();
        bool mapped = false;
        for (auto& m : maps) if (m.target == t) mapped = true;
        g.setColour(t == tgt ? juce::Colour(0xffe5484d) : (mapped ? juce::Colour(0xff46a758) : kAccent.withAlpha(0.55f)));
        g.drawRoundedRectangle(b, 3.0f, t == tgt ? 2.5f : 1.2f);
        if (mapped) { g.setColour(juce::Colour(0xff46a758)); g.fillEllipse(b.getRight() - 7, b.getY() - 1, 7, 7); }
    }
    auto box = juce::Rectangle<int>(getWidth() / 2 - 330, getHeight() - 26, 660, 24);
    g.setColour(kPanel.withAlpha(0.97f)); g.fillRoundedRectangle(box.toFloat(), 6.0f);
    g.setColour(kText); g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    g.drawFittedText(tgt == -1 ? juce::String("MIDI LEARN: haz clic en cualquier control y luego toca una nota o mueve un CC")
                               : "Esperando MIDI para: " + proc.describeTarget(tgt),
                     box.reduced(10, 2), juce::Justification::centred, 1);
}

void LearnOverlay::mouseDown(const juce::MouseEvent& e)
{
    Learnable* best = nullptr; long bestArea = LONG_MAX;
    for (auto& l : learn) {
        if (!visibleIn(l.comp, &editor)) continue;
        auto b = getLocalArea(l.comp, l.comp->getLocalBounds());
        if (b.contains(e.getPosition()) && (long) b.getWidth() * b.getHeight() < bestArea) { best = &l; bestArea = (long) b.getWidth() * b.getHeight(); }
    }
    // las pestanas siguen funcionando en modo learn (para llegar a todos los controles)
    if (best == nullptr) {
        for (auto* c = editor.getComponentAt(e.getPosition()); c != nullptr; c = c->getParentComponent())
            if (auto* tb = dynamic_cast<juce::TextButton*>(c)) { if (tb->onClick) tb->onClick(); break; }
        proc.learnTarget = -1;
    } else proc.learnTarget = best->target();
    repaint();
}

// =====================================================================
// editor
// =====================================================================

LareiraEditor::LareiraEditor(LareiraProcessor& p) : AudioProcessorEditor(&p), proc(p)
{
    setLookAndFeel(&look);
    canvas.painter = [this](juce::Graphics& g) { paintCanvas(g); };
    addAndMakeVisible(canvas);
    header = std::make_unique<ParamGrid>(proc, learnables, 40, 44);
    {
        auto& H = *header;
        H.action(AgAllStartStop, "ALL START/STOP", 0, 0, 4);
        H.action(AgBounce, "BOUNCE", 4, 0, 2);
        H.toggle("metro", "METRO", 6, 0, 2, 1, false);
        H.action(AgResyncAll, "RESYNC", 8, 0, 2);
        for (int k = 0; k < kMaxParts; ++k) {
            auto& b = H.action(AgPartA + k, juce::String::charToString((juce::juce_wchar) ('A' + k)), 10 + k, 0);
            H.refreshers.push_back([this, &b, k] { b.setEnabled(k < proc.numParts.load() && proc.numParts.load() > 1); });
        }
        H.action(AgStoreA, "GUARDAR A", 15, 0, 3);
        auto& xf = H.hslider("xfade", {}, 18, 0, 4, false);
        xf.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        xf.setTooltip("Crossfader de escenas A <-> B");
        H.action(AgStoreB, "GUARDAR B", 22, 0, 3);
    }
    canvas.addAndMakeVisible(*header);
    // barra de directo: gestos, recall y memorias
    perf = std::make_unique<ParamGrid>(proc, learnables, 58, 26);
    {
        auto& F = *perf;
        F.card("Gestos", 0, 0, 8, 3, juce::Colour(0xff46a758));
        for (int k = 0; k < kNumPatterns; ++k) {
            pPat[k].proc = &proc; pPat[k].k = k; pPat[k].kind = 0;
            pPat[k].setTooltip(U("Gesto ") + juce::String(k + 1) + U(": toque = grabar / cerrar / parar / seguir; doble toque = overdub; pulsación larga = grabar de nuevo; clic derecho = vaciar"));
            F.place(pPat[k], k, 1, 1, 2, [k] { return (int) AgPat1 + k; });
        }
        auto& pq = F.combo("patquant", {}, 3, 1, 3, false);
        pq.setTooltip(U("Longitud de los gestos: libre o ajustada a compases"));
        F.action(AgPatStopAll, "PARAR", 6, 1, 2, 1).setTooltip("Parar todos los gestos");
        F.card("Recall", 9, 0, 5, 3, juce::Colour(0xff4a8fc4));
        for (int k = 0; k < kNumRecalls; ++k) {
            pRec[k].proc = &proc; pRec[k].k = k; pRec[k].kind = 1;
            pRec[k].setTooltip(U("Recall ") + juce::String(k + 1) + U(": posición, tiempo, reverso, ventana, nivel y marcha de los 4 loopers. Clic = recuperar (vacío: guardar); pulsación larga = guardar; clic derecho = vaciar"));
            F.place(pRec[k], 9 + k, 1, 1, 2, [k] { return (int) AgRecall1 + k; });
        }
        F.card("Memorias", 15, 0, 5, 3, juce::Colour(0xff9a6ec4));
        for (int k = 0; k < kNumMemories; ++k) {
            pMem[k].proc = &proc; pMem[k].k = k; pMem[k].kind = 2;
            pMem[k].setTooltip(U("Memoria ") + juce::String(k + 1) + U(": todos los parámetros, pasos y p-locks. Clic = recuperar (vacía: guardar); pulsación larga = guardar; clic derecho = vaciar"));
            F.place(pMem[k], 15 + k, 1, 1, 2, [k] { return (int) AgMem1 + k; });
        }
        F.refreshers.push_back([this] { for (auto& x : pPat) x.repaint(); for (auto& x : pRec) x.repaint(); for (auto& x : pMem) x.repaint(); });
    }
    canvas.addAndMakeVisible(*perf);
    for (auto* b : { &bLearn, &bMap }) canvas.addAndMakeVisible(b);
    bLearn.setClickingTogglesState(true);
    bLearn.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xffe5484d));
    bLearn.onClick = [this] {
        proc.learnMode = bLearn.getToggleState();
        proc.learnTarget = -1;
        overlay->setVisible(bLearn.getToggleState());
        if (bLearn.getToggleState()) { overlay->toFront(false); bLearn.toFront(false); bMap.toFront(false); }
    };
    bMap.onClick = [this] {
        juce::PopupMenu m, list;
        auto maps = proc.getMaps();
        if (maps.empty()) list.addItem(100, "(sin asignaciones)", false);
        for (auto& mm : maps) list.addItem(100, proc.describeMap(mm), false);
        m.addSubMenu("Asignaciones (" + juce::String((int) maps.size()) + ")", list);
        m.addSeparator();
        m.addItem(1, "Guardar mapa MIDI...");
        m.addItem(2, "Cargar mapa MIDI...");
        m.addSeparator();
        m.addItem(3, "Borrar mapa MIDI", !maps.empty());
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&bMap), [this](int r) {
            if (r == 1) global->saveMapDialog();
            else if (r == 2) global->loadMapDialog();
            else if (r == 3) { proc.clearMaps(); barMsg = "Mapa MIDI borrado"; canvas.repaint(); }
        });
    };
    bMap.setTooltip(U("Ver, guardar, cargar o borrar las asignaciones de MIDI learn"));

    for (int i = 0; i < kNumLoops; ++i) canvas.addAndMakeVisible(strips.add(new LoopStrip(proc, i, learnables)));
    detail = std::make_unique<DetailPanel>(proc, learnables);
    canvas.addAndMakeVisible(*detail);
    global = std::make_unique<GlobalPanel>(proc, learnables, [this](const juce::String& m) { barMsg = m; canvas.repaint(); });
    canvas.addAndMakeVisible(*global);
    overlay = std::make_unique<LearnOverlay>(proc, learnables, canvas);
    canvas.addChildComponent(*overlay);
    bLearn.setToggleState(proc.learnMode.load(), juce::dontSendNotification);
    lastLearnVersion = proc.learnVersion.load();

    canvas.setBounds(0, 0, kDesignW, kDesignH);
    layoutCanvas();
    // ventana redimensionable con la proporcion fija; el contenido se escala
    const float sc = juce::jlimit(0.6f, 2.0f, proc.editorScale.load());
    setSize(juce::roundToInt(kDesignW * sc), juce::roundToInt(kDesignH * sc));
    setResizable(true, true);
    setResizeLimits(kDesignW * 6 / 10, kDesignH * 6 / 10, kDesignW * 2, kDesignH * 2);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio((double) kDesignW / (double) kDesignH);
    sizeReady = true;
    resized();
    startTimerHz(30);
}

LareiraEditor::~LareiraEditor()
{
    stopTimer();
    proc.learnMode = false;
    proc.learnTarget = -1;
    setLookAndFeel(nullptr);
}

void LareiraEditor::resized()
{
    const float sc = (float) getWidth() / (float) kDesignW;
    canvas.setTransform(juce::AffineTransform::scale(sc));
    if (sizeReady) proc.editorScale = sc;
}

void LareiraEditor::layoutCanvas()
{
    auto r = juce::Rectangle<int>(0, 0, kDesignW, kDesignH).reduced(12, 8);
    overlay->setBounds(0, 0, kDesignW, kDesignH);
    auto top = r.removeFromTop(48);
    top.removeFromLeft(196);
    auto right = top.removeFromRight(230);
    bLearn.setBounds(right.removeFromLeft(130).reduced(3, 7));
    bMap.setBounds(right.reduced(3, 7));
    header->setBounds(top);
    r.removeFromTop(8);
    r.removeFromBottom(24);                       // barra de estado
    global->setBounds(r.removeFromBottom(240));
    r.removeFromBottom(8);
    perf->setBounds(r.removeFromBottom(82));
    r.removeFromBottom(8);
    detail->setBounds(r.removeFromRight(752));
    r.removeFromRight(10);
    const int h = r.getHeight() / kNumLoops;
    for (int i = 0; i < kNumLoops; ++i) strips[i]->setBounds(r.removeFromTop(h).withTrimmedBottom(i < kNumLoops - 1 ? 7 : 0));
}

void LareiraEditor::paint(juce::Graphics& g) { g.fillAll(kBg); }

void LareiraEditor::paintCanvas(juce::Graphics& g)
{
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff16181c), 0.0f, 0.0f, kBg, 0.0f, (float) kDesignH, false));
    g.fillAll();
    // logo
    g.setColour(kAccent);
    g.setFont(juce::FontOptions(30.0f, juce::Font::bold));
    g.drawText("LAREIRA", 20, 8, 170, 34, juce::Justification::centredLeft);
    for (int i = 0; i < kNumLoops; ++i) { g.setColour(kLoopCol[i]); g.fillRoundedRectangle(22.0f + i * 12.0f, 44.0f, 9.0f, 3.0f, 1.5f); }
    g.setColour(kDim);
    g.setFont(juce::FontOptions(10.5f));
    g.drawText("v0.8", 74, 39, 60, 14, juce::Justification::centredLeft);

    // barra de estado: diagnostico MIDI y mensajes
    auto bar = juce::Rectangle<int>(16, kDesignH - 27, kDesignW - 32, 22);
    {
        const int ln = proc.lastMidiNote.load();
        const int cnt = proc.midiCounter.load();
        const bool recent = cnt != lastSeenCounter || juce::Time::getMillisecondCounter() - lastMidiTime < 400;
        if (cnt != lastSeenCounter) { lastSeenCounter = cnt; lastMidiTime = juce::Time::getMillisecondCounter(); }
        g.setColour(recent ? kAccent : juce::Colour(0xff3a3d44));
        g.fillEllipse((float) bar.getX(), (float) bar.getY() + 6, 9.0f, 9.0f);
        juce::String txt; juce::Colour col = kDim;
        if (ln < 0) { txt = "MIDI: no llega ninguna nota"; col = juce::Colour(0xffe5484d); }
        else {
            txt = "MIDI " + LareiraProcessor::noteName(ln) + " ch" + juce::String(proc.lastMidiChan.load()) + ": ";
            const int mask = proc.lastMidiMask.load();
            juce::String loopsTxt;
            for (int i = 0; i < kNumLoops; ++i) if (mask & (1 << i)) loopsTxt << (loopsTxt.isEmpty() ? "" : ",") << (i + 1);
            switch (proc.lastMidiResult.load()) {
                case 1: txt << "control -> looper " << loopsTxt; col = kText; break;
                case 2: txt << "teclado -> looper " << loopsTxt; col = juce::Colour(0xff46a758); break;
                case 3: txt << "ignorada (canal fuera de 1-4)"; col = juce::Colour(0xffe5793b); break;
                case 4: txt << "ignorada (por debajo de 'Teclas desde')"; col = juce::Colour(0xffe5793b); break;
                case 5: txt << "seleccion / marcado"; col = kText; break;
                case 6: txt << "ningun loop marcado"; col = juce::Colour(0xffe5793b); break;
                case 7: txt << "MIDI learn"; col = kText; break;
                default: break;
            }
        }
        g.setColour(col);
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText(txt, bar.withTrimmedLeft(16).withWidth(380), juce::Justification::centredLeft);
        juce::String t = "Asignaciones MIDI: " + juce::String((int) proc.getMaps().size());
        if (barMsg.isNotEmpty()) t << "   |   " << barMsg;
        g.setColour(barMsg.isNotEmpty() ? kAccent : kDim);
        g.setFont(juce::FontOptions(11.0f));
        g.drawText(t, bar.withTrimmedLeft(410), juce::Justification::centredLeft);
        g.setColour(kDim.withAlpha(0.6f));
        g.drawText(U("arrastra la esquina para cambiar el tamaño"), bar, juce::Justification::centredRight);
    }
}

void LareiraEditor::timerCallback()
{
    proc.applyQualityIfChanged();
    for (auto* s : strips) s->refresh();
    detail->refresh();
    global->refresh();
    header->refresh();
    perf->refresh();
    if (proc.learnVersion.load() != lastLearnVersion) {
        lastLearnVersion = proc.learnVersion.load();
        auto maps = proc.getMaps();
        if (!maps.empty() && proc.learnMode.load()) barMsg = "Asignado: " + proc.describeMap(maps.back());
        canvas.repaint();
    }
    if (proc.lastLearnText.isNotEmpty()) { barMsg = proc.lastLearnText; proc.lastLearnText.clear(); canvas.repaint(); }
    if (overlay->isVisible()) overlay->repaint();
    canvas.repaint(0, kDesignH - 30, kDesignW, 30);
}
