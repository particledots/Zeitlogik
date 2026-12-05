#include "PluginEditor.h"

#include <algorithm>
#include <cmath>
#include <map>

using namespace ZlStyle;
using namespace ZlUI;

namespace
{
    juce::String utf (const char* s) { return juce::String::fromUTF8 (s); }

    constexpr float kKnobScale = 1.05f, kTempoKnobScale = 0.85f;
    constexpr int kSpreadX = 484, kProbX = 622, kWidthX = 736, kKnobY = 115;
    constexpr int kTableTop = 566, kTableStep = 23;
    constexpr int kTableX[2] = { 12, 504 };

    const juce::Colour clear;

    // A small lamp of the 8-step mask, faded as a whole when no mask is at work. (A transparency layer would do the
    // same at many times the cost, 30 times a second.)
    void maskLamp (juce::Graphics& g, float cx, float cy, bool lit, float alpha)
    {
        if (alpha >= 1.0f) { drawLamp (g, cx, cy, lit, 2.5f); return; }
        if (lit)
        {
            g.setColour (lamp().withAlpha (0.22f * alpha));
            g.fillEllipse (cx - 5.5f, cy - 5.5f, 11.0f, 11.0f);
            g.setColour (lamp().withAlpha (alpha));
            g.fillEllipse (cx - 2.5f, cy - 2.5f, 5.0f, 5.0f);
        }
        else
        {
            g.setColour (muted().withAlpha (alpha));
            g.drawEllipse (cx - 2.2f, cy - 2.2f, 4.4f, 4.4f, 0.9f);
        }
    }

