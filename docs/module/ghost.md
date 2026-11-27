# GHOST (engine)

Design proposal (lens: illusion), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. This design assumed a tiny built-in speaker. The phantom bass still helps whatever cannot play low notes (earbuds, a small speaker on the jack), VANISH is still a headphone effect, and what the notes below say about a summing speaker applies to a single speaker on the jack.

**Notes made of nothing: the pitch you hear is never physically there. It is built from its overtones' spacing, bent into phantom undertones, and finally hidden in the phase difference between your ears.**

## Why it is unusual

Every control removes a different kind of physical presence while the perceived note stays put. The closest relatives each do one fragment:
- Missing-fundamental bass processors on phone and laptop speakers (residue pitch, used invisibly).
- Formant, FOF and VOSIM singers (energy bands at harmonics, but they always keep the low harmonics).
- Bode/SSB frequency shifters (inharmonic shifts, with no notion of the residue).
- Oskar Sala's Mixtur-Trautonium (subharmonics, but physically present).
- Tartini's 'third sound'.
- Psychoacoustics demos of Huggins dichotic pitch and the binaural masking level difference.
None is a playable voice. It is also CHIP-native in a practical way: the PocketCHIP's tiny speaker cannot reproduce bass, and GHOST makes low notes audible on it by letting the listener's ear supply the fundamental. The core is a closed-form band (no oscillator bank), so it costs less than DRIFT.

## Algorithm

Core identity (one-sided discrete summation formula, Moorer 1976):
sum_{k>=0} a^k * sin(theta + k*beta) = (sin theta - a*sin(theta - beta)) / (1 - 2a*cos beta + a^2).
With beta = note phase Phi and theta = n*Phi + Psi, the partials sit at (n + k + s)*f0 for k = 0, 1, 2..., each a times the previous one. There is no energy at all below harmonic n.

Constants:
- L = 1 + 15*A^1.3, capped L <= max(1, 6000 Hz / f0).
- a_user = 0.82 - 0.12*A, with a <= 0.85; gain 0.6.
- SHIFT plateaus at 0, 0.5 and 1.
- Huggins all-pass stages at m*fH for m = 1..3. fH = f0 folded by octaves into 150-1200 Hz; drop any stage above 1.6 kHz; bandwidth 0.12 x centre.
- Noise level 0.45.

State:
- uint32 Phi, Psi, inc, sinc; int na; float L, f, a, g, t, h, gn
- Lcg
- 3 all-pass stages {x1, x2, y1, y2, a1, a2}
- a 2048-float history ring for the scope (the only allocation, in init())

Per block (f0 from pitch1/inc1):
1. LIFT. L_end = min(1 + 15A^1.3, max(1, 6000/f0)). Keep na fixed for the block. f ramps from L_start - na to L_end - na, clamped to [0, 1]. If it clamped at 1, next block na += 1 and f restarts at 0; if it clamped at 0, na -= 1 and f restarts at 1. Both sides of a boundary are the identical signal, so integer crossings are seamless.
2. SHIFT. s = 0 for B < 0.06; 0.5*ss((B - 0.06)/0.38) up to 0.44; 0.5 for 0.44-0.56; 0.5 + 0.5*ss((B - 0.56)/0.38) up to 0.94; 1 above. sinc_t = s*inc_t.
3. Anti-aliasing. K = (0.45 fs - (na + 1 + s)*f0)/f0 partials of room. If (na + s)*f0 > 0.45 fs, the gain target is 0. Otherwise a = min(a_user, 0.85, 0.01^(1/K)), which keeps the partial at Nyquist at or below -40 dB.
4. Level. g = 0.6*sqrt(1 - a^2)*loud gives RMS about 0.42 for any a; peak <= 0.6*sqrt((1+a)/(1-a)) <= 2.1. loud = 1/(1 + 0.8*ss((fc - 1000)/3000)) with fc = (L + s + a^2/(1 - a^2))*f0; it tames the ear's 2-5 kHz sensitivity.
5. VANISH, v = C. t = ss(v/0.5), h = ss((v - 0.5)/0.5), gn = 0.45*ss(v/0.6). For each all-pass stage: d = -cos(2*pi*fm/fs), w = tan(pi*0.12*fm/fs), c = (w - 1)/(w + 1), a1 = d*(1 - c), a2 = -c.

