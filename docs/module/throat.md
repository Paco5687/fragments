# THROAT (engine)

Design proposal (lens: voice-body), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. Where these notes speak of the device's speaker, read a single speaker or earbuds on that jack: what they say about a mono sum still applies to one.

**Tuvan overtone singing under one finger: a drone at the touched note with a whistle locked exactly onto one of its harmonics, so sweeping Y plays the harmonic series in tune. A GROWL control walks the vocal folds down the period-doubling route to chaos: the kargyraa octave drop, a second drop, vocal fry and a hidden period-3 window.**

## Why it is unusual

Closest existing things: formant, vowel and speech models (Mutable Instruments Braids VOWL and Plaits speech, Yamaha FS1R formant sequences, Plogue Chipspeech and Alter/Ego); the old patch of a resonant band-pass swept over a sawtooth; and the jaw harp or khomus, which picks overtones of a drone with mouth resonance. None of them does either of these two things. (1) A very narrow formant locked to an exact integer harmonic of the drone, quantised with hysteresis and gliding in time, so a finger sweep plays an in-tune overtone melody at any pitch. In the prototype the whistle sits 23-33 dB above its neighbouring harmonics, as loud as the fundamental. (2) The voice's own nonlinear dynamics. GROWL runs a logistic map once per glottal cycle, so one control follows the bifurcation route that has been documented in real voices: kargyraa's ventricular folds closing every second cycle, vocal fry, subharmonics and chaos in infant cries (the nonlinear voice studies by Herzel and colleagues). The route goes fixed point, period 2 (an octave down), period 4 (two octaves down), cascade, chaos, then the period-3 window (an octave and a fifth down). It behaves like a singer, not a filter. It also suits this hardware: the 1-3 kHz whistle is one of the few things the PocketCHIP's tiny mono speaker reproduces well, while drones below about 300 Hz barely register on it.

## Algorithm

STATE (fixed members, nothing allocated): uint32 phase; float x (logistic state, 0.5), amp_t, g, abar, p2; int32 jit; float lp (drone low-pass); four 2-pole resonators {y1,y2,a1,a2,b0}: F1, W1, W2 (W1 and W2 share coefficients and run in cascade), F3; float h_cur; int h_tgt; Lcg breath; uint32 side_lfo; scope accumulators.
reset(): phase=0, x=0.5, filter states 0, g=amp_t=1, h_cur=h_tgt=round(3+13a), so every note's growl is deterministic.