    void line (juce::Graphics& g, const juce::Path& p, float w = 0.9f)
    {
        g.setColour (gold());
        g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    void segment (juce::Graphics& g, float x1, float y1, float x2, float y2, float w = 0.9f)
    {
        juce::Path p; p.startNewSubPath (x1, y1); p.lineTo (x2, y2); line (g, p, w);
    }
    void node (juce::Graphics& g, float x, float y)
    {
        g.setColour (gold());
        g.fillEllipse (x - 1.9f, y - 1.9f, 3.8f, 3.8f);
    }
    void bubble (juce::Graphics& g, float x, float y)       // the "not" ring of a gate symbol
    {
        g.setColour (panel());
        g.fillEllipse (x - 3.6f, y - 3.6f, 7.2f, 7.2f);
        g.setColour (gold());
        g.drawEllipse (x - 3.6f, y - 3.6f, 7.2f, 7.2f, 1.0f);
    }
    juce::Rectangle<int> knobBounds (int cx, int cy, float scale)
    {
        const int d = juce::roundToInt (62.0f * scale);
        return { cx - d / 2, cy - d / 2, d, d };
    }
    void rangeArc (juce::Graphics& g, float cx, float cy, float scale, int ticks)
    {
        const float r = 27.0f * scale, a0 = juce::degreesToRadians (-135.0f), a1 = juce::degreesToRadians (135.0f);
        juce::Path arc;
        arc.addCentredArc (cx, cy, r, r, 0.0f, a0, a1, true);
        line (g, arc);
        auto at = [&] (float a, float rr) { return juce::Point<float> (cx + rr * std::sin (a), cy - rr * std::cos (a)); };
        const auto p0 = at (a0, r), p1 = at (a1, r);
        node (g, p0.x, p0.y);
        node (g, p1.x, p1.y);
        for (int i = 0; i < ticks; ++i)
        {
            const float a = a0 + (a1 - a0) * (float) i / (float) (ticks - 1);
            const auto q = at (a, r - 0.5f), t = at (a, r + (i == ticks / 2 ? 4.5f : 3.0f));
            segment (g, q.x, q.y, t.x, t.y);
        }
    }
    void frame (juce::Graphics& g, const juce::Component& c, float x, float y, float w, float h, const juce::String& title)
    {
        g.setColour (gold());
        g.drawRoundedRectangle (x, y, w, h, 10.0f, 0.9f);
        const auto f = font (11.0f, false, 2.5f);
        g.setColour (panel());
        g.fillRect (x + 12.0f, y - 5.0f, widthOf (title, f) + 12.0f, 10.0f);
        ZlText::put (g, c, title, f, x + 18.0f, y + 4.0f, goldText(), juce::Justification::centredLeft);
    }
}

// ================================================================================================ the lines

namespace ZlUI
{
std::vector<Net> routes (const zl::Wiring& w)
{
    using P = juce::Point<float>;
    // gate sources: where each leaves, the height it comes back at, and its own upright lane beside the inputs
    static const float exitX[zl::kNumGates] = { 864, 872, 878, 886, 904, 912, 920 };
    static const float backY[zl::kNumGates] = { 296, 304, 370, 378, 458, 446, 506 };
    static const float ownX[zl::kNumGates]  = { 474.5f, 487.0f, 478.0f, 490.0f, 481.0f, 496.5f, 500.0f };
    static const float clockLane[zl::kNumClocks] = { 448, 434, 420, 462, 441, 427, 413 };
    static const int normalInput[zl::kNumGates] = { -1, zl::kInOrA, -1, zl::kInXorB, zl::kInNot, -1, -1 };

    // what feeds what (AND B on its normal is drawn as a branch from AND A)
    std::map<int, std::vector<int>> targets;
    std::vector<int> order;
    for (int i = 0; i < zl::kNumInputs; ++i)
    {
        if (i == zl::kInAndB && w.normal[i]) continue;
        const int s = w.source[i];
        const bool clock = s >= zl::kSrcClock1 && s <= zl::kSrcClock7;
        if (! clock && zl::sourceGroup (s) < 0) continue;
        if (targets.count (s) == 0) order.push_back (s);
        targets[s].push_back (i);
    }

    std::vector<Net> nets;
    int lanes = 0;
    for (int s : order)
    {
        const auto& t = targets[s];
        Net n;
        n.source = s;
        float fromX, fromY, laneX;
        std::vector<P> lead;
        if (s >= zl::kSrcClock1 && s <= zl::kSrcClock7)
        {
            fromX = kNodeX;
            fromY = clockY (s - zl::kSrcClock1);
            laneX = clockLane[lanes++ % zl::kNumClocks];
            lead = { { fromX, fromY }, { laneX, fromY } };
        }
        else
        {
            const int g = s - zl::kSrcAnd;
            fromX = kExitX;
            fromY = kGateY[g];
            laneX = t.size() == 1 && t[0] == normalInput[g] ? 484.0f : ownX[g];
            lead = { { fromX, fromY }, { exitX[g], fromY }, { exitX[g], backY[g] }, { laneX, backY[g] } };
            n.dots.push_back ({ fromX, fromY });
        }
        const float trunkY = lead.back().y;
        std::vector<float> ys { trunkY };
        for (int i : t)
        {
            auto run = lead;
            run.push_back ({ laneX, kInputY[i] });
            run.push_back ({ kEntryX, kInputY[i] });
            n.runs.push_back (std::move (run));
            ys.push_back (kInputY[i]);
        }
        const auto [lo, hi] = std::minmax_element (ys.begin(), ys.end());
        for (float y : ys)
            if (y > *lo && y < *hi)
                n.dots.push_back ({ laneX, y });
        nets.push_back (std::move (n));
    }

    if (w.normal[zl::kInAndB])
    {
        const float a = kInputY[zl::kInAndA], b = kInputY[zl::kInAndB];
        const int s = w.source[zl::kInAndA];
        Net* into = nullptr;
        for (auto& n : nets)
            if (n.source == s && targets[s].end() != std::find (targets[s].begin(), targets[s].end(), (int) zl::kInAndA))
                into = &n;
        if (into == nullptr)
        {
            nets.push_back ({});
            into = &nets.back();
            into->source = s;
            into->runs.push_back ({ { kEntryX, a }, { kTeeX, a }, { kTeeX, b }, { kEntryX, b } });
        }
        else
        {
            into->runs.push_back ({ { kTeeX, a }, { kTeeX, b }, { kEntryX, b } });
            into->dots.push_back ({ kTeeX, a });
        }
    }
    return nets;
}

juce::Path netPath (const std::vector<Net>& nets, size_t which)
{
    juce::Path p;
    for (const auto& run : nets[which].runs)
    {
        p.startNewSubPath (run[0]);
        for (size_t i = 1; i < run.size(); ++i)
        {
            const auto a = run[i - 1], b = run[i];
            if (juce::exactlyEqual (a.y, b.y) && ! juce::exactlyEqual (a.x, b.x))
            {
                const float lo = std::min (a.x, b.x), hi = std::max (a.x, b.x), dir = b.x > a.x ? 1.0f : -1.0f, y = a.y;
                std::vector<float> hops;
                for (size_t m = 0; m < nets.size(); ++m)
                {
                    if (m == which) continue;
                    for (const auto& other : nets[m].runs)
                        for (size_t j = 1; j < other.size(); ++j)
                        {
                            const auto c = other[j - 1], d = other[j];
                            if (juce::exactlyEqual (c.x, d.x) && y > std::min (c.y, d.y) + 0.5f && y < std::max (c.y, d.y) - 0.5f && c.x > lo && c.x < hi)
                                hops.push_back (c.x);
                        }
                }
                std::sort (hops.begin(), hops.end());
                if (dir < 0) std::reverse (hops.begin(), hops.end());
                for (size_t h = 0; h < hops.size(); )
                {   // crossings close together share one hop
                    size_t k = h;
                    while (k + 1 < hops.size() && std::abs (hops[k + 1] - hops[k]) < 8.5f) ++k;
                    const float in = hops[h], outX = hops[k];
                    const float start = juce::jlimit (lo, hi, in - 4.0f * dir), stop = juce::jlimit (lo, hi, outX + 4.0f * dir);
                    p.lineTo (start, y);
                    p.cubicTo (start, y - 2.3f, in - 2.2f * dir, y - 4.0f, in, y - 4.0f);
                    p.lineTo (outX, y - 4.0f);
                    p.cubicTo (outX + 2.2f * dir, y - 4.0f, stop, y - 2.3f, stop, y);
                    h = k + 1;
                }
            }
            p.lineTo (b);
        }
    }
    return p;
}
}

// ================================================================================================ panel

template <typename T> T& ZeitlogikPanel::add (std::unique_ptr<T> c, juce::Rectangle<int> r, const juce::String& id)
{
    auto& ref = *c;
    ref.setBounds (r);
    ref.setComponentID (id);
    addAndMakeVisible (ref);
    owned.push_back (std::move (c));
    return ref;
}

ZlMenu& ZeitlogikPanel::menu (const juce::String& id, juce::Rectangle<int> r)
{
    auto& m = add (std::make_unique<ZlMenu>(), r, id);
    if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id)))
    {
        const bool inputs = id.startsWith ("in");
        int itemId = 1;
        for (int i = 0; i < c->choices.size(); ++i)
        {
            const juce::String name = c->choices[i];
            if (inputs)
            {
                int input = 0;
                for (int k = 0; k < zl::kNumInputs; ++k) if (id == ZlParams::inputIds[k]) input = k;
                const int s = ZlParams::sourceFromIndex (input, i);
                if (s == zl::kSrcClock1 || s == zl::kSrcNoteA || s == zl::kSrcAnd) m.addSeparator();
            }
            if (id == ZlParams::resetNote && i > 0)         // Off, then the notes, one sub-menu for each octave
            {
                juce::PopupMenu octave;
                for (; i < c->choices.size() && (int) octave.getNumItems() < 12; ++i) { octave.addItem (itemId, c->choices[i]); ++itemId; }
                --i;
                m.getRootMenu()->addSubMenu ("Octave " + juce::String ((itemId - 3) / 12 - 2), octave);
                continue;
            }
            m.addItem (name, itemId);
            ++itemId;
        }
    }
    else if (auto* p = apvts.getParameter (id))
    {
        const auto range = p->getNormalisableRange();
        const int lo = juce::roundToInt (range.start), hi = juce::roundToInt (range.end);
        if (hi - lo == 127)
        {   // note menus: one sub-menu for each octave
            auto* root = m.getRootMenu();
            for (int base = 0; base < 128; base += 12)
            {
                juce::PopupMenu octave;
                for (int n = base; n < std::min (128, base + 12); ++n) octave.addItem (n + 1, ZlParams::noteName (n));
                root->addSubMenu ("Octave " + juce::String (base / 12 - 2), octave);
            }
        }
        else
            for (int v = lo; v <= hi; ++v) m.addItem (juce::String (v), v - lo + 1);
    }
    m.bind (apvts, id);
    return m;
}