Per sample (all coefficients ramped linearly across the block):
Phi += inc; Psi += sinc; theta = na*Phi + Psi. uint32 arithmetic gives exact harmonic multiples and free wrap-around.
sA = sine(theta); sM = sine(theta - Phi); sB = sine(theta + Phi); cb = sine(Phi + 2^30)
den = 1 + a^2 - 2a*cb. It is never below (1 - a)^2 = 0.0225, so nothing blows up.
tone = g*((1 - f)*(sA - a*sM) + f*(sB - a*sA)) / den. DSF(na) and DSF(na+1) share phases, so the crossfade is coherent.
If gn > 0 or t > 0:
  nz = rng.bipolar(); ap = nz through the 3 all-pass stages [y = a2*(x - y2) + a1*(x1 - y1) + x2]
  mid = (1 - t)*tone + gn*((1 - h/2)*nz + (h/2)*ap)
  side = t*(1 - h)*tone + gn*(h/2)*(nz - ap)
Otherwise mid = tone, side = 0.

At v = 0.5 this is N0 S-pi: identical noise in both ears, with the tone in antiphase. On headphones it sits inside the head; a summing speaker cancels it.
At v = 1 the left ear gets white noise and the right ear the same noise all-passed. Both are spectrally flat, and the interaural phase is about 180 degrees only in narrow bands at f, 2f and 3f. That is Huggins' dichotic pitch.

Verified in a pure-Python prototype:
- The closed form matches a 400-term sum to 3e-14.
- LIFT/SHIFT sweeps peak at 1.83; no NaN at MIDI 24-108 with LIFT = 1.
- No clicks at integer LIFT crossings: the sub-60 Hz band stays steady, and the largest second differences are periodic at 1/f0.
- All-pass |H| = 1.0000, with 158-173 degrees of phase at the centres.
- At v = 1 the per-ear spectra are flat within measurement noise (+/-2.2 dB, no structure at the harmonics). The mono sum shows 10-12 dB notches at 220/440/660 Hz (15-24 dB in theory).

Prototype: scratchpad/proto/ghost.py; spectrogram ghost_lift_shift.png in the same folder.

## Controls

A LIFT: the lowest harmonic present, 1 to 16, continuous, with curve A^1.3 for more travel at the low harmonics, and capped at 6 kHz/f0. The finger hears a full reedy tone; then the fundamental drains away while the pitch stays; then a nasal formant; then a whistling band at harmonics 12-16 whose only link to the note is its spacing. On the PocketCHIP speaker this is the 'bass from nowhere' control.

