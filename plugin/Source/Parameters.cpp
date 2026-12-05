#include "Parameters.h"

namespace ZlParams
{
const char* const inputIds[zl::kNumInputs] = { "inAndA", "inAndB", "inOrA", "inOrB", "inXorA", "inXorB", "inNot" };
const char* const noteInIds[4] = { "noteA", "noteB", "noteC", "noteD" };

namespace
{
    const char* const clockSuffix[kNumClockParts] = { "On", "Note", "Channel", "Velocity", "Length", "Lock",
                                                      "LockSpread", "LockProb", "LockPattern" };
    const char* const clockLabel[kNumClockParts] = { "On", "Note", "Channel", "Velocity", "Length", "Lock",
                                                     "Lock Spread", "Lock Probability", "Lock Pattern" };
    const char* const gatePrefix[zl::kNumGates] = { "and", "nand", "or", "nor", "xor", "xnor", "not" };
    const char* const inputNames[zl::kNumInputs] = { "AND In A", "AND In B", "OR In A", "OR In B", "XOR In A", "XOR In B", "NOT In" };
    const char* const noteLetters[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;

    void addChoice (Layout& l, const juce::String& id, const juce::String& name, const juce::StringArray& items, int def)
    {
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name, items, def));
    }
    void addBool (Layout& l, const juce::String& id, const juce::String& name, bool def)
    {
        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def));
    }
    void addInt (Layout& l, const juce::String& id, const juce::String& name, int lo, int hi, int def,
                 std::function<juce::String (int)> show = nullptr, std::function<int (const juce::String&)> parse = nullptr)
    {
        juce::AudioParameterIntAttributes a;
        if (show != nullptr)
            a = a.withStringFromValueFunction ([show] (int v, int) { return show (v); });
        if (parse != nullptr)
            a = a.withValueFromStringFunction ([parse] (const juce::String& s) { return parse (s); });
        l.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { id, 1 }, name, lo, hi, def, a));
    }
    void addNote (Layout& l, const juce::String& id, const juce::String& name, int def)
    {
        addInt (l, id, name, 0, 127, def, [] (int v) { return noteName (v); },
                [] (const juce::String& s) { const int n = noteFromName (s); return n >= 0 ? n : juce::jlimit (0, 127, s.getIntValue()); });
    }
    int parseSpread (const juce::String& s)
    {
        const auto t = s.trim().toLowerCase();
        if (t.startsWith ("cent")) return 0;
        if (t.startsWith ("left"))  return -std::abs (t.substring (4).getIntValue());
        if (t.startsWith ("right")) return std::abs (t.substring (5).getIntValue());
        return t.getIntValue();
    }
    int parseChance (const juce::String& s)
    {
        const auto t = s.trim().toLowerCase();
        if (t == "100 %" || t == "100%") return 0;
        if (t.startsWith ("coin")) return juce::jlimit (-99, -1, t.fromFirstOccurrenceOf ("toss", false, false).getIntValue() - 100);
        if (t.startsWith ("mask"))
        {
            const int steps = juce::jlimit (1, 7, t.substring (4).getIntValue());
            for (int p = 1; p <= 99; ++p) if (zl::chanceFor (p).steps == steps) return p;
        }
        if (t.startsWith ("nothing")) return t.contains ("left") ? -100 : 100;
        return t.getIntValue();
    }
    void addSpread (Layout& l, const juce::String& id, const juce::String& name)
    {
        addInt (l, id, name, zl::kSpreadMin, zl::kSpreadMax, 0, [] (int v) { return spreadText (v); }, parseSpread);
    }
    void addChanceKnob (Layout& l, const juce::String& id, const juce::String& name)
    {
        addInt (l, id, name, -100, 100, 0, [] (int v) { return chanceText (v); }, parseChance);
    }
    juce::StringArray lengthNames() { return { "Gate", "10 ms", "1/64", "1/32", "1/16", "1/8", "1/4" }; }

    void addOutput (Layout& l, const juce::String& prefix, const juce::String& label, const zl::OutputSettings& d)
    {
        addBool (l, prefix + "On", label + " On", d.on);
        addNote (l, prefix + "Note", label + " Note", d.note);
        addInt  (l, prefix + "Channel", label + " Channel", 1, 16, d.channel);
        addInt  (l, prefix + "Velocity", label + " Velocity", 1, 127, d.velocity);
        addChoice (l, prefix + "Length", label + " Length", lengthNames(), d.length);
    }
}

