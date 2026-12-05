// ZeitlogikCheck: runs zeitlogik's plugin layer without a host. It compiles the plugin's own source files.
// The build runs it on every push and fails if any check fails.
//
//   ZeitlogikCheck                    run every check
//   ZeitlogikCheck --snapshot <dir>   write pictures of the panel
//   ZeitlogikCheck --write-golden     write the control list and a saved state of THIS version (once, when it ships)

#include "PluginEditor.h"
#include "Controls.h"
#include "PluginProcessor.h"
#include "Parameters.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <thread>
#include <vector>

static int checks = 0, failures = 0;

#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        ++checks;                                                          \
        if (! (cond)) {                                                    \
            if (++failures <= 40) {                                        \
                std::printf ("FAIL line %d: %s   ", __LINE__, #cond);      \
                std::printf (__VA_ARGS__);                                 \
                std::printf ("\n");                                        \
            }                                                              \
        }                                                                  \
    } while (0)

using Proc = ZeitlogikAudioProcessor;
using Panel = ZeitlogikPanel;

static std::vector<juce::RangedAudioParameter*> allParams (Proc& proc)
{
    std::vector<juce::RangedAudioParameter*> v;
    for (auto* base : proc.getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (base)) v.push_back (p);
    return v;
}
static int steps (juce::RangedAudioParameter* p)
{
    const auto& r = p->getNormalisableRange();
    return juce::roundToInt ((r.end - r.start) / (r.interval > 0.0f ? r.interval : 1.0f)) + 1;
}
static void setIndex (juce::RangedAudioParameter* p, int i)
{
    const auto& r = p->getNormalisableRange();
    p->setValueNotifyingHost (p->convertTo0to1 (r.start + (float) i * (r.interval > 0.0f ? r.interval : 1.0f)));
}
static int getIndex (juce::RangedAudioParameter* p)
{
    const auto& r = p->getNormalisableRange();
    return juce::roundToInt ((p->convertFrom0to1 (p->getValue()) - r.start) / (r.interval > 0.0f ? r.interval : 1.0f));
}
static juce::RangedAudioParameter* param (Proc& p, const juce::String& id)
{
    auto* r = p.getValueTreeState().getParameter (id);
    jassert (r != nullptr);
    return r;
}
static void set (Proc& p, const juce::String& id, float real)
{
    auto* q = param (p, id);
    q->setValueNotifyingHost (q->convertTo0to1 (real));
}
static float get (Proc& p, const juce::String& id) { return p.getValueTreeState().getRawParameterValue (id)->load(); }

// ------------------------------------------------------------------------------------------------ a make-believe Logic

struct FakePlayHead final : juce::AudioPlayHead
{
    bool playing = true, looping = false;
    double ppq = 0.0, bpm = 120.0, loopStart = 0.0, loopEnd = 0.0, seconds = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i;
        i.setIsPlaying (playing);
        i.setPpqPosition (ppq);
        i.setBpm (bpm);
        i.setTimeSignature (TimeSignature { 4, 4 });
        i.setTimeInSeconds (seconds);
        i.setIsLooping (looping);
        i.setLoopPoints (LoopPoints { loopStart, loopEnd });
        return i;
    }
};

struct Out
{
    long long t; juce::MidiMessage m;
};

struct Host
{
    Proc proc;
    FakePlayHead head;
    double sr;
    long long now = 0;
    std::vector<Out> out;
    int sounding[17][128] {};
    long long errors = 0, ons = 0, offs = 0;
    bool keep = true;
    // what came in, as the instrument after the plugin sees it
    int through[17][128] {};
    bool holdsBack = false;                 // Pass On may hold notes back
    long long heldBack = 0;

    explicit Host (double rate = 48000.0) : sr (rate)
    {
        proc.setPlayHead (&head);
        proc.setRateAndBufferSizeDetails (sr, 512);
        proc.prepareToPlay (sr, 512);
    }
    ~Host() { proc.setPlayHead (nullptr); }

    void block (int n, const juce::MidiBuffer& in = {}, bool bypassed = false)
    {
        juce::AudioBuffer<float> audio (0, n);
        juce::MidiBuffer midi;
        midi.addEvents (in, 0, -1, 0);
        if (bypassed) proc.processBlockBypassed (audio, midi);
        else          proc.processBlock (audio, midi);
        struct Came { int at; juce::MidiMessage m; bool out = false; };
        std::vector<Came> came;
        for (const auto meta : in) came.push_back ({ meta.samplePosition, meta.getMessage() });
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (meta.samplePosition < 0 || meta.samplePosition >= std::max (1, n)) ++errors;
            // what came in is not ours to count
            bool passed = false;
            for (auto& c : came)
                if (! c.out && c.at == meta.samplePosition && c.m.getRawDataSize() == m.getRawDataSize()
                    && std::memcmp (c.m.getRawData(), m.getRawData(), (size_t) m.getRawDataSize()) == 0)
                { c.out = passed = true; break; }
            if (! passed)
            {
                if (m.isNoteOn())       { ++ons;  if (sounding[m.getChannel()][m.getNoteNumber()]++ != 0) ++errors; }
                else if (m.isNoteOff()) { ++offs; if (sounding[m.getChannel()][m.getNoteNumber()]-- != 1) ++errors; }
                else ++errors;                          // only notes are ever made
            }
            if (keep) out.push_back ({ now + meta.samplePosition, m });
        }
        for (const auto& c : came)                      // in the order they came in
        {
            const auto& m = c.m;
            if (c.out)
            {
                if (m.isNoteOn())  ++through[m.getChannel()][m.getNoteNumber()];
                if (m.isNoteOff()) through[m.getChannel()][m.getNoteNumber()] = 0;
            }
            else if (holdsBack && m.isNoteOnOrOff())     // held back by Pass On
            {
                ++heldBack;
                if (m.isNoteOff() && through[m.getChannel()][m.getNoteNumber()] > 0) ++errors;   // its note-on went through
            }
            else ++errors;                              // something that came in did not come out
        }
        if (head.playing)
        {
            const double adv = (double) n * head.bpm / 60.0 / sr;
            const bool inLoop = head.looping && head.ppq < head.loopEnd;
            head.ppq += adv;
            head.seconds += (double) n / sr;
            if (inLoop && head.ppq >= head.loopEnd - 1e-9) head.ppq = head.loopStart + std::max (0.0, head.ppq - head.loopEnd);
        }
        now += n;
    }
    void run (long long samples, int size = 512) { const long long end = now + samples; while (now < end) block ((int) std::min<long long> (size, end - now)); }
    void beats (double b, int size = 512) { run ((long long) std::llround (b * 60.0 / head.bpm * sr), size); }
    int held() const { int s = 0; for (auto& c : sounding) for (int v : c) s += v; return s; }
    int stuckThrough() const { int s = 0; for (auto& c : through) for (int v : c) s += v > 0 ? 1 : 0; return s; }
    void key (int note, bool down, int offset = 0, int n = 64, int channel = 1)
    {
        juce::MidiBuffer in;
        in.addEvent (down ? juce::MidiMessage::noteOn (channel, note, (juce::uint8) 100) : juce::MidiMessage::noteOff (channel, note, (juce::uint8) 64), offset);
        block (n, in);
    }
    std::vector<Out> notes (int number, bool on = true) const
    {
        std::vector<Out> r;
        for (auto& o : out) if (o.m.isNoteOnOrOff() && o.m.isNoteOn() == on && o.m.getNoteNumber() == number) r.push_back (o);
        return r;
    }
    void end() { head.playing = false; block (64); }
};

static juce::String flat (const std::vector<Out>& v)
{
    juce::String s;
    for (auto& o : v) s << o.t << (o.m.isNoteOn() ? " on " : " off ") << o.m.getChannel() << " " << o.m.getNoteNumber() << " " << (o.m.isNoteOn() ? (int) o.m.getVelocity() : 0) << "\n";
    return s;
}

// ------------------------------------------------------------------------------------------------ 1. control list

static juce::StringArray dumpLayout (Proc& proc)
{
    juce::StringArray lines;
    int i = 0;
    for (auto* p : allParams (proc))
    {
        const auto& r = p->getNormalisableRange();
        juce::String line;
        line << i++ << " " << p->paramID << " v" << p->getVersionHint() << " | " << p->getName (100)
             << " | range " << juce::String (r.start, 4) << ".." << juce::String (r.end, 4) << " step " << juce::String (r.interval, 4)
             << " | default " << juce::String (p->convertFrom0to1 (p->getDefaultValue()), 4);
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (p)) line << " | choices " << c->choices.joinIntoString (";");
        if (dynamic_cast<juce::AudioParameterBool*> (p) != nullptr) line << " | switch";
        lines.add (line);
    }
    return lines;
}

static const char* const kVersions[] = { "0.1.0", "0.2.0" };          // every version that has a golden list and state
static constexpr int kControlsIn010 = 125;

// The value every control gets in a golden project: away from its default.
static int goldenIndex (juce::RangedAudioParameter* p, int i)
{
    const int n = steps (p), def = juce::roundToInt ((p->convertFrom0to1 (p->getDefaultValue()) - p->getNormalisableRange().start)
                                                     / (p->getNormalisableRange().interval > 0.0f ? p->getNormalisableRange().interval : 1.0f));
    int v = (i * 7 + 3) % n;
    if (v == def) v = (v + 1) % n;
    return v;
}

