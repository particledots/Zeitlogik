// The zeitlogik engine: it turns the song position and the settings into MIDI notes. Plain C++, no plugin code.
//
// Each audio block the wrapper says what Logic says (playing or not, song position, tempo, cycle) and what the controls
// are set to; the engine sends note-ons and note-offs with their sample position inside the block.
//
//   - A note starts when a clock pulse starts, or when a gate output goes from low to high.
//   - What is high at any moment is a pure function of the song position and the settings (zl/Clock.h, zl/Logic.h), so
//     starting anywhere gives what playing through would give, and block size makes no difference.
//   - Every note-off comes from a record of what was actually sent.
//   - Incoming notes act at their own sample: as gates for the logic, as the clock (Tempo From: Notes) or as Reset.

#pragma once

#include <zl/Clock.h>
#include <zl/Keys.h>
#include <zl/Logic.h>
#include <zl/NoteClock.h>

#include <atomic>
#include <cstdint>

namespace zl
{
    inline constexpr int kNumOutputs = kNumClocks + kNumGates;       // 0..6 the clocks, 7..13 the gates

    enum TempoSource { kFromLogic, kFromInternal, kFromNotes };
    enum Follow      { kFollowSmart, kFollowRunStop };
    enum PassOn      { kPassAll, kPassUnused, kPassNone };
    enum RunMode     { kWithLogic, kFree };
    enum Mode        { kLockProgram, kRegular, kLive };
    enum Length      { kLenGate, kLen10ms, kLen64, kLen32, kLen16, kLen8, kLen4, kNumLengths };

    inline constexpr int    kNumResetChoices = 5;
    inline constexpr int    kResetBars[kNumResetChoices] = { 0, 1, 2, 4, 8 };
    inline constexpr double kMinTempo = 30.0, kMaxTempo = 300.0;

    // Limits that keep the MIDI traffic low.
    inline constexpr double kMinStartGapSeconds = 0.005;      // no output starts more than one note every 5 ms
    inline constexpr double kMinNoteSeconds     = 0.001;      // no note is shorter than 1 ms
    inline constexpr double kShortLengthSeconds = 0.010;      // the "10 ms" length
    inline constexpr double kQuietBeforeTurnSeconds = 0.002;  // note clock: nothing new this close before a cycle goes round
    inline constexpr double kRelocateTolerance = 0.02;        // beats: a bigger step than this from where the block should start is a jump

    struct OutputSettings
    {
        bool on = false;
        int note = 60;
        int channel = 1;          // 1..16
        int velocity = 100;
        int length = kLenGate;
    };

    struct LockSettings
    {
        bool on = false;
        int spread = 0;
        int probability = 0;
        int pattern = 1;
    };

    // The controls, in the engine's terms. The defaults are the first-load drum pattern.
    struct Settings
    {
        Settings();
        int tempoSource = kFromLogic;
        double tempo = 120.0;
        int run = kWithLogic;
        int resetEvery = 0;               // index into kResetBars
        int spread = 0;
        int probability = 0;
        int pulseWidth = 50;              // percent, 1..99
        int mode = kRegular;
        int pattern = 1;
        LockSettings lock[kNumClocks];
        int input[kNumInputs];            // a Source for each logic input
        OutputSettings out[kNumOutputs];
        std::uint32_t resetCount = 0;     // goes up at each press of Reset
        std::uint32_t tapCount = 0;       // goes up when Tap has set a new tempo (the engine then glides to it)

        // MIDI in
        int listenChannel = 0;            // 0 all, 1..16
        int noteIn[4] = { 36, 38, 40, 41 };         // Note A..D
        int clockNote = 48;
        int resetNote = -1;               // -1 off
        int follow = kFollowSmart;
        int passOn = kPassUnused;
    };

    // What the settings make of an incoming note.
    bool listensTo (const Settings&, int channel);
    bool isClockNote (const Settings&, int channel, int note);
    bool isResetNote (const Settings&, int channel, int note);
    unsigned noteBits (const Settings&, const Keys&);                       // bit 0..3 Note A..D, bit 4 Any Note
    bool noteUsed (const Settings&, const Wiring&, int channel, int note);  // does zeitlogik do anything with it?
    bool passesOn (const Settings&, const Wiring&, int channel, int note);  // a note-on, by the Pass On choice

    // Clock output i with the locks of the mode applied.
    ClockVoice clockVoice (const Settings&, int i);

    // What Logic says at the start of an audio block.
    struct HostBlock
    {
        bool playing = false;
        bool havePpq = false;
        double ppq = 0.0;                 // beats from bar 1 beat 1 (negative in a count-in)
        double bpm = 120.0;               // <= 0: unknown
        int sigNum = 4, sigDen = 4;
        bool haveTime = false;
        double timeSeconds = 0.0;         // song time at the start of the block
        bool looping = false;             // cycle
        double loopStart = 0.0, loopEnd = 0.0;
    };

    // Something that happens inside the block and the engine must act on at that sample: All Notes Off / All Sound Off,
    // or a key going down or up.
    struct InputEvent
    {
        int offset = 0;
        int allOffChannel = 0;            // 1..16: All Notes Off / All Sound Off arrived on this channel
        int noteChannel = 0;              // 1..16: a note-on or note-off
        int note = 0;
        bool down = false;
    };