ZlSegments& ZeitlogikPanel::segments (const juce::String& id, juce::StringArray labels, juce::Rectangle<int> r,
                                      ZlSegments::Kind kind, ZlSegments::Look look_)
{
    return add (std::make_unique<ZlSegments> (*apvts.getParameter (id), std::move (labels), kind, look_), r, id);
}

ZlKnob& ZeitlogikPanel::knob (const juce::String& id, int cx, int cy, float scale)
{
    return add (std::make_unique<ZlKnob> (apvts, id), knobBounds (cx, cy, scale), id);
}

ZlCaption& ZeitlogikPanel::caption (const juce::String& id, const juce::String& t, juce::Font f, juce::Colour c,
                                    juce::Justification j, float x, float baseline, int width)
{
    const int left = juce::roundToInt (j == juce::Justification::centred ? x - (float) width * 0.5f : x);
    return add (std::make_unique<ZlCaption> (t, std::move (f), c, j),
                { left, juce::roundToInt (baseline) - 11, width, 15 }, id);
}

ZeitlogikPanel::ZeitlogikPanel (ZeitlogikAudioProcessor& p)
    : proc (p), apvts (p.getValueTreeState())
{
    using namespace ZlParams;
    setComponentID (kZlPanelId);
    setLookAndFeel (&lnf);

    // The two stored pictures: the fixed artwork, and the patching lines over it
    for (auto* layer : { &backdrop, &wires })
    {
        layer->setBounds (0, 0, W, H);
        layer->setInterceptsMouseClicks (false, false);
        layer->setBufferedToImage (true);
        addAndMakeVisible (layer);
    }
    backdrop.setComponentID ("backdrop");
    wires.setComponentID ("wires");
    backdrop.draw = [this] (juce::Graphics& g) { paintBackdrop (g); };
    wires.draw = [this] (juce::Graphics& g) { paintWires (g); };

    // ---- header
    for (int i = 0; i < ZeitlogikAudioProcessor::kNumZooms; ++i)
        zoomMenu.addItem (juce::String (juce::roundToInt (ZeitlogikAudioProcessor::kZooms[i] * 100.0f)) + " %", i + 1);
    zoomMenu.setSelectedId (proc.getZoom() + 1, juce::dontSendNotification);
    zoomMenu.onChange = [this] { if (onZoomChosen && zoomMenu.getSelectedId() > 0) onZoomChosen (zoomMenu.getSelectedId() - 1); };
    zoomMenu.setBounds (890, 16, 88, 18);
    zoomMenu.setComponentID ("zoom");
    addAndMakeVisible (zoomMenu);

    // ---- clock
    segments (tempoSource, { "LOGIC", "INTERNAL", "NOTES" }, { 120, 64, 264, 20 }, ZlSegments::Kind::Pill, {});
    internalParts.push_back (&knob (tempo, 150, 135, kTempoKnobScale));
    internalParts.push_back (&caption ("tempoName", "TEMPO", font (11.0f, false, 1.2f), text(), juce::Justification::centred, 150, 176, 52));
    tapButton = &add (std::make_unique<ZlButton> (*apvts.getParameter (tap), "TAP", 13.0f), { 192, 121, 40, 45 }, tap);
    internalParts.push_back (tapButton);
    add (std::make_unique<ZlButton> (*apvts.getParameter (reset), "RESET", 13.0f), { 242, 121, 52, 45 }, reset);
    runParts.push_back (&caption ("runName", "RUN", font (10.0f, false, 1.5f), goldText(), juce::Justification::centredLeft, 305, 114, 40));
    runParts.push_back (&segments (run, { "WITH LOGIC", "FREE" }, { 302, 120, 90, 32 }, ZlSegments::Kind::List, { 9.5f, 0.6f, 2.6f, 18.0f }));
    menu (resetEvery, { 280, 175, 104, 18 });

    // ---- spread and probability
    knob (ZlParams::spread, kSpreadX, kKnobY, kKnobScale);
    knob (probability, kProbX, kKnobY, kKnobScale);
    knob (pulseWidth, kWidthX, kKnobY, kKnobScale);
    segments (mode, { "LOCK PROGRAM", "REGULAR", "LIVE" }, { 784, 82, 112, 57 }, ZlSegments::Kind::List, { 10.0f, 0.8f, 2.8f, 20.0f });
    stepper = &add (std::make_unique<ZlStepper>(), { 906, 87, 66, 20 }, pattern);
    stepper->onStep = [this] (int by) { proc.stepPattern (by); tick(); };
    {
        auto b = std::make_unique<ZlTextButton> ("NEW");
        b->onClick = [this] { proc.stepPattern (1); tick(); };
        newButton = &add (std::move (b), { 906, 114, 66, 20 }, "newPattern");
        auto u = std::make_unique<ZlTextButton> ("UNLOCK ALL OUTPUTS");
        u->onClick = [this] { proc.unlockAll(); tick(); };
        unlockButton = &add (std::move (u), { 788, 169, 184, 20 }, "unlockAll");
    }

    // ---- clock outputs
    for (int c = 0; c < zl::kNumClocks; ++c)
    {
        auto pill = std::make_unique<ZlLockPill>();
        pill->onClick = [this, c] { proc.toggleLock (c); tick(); };
        lockPill[c] = &add (std::move (pill), { 310, juce::roundToInt (clockY (c)) - 10, 40, 20 }, clockId (c, kLock));
    }

    // ---- logic inputs
    for (int i = 0; i < zl::kNumInputs; ++i)
        inputMenu[i] = &menu (inputIds[i], { 504, juce::roundToInt (kInputY[i]) - 9, 106, 18 });

    // ---- note settings: clocks on the left, gates on the right
    for (int o = 0; o < zl::kNumOutputs; ++o)
    {
        const int table = o < zl::kNumClocks ? 0 : 1, row = o < zl::kNumClocks ? o : o - zl::kNumClocks;
        const int L = kTableX[table], y = kTableTop + kTableStep * row;
        const juce::String name = table == 0 ? "CLOCK " + juce::String (row + 1) : juce::String (zl::gateName (row));
        auto& parts = outputParts[o];
        parts.push_back (&caption ("name" + juce::String (o), name, font (10.5f, false, 1.0f), text(), juce::Justification::centredLeft,
                                   (float) L + 16.0f, (float) y + 4.0f, 76));
        add (std::make_unique<ZlLampSwitch> (*apvts.getParameter (outputId (o, kOn))), { L + 102, y - 10, 20, 20 }, outputId (o, kOn));
        parts.push_back (&menu (outputId (o, kNote), { L + 142, y - 9, 70, 18 }));
        parts.push_back (&menu (outputId (o, kChannel), { L + 226, y - 9, 48, 18 }));
        parts.push_back (&add (std::make_unique<ZlNumber> (apvts, outputId (o, kVelocity)), { L + 294, y - 9, 52, 18 }, outputId (o, kVelocity)));
        parts.push_back (&menu (outputId (o, kLength), { L + 370, y - 9, 98, 18 }));
    }

    // ---- MIDI in and presets
    {
        const juce::String ids[9] = { listenChannel, noteInIds[0], noteInIds[1], noteInIds[2], noteInIds[3], clockNote, resetNote, follow, passOn };
        for (int i = 0; i < 9; ++i)
            midiMenu[i] = &menu (ids[i], { juce::roundToInt (23.0f + 78.4f * (float) i), 777, 72, 18 });
        auto presets = std::make_unique<ZlMenu>();
        for (int i = 0; i < zl::kNumPresets; ++i) presets->addItem (zl::presetName (i), i + 1);
        presetMenu = &add (std::move (presets), { 760, 767, 212, 22 }, "presets");
        presetMenu->onChange = [this]
        {
            if (presetMenu->getSelectedId() > 0) { proc.loadPreset (presetMenu->getSelectedId() - 1); tick(); }
        };
    }

    setSize (W, H);
    wiring = zl::resolve (proc.currentSettings().input);
    setWiring (wiring);
    tick();
    startTimerHz (30);
}

