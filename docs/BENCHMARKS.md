# Measurements on the PocketCHIP

Unless a section, table or sentence gives another date, figures are from the
real device on 2026-11-25. The first measurements, of the hardware prototype,
were taken with the Xfce desktop running in the background (the worst case;
the finished instrument runs without it), on USB power, over SSH. Sound was
muted at the output stage with `--mute`, which still computes the voice.
Reproduce with:

```bash
ssh pocketchip '~/fragments-dev/build/fragments-proto --demo --mute --no-grab --timeout 60'
```

`--demo` moves a synthetic touch continuously, so the UI redraws at its
30 fps cap for the whole run.

## Build

| | |
|---|---|
| Clean native build of the hardware prototype (7 C++ files + 1 C file) | 25 s |
| Incremental build after touching two files | 9 s |

The tree has grown since: a clean build of 7d15952 compiles 49 C++ files and
1 C file; its time has not been recorded. Native compilation is fast enough;
cross-compilation is not needed yet.

## Audio

| Period × periods | Buffer | Run | Underruns |
|---|---|---|---|
| 128 × 4 | 11.6 ms | 12 s | 2 |
| 256 × 4 | 23.2 ms | 5 s | 1 |
| 256 × 4 | 23.2 ms | 12 s | 0 |
| 256 × 4 | 23.2 ms | 45 s | 0 |
| 256 × 4 | 23.2 ms | 45 s | 0 |
| 256 × 4 | 23.2 ms | 60 s | 2 |
| 512 × 4 | 46.4 ms | 12 s | 0 |

Underruns at 23 ms are sporadic: most runs have none, some have one or two.
They follow background activity on the device, not the length of the run.
The run log now records the time of each underrun (`underruns at t = ...`).

- **Voice cost:** one phase-modulation voice (two interpolated table lookups
  per sample, integer per-sample path) takes about **0.6 % of a block** — the
  synthesis budget is generous.
- **The problem is scheduling, not DSP.** In the 60 s run a single block took
  125 ms of wall time (2156 % of a block) and the UI saw a 184 ms frame in the
  same run. Stalls of 75–300 ms in one thread or the other showed up in most
  runs, with or without an underrun. The likely source is NAND background maintenance
  (`ubihealthd` showed 7 % CPU bursts) on a non-preemptible kernel.
- No buffer that is playable for an XY pad survives a 125 ms stall, so buffer
  size alone is not the answer.

**Resolved (2026-11-25): the dropouts are the NAND health daemon.**
`ubihealthd` reads one 2 MB flash block every 42.3 s, and each read freezes
every user process for 200–450 ms. A 23-minute session underran on a steady
41.6–42.0 s beat, and a direct probe caught two stalls of 442 ms and 216 ms
exactly 41.96 s apart, each while `ubihealthd` was using CPU. Details and
evidence: [HARDWARE.md](HARDWARE.md#nand-health-daemon--the-cause-of-the-audio-dropouts).

So the earlier guesses in this file were wrong in the remedy: real-time
priority cannot help, because the stall is inside the kernel, and no playable
buffer covers 450 ms. The fix is to pause the daemon while the instrument is
playing and resume it afterwards; the launcher now does this (approved by the
owner).

| Session | Length | Daemon | Underruns | Worst block |
|---|---|---|---|---|
| before | 1392 s | running | 85 (a steady 42 s beat, plus bursts while the dev server was compiling on the device) | 381 ms |
| after | 259 s | paused | 1 (at 92.5 s) | 20 ms |

The periodic dropout is gone. The one remaining underrun came from an
ordinary 20 ms scheduling delay with the UI redrawing continuously (4365
frames in the session); that kind is within reach of a slightly larger buffer
(256 × 6 = 35 ms) or real-time priority for the audio thread. Neither has
been tried yet.
(That 23-minute session logged 85 underruns in total; many of the others fell
while the development server was compiling on the device at the same time.)

## Generator and sequencer (phase 5)

Checked by `fragments --selftest` on the device:

- 600 phrases (five methods × three lengths × forty seeds): every note inside
  the chosen range, every phrase starts on a note and has at least two, no
  note overruns the next.
- Sequencer at 120 BPM over one 16-step loop, rendered in 256-frame blocks:
  every step began within −1…+16 samples of its exact time (0.4 ms), and the
  loop wrapped on the right sample.
- The MIDI export parses as a valid format-0 file with the right note count,
  length and tempo.

A phrase played through the real pipeline was captured automatically with
`mode GENERATE` and its seed in the metadata. An attempt to confirm note
timing from that recording's waveform was inconclusive (legato notes with a
slow attack and reverb have no clean onsets to measure); the step counters
above are the timing evidence. How it *sounds* is untested.