B SHIFT: all partials moved by s*f0, with plateaus at s = 0, 0.5 and 1 (each 12 % of the travel). The finger hears harmonic, then bell or ring-mod inharmonic with the pitch seeming to bend upward (de Boer's rule) while the note is fixed. At the middle detent the note snaps to its phantom octave below (odd harmonics of f0/2, strongest at low LIFT, still in key). Then inharmonic again, then harmonic again one partial higher.

C VANISH: from 0 to 0.5 the tone slides from mid into the antiphase side while diotic noise rises; from 0.5 to 1 the tone is replaced by Huggins noise. On a summing speaker, the voice dissolves into wind and ends as faintly notched wind. On headphones, the tone moves inside the head and stays clear, then lives only as a faint pitch in noise that is flat in both ears.

## Picture

grid 32x16: a harmonic ladder. Rows are harmonic numbers 1 (bottom) to 16 (top); columns scroll over ~1 s. Each partial's amplitude (a^k times its share of the mid signal) lands on row n + k + s, split between rows when SHIFT is off-grid. You watch the band lift off the bottom and drift between the rows.

pts, dots: a dotted 'ghost line' of 24 dots across the dark bottom row. This is the note you hear, drawn where there is no energy.
- At the SHIFT middle detent with low LIFT, the dots drop below the ladder (the phantom octave below).
- With VANISH, the dots scatter vertically by +/-0.15*v and the ladder fades as the tone leaves the mono signal; past 0.5, sparse random speckle (the noise) fills the grid.

wave, 256 points: the last two periods of f0, read from the 2048-sample history ring and normalised. It shows a fast carrier inside an envelope that repeats once per period: the residue pitch, visible, while the spectrum above shows nothing at the fundamental.

## CPU budget

Same calibration: scalar op about 9 cycles, sine_lookup about 45, divide about 25; 1 % = 226 cycles/sample.

Tone path per sample:
- 4 sine_lookups: 180
- den (a^2, 2a*cb, 2 adds): 45
- two numerators: 36
- crossfade: 27
- gain and divide: 35
- 6 ramps: 54
- integer phase work: about 8
About 385 cycles, 1.7 %.

VANISH path (only while v > 0):
- LCG plus int-to-float: 22
- 3 all-pass stages x 6 ops: about 170
- mid/side mixing: about 110
- 3 ramps: 27
About 330 more, so the worst case is about 715 cycles, 3.2 %.

Scope: one store per sample into the ring, plus about 15 cycles/sample for the picture. Per block: 3 x (cosf + tanf) + powf, about 3,000 cycles / 256 = 12.
Memory: 8 KB.

## Discovery

- On the PocketCHIP's own speaker, low notes that were thin suddenly have weight when LIFT goes up. The speaker plays the overtones; your ear builds the bass. That changes what the device can do for bass lines in TOUCH and GENERATE.
- SHIFT's middle detent turns any phrase into its phantom octave-below bass line, which contains no actual sub-bass. Sliding off the detent makes bells whose pitch seems to bend while the note is fixed: playable wrong-note tension.
- VANISH on headphones gives a melody that lives inside the head; on the speaker the same gesture dissolves the voice into wind, so one gesture plays two instruments. Captures are stereo WAV, so the headphone version is kept for the mix (an 'I AM' moment: a voice that exists only in the listener).
- With delay on, a shifted phantom and its echo form two offset complexes that beat: rhythmic roughness accidents.
- LIFT high plus SHIFT slightly off zero gives an eerie 'singing saw' whistle whose bass you hear but cannot find.

## Risks and acceptance

- Residue strength. Above LIFT of about 12 the harmonics are unresolved, and some listeners hear the band's own pitch (a whistle) more than f0. That is the far end of the control; LIFT up to about 8 gives a firm phantom pitch.
- Tuning. The SHIFT plateaus at 0, 0.5 and 1 restore harmonicity (0.5 = octave below, in key). Between them the tone is deliberately inharmonic and its perceived pitch drifts; the finger always finds a plateau.
- Blow-up. den >= (1 - a)^2 = 0.0225. Peak tone <= 2.1, plus noise, about 2.6 at most, under the lab's limit of 4. Never NaN.
- Aliasing. a is limited so the partial at Nyquist is at or below -40 dB. LIFT is capped at 6 kHz/f0 so high notes stay audible instead of muting (the prototype muted MIDI 96 and above at LIFT 1 before the cap was added).
- LIFT boundaries. Handled by clamp-and-relabel at block boundaries (verified seamless).
- VANISH needs headphones for its illusion. Huggins pitch is faint, and a minority of listeners do not hear it. The mono effects (filter, delay, reverb) process only the mid, and a big reverb decorrelates the noise and blurs the effect, so it works best with light effects.
- Speaker wiring is unverified. A side-only test tone answers it in 30 s. If the built-in speaker plays only the left channel rather than L+R, VANISH's first half stays audible on it and only the second half dissolves; that is still a 'dissolve into wind' gesture.
- Integration requirement: the synth must apply the amp envelope to side too.
- The 0.45 noise level and the loud() curve are hand-tuned; confirm both with the lab tour.
- All-pass coefficients update per block on gliding notes; the noise hides any steps.

## As built (2026-11-26)

Implemented in `src/audio/eng_ghost.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently (see Review and Polish after review below; the description here is the engine as it now stands). Not heard yet: everything below comes from spectra, numbers and pictures. The finer measurements use the raw engine output (no envelope, no limiter) from a scratch harness compiled on the device.

- Controls: LIFT, SHIFT, VANISH; defaults 0.30, 0.00, 0.00. LIFT 0.30 puts the band on harmonics 4 and up: the fundamental and the next two are gone and the pitch stays.
- Lab: CHECK PASSED: 0 failed, 0 warnings. The worst raw peak over the 189 extreme cases is 1.82. Block-size independence: rms 0.2413 with 256-sample blocks, 0.2415 with 16..215-sample blocks. The 60 s wandering test: rms 0.1578 in the first 5 s, 0.1767 in the last 5 s, dc +0.00009, no runaway. Reset in the middle of a note is safe, and an empty memory ring is harmless (the ring is not used). Scope valid: wave 256, 24 points, grid 32x16. Final tour: D3 defaults -12.5 dB, A4 -15.5, sweep A -14.3, sweep B -13.2, sweep C -15.9 (the mid only: side/mid 0.87 while the tone lives in the side), phrase -13.9, whole render -14.4 dB. Raw engine peak 1.95 (from the SHIFT sweep, where SHIFT is off its plateaus; see known issue 1), dc 0. Hostile input (harness, 256- and 16-sample blocks): NaN macros every 7th block, inc 0 and 0xFFFFFFFF, +-1e30 and Inf macros, re-triggers. No non-finite sample and nothing above 4; the sound recovers. Aliasing (Blackman-Harris spectra): -49 to -51 dB of the total power off the partial grid at MIDI 84-96 with LIFT 1 (the strongest alias near 21 kHz), -58 to -73 dB at MIDI 108, -71 dB at MIDI 72. The -40 dB rule holds at 0.45 fs; the discrete partial just below it sits at -36 to -39 dB.
- CPU (lab bench, median): 3.14 % in all four cases. The median block runs the VANISH path too, because the bench's +-0.05 wobble on C keeps it on about 60 % of the time. 95th percentile 4.6 %. The worst block was about 90 % in every case, which is contention from the other builders on the device.

- **LIFT**: The lowest harmonic present, L = 1 + 15*LIFT^1.3 from 1 to 16, continuous, never above 6 kHz / f0. Between integers the band crossfades from DSF(n) to DSF(n+1), so harmonic n fades out as L passes it. The decay ratio goes from 0.82 to 0.70 as LIFT rises, and the gain keeps the RMS constant (a sweep stays within 0.6 dB; the crossfade dips 0.5 dB at half-integers). Measured on A2 (raw output): every harmonic amplitude matches the closed form to 4 digits, the harmonics below n sit at -106 to -116 dB (the sine table's floor), and the waveform still repeats at the note's period (autocorrelation at 1/f0: 0.9998, 0.9996 and 0.9982 at LIFT positions 1, 4 and 12). Moving from 0: a full reedy tone; the fundamental is gone by 0.12 (-75 dB, then -110 dB); harmonics 4 and up at the default 0.30; a whistling band at harmonics 12-16 above 0.85.
- **SHIFT**: Every partial moves up by s*f0, with s = 0 below 0.06, 0.5 from 0.44 to 0.56, and 1 above 0.94 (smoothstep in between). The plateaus are exact (raw output, A2, LIFT 0). At s = 0.5 the autocorrelation is -1.000 at one period and +1.000 at two, so the partials are exactly the odd harmonics of f0/2 (the phantom octave below). At s = 1 the band is harmonic again from harmonic n+1. Between plateaus the spacing (the residue) stays f0 while the partials slide off the harmonic grid: bell or ring-mod. There the carrier keeps turning under the band's envelope at s*f0, so the peak reaches its bound for every off-plateau setting (known issue 1). Resting on a plateau, the carrier settles into sine phase within about 2 s (difference 3).
- **VANISH**: From 0 to 0.5 the right ear's tone turns in phase from 0 to 180 degrees (by pi*t, t = ss(2v)) while diotic white noise rises (0.5625*ss(v/0.6)). Both ears keep the whole tone, and the turn ends exactly in the design's N0 S-pi (left +tone, right -tone; interaural phase 179 degrees measured). This changed after review: the design's mid -> side crossfade took the tone out of the right ear on the way (v = 0.25: -49 dB) and swung the image to the left ear (difference 7). From 0.5 to 1 the tone leaves both ears (h = ss(2v - 1)) and the right ear's noise becomes the all-passed copy. At 1 the left ear is white noise and the right is the same noise through the Huggins network: stages at fH, 2fH and 3fH (fH = f0 folded into 150-1200 Hz), 0.12 x centre wide, stages above 1.6 kHz faded out. Measured at A3 (raw output, 4 s): per-ear spectra are flat within 1.0-1.2 dB (1/6-octave bands, 100 Hz-8 kHz); the mono sum has notches of -19.4, -24.1 and -26.6 dB at 220, 440 and 660 Hz (2.7 Hz bins); the interaural phase there is 161-177 degrees and near 0 between them. These spectra and the endpoints (0, 0.5, 1) are unchanged by the turn.
- **Picture**: The grid (32x16) is the harmonic ladder. Rows are harmonics 1 (bottom) to 16, with one new column per picture (about 1 s of scroll). Each partial lands on row n + k + s with weight (1-f)a^k + f a^(k-1), split between two rows off the plateaus, sqrt-scaled and multiplied by the tone's share of the mid, so VANISH fades it. Past VANISH 0.5 a sparse random speckle (the noise) fills the new columns. The points are a 24-dot ghost line on the bottom row (harmonic 1): the note you hear, drawn where LIFT leaves no energy. On the SHIFT middle plateau at low LIFT it drops to the bottom edge, harmonic 1/2 (fully below LIFT position 2, not at all from 7; measured dot height 0.002 against 0.031). It scatters by +-0.15*VANISH and is hidden once a note has faded. The wave shows two periods of f0 from a 4096-sample history of the tone, started at the note phase's wrap so the picture stands still. Two periods fit down to 37.7 Hz (MIDI 26), one period down to 26.9 Hz, and below that the whole history is shown, unaligned (fixed after review, defect 2). It is normalised and scaled by the tone's mid share: a fast carrier inside a once-per-period envelope. On the half plateau its two halves are mirror images (odd harmonics of f0/2).

### Differences from the design above

1) Level: the tone gain is 0.75 instead of 0.6 (RMS 0.53 instead of 0.42). The noise level is 0.5625 instead of 0.45, scaled with it, so the designer's tone-to-noise balance is unchanged. With 0.6 the tour sat 2 dB under the first batch: D3 -14.5 dB, A4 -17.4, sweep A -16.2, sweep B -15.1, sweep C -17.9, phrase -15.9, whole -16.3 (raw peak 1.62, check worst 1.45). With 0.75: -12.5, -15.5, -14.3, -13.2, -15.9, -13.9, whole -14.4 (raw peak 1.95, check worst 1.82). loud() is unchanged (known issue 3).
2) LIFT is relabelled inside the block. The block is split wherever L crosses an integer (one more segment per crossing), so L follows the synth's ramp exactly. The design keeps n fixed for the block, clamps f and moves n by one per block, which limits L to one harmonic per block. The test case is raw output with legato leaps A2 <-> A5 at LIFT 1 and a 10 ms glide, where the 6 kHz cap pulls L from 16 to 6.8. With the design's per-block clamp, built as a temporary test switch, 86-100 % of the power sat above 7 kHz for the first 46-58 ms after every upward leap: the band hung above the cap. With 64-sample blocks the same clamp gave 27-45 %, so the result depended on the block size. With the split it is 23-41 % at both block sizes, settling at 48 % (the band's steady state at 6 kHz). Crossings stay seamless. On a slow LIFT sweep (A2, 6 crossings) the largest period-to-period level step is 0.015 dB near crossings and 0.014 dB away from them, and no period's largest second difference stands out from its neighbours (ratio 1.002 near crossings against 1.002 elsewhere). The tour's LIFT sweep, read from the lab WAV, gives 1.010 against 1.019.
3) SHIFT parks the carrier phase. The design leaves the carrier phase under the band's envelope peak (psi - s*phi, mod pi) wherever SHIFT stopped. That is inaudible, but it sets the peak, and sine phase gives the lowest. On a plateau (s exactly 0, 0.5 or 1 for two blocks in a row) it is now pulled to sine phase with a 0.5 s time constant, so every partial moves by at most 0.5 Hz while it settles (measured: +0.22 Hz, decaying to 0 within 2 s). Measured on A2 after a SHIFT excursion: 2.38 -> 1.31 at LIFT 0, 2.16 -> 1.67 at LIFT 0.3, 2.38 -> 1.41 on the half plateau. In the tour the phrase after the SHIFT sweep peaked at 1.91 before and 1.57 after; the tour's raw peak went from 2.03 to 1.95. A lower peak also means less intermodulation from the output limiter (known issue 2).
4) A note from silence takes every setting at once (LIFT position, a, gain, VANISH gains, SHIFT increment) instead of ramping from the last note, and its phases restart as after reset(), so it starts in sine phase whether or not the synth went to sleep (with effects on it stays awake). The test is whether a block starts where the last one ended. The synth starts every block from the last block's end values and moves pitch and macros only while the voice is below 1e-4, so a block that starts elsewhere (pitch or any macro) is a voice re-aimed in silence. As first built, the rule was a trigger after a gate-off block with inc0 == inc1, which also snapped an audible same-pitch re-strike while a macro moved; that clicked (review defect 1, see Polish after review).
5) Huggins stages: a stage that crosses 1.6 kHz fades in or out over 256 samples instead of switching. The octave fold of fH and the 1.6 kHz limit both have 3 % hysteresis, and the coefficients are recomputed only when the pitch changes. Measured: a 6 s glide from A3 to D6 at VANISH 1 keeps both ears at 0.32-0.33 RMS in every 0.1 s window, and the largest sample step (1.17) is that of the white noise itself (1.12).
6) The picture's wave reads a history of the tone (before VANISH) scaled by the tone's mid share, not the mixed output, so it flattens as the tone leaves the mono signal instead of filling with noise. The history is a member array (4096 floats, 16 KB; 2048 before the review), not an init() allocation, so init() cannot fail.
7) VANISH's first half turns the right ear's phase instead of crossfading the tone from mid to side (after review, defect 3). L = tone, R = cos(p) tone - sin(p) quad with p = pi*t, where quad is the same band in cosine phase, (cos theta - a cos(theta - phi)) / den with the same LIFT crossfade (three more sine lookups, only while 0 < v < 0.5). Both ears keep the whole tone and the interaural phase rises smoothly to 180 degrees. The end state at v = 0.5 is exactly the design's N0 S-pi, and the second half is unchanged. The design's crossfade emptied the right ear on the way (-25.8 dB at v = 0.25), so the tone swung to the left ear on headphones instead of moving inside the head.
8) Per-block costs (after review, a note on 16-sample pieces): A^1.3 (powf) is computed only when LIFT moves, the alias limit's expf is skipped where it cannot bind (more than 23.3 partials of room), the block-length constants (picture envelope, phase parking) are computed only when the block length changes, a gliding pitch redesigns the Huggins stages at most every 64 samples and only after a 0.1 % move (at once when the octave fold changes), and one sum of magnitudes guards the whole state instead of 24 comparisons.

### Review

Approved with defects: one major, two minor, two polish. The reviewer re-ran everything on the device with an independent harness.
- The tone path matches a double-precision additive reference within -94 to -97 dB over 18 runs, including 15-harmonic LIFT jumps inside 16 samples (62 integer crossings each).
- den >= 0.0324 on every path.
- A 300,000-block fuzz (1-300-sample blocks, hostile inputs) is clean: max |x| 2.383, a <= 0.820, L 1..16, n 1..16, no invariant broken.
- The VANISH network is stable at every pitch.
- A note after a pause (a new pitch, effects on, no reset) is bit-identical to a fresh engine.
- The phase parking pulls by at most 0.42 Hz.
- Legato leaps at LIFT 1: the largest second difference after a leap is 1.21 against 1.05 elsewhere at 256-sample blocks, and 1.05 against 1.05 at 16.
- The K-weighted tour loudness is in line with THROAT: -9.0 to -10.2 against -8.7 to -9.9 per segment.
- Defects: the snap on an audible same-pitch re-strike (major); the scope wave reading past its history at MIDI 24-38 (minor); VANISH's hard-left swing on headphones (minor, design-level); the as-built peak text (polish); loud()'s quiet top octave (polish, ear check first).

### Polish after review

- Defect 1 (major): an audible same-pitch re-strike snapped and clicked while a macro moved.
  - The snap rule is now "this block does not start where the last one ended": either the pitch (inc0 against the last inc1) or any macro (the clamped a0, b0, c0 against the last a1, b1, c1). The synth moves those only while the voice is below 1e-4, so this catches exactly a voice re-aimed in silence. The phases restart on the same condition, and the old trigger-after-gate-off rule is gone (difference 4).
  - Measured with the reviewer's twin-render test, re-run on the fixed engine:
    - A re-strike now renders identically with and without the trigger flag in all 15 cases (largest difference 0).
    - Step at the block boundary for LIFT 0.3 -> 0.8, released 4 / 20 blocks: 0.086 / 0.118 before, now 0.0001 / 0.0032, the same as without a snap.
    - With 4 blocks of release: LIFT 0.3 -> 0.35 went 0.030 -> 0.0012, and VANISH 0 -> 0.6 went 0.028 -> 0.0012.
    - A same-pitch note after a pause with LIFT, SHIFT and VANISH changed: before, the onset peaked at 2.13 and fell to 1.54 over 3 s; now it is 1.31 from the first block, like a fresh note.
    - A note after a pause at a new pitch is still bit-identical to a fresh engine. In my synth-like harness (effects on, no reset), repeated onsets are bit-identical.
- Defect 2 (minor): the scope wave read past its history at MIDI 24-38.
  - The window reaches back + 2.5 periods (or back + 1.5), and back is less than one period, so the branches now test 3.5 and 2.5 periods.
  - The history grew to 4096 samples (+8 KB). Two periods fit down to 37.7 Hz (MIDI 26), one period down to 26.9 Hz.
  - Measured with the reviewer's test, re-run: snapshots reading past the history at MIDI 24 / 28 / 33 / 36 / 38 went from 74 / 46 / 73 / 32 / 7 of 75 to 0 at every note from MIDI 21 to 50, with shape error 0.00.
  - The as-built note "one period below 43 Hz" was wrong (the old code switched at 54 and 32 Hz) and is corrected.
- Defect 3 (minor, design-level): VANISH swung the tone hard left on headphones.
  - The first half's mid -> side crossfade is replaced by a phase turn of the right ear: L = tone, R = cos(p) tone - sin(p) quad, p = pi*t (difference 7).
  - I chose this one-ear turn over the reviewer's symmetric quadrature (both ears at +-p/2). The symmetric version ends in cosine phase, so on a plateau the channels peak at 2.90 (LIFT 0) / 2.67 (LIFT 0.3) for the whole second half of VANISH. The one-ear turn ends exactly in the design's sine-phase N0 S-pi: 1.83 / 2.19. Its cost is cosine phase in the right ear at the middle of the turn, around v = 0.25: the bound plus the noise, 2.60 at LIFT 0 (2.33 measured at A3, LIFT 0.3).
  - Per-ear tone at A3, LIFT 0.3, before: left 0 dB, right -2.0 / -10.9 / -25.8 dB at v 0.11 / 0.21 / 0.25. After: both ears 0.0 +- 0.1 dB at every v (also in the reviewer's sweep).
  - Interaural phase: 0, 19, 90, 161 and 179 degrees at v 0, 0.1, 0.25, 0.4 and 0.5 (pi*t gives 0, 18.7, 90, 161.3, 180).
  - The mono sum keeps cos(p/2) of the tone (-3 dB at v = 0.25, where the crossfade kept -6 dB) and is 0 at 0.5 as before. The second half and the Huggins endpoint are unchanged (per-ear spectra and notches identical).
  - The turning band crosses LIFT integers seamlessly: on the noise-free side signal at v = 0.25 the second-difference ratio is 1.002 near crossings and 1.005 elsewhere.
  - CPU, in the reviewer's worst-case bench (median, 256-sample blocks): 3.85 % with the right ear turning (VANISH 0.25), against 3.17 % before, so the turn costs about 0.7 points while 0 < v < 0.5. VANISH 0 stays at 1.38 % (was 1.39 %); VANISH 0.75 is 3.32 % (was 3.17 %; two more gain ramps in the VANISH pass).
- Polish 4 (docs): the peak text said "while SHIFT moves". It holds for every off-plateau SHIFT setting (76 % of the travel). Corrected in the SHIFT bullet and known issue 1, with the reviewer's numbers (2.38 / 2.16 / 1.98 / 1.79 off the plateaus and 1.31 / 1.67 / 1.80 / 1.74 parked, at LIFT 0 / 0.3 / 0.6 / 1) and the reviewer's decision against a trim.
- Polish 5: loud() leaves the top octave quiet. Not changed; see known issue 3. K-weighted, GHOST is within +-1 dB of THROAT at MIDI 45-69, 1.0-2.1 dB under it at 76-102, and 4.7 dB under at 108, of which 2.2 dB is the crossfade dip at the LIFT cap.
- Note (16-sample pieces): the per-block costs are trimmed (difference 8). In the reviewer's worst-case bench (pitch gliding every block, LIFT jumping, SHIFT moving, VANISH 0.75), the median went from 5.70 % to 4.61 % at 16-sample pieces, and from 3.67 % to 3.69 % at 64.
- Note: the side bypasses drive, filter, delay and chorus. Documented as known issue 4.
- Lab after the polish:
  - CHECK PASSED, 0 failed, 0 warnings. Worst raw peak 1.82 (per channel 2.34, the lab's new column). Block sizes 0.2413 / 0.2415.
  - The 60 s wander's last 5 s rose from 0.1767 to 0.2107. VANISH wanders through the turn there, and the mid now keeps cos(p/2) of the tone instead of 1 - t.
  - Tour: D3 -12.5 dB, A4 -15.5, sweep A -14.3, sweep B -13.2, sweep C -15.4 (was -15.9: the mid keeps cos(p/2) of the tone during the turn), phrase -13.9, whole -14.3. Raw engine peak 1.95, 2.19 per channel, dc 0.
  - In the tour WAV's VANISH sweep the right channel no longer dips. At C 0.09 / 0.16 / 0.22 / 0.28 it was -14.9 / -17.8 / -22.8 / -21.8 dB against a left of -13.4 to -13.6; it is now -13.5 / -13.5 / -13.5 / -13.2, within 0.1 dB of the left, and the second half is identical.
  - Lab bench, median: defaults D3 3.82 %, defaults A5 3.83 %, all macros at 1 3.29 %, all macros at 0 3.82 % (before: 3.14 % in all four); 95th percentile up to 5.3 %. The bench's +-0.05 wobble on C puts the defaults cases inside the turn (0 < v < 0.5), where the quadrature band costs about 0.7 points; at VANISH 0 the engine costs about 1.4 %. The worst blocks (about 91 %) were contention from the other builders.
  - The default scope picture is unchanged, except that the ladder and wave fade with cos(p/2) through the turn.

### Known issues

1) Peaks: the band is a coherent pulse train.
   - On a SHIFT plateau (sine phase once parked) the tone peaks at 1.31 / 1.67 / 1.80 / 1.74 at LIFT 0 / 0.3 / 0.6 / 1 (A2).
   - For every SHIFT setting off its plateaus (76 % of the travel) the carrier keeps turning under the envelope, so the peak reaches its bound, 0.75*sqrt((1+a)/(1-a))*loud: 2.38 / 2.16 / 1.98 / 1.79, with the RMS unchanged. The check's grid only samples plateaus, hence its 1.82.
   - With VANISH the channels add the noise: up to 2.90 at LIFT 0 with SHIFT off its plateaus and VANISH 0.5. On a plateau, the N0 S-pi state peaks at 1.83 (LIFT 0) or 2.19 (LIFT 0.3), and the right ear reaches the bound plus the noise (2.60 at LIFT 0) at the middle of its phase turn.
   - The reviewer decided against a trim. The peaks are deterministic and bounded (tone <= 2.39, channel <= 2.90, under the lab's 4 and into the synth's output limiter). A THROAT-style trim would cut 2.4-4 dB over most of SHIFT's travel and pump near the plateaus, where the carrier's rotation period 1/(2 s f0) is as long as 4.5 s (B 0.07 on A2).
   - The lab's raw peak, max(|mid|, |side|), understates channel peaks for side engines. The lab now also reports a per-channel peak: 2.34 in the check's grid.
2) Fixed when this batch was merged with the transparent output limiter (2026-11-27). The old limiter, `soft_clip` on every sample, put back some of what GHOST leaves out: its cubic term intermodulated the band and recreated the missing low harmonics (measured by passing raw output through soft_clip(raw x 0.5 x 2v^2) at A2: harmonics 1-3 at -43, -36 and -32 dB under the band's first partial at the default volume 0.6, and -28, -22 and -17 dB at volume 1), and with SHIFT off its plateaus it added mirror products at |m + s| f0, the X pattern in the tour's SHIFT sweep spectrogram (-29 dB at volume 0.6, -16 dB at volume 1, for s = 0.25 at LIFT 0). The new limiter, `output_limit`, is exactly linear up to 0.7 (-3.1 dBFS). Measured on its branch (docs/BENCHMARKS.md, Output limiter; A2, LIFT 0.30, harmonics 1/2/3 re harmonic 4): -115/-109/-105 dB at volume 0.6, the engine's own floor; -45/-39/-36 dB at 0.8; -27/-22/-18 dB at volume 1, where any limiter saturates. The lab's WAV writer renders at the gain of volume 0.7, where GHOST just touches the knee: -74/-68/-66 dB in the lab's own WAV, against -37/-30/-26 through the old writer. `fragments --old-limiter` brings the old curve back to compare by ear.
3) loud() leaves the top octave quiet, and I kept the design's curve (review polish 5).
   - By RMS, GHOST is 2-3 dB under THROAT at MIDI 76-102 and 4.6 dB at MIDI 108. K-weighted (BS.1770 filter, held notes, lab gain), against THROAT's defaults note by note, it is within +-1 dB from MIDI 45 to 69, 1 to 3 dB louder at MIDI 24-36 (the band sits where the ear is sensitive), 1.0 to 2.1 dB quieter at MIDI 76-102, and 4.7 dB quieter at MIDI 108.
   - 2.2 dB of the MIDI 108 gap is the LIFT crossfade dip at the 6 kHz cap (L = 1.43 with a = 0.19), not loud().
   - Easing loud() back above 5 kHz would lift MIDI 84-102 (band centroids at 6-7 kHz) by about 1 dB and MIDI 76 (3.8 kHz) not at all.
   - With the ear check still to come, and a K-weighted gap of 1-2 dB in the range of the differences between engines, I left loud() as designed.
4) VANISH and the mono effects: the side bypasses the synth's drive, filter, delay and chorus (it joins after the chorus, before the reverb). As VANISH rises, the turning tone leaves those effects (fully at 0.5) while the noise in the mid keeps them, so a filter or delay on GHOST acts on the tone only at low VANISH. On headphones, an interaural phase of 90 degrees (v = 0.25) still pulls the partials below about 1.3 kHz somewhat towards the left ear; the level no longer does.
5) Not heard: the residue pitch's strength across LIFT, the phantom octave, the bells between the plateaus, the right ear's phase turn, N0 S-pi and Huggins pitch on headphones, and the noise balance. Whether the PocketCHIP speaker sums L+R or plays only the left channel turned out to be moot: it has no built-in speaker (2026-11-27).