ZeitlogikPanel::~ZeitlogikPanel()
{
    stopTimer();
    owned.clear();
    setLookAndFeel (nullptr);
}

juce::Component* ZeitlogikPanel::find (const juce::String& id) { return findChildWithID (id); }

juce::String ZeitlogikPanel::headerRightText() { return juce::String ("MIDI EFFECT  ") + JucePlugin_VersionString; }

juce::Array<juce::Rectangle<int>> ZeitlogikPanel::liveAreas()
{
    juce::Array<juce::Rectangle<int>> a;
    a.add ({ 24, 100, 94, 94 });              // 0: tempo, play state, position
    a.add ({ 20, 246, 284, 258 });            // 1: the clock rows
    a.add ({ 791, 243, 22, 256 });            // 2: the gate lamps
    a.add ({ 924, 243, 52, 256 });            // 3: the gate outputs' notes
    a.add ({ 436, 171, 336, 15 });            // 4: the three knob values
    return a;
}

// ------------------------------------------------------------------------------------------------ the 30 Hz turn

View ZeitlogikPanel::look()
{
    const zl::Settings s = proc.currentSettings();
    const zl::Display& d = proc.getDisplay();
    View v;
    const bool internal = s.tempoSource == zl::kFromInternal;
    const bool running = d.running.load(), host = d.hostPlaying.load();
    v.bpm = juce::String (internal && ! running ? s.tempo : d.bpm.load(), 1);
    v.playing = running;
    const bool waiting = ! running && d.waiting.load() && s.tempoSource == zl::kFromNotes;
    v.state = running ? "PLAYING" : waiting ? "WAITING" : "STOPPED";
    if (waiting)
        v.position = "FOR THE CLOCK NOTE";
    else if (running && ! host)
        v.position = "FREE-RUNNING";
    else
    {
        const double beats = d.beats.load() + 1.0e-6;
        const double num = (double) juce::jmax (1, d.sigNum.load()), unit = 4.0 / (double) juce::jmax (1, d.sigDen.load());
        const double bar = std::floor (beats / (num * unit));
        const int beat = 1 + juce::jlimit (0, (int) num - 1, (int) std::floor ((beats - bar * num * unit) / unit));
        v.position = beats < 0.0 ? juce::String ("COUNT-IN") : "BAR " + juce::String ((juce::int64) bar + 1) + utf (" \xc2\xb7 BEAT ") + juce::String (beat);
    }

    const unsigned high = running ? d.high.load() : 0u;
    for (int i = 0; i < zl::kNumOutputs; ++i)
    {
        const std::uint32_t n = d.pulses[i].load();
        if (n != seenPulses[i]) { seenPulses[i] = n; flash[i] = first || ! running ? 0 : 2; }
        const bool lit = (high >> i & 1u) != 0 || flash[i] > 0;       // a very short pulse still shows
        if (flash[i] > 0) --flash[i];
        if (lit) v.lamps |= 1u << i;
    }

    for (int c = 0; c < zl::kNumClocks; ++c)
    {
        const zl::ClockVoice cv = zl::clockVoice (s, c);
        v.division[c] = zl::divisionName (cv.division);
        const zl::Chance ch = zl::chanceFor (cv.probability);
        v.step[c] = -1;
        switch (ch.kind)
        {
            case zl::Chance::Always: v.chance[c] = "100 %"; v.mask[c] = 0xffu; break;
            case zl::Chance::Coin:   v.chance[c] = "coin " + juce::String (ch.percent) + " %"; v.mask[c] = 0; break;
            case zl::Chance::Mask:
                v.chance[c] = juce::String (ch.steps) + " of 8";
                v.mask[c] = zl::maskBits (cv.pattern, c, ch.steps);
                v.maskOn[c] = true;
                if (running) v.step[c] = (int) (((d.step[c].load() % 8) + 8) % 8);
                break;
            case zl::Chance::Never:  v.chance[c] = "nothing"; v.mask[c] = 0; break;
        }
        v.chanceBright[c] = v.maskOn[c] || cv.locked;
    }
    for (int g = 0; g < zl::kNumGates; ++g)
    {
        const auto& o = s.out[zl::kNumClocks + g];
        v.noteOn[g] = o.on;
        v.note[g] = o.on ? ZlParams::noteName (o.note) : juce::String ("off");
    }
    v.spread = ZlParams::spreadText (s.spread).toUpperCase();
    const zl::Chance ch = zl::chanceFor (s.probability);
    v.probability = ch.kind == zl::Chance::Never ? juce::String ("NOTHING") : ZlParams::chanceText (s.probability).toUpperCase();
    v.width = juce::String (s.pulseWidth) + " %";
    return v;
}

