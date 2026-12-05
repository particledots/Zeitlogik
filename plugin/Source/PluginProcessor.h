// The zeitlogik plugin: an AU MIDI effect (type aumi) for Logic's MIDI FX slot. No audio.
// The wrapper tells the engine what Logic says and what the controls are set to; the engine hands notes back.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <zl/Engine.h>
#include <zl/Presets.h>
#include <zl/TapTempo.h>
#include "Parameters.h"

#include <array>
#include <atomic>
#include <functional>

class ZeitlogikAudioProcessor final : public juce::AudioProcessor,
                                      private juce::AudioProcessorValueTreeState::Listener,
                                      private juce::AsyncUpdater
{
public:
    static constexpr int kNumZooms = 5, kDefaultZoom = 1;
    static constexpr float kZooms[kNumZooms] = { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };

    ZeitlogikAudioProcessor();
    ~ZeitlogikAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "zeitlogik"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return true; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- for the window (message thread)
    juce::AudioProcessorValueTreeState& getValueTreeState() { return apvts; }
    const zl::Display& getDisplay() const { return engine.display(); }
    zl::Settings currentSettings() const { return reader.read(); }
    int getZoom() const { return zoom.load(); }
    void setZoom (int z) { zoom = juce::jlimit (0, kNumZooms - 1, z); }

    // A clock output's lock lamp, clicked (works in Lock Program mode only): lock what the output is doing now, or free it.
    void toggleLock (int clock);
    void unlockAll();
    void stepPattern (int by);                                    // the Pattern number, wrapping 999 -> 1
    void loadPreset (int preset);                                 // a factory preset (zl/Presets.h)

    // For the check program: the clock the Tap button is timed by (milliseconds), and applying a tapped tempo now.
    std::function<double()> tapClock;
    void applyPendingTap() { handleAsyncUpdate(); }
    int soundingCount() const { return engine.soundingCount(); }

private:
    juce::AudioProcessorValueTreeState apvts;
    ZlParams::Reader reader;
    zl::Engine engine;                       // used by the audio thread only (the window reads its display)
    juce::MidiBuffer out;
    std::array<zl::InputEvent, 2048> events {};
    zl::PassRecord passed;                   // audio thread: which note-offs may pass on

    std::atomic<bool> pendingStop { false };
    std::atomic<std::uint32_t> resetCount { 0 }, tapCount { 0 };
    std::atomic<bool> lastTap { false }, lastReset { false }, restoring { false }, tapApplying { false };
    std::atomic<double> pendingTapTempo { 0.0 };
    juce::SpinLock tapLock;
    zl::TapTempo taps;
    double tempoSeen = 120.0;                // audio thread
    std::atomic<int> zoom { kDefaultZoom };

    void process (juce::AudioBuffer<float>*, juce::MidiBuffer&, int numSamples, bool bypassed);
    zl::HostBlock hostBlock();
    void parameterChanged (const juce::String& id, float value) override;
    void handleAsyncUpdate() override;
    void setValue (const juce::String& id, float value);
    float value (const juce::String& id) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ZeitlogikAudioProcessor)
};
