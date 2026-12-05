// The engine's self-test. The build runs it on every push and fails if any check fails.
// Expected values are typed in here by hand (the Spread table, the truth tables, the first-load drum pattern) or worked
// out by a second, deliberately plain method, not by asking the engine.

#include <zl/Engine.h>
#include <zl/TapTempo.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace zl;

static long long checks = 0;
static int failures = 0;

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

// ------------------------------------------------------------------------------------------------ a make-believe Logic

struct Ev
{
    long long t; bool on; int ch, note, vel;
    bool operator== (const Ev& o) const { return t == o.t && on == o.on && ch == o.ch && note == o.note && vel == o.vel; }
};

struct Rec final : Sink
{
    std::vector<Ev> ev;
    long long blockStart = 0;
    int blockSize = 0, lastOffset = 0;
    int sounding[17][128] {};
    long long errors = 0, orderErrors = 0, ons = 0, offs = 0;
    bool keep = true;
    void note (int offset, bool on, int ch, int n, int vel) override
    {
        if (offset < 0 || offset >= std::max (1, blockSize) || offset < lastOffset) ++orderErrors;
        lastOffset = offset;
        if (ch < 1 || ch > 16 || n < 0 || n > 127 || (on && (vel < 1 || vel > 127))) { ++errors; return; }
        if (on)  { ++ons;  if (sounding[ch][n] != 0) ++errors; sounding[ch][n]++; }
        else     { ++offs; if (sounding[ch][n] != 1) ++errors; else sounding[ch][n]--; }
        if (keep) ev.push_back ({ blockStart + offset, on, ch, n, vel });
    }
    int held() const { int s = 0; for (auto& c : sounding) for (int v : c) s += v; return s; }
};

struct Sim
{
    Engine e;
    Settings s;
    Rec r;
    double sr, bpm = 120.0;
    long long now = 0;                 // samples handed to the engine
    bool playing = true, looping = false;
    double loopStart = 0.0, loopEnd = 0.0;
    double anchorBeats = 0.0;          // the song position at anchorSample
    long long anchorSample = 0;
    int sigNum = 4, sigDen = 4;
    // how the pretend host treats a cycle: 0 it cuts the block at the cycle's end, 1 the block runs over the end
    int cycleStyle = 1;

    explicit Sim (double rate = 48000.0) : sr (rate) { e.prepare (rate); }
    double beatsAt (long long sample) const { return anchorBeats + (double) (sample - anchorSample) * bpm / 60.0 / sr; }
    void locate (double beats) { anchorBeats = beats; anchorSample = now; }
    void tempo (double b) { const double here = beatsAt (now); bpm = b; locate (here); }

    HostBlock host() const
    {
        HostBlock h;
        h.playing = playing; h.havePpq = true; h.ppq = playing ? beatsAt (now) : anchorBeats; h.bpm = bpm;
        h.sigNum = sigNum; h.sigDen = sigDen;
        h.haveTime = true; h.timeSeconds = h.ppq * 60.0 / bpm;
        h.looping = looping; h.loopStart = loopStart; h.loopEnd = loopEnd;
        return h;
    }

    void block (int n, const InputEvent* in = nullptr, int numIn = 0)
    {
        if (looping && playing && cycleStyle == 0)
        {
            const double perSample = bpm / 60.0 / sr;
            const double x = (loopEnd - beatsAt (now)) / perSample;
            if (x > 0.5 && x < (double) n) n = (int) std::ceil (x - 1e-4);
        }
        const HostBlock h = host();
        r.blockStart = now; r.blockSize = n; r.lastOffset = 0;
        e.process (s, h, n, r, in, numIn);
        now += n;
        if (! playing) anchorSample += n;
        else if (looping && h.ppq < loopEnd && beatsAt (now) >= loopEnd - 1e-9)
        {
            const double over = beatsAt (now) - loopEnd;
            locate (loopStart + std::max (0.0, over));
        }
    }

    void runSamples (long long total, int blockSize)
    {
        const long long end = now + total;
        while (now < end) block ((int) std::min<long long> (blockSize, end - now));
    }
    void runBeats (double beats, int blockSize) { runSamples ((long long) std::llround (beats * 60.0 / bpm * sr), blockSize); }
    void stop() { if (playing) { anchorBeats = beatsAt (now); anchorSample = now; playing = false; } }
    void start() { if (! playing) { playing = true; anchorSample = now; } }
    void end() { stop(); block (64); }
};

static std::vector<Ev> ons (const std::vector<Ev>& v, int note)
{
    std::vector<Ev> r;
    for (auto& e : v) if (e.on && e.note == note) r.push_back (e);
    return r;
}
static std::vector<Ev> of (const std::vector<Ev>& v, int note)
{
    std::vector<Ev> r;
    for (auto& e : v) if (e.note == note) r.push_back (e);
    return r;
}
static std::string show (const Ev& e)
{
    char b[96];
    std::snprintf (b, sizeof (b), "@%lld %s ch%d n%d", e.t, e.on ? "on" : "off", e.ch, e.note);
    return b;
}
static bool same (const std::vector<Ev>& a, const std::vector<Ev>& b, std::string& why)
{
    for (size_t i = 0; i < std::max (a.size(), b.size()); ++i)
    {
        if (i >= a.size()) { why = "missing " + show (b[i]); return false; }
        if (i >= b.size()) { why = "extra " + show (a[i]); return false; }
        if (! (a[i] == b[i])) { why = "event " + std::to_string (i) + ": " + show (a[i]) + " instead of " + show (b[i]); return false; }
    }
    return true;
}

// ------------------------------------------------------------------------------------------------ Spread

static void testSpread()
{
    // The table of the glōc quickstart, typed in again: beats per pulse, outputs 1..7, Spread -4..+4.
    const double T = 1.0 / 3.0;
    const double table[9][7] = {
        { 1, 1, 1, 1, 1, 1, 1 },
        { 0.5, 1, 1, 1, 1, 1, 2 },
        { T, 0.5, 1, 1, 1, 2, 3 },
        { 0.25, T, 1, 1, 1, 3, 4 },
        { T / 2, 0.25, 0.5, 1, 2, 4, 6 },
        { 0.125, 0.25, 0.5, 1, 2, 4, 8 },
        { T / 4, 0.25, T, 1, 3, 4, 12 },
        { T / 4, T / 2, T, 1, 3, 6, 12 },
        { 0.0625, 0.125, 0.25, 1, 4, 8, 32 } };
    for (int spread = -4; spread <= 4; ++spread)
        for (int out = 0; out < 7; ++out)
        {
            const double want = table[spread + 4][out];
            CHECK (std::fabs ((double) divisionTicks (spreadDivision (spread, out)) / kTicksPerBeat - want) < 1e-9,
                   "spread %d output %d: %s", spread, out + 1, divisionName (spreadDivision (spread, out)));
            // ... and through the engine: the notes of that output come at that spacing.
            Sim sim;
            sim.s.spread = spread;
            for (auto& o : sim.s.out) o.on = false;
            sim.s.out[out].on = true; sim.s.out[out].note = 60;
            sim.runBeats (want * 4.0 - 0.01, 512);
            const auto v = ons (sim.r.ev, 60);
            CHECK (v.size() == 4, "spread %d output %d: %d notes in four periods", spread, out + 1, (int) v.size());
            for (size_t i = 0; i < v.size(); ++i)
                CHECK (v[i].t == (long long) std::ceil ((double) i * want * 24000.0 - 1e-4), "spread %d output %d note %d at %lld", spread, out + 1, (int) i, v[i].t);
        }
    CHECK (std::string (divisionName (spreadDivision (0, 0))) == "1/16 triplet" && std::string (divisionName (spreadDivision (0, 6))) == "1/1 dotted"
           && std::string (divisionName (spreadDivision (4, 6))) == "8/1", "names");
}

