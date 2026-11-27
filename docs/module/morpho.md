# MORPHO (engine)

Design proposal (lens: voice-body), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. Where these notes speak of the device's speaker, read a single speaker or earbuds on that jack: what they say about a mono sum still applies to one.

**A living Turing pattern is the oscillator. A 64-cell Gray-Scott reaction-diffusion organism lives on a ring and is born from what the instrument played four seconds ago. It then divides, throbs like a heart, breathes and boils, and the ring is scanned at the note's pitch, so you hear life happen and can freeze it at any moment.**

## Why it is unusual

Closest existing things: scanned synthesis (Verplank, Mathews and Shaw, 2000; Csound 'scans', a slowly moving mass-spring table); wavetable morphing (PPG/Waldorf, Serum); Casio CZ phase distortion (used here for the WARP read); cellular-automaton oscillators in a few Eurorack/VCV modules; and reaction-diffusion as visual art (Karl Sims). No instrument uses a morphogenesis model as its oscillator; this is Turing's 1952 mechanism for stripes and spots. Here the timbre's evolution is not an LFO or an envelope but the organism's own life cycle. Every stage was found and verified on a 64-cell ring in a prototype: one cell, mitosis, a throbbing lattice, colliding travelling waves, chaos, and extinction with rebirth. Its genome comes from the instrument's own memory. It is not a plain wavetable: the table is alive, and the read is phase-warped so the note's pitch holds while the creature changes. It also fits 'I AM': Turing, life arising from computation.

## Algorithm

MODEL: 1-D Gray-Scott on a ring of N = 64 cells, explicit Euler. Du = 0.2, Dv = 0.1 (cells^2 per time unit), dt = 2. Du*dt = 0.4 < 0.5, so it is stable.

STATE (members, nothing allocated): float u[2][64], v[2][64] (double buffer); read tables r_old[65], r_new[65] (with a guard cell); mip copies r32[33], r16[17]; uint32 phase; float m, agc, step_acc, xf; Lcg rng; bool need_seed; an inoculation cooldown and counter; float kymo[16][32]; scope counters.
reset(): u = 1, v = 0, need_seed = true.

FEED PATH: linear interpolation between anchors (FEED, F, k), all verified alive in the prototype:
- 0.00 (0.040, 0.0625) CELL: one stable pulse.
- 0.30 (0.034, 0.058) MITOSIS: the pulse splits 1 -> 2 -> 4 and settles into a 4-pulse lattice after about 800 steps.
- 0.55 (0.026, 0.052) HEART: the lattice throbs with a period of about 700 steps.
- 0.80 (0.018, 0.050) BREATH: counter-travelling pulses collide, annihilate and re-nucleate on a cycle of about 650 steps.
- 1.00 (0.022, 0.049) FEVER: irregular spatiotemporal chaos.
Just off the path (lower F, higher k) the organism dies; that corner is a fractal extinction boundary, and the path is the safety rail.

PER BLOCK:
1. (F, k) = path(a1). cu = Du*dt, cv = Dv*dt, cF = F*dt, cK = (F+k)*dt.
2. Steps: step_acc += 6*b1^2; S = floor(step_acc); step_acc -= S. That is 0..6 steps per block; GROWTH 0 freezes.
3. S times, for every cell i (neighbours wrap; peel cells 0 and 63 out of the loop instead of using %):
   lu = u[i-1] + u[i+1] - 2u[i];  lv = v[i-1] + v[i+1] - 2v[i];  q = dt*u[i]*v[i]*v[i];
   u'[i] = u[i] + cu*lu - q + cF*(1 - u[i]);  v'[i] = v[i] + cv*lv + q - cK*v[i];  then swap buffers.
