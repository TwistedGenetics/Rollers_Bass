# Rollers for the Akai MPC Sample

The Rollers oscillator as a playable mono bass synth for [MPC SXL](https://mpcsxl.com). (Akai's stock firmware takes effect plugins only.)

**Status: test release. Passes Akai's simulator and our own tests; not yet confirmed on a real MPC Sample.**

Install steps: [INSTALL.txt](INSTALL.txt) (also in the zip). The package has the same layout as Crafty Synth's MPC Sample zip.

## Pages

| Page | K1 | K2 | K3 |
|---|---|---|---|
| 1 MAIN | Blend | Detune | Cutoff |
| 2 DIRT | Mode | Drive | Crunch |
| 3 FILTER | Reso | Env Amt | Env Decay |
| 4 PITCH DROP | Drop | Drop Time | Sub |
| 5 REESE | Voices | Drift | Filter |
| 6 AMP | Attack | Decay | Sustain |
| 7 AMP 2 | Release | Velocity | Volume |
| 8 PLAY | Glide | Play | Bend |
| 9 PRESET | Preset | Octave | Fine |

- **Mode**: SUB, REESE, SUB+RS, HOOVER, as on the synths. In REESE mode **Blend** is the engine's tone control.
- **Drop** and **Drop Time** are the engine's pitch drop (808 thuds and glides).
- **Play**: MONO retriggers every note. LEGATO glides between overlapping notes without retriggering.
- **Velocity** sets how much playing harder raises the level and opens the filter. Pitch bend, sustain pedal and all-notes-off are supported.
- The output is mono (left and right identical) and can't go over full scale.

**Engine**: the fuller NTS-1 mkII version, with the clean band-limited saws from the `bandlimited-osc` branch (`engine/rollers.h`). The only change to it is the sample rate. The NTS-1 and microKORG 2 units don't use this copy and are unchanged. Envelopes, filter, glide and presets are in `shared/sxl_synth.h`, the same file for Rollers and Hoover.

## Test checklist (on the MPC Sample)

Save your project first.

- [ ] **Loads** in SXL's instrument selector.
- [ ] **Screen**: three big controls a page. Do K1, K2 and K3 move the three shown? Then CHOP + B1 for the plain pages: same three per page?
- [ ] **Tuning** against a sample you know is in tune.
- [ ] **Presets**: step through all 16 (last page, K1). Similar loudness, no clicks between them.
- [ ] **Sub stays clean**: mode SUB+RS, Drive and Crunch at 100: the top gets filthy, the sub doesn't.
- [ ] **No stuck notes**: play fast overlapping pads, then let go of everything.
- [ ] **CPU**: a full pattern with the busiest preset: no crackles.
- [ ] **Save and reload** the project: an edited sound comes back as you left it.

## CPU

At most 0.3 % of real time on a Cortex-A78. The MPC Sample's processor is much slower; only the hardware test gives the real figure.

## Building

GitHub Actions (`.github/workflows/mpc-sample.yml`) builds, tests and packages it, and publishes a pre-release when `version` in `plugin.json` changes.
