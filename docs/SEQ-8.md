# SEQ-8

LOOM-8 (by Charles Vestal) as a pure MIDI sequencer for the M-VAVE FM-1. The steps, tricks, locks, players, conductor,
weave, throws, MOD track, scenes and song are LOOM-8's: its [manual](MANUAL.md) still holds for them. The synths, the
samples, the effects and the presets are gone. The FM-1 is an ordinary USB MIDI device: plug it into a USB MIDI host
interface. The only sound it makes is the metronome.

**Install:** <https://theidiotwizard.github.io/fm1-loom-mod/seq8/> in Chrome or Edge, with a choice of builds.

## The pages that are new

| Button | What is there |
|---|---|
| **EDIT**, a melodic track | Page 1: the centers of its four CCs. Pages 2 to 5: one CC each: which, random, LFO 1, LFO 2 |
| **EDIT**, a kit | First its lanes (note, velocity, vel rand, chance), then the same five pages |
| **ENV** | Track: MIDI channel, CC names, program, bend range. A melodic track's page 2: octave, follow |
| **LFO** | LFO 1 and LFO 2: shape, rate, start (each note or free), fade |
| **FX** | The throws. KNOB 2 to 4 move CC 1 of the kits, of the melodic tracks, of all of them |
| **GLO** | Mix: mutes, pan (CC 10) and level (CC 7), sent only when turned. SEL: projects and settings |

- A center at `-` is **hands off**: that CC is never sent. Centers and the program belong to the pattern; the rest to the track.
- **Random** is a reach either side of the center (100 % is 64 each way), a new value for each hit, sent just before it.
- Stop, and every CC goes back to its center.
- **PRESET** on a CC page changes the names: standard, numbers, volca drum, volca part, deepmind 12, hydrasynth, ep-133,
  poly d. Turning it also loads that set's first four CCs, and on a kit its notes (volca drum: channel 10 too).
- EDIT held and ALGORITHM turned: the track plays notes, or drum lanes. SEL on EDIT names a lane.
- Settings, MIDI: **CC RATE** is `DIN safe` (what a 5-pin cable carries) or `USB fast`. Notes always go first.
- A synth's own channel in is recorded but not sent back to it. A keyboard on a channel no track uses (12 to 16) plays the
  track you have picked, out to its synth.

## Your synths

| Synth | Setting |
|---|---|
| Volca Drum | MIDI RX ShortMessage ON, clock source Auto. One channel: a kit track with the names *volca drum*. A channel a part: melodic tracks with *volca part* |
| DeepMind 12 | nothing |
| Hydrasynth | System Setup: Param RX = CC |
| EP-133 | clock receive on and a channel of its own (it listens to all by default). Notes 36 to 83 |
| Poly D | no CCs for its knobs: use bend, mod, touch |

The Volca Drum's part notes (60, 62, 64, 65, 67, 69) come from other users' reports, not from Korg's chart. If a part
does not answer, turn its **note** on the lanes page.