// ------------------------------------------------------------------------------------------------ Probability

static void testProbability()
{
    CHECK (chanceFor (0).kind == Chance::Always, "centre");
    CHECK (chanceFor (100).kind == Chance::Never && chanceFor (-100).kind == Chance::Never, "ends");
    for (int p = -99; p < 0; ++p) CHECK (chanceFor (p).kind == Chance::Coin && chanceFor (p).percent == 100 + p, "coin %d", p);
    std::set<int> stepsSeen;
    int last = 7;
    for (int p = 1; p <= 99; ++p)
    {
        const Chance c = chanceFor (p);
        CHECK (c.kind == Chance::Mask && c.steps >= 1 && c.steps <= 7 && c.steps <= last, "mask %d: %d steps", p, c.steps);
        last = c.steps; stepsSeen.insert (c.steps);
    }
    CHECK (stepsSeen.size() == 7 && chanceFor (1).steps == 7 && chanceFor (99).steps == 1 && chanceFor (38).steps == 5, "mask range");

    // Centre: every pulse. Ends: none.
    for (int k = -100; k < 2000; ++k)
    {
        CHECK (pulseSounds (0, 1, 3, k), "centre pulse %d", k);
        CHECK (! pulseSounds (100, 1, 3, k) && ! pulseSounds (-100, 1, 3, k), "end pulse %d", k);
    }
    // Coin toss: the right share, never the same run twice for different patterns or outputs.
    for (int p : { -10, -25, -50, -75, -90 })
    {
        long hit = 0; const long total = 200000;
        for (long k = 0; k < total; ++k) hit += pulseSounds (p, 7, 2, k) ? 1 : 0;
        const double share = 100.0 * (double) hit / (double) total;
        CHECK (std::fabs (share - (100 + p)) < 0.5, "coin %d: %.2f %%", p, share);
    }
    int differP = 0, differO = 0, differAgain = 0;
    for (int k = 0; k < 400; ++k)
    {
        differP += pulseSounds (-50, 1, 0, k) != pulseSounds (-50, 2, 0, k);
        differO += pulseSounds (-50, 1, 0, k) != pulseSounds (-50, 1, 1, k);
        differAgain += pulseSounds (-50, 1, 0, k) != pulseSounds (-50, 1, 0, k);
    }
    CHECK (differP > 120 && differO > 120 && differAgain == 0, "coin: patterns differ %d, outputs %d, repeat %d", differP, differO, differAgain);
    // Mask: exactly N of 8, repeating every 8 pulses (also before bar 1), nested from one step to the next.
    std::set<unsigned> masks;
    for (int pat = 1; pat <= 999; ++pat)
        for (int out = 0; out < 7; ++out)
        {
            unsigned bigger = 0xff;
            for (int steps = 7; steps >= 1; --steps)
            {
                const unsigned m = maskBits (pat, out, steps);
                int n = 0; for (int b = 0; b < 8; ++b) n += (m >> b) & 1u;
                CHECK (n == steps && (m & ~bigger) == 0, "pattern %d output %d: mask of %d has %d", pat, out, steps, n);
                bigger = m;
            }
            masks.insert (maskBits (pat, out, 4));
        }
    CHECK (masks.size() > 60, "different patterns give different masks (%d of 70 possible)", (int) masks.size());
    for (int p : { 1, 38, 70, 99 })
        for (int k = -64; k < 64; ++k)
        {
            const unsigned m = maskBits (5, 4, chanceFor (p).steps);
            CHECK (pulseSounds (p, 5, 4, k) == (((m >> ((k % 8 + 8) % 8)) & 1u) != 0), "mask %d pulse %d", p, k);
        }

    // Through the engine: the same bars play the same way on every pass; a new pattern differs; ends are silent.
    auto pass = [] (int probability, int pattern, double from)
    {
        Sim sim; sim.s.probability = probability; sim.s.pattern = pattern; sim.s.spread = 1;
        for (int i = 0; i < kNumOutputs; ++i) { sim.s.out[i].on = true; sim.s.out[i].note = 40 + i; }
        sim.locate (from); sim.runBeats (32.0, 256);
        return sim.r.ev;
    };
    for (int p : { -60, -20, 25, 60 })
    {
        std::string why;
        CHECK (same (pass (p, 3, 16.0), pass (p, 3, 16.0), why), "probability %d: two passes differ: %s", p, why.c_str());
        CHECK (! same (pass (p, 3, 16.0), pass (p, 4, 16.0), why), "probability %d: pattern 4 equals pattern 3", p);
    }
    CHECK (pass (100, 1, 0.0).empty() && pass (-100, 1, 0.0).empty(), "the ends of Probability are silent (no clock pulses, so no gate edges)");
    CHECK (pass (0, 1, 0.0).size() > pass (-50, 1, 0.0).size() && pass (-50, 1, 0.0).size() > pass (-90, 1, 0.0).size(), "fewer notes further left");
}

// ------------------------------------------------------------------------------------------------ first load

static void testFirstLoad()
{
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        Sim sim (sr);
        const long long beat = (long long) (sr / 2.0);       // 120 BPM
        sim.runBeats (16.0, 512);
        sim.end();
        const auto kick = of (sim.r.ev, 36), hat = of (sim.r.ev, 42), snare = of (sim.r.ev, 38);
        CHECK (sim.r.ev.size() == kick.size() + hat.size() + snare.size(), "only kick, hat and snare");
        CHECK (kick.size() == 32 && hat.size() == 64 && snare.size() == 16, "%.0f Hz: kick %d hat %d snare %d", sr, (int) kick.size(), (int) hat.size(), (int) snare.size());
        for (size_t i = 0; i + 1 < kick.size(); i += 2)
            CHECK (kick[i].on && kick[i].t == (long long) (i / 2) * beat && kick[i].vel == 110 && ! kick[i + 1].on && kick[i + 1].t == kick[i].t + beat / 2,
                   "kick %d: %s", (int) i, show (kick[i]).c_str());
        for (size_t i = 0; i + 1 < hat.size(); i += 2)
            CHECK (hat[i].on && hat[i].t == (long long) (i / 2) * (beat / 2) && hat[i].vel == 80
                   && hat[i + 1].t == (long long) std::ceil (((double) (i / 2) + 0.5) * (double) (beat / 2) - 1e-4), "hat %d", (int) i);
        for (size_t i = 0; i + 1 < snare.size(); i += 2)
        {   // beats 2 and 4 of each bar: positions 1, 3, 5, ... in beats
            const long long at = (long long) (i + 1) * beat;
            CHECK (snare[i].on && snare[i].t == at && snare[i].vel == 100 && ! snare[i + 1].on && snare[i + 1].t == at + beat, "snare %d: %s", (int) i, show (snare[i]).c_str());
        }
        for (auto& e : sim.r.ev) CHECK (e.ch == 1, "channel 1");
        CHECK (sim.r.held() == 0 && sim.r.errors == 0 && sim.r.orderErrors == 0, "balanced (%d held, %lld errors)", sim.r.held(), sim.r.errors);
    }
}

// ------------------------------------------------------------------------------------------------ pulse width, length

