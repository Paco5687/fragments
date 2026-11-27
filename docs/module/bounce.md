# BOUNCE (engine)

Design proposal (lens: physics), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. Where these notes speak of the device's speaker, read a single speaker or earbuds on that jack: what they say about a mono sum still applies to one.

**A ball bouncing on a table that vibrates at your note: as you shake harder, the tone grows exact undertones (an octave down, then an octave and a fifth down), breaks into chaotic growl, and at the wild end turns into a bouncing rhythm. It runs on the textbook period-doubling route to chaos.**

## Why it is unusual

The oscillator is a real nonlinear dynamical system: the bouncing-ball map, the classic laboratory example of period doubling (Tufillaro, Holmes). It is run at audio rate, with the table moving sinusoidally at the played pitch. Impacts lock to the table's phase, so periodic orbits produce exactly f0/n undertones and chaotic orbits produce a rough growl, all from two physical parameters (shaking strength and bounciness). The ball's flight is itself the waveform, so the physics is the sound. Every note starts by dropping a new ball, giving a physically real 'tok-tok-tktk' settling attack.

Closest relatives: Moog Subharmonicon and the Mixtur-Trautonium (undertones, but from frequency dividers); chaos oscillators (Chua-circuit modules, Nonlinear Circuits); feedback FM. Bouncing-ball sequencers and envelope modules use it only at control rate. None uses an audio-rate vibrating table with gravity and restitution as the oscillator.

Chip heritage: the bouncing ball is the canonical PICO-8 and Pong demo. Here it is the voice.

## Algorithm

Validated in a pure-Python model (files: scratchpad/phys/bounce.py for the ball physics and regime map, bounce6.py for the voices plus the 189-case check).

DIMENSIONLESS PHYSICS (pitch-independent, so behaviour is identical at every note): table s(tau) = sin(tau), where tau is the table phase taken from the same uint32 phase accumulator as the other engines (s = sine_lookup(phase); cos = sine_lookup(phase + 2^30)). Ball height y is measured in table amplitudes and v = dy/dtau. Gravity: y'' = -gamma with gamma = 1/Gamma, where Gamma = A*w^2/g is the shaking strength. Restitution is e.

STATE: phase, y, v, stuck flag, h_prev; impact bookkeeping (pending impulse, mean impact strength Ibar, phase of the last impact); voices (hp, pk, lp, dcb, three resonators y1/y2); scope history ring (1024 samples of y and s); impact ring (last 256 (phase, strength) pairs).

PER BLOCK: Gamma = 0.7*14.3^a; gamma = 1/Gamma; e = 0.2 + 0.72*b; dtau = 2*pi*mean(inc0, inc1)/2^32 (radians per sample); g1 = -0.5*gamma*dtau^2; g2 = -gamma*dtau. Voice coefficients: one-pole low-pass at min(3*f0, 0.4*fs); high-pass at max(f0/10, 30 Hz); three two-pole resonators at f0*{1, 2.76, 5.40} (only those below 0.45*fs) with T60 = 0.6/(1+j) s and input gain (1 - r^2)/2. Voice weights wg = max(0, 1-2c), wb = 1 - |2c-1|, wr = max(0, 2c-1), ramped per sample. Hum = 0.4*(1 - 0.6a).

TRIGGER: drop the ball: y = s + 3, v = 0, stuck = false.

PER SAMPLE:
- Advance the table: phase += inc (ramped); s = sine_lookup(phase).
- If stuck: y = s; v = cos; detach when s > gamma (the table accelerates down faster than gravity; if Gamma < 1 it never does).
- Else free flight: y += v*dtau + g1; v += g2; h = y - s.
- If h < 0 (impact inside this sample):
  - alpha = h_prev/(h_prev - h);
  - rewind to the impact: yc = y_prev + v_prev*alpha*dtau - 0.5*gamma*(alpha*dtau)^2; vc = v_prev - gamma*alpha*dtau;
  - table velocity ut = cos at phase_prev + alpha*inc;
  - relative velocity wrel = vc - ut; if wrel < 0: impact strength I = -wrel; vc' = ut - e*wrel; push (phase, I) to the impact ring;
  - stick if e*I < 1e-3 and s <= gamma;
  - re-advance the remaining (1-alpha)*dtau; if the ball is still under the table, stick (this cuts off chattering).