4. Health: sv = sum(v). If !(sv == sv) or sv > 40, re-initialise (a NaN or blow-up guard; never triggered in testing). If sv/64 < 0.003 the organism is extinct: inoculate 2 blobs at rng positions (deterministic rng) and count the rebirth for the display.
5. Inoculation (a blob = 5 cells set to u = 0.5, v = 0.25):
   - On the first triggered block after reset(), seed from memory. Take 64 samples from the MemoryRing starting 4.0 s back with a stride of 37 samples; s_i = |x_i| / max|x|; every cell with s_i > 0.6 is inoculated. If max|x| < 1e-3 (memory still silent), use one blob at cell (7*round(pitch1)) & 63. So each note's creature is born from what you played four seconds earlier.
   - On a trigger while already sounding (legato or re-strike), add one blob at (7*note + 13*count) & 63, at most every 150 ms and only while mean v < 0.15 (a capacity limit).
6. Read table: mean = sv/64; sd = sqrt(sum((v - mean)^2)/64); AGC target = 0.3/max(sd, 0.03), at most x6, ramped. r_new[i] = v[i] - mean.
   Anti-aliasing uses the effective scan rate f_eff = f0*(1 + 2*pi*m): apply 0, 1, 2 or 3 passes of a circular [1 2 1]/4 blur for f_eff below 300, 600, 1200 Hz or above. Above 700 Hz read the pairwise-mean 32-cell copy; above 1400 Hz the 16-cell copy. Guard cell: r[L] = r[0].
   The previous r_new becomes r_old, and the crossfade xf ramps 0 -> 1 across the block so changes in the organism never zipper at block rate.
7. WARP: m_end = 0.155*c1, ramped. Since m < 1/(2*pi), phi + m*sin(2*pi*phi) stays monotonic.

PER SAMPLE:
  inc += dinc; phase += inc;
  phi = phase*2^-32;  pos = (phi + m*sine_lookup(phase))*L;     // L = 64, 32 or 16
  i = (int)pos; fr = pos - i; i &= L-1;
  y  = lerp(r_old,i,fr) + xf*(lerp(r_new,i,fr) - lerp(r_old,i,fr));
  j = (i + L/4) & (L-1);  ys = the same read at j;
  out = y*agc;  side = 0.5f*(ys - y)*agc;
  m += dm; xf += 1/n; agc += dagc;
has_side() = true: the side signal is the same organism seen from a quarter turn away. A symmetric lattice gives no width, broken symmetry gives width, and it cancels on the mono speaker. Scope data is published every 6th block (about 30 Hz).

PROTOTYPE CHECK (pure Python; scratchpad/proto/voice_body/morpho_check.py, gs_path.py, gs_kymo.py, gs_grid.py):
- Along FEED 0..1 in steps of 0.05, 6,000 steps each with extinction re-inoculation: alive everywhere, with 3 rebirths at FEED 0.90 only.
- Ring sd ranges 0.05-0.18, which sets the AGC range. Motion is zero below FEED 0.4 (static timbres) and 0.06-0.12 above.
- dt = 2 reproduces the dt = 1 regimes at half the cost.
- Warped scan of a perfectly symmetric 4-pulse lattice: at m = 0 only harmonics 4, 8 and 12 sound (two octaves up). At m = 0.04 the fundamental is at -32 dB re the strongest harmonic, at m = 0.08 at -13 dB, at m = 0.12 at -5 dB: the pitch is anchored at the note.

## Controls

Suggested defaults: FEED 0.30, GROWTH 0.6, WARP 0.6.

A  FEED (0..1, along the curated (F, k) path; the slider readout can show the regime name: CELL / MITOSIS / HEART / BREATH / FEVER). This changes the climate, and the organism answers within about 0.1-2 s:
- a single stable cell, heard as a steady nasal buzz;
- the cell splits in two and in two again, and the tone brightens in steps;
- the result settles into a lattice that throbs like a heartbeat;
- that gives way to travelling pulses that collide and re-form, a sweeping, PWM-like breathing;
- then it boils. At the very top it occasionally goes extinct and is reborn: a gasp.

