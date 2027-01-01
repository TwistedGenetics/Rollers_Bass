Rollers_Bass

TASK: Port Rollers to my Akai MPC Sample as a synth plugin for MPC SXL.

- Repo: TwistedGenetics/Rollers_Bass. Keep the existing NTS-1 mkII and microKORG 2 builds working.
- Akai's stock firmware doesn't run instruments on the MPC Sample, so this targets MPC SXL.
- First read TwistedGenetics/Crafty-Synth. Its MPC Sample port already works in SXL on my unit. Reuse its plugin format, build and packaging.
- Reuse the Rollers DSP. Don't rewrite the sound.
- Add what the synth supplied around the oscillator: amp envelope, filter, glide, mono/legato, velocity and pitch bend.
- Screen: big, high-contrast text, three controls per page matched to K1/K2/K3. Page 1 = the three most important sound controls.
- Include 16 jungle/DnB bass presets.
- Check: no clicks, no stuck notes, correct tuning, safe output level, CPU use.
- Build on GitHub-hosted runners. I don't install compilers on my MacBook.

UPDATE 2026-12-31: plan and pages approved; use the band-limited saws (bandlimited-osc) for the MPC version only.

Build it and give me a test release with SD card install steps and a short test checklist. Don't claim it works on hardware until I've tested it.