static void testControlList (const juce::File& goldenDir, bool writeGolden)
{
    Proc proc;
    const auto now = dumpLayout (proc);
    if (writeGolden)
    {   // writes the golden files of THIS version only, and never overwrites a version that already has them
        const juce::String version (JucePlugin_VersionString);
        const juce::File golden = goldenDir.getChildFile ("layout-" + version + ".txt");
        const juce::File state  = goldenDir.getChildFile ("state-" + version + ".xml");
        if (golden.existsAsFile() || state.existsAsFile()) { std::printf ("golden files for %s already exist: not touched\n", version.toRawUTF8()); return; }
        goldenDir.createDirectory();
        golden.replaceWithText (now.joinIntoString ("\n") + "\n", false, false, "\n");
        auto params = allParams (proc);
        for (int i = 0; i < (int) params.size(); ++i) setIndex (params[(size_t) i], goldenIndex (params[(size_t) i], i));
        proc.setZoom (3);
        juce::MemoryBlock mb;
        proc.getStateInformation (mb);
        auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        state.replaceWithText (xml->toString(), false, false, "\n");
        std::printf ("wrote %s (%d controls) and %s\n", golden.getFullPathName().toRawUTF8(), now.size(), state.getFullPathName().toRawUTF8());
        return;
    }
    CHECK (now.size() == 125, "125 controls: %d", now.size());
    for (const char* version : kVersions)
    {
        juce::StringArray old;
        old.addLines (goldenDir.getChildFile (juce::String ("layout-") + version + ".txt").loadFileAsString());
        old.removeEmptyStrings();
        CHECK (old.size() == kControlsIn010, "reference list %s has %d controls", version, old.size());
        int same = 0;
        for (int i = 0; i < old.size() && i < now.size(); ++i)
        {
            if (old[i] == now[i]) ++same;
            else std::printf ("control %d differs from %s:\n   shipped: %s\n   now:     %s\n", i, version, old[i].toRawUTF8(), now[i].toRawUTF8());
        }
        CHECK (same == old.size(), "%d of %d controls identical to %s", same, old.size(), version);
        std::printf ("control list: %d controls, first %d identical to %s\n", now.size(), same, version);
    }
    for (int i = kControlsIn010; i < now.size(); ++i)
        CHECK (now[i].contains (" v2 "), "control added after 0.1.0 must be version 2: %s", now[i].toRawUTF8());
}

// ------------------------------------------------------------------------------------------------ 2. saved projects

static void testOldProjects (const juce::File& goldenDir)
{
    for (const char* version : kVersions)
    {
        const auto xml = juce::parseXML (goldenDir.getChildFile (juce::String ("state-") + version + ".xml"));
        CHECK (xml != nullptr, "golden state %s readable", version);
        if (xml == nullptr) continue;
        CHECK (xml->getStringAttribute ("pluginVersion") == version, "golden state is from %s", version);
        juce::MemoryBlock mb;
        juce::AudioProcessor::copyXmlToBinary (*xml, mb);
        Proc proc;
        proc.setStateInformation (mb.getData(), (int) mb.getSize());
        auto params = allParams (proc);
        int same = 0;
        for (int i = 0; i < kControlsIn010 && i < (int) params.size(); ++i)
            same += getIndex (params[(size_t) i]) == goldenIndex (params[(size_t) i], i) ? 1 : 0;
        CHECK (same == kControlsIn010, "project saved by %s: %d of %d controls restored", version, same, kControlsIn010);
        CHECK (proc.getZoom() == 3, "zoom restored: %d", proc.getZoom());
        juce::MemoryBlock again;
        proc.getStateInformation (again);
        Proc proc2;
        proc2.setStateInformation (again.getData(), (int) again.getSize());
        auto p2 = allParams (proc2);
        int same2 = 0;
        for (int i = 0; i < (int) params.size(); ++i) same2 += getIndex (p2[(size_t) i]) == getIndex (params[(size_t) i]) ? 1 : 0;
        CHECK (same2 == (int) params.size() && proc2.getZoom() == 3, "save and reopen: %d of %d", same2, (int) params.size());
        std::printf ("old projects: %s restored (%d controls)\n", version, same);
    }
    Proc proc;
    const char junk[] = "not a saved state";
    proc.setStateInformation (junk, (int) sizeof (junk));
    for (auto* p : allParams (proc)) CHECK (juce::approximatelyEqual (p->getValue(), p->getDefaultValue()), "junk state ignored (%s)", p->paramID.toRawUTF8());
}

// ------------------------------------------------------------------------------------------------ 3. what Logic sees