static void testWidthAndLength()
{
    for (int pw = 1; pw <= 99; ++pw)
    {
        Sim sim; sim.s.pulseWidth = pw;
        for (auto& o : sim.s.out) o.on = false;
        sim.s.out[3].on = true; sim.s.out[3].note = 60;       // quarter notes
        sim.runBeats (3.999, 333);
        const auto v = of (sim.r.ev, 60);
        const long long high = 24000LL * pw / 100;
        CHECK (v.size() >= 7, "pw %d: %d events", pw, (int) v.size());
        for (size_t i = 0; i + 1 < v.size(); i += 2)
            CHECK (v[i].on && ! v[i + 1].on && v[i + 1].t - v[i].t == high, "pw %d: note %d lasts %lld, wanted %lld", pw, (int) i / 2, v[i + 1].t - v[i].t, high);
    }
    const double lengthSamples[kNumLengths] = { 12000, 480, 1500, 3000, 6000, 12000, 24000 };   // quarter-note clock, 120 BPM, 48 kHz
    for (int len = 0; len < kNumLengths; ++len)
    {
        Sim sim;
        for (auto& o : sim.s.out) o.on = false;
        sim.s.out[3].on = true; sim.s.out[3].note = 60; sim.s.out[3].length = len;
        sim.runBeats (8.0, 100); sim.end();
        const auto v = of (sim.r.ev, 60);
        CHECK (v.size() == 16, "length %d: %d events", len, (int) v.size());
        for (size_t i = 0; i + 1 < v.size(); i += 2)
        {
            long long want = (long long) lengthSamples[len];
            if (len == kLen4) want = 24000;                    // ends exactly where the next one starts
            CHECK (v[i].on && ! v[i + 1].on && v[i + 1].t - v[i].t == want, "length %d: %lld samples", len, v[i + 1].t - v[i].t);
        }
    }
    // The shortest gate (1 % of a 1/64 at 300 BPM) still lasts 1 ms.
    Sim sim; sim.bpm = 300.0; sim.s.spread = 4; sim.s.pulseWidth = 1;
    for (auto& o : sim.s.out) o.on = false;
    sim.s.out[0].on = true; sim.s.out[0].note = 60;
    sim.runBeats (4.0, 64); sim.end();
    const auto v = of (sim.r.ev, 60);
    CHECK (v.size() == 128, "64 shortest notes: %d events", (int) v.size());
    for (size_t i = 0; i + 1 < v.size(); i += 2) CHECK (v[i + 1].t - v[i].t == 48, "1 ms minimum: %lld", v[i + 1].t - v[i].t);
}

// ------------------------------------------------------------------------------------------------ logic

static void testLogic()
{
    // Truth tables, typed in: inputs 00, 01, 10, 11.
    const bool AND[4] = { 0, 0, 0, 1 }, OR[4] = { 0, 1, 1, 1 }, XOR[4] = { 0, 1, 1, 0 };
    int in[kNumInputs] = { kSrcClock1, kSrcClock2, kSrcClock3, kSrcClock4, kSrcClock5, kSrcClock6, kSrcClock7 };
    const Wiring w = resolve (in);
    for (unsigned bits = 0; bits < 128; ++bits)
    {
        const unsigned g = evaluate (w, bits, 0);
        auto b = [&] (int i) { return (int) ((bits >> i) & 1u); };
        auto o = [&] (int i) { return ((g >> i) & 1u) != 0; };
        const int a = b (0) * 2 + b (1), r = b (2) * 2 + b (3), x = b (4) * 2 + b (5);
        CHECK (o (kAnd) == AND[a] && o (kNand) != AND[a], "AND/NAND %u", bits);
        CHECK (o (kOr) == OR[r] && o (kNor) != OR[r], "OR/NOR %u", bits);
        CHECK (o (kXor) == XOR[x] && o (kXnor) != XOR[x], "XOR/XNOR %u", bits);
        CHECK (o (kNot) == (b (6) == 0), "NOT %u", bits);
    }
    // One patched source flows down the chain: AND = s, NAND = not s, OR = not s, NOR = s, XOR = s, XNOR = not s, NOT = not s.
    Settings def;
    const Wiring d = resolve (def.input);
    for (unsigned s = 0; s < 2; ++s)
    {
        const unsigned g = evaluate (d, s << 4, 0);            // clock 5 into AND A
        const bool want[7] = { s != 0, s == 0, s == 0, s != 0, s != 0, s == 0, s == 0 };
        for (int i = 0; i < 7; ++i) CHECK (((g >> i) & 1u) == (unsigned) want[i], "chain: source %u, %s", s, gateName (i));
    }
    // Nothing patched at all: the unused AND leaves NAND high, which holds OR high.
    int none[kNumInputs] = { kSrcEmpty, kSrcNormal, kSrcNormal, kSrcEmpty, kSrcEmpty, kSrcNormal, kSrcNormal };
    unsigned g = evaluate (resolve (none), 0, 0);
    CHECK ((g >> kNand & 1u) && (g >> kOr & 1u) && ! (g >> kNor & 1u) && ! (g >> kXor & 1u) && (g >> kNot & 1u), "empty module: %u", g);
    none[kInOrA] = kSrcEmpty;
    CHECK (! (evaluate (resolve (none), 0, 0) >> kOr & 1u), "Empty into OR A frees OR");
    // Each normal alone.
    {
        int n[kNumInputs] = { kSrcClock1, kSrcNormal, kSrcNormal, kSrcClock2, kSrcClock3, kSrcNormal, kSrcNormal };
        const Wiring wn = resolve (n);
        CHECK (wn.source[kInAndB] == kSrcClock1 && wn.source[kInOrA] == kSrcNand && wn.source[kInXorB] == kSrcNor && wn.source[kInNot] == kSrcXor, "the four normals");
        int p[kNumInputs] = { kSrcClock1, kSrcClock4, kSrcClock5, kSrcClock2, kSrcClock3, kSrcClock6, kSrcClock7 };
        const Wiring wp = resolve (p);
        for (int i = 0; i < kNumInputs; ++i) CHECK (wp.source[i] == p[i] && ! wp.normal[i] && ! wp.loop[i], "patching breaks the normal (input %d)", i);
    }
    // Loops are refused, and marked on the choice that would close them.
    {
        int self[kNumInputs] = { kSrcAnd, kSrcNormal, kSrcEmpty, kSrcEmpty, kSrcEmpty, kSrcEmpty, kSrcEmpty };
        Wiring ws = resolve (self);
        CHECK (ws.loop[kInAndA] && ws.source[kInAndA] == kSrcEmpty && ws.source[kInAndB] == kSrcEmpty, "AND into itself");
        int round[kNumInputs] = { kSrcXor, kSrcNormal, kSrcNormal, kSrcEmpty, kSrcEmpty, kSrcNormal, kSrcNormal };
        ws = resolve (round);
        CHECK (ws.loop[kInAndA] && ws.source[kInOrA] == kSrcNand && ws.source[kInXorB] == kSrcNor, "XOR back into AND: the choice gives way, not the normals");
        round[kInOrA] = kSrcClock1;
        ws = resolve (round);
        CHECK (! ws.loop[kInAndA] && ws.source[kInAndA] == kSrcXor, "no loop once the chain is cut");
        round[kInOrB] = kSrcXor;
        ws = resolve (round);
        CHECK (ws.loop[kInOrB] && ws.source[kInOrB] == kSrcEmpty, "XOR into OR B loops through NOR's normal");
        round[kInXorB] = kSrcClock2;
        ws = resolve (round);
        CHECK (! ws.loop[kInOrB] && ws.source[kInOrB] == kSrcXor, "and is allowed once XOR B is patched away");
    }
    // Every wiring of gate outputs to inputs: what is left never loops, and every output obeys its own inputs.
    long long wirings = 0, bad = 0, refused = 0;
    int idx[kNumInputs] = {};
    auto options = [] (int i) { return inputHasNormal (i) ? 9 : 8; };
    auto source = [] (int i, int k)
    {
        if (inputHasNormal (i)) return k == 0 ? (int) kSrcNormal : k == 1 ? (int) kSrcEmpty : kSrcAnd + k - 2;
        return k == 0 ? (int) kSrcEmpty : kSrcAnd + k - 1;
    };
    for (;;)
    {
        int c[kNumInputs];
        for (int i = 0; i < kNumInputs; ++i) c[i] = source (i, idx[i]);
        const Wiring wr = resolve (c);
        ++wirings;
        // no loop: groups in wr.order, each reading only earlier ones
        int place[4] = { -1, -1, -1, -1 };
        for (int n = 0; n < 4; ++n) if (wr.order[n] >= 0 && wr.order[n] < 4) place[wr.order[n]] = n;
        bool ok = place[0] >= 0 && place[1] >= 0 && place[2] >= 0 && place[3] >= 0;
        for (int i = 0; i < kNumInputs && ok; ++i)
        {
            const int from = sourceGroup (wr.source[i]);
            if (from >= 0 && place[from] >= place[inputGroup (i)]) ok = false;
            if (wr.loop[i]) { ++refused; if (wr.source[i] != kSrcEmpty) ok = false; }
            else if (! wr.normal[i] && wr.source[i] != c[i]) ok = false;
        }
        if (ok)
        {   // a settled state: recomputing any gate from the final outputs changes nothing
            const unsigned out = evaluate (wr, 0, 0);
            auto v = [&] (int i) { return sourceValue (wr.source[i], 0, 0, out); };
            ok = ((out >> kAnd & 1u) != 0) == (v (0) && v (1)) && ((out >> kOr & 1u) != 0) == (v (2) || v (3))
              && ((out >> kXor & 1u) != 0) == (v (4) != v (5)) && ((out >> kNot & 1u) != 0) == (! v (6));
        }
        bad += ok ? 0 : 1;
        int i = 0;
        while (i < kNumInputs && ++idx[i] == options (i)) idx[i++] = 0;
        if (i == kNumInputs) break;
    }
    CHECK (wirings == 3359232 && bad == 0 && refused > 0, "%lld wirings, %lld bad", wirings, bad);
    std::printf ("logic: %lld gate-to-gate wirings checked, %lld looping choices refused\n", wirings, refused);

    // Through the engine: every input source and gate output against a plain tick-by-tick walk.
    std::mt19937 rng (11);
    for (int round = 0; round < 300; ++round)
    {
        Sim sim;
        for (int i = 0; i < kNumInputs; ++i)
        {
            const int pick = (int) (rng() % 16);
            sim.s.input[i] = pick == 0 && inputHasNormal (i) ? kSrcNormal : pick < 2 ? kSrcEmpty : pick < 10 ? kSrcClock1 + (pick - 2) % 7 : kSrcAnd + (int) (rng() % 7);
        }
        sim.s.spread = (int) (rng() % 9) - 4;
        sim.s.probability = round % 3 == 0 ? (int) (rng() % 199) - 99 : 0;
        sim.s.pulseWidth = round % 2 == 0 ? 50 : 10 + (int) (rng() % 81);
        for (int i = 0; i < kNumOutputs; ++i) { sim.s.out[i].on = i >= kNumClocks; sim.s.out[i].note = 60 + i; }
        sim.bpm = 100.0;
        sim.runBeats (12.0, 1 + (int) (rng() % 700));
        // the plain walk
        const Wiring wr = resolve (sim.s.input);
        auto gatesAt = [&] (long long t)
        {
            unsigned c = 0;
            for (int k = 0; k < 7; ++k) if (clockHigh (clockVoice (sim.s, k), k, t, 0)) c |= 1u << k;
            return evaluate (wr, c, 0);
        };
        const double perSample = 100.0 / 60.0 / 48000.0;
        std::vector<std::pair<long long, int>> want, got;
        unsigned before = gatesAt (-1);
        long long lastStart[7]; for (auto& x : lastStart) x = -1000000;
        for (long long t = 0; ; t += 1)
        {
            const long long at = (long long) std::ceil ((double) t / kTicksPerBeat / perSample - 1e-4);
            if (at >= sim.now) break;
            const unsigned g = gatesAt (t);
            for (int k = 0; k < 7; ++k)
                if ((g >> k & 1u) && ! (before >> k & 1u) && at - lastStart[k] >= 240) { want.push_back ({ at, 67 + k }); lastStart[k] = at; }
            before = g;
        }
        for (auto& e : sim.r.ev) if (e.on) got.push_back ({ e.t, e.note });
        std::sort (want.begin(), want.end()); std::sort (got.begin(), got.end());
        CHECK (want == got, "round %d: %d gate notes, wanted %d", round, (int) got.size(), (int) want.size());
        sim.end();
        CHECK (sim.r.held() == 0 && sim.r.errors == 0, "round %d: balanced", round);
    }
}

