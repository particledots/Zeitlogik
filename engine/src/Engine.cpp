#include <zl/Engine.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace zl
{
    namespace
    {
        constexpr std::int64_t kNever = std::numeric_limits<std::int64_t>::max();
        constexpr double kSampleSlack = 1e-4;        // an edge this close after a sample belongs to that sample
        constexpr int kLengthTicks[kNumLengths] = { 0, 0, 300, 600, 1200, 2400, 4800 };

        // The first tick at or after a position (in beats), forgiving rounding by a thousandth of a tick.
        std::int64_t tickFrom (double beats) { return (std::int64_t) std::ceil (beats * kTicksPerBeat - 1e-3); }
    }

    Settings::Settings()
    {
        for (int i = 0; i < kNumInputs; ++i) input[i] = kSrcEmpty;
        input[kInAndA] = kSrcClock5;
        input[kInAndB] = input[kInOrA] = input[kInXorB] = input[kInNot] = kSrcNormal;

        // First load: kick (C1) from clock 4, closed hat (F#1) from clock 3, snare (D1) from NOT.
        static const int notes[kNumOutputs]      = { 44, 37, 42, 36, 39, 46, 49,   41, 43, 45, 47, 48, 50, 38 };
        static const int velocities[kNumOutputs] = { 70, 80, 80, 110, 90, 80, 90,  90, 90, 90, 90, 90, 90, 100 };
        for (int i = 0; i < kNumOutputs; ++i)
        {
            out[i].note = notes[i];
            out[i].velocity = velocities[i];
            out[i].on = i == 2 || i == 3 || i == kNumClocks + kNot;
        }
    }

    ClockVoice clockVoice (const Settings& s, int i)
    {
        ClockVoice v;
        const LockSettings& l = s.lock[i];
        v.locked = l.on && s.mode != kLive;
        v.division = spreadDivision (v.locked ? l.spread : s.spread, i);
        v.period = divisionTicks (v.division);
        v.width = v.period / 100 * std::clamp (s.pulseWidth, 1, 99);
        v.probability = std::clamp (v.locked ? l.probability : s.probability, -100, 100);
        v.pattern = std::clamp (v.locked ? l.pattern : s.pattern, 1, 999);
        return v;
    }

    // ------------------------------------------------------------------------------------------------ the grid

    std::int64_t Engine::Grid::anchorAt (std::int64_t t) const
    {
        const std::int64_t periodic = barsTicks > 0 ? floorDiv (t, barsTicks) * barsTicks : 0;
        bool have = false;
        std::int64_t a = 0;
        if (havePending && t >= pending)    { have = true; a = pending; }
        else if (haveAnchor && t >= anchor) { have = true; a = anchor; }
        if (! have) return periodic;
        return barsTicks > 0 ? std::max (periodic, a) : a;
    }

    std::int64_t Engine::Grid::nextRestart (std::int64_t from) const
    {
        std::int64_t r = kNever;
        if (barsTicks > 0)                  r = ceilDiv (from, barsTicks) * barsTicks;
        if (havePending && pending >= from) r = std::min (r, pending);
        if (haveAnchor && anchor >= from)   r = std::min (r, anchor);
        return r;
    }

    bool Engine::Grid::isRestart (std::int64_t t) const
    {
        return (barsTicks > 0 && t - floorDiv (t, barsTicks) * barsTicks == 0)
            || (havePending && t == pending) || (haveAnchor && t == anchor);
    }

    // ------------------------------------------------------------------------------------------------ notes

    void Engine::clearVoices()
    {
        for (auto& v : voice) v = Voice {};
    }

    void Engine::prepare (double sr)
    {
        sampleRate = sr > 0.0 ? sr : 48000.0;
        minGap = (std::int64_t) std::ceil (kMinStartGapSeconds * sampleRate - 1e-9);
        minNote = (std::int64_t) std::ceil (kMinNoteSeconds * sampleRate - 1e-9);
        shortNote = (std::int64_t) std::llround (kShortLengthSeconds * sampleRate);
    }

    void Engine::release (int i, int offset, Sink& sink)
    {
        Voice& v = voice[i];
        if (! v.sounding) return;
        v.sounding = false;
        for (const auto& other : voice)
            if (other.sounding && other.channel == v.channel && other.note == v.note)
                return;                                   // another output still holds this note
        sink.note (offset, false, v.channel, v.note, 0);
    }

    void Engine::releaseAll (int offset, Sink& sink)
    {
        for (int i = 0; i < kNumOutputs; ++i) release (i, offset, sink);
    }

    void Engine::releaseChannel (int channel, int offset, Sink& sink)
    {
        for (int i = 0; i < kNumOutputs; ++i)
            if (voice[i].sounding && voice[i].channel == channel) release (i, offset, sink);
    }

    int Engine::soundingCount() const
    {
        int n = 0;
        for (const auto& v : voice) n += v.sounding ? 1 : 0;
        return n;
    }

    void Engine::start (int i, const OutputSettings& o, std::int64_t tick, int offset, Sink& sink)
    {
        release (i, offset, sink);
        Voice& v = voice[i];
        const std::int64_t now = sampleClock + offset;
        const int channel = std::clamp (o.channel, 1, 16), note = std::clamp (o.note, 0, 127);

        bool held = false, justStarted = false;
        for (const auto& other : voice)
            if (other.sounding && other.channel == channel && other.note == note)
            {
                held = true;
                justStarted = justStarted || other.onSample == now;
            }
        if (! justStarted)                                // two outputs at the same moment make one note
        {
            if (held) sink.note (offset, false, channel, note, 0);       // a new hit on a held note: off, then on
            sink.note (offset, true, channel, note, std::clamp (o.velocity, 1, 127));
        }

        v.sounding = true;
        v.channel = channel;
        v.note = note;
        v.onSample = v.lastStart = now;
        v.everStarted = true;
        const int length = std::clamp (o.length, 0, kNumLengths - 1);
        if (length == kLenGate)       v.ends = 0;
        else if (length == kLen10ms)  { v.ends = 2; v.offSample = now + shortNote; }
        else                          { v.ends = 1; v.offTick = tick + kLengthTicks[length]; }
    }

    void Engine::stop (int offset, Sink& sink)
    {
        releaseAll (offset, sink);
        wasRunning = wasHostPlaying = justWrapped = false;
        haveCounts = false;
        grid = Grid {};
        shown.running.store (false);
        shown.high.store (0);
    }

    // ------------------------------------------------------------------------------------------------ the block

    Engine::State Engine::stateAt (const Plan& p, std::int64_t tick) const
    {
        State s;
        const std::int64_t a = grid.anchorAt (tick);
        for (int c = 0; c < kNumClocks; ++c)
            if (clockHigh (p.clock[c], c, tick, a)) s.clocks |= 1u << c;
        s.gates = evaluate (p.wiring, s.clocks, 0);
        return s;
    }

    void Engine::run (const Settings& s, const Plan& plan, int from, int to, double beats0, double beatsPerSample, Sink& sink)
    {
        auto sampleOf = [&] (std::int64_t tick) -> std::int64_t
        {
            const double x = ((double) tick / kTicksPerBeat - beats0) / beatsPerSample;
            if (x > 1.0e12) return kNever;
            return from + std::max<std::int64_t> (0, (std::int64_t) std::ceil (x - kSampleSlack));
        };

        for (;;)
        {
            // the next clock edge
            std::int64_t edge = grid.nextRestart (nextTick);
            const std::int64_t a = grid.anchorAt (nextTick);
            for (int c = 0; c < kNumClocks; ++c)
                edge = std::min (edge, clockNextEdge (plan.clock[c], nextTick, a));
            std::int64_t edgeAt = sampleOf (edge);
            if (edgeAt >= to) edgeAt = kNever;

            // the next note that ends by itself
            std::int64_t offAt = kNever;
            std::int64_t due[kNumOutputs];
            for (int i = 0; i < kNumOutputs; ++i)
            {
                due[i] = kNever;
                const Voice& v = voice[i];
                if (! v.sounding || v.ends == 0) continue;
                std::int64_t x = v.ends == 1 ? sampleOf (v.offTick) : v.offSample - sampleClock;
                if (x == kNever) continue;
                x = std::max<std::int64_t> ({ x, v.onSample + minNote - sampleClock, from });
                if (x < to) { due[i] = x; offAt = std::min (offAt, x); }
            }

            if (offAt != kNever && offAt <= edgeAt)       // offs go before anything new at the same sample
            {
                for (int i = 0; i < kNumOutputs; ++i)
                    if (due[i] == offAt) release (i, (int) offAt, sink);
                continue;
            }
            if (edgeAt == kNever) break;

            const int offset = (int) edgeAt;
            const std::int64_t now = sampleClock + offset;
            const bool restart = grid.isRestart (edge);
            const State before = stateAt (plan, edge - 1), after = stateAt (plan, edge);

            // what rose: a clock pulse that starts, a gate that goes from low to high
            const unsigned clockRise = after.clocks & (restart ? ~0u : ~before.clocks);
            const unsigned rise = clockRise | ((after.gates & ~before.gates) << kNumClocks);
            const unsigned high = after.clocks | (after.gates << kNumClocks);

            for (int i = 0; i < kNumOutputs; ++i)         // falls first
            {
                Voice& v = voice[i];
                if (v.sounding && v.ends == 0 && (high >> i & 1u) == 0)
                {
                    if (now - v.onSample >= minNote) release (i, offset, sink);
                    else { v.ends = 2; v.offSample = v.onSample + minNote; }
                }
            }
            for (int i = 0; i < kNumOutputs; ++i)
            {
                if ((rise >> i & 1u) == 0) continue;
                shown.pulses[i].fetch_add (1, std::memory_order_relaxed);
                const Voice& v = voice[i];
                if (s.out[i].on && (! v.everStarted || now - v.lastStart >= minGap))
                    start (i, s.out[i], edge, offset, sink);
            }
            nextTick = edge + 1;
        }

        // every edge that belongs to these samples is done
        const double last = beats0 + ((double) (to - from - 1) + kSampleSlack) * beatsPerSample;
        if (to > from)
            nextTick = std::max (nextTick, (std::int64_t) std::floor (last * kTicksPerBeat) + 1);
        if (grid.havePending && nextTick > grid.pending)
        {
            grid.haveAnchor = true;
            grid.anchor = grid.pending;
            grid.havePending = false;
        }
    }

    void Engine::restartAt (double beats)
    {
        grid.haveAnchor = grid.havePending = false;       // a stop, jump or cycle locks back to the song's bars
        nextTick = tickFrom (beats);
        for (auto& v : voice) v.everStarted = false;
    }

    void Engine::process (const Settings& s, const HostBlock& host, int numSamples, Sink& sink,
                          const InputEvent* events, int numEvents)
    {
        const int n = std::max (0, numSamples);
        if (! haveCounts) { seenReset = s.resetCount; seenTap = s.tapCount; haveCounts = true; }

        const double hostBpm = host.bpm > 0.0 ? std::clamp (host.bpm, 1.0, 999.0) : 120.0;
        const bool internal = s.tempoSource == kFromInternal;
        const int source = internal ? 1 : 0;
        const double wanted = std::clamp (s.tempo, kMinTempo, kMaxTempo);
        if (! tempoKnown) { internalBpm = wanted; tempoKnown = true; glideBeats = 0.0; }
        if (s.tapCount != seenTap)                        // a tapped tempo: slide to it over a beat
        {
            seenTap = s.tapCount;
            if (wasRunning && internal) { glideFrom = internalBpm; glideBeats = 1.0; }
            else                        { internalBpm = wanted;    glideBeats = 0.0; }
        }
        if (glideBeats <= 0.0 || ! internal) { internalBpm = wanted; glideBeats = 0.0; }

        shown.hostPlaying.store (host.playing);
        shown.sigNum.store (host.sigNum > 0 ? host.sigNum : 4);
        shown.sigDen.store (host.sigDen > 0 ? host.sigDen : 4);
        shown.bpm.store (internal ? internalBpm : hostBpm);

        int nextEvent = 0;
        auto allOffs = [&] (int upTo)                     // All Notes Off messages up to a sample
        {
            while (nextEvent < numEvents && events[nextEvent].offset <= upTo)
            {
                if (events[nextEvent].allOffChannel > 0)
                    releaseChannel (events[nextEvent].allOffChannel, std::clamp (events[nextEvent].offset, 0, std::max (0, n - 1)), sink);
                ++nextEvent;
            }
        };

        const bool running = internal ? (s.run == kFree || host.playing) : (host.playing && host.havePpq);
        if (! running)
        {
            releaseAll (0, sink);
            wasRunning = justWrapped = false;
            wasHostPlaying = host.playing;
            grid = Grid {};
            seenReset = s.resetCount;                     // Reset while nothing runs has nothing to restart
            shown.running.store (false);
            shown.high.store (0);
            if (host.havePpq) shown.beats.store (host.ppq);
            sampleClock += n;
            return;
        }
        if (n == 0)
        {
            allOffs (0);
            return;
        }

        const double hostPerSample = hostBpm / 60.0 / sampleRate;
        const double bpm = internal ? internalBpm : hostBpm;
        const double perSample = bpm / 60.0 / sampleRate;

        const bool hostStarted = host.playing && ! wasHostPlaying;
        const bool hostStopped = ! host.playing && wasHostPlaying;
        bool jumped = false;
        if (wasRunning && host.playing && wasHostPlaying && host.havePpq)
        {
            const double tolerance = std::max (kRelocateTolerance, 0.5 * lastBlockBeats);
            jumped = std::fabs (host.ppq - expectedHost) > tolerance;
            if (justWrapped && host.ppq >= wrapStart - 0.001 && host.ppq <= expectedHost + tolerance)
                jumped = false;                           // the cycle already went round inside the last block
        }
        const bool fresh = ! wasRunning || source != lastSource || jumped || hostStarted;

        if (hostStopped && ! fresh)
            releaseAll (0, sink);                         // Free run: Logic stopped, the clock carries on

        double beats = internal ? internalPos : host.ppq;
        if (fresh)
        {
            releaseAll (0, sink);
            // A cycle that has just gone round lands a little after its start: begin at the start.
            double behind = 0.0;                          // in host beats
            if (jumped && host.looping && host.ppq >= host.loopStart && host.ppq - host.loopStart <= 1.5 * lastBlockBeats)
                behind = host.ppq - host.loopStart;
            if (internal && host.playing)
            {   // the internal clock stands on the song's time
                const double seconds = host.haveTime ? host.timeSeconds : host.havePpq ? host.ppq * 60.0 / hostBpm : 0.0;
                internalPos = beats = seconds * bpm / 60.0;
            }
            restartAt (beats - behind * (bpm / hostBpm));
            seenReset = s.resetCount;
        }

        // Reset every N bars
        {
            const int bars = kResetBars[std::clamp (s.resetEvery, 0, kNumResetChoices - 1)];
            const int num = host.sigNum > 0 ? host.sigNum : 4, den = host.sigDen > 0 ? host.sigDen : 4;
            grid.barsTicks = (std::int64_t) bars * num * (4 * kTicksPerBeat) / den;
        }

        Plan plan;
        for (int c = 0; c < kNumClocks; ++c) plan.clock[c] = clockVoice (s, c);
        plan.wiring = resolve (s.input);

        // Reset pressed: the clocks start again on the next beat.
        if (s.resetCount != seenReset)
        {
            seenReset = s.resetCount;
            const std::int64_t here = std::max (nextTick, tickFrom (beats));
            grid.pending = ceilDiv (here, kTicksPerBeat) * kTicksPerBeat;
            grid.havePending = true;
        }

        // Changes since the last block: a note whose output was switched or re-aimed ends now, and so does a gate note
        // whose gate is no longer high.
        if (soundingCount() > 0)
        {
            const State now = stateAt (plan, nextTick - 1);
            const unsigned high = now.clocks | (now.gates << kNumClocks);
            for (int i = 0; i < kNumOutputs; ++i)
            {
                Voice& v = voice[i];
                if (! v.sounding) continue;
                const OutputSettings& o = s.out[i];
                if (! o.on || o.note != v.note || o.channel != v.channel)
                    release (i, 0, sink);
                else if (v.ends == 0 && (high >> i & 1u) == 0)
                    release (i, 0, sink);
            }
        }

        // The samples, cut at All Notes Off messages and where a cycle goes round inside the block.
        const bool cycling = ! internal && host.looping && host.loopEnd - host.loopStart > 0.01 && beats < host.loopEnd - 1.0e-9;
        int from = 0;
        double base = beats;                              // position at sample `from`
        bool wrapped = false;
        while (from < n)
        {
            int wrap = n;                                 // the first sample past the cycle's end (n: not in this block)
            if (cycling)
            {
                const double x = (host.loopEnd - base) / perSample;
                if (x < (double) (n - from))
                    wrap = std::min (n, from + std::max (0, (int) std::ceil (x - kSampleSlack)));
            }
            int to = wrap;
            const bool panic = nextEvent < numEvents && events[nextEvent].offset < to;
            if (panic) to = std::max (from, events[nextEvent].offset);
            if (to > from)
            {
                run (s, plan, from, to, base, perSample, sink);
                base += (double) (to - from) * perSample;
                from = to;
            }
            if (panic)
            {
                allOffs (from);
                continue;
            }
            if (from == wrap && wrap < n)
            {                                             // round we go: what is past the end belongs to the start
                base = host.loopStart + std::max (0.0, base - host.loopEnd);
                releaseAll (from, sink);
                restartAt (host.loopStart);
                wrapped = true;
            }
        }
        allOffs (n);

        // where the next block should start
        lastBlockBeats = (double) n * hostPerSample;
        expectedHost = host.ppq + lastBlockBeats;
        justWrapped = wrapped;
        if (wrapped)
        {
            wrapStart = host.loopStart;
            expectedHost = base;
        }
        if (internal)
        {
            internalPos = beats + (double) n * perSample;
            if (glideBeats > 0.0)
            {
                glideBeats -= (double) n * perSample;
                if (glideBeats <= 0.0) { glideBeats = 0.0; internalBpm = wanted; }
                else                     internalBpm = wanted + (glideFrom - wanted) * glideBeats;
            }
        }

        wasRunning = true;
        wasHostPlaying = host.playing;
        lastSource = source;
        sampleClock += n;

        // for the window
        {
            const State now = stateAt (plan, nextTick - 1);
            shown.running.store (true);
            shown.beats.store (internal ? internalPos : base);
            shown.high.store (now.clocks | (now.gates << kNumClocks));
            const std::int64_t a = grid.anchorAt (nextTick - 1);
            for (int c = 0; c < kNumClocks; ++c)
                shown.step[c].store (floorDiv (nextTick - 1 - a, plan.clock[c].period));
        }
    }
}