static void testFlags()
{
    Proc proc;
    CHECK (proc.isMidiEffect() && proc.acceptsMidi() && proc.producesMidi(), "MIDI effect, MIDI in and out");
    CHECK (proc.getBusCount (true) == 0 && proc.getBusCount (false) == 0, "no audio buses (%d in, %d out)", proc.getBusCount (true), proc.getBusCount (false));
    CHECK (proc.getLatencySamples() == 0 && proc.getTailLengthSeconds() <= 0.0, "no latency, no tail");
    CHECK (proc.getName() == "zeitlogik", "name");
    std::map<juce::String, int> ids;
    for (auto* p : allParams (proc))
    {
        ids[p->paramID]++;
        CHECK (p->paramID.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"), "plain id: %s", p->paramID.toRawUTF8());
        // every value Logic can show reads back as itself
        const int n = steps (p);
        for (int i = 0; i < n; i += n > 300 ? 7 : 1)
        {
            const auto& r = p->getNormalisableRange();
            const float v = p->convertTo0to1 (r.start + (float) i * (r.interval > 0.0f ? r.interval : 1.0f));
            const auto shown = p->getText (v, 64);
            const auto back = p->getText (p->getValueForText (shown), 64);
            CHECK (shown.isNotEmpty() && back == shown, "%s: \"%s\" reads back as \"%s\"", p->paramID.toRawUTF8(), shown.toRawUTF8(), back.toRawUTF8());
        }
    }
    CHECK (ids.size() == 125, "125 different ids: %d", (int) ids.size());
    CHECK (param (proc, "c4Note")->getCurrentValueAsText() == "C1" && param (proc, "c3Note")->getCurrentValueAsText() == "F#1"
           && param (proc, "notNote")->getCurrentValueAsText() == "D1" && ZlParams::noteName (60) == "C3", "note names as Logic shows them");
    CHECK (param (proc, "inAndA")->getCurrentValueAsText() == "Clock 5" && param (proc, "inAndB")->getCurrentValueAsText() == "Normal"
           && param (proc, "inOrB")->getCurrentValueAsText() == "Empty", "first-load patching");
    // the controls say what the engine is told
    const zl::Settings fresh = proc.currentSettings(), def;
    bool same = fresh.spread == def.spread && fresh.probability == def.probability && fresh.pulseWidth == def.pulseWidth && fresh.mode == def.mode
             && fresh.pattern == def.pattern && fresh.tempoSource == def.tempoSource && fresh.run == def.run && fresh.resetEvery == def.resetEvery;
    for (int i = 0; i < zl::kNumInputs; ++i) same = same && fresh.input[i] == def.input[i];
    for (int i = 0; i < zl::kNumOutputs; ++i)
        same = same && fresh.out[i].on == def.out[i].on && fresh.out[i].note == def.out[i].note && fresh.out[i].channel == def.out[i].channel
                    && fresh.out[i].velocity == def.out[i].velocity && fresh.out[i].length == def.out[i].length;
    CHECK (same, "the controls' defaults are the engine's first load");
}

// ------------------------------------------------------------------------------------------------ 4. the MIDI path

static void testFirstLoad()
{
    Host h;
    h.beats (16.0);
    h.end();
    const auto kick = h.notes (36), hat = h.notes (42), snare = h.notes (38);
    CHECK (kick.size() == 16 && hat.size() == 32 && snare.size() == 8, "first load, four bars: kick %d hat %d snare %d", (int) kick.size(), (int) hat.size(), (int) snare.size());
    CHECK (h.ons == 56 && h.offs == 56 && h.errors == 0 && h.held() == 0, "nothing else, all ended (%lld ons, %lld errors)", h.ons, h.errors);
    for (size_t i = 0; i < kick.size(); ++i)  CHECK (kick[i].t == (long long) i * 24000 && kick[i].m.getVelocity() == 110 && kick[i].m.getChannel() == 1, "kick %d at %lld", (int) i, kick[i].t);
    for (size_t i = 0; i < hat.size(); ++i)   CHECK (hat[i].t == (long long) i * 12000 && hat[i].m.getVelocity() == 80, "hat %d at %lld", (int) i, hat[i].t);
    for (size_t i = 0; i < snare.size(); ++i) CHECK (snare[i].t == (long long) (2 * i + 1) * 24000 && snare[i].m.getVelocity() == 100, "snare %d on beats 2 and 4: %lld", (int) i, snare[i].t);
    std::printf ("first load: kick %d, hat %d, snare %d in four bars, each on its exact sample\n", (int) kick.size(), (int) hat.size(), (int) snare.size());

    juce::String reference;
    for (int size : { 512, 1, 64, 333, 4096, 8192 })
    {
        Host b;
        b.run (96000, size);
        if (reference.isEmpty()) reference = flat (b.out);
        else CHECK (flat (b.out) == reference, "block size %d gives the same notes", size);
    }
    for (double sr : { 44100.0, 88200.0, 96000.0 })
    {
        Host b (sr);
        b.beats (8.0, 480);
        const auto s = b.notes (38);
        CHECK (s.size() == 4 && s[3].t == (long long) std::llround (7.0 * sr / 2.0), "%.0f Hz: snare on the beat", sr);
    }
}

static void testPassThrough()
{
    Host h;
    for (int i = 0; i < 40; ++i)
    {
        juce::MidiBuffer in;
        in.addEvent (juce::MidiMessage::noteOn (5, 70, (juce::uint8) 33), 3);
        in.addEvent (juce::MidiMessage::controllerEvent (5, 1, i), 10);
        in.addEvent (juce::MidiMessage::pitchWheel (5, 9000), 100);
        in.addEvent (juce::MidiMessage::noteOff (5, 70), 200);
        const size_t before = h.out.size();
        h.block (512, in);
        int found = 0;
        for (size_t k = before; k < h.out.size(); ++k)
            if (h.out[k].m.getChannel() == 5)
            {
                const long long at = h.out[k].t - (h.now - 512);
                found += (h.out[k].m.isNoteOn() && at == 3) || (h.out[k].m.isController() && at == 10)
                      || (h.out[k].m.isPitchWheel() && at == 100) || (h.out[k].m.isNoteOff() && at == 200);
            }
        CHECK (found == 4, "everything that comes in passes on at its sample (%d of 4)", found);
    }
    h.end();
    CHECK (h.errors == 0 && h.held() == 0, "balanced beside the pass-through (%lld)", h.errors);
}

static void testStops()
{
    auto sounding = [] (Host& h) {
        set (h.proc, "notChannel", 2.0f);
        h.beats (1.1, 256);
        CHECK (h.held() > 0 && h.proc.soundingCount() > 0, "something sounds");
    };
    {
        Host h; sounding (h); h.head.playing = false; h.out.clear(); h.block (256);
        CHECK (h.held() == 0 && h.errors == 0 && ! h.out.empty() && h.out[0].t == h.now - 256, "stop");
    }
    {
        Host h; sounding (h); h.head.ppq = 64.1; h.block (256); CHECK (h.errors == 0, "relocate: old notes end first"); h.end(); CHECK (h.held() == 0 && h.errors == 0, "relocate");
    }
    {
        Host h; h.head.looping = true; h.head.loopStart = 4.0; h.head.loopEnd = 8.0; h.head.ppq = 4.0; h.beats (40.0, 700);
        CHECK (h.errors == 0, "cycle"); CHECK (h.notes (36).size() == 40, "forty kicks in ten laps: %d", (int) h.notes (36).size()); h.end(); CHECK (h.held() == 0, "cycle ends clean");
    }
    {
        Host h; sounding (h); for (double bpm : { 31.0, 299.0, 87.3 }) { h.head.bpm = bpm; h.beats (2.0, 300); } h.end(); CHECK (h.held() == 0 && h.errors == 0, "tempo changes");
    }
    {
        Host h; sounding (h);
        juce::MidiBuffer in; in.addEvent (juce::MidiMessage::controllerEvent (1, 7, 90), 5);
        h.out.clear(); const long long at = h.now; h.block (256, in, true);
        CHECK (h.held() == 0 && h.errors == 0 && h.proc.soundingCount() == 0, "bypass ends everything");
        CHECK (! h.out.empty() && h.out[0].t == at, "at the start of the first bypassed block");
        h.block (256, in, true); h.beats (4.0); h.end(); CHECK (h.held() == 0 && h.errors == 0 && h.ons > 4, "and plays again");
    }
    for (int how = 0; how < 3; ++how)
    {
        Host h; sounding (h);
        if (how == 0) h.proc.reset();
        if (how == 1) h.proc.releaseResources();
        if (how == 2) h.proc.prepareToPlay (48000.0, 512);
        h.head.playing = false; h.out.clear(); h.block (256);
        CHECK (h.held() == 0 && h.errors == 0, "%s: the next block ends everything", how == 0 ? "reset" : how == 1 ? "release" : "new audio set-up");
    }
    {
        Host h; sounding (h);
        juce::MidiBuffer in; in.addEvent (juce::MidiMessage::allNotesOff (2), 100);
        const int on2 = h.sounding[2][38], all = h.held(); h.out.clear(); const long long at = h.now; h.block (256, in);
        CHECK (on2 == 1 && h.sounding[2][38] == 0 && h.held() == all - 1, "All Notes Off on channel 2 ends channel 2");
        bool offAt = false; for (auto& o : h.out) offAt = offAt || (o.m.isNoteOff() && o.m.getNoteNumber() == 38 && o.t == at + 100);
        CHECK (offAt, "at its own sample");
        juce::MidiBuffer sound; sound.addEvent (juce::MidiMessage::allSoundOff (1), 0); h.block (64, sound);
        CHECK (h.held() == 0 && h.errors == 0, "All Sound Off on channel 1");
    }
    for (const char* id : { "notNote", "notChannel", "notOn" })
    {
        Host h; sounding (h);
        set (h.proc, id, juce::String (id) == "notNote" ? 50.0f : juce::String (id) == "notChannel" ? 7.0f : 0.0f);
        h.out.clear(); const long long at = h.now; h.block (64);
        CHECK (h.sounding[2][38] == 0 && ! h.out.empty() && h.out[0].m.isNoteOff() && h.out[0].t == at, "changing %s while sounding", id);
        h.end(); CHECK (h.held() == 0 && h.errors == 0, "balanced");
    }
    {   // no play head, or a stopped Logic: silent
        Proc p; p.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> a (0, 512); juce::MidiBuffer m; p.processBlock (a, m);
        CHECK (m.isEmpty(), "no play head: silent");
        Host h; h.head.playing = false; h.run (96000); CHECK (h.out.empty(), "stopped: silent");
    }
}

static void testClockControls()
{
    {   // Internal + With Logic, and Free
        Host h; set (h.proc, "tempoSource", 1.0f); set (h.proc, "tempo", 90.0f); h.head.playing = false; h.run (48000);
        CHECK (h.out.empty(), "Internal, With Logic: silent while stopped");
        h.head.playing = true; h.run (192000);
        auto k = h.notes (36);
        CHECK (k.size() == 6 && k[1].t - k[0].t == 32000, "Internal at 90: %d kicks, %lld apart", (int) k.size(), k.size() > 1 ? k[1].t - k[0].t : 0);
        set (h.proc, "run", 1.0f); h.head.playing = false; h.out.clear(); h.run (192000);
        CHECK (h.notes (36).size() >= 5, "Free: runs while Logic is stopped (%d kicks)", (int) h.notes (36).size());
        set (h.proc, "run", 0.0f); h.block (512); CHECK (h.held() == 0 && h.errors == 0, "With Logic again: silent");
        CHECK (juce::exactlyEqual (h.proc.getDisplay().bpm.load(), 90.0), "tempo shown");
    }
    {   // Tap, from the window (this thread) and from automation (another)
        Host h; set (h.proc, "tempoSource", 1.0f);
        double ms = 1000.0; h.proc.tapClock = [&ms] { return ms; };
        auto press = [&] { set (h.proc, "tap", 1.0f); set (h.proc, "tap", 0.0f); };
        press(); CHECK (std::fabs (get (h.proc, "tempo") - 120.0f) < 0.01f, "one tap changes nothing");
        ms += 600.0; press(); CHECK (std::fabs (get (h.proc, "tempo") - 100.0f) < 0.05f, "two taps 0.6 s apart: %.2f", get (h.proc, "tempo"));
        ms += 500.0;
        std::thread other ([&] { press(); });
        other.join();
        h.proc.applyPendingTap();
        CHECK (std::fabs (get (h.proc, "tempo") - 109.1f) < 0.06f, "third tap from another thread: %.2f", get (h.proc, "tempo"));
        h.run (96000);
        CHECK (h.errors == 0, "playing");
    }
    {   // Reset: a press restarts the clocks on the next beat
        Host h; for (int o = 0; o < zl::kNumOutputs; ++o) set (h.proc, ZlParams::outputId (o, ZlParams::kOn), o == 5 ? 1.0f : 0.0f);
        h.beats (1.5, 480); set (h.proc, "reset", 1.0f); h.beats (0.25, 480); set (h.proc, "reset", 0.0f); h.beats (8.0, 480);
        const auto k = h.notes (46);
        CHECK (k.size() >= 3 && k[0].t == 0 && k[1].t == 48000 && k[2].t == 144000, "Reset on the next beat: %d notes, second at %lld", (int) k.size(), k.size() > 1 ? k[1].t : -1);
    }
    {   // a saved Tap or Reset is not a press when the project opens
        Proc a; set (a, "tempoSource", 1.0f); set (a, "reset", 1.0f); set (a, "tap", 1.0f);
        juce::MemoryBlock mb; a.getStateInformation (mb);
        Host h; double ms = 0.0; h.proc.tapClock = [&ms] { return ms; };
        h.proc.setStateInformation (mb.getData(), (int) mb.getSize());
        set (h.proc, "tap", 0.0f); ms = 400.0; set (h.proc, "tap", 1.0f);
        CHECK (std::fabs (get (h.proc, "tempo") - 120.0f) < 0.01f, "the restored Tap did not count as the first tap");
    }
    {   // locks and the pattern number
        Proc p;
        set (p, "spread", 3.0f); set (p, "probability", 40.0f); set (p, "pattern", 12.0f);
        p.toggleLock (2); CHECK (get (p, "c3Lock") < 0.5f, "lock lamps only work in Lock Program");
        set (p, "mode", 0.0f); p.toggleLock (2);
        CHECK (get (p, "c3Lock") > 0.5f && juce::roundToInt (get (p, "c3LockSpread")) == 3 && juce::roundToInt (get (p, "c3LockProb")) == 40
               && juce::roundToInt (get (p, "c3LockPattern")) == 12, "a lock captures what the output is doing");
        set (p, "spread", -2.0f); set (p, "mode", 1.0f);
        const auto s = p.currentSettings();
        CHECK (zl::clockVoice (s, 2).division == zl::spreadDivision (3, 2) && zl::clockVoice (s, 1).division == zl::spreadDivision (-2, 1), "locked output stays");
        set (p, "c3Lock", 0.0f); set (p, "c3Lock", 1.0f);
        CHECK (juce::roundToInt (get (p, "c3LockSpread")) == 3, "automating a lock never captures again");
        set (p, "mode", 0.0f); p.toggleLock (2); CHECK (get (p, "c3Lock") < 0.5f, "click again unlocks");
        p.toggleLock (0); p.toggleLock (6); p.unlockAll();
        CHECK (get (p, "c1Lock") < 0.5f && get (p, "c7Lock") < 0.5f, "unlock all");
        set (p, "pattern", 999.0f); p.stepPattern (1); CHECK (juce::roundToInt (get (p, "pattern")) == 1, "999 wraps to 1");
        p.stepPattern (-1); CHECK (juce::roundToInt (get (p, "pattern")) == 999, "1 wraps to 999");
    }
}

// ------------------------------------------------------------------------------------------------ incoming MIDI

static void useInput (Proc& p, int input, int source) { set (p, ZlParams::inputIds[input], (float) ZlParams::indexFromSource (input, source)); }
static void only (Proc& p, int output, int note)
{
    for (int o = 0; o < zl::kNumOutputs; ++o) set (p, ZlParams::outputId (o, ZlParams::kOn), o == output ? 1.0f : 0.0f);
    set (p, ZlParams::outputId (output, ZlParams::kNote), (float) note);
}
static long long firstAt (const Host& h, int note, bool on, long long from = 0)
{
    for (auto& o : h.notes (note, on)) if (o.t >= from) return o.t;
    return -1;
}

static void testIncoming()
{
    {   // the MIDI-in controls are what the engine hears
        Proc p;
        const auto d = p.currentSettings();
        CHECK (d.listenChannel == 0 && d.noteIn[0] == 36 && d.noteIn[3] == 41 && d.clockNote == 48 && d.resetNote == -1 && d.follow == 0 && d.passOn == zl::kPassUnused, "MIDI in defaults");
        CHECK (param (p, "resetNote")->getCurrentValueAsText() == "Off" && param (p, "clockNote")->getCurrentValueAsText() == "C2", "shown as the menus show them: %s %s",
               param (p, "resetNote")->getCurrentValueAsText().toRawUTF8(), param (p, "clockNote")->getCurrentValueAsText().toRawUTF8());
        setIndex (param (p, "listenChannel"), 5); setIndex (param (p, "noteB"), 70); setIndex (param (p, "clockNote"), 24);
        setIndex (param (p, "resetNote"), 25); setIndex (param (p, "follow"), 1); setIndex (param (p, "passOn"), 2);
        const auto s = p.currentSettings();
        CHECK (s.listenChannel == 5 && s.noteIn[1] == 70 && s.clockNote == 24 && s.resetNote == 24 && s.follow == 1 && s.passOn == zl::kPassNone,
               "read back: %d %d %d %d", s.listenChannel, s.noteIn[1], s.clockNote, s.resetNote);
    }
    {   // a held note as a gate source, at its own sample; held back by Pass On: Unused
        Host h; h.holdsBack = true; only (h.proc, zl::kNumClocks + zl::kAnd, 60); useInput (h.proc, zl::kInAndA, zl::kSrcNoteA);
        h.beats (1.0, 256);
        const long long on = h.now + 17; h.key (36, true, 17, 256); h.beats (1.0, 256);
        CHECK (h.held() == 1 && firstAt (h, 60, true) == on, "held note opens the gate at its sample: %lld for %lld", firstAt (h, 60, true), on);
        const long long off = h.now + 99; h.key (36, false, 99, 256);
        CHECK (h.held() == 0 && firstAt (h, 60, false) == off, "and releasing it closes it: %lld for %lld", firstAt (h, 60, false), off);
        CHECK (h.heldBack == 2 && h.stuckThrough() == 0 && h.errors == 0, "the used note is held back (%lld)", h.heldBack);
        h.key (37, true); h.key (37, false);
        CHECK (h.heldBack == 2 && h.errors == 0, "an unused note passes");
    }
    for (int passOn = 0; passOn < 3; ++passOn)
    {   // Pass On: All, Unused, None
        Host h; h.holdsBack = true; useInput (h.proc, zl::kInOrB, zl::kSrcNoteB); set (h.proc, "passOn", (float) passOn);
        h.key (38, true); h.key (38, false); h.key (90, true); h.key (90, false);
        const long long want = passOn == zl::kPassAll ? 0 : passOn == zl::kPassUnused ? 2 : 4;
        CHECK (h.heldBack == want && h.errors == 0 && h.stuckThrough() == 0, "Pass On %d holds back %lld (want %lld)", passOn, h.heldBack, want);
    }
    for (int what = 0; what < 5; ++what)
    {   // what passed in gets its note-off, whatever changes while it is held
        Host h; h.holdsBack = true;
        h.key (38, true);
        CHECK (h.stuckThrough() == 1, "passed on");
        if (what == 0) useInput (h.proc, zl::kInOrB, zl::kSrcNoteB);
        if (what == 1) set (h.proc, "passOn", 2.0f);
        if (what == 2) { set (h.proc, "tempoSource", 2.0f); set (h.proc, "clockNote", 38.0f); }
        if (what == 3) set (h.proc, "resetNote", 39.0f);
        if (what == 4) h.proc.reset();
        h.block (256); h.key (38, false);
        CHECK (h.stuckThrough() == 0 && h.errors == 0, "change %d while held: the note-off still passes", what);
    }
    {   // and one that was held back keeps its note-off back, unless the plugin is bypassed or reset
        Host h; h.holdsBack = true; set (h.proc, "passOn", 2.0f); h.key (38, true); set (h.proc, "passOn", 0.0f); h.key (38, false);
        CHECK (h.heldBack == 2 && h.errors == 0, "held back both ways");
    }
    auto holding = [] (Host& h) {
        h.holdsBack = true; set (h.proc, "notChannel", 2.0f); useInput (h.proc, zl::kInOrB, zl::kSrcNoteB);
        set (h.proc, "orOn", 1.0f); set (h.proc, "orChannel", 3.0f); set (h.proc, "orNote", 70.0f);
        useInput (h.proc, zl::kInOrA, zl::kSrcEmpty);
        h.beats (0.5, 256); h.key (38, true, 5, 256); h.beats (1.0, 256);
        CHECK (h.sounding[3][70] == 1, "the held note sounds through OR");
    };
    {   Host h; holding (h); h.head.playing = false; h.block (256); CHECK (h.held() == 0 && h.errors == 0, "stop with a note held");
        h.run (48000); CHECK (h.held() == 0, "stays ended"); h.key (38, false); CHECK (h.held() == 0 && h.errors == 0, "released while stopped");
        h.out.clear(); h.head.playing = true; h.beats (2.0); CHECK (h.notes (70).empty(), "and not remembered"); h.end(); CHECK (h.held() == 0 && h.errors == 0, "balanced"); }
    {   Host h; holding (h); juce::MidiBuffer none; h.block (256, none, true);
        CHECK (h.held() == 0 && h.errors == 0 && h.proc.soundingCount() == 0, "bypass with a note held");
        juce::MidiBuffer in; in.addEvent (juce::MidiMessage::noteOff (1, 38, (juce::uint8) 64), 3); h.block (256, in, true);
        h.out.clear(); h.beats (2.0); CHECK (h.notes (70).empty(), "released while bypassed: not remembered"); h.end(); CHECK (h.held() == 0 && h.errors == 0 && h.stuckThrough() == 0, "balanced"); }
    for (int how = 0; how < 3; ++how)
    {   Host h; holding (h);
        if (how == 0) h.proc.reset();
        if (how == 1) h.proc.releaseResources();
        if (how == 2) h.proc.prepareToPlay (48000.0, 512);
        h.head.playing = false; h.block (256); CHECK (h.held() == 0 && h.errors == 0, "reset / removal %d with a note held", how); }
    {   Host h; holding (h); juce::MidiBuffer in; in.addEvent (juce::MidiMessage::allNotesOff (3), 9); h.block (256, in);
        CHECK (h.sounding[3][70] == 0 && h.errors == 0, "All Notes Off on the note's channel"); h.key (38, false); h.end(); CHECK (h.held() == 0 && h.errors == 0, "balanced"); }
    for (const char* id : { "orNote", "orChannel", "orOn" })
    {   Host h; holding (h); set (h.proc, id, juce::String (id) == "orNote" ? 50.0f : juce::String (id) == "orChannel" ? 7.0f : 0.0f);
        h.block (64); CHECK (h.sounding[3][70] == 0, "changing %s with a note held", id); h.key (38, false); h.end(); CHECK (h.held() == 0 && h.errors == 0, "balanced"); }
    {   // Reset Note restarts the clocks on the next beat
        Host h; h.holdsBack = true; only (h.proc, 4, 60); set (h.proc, "resetNote", 21.0f);          // choice 21 = note 20
        h.run (3 * 24000 - 480, 480); h.key (20, true, 400, 480); h.key (20, false, 0, 480); h.run (4 * 24000, 480);
        const auto k = h.notes (60);
        CHECK (k.size() >= 3 && k[0].t == 0 && k[1].t == 48000 && k[2].t == 72000, "reset note: second %lld, third %lld", k.size() > 1 ? k[1].t : -1, k.size() > 2 ? k[2].t : -1);
        CHECK (h.heldBack == 2, "the reset note is held back");
    }
    {   // Tempo From: Notes
        Host h; h.holdsBack = true; set (h.proc, "tempoSource", 2.0f); only (h.proc, 3, 60);
        h.beats (2.0); CHECK (h.out.empty() && h.proc.getDisplay().waiting.load(), "silent and waiting for the first clock note");
        const long long start = h.now;
        for (int i = 0; i < 12; ++i) { h.key (48, true, 0, 480); h.run (4000 - 480, 480); h.key (48, false, 0, 480); h.run (28800 - 4000 - 480, 480); }   // 100 BPM
        const auto k = h.notes (60);
        CHECK (k.size() == 12, "one beat for each clock note: %d", (int) k.size());
        long long worst = 0; for (size_t i = 3; i < k.size(); ++i) worst = std::max (worst, std::llabs (k[i].t - (start + (long long) i * 28800)));
        CHECK (worst <= 2, "on the notes: %lld samples out", worst);
        CHECK (std::fabs (h.proc.getDisplay().bpm.load() - 100.0) < 0.1, "tempo shown: %.2f", h.proc.getDisplay().bpm.load());
        CHECK (h.heldBack == 24, "clock notes held back");
        h.head.playing = false; h.block (512); CHECK (h.held() == 0 && h.errors == 0, "Logic stops: everything ends");
    }
    {   // loading each preset while playing: the controls change as the preset says, tempo and MIDI set-up stay
        Host h; set (h.proc, "tempo", 99.0f); set (h.proc, "listenChannel", 7.0f); set (h.proc, "follow", 1.0f); set (h.proc, "noteA", 55.0f);
        for (int round = 0; round < 3; ++round)
            for (int i = zl::kNumPresets - 1; i >= 0; --i)
            {
                h.beats (1.7, 256);
                h.proc.loadPreset (i);
                const auto s = h.proc.currentSettings();
                CHECK (zl::matchesPreset (i, s), "preset %d: the controls say it", i);
                CHECK (s.tempoSource == 0 && std::fabs (s.tempo - 99.0) < 0.01 && s.run == 0 && s.listenChannel == 7 && s.follow == 1 && s.noteIn[0] == 55,
                       "preset %d leaves tempo and MIDI set-up alone", i);
                const auto before = h.ons; h.beats (8.0, 256);
                CHECK (h.ons > before + 4, "preset %d plays", i);
            }
        h.proc.loadPreset (-1); h.proc.loadPreset (99);
        h.end(); CHECK (h.held() == 0 && h.errors == 0, "presets while playing: balanced (%lld errors)", h.errors);
        // a preset survives saving and reopening
        h.proc.loadPreset (zl::kRhythmicVariations);
        juce::MemoryBlock mb; h.proc.getStateInformation (mb); Proc p; p.setStateInformation (mb.getData(), (int) mb.getSize());
        CHECK (zl::matchesPreset (zl::kRhythmicVariations, p.currentSettings()), "saved and reopened");
    }
}

// Every control moved at random while Logic plays, stops, jumps, cycles and changes tempo.
static void testFuzz()
{
    long long blocks = 0, notes = 0, errors = 0, left = 0;
    for (unsigned seed = 1; seed <= 12; ++seed)
    {
        std::mt19937 rng (seed * 977u);
        Host h (seed % 2 ? 48000.0 : 96000.0);
        h.keep = false;
        h.holdsBack = true;
        bool down[3][8] {};
        double ms = 0.0; h.proc.tapClock = [&ms] { return ms; };
        auto params = allParams (h.proc);
        for (int o = 0; o < zl::kNumOutputs; ++o) { set (h.proc, ZlParams::outputId (o, ZlParams::kOn), 1.0f); set (h.proc, ZlParams::outputId (o, ZlParams::kNote), (float) (36 + o % 6)); }
        for (int i = 0; i < 1500; ++i)
        {
            ms += (double) (rng() % 700);
            for (int k = (int) (rng() % 3); k > 0; --k)
            {
                auto* p = params[(size_t) (rng() % params.size())];
                setIndex (p, (int) (rng() % (unsigned) steps (p)));
            }
            if (i % 60 == 0)        // back to something that sounds
            {
                set (h.proc, "probability", 0.0f);
                set (h.proc, "tempoSource", 0.0f);
                set (h.proc, "inAndA", (float) ZlParams::indexFromSource (zl::kInAndA, zl::kSrcClock5));
                for (int o = 0; o < zl::kNumOutputs; ++o) set (h.proc, ZlParams::outputId (o, ZlParams::kOn), 1.0f);
                h.head.playing = true;
            }
            if (rng() % 15 == 0) h.head.playing = ! h.head.playing;
            if (rng() % 30 == 0) h.head.ppq = (double) (rng() % 640) / 10.0 - 4.0;
            if (rng() % 20 == 0) h.head.bpm = 40.0 + (double) (rng() % 2500) / 10.0;
            if (rng() % 50 == 0) { h.head.looping = ! h.head.looping; h.head.loopStart = (double) (rng() % 8); h.head.loopEnd = h.head.loopStart + 0.1 + (double) (rng() % 60) / 10.0; }
            if (rng() % 200 == 0) h.proc.reset();
            if (rng() % 150 == 0) h.proc.loadPreset ((int) (rng() % zl::kNumPresets));
            if (rng() % 25 == 0) useInput (h.proc, (int) (rng() % zl::kNumInputs), zl::kSrcNoteA + (int) (rng() % 5));
            if (rng() % 90 == 0) { set (h.proc, "tempoSource", (float) (rng() % 3)); set (h.proc, "clockNote", (float) (36 + rng() % 8)); }
            if (rng() % 90 == 0) set (h.proc, "resetNote", rng() % 2 ? 0.0f : (float) (37 + rng() % 8));
            for (int o = 0; o < zl::kNumOutputs; ++o)       // 99 is the velocity of the incoming keys
                if (juce::roundToInt (get (h.proc, ZlParams::outputId (o, ZlParams::kVelocity))) == 99) set (h.proc, ZlParams::outputId (o, ZlParams::kVelocity), 98.0f);
            juce::MidiBuffer in;
            const int n = 1 + (int) (rng() % 2048);
            for (int k = (int) (rng() % 3), at = 0; k > 0; --k)
            {   // keys going down and up
                const int ch = 1 + (int) (rng() % 2), key = (int) (rng() % 8);
                at = std::min (n - 1, at + (int) (rng() % (unsigned) n));
                in.addEvent (down[ch][key] ? juce::MidiMessage::noteOff (ch, 36 + key, (juce::uint8) 64) : juce::MidiMessage::noteOn (ch, 36 + key, (juce::uint8) 99), at);
                down[ch][key] = ! down[ch][key];
            }
            if (rng() % 40 == 0) in.addEvent (juce::MidiMessage::allNotesOff (1 + (int) (rng() % 16)), (int) (rng() % (unsigned) n));
            h.block (n, in, rng() % 60 == 0);
            ++blocks;
        }
        set (h.proc, "run", 0.0f);
        {   // let every key go
            juce::MidiBuffer in;
            for (int ch = 1; ch <= 2; ++ch) for (int key = 0; key < 8; ++key) if (down[ch][key]) in.addEvent (juce::MidiMessage::noteOff (ch, 36 + key, (juce::uint8) 64), 0);
            h.block (512, in);
        }
        h.end();
        CHECK (h.stuckThrough() == 0, "seed %u: %d passed-on notes left without their note-off", seed, h.stuckThrough());
        CHECK (h.held() == 0 && h.proc.soundingCount() == 0, "seed %u: %d notes left", seed, h.held());
        CHECK (h.errors == 0, "seed %u: %lld errors", seed, h.errors);
        notes += h.ons; errors += h.errors; left += h.held();
    }
    CHECK (notes > 5000, "fuzz made notes: %lld", notes);
    std::printf ("stuck-note fuzz (plugin, with incoming notes and presets): %lld blocks, %lld notes, %lld errors, %lld left sounding\n", blocks, notes, errors, left);
}

// ------------------------------------------------------------------------------------------------ 5. the panel

// The patched example of the approved draft, and other states worth looking at.
static void patched (Proc& p)
{
    set (p, "tempoSource", 1.0f); set (p, "tempo", 96.0f); set (p, "run", 1.0f); set (p, "resetEvery", 3.0f);
    set (p, "spread", 2.0f); set (p, "probability", 38.0f); set (p, "pulseWidth", 35.0f); set (p, "pattern", 7.0f);
    set (p, "mode", 0.0f);
    for (int c : { 1, 3 })
    {
        set (p, ZlParams::clockId (c, ZlParams::kLockSpread), 2.0f);
        set (p, ZlParams::clockId (c, ZlParams::kLock), 1.0f);
    }
    set (p, "inOrB", (float) ZlParams::indexFromSource (zl::kInOrB, zl::kSrcClock3));
    set (p, "inXorA", (float) ZlParams::indexFromSource (zl::kInXorA, zl::kSrcClock7));
    for (const char* on : { "c2On", "andOn", "orOn", "xorOn" }) set (p, on, 1.0f);
}
static void everythingPatched (Proc& p)             // every input fed, several from gate outputs, one choice refused as a loop
{
    const int src[zl::kNumInputs] = { zl::kSrcClock1, zl::kSrcClock2, zl::kSrcNot, zl::kSrcAnd, zl::kSrcNand, zl::kSrcOr, zl::kSrcNor };
    for (int i = 0; i < zl::kNumInputs; ++i) set (p, ZlParams::inputIds[i], (float) ZlParams::indexFromSource (i, src[i]));
}
static void sevenClocks (Proc& p)
{
    for (int i = 0; i < zl::kNumInputs; ++i) set (p, ZlParams::inputIds[i], (float) ZlParams::indexFromSource (i, zl::kSrcClock7 - i));
}
static void extremes (Proc& p)
{
    set (p, "tempoSource", 1.0f); set (p, "tempo", 300.0f); set (p, "spread", -4.0f); set (p, "probability", -99.0f);
    set (p, "pulseWidth", 99.0f); set (p, "pattern", 999.0f); set (p, "resetEvery", 4.0f);
    for (int o = 0; o < zl::kNumOutputs; ++o)
    {
        set (p, ZlParams::outputId (o, ZlParams::kOn), 1.0f);
        set (p, ZlParams::outputId (o, ZlParams::kNote), 116.0f);        // G#7
        set (p, ZlParams::outputId (o, ZlParams::kChannel), 16.0f);
        set (p, ZlParams::outputId (o, ZlParams::kVelocity), 127.0f);
        set (p, ZlParams::outputId (o, ZlParams::kLength), 1.0f);
    }
}

// The note clock running at 100 BPM, notes patched into the gates.
static void noteSetUp (Host& h)
{
    set (h.proc, "tempoSource", 2.0f); set (h.proc, "resetNote", 51.0f);
    useInput (h.proc, zl::kInAndA, zl::kSrcNoteA); useInput (h.proc, zl::kInAndB, zl::kSrcClock2);
    useInput (h.proc, zl::kInOrA, zl::kSrcNoteB); useInput (h.proc, zl::kInOrB, zl::kSrcAnyNote);
    useInput (h.proc, zl::kInXorA, zl::kSrcNoteC); useInput (h.proc, zl::kInXorB, zl::kSrcNoteD);
    set (h.proc, "andOn", 1.0f); set (h.proc, "orOn", 1.0f);
    for (int i = 0; i < 6; ++i) { h.key (48, true, 0, 480); h.run (8000, 480); h.key (48, false, 0, 480); h.run (28800 - 8000 - 960, 480); }
    h.key (36, true, 0, 480); h.run (4800, 480);
}
static void widestMidi (Proc& p)
{
    set (p, "tempoSource", 2.0f); set (p, "listenChannel", 16.0f); set (p, "follow", 1.0f); set (p, "passOn", 1.0f);
    for (const char* id : { "noteA", "noteB", "noteC", "noteD", "clockNote" }) set (p, id, 116.0f);       // G#7
    set (p, "resetNote", 117.0f);
}

struct Window
{
    std::unique_ptr<juce::AudioProcessorEditor> ed;
    ZeitlogikAudioProcessorEditor* editor = nullptr;
    Proc& proc;
    explicit Window (Proc& p, int zoom = 1) : proc (p)
    {
        p.setZoom (zoom);
        ed.reset (p.createEditorAndMakeActive());
        editor = dynamic_cast<ZeitlogikAudioProcessorEditor*> (ed.get());
    }
    ~Window() { proc.editorBeingDeleted (ed.get()); }
    Panel& panel() { return editor->getPanel(); }
    juce::Image shot() { return ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f); }
};