// ------------------------------------------------------------------------------------------------ block sizes, start points

static void randomSettings (Settings& s, std::mt19937& rng, bool manyNotes)
{
    s.spread = (int) (rng() % 9) - 4;
    s.probability = rng() % 2 ? (int) (rng() % 199) - 99 : 0;
    s.pulseWidth = 1 + (int) (rng() % 99);
    s.pattern = 1 + (int) (rng() % 999);
    s.resetEvery = rng() % 3 == 0 ? (int) (rng() % 5) : 0;
    for (int i = 0; i < kNumInputs; ++i)
        s.input[i] = inputHasNormal (i) && rng() % 2 ? kSrcNormal : rng() % 4 == 0 ? kSrcAnd + (int) (rng() % 7) : kSrcClock1 + (int) (rng() % 7);
    for (int i = 0; i < kNumOutputs; ++i)
    {
        s.out[i].on = manyNotes || rng() % 2;
        s.out[i].note = 36 + (int) (rng() % (manyNotes ? 8 : 40));
        s.out[i].channel = 1 + (int) (rng() % 2);
        s.out[i].velocity = 1 + (int) (rng() % 127);
        s.out[i].length = rng() % 2 ? kLenGate : (int) (rng() % kNumLengths);
    }
    for (auto& l : s.lock)
    {
        l.on = rng() % 5 == 0; l.spread = (int) (rng() % 9) - 4; l.probability = (int) (rng() % 201) - 100; l.pattern = 1 + (int) (rng() % 999);
    }
    s.mode = (int) (rng() % 3);
}

static void testBlockSizes()
{
    long long compared = 0;
    int settingsRound = 0;
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
        for (int round = 0; round < 6; ++round, ++settingsRound)
        {
            std::mt19937 rng (100u + (unsigned) settingsRound);
            Settings s;
            if (round > 0) randomSettings (s, rng, round % 2 == 0);
            const double bpm = round == 0 ? 120.0 : 47.0 + (double) (rng() % 2000) / 10.0;
            const double from = round < 2 ? 0.0 : (double) (rng() % 64);
            const long long total = (long long) (sr * 3.0);
            auto go = [&] (int size)
            {
                Sim sim (sr); sim.s = s; sim.bpm = bpm; sim.locate (from);
                std::mt19937 sizes (7);
                if (size > 0) sim.runSamples (total, size);
                else while (sim.now < total) sim.block ((int) std::min<long long> (total - sim.now, 1 + (long long) (sizes() % 8192)));
                CHECK (sim.r.errors == 0 && sim.r.orderErrors == 0, "block %d: %lld errors, %lld out of order", size, sim.r.errors, sim.r.orderErrors);
                return sim.r.ev;
            };
            const auto reference = go (512);
            CHECK (round != 0 || reference.size() > 20, "something plays");
            for (int size : { 1, 2, 3, 7, 16, 31, 64, 127, 256, 441, 1024, 2048, 4095, 4096, 8191, 8192, 0 })
            {
                const auto v = go (size);
                std::string why;
                CHECK (same (v, reference, why), "%.0f Hz, setting %d, block %d: %s", sr, settingsRound, size, why.c_str());
                compared += (long long) v.size();
            }
        }
    std::printf ("block sizes: %lld events compared sample for sample (blocks 1 to 8192, 44.1 to 96 kHz)\n", compared);
}

