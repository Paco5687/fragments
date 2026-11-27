# ZENO (effect)

Design proposal (lens: illusion), prototyped by its designer in Python before being proposed.

**A Risset eternal-accelerando tremolo: whatever you play pulses faster and faster forever (or slower and slower), and never actually gets faster.**

## Why it is unusual

Tremolos, slicers and gates run at a fixed or tempo-synced rate. Shepard risers fake an endless rise in pitch only. Risset's eternal accelerando, the rhythmic twin of the Shepard-Risset glissando (later studied as 'Risset rhythms'), exists as research patches and drum-programming tricks, never as a two-knob effect on an instrument.

Here five pulse layers an octave of tempo apart are all derived from one master phase by bit shifts. Their beats therefore stay exactly nested through every re-indexing, which makes it cheap enough (about 1 %) for a 2016 handheld. It works on any engine, mono-compatible, and is the time-domain partner of SPIRAL: SPIRAL plus ZENO gives a sound that rises and accelerates forever.

## Algorithm

State:
- uint32 Th: phase of the slowest layer, the master
- uint32 B: completed master cycles, used for parity
- float phi in [0, 1), D, makeup, smoothed gains gl and gr
- control interpolation endpoints
- a tick counter that runs across blocks
- bool was_gate

Constants:
- NL = 5 layers, R_LO = 0.5 Hz, control tick = 16 samples.
- Pulse p(theta) = (0.5 + 0.5*cos(2*pi*theta))^3: about 30 % duty, mean mu = 0.3126, mean square m2 = 0.1565 (measured).
- Window w_k = sin^2(pi*(k + phi)/NL); the sum of w_k is NL/2 always.
- Pan lambda_k = 0.5 + 0.25*cos(pi*(k + phi)). It is continuous through re-indexing; see the risks.
- At phi = 0 the layers run at 0.5, 1, 2, 4 and 8 Hz, with the weight peaking at 2-4 Hz.

Per block:
- D target = amount^0.7, ramped.
- RUSH: x = 2*aux - 1. v = 0 if |x| < 0.06; otherwise v = sign(x)*0.3*((|x| - 0.06)/0.94)^1.5, in tempo-octaves per second (the tempo doubles every 3.3 s at full RUSH and every ~60 s just off centre).
- On a gate rising edge: Th = B = 0, so the pattern's downbeat lands on the note.
- makeup = min(2, 1/sqrt((1 - D)^2 + 2*D*(1 - D)*mu + D^2*m2)). This is the exact constant-loudness gain.

Every 16 samples (tick):
- Th += 16*inc, with inc = R_LO*2^phi*2^32/fs; B++ on overflow.
- phi += v*16/fs.
- If phi >= 1: phi -= 1; Th = (Th >> 1) | ((B & 1) << 31); B >>= 1. This re-indexes the layers: old layer k becomes new layer k+1 at identical rate, phase and weight, and a new slowest layer enters at weight 0.
- If phi < 0: phi += 1; B = (B << 1) | (Th >> 31); Th <<= 1.
- Layer phases: theta_k = Th << k. The bit shifts keep every layer's beats exactly on the slower layers' beats.
- P_L = sum(w_k*lambda_k*p(theta_k)) / sum(w_k*lambda_k); P_R likewise with (1 - lambda_k).

Per sample:
- Interpolate P_L and P_R between ticks.
- gl_target = makeup*(1 - D + D*P_L); likewise for the right.
- One-pole smoothing, tau 1.5 ms.
- l *= gl; r *= gr.
With D = 0 the gains are exactly 1.0f, so the bypass is bit-exact (skip the loop). Nothing stores sound, so there is no tail and the synth's sleep is unaffected.

Verified in a pure-Python prototype (40 s, accelerating then decelerating, 9 re-indexings): the composite never steps more than 0.005 per tick. An even/odd-layer stereo split jumped 0.25 at every re-index, hence the continuous pan law. The pulse pattern printed at t = 0, 10, 20 and 29 s is self-similar, which is the eternal accelerando.
Prototype: scratchpad/proto/zeno.py (and zeno_dbg2.py for the pan-law fix).

## Controls

amount = DEPTH, 0..1 with curve ^0.7. From a gentle fractal shimmer, through a clear pulsing, to full gating where the sound exists only on the beats. Loudness stays constant thanks to the exact makeup gain; 0 is a bit-exact bypass.

