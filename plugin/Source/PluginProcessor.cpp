#include "PluginProcessor.h"
#include "PluginEditor.h"

ZeitlogikAudioProcessor::ZeitlogikAudioProcessor()
    : AudioProcessor (BusesProperties()),   // a MIDI effect: no audio buses
      apvts (*this, nullptr, "Zeitlogik", ZlParams::createLayout()),
      reader (apvts)
{
    out.ensureSize (65536);
    apvts.addParameterListener (ZlParams::tap, this);
    apvts.addParameterListener (ZlParams::reset, this);
}

ZeitlogikAudioProcessor::~ZeitlogikAudioProcessor()
{
    apvts.removeParameterListener (ZlParams::tap, this);
    apvts.removeParameterListener (ZlParams::reset, this);
    cancelPendingUpdate();
}

bool ZeitlogikAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet().isDisabled() && layouts.getMainInputChannelSet().isDisabled();
}

// Logic may call these when it stops, resets, rebuilds or removes the plugin. A MIDI effect cannot send MIDI from
// here, so the next block starts by switching off every note the plugin has sent.
void ZeitlogikAudioProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate);
    out.ensureSize (65536);
    pendingStop = true;
}
void ZeitlogikAudioProcessor::releaseResources() { pendingStop = true; }
void ZeitlogikAudioProcessor::reset()            { pendingStop = true; }

void ZeitlogikAudioProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& m)  { process (&b, m, b.getNumSamples(), false); }
void ZeitlogikAudioProcessor::processBlock (juce::AudioBuffer<double>& b, juce::MidiBuffer& m) { b.clear(); process (nullptr, m, b.getNumSamples(), false); }
void ZeitlogikAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& b, juce::MidiBuffer& m)  { process (&b, m, b.getNumSamples(), true); }
void ZeitlogikAudioProcessor::processBlockBypassed (juce::AudioBuffer<double>& b, juce::MidiBuffer& m) { b.clear(); process (nullptr, m, b.getNumSamples(), true); }

namespace
{
    struct BufferSink final : zl::Sink
    {
        juce::MidiBuffer& buffer;
        int last;
        BufferSink (juce::MidiBuffer& b, int lastSample) : buffer (b), last (lastSample) {}
        void note (int offset, bool on, int channel, int number, int velocity) override
        {
            const auto m = on ? juce::MidiMessage::noteOn (channel, number, (juce::uint8) velocity)
                              : juce::MidiMessage::noteOff (channel, number);
            buffer.addEvent (m, juce::jlimit (0, last, offset));
        }
    };
}

zl::HostBlock ZeitlogikAudioProcessor::hostBlock()
{
    zl::HostBlock h;
    h.bpm = 0.0;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            h.playing = pos->getIsPlaying();
            if (auto p = pos->getPpqPosition())    { h.havePpq = true; h.ppq = *p; }
            if (auto b = pos->getBpm())            h.bpm = *b;
            if (auto t = pos->getTimeSignature())  { h.sigNum = t->numerator; h.sigDen = t->denominator; }
            if (auto s = pos->getTimeInSeconds())  { h.haveTime = true; h.timeSeconds = *s; }
            if (auto l = pos->getLoopPoints())
            {
                h.looping = pos->getIsLooping();
                h.loopStart = l->ppqStart;
                h.loopEnd = l->ppqEnd;
            }
        }
    return h;
}

// The whole MIDI path. Everything that comes in passes on unchanged at its own sample, except the notes Pass On holds
// back; keys and All Notes Off also go to the engine, and its notes are added in between.
void ZeitlogikAudioProcessor::process (juce::AudioBuffer<float>* audio, juce::MidiBuffer& midi, int numSamples, bool bypassed)
{
    if (audio != nullptr) audio->clear();
    out.clear();
    const int last = juce::jmax (0, numSamples - 1);
    BufferSink sink (out, last);

    if (pendingStop.exchange (false))
    {
        engine.stop (0, sink);
        passed.clear();
    }

    if (bypassed)
    {
        engine.stop (0, sink);
        passed.clear();                      // everything passes, so every later note-off must too
        out.addEvents (midi, 0, -1, 0);
        midi.swapWith (out);
        return;
    }

    // The counts first: a tapped tempo is written before its count goes up, so a new count always comes with it.
    const std::uint32_t taps_ = tapCount.load();
    zl::Settings s = reader.read();
    if (tapApplying.load()) s.tempo = tempoSeen;
    tempoSeen = s.tempo;
    s.tapCount = taps_;
    s.resetCount = resetCount.load();
    const zl::Wiring wiring = zl::resolve (s.input);

    int numEvents = 0;
    bool tooMany = false;
    auto list = [&] (const zl::InputEvent& e)
    {
        if (numEvents < (int) events.size()) events[(size_t) numEvents++] = e;
        else tooMany = true;
    };
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        const int at = juce::jlimit (0, last, meta.samplePosition);
        bool pass = true;
        if (m.isNoteOn())
        {
            pass = passed.noteOn (m.getChannel(), m.getNoteNumber(), zl::passesOn (s, wiring, m.getChannel(), m.getNoteNumber()));
            list ({ at, 0, m.getChannel(), m.getNoteNumber(), true });
        }
        else if (m.isNoteOff())
        {
            pass = passed.noteOff (m.getChannel(), m.getNoteNumber());
            list ({ at, 0, m.getChannel(), m.getNoteNumber(), false });
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            passed.allOff (m.getChannel());
            list ({ at, m.getChannel() });
        }
        if (pass) out.addEvent (meta.data, meta.numBytes, at);
    }

    engine.process (s, hostBlock(), numSamples, sink, events.data(), numEvents);
    if (tooMany) engine.forgetKeys();        // some were not listed: better every key up than one stuck down
    midi.swapWith (out);
}