static void testStartPoints()
{
    // Starting at bar 1, from the middle of the song, after a relocation and inside a cycle gives the same notes.
    for (int round = 0; round < 40; ++round)
    {
        std::mt19937 rng (500u + (unsigned) round);
        Settings s;
        if (round > 0) randomSettings (s, rng, false);
        for (auto& o : s.out) o.length = kLenGate;
        const long long beat = 24000;
        Sim all; all.s = s; all.runBeats (48.0, 480);
        auto onsBetween = [&] (const std::vector<Ev>& v, long long a, long long b, long long shift)
        {
            std::vector<Ev> r;
            for (auto& e : v) if (e.on && e.t >= a && e.t < b) { Ev x = e; x.t -= shift; r.push_back (x); }
            std::stable_sort (r.begin(), r.end(), [] (const Ev& p, const Ev& q) { return p.t != q.t ? p.t < q.t : p.note != q.note ? p.note < q.note : p.ch < q.ch; });
            return r;
        };
        const int startBeat = 4 * (1 + (int) (rng() % 8));
        Sim mid; mid.s = s; mid.locate (startBeat); mid.runBeats (8.0, 333);
        const auto want = onsBetween (all.r.ev, startBeat * beat, (startBeat + 8) * beat, startBeat * beat);
        std::string why;
        CHECK (same (onsBetween (mid.r.ev, 0, 8 * beat, 0), want, why), "round %d, start at beat %d: %s", round, startBeat, why.c_str());

        // after a relocation while playing
        Sim jump; jump.s = s; jump.runBeats (3.3, 256);
        const long long at = jump.now; jump.locate (startBeat); jump.runBeats (8.0, 256);
        CHECK (same (onsBetween (jump.r.ev, at, at + 8 * beat, at), want, why), "round %d, relocated to beat %d: %s", round, startBeat, why.c_str());

        // a cycle, both ways a host may do it: every lap equals the straight pass
        for (int style = 0; style < 2; ++style)
            for (int size : { 480, 511, 4096 })
            {
                Sim cyc; cyc.s = s; cyc.looping = true; cyc.cycleStyle = style; cyc.loopStart = startBeat; cyc.loopEnd = startBeat + 4; cyc.locate (startBeat);
                cyc.runSamples (3 * 4 * beat, size);
                const auto lapWant = onsBetween (all.r.ev, startBeat * beat, (startBeat + 4) * beat, startBeat * beat);
                for (int lap = 0; lap < 3; ++lap)
                    CHECK (same (onsBetween (cyc.r.ev, lap * 4 * beat, (lap + 1) * 4 * beat, lap * 4 * beat), lapWant, why),
                           "round %d, cycle (host style %d, block %d) lap %d: %s", round, style, size, lap, why.c_str());
                cyc.end();
                CHECK (cyc.r.held() == 0 && cyc.r.errors == 0 && cyc.r.orderErrors == 0, "cycle balanced: %d held, %lld errors, %lld order", cyc.r.held(), cyc.r.errors, cyc.r.orderErrors);
            }
    }
    // A cycle whose end falls between samples, at awkward tempos: the downbeat is never lost and never doubled.
    std::mt19937 rng (9);
    for (int round = 0; round < 200; ++round)
    {
        Sim c; c.bpm = 60.0 + (double) (rng() % 20000) / 100.0; c.looping = true; c.cycleStyle = (int) (rng() % 2);
        c.loopStart = 8.0; c.loopEnd = 10.0; c.locate (8.0);
        const double perBeat = 60.0 / c.bpm * c.sr;
        const int laps = 6;
        c.runSamples ((long long) (laps * 2 * perBeat) - 50, 1 + (int) (rng() % 4096));
        const auto kick = ons (c.r.ev, 36);
        CHECK ((int) kick.size() == laps * 2, "%.2f BPM, style %d: %d kicks in %d laps of 2 beats", c.bpm, c.cycleStyle, (int) kick.size(), laps);
        for (size_t i = 0; i < kick.size(); ++i)
            CHECK (std::fabs ((double) kick[i].t - (double) i * perBeat) <= 2.0, "kick %d at %lld, near %.1f", (int) i, kick[i].t, (double) i * perBeat);
    }
    // A host that jumps back at a block boundary without saying where its cycle is.
    {
        Sim j; j.runBeats (4.0, 512); const long long at = j.now; j.locate (0.0); j.runBeats (4.0, 512);
        const auto kick = ons (j.r.ev, 36);
        CHECK (kick.size() == 8 && kick[4].t == at, "jump back: %d kicks", (int) kick.size());
    }
    // Count-in: the grid carries on before bar 1.
    {
        Sim c; c.locate (-4.0); c.runBeats (8.0, 512);
        const auto kick = ons (c.r.ev, 36), snare = ons (c.r.ev, 38);
        CHECK (kick.size() == 8 && snare.size() == 4, "count-in: %d kicks, %d snares", (int) kick.size(), (int) snare.size());
        for (size_t i = 0; i < kick.size(); ++i) CHECK (kick[i].t == (long long) i * 24000, "count-in kick %d", (int) i);
        for (size_t i = 0; i < snare.size(); ++i) CHECK (snare[i].t == (long long) (2 * i + 1) * 24000, "count-in snare %d", (int) i);
    }
}

static void testTempoAndDrift()
{
    // Tempo changes, block by block: every kick lands on the sample where the song reaches the beat.
    std::mt19937 rng (21);
    for (int round = 0; round < 40; ++round)
    {
        Sim sim;
        std::vector<long long> wanted;
        double nextBeat = 0.0;
        while (sim.now < 48000 * 20)
        {
            if (rng() % 8 == 0) sim.tempo (50.0 + (double) (rng() % 2000) / 10.0);
            const int n = 1 + (int) (rng() % 2048);
            const double a = sim.beatsAt (sim.now), per = sim.bpm / 60.0 / sim.sr;
            while (std::ceil ((nextBeat - a) / per - 1e-4) < n) { wanted.push_back (sim.now + (long long) std::max (0.0, std::ceil ((nextBeat - a) / per - 1e-4))); nextBeat += 1.0; }
            sim.block (n);
        }
        const auto kick = ons (sim.r.ev, 36);
        CHECK (kick.size() == wanted.size(), "tempo changes: %d kicks, %d beats", (int) kick.size(), (int) wanted.size());
        for (size_t i = 0; i < std::min (kick.size(), wanted.size()); ++i)
            CHECK (std::llabs (kick[i].t - wanted[i]) <= 1, "round %d beat %d: %lld, wanted %lld", round, (int) i, kick[i].t, wanted[i]);
        sim.end();
        CHECK (sim.r.held() == 0 && sim.r.errors == 0, "tempo changes: balanced");
    }
    // Three hours at an awkward tempo: the last note is still on its exact sample.
    for (int internal = 0; internal < 2; ++internal)
    {
        Sim sim; sim.bpm = 123.456; sim.r.keep = false;
        if (internal) { sim.s.tempoSource = kFromInternal; sim.s.tempo = 123.456; }
        for (auto& o : sim.s.out) o.on = false;
        sim.s.out[3].on = true; sim.s.out[3].note = 60;
        const double perBeat = 60.0 / 123.456 * 48000.0;
        const long long beats = (long long) (3.0 * 3600.0 * 48000.0 / perBeat);
        sim.runSamples ((long long) ((double) (beats - 3) * perBeat), 512);
        sim.r.keep = true;
        sim.runSamples ((long long) (3.0 * perBeat) + 100, 512);
        const auto v = ons (sim.r.ev, 60);
        CHECK (! v.empty(), "late notes");
        if (! v.empty())
        {
            const long long want = (long long) std::ceil ((double) beats * perBeat - 1e-4);
            CHECK (std::llabs (v.back().t - want) <= 1, "%s: after three hours the note is at %lld, wanted %lld", internal ? "internal" : "Logic", v.back().t, want);
            std::printf ("drift after 3 hours (%s clock): %lld samples\n", internal ? "internal" : "Logic", v.back().t - want);
        }
    }
}