## Recording and flash writes (phase 4)

60–76 second muted runs with a synthetic player, the health daemon running
(so two clusters of underruns on its 42 s grid are expected in each):

| How takes were written | Underruns | Where they fell |
|---|---|---|
| no recording (baseline) | 5–6 | the daemon's grid, plus one stray |
| straight to flash, synced every 8 s | 18 | every 8 s, 225 ms stalls |
| straight to flash, synced every 0.5 s | 16 | throughout |
| straight to flash, synced every 0.1 s | 11 | daemon's grid plus three while playing |
| in memory, flash only when quiet (shipped) | 10–12 | daemon's grid; the rest almost all in the rests |

- Any sizeable write to this NAND stops the whole system, just as the health
  daemon's reads do. Smaller, more frequent syncs help but do not cure it.
- Holding takes in memory and writing in the quiet between phrases removed
  the systematic dropouts. One earlier version still glitched four seconds
  after each save: the kernel was flushing the rewritten WAV header later.
  Updating the header, syncing the file and syncing the directory before
  closing fixed that.
- Shutdown used to underrun a dozen times while the last take was written;
  the sound is now stopped first.
- Not yet measured with the daemon paused and a person playing. With it
  running, one or two stray underruns per minute remain with or without
  recording, which is the level the UI redraw alone produces.

## Synth

`fragments --bench` renders five seconds of audio offline through each stage
and reports the median block time as a share of real time. Controls are kept
moving so coefficient updates are included. The limiter row times the limiter
alone on a test sine (the mean of 8600 blocks).

| Stage | CPU (2026-11-27, sixteen engines, five page-2/3 effects, the transparent limiter) |
|---|---|
| idle (no note; synth asleep) | 0.03 % |
| PURE / GLASS / DRIFT / DUST alone | 3.4 / 2.7 / 3.3 / 2.6 % |
| THROAT / MORPHO / ROOM / NAND / ACCORD alone | 5.0 / 4.3 / 6.2 / 2.9 / 4.5 % |
| WIRES / HIVE / SPIRAL / GHOST / BOUNCE / FROST / BITROT alone | 3.7 / 4.9 / 3.7 / 5.3 / 4.1 / 2.9 / 2.4 % |
| DRIFT + drive / filter / delay / chorus / reverb | 4.6 / 3.9 / 4.4 / 4.6 / 4.9 % |
| DRIFT + RUIN / SWARM (FX page 2) | 5.1 / 4.1 % |
| DRIFT + CATMAP / ZENO / XRUN (FX page 3) | 3.7 / 4.0 / 3.4 % |
| DRIFT + every effect, all three pages | 13.7 % |
| THROAT / MORPHO / ROOM / NAND / ACCORD + every effect | 15.8 / 14.9 / 17.0 / 13.5 / 15.2 % |
| WIRES / HIVE / SPIRAL / GHOST / BOUNCE / FROST / BITROT + every effect | 15.9 / 16.3 / 14.5 / 16.3 / 15.0 / 13.4 / 12.9 % |
| DRIFT + every effect, default FPU mode | 16.6 % |
| The output limiter alone: below the knee / 60 % of samples over it / the old curve (`--old-limiter`) | 0.41 / 1.6 / 1.2 % |

Measured on the merged build (`0.1.0+c6680a2`), two runs, each figure the
mean of the two medians; they agreed within 0.35 points except WIRES + every
effect (16.4 and 15.4 %) and the default FPU mode case (16.3 and 16.9 %).

