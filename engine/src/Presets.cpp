#include <zl/Presets.h>

namespace zl
{
    const char* presetName (int p)
    {
        static const char* const names[kNumPresets] = { "Backbeat (start here)", "Pulse Syncing", "Pulse Mixing",
                                                        "Rhythmic Variations", "Keys against the clock" };
        return p >= 0 && p < kNumPresets ? names[p] : "";
    }

    namespace
    {
        void play (Settings& s, int output, int note, int velocity)
        {
            s.out[output].on = true;
            s.out[output].note = note;
            s.out[output].velocity = velocity;
        }
        constexpr int clockOut (int number) { return number - 1; }
        constexpr int gateOut (int gate)    { return kNumClocks + gate; }
        // drum notes as Logic names them
        constexpr int kKick = 36, kSideStick = 37, kSnare = 38, kClap = 39, kClosedHat = 42, kLowTom = 43,
                      kPedalHat = 44, kMidTom = 45, kOpenHat = 46;
    }

    Settings applyPreset (int preset, const Settings& current)
    {
        const Settings fresh;                         // the first load is the Backbeat preset
        Settings s = current;
        s.resetEvery = fresh.resetEvery;
        s.spread = fresh.spread;
        s.probability = fresh.probability;
        s.pulseWidth = fresh.pulseWidth;
        s.mode = fresh.mode;
        s.pattern = fresh.pattern;
        s.passOn = fresh.passOn;
        for (int c = 0; c < kNumClocks; ++c) s.lock[c] = fresh.lock[c];
        for (int i = 0; i < kNumInputs; ++i) s.input[i] = fresh.input[i];
        for (int o = 0; o < kNumOutputs; ++o) s.out[o] = fresh.out[o];
        if (preset <= kBackbeat || preset >= kNumPresets) return s;

        for (auto& o : s.out) o.on = false;
        if (preset == kPulseSyncing)
        {   // eãs manual, "Pulse Syncing": a steady clock into AND A, a faster random one into AND B. The random one is
            // clock 2 (sixteenths) locked to a coin toss; AND lets it through only while the steady clock is high.
            s.lock[1] = { true, 0, -45, 1 };
            s.input[kInAndA] = kSrcClock5;
            s.input[kInAndB] = kSrcClock2;
            play (s, clockOut (5), kKick, 110);
            play (s, gateOut (kAnd), kClosedHat, 90);
        }
        else if (preset == kPulseMixing)
        {   // "Pulse Mixing": two different pulses into the two OR inputs. Half notes against dotted half notes
            // (clock 7 locked), short pulses so each one is heard: the OR output plays both.
            s.pulseWidth = 20;
            s.lock[6] = { true, -2, 0, 1 };
            s.input[kInAndA] = kSrcEmpty;
            s.input[kInOrA] = kSrcClock5;
            s.input[kInOrB] = kSrcClock7;
            play (s, clockOut (5), kKick, 110);
            play (s, clockOut (7), kClap, 90);
            play (s, gateOut (kOr), kClosedHat, 90);
        }
        else if (preset == kRhythmicVariations)
        {   // "Rhythmic Variations": three clocks into AND A, OR B and XOR A, the normals doing the rest, every gate out.
            s.input[kInAndA] = kSrcClock5;
            s.input[kInOrB] = kSrcClock3;
            s.input[kInXorA] = kSrcClock6;
            play (s, clockOut (4), kKick, 110);
            play (s, gateOut (kAnd), kSideStick, 80);
            play (s, gateOut (kNand), kPedalHat, 70);
            play (s, gateOut (kOr), kClosedHat, 80);
            play (s, gateOut (kNor), kMidTom, 85);
            play (s, gateOut (kXor), kSnare, 100);
            play (s, gateOut (kXnor), kOpenHat, 75);
            play (s, gateOut (kNot), kLowTom, 80);
        }
        else
        {   // "Keys against the clock": any held key opens a run of sixteenth hats (AND) and turns the backbeat round
            // (XOR, then NOT through the normal).
            s.input[kInAndA] = kSrcAnyNote;
            s.input[kInAndB] = kSrcClock2;
            s.input[kInXorA] = kSrcClock5;
            s.input[kInXorB] = kSrcAnyNote;
            play (s, clockOut (4), kKick, 110);
            play (s, gateOut (kAnd), kClosedHat, 90);
            play (s, gateOut (kNot), kSnare, 100);
        }
        return s;
    }

    bool matchesPreset (int preset, const Settings& s)
    {
        const Settings w = applyPreset (preset, s);
        bool same = w.resetEvery == s.resetEvery && w.spread == s.spread && w.probability == s.probability
                 && w.pulseWidth == s.pulseWidth && w.mode == s.mode && w.pattern == s.pattern && w.passOn == s.passOn;
        for (int c = 0; c < kNumClocks && same; ++c)
        {
            const auto &a = w.lock[c], &b = s.lock[c];
            same = a.on == b.on && (! a.on || (a.spread == b.spread && a.probability == b.probability && a.pattern == b.pattern));
        }
        for (int i = 0; i < kNumInputs && same; ++i) same = w.input[i] == s.input[i];
        for (int o = 0; o < kNumOutputs && same; ++o)
        {
            const auto &a = w.out[o], &b = s.out[o];
            same = a.on == b.on && a.note == b.note && a.channel == b.channel && a.velocity == b.velocity && a.length == b.length;
        }
        return same;
    }
}