aux = RUSH, bipolar; the centre 12 % holds still. Left = slowing forever, right = rushing forever; the speed is quadratic-ish (^1.5) up to the tempo doubling every 3.3 s. The finger hears: centre, a frozen five-layer 'fractal tremolo' with built-in accents; nudge right, it starts speeding up and never stops; push further, a breathless rush that still never gets anywhere; left, an endless ritardando into ever-slower heartbeats.

## Picture

grid 32x16: a rhythm ladder. Rows are tempo octaves: slow at the bottom, fast at the top. Layer k is drawn as a ~3-row band centred at row (k + phi)*16/5, so the bands slide upward continuously while accelerating and new faint bands rise from the bottom: the barber pole in time. Columns are the next ~2 s. Each cell = w_k * p(theta_k at that future time), computed analytically from Th. The 1-, 2-, 4-, 8- and 16-beat hierarchy appears as a fractal comb whose bright band climbs forever.

wave, 256 points: the composite gain over the last ~1.5 s, one value per 256 samples. You see an accelerating spike train that somehow always looks the same.

npts = 0. Cost: about 160 lookups per publish, about 10 cycles/sample.

## CPU budget

Same calibration: scalar op about 9 cycles, sine_lookup about 45; 1 % = 226 cycles/sample.

Per 16-sample tick: 5 layers x (shift, sine_lookup 45, cube 18, two weighted MACs 36, adds about 18), about 600, plus normalisation about 30. 630 / 16 = about 40 cycles/sample.

Per sample:
- 2 interpolations: 18
- D and makeup ramps: 18
- two gain targets: about 60
- two one-pole smoothers: 36
- two multiplies: 18
- loop overhead: about 15
About 165 cycles.

Scope: about 10.

Total: about 215 cycles/sample, about 0.95 % against the 3 % budget. At DEPTH 0 the block is skipped, so the cost is about 0. Memory: under 100 bytes.

## Discovery

- DRONE hold plus ZENO plus SPIRAL with CLIMB up gives maximum tension that never resolves until you let go: a ready-made climax device for the opera.
- Gate resets put a downbeat on every new note, so GENERATE phrases interlock with the fractal pulse grid: polyrhythmic accidents that change every time the seed or tempo changes.
- With RUSH centred, the five layers freeze into an accented polyrhythmic tremolo. Nudging RUSH either way sets it accelerating or decelerating forever, so a static texture gains direction with one finger (put RUSH on Y once effects can be targets).
- On GLASS strikes, the layers sample the bell's decay at accelerating rates: a ringing bouncing ball that never lands.
- On DUST noise, an endless accelerating train-on-tracks.
- On headphones, the layers drift across the stereo field as they speed up.

## Risks and acceptance

- Perception. The illusion needs DEPTH of about 0.6 or more and a sustained or dense source; on sparse percussive input it becomes a rhythmic gate (still musical).
- Clicks. Handled by the 2.76 kHz control rate, linear interpolation and the 1.5 ms smoother. A gate reset can jump the pattern, but the smoother turns that into a 1.5 ms fade, and resets only happen at note starts.
- Re-indexing. The parity bit keeps beats aligned (verified). Stereo must use the continuous pan law: an even/odd split jumped 0.25 at every re-index in the prototype.
- Level. Use the exact makeup formula; the simple fit 1/(1 - 0.58D) left full depth 2.4 dB quiet. The cap of 2 (+6 dB) keeps peaks at or below twice the input, and the limiter follows.
- Very fast RUSH. The top layers pass 20 Hz and turn into roughness. That is intended; the window fades them out.
- Lab checks. A clean bypass and no tail hold by construction. It is block-size independent because the tick counter runs across blocks, not per block.

## As built (2026-11-26)

