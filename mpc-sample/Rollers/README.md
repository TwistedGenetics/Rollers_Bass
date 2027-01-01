# Rollers for the Akai MPC Sample

The Rollers oscillator as a playable mono bass synth for [MPC SXL](https://mpcsxl.com). (Akai's stock firmware takes effect plugins only.)

**Status: test release. Passes Akai's simulator and our own tests; not yet confirmed on a real MPC Sample.**

Install steps: [INSTALL.txt](INSTALL.txt) (also in the zip). The package has the same layout as Crafty Synth's MPC Sample zip.

## Pages

| Page | K1 | K2 | K3 |
|---|---|---|---|
| 1 MAIN | Blend | Detune | Cutoff |
| 5 DIRT | Mode | Drive | Crunch |
| 6 DIRT 2 | Type | Bite | Growl |
| 7 WEIGHT | Squash | Sub Level | Sub Dirt |
| 8 TUNE | Sub Pitch | Top Pitch | Top Fine |
| 9 WARP | Warp | Shape | Morph |
| 10 WARP WIDE | W Freq | W Drive | Width |
| 11 FILTER | Reso | Env Amt | Env Vel |
| 12 FILTER ENV | F Attack | F Decay | F Sustain |
| 13 FILTER MORE | F Release | Key Track | F Trig |
| 14 PITCH DROP | Drop | Drop Time | Sub |
| 15 REESE | Voices | Drift | Filter |
| 16 AMP | Attack | Decay | Sustain |
| 17 AMP 2 | Release | Velocity | Volume |
| 18 PLAY | Glide | Play | Bend |
| 19 PRESET | Preset | Octave | Fine |
| 20 MY PRESETS | My Preset | Load/Save | Name |

- **Mode**: SUB, REESE, SUB+RS, HOOVER, as on the synths. In REESE mode **Blend** is the engine's tone control.
- **Drop** and **Drop Time** are the engine's pitch drop (808 thuds and glides).
- **Play**: MONO retriggers every note. LEGATO glides between overlapping notes without retriggering.
- **Velocity** sets how much playing harder raises the level and opens the filter. Pitch bend, sustain pedal and all-notes-off are supported.
- The output is mono (left and right identical) until you turn up **Width**, and can't go over full scale.

**Engine**: the fuller NTS-1 mkII version, with the clean band-limited saws from the `bandlimited-osc` branch (`engine/rollers.h`). Reworked for the MPC in v0.4.0 (see above). The NTS-1 and microKORG 2 units don't use this copy and are unchanged. Envelopes, filter, glide and presets are in `shared/sxl_synth.h`, the same file for Rollers and Hoover.

## Rough, squashed and subby (new in v0.4.0)

- **Blend**: even steps in loudness. Up to 50 % the grit comes up under a full sub; above that the sub fades out.
- **Drive** hits the raw saws, with four types: WARM, HARD, FOLD, FUZZ. **Crunch** goes from 22 kHz and 7 bits down to 1.4 kHz and 2. Both also work in SUB mode.
- **Bite** is a growling peak around 1.1 kHz. **Growl** ducks every other cycle, for a rasp an octave down.
- **Squash** levels the sub and the grit separately, hard, then clips them together: every note comes out the same size.
- **Sub Level** (50 % is normal, 100 % is 6 dB up; no effect in REESE mode, which has no separate sub) and **Sub Dirt**, which adds harmonics so the sub is heard on small speakers. The sub goes round the filter, so Cutoff never thins it.
- Presets 25-32 are built on these.
- **Projects saved with Rollers v0.1 to v0.3 will sound different.** The NTS-1 and microKORG 2 units are unchanged.

## Tuning the sub and the top apart (new in v0.7.0)

**Sub Pitch** and **Top Pitch** move the sub and the saws up to two octaves from the note, each on its own; **Top Fine** is in cents. They work in SUB+RS and HOOVER. REESE has only the top, SUB only the sub. Octave, Fine, bend, glide and Drop still move both. SUB PIT and TOP PIT are in the MATRIX: send an LFO to TOP PIT and the reese bends while the sub stays put. At 0 nothing changes.

## Warp and Width, on the top only (new in v0.8.0)

Both leave the sub clean, mono and in the middle. At 0 they do nothing, so presets and projects sound as they did.

- **Warp** is the morphing filter from our Warp effect, after the synth's own filter and before Squash. **Shape** picks TALK, ACID, RIP, COMB, PHASE, METAL, MELT or TWIST; **Morph** slides through it; **W Freq** moves it up or down two octaves; **W Drive** distorts into it. It matches the level going in, so peaks don't jump out.
- **Width** spreads the top left and right. In mono the spread part cancels and you hear exactly the sound you had before. At full Volume with Squash up there is little room left, so it narrows: turn Volume down for the widest sound.
- MORPH, W FREQ and WIDTH are in the MATRIX. MORPH and W FREQ need Warp turned up. Morph can be recorded on MOTION like any knob.
- In REESE mode there is no separate sub, so everything below 100 Hz goes round the warp instead. SUB mode has no top: neither does anything.

## Filter envelope

F Attack, F Decay, F Sustain and F Release shape it; **Env Amt** is how far it moves the filter, up or down. **Env Vel** is how much playing harder opens it. **Key Track** makes the filter follow the note. **F Trig**: AS PLAY restarts it with each new note, EVERY also on overlapping LEGATO notes. FILT ENV in the MATRIX sends the same envelope anywhere else.

## Your own presets

On page 20 pick a slot, U1 to U16, choose a **Name** then turn **Load/Save** right, to SAVE, and leave it there until it says SAVED. The whole sound is kept: every knob, the LFOs, the drawing, the matrix and any recorded moves. AUTO names it after the preset you started from.

Load them on the Preset knob, where they follow the factory ones, or on this page by turning Load/Save left. That also puts back a preset you have changed. An empty slot changes nothing. Each is a file in the plugin's `data` folder on the card, so every project has them.

## Recording knob moves

| Page | K1 | K2 | K3 |
|---|---|---|---|
| 2 MOTION | Rec | Length | Playback |
| 3 MOTION 2 | Speed | Depth | Clear |
| 4 SHAPES | Slot | Store | Undo |

1. Choose a Length and turn **Rec** to ARM.
2. Go to any page and move a knob: recording starts with the first move. Move others too, up to 6 in all.
3. It stops by itself after Length, then plays. Rec shows how many knobs it holds.

**Trying things until one works:** turn Rec to **LISTEN**. Move a knob: that pass is recorded and loops. Move it again and the new pass replaces the last one, for as long as you like. A pass that runs on past its end is fine, it stops listening until your hand does. **Undo** brings back the take before.

**Saving it:** on SHAPES pick a Slot, turn Store right, to SAVE, and leave it there until it says SAVED. The slot then shows the knob it holds. Turned left, to LOAD, it brings the moves back on the same knobs, just as they were. Or use it on anything: on DRAW SHAPE, Template USER 1 to 8 plays the slot's shape as the DRAWN source at full height, ready for the MATRIX. (With several knobs in a slot, it is the last one recorded.)

Slots are files in the plugin's `data` folder on the card, so every project has them. Keep that folder when you update. A project keeps its own copy of what it uses.

**Store, Undo, Clear and Load/Save** act when the knob has rested on a choice for about half a second, once. Turning past one does nothing. To do the same thing again, go back to "-" first.

- **Playback**: LOOP follows the song (or the tempo when it is stopped). NOTE restarts with each note; ONCE plays once per note and holds. For those two, recording starts with the next note instead.
- Arm again to add a knob, or to replace a knob's moves (LISTEN does the same without arming). **Clear** removes the last one (turn left) or all (right).
- Turning a recorded knob later shifts its whole move up or down. **Depth** makes the move smaller or bigger. The knob on the screen doesn't turn by itself.
- Records anything with a smooth range, LFO rates and matrix amounts included. Not the choices (Character, Mode, Filter...).
- Saved in the project. Changing preset keeps it.
- The MPC's own REC button isn't passed to plugins, so Rec is on the page.

## LFOs and mod matrix

| Page | K1 | K2 | K3 |
|---|---|---|---|
| 21 LFO 1, 22 LFO 2 | Shape | Rate | Run |
| 23 LFO EXTRA | L1 Phase | L2 Phase | Fade In |
| 24 DRAW | Step | Level | Pen |
| 25 DRAW SHAPE | Template | Steps | Smooth |
| 26 DRAW SPEED | D Rate | D Run | D Phase |
| 27-32 MATRIX 1-6 | Source | Dest | Amount |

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
- **Destinations**: CUTOFF, RESO, PITCH, VOLUME, the three LFO speeds (not in SYNC, which keeps to the beat), BLEND, DETUNE, DRIVE, CRUNCH, BITE, GROWL, SUB LEV, SUB PIT, TOP PIT, MORPH, W FREQ, WIDTH.
- In LEGATO, overlapping notes don't restart anything.
- Projects saved with earlier versions sound the same.

## Test checklist (on the MPC Sample)

Save your project first.

- [ ] **Loads** in SXL's instrument selector.
- [ ] **Screen**: three big controls a page. Do K1, K2 and K3 move the three shown? Then CHOP + B1 for the plain pages: same three per page?
- [ ] **Tuning** against a sample you know is in tune.
- [ ] **Presets**: step through all 32 (page 19, K1). Similar loudness, no clicks between them.
- [ ] **Sub stays clean**: mode SUB+RS, Drive and Crunch at 100: the top gets filthy, the sub doesn't.
- [ ] **No stuck notes**: play fast overlapping pads, then let go of everything.
- [ ] **Rough ones**: presets 25-32. Turn Drive, Crunch and Squash end to end: enough at the top, and does the sub hold?
- [ ] **Warp**: SUB+RS, Warp 75, each Shape, turn Morph slowly: no clicks, and does the sub stay solid?
- [ ] **Width**: turn it to 100 on headphones: wide top, sub in the middle? Then listen in mono.
- [ ] **Filter envelope**: Env Amt up, F Attack up: does each note open slowly?
- [ ] **LFO**: preset Wobble 1/8, then Slow Sweep with the song playing: in time?
- [ ] **Drawing**: preset Drawn Growl, page 24: is the drawing shown? Pen DRAW, turn Step: does it paint?
- [ ] **Own presets**: save one, restart SXL: is it still there, and does it sound the same?
- [ ] **LISTEN**: record a few takes of Cutoff in a row, SAVE to slot 1, restart SXL: is slot 1 still there?
- [ ] **Recording**: Length 2 BARS, Rec ARM, song playing, move Cutoff on page 1: does it loop in time? Then save and reload.
- [ ] **32 pages**: can you reach MATRIX 6?
- [ ] **CPU**: a full pattern with the busiest preset: no crackles.
- [ ] **Save and reload** the project: an edited sound comes back as you left it.

## CPU

At most 0.8 % of real time on a Cortex-A78. The MPC Sample's processor is much slower; only the hardware test gives the real figure.

## Building

GitHub Actions (`.github/workflows/mpc-sample.yml`) builds, tests and packages it, and publishes a pre-release when `version` in `plugin.json` changes.