void ZeitlogikPanel::dimStates()
{
    const zl::Settings s = proc.currentSettings();
    auto fade = [] (juce::Component* c, float a) { if (c != nullptr) ZlFade::set (*c, a); };
    auto able = [] (juce::Component* c, bool e) { if (c != nullptr && c->isEnabled() != e) c->setEnabled (e); };

    const bool internal = s.tempoSource == zl::kFromInternal;
    const bool fromNotes = s.tempoSource == zl::kFromNotes;
    for (auto* c : internalParts) fade (c, internal ? 1.0f : dimAlpha);
    for (auto* c : runParts) fade (c, internal || fromNotes ? 1.0f : dimAlpha);
    able (tapButton, internal);

    // MIDI in: faded while it has nothing to do, but always there to be set
    {
        const zl::Wiring w = zl::resolve (s.input);
        bool noteUse[4] {};
        bool anyNote = false;
        for (int i = 0; i < zl::kNumInputs; ++i)
        {
            const int src = w.source[i];
            if (src >= zl::kSrcNoteA && src <= zl::kSrcNoteD) noteUse[src - zl::kSrcNoteA] = true;
            anyNote = anyNote || (src >= zl::kSrcNoteA && src <= zl::kSrcAnyNote);
        }
        const bool listens = anyNote || fromNotes || s.resetNote >= 0;
        const bool used[9] = { listens, noteUse[0], noteUse[1], noteUse[2], noteUse[3], fromNotes, true, fromNotes, true };
        for (int i = 0; i < 9; ++i) fade (midiMenu[i], used[i] ? 1.0f : dimAlpha);
    }

    // the preset box names the preset the settings still match
    if (! presetMenu->isPopupActive())
    {
        int match = -1;
        for (int i = 0; i < zl::kNumPresets && match < 0; ++i)
            if (zl::matchesPreset (i, s)) match = i;
        const juce::String shown = match < 0 ? juce::String ("Choose a preset") : juce::String();
        if (presetMenu->getSelectedId() != match + 1 || presetMenu->getProperties()["shown"].toString() != shown)
        {
            presetMenu->getProperties().set ("shown", shown);
            presetMenu->setSelectedId (match + 1, juce::dontSendNotification);
            presetMenu->repaint();
        }
    }

    const bool patternCounts = s.probability != 0 && std::abs (s.probability) != 100;
    fade (stepper, patternCounts ? 1.0f : dimAlpha);
    fade (newButton, patternCounts ? 1.0f : dimAlpha);
    stepper->setText (juce::String (s.pattern));

    bool anyLock = false;
    for (int c = 0; c < zl::kNumClocks; ++c)
    {
        anyLock = anyLock || s.lock[c].on;
        lockPill[c]->setLocked (s.lock[c].on);
        able (lockPill[c], s.mode == zl::kLockProgram);
        fade (lockPill[c], s.mode == zl::kLockProgram ? 1.0f : s.mode == zl::kRegular && s.lock[c].on ? 0.55f : dimAlpha);
    }
    fade (unlockButton, anyLock ? 1.0f : dimAlpha);
    able (unlockButton, anyLock);

    for (int o = 0; o < zl::kNumOutputs; ++o)
        for (auto* c : outputParts[o])
            fade (c, s.out[o].on ? 1.0f : 0.55f);
}

