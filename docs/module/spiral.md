# SPIRAL (engine)

Design proposal (lens: illusion), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. Where these notes speak of the device's speaker, read a single speaker or earbuds on that jack: what they say about a mono sum still applies to one.

**A playable Shepard-Risset staircase: any note can rise or fall forever without leaving its key, the interval its ladder is built from morphs through symmetric chords, and a finger can collapse the pitch helix into a circle.**

## Why it is unusual

Shepard tones (1964), Risset's endless glissandi and Tenney's 'For Ann (rising)' are lab and tape pieces. Today they mostly show up as one-gesture riser sound design and Shepard-tone generator plugins that play a single endless sweep. The closest playable things are those riser generators and organ mixtures, and neither does what SPIRAL does.
(1) It is a scale-locked voice. With CLIMB centred every note is exactly in key, and after any climb it glides back into key: the climb phase settles to a whole ladder step, which always restores the played pitch class.
(2) The ladder's interval is a performance control. Soft detents step it through octave, major 7th, minor 7th (whole-tone), major 6th (diminished 7th), minor 6th (augmented), fifth (quintal), tritone, fourth, major 3rd and minor 3rd. Between detents it makes microtonal Shepard clouds that exist nowhere else.
(3) HELIX moves the spectral window from a fixed register to the played note. That collapses or opens the pitch helix: in circle mode the pad repeats every octave, leaps fold into steps, and Deutsch's tritone paradox becomes something you can play.
(4) On headphones the partials stream across the head as they climb.

## Algorithm

Model: a ladder of N = 10 sine partials (slots) at MIDI pitches P + S*(m + phi). P = played pitch (pitch1), S = spacing in semitones, m = integer, phi = climb phase in spacings. A raised-cosine window over log-frequency weights the ladder. When phi moves, the partials glide under a fixed window, entering silently at the bottom and leaving silently at the top: the Risset glissando.

Constants: N = 10; C_FIX = MIDI 67 (392 Hz); V_MAX = 12 semitones/s; dead band 0.08; settle tau 0.3 s; output gain 0.64. Taper T(p) = ss((p-16)/12) * (1 - ss((p-120)/8)), where ss is a clamped smoothstep. It fades partials in between 21 and 41 Hz and out between 8.4 and 13.3 kHz, so there are no subsonics and no aliasing.

State (about 300 bytes, nothing allocated):
- per slot: uint32 ph, inc; float amp, samp, x_prev; bool pending
- float phi in [0, N)
- scope: 32x16 grid ring and a sample counter

Per block (n samples; P = pitch1, A/B/C = a1/b1/c1; the synth already smooths macros over 20 ms):
1. STACK: m = 9B, i = min(floor m, 8), t = m - i, S = 12 - (i + ss((t - 0.3)/0.4)). This gives soft detents at every integer from 12 down to 3.
2. CLIMB: x = 2A - 1. If |x| < 0.08: phi += (round(phi) - phi) * (1 - exp(-n/(0.3 fs))). Otherwise: phi += sign(x) * V_MAX * ((|x| - 0.08)/0.92)^2 * n/(fs*S). Then phi = fmod(phi, N). Wrap phi by N, never by 1: wrapping by 1 would relabel every slot at once.
3. HELIX: h = C; Cc = (1-h)*C_FIX + h*P; q = 1 + 6h.
4. psi = phi + (P - Cc)/S + N/2. Rate-limit |psi - psi_prev| <= 0.5 per block, so big jumps become glides of at most about 60 ms.
5. For each slot k:
   x = (k + psi) mod N
   p = Cc - N*S/2 + S*x (always P + S*(integer + phi))
   Aw = sin(pi*x/N)^(2q) * T(p)
   pan = 0.6*sin(2*pi*x/N)
   inc_t = min(hz(p), 0.45 fs) * 2^32/fs
6. G = 0.64/sqrt(max(sum Aw^2, 0.05)); amp_t = G*Aw; samp_t = amp_t*pan. The Hann window alone is already constant-power: sum over the slots of sin^4(pi x/N) = 3N/8 exactly for any offset. G also absorbs the taper and the HELIX focus.
7. Wrap rule. If |x - x_prev| > N/2, the slot crossed the window edge. In this block, keep its old inc and ramp amp and samp to 0; set pending. In the next block, jump inc to inc_t and ramp up from 0. A frequency jump therefore only ever happens at exactly zero amplitude.
8. Linear per-sample ramps: dinc = (int32)(inc_t - inc)/n; same for damp and dsamp.

