// The logic section: AND / NAND, OR / NOR, XOR / XNOR and NOT, with the eãs module's internal normalling.
// Plain C++, no plugin code.

#pragma once

namespace zl
{
    enum Gate  { kAnd, kNand, kOr, kNor, kXor, kXnor, kNot, kNumGates };
    enum Input { kInAndA, kInAndB, kInOrA, kInOrB, kInXorA, kInXorB, kInNot, kNumInputs };

    // What can feed an input.
    enum Source
    {
        kSrcNormal,                                   // the module's own wiring (AND B, OR A, XOR B and NOT only)
        kSrcEmpty,                                    // nothing patched: low
        kSrcClock1, kSrcClock2, kSrcClock3, kSrcClock4, kSrcClock5, kSrcClock6, kSrcClock7,
        kSrcNoteA, kSrcNoteB, kSrcNoteC, kSrcNoteD, kSrcAnyNote,     // incoming MIDI notes (milestone 2)
        kSrcAnd, kSrcNand, kSrcOr, kSrcNor, kSrcXor, kSrcXnor, kSrcNot,
        kNumSources
    };

    const char* gateName (int gate);
    const char* sourceName (int source);
    bool inputHasNormal (int input);
    int  inputGroup (int input);       // 0 AND/NAND, 1 OR/NOR, 2 XOR/XNOR, 3 NOT
    int  sourceGroup (int source);     // the group a gate-output source comes from, or -1

    // The patching with the normals worked out and loops refused.
    struct Wiring
    {
        int  source[kNumInputs];       // what each input reads: never kSrcNormal
        bool normal[kNumInputs];       // the input is on its normal
        bool loop[kNumInputs];         // the choice would feed a gate from itself: it reads Empty
        int  order[4];                 // the groups, each after everything that feeds it
    };

    // choice[i] is a Source. A Normal on an input without one counts as Empty.
    Wiring resolve (const int choice[kNumInputs]);

    // The seven gate outputs (bit = Gate) for the given clock gates (bit 0 = clock 1) and note gates
    // (bit 0..3 = Note A..D, bit 4 = Any Note).
    unsigned evaluate (const Wiring&, unsigned clockBits, unsigned noteBits);

    // The value an input reads, given the outputs.
    bool sourceValue (int source, unsigned clockBits, unsigned noteBits, unsigned gateBits);
}
