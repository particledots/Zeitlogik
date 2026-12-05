# zeitlogik

An original AU MIDI effect for Logic Pro: a clock generator with seven related outputs, feeding a logic gate section, with
every output playing MIDI notes. Inspired by the Instruō glōc and eãs Eurorack modules. It is not a copy, contains no Instruō
code or artwork, and is not affiliated with Instruō. Their manuals were used only to understand what the controls do.

Status: **version 0.2.0 is finished (both milestones): tested in Logic on the Intel Mac on 2026-12-05.** Version 0.1.0
(milestone 1) was tested in Logic on both Macs the same day.

Milestone 2 test result (Bryn, Intel Mac with macOS 12.7.8 and Logic 10.7.8): "everything works". The test list covered
reopening a project saved by 0.1.0, the five presets, a held key with Keys against the clock, stuck notes on an organ (stop and
bypass with a key held), tapped notes as the clock with Follow: Smart, and Follow: Run/Stop. One thing to know: with Logic's
**cycle** on and **Tempo From: Notes**, the drums stop at the start of each cycle (they wait for the next Clock Note); with cycle
off, tapping works as described. CI (run 47548711792): engine test 148,201 checks, plugin-layer check 9,163 checks, auval
succeeded (aumi, Apple silicon and Intel), pluginval level 5 passed (AU and VST3).

Milestone 1 test result (Bryn, M4 Mac mini with macOS Tahoe and Logic 11.2.2, and Intel Mac with macOS 12.7.8 and Logic
10.7.8): tested on both Macs, and each step worked as described on both. The test list covered install, the first-load drum
pattern, stop and cycle, Spread and Probability, the logic gates, locks, the internal tempo with Tap and Run, stuck notes on an
organ (note change, bypass, stop, removing the plugin) and save and reopen. Internal tempo with Run: Free keeps the drums playing
while Logic is stopped; no stuck notes; resizing works well. "All seems good". CI (run 47543360809): engine test 144,297 checks,
plugin-layer check 9,019 checks, auval succeeded (aumi, Apple silicon and Intel), pluginval level 5 passed (AU and VST3).

## Install and first sound

1. Download **Zeitlogik-macOS** from the latest **Build zeitlogik** run (Actions tab, under Artifacts) and unzip it (twice: the
   download is a zip containing `Zeitlogik-macOS.zip`).
2. Double-click `Install-Unofficial-Plugin.command` in the unzipped folder and type your Mac password. (`INSTALL.txt` says what to
   do if macOS refuses to open it.)
3. In Logic: a Software Instrument track with a drum instrument (for example Drum Kit Designer), then an empty **MIDI FX** slot
   (above the instrument) > **Audio Units > particledots > zeitlogik**. Press Play.

First load plays a drum pattern: **kick** (C1) on every beat from Clock 4, **closed hat** (F#1) in eighths from Clock 3, and
**snare** (D1) on beats 2 and 4 from the NOT output (Clock 5 is patched into AND A only; the normals carry it down to NOT).

## The clock section

One clock becomes seven related outputs. **Spread** has nine positions (from the table in the glōc quickstart):

| Spread | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|
| Left 4 | 1/4 | 1/4 | 1/4 | 1/4 | 1/4 | 1/4 | 1/4 |
| Left 3 | 1/8 | 1/4 | 1/4 | 1/4 | 1/4 | 1/4 | 1/2 |
| Left 2 | 1/8T | 1/8 | 1/4 | 1/4 | 1/4 | 1/2 | 1/2. |
| Left 1 | 1/16 | 1/8T | 1/4 | 1/4 | 1/4 | 1/2. | 1/1 |
| Centre | 1/16T | 1/16 | 1/8 | 1/4 | 1/2 | 1/1 | 1/1. |
| Right 1 | 1/32 | 1/16 | 1/8 | 1/4 | 1/2 | 1/1 | 2/1 |
| Right 2 | 1/32T | 1/16 | 1/8T | 1/4 | 1/2. | 1/1 | 3/1 |
| Right 3 | 1/32T | 1/16T | 1/8T | 1/4 | 1/2. | 1/1. | 3/1 |
| Right 4 | 1/64 | 1/32 | 1/16 | 1/4 | 1/1 | 2/1 | 8/1 |

(T = triplet, . = dotted; 2/1 is 8 beats, 8/1 is 32 beats.)

- **Probability**: in the middle every pulse sounds. To the left each pulse is a **coin toss** (the further you turn, the lower
  the chance). To the right each output gets a **repeating 8-step density mask** (7 steps on, down to 1). At either end nothing
  sounds. The panel shows each output's mask and the step it is on.
- **Pattern** (1 to 999) and **NEW**: all chance comes from the Pattern number and the song position, so the same bars play the
  same way on every pass and bounce. NEW moves to the next pattern.
- **Pulse width** (1 to 99 %): how long each clock gate is high. It changes note lengths (with Length on Gate) and what the logic
  does.
- **Tempo from Logic** (default): locked to Logic's tempo and song position, including cycle and count-in. Stopped means silent.
- **Tempo from Internal**: its own tempo (30 to 300), set with the knob or **Tap** (two or more taps; the clock slides to the new
  tempo over a beat). **Run: With Logic** plays only while Logic plays; **Free** also keeps going while Logic is stopped (tested with
  the zeitlogik track selected).
- **Reset**: the clocks start again on the next beat. **Reset every** 1, 2, 4 or 8 bars does it for you, the same on every pass.
  A stop, jump or cycle locks back to the song's bars.
- **Locks and modes.** In **Lock Program** click an output's lock lamp to capture what it is doing now (its note value, chance
  and pattern); click again to let it go. **Regular** (default) keeps locked outputs locked. **Live** ignores the locks.
  **Unlock all outputs** clears them.

## The logic section

AND and NAND, OR and NOR, XOR and XNOR, and NOT. Each of the seven inputs has a menu: Normal, Empty, any clock output, any gate
output, or an incoming note (Note A to D, Any Note). The gold lines show what is really connected between clocks and gates.

- **Normals** (the eãs module's internal wiring): AND A also feeds AND B; NAND feeds OR A; NOR feeds XOR B; XOR feeds NOT. So one
  source patched into AND A flows down the whole chain. AND A, OR B and XOR A have no normal: nothing patched means low.
- With AND unused, NAND sits high and, through its normal, holds OR high. Put anything else (or Empty) into OR A to free it.
- Any gate output may feed any input, except where that would make a gate feed itself: such a choice reads as Empty and the menu
  says **LOOP**.
- Clock outputs feed the logic whether or not their MIDI is on.

## MIDI notes

Each of the fourteen outputs has its own **on/off, note, channel, velocity and length** (Gate, 10 ms, 1/64, 1/32, 1/16, 1/8 or
1/4). A clock pulse that starts, or a gate that goes from low to high, starts a note; a gate that stays high does not repeat.
Note names follow Logic (C3 = middle C). Everything that comes into the plugin passes on unchanged, except the notes **Pass
On** holds back (below).

zeitlogik plays the instrument on its own track. Controls can be mapped to hardware with Logic's automation or Smart Controls; no
Scripter is needed.

## Incoming MIDI notes

Play or sequence notes on the zeitlogik track and they can open the gates, be the clock, or reset it.

- **Gate sources.** **Note A, B, C, D** (default C1, D1, E1, F1) are high while that key is held. **Any Note** is high while any
  key is held, apart from the Clock Note (when notes are the clock) and the Reset Note (when one is set).
- **Listen on**: All channels (default) or one.
- A key acts at its own sample. A key that lands one sample ahead of a clock edge is treated as landing on it, so there are no
  slivers of notes. Keys make notes only while the clock is running; a key already down when it starts counts.
- **Tempo From: Notes.** One **Clock Note** (default C2) is one beat. Nothing plays until the first one ("WAITING"). **Run: With
  Logic** (default) plays only while Logic plays; **Free** also while it is stopped. While Logic plays, the first beat takes the
  song's beat number. Until two notes have set the tempo, Logic's tempo is the guess and the clock waits at the end of that first
  beat. Notes 0.1 to 3 seconds apart are measured (600 to 20 BPM); closer ones are ignored.
- **Follow: Smart** (default) averages steady notes, slides to a new tempo over about a beat and carries on if the notes stop.
  **Run/Stop** takes each note's tempo at once, and when the next note does not come it finishes the beat and stops; the next note
  carries on. A start, jump or cycle in Logic waits for the next Clock Note. So with Logic's cycle on, the drums stop at the
  start of each lap until a Clock Note arrives, even on Smart: when tapping by hand, turn cycle off; a sequenced clock with a
  note on the first beat of the cycle plays through.
- **Reset Note** (default Off) does what the Reset button does: the clocks start again on the next beat (or on that beat, if the
  note is on it).
- **Pass On**: **Unused** (default) holds back the notes zeitlogik uses (patched note sources, the Clock Note, the Reset Note), so
  they do not also play the instrument; **All** passes everything; **None** holds back every note. Only note-ons and note-offs are
  ever held back, and a note whose note-on got through always gets its note-off.
- Menus that do nothing at the moment are faded.

## Factory presets

Chosen in the **Presets** box. A preset sets Spread, Probability, Pulse width, Pattern, Reset every, Mode, the locks, the logic
patching, the fourteen outputs and Pass On. It never changes where the tempo comes from, the tempo, Run, Listen on, Note A to D,
Clock Note, Reset Note or Follow. The box names the preset the settings still match, otherwise it says "Choose a preset".

| Preset | What it is |
|---|---|
| Backbeat (start here) | The first-load pattern: kick, eighth hats, snare on 2 and 4. |
| Pulse Syncing | eãs manual patch: a steady clock into AND A, a faster random one (sixteenths locked to a coin toss) into AND B. Kick in half notes; random hats only while the steady clock is high. |
| Pulse Mixing | eãs manual patch: two different pulses into OR A and OR B. Half notes (kick) against dotted half notes (clap); the OR plays both as hats. |
| Rhythmic Variations | eãs manual patch: three clocks into AND A, OR B and XOR A, the normals doing the rest, all seven gate outputs playing. |
| Keys against the clock | Hold any key: sixteenth hats come in and the snare moves from beats 2 and 4 to 1 and 3. |

## No stuck notes

- Every note-off comes from a record of the note actually sent.
- Stop, a jump to another place, each trip round a cycle, bypass, Logic resetting the plugin and an incoming All Notes Off / All
  Sound Off end the notes. Bypass and reset also forget which keys are down.
- Changing an output's note, channel or on/off while it is sounding ends the old note at once.
- Two outputs on the same note and channel: a new hit retriggers it, and the last output holding it ends it.
- Once the plugin is removed, Logic no longer runs it, so it can send nothing more; in the milestone 1 test nothing was left
  droning after removing it while it played.

## Timing and limits

- Sample-accurate within each block, with no latency. Block size makes no difference to what is played.
- What is high at any moment is worked out from the song position, never counted as it goes, so starting mid-song gives the same
  notes as playing through.
- No output starts more than one note every 5 ms; no note is shorter than 1 ms. At 120 BPM and the widest Spread the seven clocks
  send about 59 notes a second between them; the busiest case the tests found is under 1,000 notes a second.
- zeitlogik itself makes only note messages. The engine uses a tiny fraction of one percent of real time.
- With Tempo From: Notes the clock follows what arrives, so it is only as steady as the notes are.
- The panel redraws only what changed, at most 30 times a second, and nothing while its window is closed.

## The panel

The "gold sections" look of Anamnesis 0.3.1: black panel, gold hairline frames with titles, cream knobs in gold arcs, blue lamps
as the only colour (lit = on or chosen), Marcellus title between two ornament lines. Lamps show every clock and gate output live,
with tempo, play state, position and the 8-step masks. Controls that do nothing at the moment are dimmed. Zoom menu: 75 to 200 %,
saved with the project.

## The controls (fixed from 0.1.0)

125 controls, covering both milestones (0.2.0 added none). Ids, order, ranges and menus never change; anything new is added at the end.
`check/golden/` holds the list as shipped by each version and a project saved by each; every build checks them all.

| # | Controls | Count |
|---|---|---|
| 1-11 | Tempo Source, Tempo, Run, Tap, Reset, Reset Every, Spread, Probability, Pulse Width, Mode, Pattern | 11 |
| 12-74 | Clock 1-7: On, Note, Channel, Velocity, Length, Lock, Lock Spread, Lock Probability, Lock Pattern | 63 |
| 75-81 | Inputs: AND A, AND B, OR A, OR B, XOR A, XOR B, NOT In | 7 |
| 82-116 | AND, NAND, OR, NOR, XOR, XNOR, NOT: On, Note, Channel, Velocity, Length | 35 |
| 117-125 | MIDI in: Listen Channel, Note A-D, Clock Note, Reset Note, Follow, Pass On | 9 |

## Where this differs from the hardware, and what was assumed

- Spread is a nine-position control: the manual's table has nine columns, and nothing is shown between them.
- The same settings always give the same coin tosses and masks (the hardware would likely roll new ones). NEW rolls another.
- The glōc's "dynamic phase alignment" has no control. Locked to Logic the plugin is always exactly aligned.
- Reset every is an addition: it stands in for patching a slow clock into the reset input.
- No Save button (the Logic project stores everything), no CV inputs (use automation).
- Pitch Snap, scales and Key are left out: each output's note is picked by hand, and a scale would only move chosen drum notes to
  other drums.
- eãs manual, page 7, says XOR passes voltage to both the XOR and XNOR outputs; its truth table (XNOR is the inverse) is right
  and is what zeitlogik does.

## Later (not planned; only built if asked)

- The eãs manual's audio-rate tricks (ring modulation, 1-bit tones): a MIDI effect cannot do them; possibly a separate audio
  effect.
- With Tempo From: Notes and Follow: Smart, carry on through Logic's cycle instead of waiting for the next Clock Note.

## Folders

| Folder | What it is |
|---|---|
| `engine/` | The engine. Plain C++, no plugin code: the Spread table, probability, the logic gates and normals, timing, incoming keys, the note clock, the presets and the note handling. Reusable for later plugins. |
| `plugin/` | The plugin wrapper: what Logic sees (an AU MIDI effect), the list of controls (`Parameters`), and the panel (`PluginEditor`, `Controls`, `Style`). |
| `check/` | `ZeitlogikCheck`: a console program that tests the plugin layer without a host; `golden/` holds the control list and a saved state of each version. |
| `tools/install/` | The same installer as the other particledots plugins (unchanged). |
| `.github/workflows/` | The automatic build. |

## What is reused and what is new

- From **Continuo**: the folder layout, build files and workflow, the shape of the check program, the golden control list and
  saved-state checks, this README and CHANGELOG style, the installer (unchanged), the MIDI-effect setup, the habit of taking every
  note-off from a record, and how knobs, menus and switches are drawn.
- From **Anamnesis**: the colours, fonts and drawing helpers of `Style.h`, under a new name space (only the panel size and the
  title's position are this plugin's own).
- From **Fractal Garden**: following Logic's song position, spotting jumps and cycles, and the count-in.
- New: the clock engine, probability and locks, the logic section, the keeper of sounding notes, the panel layout and its live
  connection lines; in 0.2.0 the incoming-key handling, the note clock, Pass On and the presets. Nothing was copied from the other
  MIDI effects for 0.2.0.
- Unlike Continuo's workflow, here Apple's `auval` and `pluginval` fail the build if they do not pass.

## Checks run on every push

- **Engine self-test**: all 63 cells of the Spread table; Probability in the middle, on both sides and at both ends; coin-toss
  proportions; mask counts, repetition and nesting; Pattern repeatability; pulse width; Reset and Reset every; locks in all three
  modes; every truth table and normal; one source down the chain; every gate-to-gate wiring (over three million) settles with no
  loop; block sizes 1 to 8192 at 44.1 to 96 kHz give identical notes sample for sample; starting mid-song, cycles and count-in;
  tempo changes; three hours with no drift; stuck-note checks for every case above and a random fuzz of 180,000 blocks;
  note sources, Listen Channel, keys on and beside clock edges at any block size; the note clock (steady, changing, stopping,
  both Follow ways, cycles); Reset Note; Pass On; each preset's behaviour; stuck notes with keys held, released, stopped and
  bypassed, and a second random fuzz of 180,000 blocks with keys.
- **Plugin-layer check** (`ZeitlogikCheck`): the golden control lists and saved states; incoming notes and Pass On through the
  real plugin; loading presets; MIDI-effect flags; every control's text
  reads back; the first-load drum pattern note by note; pass-through; stop, relocate, cycle, tempo changes, bypass, reset, All
  Notes Off, changes while sounding; Internal tempo, Run, Tap, Reset, locks; a stuck-note fuzz through the real plugin; the panel:
  title inside its ornaments at five zooms, every text fits and none touches another, no controls overlap, stored artwork used,
  the live update much cheaper than the whole panel, connection lines matching 40,000 random wirings. It uploads pictures of the
  panel (**Zeitlogik-panel-pictures**).
- **macOS build**: engine test on the Mac (Apple silicon, and Intel through Rosetta), universal binary for macOS 11 or newer,
  ad-hoc signing, Apple's `auval -v aumi Zlgk Pdot`, pluginval at strictness 5 (AU and VST3), and the package.

## Notes

- Test machines: M4 Mac mini (macOS Tahoe, Logic Pro 11.2.2) and an Intel Mac (macOS 12.7.8, Logic Pro 10.7.8).
- Signed ad-hoc only (no Apple Developer account), hence the installer.
- Fixed identifiers (never to be changed): name zeitlogik, company particledots, bundle id `com.particledots.zeitlogik`,
  manufacturer code `Pdot`, plugin code `Zlgk`, AU type MIDI effect (`aumi`). Internal name `Zeitlogik`.
- The VST3 is built too; Logic uses only the AU, and the installer installs only the AU.
- Built with JUCE. Fonts: Space Grotesk and Marcellus, SIL Open Font License (licence files in `plugin/Fonts/`).
- Double-click a knob or a velocity box to return it to its default.