- Felt voice (the ball's flight): hp += (h - hp)*k_hp; gv = h - hp; pk = max(|gv|, pk*exp(-1/(0.3 fs))); gv *= 0.7/(pk + 0.02). Bounded by construction. Add a 2-sample polyBLAMP correction at each impact using the exact alpha and the slope jump (vc' - vc).
- Impulses: amp = min(1.5, 0.5*(I/Ibar)*sqrt(clamp(cycles since last impact, 0.25, 9))); place (1-alpha)*amp in this sample and alpha*amp in the next; Ibar += (I - Ibar)*0.01 per impact.
- Wood voice: lp += (x - lp)*k_lp; dcb += (lp - dcb)*0.002; buzz = (lp - dcb)*1.2/(1 + 6*k_lp).
- Steel voice: ring = 0.8 * sum of the three resonators driven by x.
- out = hum*s + wg*gv + wb*buzz + wr*ring. Mono; has_side() = false.

reset(): ball resting on the table; clear the filters.

MEASURED IN THE MODEL:
- 189 extreme cases (macros 0/0.5/1, MIDI 24-108): no non-finite samples, raw peak 0.83. An earlier RMS-based AGC peaked at 70; don't use one.
- Lab-style tour: every segment between -13.3 and -14.0 dB RMS.
- Undertones in the felt voice: f0/2 up to +19 dB and f0/3 up to +8 dB relative to f0 in the periodic windows. Regime map at e = 0.3 for SHAKE: Gamma 1.2 is period-1 chatter; 3.5 is period 6 (strong f0/3); 5.0 is period 2 (clean octave down); 8.0 is period 3.
- Rhythm regime (D2, all macros at 1): impacts every 160-380 ms.

## Controls

A SHAKE (0..1). Exponential: Gamma = 0.7*14.3^a, from 0.7 to 10. What the finger hears: at the bottom the ball rests on the table and you hear the table's pure hum (each new note's dropped ball clatters, then settles). Then it starts to buzz and chatter. Then undertones appear in windows: an octave down, an octave and a fifth down, two octaves down. Between the windows is a chaotic growl. At the top, it is wild.

B ELASTIC (0..1). Linear: restitution e = 0.2 to 0.92, from a clay ball to a superball. What the finger hears: tame, quickly settling patterns and short buzzes, up to long flights, deeper undertones, more chaos, and finally (on low notes) a free, irregular bouncing rhythm of 3-6 bounces per second.

C SKIN (0..1). Triangular crossfade of what you hear. 0 = felt: the ball's flight itself as the voice, a smooth, hollow, flute-like undertone voice. 0.5 = wood: the impacts as a low-passed click train, rattle and growl. 1 = steel: the impacts ringing three tuned modes of a metal table at f0 x {1, 2.76, 5.40}, metallic percussion patterns that come straight from the physics.

## Picture

wave[256]: the table surface. A stroboscopic window of P table cycles (P = 8, or the detected impact-pattern period up to 16) that always starts at a table zero crossing, so the vibrating floor stands still in the lower part of the pad (wave value = -0.6 + 0.25*sin).

pts (joined path, 256 points): the ball's trajectory over the same window, resampled from the 1024-sample history ring. Height is log-compressed (y_disp = y for |y| <= 1, else 1 + 0.6*ln y) so 100x flights still fit. You see parabolic arcs bouncing off the moving sine floor: one repeating arc in period-1, alternating tall and short arcs in period-2, arcs that never repeat in chaos.

grid 32x16: the Poincaré section of the impacts. Columns = impact phase within the table cycle (32 bins); rows = log impact strength (16 bins). It accumulates with x0.92 decay per frame. A period-n orbit shows n bright cells; chaos shows the folded strange-attractor sheet; a resting ball shows nothing.

Why it's compelling: it is the textbook chaos picture, live under your finger. It also tells you when to hold still, because the cloud collapses to a few bright cells exactly when the growl snaps into a clean undertone.

## CPU budget