B  GROWTH (0..1; steps per block = 6*B^2, i.e. about 1,034*B^2 steps per second). This is the speed of life:
- 0 freezes the creature exactly as it is: the 'keep this accident' position.
- 0.25 is about 65 steps/s: a division takes about 10 s.
- 0.5 is about 260 steps/s: a breath every 2.5 s.
- 1 is about 1,030 steps/s: mitosis in under a second, HEART beating at about 88 bpm, chaos flickering.
Sweeping it is like scrubbing time.

C  WARP (0..1; m = 0.155*C, a CZ-style phase distortion of the scan). Immediate and click-free (ramped per sample).
- At 0 you hear the raw organism: a symmetric lattice of k cells sings at its k-th harmonic, so the voice 'cracks' upward as cells divide. This is deliberate and documented.
- Raising WARP pulls the fundamental back (measured -13 dB at 0.5, -5 dB at 0.8) and smears the organism's harmonic into a vocal formant.
- At 1 it is bright and nasal.

## Picture

grid 32 x 16: a kymograph, the classic picture of 1-D pattern formation. x = position around the ring (pairs of cells), y = time (newest row on top, one row every 4 publishes, about 0.13 s, so about 2 s visible), value = v concentration x 2.4. You watch:
- Y-shaped forks as cells divide (MITOSIS);
- vertical stripes that throb (HEART);
- X-shaped collisions of travelling pulses (BREATH);
- turbulent speckle (FEVER);
- after an extinction, a blank band and then fresh blobs.

pts (joined = true, 129 points): the ring drawn as a living cell membrane in the middle of the pad. Radius = 0.16 + 0.55*v(theta), with x scaled by 272/480 for the aspect ratio. It is a blob that grows lobes, pinches and splits, like a cell under a microscope.

wave[256]: the organism's body unrolled, v around the ring resampled from 64 cells. When WARP > 0.5 it shows the warped read of one cycle instead, i.e. the waveform you actually hear.

Why it is compelling: it is Turing's pattern formation running live in chunky pixel art, and the picture is the sound.

## CPU budget

Calibration (from BENCHMARKS.md, as for THROAT): about 14 cycles per scalar VFP op, so 6 % is about 1,360 cycles or about 95 ops per sample.

PLAYBACK per sample:
- phase float conversion: 2
- warp sine lookup: 5
- pos: 3
- index and fraction: 3
- four lerps: 8
- two old/new crossfades: 4
- side: 2
- AGC: 1
- three ramps: 3
About 31 VFP ops, about 430 cycles, about 1.9 %.

REACTION-DIFFUSION: about 20 VFP ops plus about 2 memory-op equivalents per cell-step, so 64 cells cost about 1,400 per step, or about 5.5 ops per sample for each step per 256-sample block. At GROWTH 0.5 (about 1.5 steps per block): about 8 ops, about 115 cycles. At GROWTH 1 (6 steps per block, the cap): about 33 ops, about 460 cycles, about 2.0 %.

PER BLOCK: mean and variance (128 ops), blur up to 3 passes (576), mip (96), table build (128): about 3.6 ops per sample, about 50 cycles. PER PUBLISH (30 Hz): kymograph row, 256-point wave, 129-point blob with 2 lookups each: about 15 cycles per sample.

TOTAL: typical about 610 cycles, about 2.7 %; worst case (GROWTH 1) about 960 cycles, about 4.3 %. Both are under 6 %, and the worst case is bounded because the step count is capped.

OPTIONAL NEON: the cell update vectorises 4 cells per float32x4, with vextq_f32 for neighbours, at about 300 cycles per step. That brings the worst case to about 2 %. It needs arm_neon.h intrinsics, because the Makefile has no -ffast-math and GCC 4.9 will not auto-vectorise float code into NEON.

Memory: about 3.5 KB.

## Discovery