Implemented in `src/audio/fx_zeno.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently. Not heard yet: everything below was judged from numbers, level strips and pictures. The lab's own test source (notes gated at 2 Hz with 0.15 s gaps) hides the illusion, so the design's claims were also checked with a temporary white-box harness on the device (`~/fragments-lab/zeno-harness`, not in the repository), with a sustained saw chord or a constant input and per-tick access to the composite. Its renders are in `lab-out/zeno-harness/`.

- Controls: DEPTH, RUSH; defaults 0.65, 0.80 (lab: `-DLAB_DEF_AMOUNT=0.65 -DLAB_DEF_AUX=0.8`).
- Lab: CHECK PASSED: 0 failed, 0 warnings. The bypass at amount 0 from reset differs by exactly 0. 25 settings stay finite with a peak of 1.29 (input peak ~0.6; the gain never exceeds 2). At amount 1 with aux 0, 0.5 and 1 the output falls below -80 dB at 3.0 s, the moment the input stops: nothing is stored, so there is no tail. Controls jumping every block with 16..215-sample blocks stay finite and bounded. The scope picture is valid. My two files compile without warnings (the only warnings are lab.cpp's two unused functions).
- Tour (amount 0.65, aux 0.8): given settings -13.8 dB (peak 1.15), sweep amount -12.6 dB (peak 1.24), sweep aux -12.6 dB (peak 1.20), tail -135.9 dB; dc 0.0000; side/mid 0.07-0.08 (the pan law). The same tour with ZENO at 0 measures -13.4 and -12.7 dB in the first and third segments, with input peaks of 0.97 and 1.31.
- Block size (harness, 10 s of a chord): 256-sample blocks and blocks of 16..255 samples give bit-identical output with constant controls (the tick clock counts samples across blocks); with DEPTH and RUSH moving every block the difference is 52.9 dB below the signal (the controls are per-block targets).
- Long run (harness, DEPTH 1, constant input): 30 min of RUSH 1 (540 octaves) and then 30 min of RUSH 0: the gain stays within 0.027..1.998 and its RMS is -2.0 dB both ways (the makeup cap), with no bad samples.
- NEON and scalar: the NEON build and a `-mfpu=vfpv3-d16` build (the scalar fallback) give bit-identical output over 20 s with DEPTH, RUSH, gates and rests moving and blocks of 16..255 samples (same hash); the scalar path compiles without warnings.
- Re-indexing (harness, DEPTH 1, 60 s each at RUSH 1, 0, 0.75 and 0.25; 17, 18, 5 and 6 re-indexings): the largest per-tick step of P_L or P_R is 0.0040, 0.0048, 0.0047 and 0.0044 at re-indexing ticks, against 0.0050 anywhere else. The design's "never more than 0.005 per tick" holds in both directions, and the re-indexing adds nothing. The beats stay nested: across 12 re-indexings all 48 layer phases match the layer they continue to within 2 LSB.
- Constant loudness (harness, sustained chord, output RMS against input RMS, per channel): with RUSH moving, -0.02..0.00 dB for every DEPTH up to 0.70; with RUSH still (phi frozen at 0), +0.01..+0.09 dB. Above 0.70 the makeup reaches its cap of 2 and the level falls as the formula says: -0.36 dB at 0.75, -0.72 at 0.8, -1.41 at 0.9 and -2.04 at 1 (formula: -0.34, -0.70, -1.39, -2.03). The composite's mean is 0.3125 (5/16 exactly) and its mean square 0.1564 mono (design 0.1565; 0.1563 analytically) and 0.1586 per channel with the continuous pan law (0.155..0.163 depending on phi, worth at most 0.06 dB). Peak gain x1.88 at DEPTH 0.65, x1.97 from 0.7 up.
- Self-similarity (harness, RUSH 1): the composite printed at t = 10, 20 and 30 s (phi 0.985 each time) is the same motif, phase-shifted. The harness shows more than the design claims. Under a constant RUSH above the centre, the master phase converges (its offset halves at every re-indexing), so the composite becomes an exact loop one octave long (3.33 s at RUSH 1). From octave 5 on, the RMS difference between one octave and the next is 0.29, 0.18, 0.093, 0.047, 0.023 and 0.012 (signal RMS 0.40).
- The eternal accelerando in the output (harness, sustained chord, DEPTH 0.65, 20 s at RUSH 0.9 then 20 s at 0.1; `lab-out/zeno-harness/demo_modspec.png` is a modulation spectrogram of the level, 0.25..32 Hz): parallel bands climb for 20 s and then sink for 20 s, entering faint at the bottom and fading at the top, like the spectrogram of a Shepard tone. The strongest pulse rate climbs 2.4 -> 4.8 Hz and hands over to the layer an octave below every 4.8 s (RUSH 0.9 = 0.21 octaves per second), then falls the same way.
- Downbeat rule (harness): the lab's gate pattern (0.35 s on, 0.15 s off) gives no reset after the first note; notes after 0.6 s rests reset every time (29 of 29); legato with note_start() every 0.15 s gives none; a 100 BPM sequence of sixteenths with 18 ms breaths and rests of 1..5 steps resets exactly at the 10 rests of 0.5 s or more.
- Scope: valid (grid 32x16, wave 256, no points). The six lab snapshots (`lab-out/zeno/scope.png`) and the eight from the sustained-chord render (`lab-out/zeno-harness/demo_scope.png`) show five distinct stripes with dark rows between them, each with its comb (fine at the top, broad at the bottom). While rushing the stripes ride upwards from snapshot to snapshot and tilt upwards within one; while slowing they tilt downwards. The gain wave underneath shows the nested peaks: a big one every master cycle, smaller ones between.
- CPU (lab bench, median): 0.94 % (amount 0.65, aux 0.8), 0.92 % (1, 1), 0.92 % (1, 0); 95th percentile 1.14-1.27 % (after review: 0.97 / 0.95 / 0.95 %). The worst blocks (41-89 %) are contention on the shared device. All three cases move RUSH, so the weights are recomputed every tick; with RUSH still they are not.

- **DEPTH**: DEPTH (amount): D = DEPTH^0.7, smoothed per tick over 20 ms. The gain is makeup x (1 - D + D P), with P the layers' composite (0..1, 1 on a downbeat) and makeup = min(2, 1/sqrt((1 - D)^2 + 2D(1 - D) 0.3125 + D^2 0.1565)). Below 0.002 it is an exact bypass once the gains have settled at unity, 0.17-0.23 s after DEPTH reaches 0. 0.3 is a fractal shimmer (gain 1.0..1.4), 0.65 a clear pulsing (0.50..1.91, 11.7 dB), and 1 full gating (0..2), where the sound exists only on the beats.
- **RUSH**: RUSH (aux, bipolar): x = 2 RUSH - 1. For |x| < 0.06 (0.47..0.53) it holds still; otherwise the tempo ladder moves 0.3 ((|x| - 0.06) / 0.94)^1.5 octaves per second, smoothed over 50 ms, up on the right and down on the left. That is an octave every 3.3 s at either end, 4.8 s at 0.9, 7.7 s at 0.8, 10 s at 0.75 and about 60 s at 0.6. At the centre the five layers freeze into a fixed accented polyrhythm (0.5..8 Hz times 2^phi).
- **gate**: a note that starts after at least 0.5 s without a gate restarts the master phase, so the downbeat lands on the note and the tempo stays. Anything sooner keeps the pattern running (difference 1).

### Differences from the design above

1. The downbeat reset happens only on a gate rising edge after at least 0.5 s without a gate (counted in samples), not on every rising edge, and note_start() is not used. In GENERATE every step is a new note with a gate edge after a breath of at most 20 ms (`sequencer.cpp`), and the lab's test source has a gate edge every 0.5 s. Resetting the master phase there would replay the first 150..500 ms of the pattern on every note and hide the endless acceleration. A note after a real rest still gets the downbeat, so slow taps speak at once even at full DEPTH, and GENERATE phrases with a rest of half a second or more (a quarter note up to about 120 BPM) re-align to the pulse grid at every pass (the design's "polyrhythmic accidents"). Every note after a rest has a gate edge, so the rule needs no note_start() and behaves the same in the lab and the instrument. Evidence: the four gate scenarios above.
2. The gain smoother is two 1 ms one-poles in a row instead of one 1.5 ms one-pole. With the single pole, a downbeat on a sustained input at full DEPTH changed the gain by up to 0.0265 per sample, 33 times the steepest change of the pattern itself (0.0008). With two poles it is 0.0164, and the transition's spectrum falls 12 dB per octave instead of 6: about 12 dB less click above 1 kHz. The downbeat still reaches 90 % in 3.9 ms (3.5 ms before). The pattern's own pulses (at most 16 Hz, harmonics below 50 Hz) pass untouched.
3. The gain targets are computed per tick (makeup (1 - D + D P_L), likewise for the right) and interpolated linearly between ticks, instead of interpolating P_L and P_R and computing the gains per sample: the same result for a fraction of the cost. Both channels run in one NEON 2-lane vector, with a scalar fallback.
4. phi is a 32-bit fixed-point number (2^32 = one octave), and the re-indexing happens when it wraps. A float phi could not move at all just off the centre of RUSH: steps of 4e-9 per tick are below float resolution near 1. 2^phi is a 5th-order polynomial with exactly 1 at 0 and 2 at 1, so the tempo is continuous through the re-indexing. lambda_k = 0.5 +- 0.25 cos(pi phi) needs one lookup. w, lambda and the per-channel normalisation are recomputed only while phi moves.
5. DEPTH is smoothed per tick over 20 ms and RUSH over 50 ms (the design says "ramped"), so a control jumping every block cannot step the gain.
6. In bypass the rhythm clock keeps running (the master phase, the tempo ladder and the picture), so RUSH still moves the picture at DEPTH 0 and the pattern is in time when DEPTH comes back. The audio is not touched. Only the clock and the picture run: the layer pulses are sampled every 4th tick, the picture computes its window once per column, and the audio's weights are brought up to date once, when DEPTH comes back (after review; bypass costs 0.16 % with RUSH moving, 0.12 % with RUSH still).
7. The picture is a rhythm spectrogram of the last 2 s instead of an analytic forecast of the next 2 s, and the gain wave sits under it instead of across it. Rows are tempo octaves as designed, but in the top 12 of the 16 rows (2.4 rows per octave, layer k's band centred at (k + phi) * 12/5 rows from the ladder's bottom, 1-2 rows high). Each column (64 ms) shows each layer's mean pulse over that stretch of time, summed from the per-tick pulses the audio computes anyway. A forecast at constant tempo jumps when the master phase is re-indexed (its time scale doubles) or reset, and a point-sampled forecast aliases the fast layers. The history is continuous through both, costs no extra lookups, and shows the climb as it happened: while rushing the bands drift upwards, a new faint band rises from the bottom and the top one fades. A cell is the square root of twice the sum, over the layers, of w_k x mean pulse x band profile (after review: no longer dimmed at low DEPTH; the wave shows DEPTH). The wave is the applied gain over the same 2 s (one point per 352 samples instead of 256: 8 points per column) in the bottom quarter: silence at its bottom, unity in its middle, +6 dB at its top. Published every 1408 samples (31 a second).

### Review

Approved with defects: one minor, four polish, nothing critical or major. The reviewer verified on the device: the re-indexing against an exact uint64 reference of every layer phase, in both directions, with no half-cycle error anywhere; the per-tick step of the gain target 0.0095-0.0099 (makeup 2), no larger at re-indexings; NEON and scalar builds bit-identical over 60 s of moving controls, gates and ragged blocks; block-size independence bit-identical; the 2^phi polynomial exact at both ends, 7e-6 at most inside; no clicks at DEPTH changes or downbeats (-94 dB above 5 kHz); and the downbeat rule sound for TOUCH, LATCH, DRONE and GENERATE. Defects: (1, minor) the exact bypass never came back once DEPTH had been raised; (2) bypass cost 0.43 % with RUSH off centre, against 0.12 % with RUSH still, because the audio's weights were recomputed every tick for nothing; (3) the ladder was too dim to read in the effects page's small box, where only the wave showed; (4) "a quarter note" in difference 1 holds only up to about 120 BPM; (5) the constructor computed NaN weights (it runs before init_tables(); init() recomputed them, so harmless). Also noted, no change required (now in the known issues): a downbeat lifts a still-sounding tail in ~4 ms, a swell, not a click; from DEPTH 0.7 up the downbeats boost +6 dB; after any reset the ladder restarts at phi = 0.

### Polish after review

- Defect 1 (minor): the exact bypass never came back once DEPTH had been raised: the six "settled at unity" comparisons now use 2e-5 (kSettled) instead of 1e-6. Each 1 ms one-pole stops moving once its step is below half an ulp, 1.3e-6 under 1 (2.6e-6 over it, twice that for the second stage), so 1e-6 was never reached; the final snap to unity is now at most ~5e-6 (-106 dB). (Reviewer's harness, built from the code before and after, DEPTH 0.65/1/0.01/0.3/0.65 -> 0 at RUSH 0.8/0.8/0.5/0/1 with 256-sample, ragged and 64-sample blocks: before, the effect stayed active and 0 of 1723-6890 blocks were exact in the next 10 s; after, the exact bypass resumes 0.165-0.229 s after DEPTH reaches 0 and every block after that is exact. The fade is unchanged: its largest gain step per sample is the same before and after in every case, 0.00065 for 0.65 -> 0 and 0.00177 for 1 -> 0.)
- Defect 2 (polish): bypass cost 0.43 % with RUSH off centre: while bypassed, clock_tick() no longer recomputes the audio's weights (6 lookups and 2 divisions per tick) when phi moves; it marks them stale, and process() brings them up to date once when DEPTH comes back, before the first tick that uses them. The picture computes its own window (5 lookups) once per column and per picture, so the w_ member is gone. (Reviewer's bench, 10000 blocks per case, both builds in one session holding the lab lock, the old build twice, median before -> after: bypass with RUSH 0.8 0.43/0.43 -> 0.16 %, bypass with RUSH still 0.12/0.12 -> 0.12 %, active with RUSH 0.8 0.95/0.96 -> 0.98 %, active with RUSH still 0.63/0.63 -> 0.63 %, DEPTH 1 RUSH 1 0.94/0.94 -> 0.96 %; the active cases are the same within 0.03 %.)
- Defect 3 (polish): the ladder was too dim to read in the effects page's small box: the 0.4 + 0.6 D dimming is gone (the wave shows DEPTH) and the layer sum is doubled before the square root, so the strongest layer's beats saturate and the faint and fast layers still show. (Harness scope dumps, sustained input, DEPTH 0.65, RUSH 1, the 7 snapshots after 3 s: ladder peak 0.79-0.84 -> 1.00, row means 0.01-0.31 -> 0.02-0.46, ladder mean 0.15 -> 0.22, cells at 0.5 or more 6 -> 16 %; at DEPTH 0, RUSH 0.8, no longer dimmed: row means up to 0.53. Rendered at the box's size (90 x 36) in the device's heat palette, the stripes now reach the palette's full brightness and stand apart; the palette's own maximum, a dim amber, still limits it.)
- Defect 4 (polish, docs): "a rest of a quarter note or more" in difference 1 holds only up to about 120 BPM: it now says half a second or more (a quarter note up to about 120 BPM).
- Defect 5 (polish): NaN weights from the constructor, which runs before init_tables(): update_weights() now falls back to equal weights (1/5) when either normalisation sum is below 0.1, which only an empty sine table can cause, instead of dividing by zero. (A test with a ZenoEffect constructed during static initialisation, before init_tables(): before, 10 of 10 weights NaN; after, none (all 0.2). After init() both give the real weights, al_[0] = 0 at phi = 0.)
- Integrator request (after XRUN's review): the picture counter now starts half a period in after reset() (44 of 88 ticks), so the first picture comes 704 samples after the synth's clear_effects() instead of in the same block as the other effects' (CATMAP starts at 1/4, XRUN at 3/4).
- Re-checked after the polish (final code): CHECK PASSED: 0 failed, 0 warnings (bypass difference 0, 25-setting peak 1.29, no tail, scope valid); no warnings from my files. Tour unchanged: -13.8 / -12.6 / -12.6 dB, tail -135.9 dB. CPU (lab bench, median): 0.97 % (0.65, 0.8), 0.95 % (1, 1), 0.95 % (1, 0); 95th percentile 1.18-1.20 %. In the reviewer's harness NEON and scalar are still bit-identical over 60 s of moving controls (same hash), and the re-indexing is unchanged (target step per tick 0.0099 elsewhere, 0.0095 at re-indexings).

### Known issues

- Not heard yet. The DEPTH curve, the defaults and the 0.5 s rest were chosen from numbers and pictures.
- The makeup cap of 2 makes the level fall above DEPTH 0.70, to -2.0 dB at DEPTH 1 (measured, as the formula predicts). This is the design's own cap (peaks at most twice the input). A cap of 2.53 would hold the level at 0 dB but let the peaks reach +8 dB. Perceived loudness of gated sound tends to follow its peaks more than its RMS, so the drop may not be heard.
- A downbeat after a rest lifts whatever is still sounding (a long release, the reverb) to the downbeat gain within ~4 ms: a swell, not a click (the reviewer measured -94 dB above 5 kHz), at the same moment as the new note's attack.
- From DEPTH 0.7 up the downbeats boost the input by +6 dB (the makeup cap times the composite's peak of 1); the limiter follows.
- Under a constant RUSH above the centre, the composite becomes an exact loop of 1/v seconds (3.33 s at RUSH 1, 7.7 s at the default) after a few octaves. While slowing, the master phase follows a doubling map and never repeats. Both are the Risset rhythm doing what it does, but the rushing loop is exact.
- While slowing for more than ~32 octaves (under 2 minutes at RUSH 0) the cycle count overflows, and the parity bits that come back on a later rush are then zeros. The beats stay nested; only which beat becomes the next slowest layer's downbeat changes (the 30-minute run shows no change in level or range).
- After any reset() (the FX chain switched on, the synth going to sleep, the end of the 45 s tail with DEPTH at 0) the tempo ladder restarts at phi = 0 and the pattern at its downbeat. While DEPTH is at 0 beyond that tail, process() is not called, so the rhythm and the picture stand still.
- The wave runs up to half a column ahead of the grid between column closes: it ends at "now", while the grid's newest column is still being gathered.
- The lab builds only the NEON path; the scalar fallback was compiled and compared only in the harness.