"Alone" includes the shared voice and output stage (envelope, memory tap,
DC blocker, limiter), not only the engine. (The 0.6 % under [Audio](#audio)
is the prototype's integer voice, not PURE, which is a float engine.) The
heaviest realistic case, ROOM with every effect on all three pages, uses
under a fifth of the CPU. Worst-block figures were measured with the flash
health daemon running and are not meaningful (on 2026-11-26 one case showed
a 3202 % block, a stall of the whole system, not the DSP).

The day before, with the old limiter (`soft_clip` on every sample), every
case cost about 0.75 points more: DRIFT + every effect 14.5 %, ROOM + every
effect 17.8 %. Earlier that day, with nine engines and two page-2 effects:
DRIFT + every effect 12.4 %, the module's engines + every effect 12.0–15.4 %.

Before the module (2026-11-25): PURE 3.8 %, GLASS 3.1 %, DRIFT 3.7 %,
DUST 3.1 %, DRIFT + all five effects 9.3 %.

- Each effect of the first page costs roughly what it adds to DRIFT alone in
  the table above: drive 1.3 %, filter 0.6 %, delay 1.1 %, chorus 1.3 %,
  reverb 1.6 %. On 2026-11-25 these were 1.1, 0.5, 1.1, 1.3 and 1.6 %, and
  the stereo output stage accounted for the rest.
- **RunFast mode** (flush-to-zero, default NaN) lets the Cortex-A8 run scalar
  float maths on its NEON pipeline: about 17 % cheaper (DRIFT + every effect
  13.7 % against 16.6 % in the table above; about 20 % on 2026-11-25), and no
  denormal slow-downs. The audio thread enables it for itself only.
- One voice with every effect on all three pages uses under a fifth of the
  CPU (12.9–17.0 %, the table above). Polyphony of three or four voices
  looks affordable, since the effects would stay shared and each voice adds
  one engine's cost (2.4–6.2 % alone); it should still be measured before it
  is promised.

### The module's engines and effects (2026-11-26)

Each was built and measured on its own in the offline lab (`tests/lab`,
2000 blocks of 256 frames, the FPU in RunFast mode). Medians are stable;
worst blocks on the shared device were dominated by other processes running
at the same time (the bypass path and DRIFT, timed alongside as controls,
showed the same spikes), so the 95th percentile is given instead.

| Engine / effect | Median | 95th percentile | Budget |
|---|---|---|---|
| THROAT | 2.9 % | 3.2–5.6 % | 6 % |
| MORPHO | 2.3–3.6 % (4.8 % at A5, WARP 0, GROWTH 1) | 3.5–6.4 % | 6 % |
| ROOM | 3.3–3.7 % | — | 6 % |
| NAND | 1.1 % | 2.4 % | 6 % |
| ACCORD | 2.8–4.0 % | 4.5–5.6 % | 6 % |
| RUIN (effect) | 1.5–1.7 % | 1.9–2.7 % | 3 % |
| SWARM (effect) | 0.7 % | 1.4–1.8 % | 3 % |
| *second batch, final code, one after another on a quiet device:* | | | |
| WIRES | 1.8 % (3.1 % in the whistle crossfade, MIDI 89–95) | 3.1–3.3 % | 6 % |
| HIVE | 2.6–2.8 % | 4.2–4.5 % | 6 % |
| SPIRAL | 1.3–1.7 % | 2.5–3.1 % | 6 % |
| GHOST | 3.3–3.8 % | 4.8–5.4 % | 6 % |
| BOUNCE | 2.4–3.5 % | 5.0–6.5 % | 6 % |
| FROST | 0.7–1.2 % (2.8 % at MIDI 99, its generation cap) | 2.2–2.6 % | 6 % |
| BITROT | 0.5–0.6 % | 1.4–1.6 % | 6 % |
| CATMAP (effect) | 0.28 % | 0.6 % | 3 % |
| ZENO (effect) | 1.0 % | 1.2 % | 3 % |
| XRUN (effect) | 0.1–0.6 % | 1.3–1.9 % | 3 % |

Levels of the engines' 24-second lab tours all sit between −10.5 and −16 dB RMS, next
to DRIFT; every one passed the lab's 189 extreme-setting cases (worst raw peak
1.0–1.73 for the first batch, 0.95–1.92 for the second, limit 4; per channel
at most 2.34) with no DC and no blow-ups. The 95th percentiles of the second
batch are mostly the blocks that publish a picture (about 30 times a second). In the instrument, a module
engine with every effect on all three pages costs 12.9–17.0 % (`fragments
--bench`, the [Synth](#synth) table above). The title bar's audio load reads higher (about 20–23 % in the
screenshots) because it is wall-clock time and the UI redraws the engine's
picture on the same core.

### Checking sounds without ears

The development server cannot hear anything, so `fragments --render DIR`
plays a fixed phrase through each factory sound offline and
`tools/analyze_wav.py` reports level, DC offset, stereo difference, the pitch
of the first note and the tail decay. On 2026-11-25 all eight sounds were
within −11.7 to −17.8 dB RMS, had no DC offset, started on D3 (147 Hz; the two
GLASS sounds read lower because their partials are deliberately inharmonic),
differed between left and right, and decayed cleanly. That shows the DSP is
numerically sane. It says nothing about whether it sounds *good*.

## Output limiter (2026-11-26)

The output stage ends in a limiter that keeps every sample within full
scale. Until this change it was `soft_clip`, x(27 + x²)/(27 + 9x²), applied
to every sample. That curve has no linear part, so it added third-order
distortion to every sound at every level. Three engine builders of the
module's second batch measured it: in their lab renders, whose WAV writer
used the same curve, SPIRAL's pure sines got products 41 to 45 dB down and
HIVE's twelve sines an intermodulation floor at −57 to −60 dB; GHOST got
back the fundamental it removes. (From raw lab output through the old curve
at the default volume, the strongest product is −39 dB for SPIRAL and −52 dB
for HIVE: the table below.) Now it is `output_limit`
(`src/audio/tables.h`): exactly linear up to 0.7 (−3.1 dBFS), then the same
curve scaled into the last 3 dB, reaching full scale with zero slope at 1.6
(+4.1 dBFS). Nothing was heard; everything below is measured.

**Method.** A scratch build of `fragments --render` (not committed) streamed
the signal just before the limiter (after the DC blocker, before the volume)
over SSH, for every factory sound of both batches (the second batch from
`ff782c5`). Every candidate therefore processed identical audio offline.
GHOST, SPIRAL and HIVE were also captured alone from the lab, with the WAV
writer switched to raw floats. *Distortion* is the energy a gain fitted
every 512 samples cannot explain (harmonics, intermodulation, clicks), as a
share of the output; *none* means the output was bit for bit the input.
*Loudness* is ITU-R BS.1770 integrated loudness (LUFS). The volume taper is
2v²: the default volume 0.6 multiplies the voice by 0.72, 0.8 by 1.28, 1.0
by 2. Then the new build's own `--render` output was checked against this
model: for all 16 factory sounds of this branch, every sample is exactly
`output_limit` of the captured signal, converted as the synth does. With
`--old-limiter` every sample is exactly the old curve, and those files are
byte for byte the ones the build before the change writes.

**A sine at the limiter's input** (third harmonic, dB re the fundamental):

| Input peak | −12 dB | −9 dB | −6 dB | −3 dB | −2 dB | 0 dB | +3 dB | +6 dB |
|---|---|---|---|---|---|---|---|---|
| old | −47 | −41 | −35 | −29 | −28 | −24 | −19 | −15.5 |
| new | none | none | none | < −120 | −61 | −33 | −18 | −13 |

**The engines that found it** (raw lab output times the synth's gains):

| | Volume 0.6 (default), old → new | 0.8 | 1.0 |
|---|---|---|---|
| GHOST, A2, LIFT 0.30: harmonics 1/2/3 re 4 | −42/−35/−31 → −115/−109/−105 (the engine's own floor) | −33/−26/−22 → −45/−39/−36 | −27/−21/−16 → −27/−22/−18 |
| SPIRAL, tour D3: strongest product re strongest partial | −39 → none | −30 → −86 | −23 → −31 |
| HIVE, D3 held: strongest product re strongest partial | −52 → none | −43 → −90 | −36 → −46 |

The lab's WAV writer goes through the same limiter. Its gain (0.98) is that
of volume 0.7, where GHOST peaks at 0.82 and just touches the knee: in the
lab's own WAV of the case above, harmonics 1/2/3 sit at −74/−68/−66 dB,
against −37/−30/−26 dB for the same capture through the old writer.

**Every factory sound** (the phrase of `--render`; the last eight are the
module's second batch, measured on its branch):

| Sound | Input peak at 0.6 | Distortion old → new (dB) | Output peak | Loudness (LUFS) | At volume 1.0: distortion | Loudness |
|---|---|---|---|---|---|---|
| DRIFT PAD | 0.97 | −31 → −54 | 0.77 → 0.92 | −11.5 → −11.1 | −17 → −17 | −4.5 → −3.4 |
| GLASS BELL | 0.69 | −35 → none | 0.61 → 0.69 | −12.4 → −12.1 | −20 → −21 | −5.0 → −3.9 |
| PURE LEAD | 0.65 | −36 → none | 0.58 → 0.65 | −9.4 → −9.1 | −21 → −21 | −2.3 → −1.0 |
| DUST RADIO | 0.56 | −39 → none | 0.51 → 0.56 | −13.4 → −13.3 | −23 → −29 | −5.5 → −4.5 |
| SUPERSAW | 0.61 | −37 → none | 0.55 → 0.61 | −12.8 → −12.6 | −21 → −23 | −5.2 → −4.1 |
| FM METAL | 0.61 | −36 → none | 0.55 → 0.61 | −8.8 → −8.5 | −21 → −21 | −1.6 → −0.2 |
| SINE CHOIR | 0.82 | −33 → −79 | 0.69 → 0.81 | −11.0 → −10.6 | −18 → −18 | −3.9 → −2.8 |
| NOISE WIND | 0.68 | −39 → none | 0.60 → 0.68 | −15.5 → −15.4 | −23 → −26 | −7.6 → −6.7 |
| SYGYT | 0.67 | −36 → none | 0.59 → 0.67 | −11.6 → −11.3 | −21 → −23 | −4.0 → −2.8 |
| KARGYRAA | 0.73 | −35 → −128 | 0.63 → 0.73 | −12.1 → −11.9 | −19 → −21 | −4.5 → −3.4 |
| MITOSIS | 0.79 | −35 → −94 | 0.67 → 0.79 | −11.8 → −11.5 | −20 → −21 | −4.1 → −3.1 |
| HEARTBEAT | 0.68 | −37 → none | 0.60 → 0.68 | −13.1 → −12.8 | −22 → −25 | −5.2 → −4.2 |
| I AM ROOM | 0.68 | −37 → none | 0.60 → 0.68 | −13.6 → −13.4 | −22 → −24 | −5.8 → −4.8 |
| BELL ROOM | 0.67 | −36 → none | 0.59 → 0.67 | −12.1 → −11.9 | −21 → −23 | −4.5 → −3.4 |
| BIT ROT | 0.64 | −36 → none | 0.57 → 0.64 | −11.8 → −11.5 | −21 → −22 | −4.4 → −3.2 |
| FROG CHOIR | 0.84 | −37 → −72 | 0.70 → 0.84 | −15.0 → −14.8 | −22 → −25 | −7.2 → −6.2 |
| AEOLIAN | 0.61 | −38 → none | 0.55 → 0.61 | −13.4 → −13.1 | −23 → −27 | −5.5 → −4.5 |
| MURMURATION | 0.60 | −38 → none | 0.54 → 0.60 | −13.6 → −13.4 | −22 → −28 | −5.6 → −4.7 |
| ENDLESS | 1.02 | −32 → −53 | 0.79 → 0.94 | −12.9 → −12.6 | −18 → −18 | −5.5 → −4.5 |
| SUB GHOST | 0.63 | −31 → none | 0.56 → 0.63 | −13.5 → −13.1 | −16 → −17 | −6.1 → −5.2 |
| UNDERTONE | 0.53 | −41 → none | 0.49 → 0.53 | −16.3 → −16.2 | −25 → −32 | −8.5 → −7.4 |
| BOILING ICE | 0.58 | −39 → none | 0.53 → 0.58 | −12.4 → −12.3 | −23 → −29 | −4.4 → −3.5 |
| LEAKY PAGE | 0.58 | −36 → none | 0.53 → 0.58 | −13.4 → −13.2 | −20 → −23 | −5.6 → −4.7 |
| CAT DREAM | 0.51 | −41 → none | 0.47 → 0.51 | −14.0 → −13.8 | −25 → −30 | −6.0 → −5.1 |

- At the default volume 18 of the 24 sounds never reach the knee and come out
  bit for bit. The other six bend only their highest peaks, at −53 dB or less
  instead of −31 to −37 dB. DRIFT PAD and ENDLESS already peak around full
  scale before the limiter. Everything is 0.1–0.4 LU louder, because the old curve
  compressed even quiet signals: 0.5 came out as 0.47.
- At volume 1.0 the peaks reach +3 to +9 dB over full scale and both curves
  saturate. The new one is between 0.5 dB more (DRIFT PAD) and 7 dB less
  distorted, and 0.9–1.3 LU louder.
  Its top is narrower (full scale at +4.1 dBFS instead of +9.5 dBFS), so the
  most driven peaks are flattened sooner. Weighted towards the high
  harmonics (n²/4), a sine driven 6 dB over full scale is 2.5 dB harsher
  than with the old curve. At full scale and below it is cleaner.
- Peaks never exceed ±1. The selftest's eight seconds with the volume, the
  engine's controls and every effect at maximum (the filter half open;
  attack, release, glide and delay time at their shortest) still pass for
  every engine.
- `tools/analyze_wav.py` on the renders: pitch, brightness and the
  left/right difference are unchanged. The old curve also left a DC offset
  of up to 0.08 % of full scale on sounds with lopsided peaks (BIT ROT
  +0.083 %, FROG CHOIR −0.062 %, DRIFT PAD −0.033 %), because it sits after
  the DC blocker. With the new limiter all 16 are within ±0.005 %, and so are
all 24 of the merged build's renders (2026-11-27: −11.4 to −18.6 dB RMS,
peaks 49–92 % of full scale).

**Designs that were measured and not chosen** (same captures):

- *A soft knee from −6 dBFS (0.5).* Every factory sound crosses it at the
  default volume (input peaks 0.51–1.02): −43 dB (DRIFT PAD) to −176 dB. A
  knee at 0.6 is in between. The knee at 0.7 was the cleanest on every
  sound at every volume from 0.5 to 0.8. At 1.0 all three saturate and are
  within 2.7 dB of each other.
- *A peak limiter with a gain envelope* (instant peak detection, 2 ms
  attack, 40 ms hold, 200 ms release; ceilings 0.7 and 0.85, with a knee for
  the attack's overshoot). Steady tones stay clean at any volume: GHOST at
  volume 1.0 kept its floor at −115 dB. But at volume 0.8 it was reducing the
  gain for up to 75 % of a sound, by up to 8 dB, and at 1.0 for 47–86 % of
  every sound, by up to 12 dB: pumping. The top of the volume control also
  stopped getting louder: at 1.0 it was 1.7–5 LU quieter than the knee. On
  HIVE at volume 1.0 its gain riding left more products than the knee (−30 dB
  against −46).

**CPU** (`fragments --bench` on the device, the build before the change and
this one, interleaved, two runs each; the medians agreed within 0.25 points):

| | Before | After |
|---|---|---|
| PURE / GLASS / DRIFT / DUST alone | 4.16 / 3.41 / 4.06 / 3.40 % | 3.40 / 2.65 / 3.30 / 2.64 % |
| THROAT / MORPHO / ROOM / NAND / ACCORD alone | 5.80 / 5.10 / 6.99 / 3.61 / 5.28 % | 5.04 / 4.34 / 6.23 / 2.84 / 4.51 % |
| DRIFT + every effect | 12.7 % | 11.9 % |
| ROOM + every effect (the heaviest case) | 16.0 % | 15.1 % |
| The limiter alone, stereo, below the knee | 1.14 % (the old curve, at any level) | 0.42 % |
| The limiter alone, 60 % of the samples over the knee | 1.14 % | 1.59 % |

The old curve paid two divisions per frame at every level. The new one is a
comparison per sample until a peak crosses the knee, so the instrument got
about 0.75 points cheaper at normal levels; the [Synth](#synth) table above
was re-measured with the new limiter after the merge (2026-11-27) and shows
the same saving in every case. When played loud, the knee
costs at most 0.45 points more than the old curve did. The last two rows are
new lines of `--bench`.

## UI

| | |
|---|---|
| Full pad + footer redraw (93 000 px fill, ~45 lines, text) | 3.8–5.1 ms average |
| Process CPU at 30 fps continuous redraw + audio | ~10 % |
| Present (dirty-rectangle `memcpy` to `/dev/fb0`) | included above |

The instrument (phase 3) caches the static pad and blits it, then draws the
moving parts: 4.2 ms per frame on average while a finger is moving, most of
it two full-pad memory copies (cache → backbuffer → screen). Restoring only
the regions that changed is the obvious next saving.

The prototype repaints the whole pad on every change. The real instrument
should repaint only what moved (crosshair, readouts), which this measurement
suggests would bring UI cost to around 1 ms per frame.

## Memory

Process resident size of the hardware prototype: 2.5 MB. System: ~370 MB
available with the desktop up. The instrument's resident size has not been
measured; it is larger, since it faults in its sound and recording buffers at
start-up (the synth's memory ring, RUIN's tape and the recorder's history are
2 MB each).
