#include "Controls.h"
#include <ZlFontData.h>

using namespace ZlStyle;

// ------------------------------------------------------------------------------------------------ fonts

namespace
{
    juce::Typeface::Ptr load (const char* data, int size)
    {
        return juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
    }
    struct Faces
    {
        juce::Typeface::Ptr regular = load (ZlFontData::SpaceGroteskRegular_ttf, ZlFontData::SpaceGroteskRegular_ttfSize);
        juce::Typeface::Ptr medium  = load (ZlFontData::SpaceGroteskMedium_ttf, ZlFontData::SpaceGroteskMedium_ttfSize);
        juce::Typeface::Ptr title   = load (ZlFontData::MarcellusRegular_ttf, ZlFontData::MarcellusRegular_ttfSize);
    };
    Faces& faces() { static Faces f; return f; }

    juce::Font make (juce::Typeface::Ptr face, float size, float spacing)
    {
        // If a font could not be read for any reason, fall back to the system font rather than draw nothing.
        juce::FontOptions o = face != nullptr ? juce::FontOptions (face) : juce::FontOptions();
        juce::Font f (o.withPointHeight (size));
        if (spacing > 0.0f)
            f = f.withExtraKerningFactor (spacing / f.getHeight());
        return f;
    }
}

juce::Font ZlStyle::font (float size, bool medium, float spacing)
{
    return make (medium ? faces().medium : faces().regular, size, spacing);
}

juce::Font ZlStyle::titleFont()
{
    return make (faces().title, titleSize, 8.0f);
}

// ------------------------------------------------------------------------------------------------ text

namespace ZlText
{
    namespace { std::vector<Record>* theLog = nullptr; }

    void setLog (std::vector<Record>* l) { theLog = l; }

    void put (juce::Graphics& g, const juce::Component& c, const juce::String& s, const juce::Font& f, float x, float y,
              juce::Colour colour, juce::Justification just, float room)
    {
        if (theLog != nullptr && s.isNotEmpty())
        {
            const float w = widthOf (s, f), pt = f.getHeightInPoints();
            float left = x;
            if (just == juce::Justification::centred)            left = x - w * 0.5f;
            else if (just == juce::Justification::centredRight)  left = x - w;
            juce::Point<float> origin;
            for (const juce::Component* p = &c; p != nullptr && p->getComponentID() != kZlPanelId; p = p->getParentComponent())
                origin += p->getPosition().toFloat();
            theLog->push_back ({ s, juce::Rectangle<float> (left, y - 0.72f * pt, w, 0.92f * pt) + origin, room });
        }
        textIn (g, s, f, x, y, colour, just);
    }
}

// ------------------------------------------------------------------------------------------------ dimming

namespace ZlFade
{
    static const juce::Identifier key ("fade");
    float get (const juce::Component& c) { return (float) c.getProperties().getWithDefault (key, 1.0f); }
    void set (juce::Component& c, float amount)
    {
        if (std::abs (get (c) - amount) < 0.001f) return;
        c.getProperties().set (key, amount);
        c.repaint();
    }
    Layer::Layer (juce::Graphics& graphics, const juce::Component& c) : g (graphics), faded (get (c) < 0.999f)
    {
        if (faded) g.beginTransparencyLayer (get (c));
    }
    Layer::~Layer() { if (faded) g.endTransparencyLayer(); }
}

// ------------------------------------------------------------------------------------------------ look

ZlLookAndFeel::ZlLookAndFeel()
{
    setColour (juce::PopupMenu::backgroundColourId, ZlStyle::menu());
    setColour (juce::PopupMenu::textColourId, text());
    setColour (juce::PopupMenu::highlightedBackgroundColourId, lampFill());
    setColour (juce::PopupMenu::highlightedTextColourId, text());
    setColour (juce::PopupMenu::headerTextColourId, goldText());
    // The closed menu's own label stays invisible: drawComboBox writes the name itself.
    setColour (juce::ComboBox::textColourId, juce::Colours::transparentBlack);
    setColour (juce::ComboBox::backgroundColourId, panel());
    setColour (juce::ComboBox::outlineColourId, gold());
    setColour (juce::ComboBox::arrowColourId, gold());
    setColour (juce::Label::textColourId, text());
}

void ZlLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end,
                                      juce::Slider&)
{
    const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    const float u = juce::jmin (r.getWidth(), r.getHeight()) / 62.0f;     // one knob unit
    const auto c = r.getCentre();
    auto disc = [&] (float radius, juce::Colour fill, juce::Colour line, float lw)
    {
        g.setColour (fill);
        g.fillEllipse (c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);
        g.setColour (line);
        g.drawEllipse (c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f, lw);
    };
    disc (22.0f * u, skirt(), skirtLine(), 1.2f * u);
    disc (16.0f * u, cap(), capLine(), 0.8f * u);

    const float a = start + pos * (end - start);
    const float sx = std::sin (a), sy = -std::cos (a);
    juce::Path p;
    p.startNewSubPath (c.x + 5.0f * u * sx, c.y + 5.0f * u * sy);
    p.lineTo (c.x + 15.0f * u * sx, c.y + 15.0f * u * sy);
    g.setColour (pointer());
    g.strokePath (p, juce::PathStrokeType (2.0f * u, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

juce::String ZlLookAndFeel::closedText (const juce::ComboBox& box)
{
    const auto shown = box.getProperties()["shown"].toString();
    if (shown.isNotEmpty()) return shown;
    const auto s = box.getText();
    const int i = s.indexOf ("  (");
    return i > 0 ? s.substring (0, i) : s;
}

void ZlLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h).reduced (0.5f);
    g.setColour (gold());
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.7f);
    juce::Path chevron;
    const float cx = (float) w - 10.0f, cy = (float) h * 0.5f;
    chevron.startNewSubPath (cx - 3.5f, cy - 2.0f);
    chevron.lineTo (cx, cy + 2.2f);
    chevron.lineTo (cx + 3.5f, cy - 2.0f);
    g.strokePath (chevron, juce::PathStrokeType (0.9f));
    // the chosen name, centred in the room left of the chevron
    ZlText::put (g, box, closedText (box), menuFont(), (float) (w - 13) * 0.5f + 0.5f, cy + 3.8f, text(),
                 juce::Justification::centred, menuRoom (w));
}

void ZlLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBorderSize (juce::BorderSize<int> (0));
    label.setBounds (0, 0, box.getWidth() - 14, box.getHeight());
    label.setJustificationType (juce::Justification::centred);
    label.setFont (menuFont());
}

void ZlMenu::bind (juce::AudioProcessorValueTreeState& state, const juce::String& id)
{
    auto* p = state.getParameter (id);
    jassert (p != nullptr);
    attachment = std::make_unique<juce::ComboBoxParameterAttachment> (*p, *this);
    attachment->sendInitialUpdate();
}

// ------------------------------------------------------------------------------------------------ knob, number

ZlKnob::ZlKnob (juce::AudioProcessorValueTreeState& state, const juce::String& id)
    : juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox)
{
    setRotaryParameters (juce::degreesToRadians (-135.0f), juce::degreesToRadians (135.0f), true);
    setVelocityBasedMode (false);
    setMouseDragSensitivity (180);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *this);
    if (auto* p = state.getParameter (id))
        setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));   // double-click: back to default
}

ZlNumber::ZlNumber (juce::AudioProcessorValueTreeState& state, const juce::String& id)
    : juce::Slider (juce::Slider::RotaryVerticalDrag, juce::Slider::NoTextBox)
{
    setVelocityBasedMode (false);
    setMouseDragSensitivity (200);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *this);
    if (auto* p = state.getParameter (id))
        setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
    onValueChange = [this] { repaint(); };
}

void ZlNumber::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (gold());
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.7f);
    ZlText::put (g, *this, juce::String (juce::roundToInt (getValue())), ZlLookAndFeel::menuFont(), r.getCentreX(),
                 r.getCentreY() + 3.8f, text(), juce::Justification::centred, r.getWidth() - 8.0f);
}

// ------------------------------------------------------------------------------------------------ switches

ZlSegments::ZlSegments (juce::RangedAudioParameter& p, juce::StringArray l, Kind k, Look lk)
    : param (p), labels (std::move (l)), kind (k), look (lk),
      attachment (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

void ZlSegments::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    const auto b = getLocalBounds().toFloat();
    const int n = labels.size();
    const auto f = font (look.size, false, look.spacing);

    if (kind == Kind::List)
    {
        const float rowH = b.getHeight() / (float) n;
        for (int i = 0; i < n; ++i)
        {
            const float cy = rowH * ((float) i + 0.5f);
            const bool on = selected == i;
            drawLamp (g, 9.0f, cy, on, look.lampRadius);
            ZlText::put (g, *this, labels[i], f, look.textX, cy + 3.8f, on ? text() : muted(), juce::Justification::centredLeft,
                         b.getWidth() - look.textX);
        }
        return;
    }

    const auto r = b.reduced (0.5f);
    g.setColour (gold());
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.7f);
    const float cw = r.getWidth() / (float) n;
    for (int i = 1; i < n; ++i)
        g.fillRect (r.getX() + cw * (float) i - 0.35f, r.getY() + 0.5f, 0.7f, r.getHeight() - 1.0f);
    for (int i = 0; i < n; ++i)
    {
        const bool on = selected == i;
        const float cx = r.getX() + cw * ((float) i + 0.5f) + (on ? 5.0f : 0.0f), cy = r.getCentreY();
        const auto colour = (on ? text() : muted()).withMultipliedAlpha (i == unavailable ? dimAlpha : 1.0f);
        ZlText::put (g, *this, labels[i], f, cx, cy + 3.8f, colour, juce::Justification::centred, cw - 16.0f);
        if (on)
            drawLamp (g, cx - widthOf (labels[i], f) * 0.5f - 7.0f, cy, true, 2.2f);
    }
}