Per sample (slot-outer, sample-inner loop, like DRIFT):
inc += dinc; ph += inc; s = sine_lookup(ph); out[i] += amp*s; side[i] += samp*s; amp += damp; samp += dsamp.

reset(): ph_k = k*0x9E3779B9 (decorrelated start phases, crest factor about 3.3), amps 0, phi 0, x_prev unset. The engine applies no envelope of its own and has no DC; publish the scope every 1470 samples counted, so it is block-size independent.

Verified in a pure-Python prototype (16 s render plus a forced-jump test):
- Loudness over 0.2 s windows flat within 0.14 dB through CLIMB, STACK and HELIX sweeps.
- Peak 1.16 at RMS 0.354 with gain 0.5, so about 1.5 with gain 0.64.
- Spectral centroid constant at about 845 Hz while the partials climb.
- phi settles to within 0.001 of an integer in 2 s.
- 21 forced wraps under instant STACK and note jumps all jumped at amplitude 0.000000. Without the rule, an instant jump left a 0.035 step.

Prototype: scratchpad/proto/escher.py and escher_wrap.py; spectrogram escher.png in the same folder.

## Controls

A CLIMB: bipolar; the centre 16 % is a dead band where nothing moves. x = 2A - 1; speed = sign(x) * 12 * ((|x| - 0.08)/0.92)^2 semitones/s. The curve is quadratic: about one octave per minute just off centre, one octave per second at the top or bottom. The finger hears: up, the note rises forever; down, it falls forever; back to centre, it glides (at most half a spacing, tau 0.3 s) back into key. This is the signature Y assignment, a tension fader.

B STACK: the ladder spacing, 12 down to 3 semitones. Soft detents at every integer cover 60 % of each step (about 13 px each on the 203 px pad): octave (pure Shepard), major 7th (chromatic smear), minor 7th (whole-tone), major 6th (diminished 7th), minor 6th (augmented), fifth (quintal cloud), tritone, fourth, major 3rd (augmented), minor 3rd (diminished). The finger hears one pitch class fill in into chord-clouds, locking onto each chord and beating inharmonically between them.

C HELIX: 0 = circle, 1 = helix, linear. The window centre moves from a fixed G4 to the played note, and the window narrows (exponent 1 + 6*HELIX). The finger hears a vast, octave-ambiguous cloud (identical in every octave of the pad) condense into a focused organ-like note in its own register. Suggested default 0.35.

## Picture

grid 32x16: a scrolling spectrogram. Columns are the last ~1 s at 30 frames/s; rows are MIDI 24-120 in 6-semitone bands. Each audible slot adds amp/amp_max to its row, split across rows by its fractional position. The result is the Risset barber pole: parallel diagonal stripes that climb or fall and fade at top and bottom. They are horizontal when still and visibly stair-step at STACK detents (the prototype spectrogram shows exactly this).

pts, joined, at most 220 points: the pitch spiral itself.
- 200 points over the window's pitch range.
- Angle = 2*pi*(p - P)/12 + pi/2, so the played chroma is at 12 o'clock.
- Radius r = 0.30 + 0.12*HELIX*(p - Cc)/(N*S/2) + 0.07*window(p).
- x = 0.5 + 0.43*r*cos(angle) (the pad is 474x203 px, aspect 2.33); y = 0.5 + r*sin(angle).
- After the spiral point nearest each audible slot, a spike runs out to r + 0.18*amp/amp_max and back.
At HELIX = 0 the spiral flattens into a ring (octave equivalence made visible); at HELIX = 1 it opens into a helix. The spikes draw the geometry of STACK: one ray for octaves, a triangle for augmented, a square for diminished, a hexagon for whole-tone, a 10-point star for fifths. While CLIMB is off-centre, the whole star rotates endlessly. That is compelling because it is literally the psychoacoustic model of pitch (chroma circle times height) animated by your finger.

nwave = 0. Cost is about 220 x 150 cycles per publish, about 25 cycles/sample.

## CPU budget

Calibration from docs/BENCHMARKS.md: PURE measures 3.8 %, including an output stage of about 2 %. Its 3 sine_lookups plus about 15 float ops therefore cost about 410 cycles. That gives a VFP-lite scalar op of about 9 cycles (unpipelined), sine_lookup about 45, a divide about 25. 1 % CPU = 226 cycles/sample.