    struct Sink
    {
        virtual ~Sink() = default;
        virtual void note (int offset, bool on, int channel, int note, int velocity) = 0;
    };

    // What the window shows. Written by the audio thread, read by anyone.
    struct Display
    {
        std::atomic<bool> running { false };
        std::atomic<bool> hostPlaying { false };
        std::atomic<bool> waiting { false };                // Tempo From: Notes, allowed to run, no clock yet
        std::atomic<double> beats { 0.0 };                  // position at the end of the last block
        std::atomic<double> bpm { 120.0 };
        std::atomic<int> sigNum { 4 }, sigDen { 4 };
        std::atomic<unsigned> high { 0 };                   // bit per output: its gate is high now
        std::atomic<std::uint32_t> pulses[kNumOutputs] {};  // goes up each time the output's gate rises
        std::atomic<std::int64_t> step[kNumClocks] {};      // the pulse number each clock output is on
    };

    class Engine
    {
    public:
        Engine() { clearVoices(); }
        void prepare (double sampleRate);

        // One block. events must be in time order.
        void process (const Settings&, const HostBlock&, int numSamples, Sink&,
                      const InputEvent* events = nullptr, int numEvents = 0);

        // Ends every note and forgets where it was and which keys are down (bypass, reset, a new audio set-up).
        void stop (int offset, Sink&);
        // Lets every key go (more arrived in a block than could be listed).
        void forgetKeys() { keys.clear(); numCarried = 0; }

        int soundingCount() const;
        double currentTempo() const { return internalBpm; }
        const NoteClock& noteClock() const { return notes; }
        const Display& display() const { return shown; }

    private:
        struct Voice
        {
            bool sounding = false;
            int channel = 1, note = 60;
            std::int64_t onSample = 0;
            int ends = 0;                       // 0 when the gate falls, 1 at offTick, 2 at offSample
            std::int64_t offTick = 0, offSample = 0;
            std::int64_t lastStart = 0;
            bool everStarted = false;
        };

        // The grid the clocks stand on: where their pulses are counted from.
        struct Grid
        {
            std::int64_t barsTicks = 0;         // "Reset every": 0 = off
            bool haveAnchor = false;            // a pressed Reset that has taken effect
            std::int64_t anchor = 0;
            bool havePending = false;           // a pressed Reset waiting for its beat
            std::int64_t pending = 0;
            std::int64_t anchorAt (std::int64_t tick) const;
            std::int64_t nextRestart (std::int64_t from) const;
            bool isRestart (std::int64_t tick) const;
        };

        struct State { unsigned clocks = 0, gates = 0; };
        struct Plan
        {
            ClockVoice clock[kNumClocks];
            Wiring wiring;
        };

        double sampleRate = 48000.0;
        std::int64_t sampleClock = 0;           // samples handled since prepare
        std::int64_t minGap = 240, minNote = 48, shortNote = 480;

        Voice voice[kNumOutputs];
        Grid grid;

        bool wasRunning = false;
        bool wasHostPlaying = false;
        bool justWrapped = false;
        double wrapStart = 0.0;
        int lastSource = -1;
        double expectedHost = 0.0, lastBlockBeats = 0.0;
        std::int64_t nextTick = 0;

        // the internal clock
        double internalBpm = 120.0;
        double internalPos = 0.0;
        double glideFrom = 120.0, glideBeats = 0.0;     // beats of glide left
        bool tempoKnown = false;

        bool haveCounts = false;
        std::uint32_t seenReset = 0, seenTap = 0;

        // incoming notes
        static constexpr int kMaxCarried = 64;
        Keys keys;
        unsigned keyBits = 0;                   // noteBits of the keys, with the settings of the block
        NoteClock notes;
        // the events of the block being handled: first those held over from the last sample of the block before
        InputEvent carried[kMaxCarried], early[kMaxCarried];
        int numCarried = 0, numEarly = 0;
        const InputEvent* blockEvents = nullptr;
        int numBlockEvents = 0, nextEvent = 0, blockLength = 0;
        int numQueued() const { return numEarly + numBlockEvents; }
        InputEvent queued (int i) const;
        bool carryFrom (int i);

        Display shown;

        void clearVoices();
        void takeEvents (const InputEvent*, int numEvents, int numSamples);
        void noteKey (const Settings&, const InputEvent&, int offset, Sink&);
        // Takes in, without playing anything, the events before sample `to` (nothing is running).
        void listen (const Settings&, int to, Sink&);
        void fire (const Settings&, const State& before, const State& after, bool restart, std::int64_t tick, int offset, Sink&);
        void arrange (const Settings&, const HostBlock&, Plan&);
        void pressedReset (double beats);
        void reconcile (const Settings&, const Plan&, Sink&);
        void processNotes (const Settings&, const HostBlock&, int numSamples, Sink&);
        void show (const Plan&, double beats);
        void release (int output, int offset, Sink&);
        void releaseAll (int offset, Sink&);
        void releaseChannel (int channel, int offset, Sink&);
        void start (int output, const OutputSettings&, std::int64_t tick, int offset, Sink&);
        State stateAt (const Plan&, std::int64_t tick) const;      // with the keys as they are now (keyBits)
        void restartAt (double beats);
        // Runs the samples [from, to) of the block; beats0 is the position at sample `from`.
        void run (const Settings&, const Plan&, int from, int to, double beats0, double beatsPerSample, Sink&);
    };
}