void ZlSegments::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled()) return;
    const int n = labels.size();
    const int i = kind == Kind::List ? juce::jlimit (0, n - 1, (int) ((float) e.y / (float) getHeight() * (float) n))
                                     : juce::jlimit (0, n - 1, (int) ((float) e.x / (float) getWidth() * (float) n));
    if (i != unavailable)
        attachment.setValueAsCompleteGesture ((float) i);
}

ZlButton::ZlButton (juce::RangedAudioParameter& p, juce::String t, float r)
    : param (p), name (std::move (t)), radius (r),
      attachment (p, [this] (float v) { on = v > 0.5f; repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

void ZlButton::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    const float cx = (float) getWidth() * 0.5f, cy = radius + 1.0f;
    g.setColour (on ? lampFill() : skirt());
    g.fillEllipse (cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
    g.setColour (gold());
    g.drawEllipse (cx - radius, cy - radius, radius * 2.0f, radius * 2.0f, 0.9f);
    if (on) drawLamp (g, cx, cy, true, 3.0f);
    else
    {
        g.setColour (skirtLine());
        g.drawEllipse (cx - radius + 4.5f, cy - radius + 4.5f, radius * 2.0f - 9.0f, radius * 2.0f - 9.0f, 1.0f);
    }
    ZlText::put (g, *this, name, font (11.0f, false, 1.2f), cx, cy + radius + 14.0f, text(), juce::Justification::centred, (float) getWidth());
}

void ZlButton::mouseDown (const juce::MouseEvent&)
{
    if (! isEnabled()) return;
    down = true;
    attachment.beginGesture();
    attachment.setValueAsPartOfGesture (1.0f);
}

void ZlButton::mouseUp (const juce::MouseEvent&)
{
    if (! down) return;
    down = false;
    attachment.setValueAsPartOfGesture (0.0f);
    attachment.endGesture();
}

ZlLampSwitch::ZlLampSwitch (juce::RangedAudioParameter& p)
    : param (p), attachment (p, [this] (float v) { on = v > 0.5f; repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
}

void ZlLampSwitch::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    drawLamp (g, (float) getWidth() * 0.5f, (float) getHeight() * 0.5f, on, 3.4f);
}

void ZlLampSwitch::mouseDown (const juce::MouseEvent&)
{
    if (isEnabled()) attachment.setValueAsCompleteGesture (on ? 0.0f : 1.0f);
}

ZlCaption::ZlCaption (juce::String t, juce::Font f, juce::Colour c, juce::Justification j)
    : text (std::move (t)), font (std::move (f)), colour (c), just (j)
{
    setInterceptsMouseClicks (false, false);
}

void ZlCaption::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    const float x = just == juce::Justification::centred ? (float) getWidth() * 0.5f
                  : just == juce::Justification::centredRight ? (float) getWidth() : 0.0f;
    ZlText::put (g, *this, text, font, x, (float) getHeight() - 4.0f, colour, just, (float) getWidth());
}

void ZlLockPill::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    if (locked)
    {
        g.setColour (lampFill());
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    }
    g.setColour (gold());
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.7f);
    drawLamp (g, r.getCentreX(), r.getCentreY(), locked, 3.0f);
}

void ZlStepper::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (gold());
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.7f);
    const float cy = r.getCentreY() + 4.0f;
    ZlText::put (g, *this, text, font (11.0f, false, 1.0f), r.getCentreX(), cy, ZlStyle::text(), juce::Justification::centred, 30.0f);
    ZlText::put (g, *this, juce::String::fromUTF8 ("\xe2\x88\x92"), font (12.0f), 10.0f, cy, goldText(), juce::Justification::centred);
    ZlText::put (g, *this, "+", font (12.0f), (float) getWidth() - 11.0f, cy, goldText(), juce::Justification::centred);
}

void ZlStepper::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || ! onStep) return;
    if (e.x < getWidth() / 3)             onStep (-1);
    else if (e.x >= getWidth() * 2 / 3)   onStep (1);
}

void ZlTextButton::paint (juce::Graphics& g)
{
    const ZlFade::Layer fade (g, *this);
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (gold());
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 0.7f);
    ZlText::put (g, *this, text, font (10.0f, false, 1.0f), r.getCentreX(), r.getCentreY() + 4.0f, ZlStyle::text(),
                 juce::Justification::centred, r.getWidth() - 10.0f);
}