void ZeitlogikPanel::setWiring (const zl::Wiring& w)
{
    wiring = w;
    const zl::Settings s = proc.currentSettings();
    for (int i = 0; i < zl::kNumInputs; ++i)
    {
        const juce::String shown = w.loop[i] ? juce::String ("LOOP: ") + zl::sourceName (s.input[i]) : juce::String();
        if (inputMenu[i]->getProperties()["shown"].toString() != shown)
        {
            inputMenu[i]->getProperties().set ("shown", shown);
            ZlFade::set (*inputMenu[i], shown.isEmpty() ? 1.0f : 0.6f);
            inputMenu[i]->repaint();
        }
    }
    wires.repaint();
}

void ZeitlogikPanel::tick()
{
    if (zoomMenu.getSelectedId() != proc.getZoom() + 1)
        zoomMenu.setSelectedId (proc.getZoom() + 1, juce::dontSendNotification);

    const zl::Wiring w = zl::resolve (proc.currentSettings().input);
    bool changed = false;
    for (int i = 0; i < zl::kNumInputs; ++i)
        changed = changed || w.source[i] != wiring.source[i] || w.normal[i] != wiring.normal[i] || w.loop[i] != wiring.loop[i];
    if (changed) setWiring (w);

    dimStates();

    const View v = look();
    const auto areas = liveAreas();
    bool dirty[5] = { first, first, first, first, first };
    dirty[0] = dirty[0] || v.bpm != view.bpm || v.state != view.state || v.position != view.position || v.playing != view.playing;
    for (int c = 0; c < zl::kNumClocks; ++c)
        dirty[1] = dirty[1] || v.division[c] != view.division[c] || v.chance[c] != view.chance[c] || v.mask[c] != view.mask[c]
                || v.maskOn[c] != view.maskOn[c] || v.chanceBright[c] != view.chanceBright[c] || v.step[c] != view.step[c]
                || ((v.lamps ^ view.lamps) >> c & 1u) != 0;
    dirty[2] = dirty[2] || ((v.lamps ^ view.lamps) >> zl::kNumClocks) != 0;
    for (int g = 0; g < zl::kNumGates; ++g)
        dirty[3] = dirty[3] || v.note[g] != view.note[g] || v.noteOn[g] != view.noteOn[g];
    dirty[4] = dirty[4] || v.spread != view.spread || v.probability != view.probability || v.width != view.width;
    view = v;
    first = false;
    for (int i = 0; i < 5; ++i)
        if (dirty[i]) repaint (areas[i]);
}

// ------------------------------------------------------------------------------------------------ fixed artwork