juce::String clockId (int c, int part) { return "c" + juce::String (c + 1) + clockSuffix[part]; }
juce::String gateId (int g, int part)  { return juce::String (gatePrefix[g]) + clockSuffix[part]; }
juce::String outputId (int o, int part) { return o < zl::kNumClocks ? clockId (o, part) : gateId (o - zl::kNumClocks, part); }

juce::StringArray inputChoices (int input)
{
    juce::StringArray a;
    for (int s = zl::inputHasNormal (input) ? zl::kSrcNormal : zl::kSrcEmpty; s < zl::kNumSources; ++s) a.add (zl::sourceName (s));
    return a;
}
int sourceFromIndex (int input, int index) { return index + (zl::inputHasNormal (input) ? zl::kSrcNormal : zl::kSrcEmpty); }
int indexFromSource (int input, int source) { return source - (zl::inputHasNormal (input) ? zl::kSrcNormal : zl::kSrcEmpty); }

juce::String noteName (int note)
{
    note = juce::jlimit (0, 127, note);
    return juce::String (noteLetters[note % 12]) + juce::String (note / 12 - 2);
}
int noteFromName (const juce::String& s)
{
    const auto t = s.trim().toUpperCase();
    for (int n = 127; n >= 0; --n) if (t == noteName (n)) return n;
    return -1;
}
juce::String spreadText (int v) { return v == 0 ? juce::String ("Centre") : (v < 0 ? "Left " : "Right ") + juce::String (std::abs (v)); }
juce::String chanceText (int v)
{
    const auto c = zl::chanceFor (v);
    switch (c.kind)
    {
        case zl::Chance::Always: return "100 %";
        case zl::Chance::Coin:   return "Coin toss " + juce::String (c.percent) + " %";
        case zl::Chance::Mask:   return "Mask " + juce::String (c.steps) + " of 8";
        case zl::Chance::Never:  break;
    }
    return v < 0 ? "Nothing (left)" : "Nothing (right)";
}

Layout createLayout()
{
    Layout l;
    const zl::Settings d;

    // Global (11)
    addChoice (l, tempoSource, "Tempo Source", { "Logic", "Internal", "Notes" }, 0);
    l.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { tempo, 1 }, "Tempo", juce::NormalisableRange<float> ((float) zl::kMinTempo, (float) zl::kMaxTempo, 0.1f), 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1) + " BPM"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.getFloatValue(); })));
    addChoice (l, run, "Run", { "With Logic", "Free" }, 0);
    addBool   (l, tap, "Tap", false);
    addBool   (l, reset, "Reset", false);
    addChoice (l, resetEvery, "Reset Every", { "Off", "1 bar", "2 bars", "4 bars", "8 bars" }, 0);
    addSpread (l, spread, "Spread");
    addChanceKnob (l, probability, "Probability");
    addInt    (l, pulseWidth, "Pulse Width", 1, 99, 50, [] (int v) { return juce::String (v) + " %"; },
               [] (const juce::String& s) { return s.getIntValue(); });
    addChoice (l, mode, "Mode", { "Lock Program", "Regular", "Live" }, zl::kRegular);
    addInt    (l, pattern, "Pattern", 1, 999, 1);

    // The seven clock outputs (9 each)
    for (int c = 0; c < zl::kNumClocks; ++c)
    {
        const juce::String label = "Clock " + juce::String (c + 1) + " ";
        addOutput (l, "c" + juce::String (c + 1), "Clock " + juce::String (c + 1), d.out[c]);
        addBool (l, clockId (c, kLock), label + clockLabel[kLock], false);
        addSpread (l, clockId (c, kLockSpread), label + clockLabel[kLockSpread]);
        addChanceKnob (l, clockId (c, kLockProb), label + clockLabel[kLockProb]);
        addInt (l, clockId (c, kLockPattern), label + clockLabel[kLockPattern], 1, 999, 1);
    }

    // The logic inputs (7)
    for (int i = 0; i < zl::kNumInputs; ++i)
        addChoice (l, inputIds[i], inputNames[i], inputChoices (i), indexFromSource (i, d.input[i]));

    // The seven gate outputs (5 each)
    for (int g = 0; g < zl::kNumGates; ++g)
        addOutput (l, gatePrefix[g], zl::gateName (g), d.out[zl::kNumClocks + g]);

    // MIDI in (9)
    juce::StringArray channels { "All" };
    for (int c = 1; c <= 16; ++c) channels.add (juce::String (c));
    addChoice (l, listenChannel, "Listen Channel", channels, 0);
    const int noteDefaults[4] = { 36, 38, 40, 41 };
    const char* noteNames[4] = { "Note A", "Note B", "Note C", "Note D" };
    for (int i = 0; i < 4; ++i) addNote (l, noteInIds[i], noteNames[i], noteDefaults[i]);
    addNote (l, clockNote, "Clock Note", 48);
    juce::StringArray resets { "Off" };
    for (int n = 0; n < 128; ++n) resets.add (noteName (n));
    addChoice (l, resetNote, "Reset Note", resets, 0);
    addChoice (l, follow, "Follow", { "Smart", "Run/Stop" }, 0);
    addChoice (l, passOn, "Pass On", { "All", "Unused", "None" }, 1);
    return l;
}