// Draws the whole panel afresh and writes down every text.
static std::vector<ZlText::Record> texts (Window& w)
{
    std::vector<ZlText::Record> log;
    w.panel().getBackdrop().setBufferedToImage (false);
    w.panel().getWires().setBufferedToImage (false);
    ZlText::setLog (&log);
    w.shot();
    ZlText::setLog (nullptr);
    w.panel().getBackdrop().setBufferedToImage (true);
    w.panel().getWires().setBufferedToImage (true);
    return log;
}

static void testTexts()
{
    float tightest = 1.0e9f;
    int most = 0, bad = 0;
    struct State { const char* name; std::function<void (Host&)> setup; };
    const std::vector<State> states = {
        { "first load", [] (Host& h) { h.beats (1.1); } },
        { "patched", [] (Host& h) { patched (h.proc); h.beats (12.2); } },
        { "every input from gates", [] (Host& h) { everythingPatched (h.proc); h.beats (2.0); } },
        { "extremes", [] (Host& h) { extremes (h.proc); h.beats (3.0); } },
        { "far into a song", [] (Host& h) { h.head.ppq = 3999.0; h.beats (1.5); } },
        { "count-in", [] (Host& h) { h.head.ppq = -4.0; h.beats (1.0); } },
        { "free running", [] (Host& h) { set (h.proc, "tempoSource", 1.0f); set (h.proc, "run", 1.0f); set (h.proc, "probability", 99.0f); h.head.playing = false; h.run (48000); } },
        { "stopped, nothing", [] (Host& h) { set (h.proc, "probability", 100.0f); h.head.playing = false; h.block (512); } },
        { "waiting for clock notes", [] (Host& h) { set (h.proc, "tempoSource", 2.0f); h.beats (1.0); } },
        { "note clock and notes", [] (Host& h) { noteSetUp (h); } },
        { "widest MIDI in", [] (Host& h) { widestMidi (h.proc); h.beats (1.0); } },
        { "preset: variations", [] (Host& h) { h.proc.loadPreset (zl::kRhythmicVariations); h.beats (1.3); } },
        { "preset: keys", [] (Host& h) { h.proc.loadPreset (zl::kKeysAgainstClock); h.beats (1.3); } },
        { "coin toss", [] (Host& h) { set (h.proc, "probability", -1.0f); set (h.proc, "spread", 4.0f); h.beats (1.0); } } };
    for (const auto& st : states)
    {
        Host h;
        st.setup (h);
        Window w (h.proc);
        w.panel().tick();
        const auto log = texts (w);
        most = std::max (most, (int) log.size());
        CHECK (log.size() > 150, "%s: %d texts drawn", st.name, (int) log.size());
        for (size_t i = 0; i < log.size(); ++i)
        {
            const auto& a = log[i];
            const bool inside = a.box.getX() >= 0 && a.box.getRight() <= (float) Panel::W && a.box.getY() >= 0 && a.box.getBottom() <= (float) Panel::H;
            const bool fits = a.room <= 0.0f || a.box.getWidth() <= a.room + 0.5f;
            if (a.room > 0.0f) tightest = std::min (tightest, a.room - a.box.getWidth());
            if (! inside || ! fits)
            {
                if (++bad <= 12) std::printf ("  %s: \"%s\" %.1f wide, room %.1f%s\n", st.name, a.text.toRawUTF8(), a.box.getWidth(), a.room, inside ? "" : " OUTSIDE THE PANEL");
            }
            for (size_t j = i + 1; j < log.size(); ++j)
                if (a.box.reduced (0.3f).intersects (log[j].box.reduced (0.3f)))
                    if (++bad <= 12) std::printf ("  %s: \"%s\" touches \"%s\" at %.0f,%.0f\n", st.name, a.text.toRawUTF8(), log[j].text.toRawUTF8(), a.box.getX(), a.box.getY());
        }
    }
    // every entry of every menu inside its closed menu, and the loop marks
    {
        Proc p;
        Window w (p);
        for (auto* child : w.panel().getChildren())
            if (auto* box = dynamic_cast<juce::ComboBox*> (child))
            {
                for (int i = 0; i < box->getNumItems(); ++i)
                {
                    auto s = box->getItemText (i);
                    const int cut = s.indexOf ("  (");
                    if (cut > 0) s = s.substring (0, cut);
                    const float wide = ZlStyle::widthOf (s, ZlLookAndFeel::menuFont());
                    if (wide > ZlLookAndFeel::menuRoom (box->getWidth()))
                        if (++bad <= 20) std::printf ("  menu %s: \"%s\" %.1f > %.1f\n", box->getComponentID().toRawUTF8(), s.toRawUTF8(), wide, ZlLookAndFeel::menuRoom (box->getWidth()));
                }
                CHECK (box->getNumItems() > 0, "menu %s has entries", box->getComponentID().toRawUTF8());
            }
        for (int s = zl::kSrcAnd; s <= zl::kSrcNot; ++s)
            CHECK (ZlStyle::widthOf (juce::String ("LOOP: ") + zl::sourceName (s), ZlLookAndFeel::menuFont()) <= ZlLookAndFeel::menuRoom (106), "loop mark fits: %s", zl::sourceName (s));
        // note menus keep every note when grouped by octave
        auto* note = dynamic_cast<juce::ComboBox*> (w.panel().find ("c4Note"));
        CHECK (note != nullptr && note->getNumItems() == 128 && note->getText() == "C1", "note menu");
        if (note != nullptr)
        {
            note->setSelectedItemIndex (61, juce::sendNotificationSync);
            CHECK (juce::roundToInt (get (p, "c4Note")) == 61 && note->getText() == "C#3", "choosing from a note menu sets the note (%d)", juce::roundToInt (get (p, "c4Note")));
        }
        auto* in = dynamic_cast<juce::ComboBox*> (w.panel().find ("inOrB"));
        CHECK (in != nullptr && in->getText() == "Empty", "input menu");
        if (in != nullptr)
        {
            in->setSelectedItemIndex (ZlParams::indexFromSource (zl::kInOrB, zl::kSrcClock2), juce::sendNotificationSync);
            CHECK (p.currentSettings().input[zl::kInOrB] == zl::kSrcClock2, "choosing a source patches it");
        }
    }
    CHECK (bad == 0, "every text fits and none touches another (%d problems)", bad);
    std::printf ("panel texts: up to %d texts in %d states, %d problems, tightest fit %.1f units to spare\n", most, (int) states.size(), bad, tightest);
}