// ------------------------------------------------------------------------------------------------ Reset

static void testReset()
{
    auto kicksAt = [] (Sim& s) { std::vector<long long> r; for (auto& e : ons (s.r.ev, 60)) r.push_back (e.t); return r; };
    {   // a press in the middle of beat 2 restarts a whole-note clock on beat 3
        Sim s; for (auto& o : s.s.out) o.on = false; s.s.out[5].on = true; s.s.out[5].note = 60;      // 1/1: every 4 beats
        s.runBeats (1.5, 480); s.s.resetCount++; s.runBeats (10.0, 480);
        const auto v = kicksAt (s);
        CHECK ((v == std::vector<long long> { 0, 48000, 144000, 240000 }), "reset: %d notes, second at %lld", (int) v.size(), v.size() > 1 ? v[1] : -1);
        s.stop(); s.block (64); s.locate (0.0); s.r.ev.clear(); const long long at = s.now; s.start(); s.runBeats (8.0, 480);
        const auto w = kicksAt (s);
        CHECK (w.size() == 2 && w[0] == at && w[1] == at + 96000, "stop locks back to the bars");
    }
    {   // pressed while stopped: nothing to restart
        Sim s; for (auto& o : s.s.out) o.on = false; s.s.out[5].on = true; s.s.out[5].note = 60;
        s.stop(); s.block (64); s.s.resetCount++; s.block (64); s.locate (0.0); s.start(); const long long at = s.now; s.runBeats (8.0, 480);
        const auto v = kicksAt (s);
        CHECK (v.size() == 2 && v[0] == at && v[1] == at + 96000, "reset while stopped");
    }
    // Reset every N bars: a 3/1 clock (12 beats) starts again at every N bars, and the same on every start point.
    for (int every = 1; every < kNumResetChoices; ++every)
    {
        const int bars = kResetBars[every];
        Sim s; s.s.spread = 3; s.s.resetEvery = every;
        for (auto& o : s.s.out) o.on = false;
        s.s.out[6].on = true; s.s.out[6].note = 60;                  // 3/1
        s.runBeats (96.0, 1000);
        std::vector<long long> want;
        for (int b = 0; b < 96; b += bars * 4)
            for (int k = 0; k < bars * 4; k += 12) want.push_back ((long long) (b + k) * 24000);
        CHECK (kicksAt (s) == want, "reset every %d bars: %d notes, wanted %d", bars, (int) kicksAt (s).size(), (int) want.size());
        Sim mid; mid.s = s.s; mid.locate (32.0); mid.runBeats (32.0, 700);
        std::vector<long long> sub;
        for (long long t : want) if (t >= 32 * 24000 && t < 64 * 24000) sub.push_back (t - 32 * 24000);
        CHECK (kicksAt (mid) == sub, "reset every %d bars from bar 9", bars);
        s.end(); CHECK (s.r.held() == 0 && s.r.errors == 0, "balanced");
    }
    {   // 3/4 time: one bar is three beats
        Sim s; s.sigNum = 3; s.s.resetEvery = 1; for (auto& o : s.s.out) o.on = false; s.s.out[5].on = true; s.s.out[5].note = 60;
        s.runBeats (9.0, 512);
        CHECK ((kicksAt (s) == std::vector<long long> { 0, 72000, 144000 }), "3/4: reset every bar");
    }
    {   // a coin toss repeats with the reset
        Sim s; s.s.probability = -50; s.s.resetEvery = 2; s.s.spread = 1;
        for (int i = 0; i < kNumOutputs; ++i) { s.s.out[i].on = true; s.s.out[i].note = 40 + i; }
        s.runBeats (32.0, 512);
        auto cut = [&] (long long a) { std::vector<std::pair<long long, int>> r; for (auto& e : s.r.ev) if (e.on && e.t >= a && e.t < a + 8 * 24000) r.push_back ({ e.t - a, e.note }); std::sort (r.begin(), r.end()); return r; };
        CHECK (cut (0) == cut (8 * 24000) && cut (0) == cut (16 * 24000) && ! cut (0).empty(), "reset every 2 bars repeats the same two bars");
    }
}

// ------------------------------------------------------------------------------------------------ locks

static void testLocks()
{
    Settings s;
    s.spread = 0; s.probability = 0; s.pattern = 1;
    for (int i = 0; i < kNumClocks; ++i) s.lock[i] = { i % 2 == 0, 4, 38, 9 };
    for (int mode : { (int) kLockProgram, (int) kRegular, (int) kLive })
    {
        s.mode = mode;
        for (int spread = -4; spread <= 4; ++spread)
        {
            s.spread = spread;
            for (int i = 0; i < kNumClocks; ++i)
            {
                const ClockVoice v = clockVoice (s, i);
                const bool held = i % 2 == 0 && mode != kLive;
                CHECK (v.locked == held && v.division == spreadDivision (held ? 4 : spread, i) && v.probability == (held ? 38 : 0)
                       && v.pattern == (held ? 9 : 1), "mode %d spread %d output %d", mode, spread, i + 1);
                s.pulseWidth = 20;
                CHECK (clockVoice (s, i).width == clockVoice (s, i).period / 5, "pulse width is not locked");
                s.pulseWidth = 50;
            }
        }
    }
    // Through the engine: a locked output keeps its note value while Spread and Probability move.
    Sim sim; sim.s.out[3].on = true; sim.s.lock[3] = { true, 0, 0, 1 };      // clock 4 locked to quarters
    sim.runBeats (4.0, 512); sim.s.spread = -4; sim.s.probability = 100; sim.runBeats (4.0, 512); sim.s.spread = 4; sim.runBeats (4.0, 512);
    const auto kick = ons (sim.r.ev, 36);
    CHECK (kick.size() == 12, "locked kick keeps going: %d", (int) kick.size());
    sim.s.mode = kLive; sim.s.spread = 0; sim.runBeats (4.0, 512);
    CHECK (ons (sim.r.ev, 36).size() == 12, "Live ignores the lock: Probability at the end is silent");
}

// ------------------------------------------------------------------------------------------------ internal clock

