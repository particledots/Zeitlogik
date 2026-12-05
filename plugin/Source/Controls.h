// The panel's own controls: knobs, switches (pills and lamp lists), momentary buttons, lamps, number boxes, the lock
// pills, the pattern box and the look of menus and pop-ups. The ways of drawing knobs, menus and switches come from
// Continuo and Anamnesis; the rest is new here.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Style.h"

#include <functional>
#include <vector>

// ------------------------------------------------------------------------------------------------ text, with a log

// Every text on the panel is drawn through put(). When the check program switches the log on, each text and the box it
// covers (panel units) is written down, so it can see that every text fits and none touches another.
namespace ZlText
{
    struct Record
    {
        juce::String text;
        juce::Rectangle<float> box;
        float room = 0.0f;               // the width it may take (0: no limit of its own)
    };
    void setLog (std::vector<Record>*);
    void put (juce::Graphics&, const juce::Component&, const juce::String&, const juce::Font&, float x, float y,
              juce::Colour, juce::Justification, float room = 0.0f);
}

inline const char* const kZlPanelId = "zlPanel";

// ------------------------------------------------------------------------------------------------ dimming

// A control that does nothing at the moment is dimmed. The controls fade themselves, inside their own paint:
// Component::setAlpha would make JUCE redraw every faded control, in a layer the size of the whole redrawn area, at
// every turn of the live refresh - even a control nowhere near that area.
namespace ZlFade
{
    void set (juce::Component&, float amount);              // 1: not faded
    float get (const juce::Component&);
    struct Layer                                            // put one at the top of a paint()
    {
        Layer (juce::Graphics&, const juce::Component&);
        ~Layer();
        juce::Graphics& g;
        bool faded;
    };
}

// ------------------------------------------------------------------------------------------------ look

class ZlLookAndFeel : public juce::LookAndFeel_V4
{
public:
    ZlLookAndFeel();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return menuFont(); }
    juce::Font getPopupMenuFont() override { return ZlStyle::font (13.0f); }
    juce::Font getLabelFont (juce::Label&) override { return menuFont(); }

    // A closed menu's text: its font, and the room it has inside a menu of this width (panel units).
    static juce::Font menuFont() { return ZlStyle::font (10.5f, false, 0.8f); }
    static float menuRoom (int boxWidth) { return (float) boxWidth - 16.0f; }
    // What a closed menu shows: its own "shown" property if it has one, otherwise the chosen item without a bracket.
    static juce::String closedText (const juce::ComboBox&);
};

// A drop-down menu bound to one parameter.
class ZlMenu : public juce::ComboBox
{
public:
    ZlMenu() = default;
    void bind (juce::AudioProcessorValueTreeState&, const juce::String& paramId);
    void paint (juce::Graphics& g) override { const ZlFade::Layer fade (g, *this); juce::ComboBox::paint (g); }
private:
    std::unique_ptr<juce::ComboBoxParameterAttachment> attachment;
};

// A knob bound to one parameter: a black skirt with a cream cap and a dark pointer line. Its gold range arc is part of
// the panel's fixed artwork. The bounds are a square 62 x scale units wide.
class ZlKnob : public juce::Slider
{
public:
    ZlKnob (juce::AudioProcessorValueTreeState&, const juce::String& paramId);
    void paint (juce::Graphics& g) override { const ZlFade::Layer fade (g, *this); juce::Slider::paint (g); }
private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// A number in a gold pill (velocity): drag up or down, double-click for the default.
class ZlNumber : public juce::Slider
{
public:
    ZlNumber (juce::AudioProcessorValueTreeState&, const juce::String& paramId);
    void paint (juce::Graphics&) override;
private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// A switch bound to one parameter:
//   Pill: a row of choices in a gold pill; the chosen one is lit by a blue lamp.
//   List: choices stacked with a lamp each.
class ZlSegments : public juce::Component
{
public:
    enum class Kind { Pill, List };
    struct Look { float size = 10.5f, spacing = 1.0f, lampRadius = 2.8f, textX = 18.0f; };
    ZlSegments (juce::RangedAudioParameter&, juce::StringArray labels, Kind, Look);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void setUnavailable (int index) { unavailable = index; repaint(); }     // a choice not built yet: dimmed, no click

private:
    juce::RangedAudioParameter& param;
    juce::StringArray labels;
    Kind kind;
    Look look;
    int selected = 0, unavailable = -1;
    juce::ParameterAttachment attachment;
};

// A round momentary button with its name under it (Tap, Reset): on while the mouse is down.
class ZlButton : public juce::Component
{
public:
    ZlButton (juce::RangedAudioParameter&, juce::String name, float radius);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    juce::RangedAudioParameter& param;
    juce::String name;
    float radius;
    bool on = false, down = false;
    juce::ParameterAttachment attachment;
};

// An on/off lamp bound to one parameter (an output's MIDI on).
class ZlLampSwitch : public juce::Component
{
public:
    explicit ZlLampSwitch (juce::RangedAudioParameter&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
private:
    juce::RangedAudioParameter& param;
    bool on = false;
    juce::ParameterAttachment attachment;
};

// A fixed piece of text that can be dimmed together with its controls.
class ZlCaption : public juce::Component
{
public:
    ZlCaption (juce::String text, juce::Font, juce::Colour, juce::Justification);
    void paint (juce::Graphics&) override;
private:
    juce::String text;
    juce::Font font;
    juce::Colour colour;
    juce::Justification just;
};

// A clock output's lock: a small pill with a lamp.
class ZlLockPill : public juce::Component
{
public:
    std::function<void()> onClick;
    void setLocked (bool l) { if (l != locked) { locked = l; repaint(); } }
    bool isLocked() const { return locked; }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { if (isEnabled() && onClick) onClick(); }
private:
    bool locked = false;
};

// The pattern number between a minus and a plus.
class ZlStepper : public juce::Component
{
public:
    std::function<void (int)> onStep;
    void setText (const juce::String& t) { if (t != text) { text = t; repaint(); } }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
private:
    juce::String text { "1" };
};

// A pill with a word in it (NEW, UNLOCK ALL OUTPUTS).
class ZlTextButton : public juce::Component
{
public:
    explicit ZlTextButton (juce::String t) : text (std::move (t)) {}
    std::function<void()> onClick;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { if (isEnabled() && onClick) onClick(); }
private:
    juce::String text;
};