Calibration: 22,676 cycles per sample; about 13 cycles per scalar VFP op; about 17 per compare-and-branch; about 28 per divide (from the existing engines' 3.1-3.8% for 20-32 ops, docs/BENCHMARKS.md).

Per sample: table sine lookup ~5; ball update 4; gap and impact test 2 + 1 compare; felt voice (high-pass 3, peak follower 3 + 1 compare, normaliser 2 + 1 divide); wood voice 6; three resonators 12 (the input term is zero except at impacts); mix 7. That is about 44 float ops + 1 divide + 2 compares, about 44*13 + 28 + 34 = 630 cycles = 2.8%.

Impacts cost about 45 ops each, at most about 4 per table cycle (chatter). At f0 = 1 kHz that adds about 4,000*45*13/44,100 = 53 cycles per sample (+0.2%). Worst case is about 3.1%. Removing the output soft-clip is fine because every voice is bounded by construction.

Memory: about 8 KB of scope history.

## Discovery

SHAKE is a live bifurcation diagram. Between stretches of chaos there are windows where the growl suddenly snaps into a clean octave-down or octave-and-a-fifth-down, and the Poincaré picture shows the moment it happens.

The system is multistable (several attractors coexist at the same settings), and every note drops a fresh ball. So replaying the same note can land on a different undertone or pattern each time: re-strike until it lands on the one you want, and CAPTURE has already kept it.

At high ELASTIC, low notes turn into an irregular bouncing rhythm, a rhythm generator hiding inside an oscillator. In GENERATE mode every step drops a ball, giving physically real 'tok-tok-tktk' grace-note attacks.

Undertones are unusually musical. f0/2, f0/3, f0/4 and f0/6 sit an octave, an octave plus a fifth, two octaves, and two octaves plus a fifth below the scale-locked note, so the growls stay in key. That suits a rock opera's monster riffs and 'I AM' declarations: kargyraa-style throat-singing subharmonics from one finger.

## Risks and acceptance

Chattering (Zeno: infinitely many ever-smaller bounces). Stick when e*|w| < 1e-3, or when the re-advanced ball is still under the table (verified).

Unbounded flights. At high e*Gamma the ball reaches heights over 100 table amplitudes, with gaps over 1 s at low notes. Cap e at 0.92 and Gamma at 10. Normalise the felt voice with the instant-attack peak follower; never with an RMS AGC, which hit a raw peak of 70 in the model. With the fix, the worst raw peak over 189 extremes was 0.83.

Sub-audio rumble from slow flights on a tiny speaker. High-pass the felt voice at max(f0/10, 30 Hz) and scale it down when impacts are sparser than f0/12 per second; the wood and steel voices carry the rhythm regime.

Aliasing. The felt voice has slope kinks at impacts (a -12 dB/octave spectrum, like a triangle wave). Mitigation: polyBLAMP at each impact (exact alpha and slope jump are known). Impulses are placed fractionally across two samples and low-passed.

Impact timing at high notes (about 10 samples per cycle at MIDI 108). Linearly interpolate the gap crossing; optionally add one Newton step on the parabola-sine intersection.

Pitch. The table, hum and resonators sit exactly at the note; undertones are exact f0/n in periodic regimes; in chaos the f0 hum and ring keep the pitch anchored.

Undertones only appear inside windows, because it is chaos. The Poincaré grid helps you find them, and multistability is part of the instrument.

Level was flat across the whole tour (-13.3 to -14.0 dB RMS).

Block-size independence: all state is per sample, with per-block constants only.


## As built (2026-11-26)

Implemented in `src/audio/eng_bounce.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently. Not heard yet: everything below was judged from spectrograms, line levels, onset counts and scope pictures.

- Controls: SHAKE, ELASTIC, SKIN; defaults 0.72, 0.14, 0.20 (lab: `-DLAB_DEF_A=0.72 -DLAB_DEF_B=0.14 -DLAB_DEF_C=0.2`).
- Lab: CHECK PASSED: 0 failed, 0 warnings, no compiler warnings (GCC 4.9.2, -Wall -Wextra). The worst raw peak over the 189 extreme cases is 1.77. Block-size independence: rms 0.1656 with 256-sample blocks, 0.1633 with 16..215-sample blocks. The 60 s wander measured 0.1663 RMS in the first 5 s and 0.2332 in the last 5 s, dc -0.00000, no runaway. Reset in the middle of a note is safe; the memory ring is not used. Scope valid: wave 256, points 256 (joined), grid 32x16. Final tour: D3 defaults -14.1 dB, A4 -14.1, sweep A -13.2, sweep B -13.9, sweep C -14.4, phrase -14.3, whole render -14.3 dB; raw engine peak 1.49, dc <= 0.0003.
- Regime map, held renders on the device (D3, ELASTIC 0.14 = e 0.30, SKIN 0 = felt; lines relative to f0 over 0.5-2 s): SHAKE 0.20 (Gamma 1.2) period-1 chatter, f0/2 -72 dB; 0.547 (Gamma 3.0) period 3, f0/3 +7.7 dB; 0.605 (Gamma 3.5) period 6, f0/3 +7.7 dB and f0/6 -7.8 dB; 0.72 (Gamma 4.75) period 2, f0/2 +18.2 dB; 0.808 and 0.866 (Gamma 6 and 7) chaotic growl, no stable line, broadband in the spectrogram and a cloud in the Poincare grid; 0.916 (Gamma 8) period 3, f0/3 +18.4 dB. The period-2 window holds across the keyboard: C7 f0/2 +21.4 dB (felt), C8 +6.4 dB at the default SKIN. At the defaults (SKIN 0.2) D3 has f0/2 +6.7 dB over the fundamental.
- Rhythm regime (D2, SHAKE 1, ELASTIC 1): 25 impacts in 4.5 s, 5.6 per second, intervals 74-296 ms (median 172 ms; the design's model: 160-380 ms). Levels -17.8 dB (steel), -20.6 dB (wood), -20.6 dB (felt, scaled down: what is left is mostly the hum).
- Aliasing (polyBLAMP plus fractional impulses): at C7 (period 2) the felt voice has a non-harmonic share of -43 dB (the strongest stray component -60 dB under the strongest line); the wood voice -26 dB (folded click harmonics at 15-21 kHz, -34 dB under the strongest line). At C8 with the default SKIN: -29 dB. In the Python model of this code the polyBLAMP cuts the felt voice's non-harmonic energy above 4 kHz about five-fold (C6 0.009 -> 0.002, C7 0.005 -> 0.001).
- Sub-audio: the tour's D3 segment and phrase have 0.0-0.4 % of their energy below 25 Hz.
- Scope: the table stands still in the lower part of the pad. At the defaults the window is 8 cycles (period 2, the picture stands still), at SHAKE 0.916 it is 9 cycles (period 3); chaos shows arcs that never repeat and a scattered, banded Poincare cloud; a resting ball lies on the table with an empty grid; in the rhythm regime the log-compressed flights fill the upper half and a few dots fade in the grid.
- CPU (lab bench, median): 2.64 % (defaults, D3), 2.79 % (defaults, A5), 3.27 % (all macros at 1, D3), 2.16 % (all at 0, C2). 95th percentile 4.7-6.3 % and worst block 14-93 % in a bench that shared the core with other builders' renders.

- **SHAKE**: shaking strength Gamma = 0.7*14.3^SHAKE (0.7..10), set per block. Below about 0.135 the ball cannot leave the table: each new ball clatters (tok-tok-tktk), settles, and the table's pure hum remains. Then chatter (a buzzy tone at the note, period 1 at 0.2), then the undertone windows with chaotic growl between them: period 3 at 0.55, period 6 at 0.6, the clean octave down at about 0.70-0.77 (the default 0.72 sits in its middle), chaotic growl at about 0.78-0.88 (with long periodic orbits inside it, such as period 15 at 0.82), period 3 again at 0.92 (an octave and a fifth down), and chaos rich in f0/4 at the top. The hum fades from 0.4 to 0.16 (times the output gain) as SHAKE rises.
- **ELASTIC**: restitution e = 0.2 + 0.72*ELASTIC. Low values keep the windows wide and the patterns quick to settle (at 0.14 the octave-down window covers SHAKE 0.70-0.77 from D2 to A5 in the model); higher values bring longer flights, other attractors and more chaos; at the top, on low notes, the ball flies for 5-22 table cycles (D2) and the impacts become a free, irregular rhythm of about 5-6 strikes per second.
- **SKIN**: a triangular crossfade, felt -> wood -> steel. Felt (0): the gap between ball and table itself, one sample late so a polyBLAMP can round each impact corner, high-passed at max(f0/10, 30 Hz) and peak-normalised to 0.7; a hollow undertone voice. Wood (0.5): the impacts as a low-passed click train (two one-poles at min(3 f0, 0.4 fs)), rattle and growl. Steel (1): the impacts ringing three modes at f0 x {1, 2.76, 5.40} (T60 0.6, 0.3, 0.2 s); the rhythm regime becomes metallic percussion.

### Differences from the design above

1. Output gain 1.6. The design's -13.3 to -14.0 dB was measured without the lab's envelope and volume gain (0.49); in the lab its levels would sit at about -20.8 dB, which is the hum alone (-20.3 dB). (A Python model of this code reproduces the lab's tour levels within 0.1 dB and its raw peak exactly; it was used for the comparisons marked "model".) With the gain the tour sits at -13.2 to -14.4 dB.
2. Wood voice. With the design's buzz = (lp - dcb)*1.2/(1 + 6 k_lp) a lone impulse peaks at about amp*k_lp, so the wood voice sat 20-45 dB under the hum (model: -53 dB at C1, -36 dB at A4, -29 dB at C8, raw). Now the impulses go through two equal one-poles at the design's cutoff, scaled by 1/(k*max(k, 1/e)) so that a lone impulse peaks at its own size at every pitch, then the design's 14 Hz DC blocker, then a peak limiter x*0.75/(pk + 0.1) (instant attack, 0.3 s release, the felt voice's rule). The second pole gives about +5.5 dB of RMS for the same peak (model: the one-pole click train's RMS sat 16-22 dB under its peak, the two-pole's 10-16 dB). The wood voice now measures -13 to -19 dB raw before the output gain in periodic and chaotic regimes, -23 to -26 dB in the sparse rhythm regime (model).
3. Steel voice. With the design's input gain (1 - r^2)/2 a lone impulse rings mode 1 at g/sin(w), which falls with pitch: -19 to -55 dB raw, and -34 to -55 dB in the rhythm regime that the steel is meant to carry (model). Now all three input gains are multiplied by sin(w1)/g1, so mode 1 rings at the impulse size at every pitch while the design's mode balance (g_j/sin w_j) is kept, and the ring is limited by x*0.5/(pk + 0.5): coherent build-up in periodic orbits otherwise reaches +44 dB over a lone impulse at C8. The steel voice now measures -9 to -15 dB raw before the output gain, -13 to -20 dB in the rhythm regime (model).
4. The wood clicks are mixed inverted. The felt voice dips at every impact while a click is positive, so with the same sign they cancelled in the crossfade: at SKIN 0.25 in the default window, -18.6 dB with the same sign and -13.8 dB inverted. Over 21 (SHAKE, ELASTIC) settings x 5 SKIN values at D3 (model, final gains): worst crossfade dip 4.0 -> 2.9 dB, level range -22.8..-8.3 -> -21.0..-7.9 dB (the quietest cells are the sparse rhythm regime). Inverting the steel as well was worse with the design's all-pole modes (down to -22 dB at SKIN 1 in chaos, where the ring's fundamental opposes the hum).
5. The new ball is released when the table passes a fixed phase: phase 0 for the first strike of a note, then the golden-ratio sequence (k*0.618 cycles) for the k-th re-strike of the same note (no glide under way); the counter survives reset(), because the synth resets between staccato notes. The design drops at the trigger, at whatever phase the table has, so the same note could land differently with the finger's timing. The wait is at most one table cycle (6.8 ms at D3, 31 ms at C1; after the review the ball usually joins the flight at once instead, see Polish 5). Harness (temporary, outside the repository): at the default every one of six strikes lands on period 2 (f0/2 +17.5 to +18.3 dB); at SHAKE 0.74 / ELASTIC 0.21 six strikes land on four different patterns (twice period 3 with f0/3 +3.8 and +4.1 dB); D3 struck after other notes lands on the same attractor as from a fresh engine (f0/2 +6.5 vs +6.4 dB). The samples are not identical, because the sample grid falls differently on the table; a legato note gliding in counts as a new note (f0/2 +18.8 dB).
6. The drop does not click: the felt voice's high-pass absorbs the jump of the gap (hp += h_new - h_old), so only the new ball's slope change remains, like an impact. Harness, re-strike while sounding (largest second difference in the 20 ms after the trigger vs. the 0.5 s before): felt 0.0120 vs 0.0068 (1.45 without the absorption: a step of about 1.1); wood 0.176 vs 0.204; steel 0.0118 vs 0.0145; rhythm regime 0.0018 vs 0.0011.
7. Exact detach and a Newton step. A resting ball leaves the table at the exact phase asin(gamma), found on the integer phase, and flies the rest of that sample analytically; each impact time gets one Newton step on the parabola-sine intersection (optional in the design). With the prototype's sample-quantised detach the launch jitters with the sample grid: model at e 0.3, Gamma 5 (period 2 at 147 Hz), the main impact wandered (1.265..1.294 at 4.2 kHz) and no period was found at 1.76 and 4.19 kHz. With both changes the main impacts match an 8x-oversampled reference (4.81 rad, 1.300) and the device holds period 2 up to C8 (see Lab).
8. Sparse impacts: the felt voice is scaled by (thr/x)^2 with x = max(smoothed interval, time since the last impact) and thr = min(12 cycles, 50 ms), smoothed over 20 ms. The design gives the 12-cycle criterion only. Rhythm regime, felt (model): D2 -11.9 dB with 88-90 % of the energy below 25 Hz without the rule, -16.0 dB and 69-80 % with 12 cycles only, -21.0 dB and 1.6-7.7 % with the rule as built (C1: -14.2, -16.5, -21.2 dB).
9. A 5 Hz DC blocker on the output (replaced after the review by a 25 Hz high-pass, see Defect 1). The impulses are all positive, so the design's all-pole modes pass a little of their mean (up to 0.017 after the normaliser at low notes), and the instant-attack normalisers turn asymmetric peaks into DC (felt up to 0.005): the 60 s wander measured dc +0.00168 without it, -0.00000 with it.
10. Picture details. The history is phase-locked (the ball's height at every 1/32 table cycle, 32 cycles in 4 KB) rather than 1024 samples, so the window starts on a zero crossing at every pitch. The window holds whole periods (P = p*ceil(8/p): 8 for periods 1, 2, 4 and 8, 9 for period 3, 10, 12, 14, then p) and ends on a fixed phase of the orbit, so a periodic pattern stands still. The period is found on the impacts stronger than 0.3*Ibar (six in a row must repeat a whole number of cycles earlier within 0.02 cycles and 5 % in strength; 15 % and a 0.5 s hold after the review, see Polish 4): the chatter tail is left out because at high notes the sample grid resolves its last tiny bounces differently from cycle to cycle. Poincare rows are log2(I) from -7 to +5; each picture adds 0.35 x (hits / busiest cell) and the grid decays x0.92 per picture.
11. The drop also restarts the "time since the last impact", so the first tok's sqrt(cycles) term counts from the release, not from the previous note's last impact.

Tried and not kept: a slack of 1e-6 in the impact test (against spurious micro-impacts right after the ball leaves the table, where the true gap grows only as t^3) changed nothing: identical impact counts with and without it in 12 cases (SHAKE 0.3/0.55/0.72 x MIDI 24/36/50/69, 3 s each). The sine table's chords lie under the arc where the ball leaves, so the gap cannot round negative there. The impact test is h < 0, as designed.

### Review

Approved with defects, none critical or major. The reviewer re-ran the lab on the device and drove the engine through a harness of their own: block-size identity over 96 settings (SKIN 1 bit-identical in all of them, SKIN 0.2 in 86; the other 10 are sparse-impact settings that differ by -30 to -51 dB through the per-block felt gain), the latency of drops and first impacts, clicks at re-strikes and octave legato, the stability of the picture's window, sub-audio shares at low notes with several output filters, top-octave aliasing (including a cubic B-spline impulse, not adopted), and the lab's own block-size check, which turned out to compare a first strike with a re-strike. They found six minor defects and polish items, listed below with what was done.

### Polish after review

- Defect 1 (minor): sub-audio at low notes. The 5 Hz DC blocker on the output is replaced by a 2nd-order Butterworth high-pass at 25 Hz (direct form I, coefficients set in reset(), the reviewer's tested fix); it also removes the DC. (Energy below 25 Hz, held notes at the defaults unless stated, 1.5 s FFT: C1 66 -> 29 %, G1 68 -> 54 %, C2 period 3 (SHAKE 0.916) 71 -> 50 %, C2 chaos (0.85) 51 -> 28 %, C1 period 3 61 -> 18 %, D2 rhythm regime 3.7 -> 0.2 %; D3 0 % before and after, its level -7.2 -> -7.3 dB raw. C1's raw peak 0.87 -> 0.54. The cost: C2's audible octave-down line (32.7 Hz) loses about 1.1 dB, and the worst raw peak over the lab's 189 cases rises from 1.77 to 1.92 (SHAKE 0 / ELASTIC 1 / felt at D3, the drop's settling bounces: the filter's phase shift at the undertones reshapes the waveform). With the filter the tour's raw peak rose from 1.490 to 1.516 (the wood voice at SKIN 0.5), so the wood target was trimmed from 0.75 to 0.72 (-0.35 dB on that voice only). Final tour: D3 -14.3 dB, A4 -14.2, sweep A -13.3, sweep B -14.1, sweep C -14.5, phrase -14.5, whole render -14.4 dB (before the review -14.1 to -14.4 dB); raw peak 1.493; dc <= 0.0001. Final check: CHECK PASSED, 0 failed, 0 warnings; worst raw peak 1.92; 60 s wander 0.1662 -> 0.2312 RMS, dc +0.00000.)
- Defect 2 (minor): a ball could come to rest past the detach point. The rest test used the table at the impact (st <= gamma) while the resting branch only detaches in the sample that contains the detach phase, so a ball that came to rest in a sample ending past it waited a whole cycle, or was let go by the block-start release, which made the result depend on the block size. The test now uses the table at the end of the sample (s <= gamma), like the "still under the table" test beside it. (C6, SHAKE 1 / ELASTIC 0, 4 s: the reviewer counted 6 such rests and 113 samples resting past the detach point; now 0 samples and 0 block-start releases, at C6 and at C8. Block-size identity, reviewer's harness: SKIN 1 still bit-identical in 96 of 96 settings, SKIN 0.2 in 86 of 96, the same ten sparse-impact settings as before differing by -30 to -51 dB through the per-block felt gain; no resting past the detach point in any of the 192 runs.)
- Defect 3 (minor, test validity): the lab's block-size check reused one engine, so with the strike counter surviving reset() its second pass was a re-strike (a different drop phase). With the reviewer's fixed tests/lab/lab.cpp (a fresh engine per pass) it reads rms 0.1637 with 256-sample blocks and 0.1638 with 16..215-sample blocks in the final build (0.1655 vs 0.1657 before the wood trim; before the fix 0.1656 vs 0.1633, first strike vs re-strike).
- Polish 4: the picture's window jumped at high notes. The period detector's strength tolerance goes from 5 % to 15 % (at C7 the rebound after the main impact wanders by about 6 % from period to period), and a new verdict (another period or none) replaces the one shown only after it has held for 15 pictures in a row (0.5 s). (Window changes in 284 pictures after the attack, reviewer's harness: C7 period 2 123 -> 0, C6 period 2 34 -> 0, C7 period 3 66 -> 1 (the single switch to the 9-cycle window, which now takes up to about 4 s to settle there); D3 and C8 0 before and after; the windows at D3 for period 3, 6 and 15 switch once, from 8 cycles to 9, 12 and 15, and then stand still. With the tolerance alone C7 period 2 fell to 26 changes but C6 and C7 period 3 stayed at 34 and 66, hence the hold. Chaos at D3 (SHAKE 0.808 and 0.866) and C6 (0.866) stays at an 8-cycle window: the wider tolerance finds no false periods there.)
- Polish 5: the wait for the drop phase delayed re-strikes and legato notes. Applied the reviewer's optional fix: if a ball released at the last passage of the drop phase would still be in the air (checked at most 0.1 rad apart with a 0.05 margin, so a grazing first contact cannot slip between checks), the new ball joins its flight at once; otherwise it waits for the next passage, as before. Both are the same flight relative to the table, so a note still lands the same way. (Reviewer's harness, 40 strikes per setting, half of them re-strikes: first impact after the trigger at C1, SHAKE 0.72: mean 42.8 -> 16.1 ms, max 58.6 -> 30.5 ms (the design's drop at the trigger: about 24 ms); SHAKE 0: 26.2 -> 16.3 ms; SHAKE 1: 53.9 -> 23.3 ms (max 76.2 -> 45.6); C2 SHAKE 0.72: 20.5 -> 7.6 ms; D3 SHAKE 0.72: 9.2 -> 3.4 ms. The wait itself at C1, SHAKE 0.72: mean 17.1 -> 0.7 ms, max 30.6 -> 10.5 ms; at SHAKE 1 the ball always joins at once. Notes after a sleep never waited, and neither do new notes after an awake pause now (see the awake snap below): reset() puts the table at phase 0.)
- Polish 6: the pitch stopped tracking above about F#8 (MIDI 114.7). The phase-increment clamp goes from 6.2 kHz to 13.3 kHz, so every note up to MIDI 127 (12.5 kHz) plays its own pitch. The physics holds to about F8 and then coarsens, with 3.5 to 5 samples per table cycle: at the defaults the share of non-harmonic energy is -28 dB at C8, -27 dB at MIDI 112 and -17 dB at MIDI 115 (period 2 still found in all three); at C9 (MIDI 120) it is -7 dB (period 2 still found, f0/2 -2 dB); at G9 (MIDI 127) the ball's voices lose their pattern (-3 dB, only period 1 found), while the hum and the steel ring stay clean there (steel at G9: -34 dB). The 27 macro corners at MIDI 112, 118, 124 and 127 (1 s each) are all finite, worst raw peak 1.72.
- Coordinator's check, a new note after a pause too short for the synth to sleep ("awake snap"): the synth keeps rendering the old note with the gate off, then snaps pitch and macros (inc0 = inc1 = the new pitch) and sets the trigger without calling reset(). BOUNCE did not handle it: the new note started from the old note's state (the table phase, the old ball, the steel ring re-tuned to the new pitch, the filters, the peak limiters, Ibar, the picture). Now render() detects the jump (inc0 differs from the last block's inc1; the synth does this only while its envelope is below 1e-4, so it is inaudible) and calls reset() first, which keeps the strike counter, like a wake from sleep. (Temporary harness, 36 cases: 4 settings (defaults, steel, rhythm regime, felt chatter) x 3 note changes (D3 -> A4, A4 -> D3, C2 -> C3) x pauses of 0.1, 0.5 and 1.5 s, compared with the reset path over the new note's first 250 ms. Before: 0 of 36 identical, the difference -7.2 to +5.6 dB re the signal, first-20 ms peaks off by up to 0.5 (steel D3 -> A4: 1.09 after a reset, 0.59 awake). After: 36 of 36 bit-identical, output and picture.)
- Reviewer's note: the strike counter survives reset(), so the same note after any silence is a re-strike; only a note that follows a different note (or the engine's very first note) gets the first ball. The header comment and the code comment now say exactly this.
- Reviewer's note: the ball's time step is fixed per block while the table's increment ramps per sample: see Known issues.
- CPU after the polish (lab bench, median): 2.85 % (defaults, D3), 3.00 % (defaults, A5), 3.47 % (all macros at 1, D3), 2.40 % (all at 0, C2); before the review 2.64, 2.79, 3.27 and 2.16 %, so the 25 Hz biquad costs about 0.2 points. The 95th percentile was 5.0-6.5 % and the worst blocks 92-355 %, on a device shared with other builders' benches and builds.

### Known issues

1. Not heard yet.
2. Infrasound at the bottom of the keyboard: the undertones of C1 are below hearing (f0/2 = 16 Hz). The 25 Hz high-pass halves it, but at the defaults C1 still has 29 % of its energy below 25 Hz and G1 54 %; a higher or steeper filter would cost the audible octave-down of C2 (32.7 Hz).
3. The rhythm regime is quiet as RMS (-17.8 dB steel, -20.6 dB wood at D2) because it is sparse: the strikes themselves peak at 0.47-0.67 (lab output), about as high as the other regimes.
4. Top-octave aliasing in the wood voice: -26 dB of non-harmonic energy at C7 (15-21 kHz, -34 dB under the strongest line); the fractional two-sample impulse is the only band-limiting of the clicks. Above about C9 the ball's voices lose their pattern altogether (non-harmonic share -7 dB at C9, -3 dB at G9 at the defaults); the hum and the steel ring keep the pitch there.
5. Reproducibility is per attractor, not per sample: a note that follows a different note always lands on the same pattern, but the sample grid falls differently on the table each time. The same note played again, even after a long silence, is a re-strike and gets the next ball of the sequence. In multistable settings a re-strike can land in chaos rather than in a window (that is the design's intent).
6. At high notes the sample grid resolves the end of each chatter sequence differently from cycle to cycle (a period-2 orbit at D3 repeats exactly in its strong impacts but not in its last tiny bounces), which shows as faint sidebands about -60 dB under the main lines.
7. The ball's time step is fixed per block (the mean of inc0 and inc1, as designed) while the table's increment ramps per sample: up to +-12 % in the first block of an octave legato at the minimum glide (reviewer). Probably inaudible, since a legato note drops a new ball anyway.
8. The 25 Hz high-pass reshapes the low undertones' phases: the worst raw peak over the lab's 189 cases rose from 1.77 to 1.92 (SHAKE 0 / ELASTIC 1 / felt at D3, the settling bounces of a new ball).
9. Resolved in integration: BOUNCE is registered in `src/audio/module.h`, `src/core/settings.cpp` and the `Makefile`, and `kEngineDefaults` has the lab-chosen defaults {0.72, 0.14, 0.20} (the earlier placeholder {0.40, 0.40, 0.30} gave Gamma 2.0, e 0.49: a chaotic rattle next to the chatter). The UNDERTONE factory sound uses the same SHAKE and ELASTIC, with SKIN 0.10.