static void testInternal()
{
    {   // With Logic: only while Logic plays, at its own tempo, standing on the song's time
        Sim s; s.s.tempoSource = kFromInternal; s.s.tempo = 90.0; s.stop(); s.block (512); s.block (512);
        CHECK (s.r.ev.empty(), "With Logic: silent while stopped");
        s.start(); const long long at = s.now; s.runBeats (8.0, 512);
        const auto kick = ons (s.r.ev, 36);
        const double perBeat = 60.0 / 90.0 * 48000.0;
        CHECK (kick.size() >= 5, "plays");
        for (size_t i = 0; i < kick.size(); ++i) CHECK (std::llabs (kick[i].t - at - (long long) std::ceil ((double) i * perBeat - 1e-4)) <= 1, "internal kick %d at %lld", (int) i, kick[i].t - at);
        s.stop(); s.block (512);
        CHECK (s.r.held() == 0, "stop ends the notes");
    }
    {   // two passes from the same place are the same, whatever Logic's tempo
        auto pass = [] (double hostBpm) {
            Sim s; s.bpm = hostBpm; s.s.tempoSource = kFromInternal; s.s.tempo = 100.0; s.s.probability = -40;
            s.locate (hostBpm / 60.0 * 10.0);           // 10 seconds into the song
            s.runSamples (48000 * 5, 512); return s.r.ev; };
        std::string why;
        CHECK (same (pass (120.0), pass (120.0), why) && same (pass (120.0), pass (80.0), why), "internal clock follows song time: %s", why.c_str());
    }
    {   // Free: keeps running while Logic is stopped, locks back when Logic starts
        Sim s; s.s.tempoSource = kFromInternal; s.s.run = kFree; s.s.tempo = 120.0; s.stop();
        s.runSamples (48000 * 4, 512);
        CHECK (ons (s.r.ev, 36).size() == 8, "Free, stopped: %d kicks in 4 s", (int) ons (s.r.ev, 36).size());
        s.locate (0.0); s.start(); s.r.ev.clear(); const long long at = s.now; s.runBeats (4.0, 512);
        auto kick = ons (s.r.ev, 36);
        CHECK (kick.size() == 4 && kick[0].t == at, "Logic starts: back on the downbeat");
        s.runBeats (0.25, 512); s.stop(); s.r.ev.clear(); const long long stopAt = s.now; s.runSamples (48000 * 2, 512);
        CHECK (! s.r.ev.empty() && ! s.r.ev[0].on && s.r.ev[0].t == stopAt, "Logic stops: sounding notes end at once");
        CHECK (ons (s.r.ev, 36).size() >= 3, "and the clock carries on");
        s.s.run = kWithLogic; s.block (512);
        CHECK (s.r.held() == 0 && s.r.errors == 0 && s.r.orderErrors == 0, "Free switched off while stopped: silent, balanced (%d held)", s.r.held());
    }
    {   // a tapped tempo is reached over about a beat, without a jump
        Sim s; s.s.tempoSource = kFromInternal; s.s.tempo = 120.0; s.runSamples (48000 * 2, 64);
        s.s.tempo = 60.0; s.s.tapCount++; const long long at = s.now;
        double lastTempo = 120.0; bool monotonic = true; long long reached = -1;
        while (s.now < at + 48000 * 4) { s.block (64); const double t = s.e.currentTempo(); if (t > lastTempo + 1e-9) monotonic = false; lastTempo = t; if (reached < 0 && t <= 60.0 + 1e-9) reached = s.now - at; }
        CHECK (monotonic && reached > 24000 && reached < 72000, "tap glides: reached after %lld samples", reached);
        const auto kick = ons (s.r.ev, 36);
        long long prev = 0; bool even = true;
        for (auto& k : kick) { if (prev > 0 && (k.t - prev < 23990 || k.t - prev > 48010)) even = false; prev = k.t; }
        CHECK (even, "no doubled or missing beats while gliding");
        CHECK (s.r.errors == 0, "balanced");
    }
    {   // turning the Tempo knob takes effect at once, with no restart
        Sim s; s.s.tempoSource = kFromInternal; s.runSamples (48000, 480); const size_t before = ons (s.r.ev, 36).size();
        for (int i = 0; i < 200; ++i) { s.s.tempo = 120.0 + i * 0.1; s.block (480); }
        CHECK (ons (s.r.ev, 36).size() >= before + 4 && ons (s.r.ev, 36).size() <= before + 6 && s.r.errors == 0, "tempo knob: %d kicks", (int) ons (s.r.ev, 36).size());
    }
}

static void testTap()
{
    TapTempo t;
    CHECK (t.tap (1000.0) == 0.0, "one tap is no tempo");
    CHECK (std::fabs (t.tap (1500.0) - 120.0) < 1e-9, "two taps half a second apart");
    CHECK (t.tap (1600.0) == 0.0, "a bounce is ignored");
    CHECK (std::fabs (t.tap (2000.0) - 120.0) < 1e-9, "and does not disturb the count");
    CHECK (t.tap (9000.0) == 0.0, "a long pause starts again");
    CHECK (std::fabs (t.tap (10000.0) - 60.0) < 1e-9, "one second");
    double v = 0.0, at = 20000.0;
    t.clear();
    for (double gap : { 0.0, 900.0, 500.0, 500.0, 500.0, 500.0 }) { at += gap; v = t.tap (at); }
    CHECK (std::fabs (v - 120.0) < 1e-9, "only the last four gaps count: %.2f", v);
    t.clear(); t.tap (0.0);
    CHECK (std::fabs (t.tap (200.0) - 300.0) < 1e-9, "fastest");
    t.clear(); t.tap (0.0);
    CHECK (std::fabs (t.tap (2000.0) - 30.0) < 1e-9, "slowest");
}

// ------------------------------------------------------------------------------------------------ stuck notes