// ------------------------------------------------------------------------------------------------ reading

Reader::Reader (const juce::AudioProcessorValueTreeState& a)
{
    const char* ids[11] = { tempoSource, tempo, run, tap, reset, resetEvery, spread, probability, pulseWidth, mode, pattern };
    auto find = [&a] (const juce::String& id) { auto* p = a.getRawParameterValue (id); jassert (p != nullptr); return p; };
    for (int i = 0; i < 11; ++i) global[i] = find (ids[i]);
    for (int c = 0; c < zl::kNumClocks; ++c) for (int k = 0; k < kNumClockParts; ++k) clock[c][k] = find (clockId (c, k));
    for (int g = 0; g < zl::kNumGates; ++g) for (int k = 0; k < kNumGateParts; ++k) gate[g][k] = find (gateId (g, k));
    for (int i = 0; i < zl::kNumInputs; ++i) input[i] = find (inputIds[i]);
    const char* in[9] = { listenChannel, noteInIds[0], noteInIds[1], noteInIds[2], noteInIds[3], clockNote, resetNote, follow, passOn };
    for (int i = 0; i < 9; ++i) midiIn[i] = find (in[i]);
}

zl::Settings Reader::read() const
{
    auto v = [] (const std::atomic<float>* p) { return juce::roundToInt (p->load()); };
    zl::Settings s;
    s.tempoSource = v (global[0]);
    s.tempo       = std::round ((double) global[1]->load() * 10.0) / 10.0;
    s.run         = v (global[2]);
    s.resetEvery  = v (global[5]);
    s.spread      = v (global[6]);
    s.probability = v (global[7]);
    s.pulseWidth  = v (global[8]);
    s.mode        = v (global[9]);
    s.pattern     = v (global[10]);
    auto output = [&v] (zl::OutputSettings& o, std::atomic<float>* const* p)
    {
        o.on = v (p[kOn]) != 0;
        o.note = v (p[kNote]);
        o.channel = v (p[kChannel]);
        o.velocity = v (p[kVelocity]);
        o.length = v (p[kLength]);
    };
    for (int c = 0; c < zl::kNumClocks; ++c)
    {
        output (s.out[c], clock[c]);
        s.lock[c].on = v (clock[c][kLock]) != 0;
        s.lock[c].spread = v (clock[c][kLockSpread]);
        s.lock[c].probability = v (clock[c][kLockProb]);
        s.lock[c].pattern = v (clock[c][kLockPattern]);
    }
    for (int g = 0; g < zl::kNumGates; ++g) output (s.out[zl::kNumClocks + g], gate[g]);
    for (int i = 0; i < zl::kNumInputs; ++i) s.input[i] = sourceFromIndex (i, v (input[i]));
    s.listenChannel = v (midiIn[0]);                      // 0 = All
    for (int i = 0; i < 4; ++i) s.noteIn[i] = v (midiIn[1 + i]);
    s.clockNote = v (midiIn[5]);
    s.resetNote = v (midiIn[6]) - 1;                      // -1 = Off
    s.follow    = v (midiIn[7]);
    s.passOn    = v (midiIn[8]);
    return s;
}
}