// ------------------------------------------------------------------------------------------------ Tap and Reset

// Tap and Reset are on/off controls so that Logic can automate or map them: each change from off to on is one press.
void ZeitlogikAudioProcessor::parameterChanged (const juce::String& id, float v)
{
    const bool on = v > 0.5f;
    auto& was = id == ZlParams::tap ? lastTap : lastReset;
    if (was.exchange (on) == on || ! on || restoring.load()) return;
    if (id == ZlParams::reset) { ++resetCount; return; }

    const double now = tapClock ? tapClock() : juce::Time::getMillisecondCounterHiRes();
    double bpm = 0.0;
    {
        const juce::SpinLock::ScopedTryLockType lock (tapLock);
        if (lock.isLocked()) bpm = taps.tap (now);
    }
    if (bpm <= 0.0) return;
    pendingTapTempo = juce::jlimit (zl::kMinTempo, zl::kMaxTempo, bpm);
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (mm != nullptr && mm->isThisTheMessageThread()) handleAsyncUpdate();
    else triggerAsyncUpdate();
}

void ZeitlogikAudioProcessor::handleAsyncUpdate()
{
    const double bpm = pendingTapTempo.exchange (0.0);
    if (bpm <= 0.0) return;
    tapApplying = true;
    setValue (ZlParams::tempo, (float) bpm);
    ++tapCount;
    tapApplying = false;
}

// ------------------------------------------------------------------------------------------------ locks and pattern

float ZeitlogikAudioProcessor::value (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }

void ZeitlogikAudioProcessor::setValue (const juce::String& id, float v)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (v));
        p->endChangeGesture();
    }
}

void ZeitlogikAudioProcessor::toggleLock (int c)
{
    using namespace ZlParams;
    if (c < 0 || c >= zl::kNumClocks || juce::roundToInt (value (mode)) != zl::kLockProgram) return;
    if (value (clockId (c, kLock)) > 0.5f)
    {
        setValue (clockId (c, kLock), 0.0f);
        return;
    }
    setValue (clockId (c, kLockSpread), value (spread));
    setValue (clockId (c, kLockProb), value (probability));
    setValue (clockId (c, kLockPattern), value (pattern));
    setValue (clockId (c, kLock), 1.0f);
}

void ZeitlogikAudioProcessor::unlockAll()
{
    for (int c = 0; c < zl::kNumClocks; ++c)
        if (value (ZlParams::clockId (c, ZlParams::kLock)) > 0.5f)
            setValue (ZlParams::clockId (c, ZlParams::kLock), 0.0f);
}

void ZeitlogikAudioProcessor::stepPattern (int by)
{
    const int p = juce::roundToInt (value (ZlParams::pattern));
    setValue (ZlParams::pattern, (float) (((p - 1 + by) % 999 + 999) % 999 + 1));
}

// ------------------------------------------------------------------------------------------------ factory presets

void ZeitlogikAudioProcessor::loadPreset (int preset)
{
    using namespace ZlParams;
    if (preset < 0 || preset >= zl::kNumPresets) return;
    const zl::Settings s = zl::applyPreset (preset, reader.read());
    auto put = [this] (const juce::String& id, int v)
    {
        if (juce::roundToInt (value (id)) != v) setValue (id, (float) v);
    };
    for (int o = 0; o < zl::kNumOutputs; ++o)           // outputs off first, so nothing half-set plays
        if (! s.out[o].on) put (outputId (o, kOn), 0);
    put (resetEvery, s.resetEvery);
    put (spread, s.spread);
    put (probability, s.probability);
    put (pulseWidth, s.pulseWidth);
    put (mode, s.mode);
    put (pattern, s.pattern);
    put (passOn, s.passOn);
    for (int c = 0; c < zl::kNumClocks; ++c)
    {
        put (clockId (c, kLockSpread), s.lock[c].spread);
        put (clockId (c, kLockProb), s.lock[c].probability);
        put (clockId (c, kLockPattern), s.lock[c].pattern);
        put (clockId (c, kLock), s.lock[c].on ? 1 : 0);
    }
    for (int i = 0; i < zl::kNumInputs; ++i) put (inputIds[i], indexFromSource (i, s.input[i]));
    for (int o = 0; o < zl::kNumOutputs; ++o)
    {
        put (outputId (o, kNote), s.out[o].note);
        put (outputId (o, kChannel), s.out[o].channel);
        put (outputId (o, kVelocity), s.out[o].velocity);
        put (outputId (o, kLength), s.out[o].length);
        put (outputId (o, kOn), s.out[o].on ? 1 : 0);
    }
}

// ------------------------------------------------------------------------------------------------ saved state

void ZeitlogikAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("zoom", zoom.load(), nullptr);
    if (auto xml = state.createXml())
    {
        xml->setAttribute ("pluginVersion", JucePlugin_VersionString);
        copyXmlToBinary (*xml, destData);
    }
}

void ZeitlogikAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            const auto tree = juce::ValueTree::fromXml (*xml);
            restoring = true;                      // a saved Tap or Reset is not a press
            apvts.replaceState (tree);
            lastTap = value (ZlParams::tap) > 0.5f;
            lastReset = value (ZlParams::reset) > 0.5f;
            restoring = false;
            if (tree.hasProperty ("zoom")) setZoom ((int) tree["zoom"]);
        }
}

juce::AudioProcessorEditor* ZeitlogikAudioProcessor::createEditor() { return new ZeitlogikAudioProcessorEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ZeitlogikAudioProcessor(); }
