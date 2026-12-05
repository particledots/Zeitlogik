// Tap tempo: from the times of the taps to a tempo. Plain C++, no plugin code.
// Taps 0.2 to 2.0 seconds apart count (300 to 30 BPM); the tempo is the average of the last four gaps at most.
// A longer pause starts a new count. A tap sooner than 0.2 s after the last one is taken for a bounce and ignored.

#pragma once

#include <algorithm>

namespace zl
{
    class TapTempo
    {
    public:
        static constexpr double kShortest = 200.0, kLongest = 2000.0;      // milliseconds between taps

        // A tap at a time in milliseconds. Returns the tempo in BPM once there are two taps, otherwise 0.
        double tap (double ms)
        {
            if (have)
            {
                const double gap = ms - last;
                if (gap >= 0.0 && gap < kShortest - 0.5) return 0.0;
                if (gap < 0.0 || gap > kLongest + 0.5) count = 0;
                else
                {
                    for (int i = 3; i > 0; --i) gaps[i] = gaps[i - 1];
                    gaps[0] = std::clamp (gap, kShortest, kLongest);
                    count = std::min (count + 1, 4);
                }
            }
            have = true;
            last = ms;
            if (count == 0) return 0.0;
            double sum = 0.0;
            for (int i = 0; i < count; ++i) sum += gaps[i];
            return 60000.0 * count / sum;
        }

        void clear() { have = false; count = 0; }

    private:
        bool have = false;
        double last = 0.0;
        double gaps[4] {};
        int count = 0;
    };
}
