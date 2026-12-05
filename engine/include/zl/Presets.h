// The factory presets. A preset sets the pattern: Spread, Probability, Pulse width, Pattern, Reset every, Mode, the
// locks, the logic patching, the fourteen outputs and Pass On. It never changes where the tempo comes from, the tempo,
// Run, or how the plugin listens to MIDI (Listen Channel, Note A-D, Clock Note, Reset Note, Follow).
// Plain C++, no plugin code.

#pragma once

#include <zl/Engine.h>

namespace zl
{
    enum Preset { kBackbeat, kPulseSyncing, kPulseMixing, kRhythmicVariations, kKeysAgainstClock, kNumPresets };

    const char* presetName (int preset);

    // `current` with the preset laid over it.
    Settings applyPreset (int preset, const Settings& current);

    // Do the settings still say exactly what the preset sets?
    bool matchesPreset (int preset, const Settings&);
}
