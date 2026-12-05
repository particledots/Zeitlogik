// The zeitlogik panel, in the "gold sections" look of Anamnesis 0.3.1 and Continuo. Laid out at 1000 x 820 units and
// scaled as a whole to the window (the Zoom menu).
//
// Drawing is split so the panel stays light to draw:
//   - the fixed artwork (frames, titles, labels, knob arcs, gate symbols) is a child component drawn once into a stored
//     picture;
//   - the patching lines are a second stored picture, redrawn only when the patching changes;
//   - 30 times a second only what has changed is redrawn: tempo and play state, the lamps, the masks, the note names.
// With the window closed there is no panel and nothing is drawn.

#pragma once

#include "PluginProcessor.h"
#include "Controls.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace ZlUI
{
    // ------------------------------------------------------------------------------------------------ places

    inline constexpr float kClockY0 = 262.0f, kClockStep = 38.0f;
    inline float clockY (int c) { return kClockY0 + kClockStep * (float) c; }
    inline constexpr float kInputY[zl::kNumInputs] = { 254, 280, 328, 354, 402, 428, 487 };
    inline constexpr float kGateY[zl::kNumGates]   = { 254, 280, 328, 354, 402, 428, 487 };
    inline constexpr float kNodeX = 376.0f;           // a clock row's output node
    inline constexpr float kEntryX = 504.0f;          // where a line enters an input menu
    inline constexpr float kExitX = 858.0f;           // where a line leaves a gate output
    inline constexpr float kTeeX = 493.0f;            // AND A on to AND B

    // ------------------------------------------------------------------------------------------------ the lines

    // The patching lines for one wiring: one net for each source that feeds something.
    struct Net
    {
        int source = zl::kSrcEmpty;
        std::vector<std::vector<juce::Point<float>>> runs;     // each made of level and upright pieces
        std::vector<juce::Point<float>> dots;                  // nodes: where it starts, ends or branches
    };
    std::vector<Net> routes (const zl::Wiring&);

    // A net's path: where a level piece crosses an upright piece of another net, it hops over it.
    juce::Path netPath (const std::vector<Net>&, size_t which);

    // ------------------------------------------------------------------------------------------------ the live parts

    // Everything that changes on its own or with a control, as the panel last drew it.
    struct View
    {
        juce::String bpm, state, position;
        bool playing = false;                        // the lamp beside the state
        unsigned lamps = 0;                          // bit per output
        juce::String division[zl::kNumClocks], chance[zl::kNumClocks], note[zl::kNumGates];
        unsigned mask[zl::kNumClocks] {};
        bool maskOn[zl::kNumClocks] {}, chanceBright[zl::kNumClocks] {}, noteOn[zl::kNumGates] {};
        int step[zl::kNumClocks] {};                 // -1: none
        juce::String spread, probability, width;
    };
}

class ZeitlogikPanel final : public juce::Component, private juce::Timer
{
public:
    static constexpr int W = ZlStyle::panelW, H = ZlStyle::panelH;
    explicit ZeitlogikPanel (ZeitlogikAudioProcessor&);
    ~ZeitlogikPanel() override;
    void paintOverChildren (juce::Graphics&) override;

    std::function<void (int)> onZoomChosen;

    // One turn of the 30 Hz refresh (the timer calls it; the check program calls it too).
    void tick();

    // For the check program.
    juce::Component& getBackdrop() { return backdrop; }
    juce::Component& getWires() { return wires; }
    static juce::Array<juce::Rectangle<int>> liveAreas();
    const ZlUI::View& getView() const { return view; }
    const zl::Wiring& getWiring() const { return wiring; }
    juce::Component* find (const juce::String& componentId);
    int backdropDrawn() const { return backdrop.drawn; }     // how often each stored picture has been drawn
    int wiresDrawn() const { return wires.drawn; }
    static juce::String headerRightText();

private:
    struct Layer : public juce::Component
    {
        std::function<void (juce::Graphics&)> draw;
        int drawn = 0;
        void paint (juce::Graphics& g) override { ++drawn; if (draw) draw (g); }
    };

    ZeitlogikAudioProcessor& proc;
    juce::AudioProcessorValueTreeState& apvts;
    ZlLookAndFeel lnf;
    Layer backdrop, wires;

    std::vector<std::unique_ptr<juce::Component>> owned;
    ZlMenu* inputMenu[zl::kNumInputs] {};
    ZlLockPill* lockPill[zl::kNumClocks] {};
    std::vector<juce::Component*> outputParts[zl::kNumOutputs];     // dimmed when the output's MIDI is off
    std::vector<juce::Component*> internalParts;                    // dimmed unless the tempo is the plugin's own
    std::vector<juce::Component*> runParts;                         // dimmed when Logic is the clock
    juce::Component* tapButton = nullptr;
    ZlMenu* midiMenu[9] {};
    ZlMenu* presetMenu = nullptr;
    ZlStepper* stepper = nullptr;
    juce::Component* newButton = nullptr;
    juce::Component* unlockButton = nullptr;
    juce::ComboBox zoomMenu;

    ZlUI::View view;
    zl::Wiring wiring;
    std::uint32_t seenPulses[zl::kNumOutputs] {};
    int flash[zl::kNumOutputs] {};
    bool first = true;

    void timerCallback() override { tick(); }
    ZlUI::View look();
    void paintBackdrop (juce::Graphics&);
    void paintWires (juce::Graphics&);
    void setWiring (const zl::Wiring&);
    void dimStates();

    template <typename T> T& add (std::unique_ptr<T>, juce::Rectangle<int>, const juce::String& id);
    ZlMenu& menu (const juce::String& id, juce::Rectangle<int>);
    ZlSegments& segments (const juce::String& id, juce::StringArray, juce::Rectangle<int>, ZlSegments::Kind, ZlSegments::Look);
    ZlKnob& knob (const juce::String& id, int cx, int cy, float scale);
    ZlCaption& caption (const juce::String& id, const juce::String&, juce::Font, juce::Colour, juce::Justification,
                        float x, float baseline, int width);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ZeitlogikPanel)
};

class ZeitlogikAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit ZeitlogikAudioProcessorEditor (ZeitlogikAudioProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    ZeitlogikPanel& getPanel() { return panel; }
    void applyZoom (int z);
private:
    ZeitlogikAudioProcessor& proc;
    ZeitlogikPanel panel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ZeitlogikAudioProcessorEditor)
};