- Every note grows a different creature, born from 64 samples of what the instrument played four seconds earlier (its own memory). The same phrase played twice grows the same creatures; a different phrase grows different ones. Your past playing is the genome.
- GROWTH = 0 is a 'keep' button for a timbre. The preset and take metadata then hold FEED, GROWTH and WARP; un-freezing lets it carry on living.
- FEED acts slowly: set the climate, listen to the organism adapt, and read the named regime to know where you are. The boundaries between regimes (for example around FEED 0.4-0.45, where the lattice starts to move) are full of one-off transitions worth capturing.
- Extinction and rebirth near the top of FEED produce unscripted gasps and re-entries.
- The stereo width works as a symmetry detector: a perfect lattice collapses to mono, chaos goes wide.
- A long DRONE with GROWTH around 0.3 becomes a piece that composes itself over minutes; the HEART regime pulses on its own, and it suits a rock opera about being alive.
- A fast legato line feeds new cells into the organism, so the timbre becomes a record of what you played.

## Risks and acceptance

- Extinction (the organism dies, giving silence): handled by automatic, deterministic re-inoculation every block. Verified alive along the whole FEED path (3 rebirths in 6,000 steps, all at FEED 0.9). Leaving the path, for example lower F, dies often; the path is the safety rail.
- Level swings (ring sd 0.05-0.18): sd-based AGC (target 0.3, floor 0.03, at most x6, ramped) keeps peaks around 1.0-1.2.
- Pitch: the scan frequency is exact (phase accumulator). The octave ambiguity of symmetric lattices at low WARP is a documented, controllable feature; the default WARP of 0.6 keeps the fundamental at -13 to -5 dB (measured).
- Aliasing: table content is limited by blur passes and the 32- and 16-cell mip copies, chosen from f0*(1 + 2*pi*m), plus linear interpolation. In the top octave the timbre gets duller rather than aliased.
- Block-rate zipper as the organism changes: removed by the old/new table crossfade.
- Numerical stability: Du*dt = 0.4 < 0.5; u and v stayed within [0, 1] in every run; a per-block NaN/blow-up check re-initialises.
- CPU: bounded at 6 steps per block (fixed worst case, about 4.3 %).
- The real risk is taste. Smooth patterns can sound hollow or dark at low notes. Mitigations: read v*(1 + 4v) to sharpen the pulses (1 op), raise WARP, and tune the five anchor points by ear. The gs_kymo.py and gs_grid.py scripts make retuning quick.

OFFLINE ACCEPTANCE:
- A 60 s FEED sweep at GROWTH 1: count extinctions, no NaN, sd within the AGC range.
- tools/analyze_wav.py pitch within 10 cents of the note in every regime at WARP 0.6.
- A click detector on fast WARP and FEED sweeps.
- --bench at GROWTH 1.

## As built (2026-11-26)