static void testLines()
{
    std::mt19937 rng (3);
    int tried = 0, bad = 0;
    for (int round = 0; round < 40000; ++round)
    {
        int choice[zl::kNumInputs];
        for (int i = 0; i < zl::kNumInputs; ++i)
        {
            const unsigned k = rng() % 10;
            choice[i] = k < 2 && zl::inputHasNormal (i) ? zl::kSrcNormal : k < 3 ? zl::kSrcEmpty : k < 7 ? zl::kSrcClock1 + (int) (rng() % 7) : zl::kSrcAnd + (int) (rng() % 7);
        }
        const zl::Wiring w = zl::resolve (choice);
        const auto nets = ZlUI::routes (w);
        ++tried;
        // each connected input has exactly one line into it, from the right source; unconnected inputs have none
        for (int i = 0; i < zl::kNumInputs; ++i)
        {
            const bool tee = i == zl::kInAndB && w.normal[i];
            const bool connected = tee || w.source[i] != zl::kSrcEmpty;
            int found = 0; bool right = true;
            for (const auto& n : nets)
                for (const auto& run : n.runs)
                    if (std::fabs (run.back().x - ZlUI::kEntryX) < 0.1f && std::fabs (run.back().y - ZlUI::kInputY[i]) < 0.1f)
                    {
                        ++found;
                        right = right && n.source == (tee ? w.source[zl::kInAndA] : w.source[i]);
                        if (! tee)
                        {
                            const bool clock = n.source >= zl::kSrcClock1 && n.source <= zl::kSrcClock7;
                            const auto from = run.front();
                            right = right && (clock ? std::fabs (from.x - ZlUI::kNodeX) < 0.1f && std::fabs (from.y - ZlUI::clockY (n.source - zl::kSrcClock1)) < 0.1f
                                                    : std::fabs (from.x - ZlUI::kExitX) < 0.1f && std::fabs (from.y - ZlUI::kGateY[n.source - zl::kSrcAnd]) < 0.1f);
                        }
                    }
            if (found != (connected ? 1 : 0) || ! right) ++bad;
        }
        // two different nets never run along each other, and no node of one sits on a line of another (that would look joined)
        for (size_t a = 0; a < nets.size(); ++a)
            for (size_t b = 0; b < nets.size(); ++b)
            {
                if (a == b) continue;
                for (const auto& ra : nets[a].runs)
                    for (size_t i = 1; i < ra.size(); ++i)
                    {
                        const auto p = ra[i - 1], q = ra[i];
                        for (const auto& rb : nets[b].runs)
                            for (size_t j = 1; j < rb.size(); ++j)
                            {
                                const auto r = rb[j - 1], s = rb[j];
                                const bool h1 = std::fabs (p.y - q.y) < 0.01f, h2 = std::fabs (r.y - s.y) < 0.01f;
                                if (h1 != h2) continue;
                                const float gap = h1 ? std::fabs (p.y - r.y) : std::fabs (p.x - r.x);
                                const float lo = h1 ? std::max (std::min (p.x, q.x), std::min (r.x, s.x)) : std::max (std::min (p.y, q.y), std::min (r.y, s.y));
                                const float hi = h1 ? std::min (std::max (p.x, q.x), std::max (r.x, s.x)) : std::min (std::max (p.y, q.y), std::max (r.y, s.y));
                                if (gap < 1.5f && hi - lo > 0.5f) ++bad;
                            }
                        for (const auto& d : nets[b].dots)
                            if (d.x >= std::min (p.x, q.x) - 1.0f && d.x <= std::max (p.x, q.x) + 1.0f && d.y >= std::min (p.y, q.y) - 1.0f && d.y <= std::max (p.y, q.y) + 1.0f)
                                ++bad;
                    }
            }
        if (bad > 0) { std::printf ("  wiring %d %d %d %d %d %d %d draws wrongly\n", choice[0], choice[1], choice[2], choice[3], choice[4], choice[5], choice[6]); break; }
    }
    CHECK (bad == 0, "flow lines match the patching");
    std::printf ("flow lines: %d wirings drawn, %d wrong\n", tried, bad);
}

