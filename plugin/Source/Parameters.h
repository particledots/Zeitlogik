// Every control of zeitlogik, as Logic sees it: 125 of them.
//
// IMPORTANT: these ids, their order, ranges and menu lists were fixed in the first build (0.1.0) and must never
// change. Saved projects and automation refer to them. The controls for milestone 2 are already here (stored, and
// shown dimmed on the panel) so nothing has to be added in between.
// If something must be added one day, add it at the END with ParameterID version 2.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <zl/Engine.h>

namespace ZlParams
{
    inline constexpr const char* tempoSource = "tempoSource";     // Logic / Internal / Notes (milestone 2)
    inline constexpr const char* tempo       = "tempo";
    inline constexpr const char* run         = "run";             // With Logic / Free
    inline constexpr const char* tap         = "tap";
    inline constexpr const char* reset       = "reset";
    inline constexpr const char* resetEvery  = "resetEvery";
    inline constexpr const char* spread      = "spread";
    inline constexpr const char* probability = "probability";
    inline constexpr const char* pulseWidth  = "pulseWidth";
    inline constexpr const char* mode        = "mode";            // Lock Program / Regular / Live
    inline constexpr const char* pattern     = "pattern";

    // The controls of one clock output ("c1On", "c1Note", ...).
    enum ClockPart { kOn, kNote, kChannel, kVelocity, kLength, kLock, kLockSpread, kLockProb, kLockPattern, kNumClockParts };
    inline constexpr int kNumGateParts = 5;                       // a gate output has the first five
    juce::String clockId (int clock, int part);                   // clock 0..6
    juce::String gateId (int gate, int part);                     // gate 0..6 (AND .. NOT), part < kNumGateParts
    juce::String outputId (int output, int part);                 // output 0..13, part < kNumGateParts

    extern const char* const inputIds[zl::kNumInputs];            // inAndA .. inNot

    // MIDI in (milestone 2)
    inline constexpr const char* listenChannel = "listenChannel";
    extern const char* const noteInIds[4];                        // noteA .. noteD
    inline constexpr const char* clockNote     = "clockNote";
    inline constexpr const char* resetNote     = "resetNote";
    inline constexpr const char* follow        = "follow";
    inline constexpr const char* passOn        = "passOn";

    // A logic input's menu. Inputs with a normal list "Normal" first (index = zl::Source); the others start at "Empty".
    juce::StringArray inputChoices (int input);
    int sourceFromIndex (int input, int index);
    int indexFromSource (int input, int source);

    juce::String noteName (int note);                             // as Logic shows it: 60 = C3
    int noteFromName (const juce::String&);                       // -1 if it is not a note name
    juce::String spreadText (int v);                              // "Left 4" .. "Centre" .. "Right 4"
    juce::String chanceText (int v);                              // "100 %", "Coin toss 60 %", "Mask 5 of 8", "Nothing (right)"

    juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    // The current values, for the engine. Looks every control up once, then only reads numbers.
    class Reader
    {
    public:
        explicit Reader (const juce::AudioProcessorValueTreeState&);
        zl::Settings read() const;                                // the reset and tap counts are left at zero
    private:
        std::atomic<float>* global[11] {};
        std::atomic<float>* clock[zl::kNumClocks][kNumClockParts] {};
        std::atomic<float>* gate[zl::kNumGates][kNumGateParts] {};
        std::atomic<float>* input[zl::kNumInputs] {};
    };
}