Per slot-sample:
- sine_lookup: 45
- 2 amplitude ramps: 18
- 2 MACs (out, side): 36
- out/side load/store: 10
- integer phase/inc: 4
About 113 cycles; x 10 slots = 1,130.

Per block: 10 x (exp2f + powf + sinf), about 6,000 cycles / 256 = 23. Scope: about 25.

Total: about 1,180 cycles/sample, about 5.2 %, inside the 1,350-cycle budget.
- Fallback N = 8: about 950 cycles, 4.2 %, still 8 octaves at octave spacing.
- Optional NEON (4 slots per vector with a polynomial sine): about 1.5 %.
- Memory: under 1 KB.

## Discovery

- Y = CLIMB makes the pad a tension fader. Hold a stack and push up: it rises forever. Drop to the centre and it slides back into key, so every climb ends somewhere playable.
- In circle mode, glide becomes a mini Shepard glissando: an octave slide returns to the identical sound.
- With HELIX low, octave folding and the tritone paradox rewrite melodies. Leaps become steps, and some intervals flip direction for some listeners, so GENERATE phrases come back with new contours while staying in key.
- Between STACK detents the ladder is built from microtonal intervals (say 7.4 semitones): beating, inharmonic Shepard clouds that exist nowhere else. Auto-capture keeps them.
- CLIMB below centre on the minor-3rd detent gives an endless diminished descent, horror-film dread in any key.
- On headphones, partials enter on one side, peak in the centre and leave on the other: a spatial barber pole.
- Preset ideas: ENDLESS STAIR (octaves, Y = CLIMB, long reverb), DIMINISHED DESCENT, PARADOX ORGAN (HELIX 0, played melodically).

## Risks and acceptance

- Pitch tracking. Only CLIMB leaves the key, and that deviation is bounded and reversible. In circle mode the register deliberately stops following the pad. Non-octave stacks can sound 'rootless' on extreme notes, because the played partial may sit outside the window. HELIX up restores normal behaviour; ship HELIX at about 0.35 and say so in the manual.
- Clicks. Handled by the wrap rule (fade at the old frequency, jump at zero) plus the psi rate limit. The prototype measured zero amplitude at every jump.
- Aliasing. Pure sines only; the taper reaches 0 by 13.3 kHz and inc is clamped to 0.45 fs.
- Level. Normalised from the computed sum Aw^2 (floor 0.05, so a lone partial at an extreme note is capped at amp 0.64). Loudness is constant to within 0.14 dB; peak about 1.5, below the lab's limit of 4.
- Rumble. Partials fade below 41 Hz, and the circle-mode centre (392 Hz) sits where the tiny speaker works.
- Perception. The endless effect weakens as the window narrows (HELIX toward 1) and for listeners with absolute pitch. It is strongest with octave STACK, HELIX 0, moderate CLIMB and some reverb.
- Stereo. The pan law 0.6*sin(2*pi*x/N) keeps left and right equally loud and equally bright. A summing mono speaker loses only the motion; if the speaker turns out to play a single channel, the timbre is still not skewed. Integration requirement: the synth must apply the amp envelope to side as well, and form L/R from mid +/- side even with effects off.
- CPU at about 5 %. N = 8 is the fallback.
- Precision. phi is kept mod N in float, which stays accurate for days.


## As built (2026-11-26)