Implemented in `src/audio/eng_morpho.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently, fixed after review.

- Controls: FEED, GROWTH, WARP; defaults 0.50, 0.60, 0.60.
- Lab: CHECK PASSED: 0 failed, 0 warnings. This was re-run after all the fixes.
- 189 extreme cases had a worst raw peak of 1.61.
- Block-size independence: rms 0.2869 vs 0.2867.
- 60 s wandering hold: rms 0.246 then 0.265, dc 0.
- An empty ring and a mid-note reset are safe.
- Scope: wave 256, 129 joined points, grid 32x16.
- CPU (lab bench, median): 3.59 %.

- **FEED**: FEED: the organism's climate along the curated Gray-Scott (F,k) path CELL 0 -> MITOSIS 0.3 -> HEART 0.55 -> BREATH 0.8 -> FEVER 1.
- Below about 0.45 the creature settles into a static lattice of 2 or 4 pulses: a steady buzz that brightens in steps as cells divide.
- From 0.45 to 0.6 the lattice throbs.
- Around 0.8 travelling pulses collide and re-form: a slow, PWM-like breath with big swings in level and timbre.
- Near 0.9-1.0 it flutters or boils, with occasional extinction and rebirth (a gasp).
The organism takes about 0.1-2 s to respond.
- **GROWTH**: GROWTH: the speed of life, 6*B^2 Gray-Scott steps per 256 samples (0 to about 1030 steps/s). Sweeping it scrubs through time. At 0 the creature freezes exactly as it is (keep this timbre): notes neither replace nor feed it, so every note plays the same body. Every newborn creature still gets 0.35 s of fast birth growth (at least 4 steps per block), so a frozen setting never holds raw seed blobs. This covers the first seeding, extinction rebirths and NaN re-inits.
- **WARP**: WARP: CZ-style phase distortion of the ring scan, m = 0.155*C, ramped per sample.
- At 0 you hear the raw organism: a symmetric lattice of k cells sings at its k-th harmonic, and the fundamental is weak.
- Raising it pulls the fundamental back and smears the lattice harmonic into a formant: the fundamental sits about -5 dB from the strongest harmonic at 0.6.
- At 1 the fundamental is strongest, and the sound is bright and nasal.

### Differences from the design above

No new deviations. The earlier ones still stand:
1. Default FEED is 0.5, not 0.3. FEED 0.3-0.45 goes static within about 1.5 s, which the reviewer confirmed. src/core/settings.cpp already uses 0.50; docs/module/morpho.md should be updated to match by whoever owns it.
2. Memory seeding is sparser than the spec: at most 5 nuclei of 3 cells, at least 11 cells apart, at local peaks above 0.6*max.
3. A note after a pause re-seeds from memory, but only when GROWTH > 0.05. Legato blobs are added only when GROWTH > 0.05; this is new in this round and fixes the frozen-timbre defect. The capacity limit is mean v < 0.21.
4. Birth growth gives at least 4 steps per block for 0.35 s. It now also applies after extinction rebirths and NaN re-inits.
5. The table always has 64 knots, with 0-3 [1 2 1] blur passes. Above an f_eff of 850 Hz a short DFT keeps harmonics below 17 kHz. It now runs to H = (int)hc, the tapered top harmonic, and no longer computes one harmonic that is always discarded.
6. Side = 0.5*(read at +quarter turn - read at -quarter turn).
7. AGC: gain = min(0.55/sd, 1.25/peak, 14).
8. Steps are scaled by n/256, with 8 Hz DC blockers.
9. Read values are sharpened as v*(1+4v).
Tag: I now report 'LIVING TISSUE', which matches src/core/settings.cpp, rather than the earlier 'MORPHOGENESIS'.

### Review

Not approved at first; the fixes are described above. MORPHO is genuinely remarkable and, apart from one fault, solid. I verified each point in the lab myself.

### Known issues

Fixes in this round:
- (major) GROWTH 0 no longer stamps blobs into the frozen creature.
- (minor) Rebirth and NaN re-init now start birth growth.
- (minor) The DFT has one harmonic less.
- (minor) build_table skips all its work when the organism has not changed and f_eff is the same. A dirty_ flag is set by steps(), blob() and clear_organism(); in that case r_old_ = r_new_ and rd_ = 0. This makes a frozen creature at a steady pitch nearly free.
- (minor) The DFT loops use a sin_ table and incremental indices.

1. CPU (medians on the device):
   - Defaults: D3 2.28 %, A5 3.59 %. All macros at 1: 2.90 %. All at 0: 1.95 %.
   - Reviewer's heavy case (bench --a 1 --b 1 --c 0, A5): 4.71 % in two runs, against 4.82 % before. The 95th percentile in the quiet run was 6.27 %.
   - FFT option (c) was not done. The median is within the 6 % budget, and the bench timer seems quantised (2.90 / 4.71 / 1.95 repeat exactly), so small gains do not show.
2. Worst-block numbers are still dominated by device noise:
   - Identical runs gave 7.7 % to 180 % for one case and 92 % to 1397 % for the defaults D3 case.
   - DRIFT shows the same spikes (91 %), according to the reviewer.
   - The 7.7 % reported is the quietest all-macros-at-1 run.
   - Please re-bench on an idle device.
3. reset() clears the creature, so a frozen timbre survives only while the synth stays awake.
4. A note after a pause re-seeds by design when GROWTH > 0.05.
5. FEED 0.3-0.45 still ends in a static symmetric lattice that is mono. The reviewer's 'metabolism' idea was not implemented, because it is a feature, not a defect, and it would change every regime.
7. Resolved in integration: MORPHO is registered in `src/audio/module.h`, `src/core/settings.cpp` and the `Makefile` (its builder left them alone, as instructed). The tag 'LIVING TISSUE' and defaults 0.50/0.60/0.60 in settings.cpp match this report.

### Addendum (2026-11-26): notes after a pause that did not reach sleep

Audited because the reviews of the module's second batch found this kind of defect in five of its seven engines. The synth snaps pitch and macros to their targets while its envelope is below 1e-4, but resets the engine only on a wake from sleep (with the effects on, 1.6 s after the sound died, 8 s after a page-2 or page-3 effect ran), and while awake it keeps writing silence into the memory. Measured on the device with a harness that runs the real `Synth` around the engine: note A (MIDI 50, 3 s), a pause of 0.5-10 s, note B (MIDI 57); release 0.40 / 0.62 / 0.75; effects off, on, on with SWARM, on with RUIN. The reference is the same timeline with the engine reset at B, as after a sleep.

- Defect 1: a note the synth re-aimed without a reset carried the last note's scan into the new creature: its AGC gain, its warp depth (ramped from the old value across the first block) and its read table (crossfaded out across the first block). Against the reference, the first 10 ms of such a note came out 1.0-5.6 dB louder (74 re-aimed cases), converging within 30 ms.
- Fix 1 (`render()`, `restart_playback()`): a block whose start values differ from the last block's end values (NaN never counts) restarts the scan exactly as `reset()` does: the table fades in from silence, the warp from 0, the gain from 1, the DC blockers from rest. The creature itself is kept: a note after a pause grows a new one as before, and a frozen creature (GROWTH 0) survives as long as the synth stays awake.
- Defect 2: the seed window reads the memory four seconds back. After a pause the synth had often filled that window with silence, and the seed fell back to the single blob meant for an empty memory: 8 of the 96 notes that grew a new creature after a pause (the engine's own `seed_from_memory()` run on the same memory): 6 of 24 with SWARM keeping the synth awake, one each with RUIN, with the effects on, and in an effects-off sleep with the long release (0.75), whose last 4 s were all tail below 1e-3.
- Fix 2 (`seed_from_memory()`): if that window is silent, the four seconds are counted from where the sound stopped (a scan for the newest sample above 1e-3: one cache line every 2048 samples, at most 256, tested as integer bit patterns like NAND's scan), so a pause reads the same awake as asleep. The window itself is unchanged whenever it holds sound.
- After: a re-aimed note matches the reference from its first sample (+0.0 dB in every window, 74 cases). 95 of the 96 notes grow their creature from memory: all 72 with the effects off, on and with SWARM, and 23 of 24 with RUIN (in the last, RUIN's fading loop stays the newest sound above 1e-3, and four seconds before it the memory holds only that loop, below 1e-3). The block that grows a creature after such a pause costs at most 0.38 ms, 6.5 % of a 256-frame block, and 0.33 ms for a full ring silent end to end (caches evicted, the minimum of 7; 0.17-0.27 ms before, when the silent window gave the blob). A first version of the scan, with float compares and twice the probes, cost 0.90 ms there.
- Notes struck in an audible release (the opposite case) were already clean and are unchanged: over 150 onsets in sequencer phrases with rests (12 phrases at 90-167 bpm, blocks split as `Sequencer::render()` splits them), the third difference in the onset piece against the note's own is 1.01x on average for pieces of 1-15 samples, 0.73x for 16-63 and 1.06x for 64-255 (worst 2.30x, 1.79x, 3.07x): no dependence on the piece length, so the per-block crossfade to a new creature does not click.
- Lab: CHECK PASSED, 0 failed, 0 warnings (defaults 0.50 / 0.60 / 0.60), the same figures as above.
