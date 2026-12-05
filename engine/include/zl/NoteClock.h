// The clock that follows incoming notes (Tempo From: Notes). One Clock Note = one beat. Plain C++, no plugin code.
//
// Between notes the position runs on at the measured tempo. All times are absolute sample numbers, so block size makes
// no difference.
//   Smart:    the tempo is followed smoothly and the beat slides into line over about a beat. When the notes stop, the
//             clock carries on at the last tempo.
//   Run/Stop: every note sets the beat and the tempo at once. When the next note does not come, the clock finishes the
//             beat, waits a moment and stops; the next note carries on from the following beat.
// Until a tempo has been measured (two notes), both wait at the end of the first beat, as Run/Stop does.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace zl
{
    class NoteClock
    {
    public:
        static constexpr double kShortestGap = 0.1, kLongestGap = 3.0;      // seconds between notes (600 to 20 BPM)
        static constexpr double kSnap = 0.05;                               // beats: closer than this, the note is the beat
        static constexpr double kLateShare = 0.25, kLateSeconds = 0.05;     // how late a note may be before a stop
        static constexpr double kHalfTick = 0.5 / 4800.0;
        static constexpr double kHeldRate = 1.0e-18;                        // beats per sample while waiting: none

        // What a note asks of the engine.
        enum Result { kIgnored, kStarted, kResumed, kFollowed, kSkipped };

        bool running() const  { return isRunning; }
        bool measured() const { return isMeasured; }
        double beatsPerSample() const { return rate; }
        double positionAt (std::int64_t sample) const { return p0 + (double) (sample - s0) * rate; }
        double bpm (double sampleRate) const { return 60.0 * sampleRate / period; }
        std::int64_t beat() const { return lastBeat; }

        // Forget the beat; keepTempo: but not the tempo.
        void restart (bool keepTempo)
        {
            have = isRunning = held = gliding = false;
            stoppedGap = 0;
            if (! keepTempo) { isMeasured = false; numGaps = 0; }
        }

        // A Clock Note at an absolute sample. songBeat: the number to give the first beat. guessBpm: used until measured.
        Result note (std::int64_t at, double sampleRate, bool runStop, std::int64_t songBeat, double guessBpm)
        {
            if (! have)
            {
                have = isRunning = true;
                held = gliding = false;
                if (! isMeasured) period = 60.0 * sampleRate / std::clamp (guessBpm, 20.0, 600.0);
                lastBeat = songBeat;
                lastNote = at;
                anchor (at, (double) lastBeat, 1.0 / period);
                return kStarted;
            }
            const std::int64_t gap = at - lastNote;
            if ((double) gap < kShortestGap * sampleRate - 0.5) return kIgnored;      // a double or a chord
            if ((double) gap <= kLongestGap * sampleRate + 0.5)
            {
                if (isRunning || ! isMeasured) measure ((double) gap, runStop);
                else if (stoppedGap > 0 && std::fabs ((double) (gap - stoppedGap)) < 0.1 * (double) gap)
                    measure ((double) gap, runStop);            // stopped twice at the same spacing: it is just slower
                stoppedGap = isRunning ? 0 : gap;
            }
            lastNote = at;
            held = false;
            if (! isRunning)
            {
                isRunning = true;
                gliding = false;
                ++lastBeat;
                anchor (at, (double) lastBeat, 1.0 / period);
                return kResumed;
            }
            const double pos = positionAt (at);
            lastBeat = runStop ? lastBeat + 1 : std::max (lastBeat + 1, (std::int64_t) std::llround (pos));
            const double behind = (double) lastBeat - pos;
            if (runStop || (behind >= 0.0 && behind <= kSnap))
            {
                gliding = false;
                anchor (at, (double) lastBeat, 1.0 / period);
                return behind > kSnap ? kSkipped : kFollowed;
            }
            // slide into line: reach the following beat when the following note is due
            gliding = true;
            glideEnd = (double) lastBeat + 1.0;
            anchor (at, pos, std::clamp (glideEnd - pos, 0.5, 2.0) / period);
            return kFollowed;
        }

        // The next sample at which the clock changes by itself (never before `from`), or a very large number.
        std::int64_t nextChange (std::int64_t from, double sampleRate, bool runStop)
        {
            if (! isRunning) return kNever;
            const bool capped = runStop || ! isMeasured;
            if (held && ! capped)                                // Follow switched to Smart while waiting: carry on
            {
                held = false;
                anchor (from, positionAt (from), 1.0 / period);
            }
            std::int64_t t = kNever;
            if (gliding)           t = std::min (t, reach (glideEnd));
            if (capped && ! held)  t = std::min (t, reach (cap()));
            if (capped)            t = std::min (t, expiry (sampleRate));
            return std::max (from, t);
        }

        // Applies what is due at sample `at`. Returns true if the clock has just stopped.
        bool change (std::int64_t at, double sampleRate, bool runStop)
        {
            if (! isRunning) return false;
            const bool capped = runStop || ! isMeasured;
            if (capped && at >= expiry (sampleRate))
            {
                isRunning = held = gliding = false;
                return true;
            }
            if (gliding && at >= reach (glideEnd))
            {
                gliding = false;
                anchor (at, positionAt (at), 1.0 / period);
            }
            if (capped && ! held && at >= reach (cap()))
            {
                held = true;
                gliding = false;
                anchor (at, cap(), kHeldRate);
            }
            return false;
        }

    private:
        static constexpr std::int64_t kNever = INT64_MAX / 4;

        bool have = false, isRunning = false, isMeasured = false, held = false, gliding = false;
        std::int64_t lastBeat = 0, lastNote = 0, s0 = 0, stoppedGap = 0;
        double p0 = 0.0, rate = 0.0, period = 24000.0, glideEnd = 0.0;
        double gaps[4] {};
        int numGaps = 0;

        double cap() const { return (double) lastBeat + 1.0 - kHalfTick; }
        void anchor (std::int64_t at, double position, double r) { s0 = at; p0 = position; rate = r; }
        std::int64_t reach (double position) const
        {
            const double x = (position - p0) / rate;
            if (x > 1.0e12) return kNever;
            return s0 + std::max<std::int64_t> (0, (std::int64_t) std::ceil (x - 1e-4));
        }
        std::int64_t expiry (double sampleRate) const
        {
            return lastNote + (std::int64_t) std::ceil (period + std::max (kLateShare * period, kLateSeconds * sampleRate));
        }
        void measure (double gap, bool runStop)
        {
            if (runStop || ! isMeasured || numGaps == 0 || std::fabs (gap - period) > 0.02 * period) numGaps = 0;
            for (int i = 3; i > 0; --i) gaps[i] = gaps[i - 1];
            gaps[0] = gap;
            numGaps = std::min (numGaps + 1, 4);
            double sum = 0.0;
            for (int i = 0; i < numGaps; ++i) sum += gaps[i];
            period = sum / numGaps;                             // steady notes: the average of the last four gaps
            isMeasured = true;
        }
    };
}
