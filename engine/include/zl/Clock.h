// The clock section: one clock, seven related outputs. Plain C++, no plugin code.
//
// Everything here is a pure function of the song position and the settings: nothing counts pulses as they go by. That is
// what makes the same bars play the same way on every pass and bounce, from any start point and at any block size.
//
// Time is counted in ticks: 4800 to a quarter note. Every note value the Spread table uses, and every pulse width from
// 1 to 99 %, comes out as a whole number of ticks.

#pragma once

#include <cstdint>

namespace zl
{
    inline constexpr int kTicksPerBeat = 4800;       // a beat = a quarter note
    inline constexpr int kNumClocks    = 7;
    inline constexpr int kSpreadMin = -4, kSpreadMax = 4;

    // The note values, shortest to longest.
    enum Division
    {
        k64, k32T, k32, k16T, k16, k8T, k8, k4, k2, k2D, k1, k1D, k2W, k3W, k8W, kNumDivisions
    };

    int          divisionTicks (int division);
    const char*  divisionName (int division);        // "1/16 triplet", "1/2 dotted", "3/1"

    // The table of the glōc manual: which note value output 0..6 takes at Spread -4..+4.
    int spreadDivision (int spread, int output);

    // What a Probability setting (-100..+100) means.
    struct Chance
    {
        enum Kind { Always, Coin, Mask, Never };
        Kind kind;
        int percent;        // Coin: the chance of each pulse
        int steps;          // Mask: how many of the 8 steps are on (7..1)
    };
    Chance chanceFor (int probability);

    // The repeating 8-step mask: bit s = step s sounds. With one step fewer, one of the same steps drops out.
    unsigned maskBits (int pattern, int output, int steps);

    // Does pulse number k (counted from the last reset, or from bar 1) of this output sound?
    bool pulseSounds (int probability, int pattern, int output, std::int64_t k);

    // One clock output with everything decided (locks already applied).
    struct ClockVoice
    {
        int period = kTicksPerBeat;     // ticks
        int width  = kTicksPerBeat / 2; // ticks the gate is high
        int probability = 0;
        int pattern = 1;
        int division = k4;
        bool locked = false;
    };

    inline std::int64_t floorDiv (std::int64_t a, std::int64_t b)
    {
        const std::int64_t q = a / b;
        return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
    }
    inline std::int64_t ceilDiv (std::int64_t a, std::int64_t b) { return -floorDiv (-a, b); }

    // Is the output's gate high at this tick, with its pulses counted from anchor?
    bool clockHigh (const ClockVoice&, int output, std::int64_t tick, std::int64_t anchor);

    // The first tick >= from at which this output's gate could rise or fall (pulses counted from anchor).
    std::int64_t clockNextEdge (const ClockVoice&, std::int64_t from, std::int64_t anchor);
}
