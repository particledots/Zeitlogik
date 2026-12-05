#include <zl/Clock.h>

#include <algorithm>

namespace zl
{
    namespace
    {
        constexpr int kTicks[kNumDivisions] = { 300, 400, 600, 800, 1200, 1600, 2400, 4800, 9600, 14400, 19200, 28800,
                                                38400, 57600, 153600 };
        const char* const kNames[kNumDivisions] = { "1/64", "1/32 triplet", "1/32", "1/16 triplet", "1/16", "1/8 triplet", "1/8",
                                                    "1/4", "1/2", "1/2 dotted", "1/1", "1/1 dotted", "2/1", "3/1", "8/1" };
        // Rows: Spread -4 .. +4. Columns: outputs 1 .. 7.
        constexpr int kSpread[9][kNumClocks] = {
            { k4,   k4,   k4,  k4, k4,  k4,  k4  },
            { k8,   k4,   k4,  k4, k4,  k4,  k2  },
            { k8T,  k8,   k4,  k4, k4,  k2,  k2D },
            { k16,  k8T,  k4,  k4, k4,  k2D, k1  },
            { k16T, k16,  k8,  k4, k2,  k1,  k1D },
            { k32,  k16,  k8,  k4, k2,  k1,  k2W },
            { k32T, k16,  k8T, k4, k2D, k1,  k3W },
            { k32T, k16T, k8T, k4, k2D, k1D, k3W },
            { k64,  k32,  k16, k4, k1,  k2W, k8W } };

        std::uint64_t mix (std::uint64_t x)
        {
            x += 0x9E3779B97F4A7C15ull;
            x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
            x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
            return x ^ (x >> 31);
        }
        std::uint64_t hash (std::uint64_t pattern, std::uint64_t output, std::uint64_t position, std::uint64_t salt)
        {
            return mix (mix (mix (mix (salt) ^ pattern) ^ output) ^ position);
        }
    }

    int         divisionTicks (int d) { return kTicks[std::clamp (d, 0, kNumDivisions - 1)]; }
    const char* divisionName (int d)  { return kNames[std::clamp (d, 0, kNumDivisions - 1)]; }

    int spreadDivision (int spread, int output)
    {
        return kSpread[std::clamp (spread, kSpreadMin, kSpreadMax) - kSpreadMin][std::clamp (output, 0, kNumClocks - 1)];
    }

    Chance chanceFor (int p)
    {
        if (p == 0)                return { Chance::Always, 100, 8 };
        if (p >= 100 || p <= -100) return { Chance::Never, 0, 0 };
        if (p < 0)                 return { Chance::Coin, 100 + p, 8 };
        return { Chance::Mask, 100, 7 - ((p - 1) * 7) / 99 };
    }

    unsigned maskBits (int pattern, int output, int steps)
    {
        steps = std::clamp (steps, 0, 8);
        int order[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
        for (int i = 7; i > 0; --i)
        {
            const int j = (int) (hash ((std::uint64_t) pattern, (std::uint64_t) output, (std::uint64_t) i, 0x4D41534Bull) % (std::uint64_t) (i + 1));
            std::swap (order[i], order[j]);
        }
        unsigned bits = 0;
        for (int i = 0; i < steps; ++i) bits |= 1u << order[i];
        return bits;
    }

    bool pulseSounds (int probability, int pattern, int output, std::int64_t k)
    {
        const Chance c = chanceFor (probability);
        switch (c.kind)
        {
            case Chance::Always: return true;
            case Chance::Never:  return false;
            case Chance::Coin:
                return (int) (hash ((std::uint64_t) pattern, (std::uint64_t) output, (std::uint64_t) k, 0x434F494Eull) % 10000ull) < c.percent * 100;
            case Chance::Mask:
                return (maskBits (pattern, output, c.steps) >> (unsigned) (k - floorDiv (k, 8) * 8) & 1u) != 0;
        }
        return false;
    }

    bool clockHigh (const ClockVoice& v, int output, std::int64_t tick, std::int64_t anchor)
    {
        const std::int64_t local = tick - anchor;
        const std::int64_t k = floorDiv (local, v.period);
        return local - k * v.period < v.width && pulseSounds (v.probability, v.pattern, output, k);
    }

    std::int64_t clockNextEdge (const ClockVoice& v, std::int64_t from, std::int64_t anchor)
    {
        const std::int64_t local = from - anchor;
        const std::int64_t phase = local - floorDiv (local, v.period) * v.period;
        if (phase == 0)        return from;
        if (phase <= v.width)  return from + (v.width - phase);
        return from + (v.period - phase);
    }
}