PER BLOCK (n samples):
1. f0 = inc1*fs/2^32.
2. OVERTON: hc = 3 + 13*a1. Hysteresis quantiser: if |hc - h_tgt| > 0.6 then h_tgt = round(hc). Cap: h_tgt <= max(2, floor(9000/f0)). Harmonic portamento: h_cur += (h_tgt - h_cur)*(1 - exp(-n/(0.035*fs))); snap when within 0.002. (A soft snap in macro space was tried first and failed: resting between harmonics left the whistle at -40 dB.)
3. FOCUS: Q = 6 + 64*b1^2. Whistle: fw = h_cur*f0, BW = max(fw/Q, 3 Hz), th = 2*pi*fw/fs, r = exp(-pi*BW/fs), a1 = 2r*cos th, a2 = r^2, b0 = (1-r)*sqrt(1 - 2r*cos 2th + r^2) (unity gain at the peak). Ramp a1, a2 and b0 linearly from the previous block across this one. F1: fc = 650 - 300*b1 - 80*a1 Hz, BW 90 Hz. F3: 2700 Hz, BW 180 Hz; if fw < 2700, fc3 = 2700 + (fw - 2700)*0.5*b1 (the F2-F3 clustering of sygyt). F1 and F3 use the same unity-peak design and step once per block. Gains (ramped): gd = 0.5 - 0.25*b1 (drone low-pass), g1 = 0.6 - 0.25*b1, gw = 0.6*(0.25 + 0.75*b1)*h_cur^0.8 (cancels the saw's 1/h roll-off), g3 = 0.3 - 0.25*b1. Drone low-pass k = 1 - exp(-2*pi*min(4*f0, 2000)/fs). Output gain 1.6.
4. GROWL: r_log comes from a piecewise-linear table over c1: (0, 2.90) (0.15, 3.00) (0.45, 3.449) (0.60, 3.544) (0.70, 3.569) (0.80, 3.74) (0.84, 3.8284) (0.90, 3.8415) (1, 3.99). That runs fixed point, period 2, period 4, cascade, chaos, then the period-3 window held across 0.84-0.90, then chaos. depth = clamp((c1 - 0.10)/0.35, 0, 1); J = 0.03*depth.
5. Side LFO at 0.13 Hz: sg = 0.3*sin(side_lfo), ramped.

PER SAMPLE:
  inc += dinc; phase += inc + jit;                          // integer
  if (phase < inc) {                                        // integer test: a glottal cycle just closed
     x = r_log*x*(1-x); if (!(x > 1e-6f && x < 0.999999f)) x = 0.5003f;   // also rejects NaN
     a = 4x/r_log; amp = clamp(1 - 1.8*depth*(1-a), 0.05, 1);
     abar += 0.1*(a-abar); p2 += 0.1*(amp*amp - p2);
     amp_t = amp / sqrt(max(p2, 0.1));                     // per-cycle loudness makeup (at most x3.2)
     jit = (int32)(inc*J*(a - abar)); }                     // alternating long/short periods, mean-removed
  t = phase*2^-32; dt = inc*2^-32; saw = 2t - 1 - poly_blep(t, dt)   // DRIFT's poly_blep; branch chosen by integer tests (phase < inc, phase > 0u-inc)
  g += (amp_t - g)*0.2;                                     // about 0.1 ms, so no step at closure
  noise = (phase < 0x9999999Au) ? 0.04f*lcg.bipolar() : 0;   // pitch-synchronous breath during the 60 % open phase
  e = saw*g + noise;  lp += (e - lp)*k;
  w = W2(W1(e));                                            // 2-pole: y = b0*x + a1*y1 - a2*y2
  out = 1.6*(gd*lp + g1*F1(e) + gw*w + g3*F3(e));
  side = sg*gw*w;   // has_side() = true: the whistle drifts around the head on headphones and cancels in mono

PROTOTYPE CHECK (pure-Python model of exactly this rule set, 0.6 s renders, measured with Goertzel; scratchpad/proto/voice_body/throat_check.py):
- At FOCUS 1 the whistle sits 23-33 dB above both neighbouring harmonics for h = 6..16 (19 dB at MIDI 28), at the same level as the fundamental.
- RMS 0.19-0.27 and peak <= 0.63 (before the 1.6 gain) from MIDI 28 to 93.
- GROWL 0.30 puts an f0/2 component 11 dB under the fundamental; 0.45 makes it equal, which is full kargyraa heard an octave down.
- GROWL 0.87 gives an f0/3 component 2.7 dB under the fundamental (the period-3 window); 1.0 is broadband chaos.
- Without makeup the RMS fell from 0.26 to 0.13 at GROWL 1, which is why the per-cycle makeup is there.

## Controls

Suggested defaults for an immediate sygyt on first touch: OVERTON 0.4, FOCUS 0.8, GROWL 0.

A  OVERTON (0..1, linear in harmonic number 3..16; quantised with 0.6 hysteresis; 35 ms slide between harmonics). Chooses which harmonic of the drone the whistle sits on. Sweeping gives an in-tune melody stepping up the natural series over a steady drone: do, sol, do, mi, sol, the flat 'blue' 7th (-31 cents), do, re, mi, the 'alien' 11th (-49 cents), sol, the 13th... At low FOCUS the same control moves a broad second formant, so it reads as a vowel glide (o -> a -> e -> i).

B  FOCUS (0..1; Q = 6 + 64*B^2, squared so the narrow end is fine-grained; F1 650 -> 350 Hz; level moves from the vowel paths to the whistle). Sweeping tightens an open 'aaa' drone into the piercing, glassy sygyt whistle, with F3 sliding down to cluster under it on the way.

C  GROWL (0..1, piecewise-linear to the logistic parameter 2.90..3.99). Clean at 0; rough at 0.2; the drone drops a full octave at 0.45 (kargyraa); two octaves down at 0.5-0.6; snarling chaos and vocal fry from 0.7; a sudden eerie lock an octave and a fifth below at 0.84-0.90 (the period-3 window); chaos again at the top. The whistle stays clean above the growl because its band is narrower than f0/2.

## Picture

wave[256] (nwave = 256): the vocal tract's magnitude response from 0 to 5 kHz on a log axis, with -40..0 dB mapped to -1..1. This is the 'mouth': the F1 hump, the whistle's needle and the F3 bump. The needle sharpens as FOCUS rises and hops sideways as OVERTON moves.

pts (joined = false): the drone's harmonics 1..32 as dots. x = log position of h*f0; y = level after the tract, evaluated once per publish (32 harmonics through 4 resonators), so the whistled harmonic is the dot perched on the needle. With GROWL > 0.15, dimmer dots appear at the half-harmonics (h + 1/2)*f0 at the subharmonic level, and in the period-3 window at the thirds. You literally see the period-doubling cascade fill in between the harmonics.

grid 32 x 16: a scrolling harmonic piano roll. Columns are time (newest on the right, about 0.1 s each, about 3 s visible); rows are harmonics 1..16 from bottom to top; the value is that harmonic's level. The overtone melody you are whistling shows as a bright trail stepping between the rungs of the harmonic ladder.

Why it is compelling: it makes an acoustic secret visible. The 'melody' is nothing but one harmonic of the drone being lit up, and the display shows exactly which one, in the PocketCHIP's chunky pixel style.

## CPU budget

CALIBRATION from docs/BENCHMARKS.md: the engines measure 3.1-3.8 % with effects off. That figure includes the shared envelope and int16 output stage (two soft_clip divides per frame, about 1.2-1.3 %). PURE's loop is about 36 VFP ops plus 2 divides for about 2.5 % (about 570 cycles), which works out to about 14 cycles per scalar VFP op. The Cortex-A8 VFP-lite is not pipelined, and float compares stall on vmrs. So the 6 % budget (1,360 of 22,676 cycles per sample) is about 95 VFP ops.

THROAT per sample:
- phase + saw: 4
- BLEP, amortised: 0.2
- cycle-amplitude smoothing: 3
- source gain: 1
- breath: 3
- drone low-pass: 3
- four 2-pole resonators: 4 x 5 = 20
- whistle coefficient ramps: 2
- mix with gain ramp: 8
- side: 2
That is about 46 VFP ops plus about 6 integer ops, with no divides and no float compares in the loop: about 650 cycles.

Per block: four resonator designs (expf, 2 cosf and sqrtf each), about 1,000 cycles, or about 4 cycles per sample. Per publish (30 Hz): the 32-harmonic ladder through 4 resonators, about 2,300 ops, about 20 cycles per sample amortised.

Total: about 675 cycles per sample, about 3.0 % of the core. --bench would show about 4.3 % because it includes the shared stage, which is close to PURE. State is under 1 KB.

## Discovery

- Every note hides a harmonic series and OVERTON reveals it. The non-12-TET harmonics (7th, 11th, 13th) give 'wrong' notes that are perfectly consonant with the drone: exotic melodies you would never find on a keyboard.
- HOLD = DRONE with Y on OVERTON is instant khoomei improvisation. Y on GROWL gives an octave drop and rise you can ride. The period-3 window is a secret worth stumbling on.
- In GENERATE mode every phrase note carries a whistle on the same harmonic: parallel just-intonation harmony.
- FOCUS halfway with GROWL around 0.3 gives a rough, vowel-singing creature; FOCUS 1 with GROWL 0.45 gives the classic deep kargyraa under a clean sygyt whistle, the 'two voices from one throat' effect.
- It projects on the built-in speaker (the whistle) and floats in stereo on headphones (the whistle drifts on the side signal).
- The logistic state resets per note, so the same settings and notes give the same growl: captures are reproducible from their metadata.

## Risks and acceptance

- Whistle falling between harmonics, giving a silent formant: fixed by the hysteresis quantiser plus the 35 ms glide in time (verified; the macro-space soft snap left -40 dB holes).
- Narrow resonator during fast pitch glides: the whistle loses energy briefly and re-locks within milliseconds. Direct-form coefficient sweeps can bump the level by about 1 dB per harmonic step and up to about 6 dB on octave glides. If that is audible, switch W1 and W2 to the coupled (Gold-Rader) form (+1 op each), which holds amplitude under frequency change. r < 1 always, so the filters are always stable.
- Level: GROWL removes energy (alternate cycles drop to 5 %); the per-cycle makeup 1/sqrt(mean amp^2) restores it. The prototype RMS stays at 0.19-0.27 from MIDI 28 to 93; the 1.6 gain puts peaks near 1.0.
- Pitch: the drone is exact (phase accumulator). The whistle is in just intonation against the drone (7th -31, 11th -49, 13th +41 cents against 12-TET), which is the point, and OVERTON chooses it. GROWL >= 0.45 deliberately moves the perceived pitch down an octave (or an octave and a fifth); that is the controllable deviation. The period jitter is mean-removed, so drift stays under 0.1 %.
- Aliasing: the polyBLEP saw behaves as in DRIFT; the whistle is capped at 9 kHz; the tract attenuates the top.
- Robustness: the logistic state is guarded every cycle (the range test also rejects NaN). Silence is exact because the r < 1 filters decay, the FPU flushes to zero, and the synth's envelope closes.

OFFLINE ACCEPTANCE (about 45 min of work including these):
- Goertzel at h*f0 against (h±1)*f0 >= 20 dB for h = 6..16 at FOCUS 1, MIDI 36-84.
- The f0/2 level follows GROWL (<= -30 dB at 0.15, within 3 dB of the fundamental at 0.45).
- A 60 s render with random macro sweeps shows no NaN, peak < 1.5, and no sample-to-sample jumps above a click threshold.
- Exact zeros after release.

## As built (2026-11-26)

Implemented in `src/audio/eng_throat.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently.

- Controls: OVERTON, FOCUS, GROWL; defaults 0.40, 0.80, 0.00.
- Lab: CHECK PASSED: 0 failed, 0 warnings. The worst raw peak over the 189 extreme cases is 1.73. Block-size independence: rms 0.2491 with 256-sample blocks, 0.2478 with 16..215-sample blocks. The 60 s wandering test has dc -0.00001 and no runaway. Reset in the middle of a note is safe, and an empty memory ring is harmless. Scope valid: wave 256, points about 30, grid 32x16. Final tour: D3 defaults -12.5 dB, A4 -14.8, sweep A -11.7, sweep B -11.3, sweep C -12.1, phrase -11.9, whole render -12.4 dB. Raw engine peak 1.33, dc 0, side/mid 0.08-0.13.
- CPU (lab bench, median): 2.87 %.

- **OVERTON**: OVERTON: picks the harmonic of the drone that the whistle locks onto, from 3 to 16, with hysteresis and a 35 ms slide between harmonics. Sweeping it plays the natural series in tune, including the flat 7th and the 11th. At low FOCUS the same control glides a broad formant like a vowel (o-a-e-i).
- **FOCUS**: FOCUS: Q runs from 6 to 70 (6 + 64*B^2). F1 moves from 650 to 350 Hz, F3 drops to cluster under the whistle, and the level moves from the vowel paths to the whistle. The sound goes from an open 'aaa' drone to a piercing, glassy sygyt.
- **GROWL**: GROWL: drives a logistic map once per glottal cycle (r = 2.90 to 3.99). It is clean at 0 and rough at 0.2. At 0.45 the drone drops a full octave (kargyraa, with f0/2 level with the fundamental). Period 4 comes in around 0.5-0.65, snarling chaos and vocal fry from about 0.7, and an eerie period-3 lock an octave and a fifth down at 0.84-0.90 (f0/3 about 3 dB under the fundamental). The top is chaos again.

### Differences from the design above

1) The output gain is 2.0*(0.85+0.15*FOCUS) instead of 1.6. At 1.6 the tour sat at -14 to -16.5 dB, at the bottom of the target range; it now sits at -11 to -15 dB. 2) The per-cycle makeup floor depends on FOCUS: p2 >= 0.16 + 0.24*(1-FOCUS), so the maximum makeup is x2.5 at FOCUS 1 and x1.6 at FOCUS 0. The spec's fixed 0.1 floor (x3.2) gave raw peaks of 2.2-2.4 at FOCUS 0 with GROWL 1, because the broad formants pass the loud cycles straight through while the narrow whistle smooths them. 3) The logistic state x is also reset to 0.5 on every trigger, not only in reset(), because the synth calls reset() only on engine switch or wake, and the spec wants each note's growl to be deterministic. 4) The whistle frequency is clamped to 0.42*fs, and the phase increment to roughly 0.2 Hz..10 kHz. This guards fast upward glides, where h_cur is still high while f0 jumps, and keeps the BLEP division defined. 5) The scope curve includes the source slope, as described in scope_notes, so the dots perch on it, and the log axis starts at 30 Hz rather than 0. 6) The direct-form resonators were kept, since no audible level bumps showed up on harmonic steps or phrase glides; the coupled form was not needed. Everything else follows the spec as written: hysteresis quantiser, 35 ms harmonic glide, unity-peak designs, ramped whistle coefficients and gains, F1/F3 stepped per block, growl table, jitter, breath and the 0.13 Hz side LFO.

### Review

Approved. Remarkable, and I approve it. I verified it on the device: the build and CHECK PASSED with 0 failures and 0 warnings (worst raw peak 1.73). The bench median is 2.85-2.89 % in every case. The worst block was 6.9-26.9 % in clean runs. Random 90-480 % outliers jumped between cases from run to run, and nothing in the engine's code can cause a spike that size, so I put them down to other engineers' processes running on the device during the bench. Tour levels are -11.3 to -14.8 dB with dc 0.

### Polish after review

- Defect 1 (minor): period 4 (GROWL 0.5-0.65) too weak, f0/4 about 22 dB under the fundamental: I did not use the suggested a^3. Instead I added a downward-only period-4 emphasis in the per-cycle block of src/audio/eng_throat.cpp. The raw amp of each cycle is kept for two cycles (new members amp_h1_ and amp_h2_). With d2 = amp - amp_two_cycles_ago, if d2 < 0 then amp += 5*depth*d2, clamped at 0.05. d2 is exactly 0 at the fixed point and in period 2, so those regions are unchanged. In period 4, d2 is pure period-4 content. Using only the downward side keeps the loud pair's period-2 swing; the symmetric version gave up f0/2 roughly dB for dB against the 0.05/1.0 clamps. k18 is unchanged. The scope also gets a period-4 detector (e4r_/e4i_, cyc_ now kept mod 12) and draws quarter-harmonic dots. For speed, all sub-harmonic dots now read their level from the tract curve already computed in mags_ (skipping the needle column) instead of calling tract_mag, about 160 fewer calls in a publish block. (Goertzel on the mid channel, hold MIDI 57, A 0.2, FOCUS 0.8, 1-4 s, levels relative to f0. Before -> after. GROWL 0.45: f0/2 -1.7 -> -1.2 dB (spec asks for within 3 dB). GROWL 0.5: f0/4 -25.3 -> -16.1 dB. GROWL 0.55: f0/4 -23.5 -> -12.4, 3f0/4 -18.5 -> -7.0, f0/2 -2.4 -> -3.8. GROWL 0.6: f0/4 -22.4 -> -10.1, f0/2 -2.6 -> -4.8. GROWL 0.65: f0/4 -22.5 -> -10.1, f0/2 -2.6 -> -4.7. GROWL 0.87 period-3 window: f0/3 -4.5 -> -3.5. Other pitches at GROWL 0.6, after only: MIDI 45 f0/4 -9.0, f0/2 -3.9; MIDI 69 f0/4 -7.9, f0/2 -1.7; FOCUS 0.3 f0/4 -9.3. At GROWL 0.45 f0/2 is -0.3 dB at MIDI 45 and +1.7 dB at MIDI 69. The suggested cube, run in a Python model of the loop that matched the device within 0.2 dB, only reached f0/4 -22.5 / -20.6 dB at GROWL 0.55 / 0.65 with k = 1.5 or 1.8. The reason: with k = 1.5 both quiet cycles fall on the 0.05 floor and their period-4 difference is lost. The tour's C-sweep centroid now drops to about 1.1 kHz instead of 1.2 kHz in the period-4 stretch, and the spectrogram shows the new f0/4 lines.)
- Defect 2 (minor): clamp01(NaN) returned NaN: clamp01 is now `v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f`, so NaN maps to 0. The new members (amp_h1_, amp_h2_, e4r_, e4i_) were also added to the post-block sanity guard and its reset. (I added a temporary in-file hook that set a1, b1 and c1 to NaN on every 7th block, ran the full check, then removed the hook (the file is restored). With the old clamp01: CHECK FAILED with 6 failures, output stuck at non-finite (rms 0.0000) because the NaN whistle coefficients survive the state guard. With the new clamp01: CHECK PASSED, all 7 tests, worst raw peak 1.47.)
- Defect 3 (minor): raw peak 1.73 in the check and about 1.9 in the MIDI 24 / FOCUS 0 / GROWL 1 phrase corner: I did not use the pitch-dependent p2_floor: modelling the 189-case grid showed the worst corners at MIDI 50-69 with FOCUS 0-0.5, outside its MIDI < 40 range. The overshoot comes from the growl makeup gain; the clean voice at those corners peaks at about 1.3. Instead I added a block-rate peak trim. It acts one block late with an instant attack and a 0.3 s release, holds the peak at kTrimAt = 1.35, and is folded into the per-block output-gain targets (og), so it costs nothing per sample and also scales the side signal. A soft knee from 1.35 towards 1.5, y = T + ex/(1 + ex/0.15), runs only in blocks whose peak passed 1.35 and catches the first burst of a note before the trim reacts. The only per-sample cost is a fabsf plus a max. (Check, 189 extreme cases, worst raw peak: 1.73 at the start (1.76 after the period-4 change) -> 1.43. Phrase MIDI 24 corner, FOCUS 0, GROWL 1: A 1 1.911 -> 1.448, A 0 1.525 -> 1.426. Model: the knee touches 0.03 % of samples in 45 of the 189 cases. In a model grid of 216 moderate settings, peaks were above 1.35 in 67 cases before any change and 103 after the period-4 change, all with growl and mostly low FOCUS or chaos. The trim pulls those down by at most 2.6 dB (block-size test case 0.5/0.5/0.5: rms 0.2263 -> 0.2121, -0.56 dB). The defaults and the clean voice are untouched: tour raw peak is 1.374 and the default sygyt hold is 1.04.)
- Defect 4 (polish): static whistle: Three new integer LFOs (waver_lfo_[3], started out of step), evaluated per block. The formant centre moves fw *= 1 + 0.0015*sin(0.23 Hz). I used a separate LFO rather than 1.7*side-LFO phase, because sin(1.7*phase) jumps when the uint32 phase wraps. The whistle level moves gw_end *= 1 + 0.058*(0.6*sin(0.31 Hz) + 0.4*sin(0.47 Hz)), which is ±0.5 dB and never repeats like a tremolo. No per-sample cost. (12 s hold at the defaults (MIDI 57, h 8 = 1760 Hz), Goertzel in 0.1 s windows. Whistle level SD 0.04 -> 0.28 dB, peak-to-peak 0.22 -> 1.02 dB. The fundamental is unchanged: SD 0.01 dB, p-p 0.03 -> 0.05 dB. Default hold rms -12.5 dB before and after.)
- Not applied: Defect 1 as suggested (a3 = a*a*a with k18 retuned to 1.5*depth): In the Python model, which matched the device within about 0.2 dB, the cube only moved f0/4 from -23.6 to -22.5 dB at GROWL 0.55 and to -20.7 dB at 0.65 with k = 1.5. The best case, k = 1.8, gave -20.6 / -18.6 dB, against the reviewer's target of -12 dB. With k = 1.5 both quiet cycles (0.08 and 0.19 after the cube) clamp to 0.05, which erases their period-4 difference. The downward-only emphasis reaches -12.4 / -10.1 dB on the device, keeps f0/2 at GROWL 0.45 within 1.2 dB and leaves the period-2 and fixed-point regions exactly as they were. So I used it instead.
- Not applied: Defect 3 option A (pitch-dependent p2_floor below MIDI 40): The peak sweep showed the worst corners at MIDI 50-69 with FOCUS 0-0.5 (model 1.79 at MIDI 69 FOCUS 0.5 GROWL 1; hold renders at MIDI 24 and 36 gave the same 1.52-1.64), so a floor that only acts below MIDI 40 would leave most of them. The trim plus knee covers every corner (worst 1.43) without lowering the steady makeup anywhere it is not needed.

### Known issues

1) Integrator commit: while I was working, someone else committed most of these changes in 56ee5e9 ("Strange module: five engines, two effects, and the second review's fixes"), including my header. I did not commit anything. The only change of mine still uncommitted is a 3-line comment edit at the top of src/audio/eng_throat.cpp (the comment describing the trim). Whoever commits next should make sure HEAD plus the working tree is the version that was tested; it is, apart from that comment.
2) Spec out of date: docs/module/throat.md (not mine to edit) still describes the old amp rule, the halves-only picture and no trim. It should get the period-4 emphasis (k4 = 5*depth, downward only), the peak trim and knee (1.35 / 1.5), the whistle waver and the quarter dots.
3) The trim engages at many strong-growl settings, not only extreme corners. In the model, about half of growl settings at FOCUS 0.3-0.5 peak above 1.35. It is slow and gentle (0.3 s release, at most about -2.6 dB, typically -0.3 to -0.9 dB), but it does make those settings slightly quieter than before. If the integrator wants them louder, raise kTrimAt to 1.4; the knee then has a narrower 0.1 range below 1.5.
4) CPU: median 3.00-3.05 % against 2.85 % for the original in a back-to-back bench (+0.15 points, from the per-sample peak track). 95th percentile 3.55-5.20 % (original 3.78-5.66 %, measured in a more contended run). Worst block was 91-178 % in both final runs. That looks like device contention: the original code measured 177-439 % in the same session, and an earlier quiet run of the new code measured 6.5-8.3 % worst, with one 36 % outlier.
5) The scope's quarter dots, and the halves and thirds, now take their level from the 256-column tract curve, so they can be off by about a third of a column in frequency and by the interpolation in level. That is fine for a picture.
Files: src/audio/eng_throat.cpp, src/audio/eng_throat.h. Final outputs in lab-out/throat/: final-tour.wav, final-scope.txt, final-scope-p4.txt, fin-*.wav, p4-*.wav, base-*.wav, prewaver.wav, waver.wav. Analysis scripts in scratchpad/throat/: gz.py, model.py, grid.py, grid2.py, wav_track.py.

### Addendum (2026-11-26): notes after a pause that did not reach sleep

Audited because the reviews of the module's second batch found this kind of defect in five of its seven engines. The synth snaps pitch and macros to their targets while its envelope is below 1e-4, but resets the engine only on a wake from sleep, which with the effects on comes 1.6 s after the sound died (8 s after a page-2 or page-3 effect ran). Measured on the device with a harness that runs the real `Synth` around the engine: note A (MIDI 50, 3 s), a pause of 0.5-10 s, note B (MIDI 57); release 0.62 (and 0.40 / 0.75 in a first pass); effects off, on, on with SWARM, on with RUIN. The reference is the same timeline with the engine reset at B, as after a sleep.

- Defect: a note B that the synth re-aimed without a reset (26 of 64 cases at the default release) started from the old note. With OVERTON moved, as a touch at another height does in SYGYT (its Y axis is OVERTON), the whistle slid in from the old harmonic: 8.6 to 12 over 151 ms, the new harmonic 13.5-14.9 dB under the reference in B's first 50 ms (both passes). With the same macros the whistle's resonators started at the old pitch: 1.9-4.5 dB under.
- Fix (`render()`): a block whose start values differ from the last block's end values (NaN never counts) resets the engine, exactly as a sleep would; the LFOs keep running. A note struck while the last one is still audible keeps its slide, as before.
- After: in all 26 re-aimed cases B starts on its own harmonic (12 from the first block, 0 ms to settle) and its whistle matches the reference over the first 50 ms (+0.0 dB). The 14 cases that slept and the 24 struck in an audible release are unchanged.
- Notes struck in an audible release were already clean and are unchanged: over 149 onsets in sequencer phrases with rests (12 phrases at 90-167 bpm, blocks split as `Sequencer::render()` splits them) the third difference in the onset piece is 0.29-0.45x the note's own on average (worst 1.10x).
- Lab: CHECK PASSED, 0 failed, 0 warnings (defaults 0.40 / 0.80 / 0.00).
