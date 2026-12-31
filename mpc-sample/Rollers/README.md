# Rollers for the Akai MPC Sample

The Rollers oscillator as a playable mono bass synth for [MPC SXL](https://mpcsxl.com). (Akai's stock firmware takes effect plugins only.)

**Status: test release. Passes Akai's simulator and our own tests; not yet confirmed on a real MPC Sample.**

Install steps: [INSTALL.txt](INSTALL.txt) (also in the zip). The package has the same layout as Crafty Synth's MPC Sample zip.

## Pages

| Page | K1 | K2 | K3 |
|---|---|---|---|
| 1 MAIN | Blend | Detune | Cutoff |
| 4 DIRT | Mode | Drive | Crunch |
| 5 FILTER | Reso | Env Amt | Env Decay |
| 6 PITCH DROP | Drop | Drop Time | Sub |
| 7 REESE | Voices | Drift | Filter |
| 8 AMP | Attack | Decay | Sustain |
| 9 AMP 2 | Release | Velocity | Volume |
| 10 PLAY | Glide | Play | Bend |
| 11 PRESET | Preset | Octave | Fine |

- **Mode**: SUB, REESE, SUB+RS, HOOVER, as on the synths. In REESE mode **Blend** is the engine's tone control.
- **Drop** and **Drop Time** are the engine's pitch drop (808 thuds and glides).
- **Play**: MONO retriggers every note. LEGATO glides between overlapping notes without retriggering.
- **Velocity** sets how much playing harder raises the level and opens the filter. Pitch bend, sustain pedal and all-notes-off are supported.
- The output is mono (left and right identical) and can't go over full scale.

**Engine**: the fuller NTS-1 mkII version, with the clean band-limited saws from the `bandlimited-osc` branch (`engine/rollers.h`). The only change to it is the sample rate. The NTS-1 and microKORG 2 units don't use this copy and are unchanged. Envelopes, filter, glide and presets are in `shared/sxl_synth.h`, the same file for Rollers and Hoover.

## Recording knob moves

| Page | K1 | K2 | K3 |
|---|---|---|---|
| 2 MOTION | Rec | Length | Playback |
| 3 MOTION 2 | Speed | Depth | Clear |

1. Choose a Length and turn **Rec** to ARM.
2. Go to any page and move a knob: recording starts with the first move. Move others too, up to 6 in all.
3. It stops by itself after Length, then plays. Rec shows how many knobs it holds.

- **Playback**: LOOP follows the song (or the tempo when it is stopped). NOTE restarts with each note; ONCE plays once per note and holds. For those two, recording starts with the next note instead.
- Arm again to add a knob, or to replace a knob's moves. **Clear** removes the last one or all.
- Turning a recorded knob later shifts its whole move up or down. **Depth** makes the move smaller or bigger. The knob on the screen doesn't turn by itself.
- Records anything with a smooth range, LFO rates and matrix amounts included. Not the choices (Character, Mode, Filter...).
- Saved in the project. Changing preset keeps it.
- The MPC's own REC button isn't passed to plugins, so Rec is on the page.

## LFOs and mod matrix

| Page | K1 | K2 | K3 |
|---|---|---|---|
| 12 LFO 1, 13 LFO 2 | Shape | Rate | Run |
| 14 LFO EXTRA | L1 Phase | L2 Phase | Fade In |
| 15 DRAW | Step | Level | Pen |
| 16 DRAW SHAPE | Template | Steps | Smooth |
| 17 DRAW SPEED | D Rate | D Run | D Phase |
| 18-23 MATRIX 1-6 | Source | Dest | Amount |

Nothing moves until a MATRIX page has a source, a destination and an amount. Presets 17-24 are set up already.

**Run**, for each LFO:

| | Speed | Starts |
|---|---|---|
| FREE | Hz | never restarts |
| TRIG | Hz | with each note |
| ONE SHOT | Hz | once per note, then holds |
| SYNC | beats | locked to the song position; keeps moving at the tempo when stopped |
| SYNC TRG | beats | with each note |
| SYNC ONE | beats | once per note, then holds |

- **Rate**: 0.02 to 40 Hz, or 8 bars to 1/64 with dotted and triplet times.
- **Shapes**: SINE, TRI, SAW UP, SAW DOWN, SQUARE, S+H, RANDOM (smooth), PLUCK.
- **Drawing**: Step picks one of up to 32 steps, Level sets it. With **Pen** on DRAW, turning Step paints the current Level into every step it passes. Or start from a Template and change it. Smooth slides between steps.
- **Sources**: LFO 1, LFO 2, DRAWN, FILT ENV, AMP ENV, VELOCITY, KEY, WHEEL, PRESSURE, RANDOM (new for each note).
- **Destinations**: CUTOFF, RESO, PITCH, VOLUME, the three LFO speeds (not in SYNC, which keeps to the beat), BLEND, DETUNE, DRIVE, CRUNCH.
- In LEGATO, overlapping notes don't restart anything.
- Projects saved with earlier versions sound the same.

## Test checklist (on the MPC Sample)

Save your project first.

- [ ] **Loads** in SXL's instrument selector.
- [ ] **Screen**: three big controls a page. Do K1, K2 and K3 move the three shown? Then CHOP + B1 for the plain pages: same three per page?
- [ ] **Tuning** against a sample you know is in tune.
- [ ] **Presets**: step through all 24 (page 11, K1). Similar loudness, no clicks between them.
- [ ] **Sub stays clean**: mode SUB+RS, Drive and Crunch at 100: the top gets filthy, the sub doesn't.
- [ ] **No stuck notes**: play fast overlapping pads, then let go of everything.
- [ ] **LFO**: preset Wobble 1/8, then Slow Sweep with the song playing: in time?
- [ ] **Drawing**: preset Drawn Growl, page 15: is the drawing shown? Pen DRAW, turn Step: does it paint?
- [ ] **Recording**: Length 2 BARS, Rec ARM, song playing, move Cutoff on page 1: does it loop in time? Then save and reload.
- [ ] **23 pages**: can you reach MATRIX 6?
- [ ] **CPU**: a full pattern with the busiest preset: no crackles.
- [ ] **Save and reload** the project: an edited sound comes back as you left it.

## CPU

At most 0.3 % of real time on a Cortex-A78. The MPC Sample's processor is much slower; only the hardware test gives the real figure.

## Building

GitHub Actions (`.github/workflows/mpc-sample.yml`) builds, tests and packages it, and publishes a pre-release when `version` in `plugin.json` changes.