void ZeitlogikPanel::paintBackdrop (juce::Graphics& g)
{
    const juce::Component& me = backdrop;
    auto say = [&] (const juce::String& s, float x, float y, juce::Colour c, float size, juce::Justification j, float spacing,
                    bool medium = false, float room = 0.0f)
    {
        ZlText::put (g, me, s, font (size, medium, spacing), x, y, c, j, room);
    };
    const auto left = juce::Justification::centredLeft, mid = juce::Justification::centred, right = juce::Justification::centredRight;

    g.setColour (panel());
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 12.0f);

    // ---- header
    ZlText::put (g, me, "ZEITLOGIK", titleFont(), titleCentre, titleBaseline, goldText(), mid, titleRight - titleLeft);
    g.setColour (gold());
    g.fillRect (300.0f, 24.6f, ornamentLeftEnd - 300.0f, 0.8f);
    g.fillRect (ornamentRightStart, 24.6f, 700.0f - ornamentRightStart, 0.8f);
    node (g, 300.0f, 25.0f);
    node (g, 700.0f, 25.0f);
    say ("PARTICLEDOTS", 22, 29, muted(), 11.0f, left, 2.5f);
    say (headerRightText(), 862, 29, muted(), 11.0f, right, 2.5f);

    // ---- frames
    frame (g, me, 12, 54, 388, 150, "CLOCK");
    frame (g, me, 412, 54, 576, 150, "SPREAD & PROBABILITY");
    frame (g, me, 12, 218, 388, 296, "CLOCK OUTPUTS");
    frame (g, me, 470, 218, 518, 296, "LOGIC");
    frame (g, me, 12, 528, 484, 202, utf ("NOTES \xc2\xb7 CLOCK OUTPUTS"));
    frame (g, me, 504, 528, 484, 202, utf ("NOTES \xc2\xb7 GATE OUTPUTS"));
    frame (g, me, 12, 744, 720, 64, "MIDI IN");
    frame (g, me, 744, 744, 244, 64, "PRESETS");

    // ---- clock
    say ("TEMPO FROM", 28, 78, goldText(), 11.0f, left, 1.5f);
    say ("BPM", 30, 144, muted(), 10.0f, left, 1.5f);
    say ("RESET EVERY", 190, 188, goldText(), 10.0f, left, 1.2f);
    rangeArc (g, 150, 135, kTempoKnobScale, 0);

    // ---- spread and probability
    rangeArc (g, (float) kSpreadX, (float) kKnobY, kKnobScale, 9);
    rangeArc (g, (float) kProbX, (float) kKnobY, kKnobScale, 0);
    rangeArc (g, (float) kWidthX, (float) kKnobY, kKnobScale, 0);
    say ("SPREAD", kSpreadX, 163, text(), 11.0f, mid, 1.2f);
    say ("PROBABILITY", kProbX, 163, text(), 11.0f, mid, 1.2f);
    say ("PULSE WIDTH", kWidthX, 163, text(), 11.0f, mid, 1.2f);
    say ("ALL 1/4", 466, 79, muted(), 8.5f, right, 0.5f);
    say ("WIDE", 502, 79, muted(), 8.5f, left, 0.5f);
    say ("COIN TOSS", 603, 79, muted(), 8.5f, right, 0.5f);
    say ("8-STEP MASK", 641, 79, muted(), 8.5f, left, 0.5f);
    say ("MODE", 788, 79, goldText(), 10.0f, left, 1.5f);
    say ("PATTERN", 906, 79, goldText(), 10.0f, left, 1.5f);

    // ---- clock outputs
    say ("NOTE VALUE", 66, 236, goldText(), 9.0f, left, 0.8f);
    say ("8-STEP MASK", 187, 236, goldText(), 9.0f, mid, 0.8f);
    say ("CHANCE", 268, 236, goldText(), 9.0f, mid, 0.8f);
    say ("LOCK", 330, 236, goldText(), 9.0f, mid, 0.8f);
    for (int c = 0; c < zl::kNumClocks; ++c)
    {
        const float y = clockY (c);
        say (juce::String (c + 1), 47, y + 4, goldText(), 12.0f, mid, 0.0f, true);
        segment (g, 358, y, kNodeX, y);
        node (g, kNodeX, y);
    }

    // ---- logic: the gate symbols (drawn for this panel), their inputs and outputs
    say ("INPUTS", 557, 236, goldText(), 9.0f, mid, 0.8f);
    say ("OUTPUTS", 806, 236, goldText(), 9.0f, left, 0.8f);
    say ("MIDI NOTE", 950, 236, goldText(), 9.0f, mid, 0.8f);
    const char* letters[zl::kNumInputs] = { "A", "B", "A", "B", "A", "B", "IN" };
    for (int i = 0; i < zl::kNumInputs; ++i)
        say (letters[i], 624, kInputY[i] - 4.0f, muted(), 9.0f, mid, 0.5f);
    const float L = 662.0f;
    for (int pair = 0; pair < 3; ++pair)
    {
        const float ya = kInputY[pair * 2], yb = kInputY[pair * 2 + 1], c = (ya + yb) * 0.5f;
        const bool isAnd = pair == 0;
        for (int k = 0; k < 2; ++k)
        {
            const float y = k == 0 ? ya : yb, in = c + (k == 0 ? -7.0f : 7.0f);
            juce::Path p;
            p.startNewSubPath (610, y); p.lineTo (640, y); p.lineTo (650, in); p.lineTo (L + (isAnd ? 0.0f : 5.0f), in);
            line (g, p);
        }
        juce::Path s;
        float tip;
        if (isAnd)
        {
            s.startNewSubPath (L, c - 16); s.lineTo (L + 28, c - 16);
            s.cubicTo (L + 48, c - 16, L + 48, c + 16, L + 28, c + 16); s.lineTo (L, c + 16); s.closeSubPath();
            tip = L + 43;
        }
        else
        {
            s.startNewSubPath (L, c - 16);
            s.cubicTo (L + 26, c - 16, L + 42, c - 8, L + 50, c);
            s.cubicTo (L + 42, c + 8, L + 26, c + 16, L, c + 16);
            s.cubicTo (L + 10, c + 6, L + 10, c - 6, L, c - 16);
            s.closeSubPath();
            if (pair == 2) { s.startNewSubPath (L - 6, c - 16); s.cubicTo (L + 4, c - 6, L + 4, c + 6, L - 6, c + 16); }
            tip = L + 50;
        }
        line (g, s, 1.1f);
        say (zl::gateName (pair * 2), L + 24, c + 3.5f, text(), 9.5f, mid, 0.4f);
        segment (g, tip, c, 734, c);
        node (g, 734, c);
        juce::Path up; up.startNewSubPath (734, c); up.lineTo (744, ya); up.lineTo (792, ya); line (g, up);
        juce::Path down; down.startNewSubPath (734, c); down.lineTo (744, yb); down.lineTo (756, yb); line (g, down);
        bubble (g, 760, yb);
        segment (g, 764, yb, 792, yb);
    }
    {
        const float y = kInputY[zl::kInNot];
        segment (g, 610, y, 668, y);
        juce::Path t; t.startNewSubPath (668, y - 13); t.lineTo (698, y); t.lineTo (668, y + 13); t.closeSubPath();
        line (g, t, 1.1f);
        bubble (g, 702, y);
        segment (g, 706, y, 792, y);
        say ("NOT", 679, y - 17, text(), 9.5f, mid, 0.4f);
    }
    for (int o = 0; o < zl::kNumGates; ++o)
        say (zl::gateName (o), 814, kGateY[o] + 4.0f, text(), 11.5f, left, 1.0f, true);

    // ---- note settings
    for (int table = 0; table < 2; ++table)
    {
        const float T = (float) kTableX[table];
        say ("OUTPUT", T + 16, 547, goldText(), 9.0f, left, 0.8f);
        say ("MIDI", T + 112, 547, goldText(), 9.0f, mid, 0.8f);
        say ("NOTE", T + 177, 547, goldText(), 9.0f, mid, 0.8f);
        say ("CHANNEL", T + 250, 547, goldText(), 9.0f, mid, 0.8f);
        say ("VELOCITY", T + 320, 547, goldText(), 9.0f, mid, 0.8f);
        say ("LENGTH", T + 419, 547, goldText(), 9.0f, mid, 0.8f);
    }

    // ---- MIDI in
    const char* in[9] = { "LISTEN ON", "NOTE A", "NOTE B", "NOTE C", "NOTE D", "CLOCK NOTE", "RESET NOTE", "FOLLOW", "PASS ON" };
    for (int i = 0; i < 9; ++i)
        say (in[i], 59.0f + 78.4f * (float) i, 766, goldText(), 9.0f, mid, 0.6f, false, 76.0f);
}

