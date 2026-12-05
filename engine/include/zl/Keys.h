// The keys held at the MIDI input, and the record behind Pass On. Plain C++, no plugin code.

#pragma once

namespace zl
{
    // Which keys are down, on which channel (1..16). A second note-on of a held key changes nothing; one note-off
    // lets it go.
    class Keys
    {
    public:
        void set (int channel, int note, bool down)
        {
            if (channel < 1 || channel > 16 || note < 0 || note > 127 || held[channel - 1][note] == down) return;
            held[channel - 1][note] = down;
            const int d = down ? 1 : -1;
            byNote[note] += d;
            byChannel[channel - 1] += d;
            total += d;
        }
        void allOff (int channel)
        {
            for (int n = 0; n < 128; ++n) set (channel, n, false);
        }
        void clear() { *this = Keys {}; }

        // channel 0 = any channel
        bool down (int channel, int note) const
        {
            if (note < 0 || note > 127) return false;
            return channel <= 0 ? byNote[note] > 0 : held[(channel - 1) & 15][note];
        }
        int count (int channel) const { return channel <= 0 ? total : byChannel[(channel - 1) & 15]; }
        // how many held keys have this note number (on that channel, or on all)
        int countOf (int channel, int note) const
        {
            if (note < 0 || note > 127) return 0;
            return channel <= 0 ? byNote[note] : (held[(channel - 1) & 15][note] ? 1 : 0);
        }

    private:
        bool held[16][128] {};
        int byNote[128] {};
        int byChannel[16] {};
        int total = 0;
    };

    // Pass On, by record: a note-off is held back only if every note-on of that key since the last note-off was held
    // back. So a note-on that reached the instrument is always followed by its note-off, whatever is changed meanwhile.
    class PassRecord
    {
    public:
        // Records what was decided for a note-on, and returns it.
        bool noteOn (int channel, int note, bool pass)
        {
            auto& s = state[(channel - 1) & 15][note & 127];
            if (pass) s = kPassed;
            else if (s != kPassed) s = kHeldBack;
            return pass;
        }
        // Does this note-off pass on?
        bool noteOff (int channel, int note)
        {
            auto& s = state[(channel - 1) & 15][note & 127];
            const bool pass = s != kHeldBack;
            s = kNone;
            return pass;
        }
        void allOff (int channel)
        {
            for (auto& s : state[(channel - 1) & 15]) s = kNone;
        }
        void clear() { *this = PassRecord {}; }

    private:
        enum : unsigned char { kNone, kPassed, kHeldBack };
        unsigned char state[16][128] {};
    };
}