Implemented in `src/audio/eng_spiral.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently. Not heard yet: everything below is judged from spectrograms, numbers, pictures and scratch harnesses on the device.

- Controls: CLIMB, STACK, HELIX; defaults 0.50, 0.00, 0.35 (`-DLAB_DEF_A=0.5 -DLAB_DEF_B=0 -DLAB_DEF_C=0.35`).
- Lab: CHECK PASSED: 0 failed, 0 warnings, no compiler warnings. 189 extreme cases: worst raw peak 1.53 (1.58 per channel). Macros jumping every block stay finite. Block-size independence (a fresh engine per pass): rms 0.2139 with 256-sample blocks, 0.2141 with 16..215-sample blocks. 60 s wander: rms 0.2217 in the first 5 s and 0.2218 in the last 5 s, dc -0.00000, no runaway. Reset in the middle of a note is safe; an empty memory ring is harmless (the engine does not read it). Scope valid (wave 0, about 224 points joined, grid 32x16). Tour (defaults): D3 -13.7 dB, A4 -13.7, sweep A -13.1, sweep B -13.1, sweep C -13.1, phrase -13.6, whole render -13.6 dB; raw engine peak 1.29 (1.32 per channel), dc 0, side/mid 0.28-0.29.
- CPU (lab bench, median): 1.28 % (defaults, D3), 1.68 % (defaults, A5), 1.27 % (all macros 1, D3), 1.67 % (all macros 0, C2); 95th percentile 2.4-3.0 % (the blocks that draw the picture).

- **CLIMB**: bipolar, x = 2A - 1. Inside |x| < 0.16 (the centre 16 % of the fader, A 0.42-0.58, about 30 px of the pad) nothing climbs; once CLIMB has rested there for 0.15 s the climb phase glides to the nearest whole ladder step (tau 0.3 s, never faster than 6 semitones/s), which restores the played pitch class: after climbs up, down, between detents and through the phase wrap, the sounding partials were within 0.14 cents of whole steps 3 s after centring. Outside the band the ladder rises or falls forever at 12*((|x|-0.16)/0.84)^2 semitones a second (an octave a second at the ends; 1 semitone/s at A 0.70 or 0.30). A note from silence with CLIMB in the band starts exactly in key. In the tour's sweep (A 0 -> 1 over 4 s) the ladder falls at about 8.5 semitones/s at 6.4 s, settles at no more than 6 semitones/s while CLIMB crosses the band, and rises at about 9 semitones/s by 9.9 s, while the spectral centroid stays at 423-424 Hz the whole time.
- **STACK**: the ladder spacing, 12 down to 3 semitones, flat for 60 % of each step around every integer (octave, major 7th, minor 7th, major 6th, minor 6th, fifth, tritone, fourth, major 3rd, minor 3rd); microtonal spacings in between. The tour's B sweep shows the staircase of detents. On the pad: one ray for octaves, a triangle for the augmented stack, a hexagon for whole tones.
- **HELIX**: the window's centre moves from G4 (0) to the played note (1), and it narrows (exponent 1 + 6*HELIX). At 0 every octave of the pad sounds alike; at 1 it is a focused organ-like tone. When HELIX, the note or STACK jumps, the window slides to its new place at half a spacing per 256 samples while the partials stay on the note's ladder. The phrase at 0.35 tracks the played notes (the strongest component per 0.5 s follows 62-64-65-69-67-64-62-60).

### Differences from the design above

1. The partials run on NEON, four slots per vector, with a minimax odd polynomial for the sine (max error 7e-7; the 2048-point table's is 1.2e-6, and a table would need a gather per lane). The design's scalar loop measured 3.42-4.27 % median and 8.5-9.5 % at the 95th percentile, inside the budget but the heaviest engine so far; the vector path measures 1.27-1.68 % / 2.4-3.0 %. The scalar loop with the shared table is kept for builds without NEON; a harness that ran both on identical blocks found them equal to 2.15e-6 (mid) and 7.8e-7 (side) over the lab's 60 s wander test and the tour, with the same dc. Pitfall worth knowing: the obvious fold `1/4 - |ph - 1/4|` written with `vsubq_u32` + `vabsq_s32` is fused by GCC 4.9 into `vabd.s32`, which does not wrap, so half of every cycle came out wrong (max error 0.038, dc +0.002 in the first vector build); the code now folds with an XOR of the sign mask.
2. The climb phase phi survives reset() instead of returning to 0. The synth resets the engine on every wake from sleep, which with the effects off happens between staccato notes, so a reset phi would restart every climb at each note, and only with the effects off. Instead, every note from silence starts afresh, whether or not the synth reset the engine: when a block's start values (pitch0, a0, b0, c0) differ from the last block's end values, which happens only when the synth has snapped them with its envelope below -80 dB, the engine starts as after reset(): every slot at amplitude 0 (so frequencies jump silently), the window in place, and phi snapped to the nearest whole step if CLIMB is in its dead band. A note from silence therefore starts exactly in key; a climb held across notes carries on.
3. The wrap rule is implemented as "a slot's frequency may jump only at the start of a block in which its amplitude is exactly 0": the design's pending flag is that zero, and the same rule also covers slots that were silent for other reasons. A slot that crosses the window edge while it sounds fades to exactly 0 at its old frequency within the block, and so does a slot that fades to silence for any other reason (added after the review: see below). Harness, 8 s of abrupt controls (CLIMB flipping between full up and full down every second, STACK 0 <-> 1 every 0.3 s, the note 60 <-> 67 every 0.25 s, HELIX 0 <-> 0.6 every 0.7 s), smoothed as the synth does: 28 such fades starting from at most 0.0052 (mean 0.0008), 104 frequency jumps of more than half an octave, all at amplitude exactly 0, none missed. Unsmoothed jumps: 32 fades from at most 0.0082, 117 jumps all at 0. With 16..215-sample blocks: 20 fades from at most 0.0040, 71 jumps all at 0. The tour: 9 jumps, all at 0.
4. The rate limit applies to the window, not to the ladder. The design limits psi and computes the partials from the window's centre, so while psi lags behind a jump the whole ladder is dragged off key. Here the limited quantity is u, the note's distance from the window's centre in spacings (psi = phi + u + N/2), and the partials are computed from the note: they are always at P + S*(integer + phi), and it is the window that lags behind its target. The slots' amplitudes and wraps in the window are the same as in the design. The limit is counted in samples (half a spacing per 256 samples), so partial blocks glide at the same speed. It matters: with note jumps 60 <-> 67 on a minor-third stack at HELIX 0, the largest 1 ms transient above 16 kHz is -80.2 dB re the rms as built and -64.1 dB with the limit removed.
5. Window weights below 1e-5 count as silence, and silent slots skip the sample loop (their phase still turns). The cost therefore follows the number of sounding slots: about 0.4 % per group of four.
6. The picture: (a) the aspect used is that of a 468 x 186 pad (2.5, the prototype's), not 2.33; the TOUCH pad is in fact 474 x 203 (2.33), so the spiral is drawn slightly taller than wide (fixed on 2026-11-27: SPIRAL, ACCORD, MORPHO and FROST now take the pad's real aspect from `kPadAspect` in `src/audio/engine.h`); (b) every radius is scaled by 0.72, because the design's 0.30 + 0.12 + 0.07 + 0.18 = 0.67 would leave the pad; (c) each spike runs out and back from the spiral point at the slot's exact pitch (3 points per slot, at most 230 points); (d) spike length is measured in dB over 40 dB rather than linear amp/amp_max, which left all but the loudest partials hidden inside the band of the ring, and it shrinks with a gate envelope (0.25 s); (e) the spectrogram's brightness is sqrt(amp/amp_max) times the same envelope, and it advances one column every 4 pictures (4.3 s of history instead of about 1 s): at 6 semitones per row a 1 s history moved the stripes by less than one row at moderate climbs, and now a climb at CLIMB 0.8 reads as a slope; (f) the window bump includes the taper and uses (1 + y/32)^32 for exp(y), and the angle advances by rotation, so a picture costs about 1 % of one block; (g) the spiral is drawn around the window's actual centre (it lags its target after a jump); (h) reset() does not clear the spectrogram history.
7. CLIMB's dead band is |2A - 1| < 0.16, the centre 16 % of the fader as the Controls text says, not the 0.08 of the constants list (which is 8 % of the fader, A 0.46-0.54, about 15 px). The ladder settles only after CLIMB has rested in the band for 0.15 s, and never faster than 6 semitones/s. (Both after the review: see below.)
8. Everything else follows the design: N = 10, G4 centre, 12 semitones/s, settle tau 0.3 s, gain 0.64 with the 0.05 floor, the taper, pan 0.6*sin(2*pi*x/N), the 0.45*fs clamp, start phases k*0x9E3779B9, linear per-sample ramps, and a picture every 1470 samples counted.

### Review

Approved with defects: one minor, three polish, nothing that blocks shipping. The reviewer verified on the device that the NEON sine is bit-identical to a compare-and-select reference over all 2^32 phases and that the disassembly has no vabd; that scalar and NEON outputs differ by at most 2.03e-6; that no frequency jumped at a nonzero amplitude in about 148,000 jumps over about 97,000 abusive blocks; and that the blocks that draw the picture cost about 1.3 % of a block. Defects: (1, minor) a note from silence that the synth does not reset glided in from the previous note and did not snap into key; the synth resets the engine only once it sleeps, which with the effects on is 1.6 s after the note (8 s after a page-2 or page-3 effect ran). (2) Fast HELIX moves on narrow stacks dragged the ladder off key, up to 13.3 semitones for about 99 ms on minor thirds at MIDI 40, because the psi limit also absorbed window moves. (3) The ladder lurched when CLIMB passed through the dead band: the settle started at up to half a spacing per 0.3 s, 19.8 semitones/s on the octave stack, faster than full CLIMB (12). (4) The dead band was described as the centre 16 % but |2A - 1| < 0.08 is 8 % of the fader (A 0.46-0.54, about 15 px of the 186 px pad).

### Polish after review

- Defect 1 (minor): a note from silence that the synth does not reset glided in from the previous note and did not snap into key: Applied the reviewer's fix with one change. When a block's start values (pitch0, a0, b0, c0) differ from the last block's end values, which happens only when the synth has snapped them with its envelope below -80 dB, render() first sets every slot to amplitude 0 and treats the block like the first after reset(). New members last_p1_, last_a1_, last_b1_, last_c1_. The change from the patch: the comparison is `a < b || a > b`, which is false when either value is NaN, so a corrupt control cannot restart the engine every block and chop the sound at the block rate (with `!=` it would). Legato notes and re-strikes in a release tail have continuous start values and keep their glide; the tour is unchanged. (Harness on the device, the engine before and after, through a synth-like voice that snaps but never resets: attack 21 ms, release 37 ms, a new note 0.7 s after the release, the reviewer's 27 cases (STACK 0 / 0.44 / 1 x HELIX 0 / 0.35 / 1 x jumps +5 / +12 / +7). Sounding partials gliding in the new note's first block: before in all 27 cases (up to 12 semitones at amplitude 0.52, at HELIX 1), after in none. Partials off the new note's ladder at the end of a block: before in 14 cases (up to 6 semitones on the octave stack; on minor thirds as far from a whole step as a partial can be, 1.5 semitones, for 41 ms, where the reviewer measured a drag of 10.5 semitones), after in none. After a climb (CLIMB 0.9 for 1.7 s, released 0.7 s, a new note with CLIMB centred): before, the new note started 5.8 semitones out of key and took 1.43 s to come within 0.05 semitones; after, it starts in key.)
- Defect 2 (polish): fast HELIX jumps on narrow stacks dragged the ladder off key: Rate-limited the window instead of the ladder, as suggested, by a slightly different route: instead of a second limit on the window's centre, the one limit now applies to u, the note's distance from the window's centre in spacings, and the partials are computed from the note (P - S*(u + N/2) + S*x = P + S*(integer + phi)), so they never leave the note's ladder; only the window lags. The slots' positions in the window (psi = phi + u + N/2), and so their amplitudes, wraps and fades, are the same as before. A limit on the window's centre alone would let a note jump move the slots across the window within one block (a 7-semitone step on a minor-third stack moves them 2.3 spacings), and keeping the psi limit as well would still drag the ladder after note jumps. (Harness, same voice, the synth's 20 ms macro smoothing. HELIX 0 -> 1 on minor thirds at MIDI 40: before, the sounding partials were off the ladder for 98.7 ms, gliding up to 5.3 semitones within a block while sounding (the reviewer measured the drag at up to 13.3 semitones); after, they are on the ladder in every block, and instead the window's centre is up to 13.3 semitones behind its target for the same 98.7 ms. HELIX 1 -> 0 at MIDI 40, and 0 -> 1 at MIDI 90: the same (window lag 13.3 and 10.1 semitones, ladder exact). Octave stack, HELIX 0 -> 1: 0.8 semitones for one block, before on the ladder, after on the window. STACK 1 -> 0 at MIDI 40, HELIX 0.35: before, partials up to 4.1 semitones from the nearest in-key pitch for 46 ms; after, exact, with the window up to 17 semitones behind for 46 ms. A leap 40 -> 64 on minor thirds at HELIX 0: before, off key for 87 ms; after, the partials follow the glide exactly and the window catches up in 87 ms.)
- Defect 3 (polish): the ladder lurched when CLIMB passed through the dead band: Both suggestions. The settle starts only after CLIMB has rested in the band for 0.15 s (counted in samples; any block outside the band restarts the count), and its speed is capped at 6 semitones/s, half of full CLIMB; within 1.8 semitones of the step the tau-0.3 s glide is slower than the cap anyway. A note from silence in the band still starts in key at once. (Harness: the tour's sweep (A 0 -> 1 over 4 s, octaves): the fastest move inside the band was 8.47 semitones/s before and 6.00 after. CLIMB 0.9 held for 0.30 to 1.80 s in 10 ms steps (151 runs), then rested at the centre, octaves: fastest settle 19.7 semitones/s before (from 5.9 semitones off), 6.0 after; slowest to within 1 cent 1.96 s before, 2.43 s after (the 0.15 s rest included). Minor thirds (half a spacing is 1.5 semitones): fastest settle 4.9 semitones/s before and after (the cap does not bite), slowest to within 1 cent 1.54 s before, 1.67 s after.)
- Defect 4 (polish): the dead band was stated wrongly: The header now says what the code does, and the band is now |2A - 1| < 0.16: the centre 16 % of the fader (A 0.42-0.58, about 30 px or 6 mm of the pad), which is what the design's Controls text says ("the centre 16 %"); its constants list says 0.08, which is 8 %. With CLIMB on Y (the factory preset ENDLESS) a 15 px band is hard to find with a finger, and because phi is kept from note to note, a finger resting just outside the band drifts the key slowly with nothing to bring it back. The quadratic curve now starts at the wider edge, so speeds near the centre are lower (A 0.60: 0.03 semitones/s instead of 0.20; A 0.70: 0.98 instead of 1.45; A 0.90: 6.97 instead of 7.35; the ends are unchanged at 12). CLIMB 0.62 now climbs at 0.11 semitones/s instead of 0.36; CLIMB 0.65 gives 0.33.
- Found while re-testing (not a reviewer defect): with the window lagging after an unsmoothed STACK jump (3 -> 12 in one block), a few slots' targets landed above the taper, so they faded out while their frequency ramped towards 0.45*fs: a chirp into the 16-20 kHz band. A slot that fades to silence now keeps its frequency for that block, like the wrap rule, and jumps at zero amplitude in the next. (Largest 1 ms transient above 16 kHz in the unsmoothed stress test: -65.5 dB re the rms before the review, -38.6 dB with the new window but without this rule, -50.8 dB with it; with the synth's smoothing it was -70.2 dB throughout. What remains with unsmoothed jumps comes from partials that the lagging window briefly sends about 15 semitones higher while they glide; the synth smooths every macro over 20 ms, so it never sends such a jump.)

### Known issues

1. Not heard yet.
2. The window lags behind big jumps instead of the ladder (difference 4): on narrow stacks at low HELIX, a jump of HELIX 0 -> 1 or a leap of two octaves moves the window by up to 13 semitones over about 90-100 ms (minor thirds at MIDI 40). That is a brief change of brightness while the pitch stays exact; a leap of several octaves on minor thirds in circle mode can leave the window at the top of the range for a few tenths of a second.
3. STACK changes the spacing itself (by design): a fast STACK move sweeps the top partials by up to three octaves within the synth's 20 ms macro smoothing. It is a continuous glide with no frequency jumps, but it may read as a zip.
4. Fixed when this batch was merged with the transparent output limiter (2026-11-27). The old limiter (`soft_clip` in `Synth::render`, also in the lab's WAV writer) was not transparent at these levels: in the tour's D3 segment it added third-order products at -41 to -45 dB re the strongest partial, a comb of thin lines in spectrograms, and with a pure-sine engine nothing masks them. The new one, `output_limit`, is exactly linear up to 0.7 (-3.1 dBFS). Measured on its branch (docs/BENCHMARKS.md, Output limiter), the tour's strongest product: none at the default volume 0.6 (-39 dB before), -86 dB at 0.8, -31 dB at volume 1 (-23 before), where any limiter saturates. The engine's own output contains only the ladder. `fragments --old-limiter` brings the old curve back to compare by ear.
5. With the narrow stacks at low HELIX (a minor 3rd spans only 30 semitones around G4) extreme notes can sound rootless, as the design says; HELIX up restores the played register.
6. The scalar path (builds without NEON) costs 3.4-4.3 % median in the lab.
7. In the spectrogram picture, stacks narrower than a fourth put two or more partials into one 6-semitone row, so they show as a smeared band rather than stripes.
8. Just outside the wider dead band the climb is slower than before: CLIMB 0.62 now climbs at 0.11 semitones/s instead of 0.36, and 0.65 gives 0.33, about the old speed. No factory sound is affected: ENDLESS stores CLIMB 0.50, inside the band (still), with Y on CLIMB.