void ZeitlogikPanel::paintWires (juce::Graphics& g)
{
    const auto nets = routes (wiring);
    for (size_t n = 0; n < nets.size(); ++n)
        line (g, netPath (nets, n));
    for (const auto& n : nets)
        for (const auto& d : n.dots)
            node (g, d.x, d.y);
    for (int i = 0; i < zl::kNumInputs; ++i)
        node (g, kEntryX, kInputY[i]);
}

// ------------------------------------------------------------------------------------------------ live drawing

void ZeitlogikPanel::paintOverChildren (juce::Graphics& g)
{
    // Only what lies in the area being redrawn is drawn (text is the expensive part).
    const auto clip = g.getClipBounds();
    const auto areas = liveAreas();
    const auto left = juce::Justification::centredLeft, mid = juce::Justification::centred;
    auto say = [&] (const juce::String& s, float x, float y, juce::Colour c, float size, juce::Justification j, float spacing, float room)
    {
        ZlText::put (g, *this, s, font (size, false, spacing), x, y, c, j, room);
    };

    if (clip.intersects (areas[0]))
    {
        say (view.bpm, 28, 128, text(), 30.0f, left, 0.5f, 88.0f);
        drawLamp (g, 33, 164, view.playing);
        say (view.state, 44, 168, view.playing ? text() : muted(), 11.0f, left, 1.5f, 76.0f);
        say (view.position, 28, 189, muted(), 10.0f, left, 1.0f, 150.0f);
    }

    if (clip.intersects (areas[1]))
        for (int c = 0; c < zl::kNumClocks; ++c)
        {
            const float y = clockY (c);
            if (! clip.intersects (juce::Rectangle<int> { 20, (int) y - 14, 284, 28 })) continue;
            drawLamp (g, 30, y, (view.lamps >> c & 1u) != 0, 4.2f);
            say (view.division[c], 66, y + 4, text(), 12.0f, left, 0.6f, 74.0f);
            for (int k = 0; k < 8; ++k)
                maskLamp (g, 145.0f + 12.0f * (float) k, y, (view.mask[c] >> k & 1u) != 0, view.maskOn[c] ? 1.0f : dimAlpha);
            if (view.step[c] >= 0)
            {
                g.setColour (text());
                g.fillRect (141.0f + 12.0f * (float) view.step[c], y + 8.3f, 8.0f, 1.4f);
            }
            say (view.chance[c], 268, y + 4, view.chanceBright[c] ? text() : muted(), 10.0f, mid, 0.4f, 56.0f);
        }

    for (int o = 0; o < zl::kNumGates; ++o)
    {
        const int y = (int) kGateY[o];
        if (clip.intersects (juce::Rectangle<int> { 791, y - 11, 22, 22 }))
            drawLamp (g, 802, (float) y, (view.lamps >> (zl::kNumClocks + o) & 1u) != 0, 4.2f);
        if (clip.intersects (juce::Rectangle<int> { 924, y - 10, 52, 20 }))
            say (view.note[o], 950, (float) y + 4.0f, view.noteOn[o] ? text() : muted().withAlpha (0.6f), 11.0f, mid, 0.6f, 50.0f);
    }

    if (clip.intersects (areas[4]))
    {
        say (view.spread, (float) kSpreadX, 182, muted(), 11.0f, mid, 1.2f, 92.0f);
        say (view.probability, (float) kProbX, 182, muted(), 11.0f, mid, 1.2f, 112.0f);
        say (view.width, (float) kWidthX, 182, muted(), 11.0f, mid, 1.2f, 60.0f);
    }
}

// ================================================================================================ editor

ZeitlogikAudioProcessorEditor::ZeitlogikAudioProcessorEditor (ZeitlogikAudioProcessor& p)
    : AudioProcessorEditor (p), proc (p), panel (p)
{
    addAndMakeVisible (panel);
    panel.onZoomChosen = [this] (int z) { applyZoom (z); };
    setResizable (false, false);
    applyZoom (proc.getZoom());
}

void ZeitlogikAudioProcessorEditor::applyZoom (int z)
{
    proc.setZoom (z);
    const float s = ZeitlogikAudioProcessor::kZooms[proc.getZoom()];
    setSize (juce::roundToInt ((float) ZeitlogikPanel::W * s), juce::roundToInt ((float) ZeitlogikPanel::H * s));
}

void ZeitlogikAudioProcessorEditor::paint (juce::Graphics& g) { g.fillAll (ZlStyle::window()); }

void ZeitlogikAudioProcessorEditor::resized()
{
    const float s = (float) getWidth() / (float) ZeitlogikPanel::W;
    panel.setTransform (juce::AffineTransform::scale (s));
    panel.setBounds (0, 0, ZeitlogikPanel::W, ZeitlogikPanel::H);
}
