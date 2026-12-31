# Warp: a morphing filter for basslines (proof of concept)

A Knob FX effect for the Akai MPC Sample. Six peaks and notches and a low-pass move together between three snapshots of a filter. Everything below 100 Hz goes round it, so the sub stays put.

**Status: proof of concept. Passes Akai's simulator and our own tests; not yet confirmed on a real MPC Sample.**

| | K1 | K2 | K3 |
|---|---|---|---|
| | Morph | Freq | Warp |
| SHIFT | Shape | Motion | Drive |

- **Morph** slides through the shape. **Freq** moves the whole filter up to two octaves either way. **Warp** is how extreme it is; at 0, with Drive at 0, the sound passes through unchanged.
- **Shape**: TALK (vowels), ACID, RIP, COMB, PHASE, METAL, MELT, TWIST.
- **Motion** moves Morph by itself, from the knob's position to the far end and back: ENV follows how loud the bass is, 2 BARS to 1/16 are locked to the song, RANDOM drifts, STEPS jumps every 1/8.
- **Drive** distorts into the filter and between its two halves.
- The level going in and coming out is matched, so sharp peaks don't jump out.

## Test checklist (on the MPC Sample)

Save your project first.

- [ ] **Loads** at the bottom of the FX Select list, with six controls.
- [ ] **By hand**: a held bass, Shape RIP, turn Morph slowly. No clicks?
- [ ] **In time**: Motion 1/4 with the song playing: on the beat?
- [ ] **Sub**: does the low end stay solid in every Shape?
- [ ] **Resample** it to a pad.
- [ ] **CPU**: no crackles with a full pattern.

## CPU

About 1 % of real time on a Cortex-A78. The MPC Sample's processor is slower; only the hardware test gives the real figure.
