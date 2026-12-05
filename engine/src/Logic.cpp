#include <zl/Logic.h>

namespace zl
{
    namespace
    {
        const char* const kGateNames[kNumGates] = { "AND", "NAND", "OR", "NOR", "XOR", "XNOR", "NOT" };
        const char* const kSourceNames[kNumSources] = { "Normal", "Empty", "Clock 1", "Clock 2", "Clock 3", "Clock 4", "Clock 5",
            "Clock 6", "Clock 7", "Note A", "Note B", "Note C", "Note D", "Any Note", "AND", "NAND", "OR", "NOR", "XOR", "XNOR", "NOT" };
    }

    const char* gateName (int g)   { return g >= 0 && g < kNumGates ? kGateNames[g] : ""; }
    const char* sourceName (int s) { return s >= 0 && s < kNumSources ? kSourceNames[s] : ""; }

    bool inputHasNormal (int i) { return i == kInAndB || i == kInOrA || i == kInXorB || i == kInNot; }

    int inputGroup (int i)
    {
        static const int g[kNumInputs] = { 0, 0, 1, 1, 2, 2, 3 };
        return g[i];
    }

    int sourceGroup (int s)
    {
        if (s < kSrcAnd || s > kSrcNot) return -1;
        static const int g[kNumGates] = { 0, 0, 1, 1, 2, 2, 3 };
        return g[s - kSrcAnd];
    }

    Wiring resolve (const int choice[kNumInputs])
    {
        Wiring w {};
        bool feeds[4][4] = {};                         // feeds[a][b]: group a feeds group b
        auto reaches = [&feeds] (int from, int to)
        {
            bool seen[4] = {};
            int stack[16], n = 0;
            stack[n++] = from;
            while (n > 0)
            {
                const int a = stack[--n];
                if (a == to) return true;
                if (seen[a]) continue;
                seen[a] = true;
                for (int b = 0; b < 4; ++b)
                    if (feeds[a][b] && ! seen[b] && n < 16) stack[n++] = b;
            }
            return false;
        };

        int want[kNumInputs];
        for (int i = 0; i < kNumInputs; ++i)
        {
            int s = choice[i];
            if (s < 0 || s >= kNumSources) s = kSrcEmpty;
            w.normal[i] = s == kSrcNormal && inputHasNormal (i);
            if (s == kSrcNormal && ! inputHasNormal (i)) s = kSrcEmpty;
            want[i] = s;
            w.source[i] = kSrcEmpty;
            w.loop[i] = false;
        }

        // The module's own chain first (NAND to OR, NOR to XOR, XOR to NOT): on its own it never loops.
        const int chain[3][2] = { { kInOrA, kSrcNand }, { kInXorB, kSrcNor }, { kInNot, kSrcXor } };
        for (const auto& c : chain)
            if (w.normal[c[0]])
            {
                w.source[c[0]] = c[1];
                feeds[sourceGroup (c[1])][inputGroup (c[0])] = true;
            }

        // Then the chosen patches, top to bottom. One that would close a loop reads Empty.
        for (int i = 0; i < kNumInputs; ++i)
        {
            if (w.normal[i])
            {
                if (i == kInAndB) { w.source[i] = w.source[kInAndA]; w.loop[i] = false; }   // AND A feeds AND B
                continue;
            }
            const int g = sourceGroup (want[i]);
            if (g >= 0)
            {
                const int to = inputGroup (i);
                if (reaches (to, g)) { w.loop[i] = true; continue; }
                feeds[g][to] = true;
            }
            w.source[i] = want[i];
        }

        // Groups in an order where everything that feeds a group comes before it.
        bool done[4] = {};
        for (int n = 0; n < 4; ++n)
            for (int b = 0; b < 4; ++b)
            {
                if (done[b]) continue;
                bool ready = true;
                for (int a = 0; a < 4; ++a)
                    if (feeds[a][b] && ! done[a]) ready = false;
                if (ready) { w.order[n] = b; done[b] = true; break; }
            }
        return w;
    }

    bool sourceValue (int s, unsigned clockBits, unsigned noteBits, unsigned gateBits)
    {
        if (s >= kSrcClock1 && s <= kSrcClock7) return (clockBits >> (s - kSrcClock1) & 1u) != 0;
        if (s >= kSrcNoteA && s <= kSrcAnyNote) return (noteBits >> (s - kSrcNoteA) & 1u) != 0;
        if (s >= kSrcAnd && s <= kSrcNot)       return (gateBits >> (s - kSrcAnd) & 1u) != 0;
        return false;
    }

    unsigned evaluate (const Wiring& w, unsigned clockBits, unsigned noteBits)
    {
        unsigned out = 0;
        auto in = [&] (int i) { return sourceValue (w.source[i], clockBits, noteBits, out); };
        auto set = [&out] (int gate, bool v) { if (v) out |= 1u << gate; };
        for (int n = 0; n < 4; ++n)
            switch (w.order[n])
            {
                case 0: { const bool v = in (kInAndA) && in (kInAndB); set (kAnd, v); set (kNand, ! v); break; }
                case 1: { const bool v = in (kInOrA) || in (kInOrB);   set (kOr, v);  set (kNor, ! v);  break; }
                case 2: { const bool v = in (kInXorA) != in (kInXorB); set (kXor, v); set (kXnor, ! v); break; }
                default:                                               set (kNot, ! in (kInNot));       break;
            }
        return out;
    }
}
