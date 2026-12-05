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

    // ------------------------------------------------------------------------------------------------ incoming notes

    bool listensTo (const Settings& s, int channel) { return s.listenChannel <= 0 || s.listenChannel == channel; }

    bool isClockNote (const Settings& s, int channel, int note)
    {
        return s.tempoSource == kFromNotes && note == s.clockNote && listensTo (s, channel);
    }

    bool isResetNote (const Settings& s, int channel, int note)
    {
        return s.resetNote >= 0 && note == s.resetNote && listensTo (s, channel);
    }

    unsigned noteBits (const Settings& s, const Keys& keys)
    {
        const int ch = std::clamp (s.listenChannel, 0, 16);
        unsigned bits = 0;
        for (int i = 0; i < 4; ++i)
            if (keys.down (ch, s.noteIn[i])) bits |= 1u << i;
        // Any Note: any key that is not busy being the clock or the reset
        int any = keys.count (ch);
        const bool clock = s.tempoSource == kFromNotes;
        if (clock) any -= keys.countOf (ch, s.clockNote);
        if (s.resetNote >= 0 && ! (clock && s.resetNote == s.clockNote)) any -= keys.countOf (ch, s.resetNote);
        if (any > 0) bits |= 1u << 4;
        return bits;
    }

    bool noteUsed (const Settings& s, const Wiring& w, int channel, int note)
    {
        if (! listensTo (s, channel)) return false;
        if (isClockNote (s, channel, note) || isResetNote (s, channel, note)) return true;
        for (int i = 0; i < kNumInputs; ++i)
        {
            const int src = w.source[i];
            if (src == kSrcAnyNote) return true;
            if (src >= kSrcNoteA && src <= kSrcNoteD && s.noteIn[src - kSrcNoteA] == note) return true;
        }
        return false;
    }

    bool passesOn (const Settings& s, const Wiring& w, int channel, int note)
    {
        if (s.passOn == kPassAll)  return true;
        if (s.passOn == kPassNone) return false;
        return ! noteUsed (s, w, channel, note);
    }

    InputEvent Engine::queued (int i) const { return i < numEarly ? early[i] : blockEvents[i - numEarly]; }

    void Engine::takeEvents (const InputEvent* events, int numEvents, int numSamples)
    {
        numEarly = numCarried;
        for (int i = 0; i < numEarly; ++i) early[i] = carried[i];
        numCarried = 0;
        blockEvents = events;
        numBlockEvents = events != nullptr ? std::max (0, numEvents) : 0;
        nextEvent = 0;
        blockLength = numSamples;
    }

    // A key goes down or up, or All Notes Off arrives.
    void Engine::noteKey (const Settings& s, const InputEvent& e, int offset, Sink& sink)
    {
        if (e.allOffChannel > 0)
        {
            releaseChannel (e.allOffChannel, offset, sink);
            keys.allOff (e.allOffChannel);
        }
        if (e.noteChannel > 0)
            keys.set (e.noteChannel, e.note, e.down);
        keyBits = noteBits (s, keys);
    }

    // Holds the events from number k on over to the start of the next block, in order. All of them or none.
    bool Engine::carryFrom (int k)
    {
        const int count = numQueued() - k;
        if (count <= 0 || numCarried + count > kMaxCarried) return false;
        for (int i = k; i < k + count; ++i)
        {
            InputEvent e = queued (i);
            e.offset = 0;
            carried[numCarried++] = e;
        }
        if (k <= numEarly) { numEarly = k; numBlockEvents = 0; }
        else                numBlockEvents = k - numEarly;
        return true;
    }

    void Engine::listen (const Settings& s, int to, Sink& sink)
    {
        while (nextEvent < numQueued() && queued (nextEvent).offset < to)
        {
            const InputEvent e = queued (nextEvent++);
            noteKey (s, e, std::clamp (e.offset, 0, std::max (0, blockLength - 1)), sink);
        }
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
        forgetKeys();
        keyBits = 0;
        notes.restart (false);
        lastSource = -1;
        shown.running.store (false);
        shown.waiting.store (false);
        shown.high.store (0);
    }

    // ------------------------------------------------------------------------------------------------ the block

    Engine::State Engine::stateAt (const Plan& p, std::int64_t tick) const
    {
        State s;
        const std::int64_t a = grid.anchorAt (tick);
        for (int c = 0; c < kNumClocks; ++c)
            if (clockHigh (p.clock[c], c, tick, a)) s.clocks |= 1u << c;
        s.gates = evaluate (p.wiring, s.clocks, keyBits);
        return s;
    }

    // What rose between two states: a clock pulse that starts, a gate that goes from low to high. Falls first.
    void Engine::fire (const Settings& s, const State& before, const State& after, bool restart, std::int64_t tick, int offset, Sink& sink)
    {
        const std::int64_t now = sampleClock + offset;
        const unsigned clockRise = after.clocks & (restart ? ~0u : ~before.clocks);
        const unsigned rise = clockRise | ((after.gates & ~before.gates) << kNumClocks);
        const unsigned high = after.clocks | (after.gates << kNumClocks);

        for (int i = 0; i < kNumOutputs; ++i)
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
                start (i, s.out[i], tick, offset, sink);
        }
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
            if (s.resetNote >= 0)                         // every beat counts, so a Reset note on one is not late for it
                edge = std::min (edge, ceilDiv (nextTick, kTicksPerBeat) * kTicksPerBeat);
            const std::int64_t edgeSample = sampleOf (edge);
            std::int64_t edgeAt = edgeSample < to ? edgeSample : kNever;

            // the next incoming event
            std::int64_t eventAt = kNever;
            bool isKey = false;
            if (nextEvent < numQueued())
            {
                const InputEvent e = queued (nextEvent);
                const std::int64_t x = std::max (from, std::min (e.offset, std::max (0, blockLength - 1)));
                if (x < to) { eventAt = x; isKey = e.noteChannel > 0; }
            }
            // A key one sample ahead of a clock edge belongs to it (the host rounds the other way): they act together,
            // with no sliver of a note between them. If the edge is just past these samples, the key waits for it.
            if (isKey && edgeSample != kNever && eventAt == edgeSample - 1)
            {
                if (edgeSample < to) eventAt = edgeSample;
                else if (to != blockLength || carryFrom (nextEvent)) eventAt = kNever;
            }
            const std::int64_t moment = std::min (edgeAt, eventAt);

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

            if (offAt != kNever && offAt <= moment)       // offs go before anything new at the same sample
            {
                for (int i = 0; i < kNumOutputs; ++i)
                    if (due[i] == offAt) release (i, (int) offAt, sink);
                continue;
            }
            if (moment == kNever) break;

            const int offset = (int) moment;
            const bool onEdge = edgeAt == moment;
            // everything that arrives at this moment acts at once
            auto here = [&]
            {
                if (nextEvent >= numQueued()) return false;
                const int x = std::max (from, std::min (queued (nextEvent).offset, std::max (0, blockLength - 1)));
                return x < to && x <= offset;
            };
            // All Notes Off lets the keys go without that counting as a change of the gates
            for (int k = nextEvent; k < numQueued(); ++k)
            {
                const InputEvent e = queued (k);
                if (std::max (from, e.offset) > offset) break;
                if (e.allOffChannel > 0) { releaseChannel (e.allOffChannel, offset, sink); keys.allOff (e.allOffChannel); }
            }
            keyBits = noteBits (s, keys);
            std::int64_t tick;
            State before;
            if (onEdge) { tick = edge; before = stateAt (plan, edge - 1); }
            else
            {
                tick = std::max (nextTick - 1, (std::int64_t) std::floor ((beats0 + (double) (offset - from) * beatsPerSample) * kTicksPerBeat + 1e-3));
                before = stateAt (plan, nextTick - 1);
            }
            bool arrived = false;                         // something changed at this moment
            while (here())
            {
                const InputEvent e = queued (nextEvent++);
                arrived = true;
                if (e.allOffChannel > 0) keys.allOff (e.allOffChannel);     // in its place among the keys
                if (e.noteChannel <= 0) continue;
                if (e.down && isResetNote (s, e.noteChannel, e.note))
                    pressedReset (onEdge ? (double) edge / kTicksPerBeat : beats0 + (double) (offset - from) * beatsPerSample);
                keys.set (e.noteChannel, e.note, e.down);
            }
            keyBits = noteBits (s, keys);
            if (onEdge)
            {
                fire (s, before, stateAt (plan, edge), grid.isRestart (edge), edge, offset, sink);
                nextTick = edge + 1;
            }
            else if (arrived)
                fire (s, before, stateAt (plan, nextTick - 1), false, tick, offset, sink);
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

    // "Reset every", the clocks with their locks, and the patching.
    void Engine::arrange (const Settings& s, const HostBlock& host, Plan& plan)
    {
        const int bars = kResetBars[std::clamp (s.resetEvery, 0, kNumResetChoices - 1)];
        const int num = host.sigNum > 0 ? host.sigNum : 4, den = host.sigDen > 0 ? host.sigDen : 4;
        grid.barsTicks = (std::int64_t) bars * num * (4 * kTicksPerBeat) / den;
        for (int c = 0; c < kNumClocks; ++c) plan.clock[c] = clockVoice (s, c);
        plan.wiring = resolve (s.input);
    }

    // Reset (the button or the Reset note): the clocks start again on the next beat.
    void Engine::pressedReset (double beats)
    {
        if (grid.havePending && grid.pending < nextTick)  // one that has happened inside this block
        {
            grid.haveAnchor = true;
            grid.anchor = grid.pending;
            grid.havePending = false;
        }
        const std::int64_t here = std::max (nextTick, tickFrom (beats));
        const std::int64_t next = ceilDiv (here, kTicksPerBeat) * kTicksPerBeat;
        if (grid.havePending && grid.pending < next)      // one already waiting comes first
            return;
        grid.pending = next;
        grid.havePending = true;
    }

    // Changes since the last block: a note whose output was switched or re-aimed ends now, and so does a gate note
    // whose gate is no longer high.
    void Engine::reconcile (const Settings& s, const Plan& plan, Sink& sink)
    {
        if (soundingCount() == 0) return;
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

    // for the window
    void Engine::show (const Plan& plan, double beats)
    {
        const State now = stateAt (plan, nextTick - 1);
        shown.running.store (true);
        shown.beats.store (beats);
        shown.high.store (now.clocks | (now.gates << kNumClocks));
        const std::int64_t a = grid.anchorAt (nextTick - 1);
        for (int c = 0; c < kNumClocks; ++c)
            shown.step[c].store (floorDiv (nextTick - 1 - a, plan.clock[c].period));
    }

    void Engine::process (const Settings& s, const HostBlock& host, int numSamples, Sink& sink,
                          const InputEvent* events, int numEvents)
    {
        const int n = std::max (0, numSamples);
        if (! haveCounts) { seenReset = s.resetCount; seenTap = s.tapCount; haveCounts = true; }
        takeEvents (events, numEvents, n);
        keyBits = noteBits (s, keys);

        const double hostBpm = host.bpm > 0.0 ? std::clamp (host.bpm, 1.0, 999.0) : 120.0;
        const bool internal = s.tempoSource == kFromInternal;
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

        if (s.tempoSource == kFromNotes)
        {
            processNotes (s, host, n, sink);
            return;
        }
        shown.waiting.store (false);
        shown.bpm.store (internal ? internalBpm : hostBpm);
        const int source = internal ? 1 : 0;

        const bool running = internal ? (s.run == kFree || host.playing) : (host.playing && host.havePpq);
        if (! running)
        {
            releaseAll (0, sink);
            listen (s, std::max (1, n), sink);
            wasRunning = justWrapped = false;
            wasHostPlaying = host.playing;
            lastSource = source;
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
            listen (s, 1, sink);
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

        Plan plan;
        arrange (s, host, plan);
        if (s.resetCount != seenReset)
        {
            seenReset = s.resetCount;
            pressedReset (beats);
        }
        reconcile (s, plan, sink);

        // The samples, cut where a cycle goes round inside the block.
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
            if (wrap > from)
            {
                run (s, plan, from, wrap, base, perSample, sink);
                base += (double) (wrap - from) * perSample;
                from = wrap;
            }
            if (from == wrap && wrap < n)
            {                                             // round we go: what is past the end belongs to the start
                base = host.loopStart + std::max (0.0, base - host.loopEnd);
                releaseAll (from, sink);
                restartAt (host.loopStart);
                wrapped = true;
            }
        }
        listen (s, n, sink);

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
        show (plan, internal ? internalPos : base);
    }

    // Tempo From: Notes. The clock is the incoming Clock Note. "Run" says whether it follows only while Logic plays.
    void Engine::processNotes (const Settings& s, const HostBlock& host, int n, Sink& sink)
    {
        const double hostBpm = host.bpm > 0.0 ? std::clamp (host.bpm, 1.0, 999.0) : 120.0;
        const bool allowed = s.run == kFree || host.playing;
        if (! allowed)
        {
            releaseAll (0, sink);
            listen (s, std::max (1, n), sink);
            notes.restart (false);
            wasRunning = justWrapped = false;
            wasHostPlaying = host.playing;
            lastSource = -1;
            grid = Grid {};
            seenReset = s.resetCount;
            shown.running.store (false);
            shown.waiting.store (false);
            shown.high.store (0);
            shown.bpm.store (hostBpm);
            if (host.havePpq) shown.beats.store (host.ppq);
            sampleClock += n;
            return;
        }
        if (n == 0)
        {
            listen (s, 1, sink);
            return;
        }

        const double hostPerSample = hostBpm / 60.0 / sampleRate;
        const bool entered = lastSource != 2;             // just switched to Notes, or just allowed to run
        const bool hostStarted = host.playing && ! wasHostPlaying;
        const bool hostStopped = ! host.playing && wasHostPlaying;
        bool jumped = false;
        if (! entered && host.playing && wasHostPlaying && host.havePpq)
        {
            const double tolerance = std::max (kRelocateTolerance, 0.5 * lastBlockBeats);
            jumped = std::fabs (host.ppq - expectedHost) > tolerance;
            if (justWrapped && host.ppq >= wrapStart - 0.001 && host.ppq <= expectedHost + tolerance)
                jumped = false;
        }
        if (entered || hostStarted || jumped)
        {   // a start, a jump or a cycle: wait for the next Clock Note (the tempo is kept over a jump)
            releaseAll (0, sink);
            notes.restart (! entered && ! hostStarted);
            grid = Grid {};
            seenReset = s.resetCount;
        }
        else if (hostStopped)
            releaseAll (0, sink);

        Plan plan;
        arrange (s, host, plan);
        if (s.resetCount != seenReset)
        {
            seenReset = s.resetCount;
            if (notes.running()) pressedReset (notes.positionAt (sampleClock));
        }
        if (notes.running()) reconcile (s, plan, sink);
        else                 releaseAll (0, sink);

        // Where Logic's cycle goes round, counted from the start of this block (maybe past its end). The clock plays
        // nothing in the last 2 ms before it: a pulse it runs a hair early there belongs to the next lap.
        std::int64_t turn = kNever, quiet = kNever;
        if (host.playing && host.havePpq && host.looping && host.loopEnd - host.loopStart > 0.01 && host.ppq < host.loopEnd - 1.0e-9)
        {
            const double x = (host.loopEnd - host.ppq) / hostPerSample;
            if (x < 1.0e12)
            {
                turn = std::max<std::int64_t> (0, (std::int64_t) std::ceil (x - kSampleSlack));
                quiet = turn - (std::int64_t) std::ceil (kQuietBeforeTurnSeconds * sampleRate);
            }
        }
        const int wrap = turn < n ? (int) turn : -1;      // it goes round inside this block
        if (wrap < 0 && turn != kNever)                   // a Clock Note that early, the turn only after this block
            for (int k = 0; k < numQueued(); ++k)
            {
                const InputEvent e = queued (k);
                if (e.noteChannel > 0 && e.down && isClockNote (s, e.noteChannel, e.note) && std::clamp (e.offset, 0, n - 1) >= quiet)
                {
                    carryFrom (k);                        // it waits for the new lap
                    break;
                }
            }

        const bool runStop = s.follow == kFollowRunStop;
        int from = 0, scan = 0;                           // scan: the next event to look at for a Clock Note
        bool wrapped = false;
        auto clockNoteAt = [&] (int& offset)              // the next Clock Note not yet taken
        {
            for (; scan < numQueued(); ++scan)
            {
                const InputEvent e = queued (scan);
                if (e.noteChannel > 0 && e.down && isClockNote (s, e.noteChannel, e.note))
                {
                    offset = std::clamp (e.offset, 0, n - 1);
                    if (wrap > 0 && offset < wrap && offset >= quiet) offset = wrap;      // the new lap's first, early
                    return true;
                }
            }
            return false;
        };
        while (from < n)
        {
            // what happens at this sample, in order: the cycle goes round, a Clock Note, the clock's own changes
            if (from == wrap && ! wrapped)
            {
                releaseAll (from, sink);
                notes.restart (true);
                grid.haveAnchor = grid.havePending = false;
                wrapped = true;
            }
            int at = 0;
            bool noted = false;
            while (clockNoteAt (at) && at <= from)
            {
                ++scan;
                noted = true;
                std::int64_t songBeat = 0;
                if (host.playing && host.havePpq)
                {
                    double song = host.ppq + (double) from * hostPerSample;
                    if (wrapped) song = host.loopStart + std::max (0.0, song - host.loopEnd);
                    songBeat = (std::int64_t) std::llround (song);
                }
                const auto what = notes.note (sampleClock + from, sampleRate, runStop, songBeat, hostBpm);
                if (what == NoteClock::kStarted)
                {
                    restartAt ((double) notes.beat());
                }
                else if (what == NoteClock::kResumed)
                {
                    nextTick = tickFrom ((double) notes.beat());
                    for (auto& v : voice) v.everStarted = false;
                }
                else if (what == NoteClock::kSkipped)
                    nextTick = std::max (nextTick, tickFrom ((double) notes.beat()));
            }
            if (! noted && notes.change (sampleClock + from, sampleRate, runStop))
                releaseAll (from, sink);                  // Run/Stop: the notes have stopped coming

            // how far the clock runs unchanged
            int to = n;
            if (! wrapped && wrap > from) to = wrap;
            const bool hushed = ! wrapped && from >= quiet && from < turn;
            if (! wrapped && quiet > from && quiet < (std::int64_t) to) to = (int) quiet;
            if (clockNoteAt (at)) to = std::min (to, std::max (from + 1, at));
            const std::int64_t change = notes.nextChange (sampleClock + from + 1, sampleRate, runStop);
            if (change - sampleClock < (std::int64_t) to) to = (int) (change - sampleClock);

            if (notes.running() && ! hushed)
                run (s, plan, from, to, notes.positionAt (sampleClock + from), notes.beatsPerSample(), sink);
            else
                listen (s, to, sink);
            from = to;
        }
        listen (s, n, sink);

        lastBlockBeats = (double) n * hostPerSample;
        expectedHost = host.ppq + lastBlockBeats;
        justWrapped = wrapped;
        if (wrapped)
        {
            wrapStart = host.loopStart;
            expectedHost = host.loopStart + std::max (0.0, host.ppq + lastBlockBeats - host.loopEnd);
        }
        wasRunning = notes.running();
        wasHostPlaying = host.playing;
        lastSource = 2;
        sampleClock += n;

        shown.bpm.store (notes.measured() ? notes.bpm (sampleRate) : hostBpm);
        shown.waiting.store (! notes.running());
        if (notes.running()) show (plan, notes.positionAt (sampleClock));
        else
        {
            shown.running.store (false);
            shown.high.store (0);
        }
    }
}