static void testPanel()
{
    using namespace ZlStyle;
    {
        Host h;
        Window w (h.proc);
        CHECK (w.editor != nullptr, "panel opens");
        CHECK (w.ed->getWidth() == Panel::W && w.ed->getHeight() == Panel::H, "design size %dx%d", w.ed->getWidth(), w.ed->getHeight());
        CHECK (w.shot().isValid(), "panel draws");

        // no controls overlap, all inside the panel
        juce::Array<juce::Component*> controls;
        for (auto* c : w.panel().getChildren())
            if (c != &w.panel().getBackdrop() && c != &w.panel().getWires()) controls.add (c);
        int overlaps = 0;
        for (int i = 0; i < controls.size(); ++i)
        {
            CHECK (w.panel().getLocalBounds().contains (controls[i]->getBounds()), "%s inside the panel", controls[i]->getComponentID().toRawUTF8());
            for (int j = i + 1; j < controls.size(); ++j)
                if (controls[i]->getBounds().intersects (controls[j]->getBounds()))
                    if (++overlaps <= 10) std::printf ("  overlap: %s and %s\n", controls[i]->getComponentID().toRawUTF8(), controls[j]->getComponentID().toRawUTF8());
        }
        CHECK (overlaps == 0 && controls.size() > 90, "%d controls, %d overlaps", controls.size(), overlaps);
        std::printf ("controls on the panel: %d, overlapping: %d\n", controls.size(), overlaps);

        // dimming
        w.panel().tick();
        for (auto* c : controls) CHECK (c->getAlpha() > 0.999f, "%s is dimmed the cheap way", c->getComponentID().toRawUTF8());
        auto alpha = [&] (const char* id) { auto* c = w.panel().find (id); return c != nullptr ? ZlFade::get (*c) : -1.0f; };
        auto enabled = [&] (const char* id) { auto* c = w.panel().find (id); return c != nullptr && c->isEnabled(); };
        CHECK (alpha ("tempo") < 0.5f && ! enabled ("tap") && enabled ("reset"), "Logic tempo: Tempo and Tap dimmed");
        CHECK (alpha ("pattern") < 0.5f && alpha ("unlockAll") < 0.5f && ! enabled ("c1Lock"), "100 %%, nothing locked, Regular: Pattern, Unlock and locks dimmed");
        CHECK (alpha ("noteA") < 0.5f && alpha ("listenChannel") < 0.5f && alpha ("clockNote") < 0.5f && alpha ("follow") < 0.5f, "nothing uses MIDI yet: those menus faded");
        CHECK (enabled ("noteA") && enabled ("listenChannel") && enabled ("clockNote") && enabled ("follow") && enabled ("presets"), "but all can be used");
        CHECK (alpha ("resetNote") > 0.9f && alpha ("passOn") > 0.9f && alpha ("presets") > 0.9f, "Reset note, Pass On and Presets never fade");
        useInput (h.proc, zl::kInOrB, zl::kSrcNoteA); w.panel().tick();
        CHECK (alpha ("noteA") > 0.9f && alpha ("listenChannel") > 0.9f && alpha ("noteB") < 0.5f && alpha ("clockNote") < 0.5f, "Note A patched");
        set (h.proc, "tempoSource", 2.0f); w.panel().tick();
        CHECK (alpha ("clockNote") > 0.9f && alpha ("follow") > 0.9f && alpha ("run") > 0.9f && alpha ("tempo") < 0.5f && ! enabled ("tap"), "Tempo From: Notes");
        set (h.proc, "tempoSource", 0.0f); useInput (h.proc, zl::kInOrB, zl::kSrcEmpty); w.panel().tick();
        CHECK (alpha ("c1Note") < 0.9f && alpha ("c3Note") > 0.9f, "an output that is off is dimmed");
        set (h.proc, "tempoSource", 1.0f); set (h.proc, "probability", 30.0f); set (h.proc, "mode", 0.0f); set (h.proc, "c1On", 1.0f);
        w.panel().tick();
        CHECK (alpha ("tempo") > 0.9f && enabled ("tap") && alpha ("pattern") > 0.9f && enabled ("c1Lock") && alpha ("c1Note") > 0.9f, "and back");
        // clicks
        if (auto* pill = dynamic_cast<ZlLockPill*> (w.panel().find ("c1Lock")))
        {
            pill->onClick();
            CHECK (get (h.proc, "c1Lock") > 0.5f && pill->isLocked() && enabled ("unlockAll"), "lock lamp click");
            if (auto* u = dynamic_cast<ZlTextButton*> (w.panel().find ("unlockAll"))) u->onClick();
            CHECK (get (h.proc, "c1Lock") < 0.5f, "unlock all button");
        }
        else CHECK (false, "lock pill");

        // the stored pictures are used: drawn once, not at every turn; the lines again only when the patching changes
        w.shot();
        const int back = w.panel().backdropDrawn(), lines = w.panel().wiresDrawn();
        CHECK (w.panel().getBackdrop().getCachedComponentImage() != nullptr && w.panel().getWires().getCachedComponentImage() != nullptr, "stored pictures");
        for (int i = 0; i < 40; ++i) { h.beats (0.1); w.panel().tick(); w.shot(); }
        CHECK (w.panel().backdropDrawn() == back && w.panel().wiresDrawn() == lines, "forty live turns: artwork drawn %d more times, lines %d",
               w.panel().backdropDrawn() - back, w.panel().wiresDrawn() - lines);
        set (h.proc, "inOrB", (float) ZlParams::indexFromSource (zl::kInOrB, zl::kSrcClock2));
        w.panel().tick(); w.shot();
        CHECK (w.panel().wiresDrawn() == lines + 1 && w.panel().backdropDrawn() == back, "new patching: lines drawn once more (%d)", w.panel().wiresDrawn() - lines);
    }
    {   // what the window shows is what plays
        Host h;
        h.beats (1.05);
        Window w (h.proc);
        const auto& v = w.panel().getView();
        CHECK (v.bpm == "120.0" && v.state == "PLAYING" && v.position == juce::String::fromUTF8 ("BAR 1 \xc2\xb7 BEAT 2"), "tempo, state, position: %s %s %s", v.bpm.toRawUTF8(), v.state.toRawUTF8(), v.position.toRawUTF8());
        CHECK ((v.lamps >> 3 & 1u) != 0 && (v.lamps >> (zl::kNumClocks + zl::kNot) & 1u) != 0, "clock 4 and NOT lit on beat 2 (%x)", v.lamps);
        CHECK (v.division[0] == "1/16 triplet" && v.division[6] == "1/1 dotted" && v.note[zl::kNot] == "D1" && v.note[zl::kAnd] == "off", "rows");
        h.head.playing = false; h.block (512); w.panel().tick(); w.panel().tick(); w.panel().tick();
        CHECK (w.panel().getView().state == "STOPPED" && w.panel().getView().lamps == 0, "stopped: lamps out");
        set (h.proc, "probability", 38.0f); h.head.playing = true; h.head.ppq = 0.0; h.beats (2.6); w.panel().tick();
        const auto& m = w.panel().getView();
        CHECK (m.maskOn[3] && m.mask[3] == zl::maskBits (1, 3, 5) && m.step[3] == 2 && m.chance[3] == "5 of 8" && m.probability == "MASK 5 OF 8", "mask and its step: %d %s", m.step[3], m.probability.toRawUTF8());
    }
    {   // the preset box and the new menus
        Host h; h.beats (0.5);
        Window w (h.proc);
        w.panel().tick();
        auto* presets = dynamic_cast<juce::ComboBox*> (w.panel().find ("presets"));
        CHECK (presets != nullptr && presets->getNumItems() == zl::kNumPresets && presets->getText() == "Backbeat (start here)", "first load shows Backbeat");
        if (presets != nullptr)
        {
            for (int i = zl::kNumPresets - 1; i >= 0; --i)
            {
                presets->setSelectedItemIndex (i, juce::sendNotificationSync);
                CHECK (zl::matchesPreset (i, h.proc.currentSettings()) && presets->getText() == zl::presetName (i), "choosing preset %d: %s", i, presets->getText().toRawUTF8());
            }
            set (h.proc, "spread", 3.0f); w.panel().tick();
            CHECK (presets->getSelectedId() == 0 && presets->getProperties()["shown"].toString() == "Choose a preset", "changed: no preset named");
            set (h.proc, "spread", 0.0f); w.panel().tick();
            CHECK (presets->getText() == "Backbeat (start here)", "and back");
            set (h.proc, "tempo", 77.0f); set (h.proc, "listenChannel", 2.0f); w.panel().tick();
            CHECK (presets->getText() == "Backbeat (start here)", "tempo and MIDI set-up are not part of a preset");
        }
        auto* reset = dynamic_cast<juce::ComboBox*> (w.panel().find ("resetNote"));
        CHECK (reset != nullptr && reset->getNumItems() == 129 && reset->getText() == "Off", "reset note menu: %d", reset != nullptr ? reset->getNumItems() : 0);
        if (reset != nullptr)
        {
            reset->setSelectedItemIndex (61, juce::sendNotificationSync);
            CHECK (h.proc.currentSettings().resetNote == 60 && reset->getText() == "C3", "choosing from the reset menu: %d %s", h.proc.currentSettings().resetNote, reset->getText().toRawUTF8());
        }
        auto* src = dynamic_cast<juce::ComboBox*> (w.panel().find ("inXorB"));
        if (src != nullptr)
        {
            src->setSelectedItemIndex (ZlParams::indexFromSource (zl::kInXorB, zl::kSrcAnyNote), juce::sendNotificationSync);
            CHECK (h.proc.currentSettings().input[zl::kInXorB] == zl::kSrcAnyNote && src->isItemEnabled (src->getSelectedId()), "a note source can be chosen");
        }
        else CHECK (false, "input menu");
        set (h.proc, "listenChannel", 0.0f);
        set (h.proc, "tempoSource", 2.0f); h.beats (0.5); w.panel().tick();
        CHECK (w.panel().getView().state == "WAITING" && w.panel().getView().position == "FOR THE CLOCK NOTE", "waiting: %s %s",
               w.panel().getView().state.toRawUTF8(), w.panel().getView().position.toRawUTF8());
        h.key (48, true); w.panel().tick();
        CHECK (w.panel().getView().state == "PLAYING", "a clock note: %s", w.panel().getView().state.toRawUTF8());
    }
    // zoom: five sizes, remembered with the project
    for (int z = 0; z < Proc::kNumZooms; ++z)
    {
        Proc p;
        Window w (p, z);
        const float s = Proc::kZooms[z];
        CHECK (w.ed->getWidth() == juce::roundToInt ((float) Panel::W * s) && w.ed->getHeight() == juce::roundToInt ((float) Panel::H * s), "zoom %d: %dx%d", z, w.ed->getWidth(), w.ed->getHeight());
        const auto img = w.shot();
        int spill = 0, inside = 0;
        for (int y = (int) (10 * s); y < (int) (40 * s); ++y)
        {
            for (int x = (int) std::ceil (titleLeft * s); x < (int) (titleRight * s); ++x)
                if (img.getPixelAt (x, y).getBrightness() > 0.6f) ++inside;
            for (int x = (int) std::ceil ((ornamentLeftEnd + 1.5f) * s); x < (int) ((titleLeft - 0.5f) * s); ++x)
                if (img.getPixelAt (x, y).getBrightness() > 0.6f) ++spill;
            for (int x = (int) std::ceil ((titleRight + 0.5f) * s); x < (int) ((ornamentRightStart - 1.5f) * s); ++x)
                if (img.getPixelAt (x, y).getBrightness() > 0.6f) ++spill;
        }
        CHECK (inside > 60 && spill == 0, "zoom %.0f%%: title drawn inside its ornaments (%d lit pixels inside, %d outside)", s * 100.0f, inside, spill);
        w.editor->applyZoom (1);
        CHECK (w.ed->getWidth() == Panel::W && p.getZoom() == 1, "zoom menu");
    }
    {
        const float tw = titleWidth();
        CHECK (tw > 100.0f && tw <= titleRight - titleLeft, "title width %.1f fits %.0f", tw, titleRight - titleLeft);
        std::printf ("title \"ZEITLOGIK\": %.1f of %.0f panel units; drawn inside its ornaments at 75, 100, 125, 150 and 200 %%\n", tw, titleRight - titleLeft);
    }
    // drawing cost
    for (int z : { 1, 4 })
    {
        Host h;
        patched (h.proc);
        h.beats (3.0);
        Window w (h.proc, z);
        const float s = Proc::kZooms[z];
        juce::Image img (juce::Image::ARGB, w.ed->getWidth(), w.ed->getHeight(), true);
        juce::RectangleList<int> live;
        for (const auto& a : Panel::liveAreas())
            live.add (a.toFloat().transformedBy (juce::AffineTransform::scale (s)).getSmallestIntegerContainer());
        auto timeIt = [&] (bool liveOnly, int n)
        {
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < n; ++i)
            {
                juce::Graphics g (img);
                if (liveOnly) g.reduceClipRegion (live);
                w.ed->paintEntireComponent (g, true);
            }
            return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count() / n;
        };
        w.panel().getBackdrop().setBufferedToImage (false);
        w.panel().getWires().setBufferedToImage (false);
        timeIt (false, 3);
        const double whole = timeIt (false, 20);
        w.panel().getBackdrop().setBufferedToImage (true);
        w.panel().getWires().setBufferedToImage (true);
        timeIt (true, 3);
        const double tick = timeIt (true, 60);
        std::printf ("drawing at %.0f%%: live update %.2f ms, whole panel every time %.2f ms\n", s * 100.0f, tick, whole);
        CHECK (tick < 0.6 * whole, "zoom %.0f%%: the live update (%.2f ms) is much lighter than the whole panel (%.2f ms)", s * 100.0f, tick, whole);
        CHECK (tick < (z == 1 ? 6.0 : 15.0), "zoom %.0f%%: the live update takes %.2f ms", s * 100.0f, tick);
    }
}

