# Changelog

## 0.1.0 — milestone 1 (built and tested in Logic 2026-12-05)

- Logic test result (Bryn, M4 Mac mini with Logic 11.2.2 and Intel Mac with macOS 12.7.8 and Logic 10.7.8): each step worked as
  described on both Macs; Run: Free keeps playing while Logic is stopped; no stuck notes; resizing works well. CI (run
  47543360809): engine test 144,297 checks, plugin-layer check 9,019 checks, auval succeeded (aumi), pluginval level 5 passed
  (AU and VST3).

First build.

- AU MIDI effect for Logic Pro (and a VST3), universal binary, macOS 11 or newer. Name zeitlogik under particledots; codes
  `aumi Zlgk Pdot`.
- Clock section: seven outputs with the nine-position Spread table; Probability (coin toss left, 8-step density mask right,
  nothing at the ends), seeded by Pattern and song position; pulse width; Reset and Reset every; tempo from Logic or internal with
  Run (With Logic / Free) and Tap; locks with Lock Program, Regular and Live modes.
- Logic section: AND / NAND, OR / NOR, XOR / XNOR, NOT with the eãs normals, fed from clock and gate outputs; loops refused.
- MIDI notes: on/off, note, channel, velocity and length for each of the 14 outputs; first load plays a drum pattern.
- Panel in the gold sections look, live lamps and masks, Zoom 75 to 200 %. Milestone 2's controls shown dimmed.
- Complete control list for both milestones (125 controls), fixed from this version.
- Checks: engine self-test, plugin-layer check (with a golden control list and saved state), auval and pluginval as hard gates.