static void testStuck()
{
    auto longNotes = [] (Sim& s) {   // something sounding most of the time on two channels
        s.s.out[kNumClocks + kNot].channel = 2; s.runBeats (1.1, 256); CHECK (s.r.held() > 0, "something sounds (%d)", s.r.held()); };
    {   // stop
        Sim s; longNotes (s); s.stop(); s.r.ev.clear(); const long long at = s.now; s.block (256);
        CHECK (s.r.held() == 0 && ! s.r.ev.empty() && s.r.ev[0].t == at, "stop: ends at the start of the first stopped block");
    }
    {   // relocate
        Sim s; longNotes (s); s.locate (40.1); s.r.ev.clear(); const long long at = s.now; s.block (256);
        CHECK (! s.r.ev.empty() && ! s.r.ev[0].on && s.r.ev[0].t == at && s.r.errors == 0, "relocate: old notes end first");
        s.end(); CHECK (s.r.held() == 0 && s.r.errors == 0, "relocate balanced");
    }
    {   // bypass / reset / new audio set-up: stop()
        Sim s; longNotes (s); s.r.blockStart = s.now; s.r.blockSize = 1; s.r.lastOffset = 0; s.e.stop (0, s.r);
        CHECK (s.r.held() == 0 && s.e.soundingCount() == 0, "bypass: all ended");
        s.runBeats (4.0, 256); s.end(); CHECK (s.r.held() == 0 && s.r.errors == 0, "and it plays again afterwards");
    }
    {   // All Notes Off on one channel, in the middle of a block
        Sim s; longNotes (s);
        const int held = s.r.held(); const int on2 = s.r.sounding[2][38];
        s.r.ev.clear(); InputEvent e { 100, 2 }; const long long at = s.now; s.block (256, &e, 1);
        CHECK (on2 == 1 && s.r.sounding[2][38] == 0 && s.r.held() == held - on2, "ANO on channel 2 ends channel 2 only");
        CHECK (! s.r.ev.empty() && s.r.ev[0].t == at + 100 && ! s.r.ev[0].on, "at its own sample");
        s.end(); CHECK (s.r.held() == 0 && s.r.errors == 0, "balanced");
    }
    // note, channel, on/off changed while sounding: the old note ends at once
    for (int what = 0; what < 3; ++what)
    {
        Sim s; longNotes (s);
        const int snare = kNumClocks + kNot;
        CHECK (s.r.sounding[2][38] == 1, "snare sounding");
        if (what == 0) s.s.out[snare].note = 50;
        if (what == 1) s.s.out[snare].channel = 5;
        if (what == 2) s.s.out[snare].on = false;
        s.r.ev.clear(); const long long at = s.now; s.block (64);
        CHECK (s.r.sounding[2][38] == 0 && ! s.r.ev.empty() && ! s.r.ev[0].on && s.r.ev[0].t == at, "change %d: old note ended", what);
        s.end(); CHECK (s.r.held() == 0 && s.r.errors == 0, "balanced");
    }
    {   // a gate that becomes low because the patching changed lets its note go
        Sim s; longNotes (s); s.s.input[kInNot] = kSrcNand; s.s.input[kInAndA] = kSrcEmpty; s.block (64);
        CHECK (s.r.sounding[2][38] == 0, "patch change: NOT goes low, its note ends");
        s.end(); CHECK (s.r.held() == 0, "balanced");
    }
    {   // two outputs on one note: a new hit retriggers, the last holder ends it
        Sim s; for (auto& o : s.s.out) o.on = false;
        s.s.out[3] = { true, 60, 1, 100, kLenGate }; s.s.out[4] = { true, 60, 1, 50, kLenGate };   // quarters and halves
        s.s.pulseWidth = 75;
        s.runBeats (8.0, 512); s.end();
        CHECK (s.r.held() == 0 && s.r.errors == 0 && s.r.orderErrors == 0, "shared note balanced (%lld errors)", s.r.errors);
        const auto v = of (s.r.ev, 60);
        CHECK (v.size() >= 4 && v[0].on && v[0].t == 0 && ! v[1].on && v[1].t == 24000 && v[2].on && v[2].t == 24000 && ! v[3].on && v[3].t == 42000,
               "both on at 0 make one note, held past the first one's fall; a new hit at beat 1 retriggers; the last holder ends it at 1.75: %s", v.size() > 3 ? show (v[3]).c_str() : "-");
    }
    // everything changing at random, in every way: never a stray off, never a doubled on, nothing left at the end
    long long blocks = 0, notes = 0, errs = 0, order = 0, left = 0;
    for (int seed = 0; seed < 60; ++seed)
    {
        std::mt19937 rng (3000u + (unsigned) seed);
        Sim s (seed % 2 ? 44100.0 : 96000.0); s.r.keep = false;
        for (int i = 0; i < 3000; ++i)
        {
            if (rng() % 4 == 0) randomSettings (s.s, rng, true);
            if (rng() % 10 == 0) s.s.out[rng() % 14].note = 36 + (int) (rng() % 8);
            if (rng() % 20 == 0) s.s.out[rng() % 14].on = rng() % 2 != 0;
            if (rng() % 30 == 0) s.s.out[rng() % 14].channel = 1 + (int) (rng() % 3);
            if (rng() % 25 == 0) s.s.resetCount++;
            if (rng() % 40 == 0) s.s.tapCount++;
            if (rng() % 50 == 0) s.s.tempoSource = (int) (rng() % 3);
            if (rng() % 30 == 0) s.s.run = (int) (rng() % 2);
            if (rng() % 30 == 0) s.s.tempo = 30.0 + (double) (rng() % 2700) / 10.0;
            if (rng() % 20 == 0) { if (s.playing) s.stop(); else s.start(); }
            if (rng() % 40 == 0) s.locate ((double) (rng() % 4000) / 10.0 - 4.0);
            if (rng() % 15 == 0) s.tempo (20.0 + (double) (rng() % 9000) / 10.0);
            if (rng() % 60 == 0) { s.looping = ! s.looping; s.cycleStyle = (int) (rng() % 2); s.loopStart = (double) (rng() % 16); s.loopEnd = s.loopStart + 0.05 + (double) (rng() % 80) / 10.0; }
            if (rng() % 90 == 0) { s.r.blockStart = s.now; s.r.blockSize = 1; s.r.lastOffset = 0; s.e.stop (0, s.r); }
            const int pick = (int) (rng() % 20);
            const int n = pick == 0 ? 0 : pick == 1 ? 1 : pick == 2 ? 8192 : 1 + (int) (rng() % 1500);
            InputEvent in[2];
            int num = 0;
            if (rng() % 30 == 0 && n > 0) { in[0] = { (int) (rng() % (unsigned) n), 1 + (int) (rng() % 3) }; num = 1;
                if (rng() % 2) { in[1] = { in[0].offset + (int) (rng() % (unsigned) (n - in[0].offset)), 1 + (int) (rng() % 3) }; num = 2; } }
            s.block (n, in, num);
            ++blocks;
        }
        s.s.run = kWithLogic; s.end();
        CHECK (s.r.held() == 0 && s.e.soundingCount() == 0, "seed %d: %d notes left", seed, s.r.held());
        CHECK (s.r.ons == s.r.offs, "seed %d: %lld ons, %lld offs", seed, s.r.ons, s.r.offs);
        notes += s.r.ons; errs += s.r.errors; order += s.r.orderErrors; left += s.r.held();
    }
    CHECK (errs == 0 && order == 0, "fuzz: %lld note errors, %lld order errors", errs, order);
    CHECK (notes > 100000, "fuzz made notes: %lld", notes);
    std::printf ("stuck-note fuzz: %lld blocks, %lld notes, %lld errors, %lld left sounding\n", blocks, notes, errs + order, left);
}

// ------------------------------------------------------------------------------------------------ limits

static void testLimits()
{
    // The widest spread at 120 BPM: about 59 clock notes a second across all seven.
    Sim s; s.s.spread = 4; s.r.keep = true;
    for (int i = 0; i < kNumOutputs; ++i) { s.s.out[i].on = i < kNumClocks; s.s.out[i].note = 40 + i; }
    s.runSamples (48000 * 64, 512);
    const double perSecond = (double) s.r.ons / 64.0;
    CHECK (perSecond > 55.0 && perSecond < 63.0, "widest spread: %.1f notes a second", perSecond);
    // Nothing starts more than one note every 5 ms, even at 999 BPM with everything on.
    std::mt19937 rng (5);
    long long worst = 0; double worstRate = 0.0;
    for (int round = 0; round < 30; ++round)
    {
        Sim f; randomSettings (f.s, rng, true); f.s.spread = round % 3 == 0 ? 4 : f.s.spread; f.bpm = round % 2 ? 999.0 : 300.0; f.s.probability = 0;
        for (int i = 0; i < kNumOutputs; ++i) { f.s.out[i].on = true; f.s.out[i].note = 40 + i; f.s.out[i].channel = 1; }
        for (auto& l : f.s.lock) l.on = false;
        f.runSamples (48000 * 4, 777); const long long stopped = f.now; f.end();
        std::map<int, long long> last, onAt;
        for (auto& e : f.r.ev)
        {
            if (e.on) { if (last.count (e.note)) CHECK (e.t - last[e.note] >= 240, "note %d restarts after %lld samples", e.note, e.t - last[e.note]); last[e.note] = e.t; onAt[e.note] = e.t; }
            else if (e.t < stopped) CHECK (e.t - onAt[e.note] >= 48, "note %d lasts %lld samples", e.note, e.t - onAt[e.note]);
        }
        worst = std::max<long long> (worst, f.r.ons); worstRate = std::max (worstRate, (double) f.r.ons / 4.0);
    }
    CHECK (worstRate <= 14 * 200.0, "at most 200 notes a second per output: %.0f total", worstRate);
    // CPU: a block of 512 samples at 48 kHz lasts 10.7 ms; the engine must take a tiny part of that.
    Sim c; c.s.spread = 4; for (int i = 0; i < kNumOutputs; ++i) { c.s.out[i].on = true; c.s.out[i].note = 40 + i; } c.r.keep = false;
    const auto t0 = std::chrono::steady_clock::now();
    c.runSamples (48000 * 600, 512);
    const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
    CHECK (ms < 600000.0 * 0.01, "ten minutes of the busiest setting took %.0f ms", ms);
    std::printf ("limits: widest spread %.1f notes/s at 120 BPM; busiest case seen %.0f notes/s; engine time %.3f %% of real time\n", perSecond, worstRate, ms / 6000.0);
}

int main()
{
    testSpread();
    testProbability();
    testFirstLoad();
    testWidthAndLength();
    testLogic();
    testBlockSizes();
    testStartPoints();
    testTempoAndDrift();
    testReset();
    testLocks();
    testInternal();
    testTap();
    testStuck();
    testLimits();
    std::printf ("engine tests: %lld checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