static void writeSnapshots (const juce::File& dir)
{
    dir.createDirectory();
    auto shoot = [&] (const char* name, std::function<void (Host&)> setup, int zoom = 1)
    {
        Host h;
        setup (h);
        Window w (h.proc, zoom);
        const auto image = w.shot();
        juce::PNGImageFormat png;
        juce::FileOutputStream os (dir.getChildFile (name));
        os.setPosition (0); os.truncate();
        png.writeImageToStream (image, os);
        std::printf ("wrote %s\n", dir.getChildFile (name).getFullPathName().toRawUTF8());
    };
    shoot ("panel-1-first-load.png", [] (Host& h) { h.beats (1.05); });
    shoot ("panel-2-patched-example.png", [] (Host& h) { patched (h.proc); h.head.playing = false; h.run ((long long) (12.2 * 60.0 / 96.0 * 48000.0)); });
    shoot ("panel-3-every-input-patched.png", [] (Host& h) { everythingPatched (h.proc); h.beats (2.2); });
    shoot ("panel-4-seven-clocks.png", [] (Host& h) { sevenClocks (h.proc); set (h.proc, "spread", 4.0f); set (h.proc, "probability", -50.0f); h.beats (5.3); });
    shoot ("panel-5-extremes.png", [] (Host& h) { extremes (h.proc); h.beats (3.1); });
    shoot ("panel-6-size-75.png", [] (Host& h) { h.beats (1.05); }, 0);
    shoot ("panel-7-size-200.png", [] (Host& h) { patched (h.proc); h.beats (7.3); }, 4);
    shoot ("panel-8-stopped.png", [] (Host& h) { h.head.playing = false; h.block (512); });
    shoot ("panel-9-note-clock.png", [] (Host& h) { noteSetUp (h); });
    shoot ("panel-10-waiting-for-clock-note.png", [] (Host& h) { set (h.proc, "tempoSource", 2.0f); h.beats (1.0); });
    shoot ("panel-11-preset-keys.png", [] (Host& h) { h.proc.loadPreset (zl::kKeysAgainstClock); h.beats (1.3); h.key (60, true); h.beats (0.3); });
    shoot ("panel-12-preset-variations.png", [] (Host& h) { h.proc.loadPreset (zl::kRhythmicVariations); h.beats (1.05); });
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    bool writeGolden = false;
    juce::File goldenDir (ZEITLOGIK_GOLDEN_DIR);
    for (int i = 1; i < argc; ++i)
    {
        if (juce::String (argv[i]) == "--write-golden") writeGolden = true;
        if (juce::String (argv[i]) == "--snapshot" && i + 1 < argc)
        {
            writeSnapshots (juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]));
            return 0;
        }
    }
    testControlList (goldenDir, writeGolden);
    if (writeGolden) return 0;
    testOldProjects (goldenDir);
    testFlags();
    testFirstLoad();
    testPassThrough();
    testStops();
    testClockControls();
    testIncoming();
    testFuzz();
    testPanel();
    testTexts();
    testLines();
    std::printf ("plugin checks: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
