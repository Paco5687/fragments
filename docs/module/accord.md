# ACCORD (engine)

Design proposal (lens: chaos-math), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. Where these notes speak of the device's speaker, read a single speaker or earbuds on that jack: what they say about a mono sum still applies to one.

**One finger, two voices. A partner voice glides above your note, but the circle map pulls it into just intervals. It snaps onto fifths, fourths, thirds and the harmonic seventh in Farey order, beats between them, and breaks into chaotic slips when pulled too hard. Behind the pad, star polygons lock as the intervals do.**

## Why it is unusual

Consonance here is an emergent basin of attraction, not a lookup table. The partner is coupled to the note by the sine circle map, the textbook model of mode locking (Arnold 1961; Jensen-Bak-Bohr's devil's staircase, 1983). Its ratio therefore locks onto rationals p/q in Arnold tongues. The tongue widths follow the Farey / Stern-Brocot order: the simplest ratios are the widest, which are also the most consonant.

Closest relatives, and why they differ:
- Hard and soft sync (Minimoog/Prophet sync sweeps, Buchla 259 soft sync) force the slave onto the master's period. ACCORD keeps the partner's own pitch and locks it to p/q.
- Kuramoto and coupled-oscillator modules (VCV, Ciat-Lonbarde) lock mostly 1:1.
- Harmonizers snap to a scale table.
None of them has a continuous PULL that runs from free beating, through the complete staircase (K = 1, where ~64 % of the octave is locked), into chaotic slips (K > 1). None draws star polygons.

CHIP-native: phases are uint32, so the circle of the circle map is the integer ring, and mod 1 comes free on the A8's integer pipeline.

## Algorithm

STATE:
- uint32 pa (note phase), pb (partner phase).
- int32 kick: per-sample phase offset during the current A cycle.
- float th[128]: ring of theta_n values (0..1).
- float tongue[512]: built in init.
- float stair[256], stairK; int stairPos.

INIT: build the tongue map, 32 RATIO columns (Omega = 1 + (j+0.5)/32) by 16 PULL rows (K = pull((r+0.5)/16)).
- For each cell, iterate theta <- theta + Omega - (K/2pi)*sin(2pi*theta) from 0.1: 200 transient iterations, then 200 measured.
- Locked with denominator q <= 8 (|theta_n+q - theta_n - p| < 1e-5): value 1.15 - 0.15q.
- Otherwise, if the Lyapunov mean of ln|1 - K*cos(2pi*theta)| > 0.02: value 0.06 (chaos fog).
- Otherwise: value 0.15 (quasi-periodic).
- About 100k map iterations, roughly 10 ms once at startup.

RESET: pa = pb = 0; kick = 0, so locking transients are deterministic.

PER BLOCK:
- K = pull(b.b1), where pull(B) = B <= 0.6 ? B/0.6 : 1 + 2.5*((B-0.6)/0.4)^1.5. Range 0..3.5.
- Kc = K/(2pi).
- Shaping gain gs = 2.2 if f0 < 1500 Hz, else 1.2.
- Integer ramps as in GLASS: incA from b.inc0 to b.inc1; incB from scale_inc(b.inc0, 1+b.a0) to scale_inc(b.inc1, 1+b.a1).
- RING ramps from b.c0 to b.c1.

PER SAMPLE:
incA += dA; incB += dB; old = pa; pa += incA; pb += incB + (uint32)kick;
if (pa < old) {  // A passed its cycle start inside this sample: one exact circle-map step
  fr = pa/(float)incA;                          // part of this sample after the wrap, 0..1
  t = pb - (uint32)(fr*((float)incB + (float)kick));   // B's phase at the exact wrap instant = theta_n
  delta = -Kc*sine_lookup(t);                   // in cycles, |delta| <= 0.56
  kn = (int32)(delta*(float)incA);              // spread evenly over the next A cycle; the sum over the cycle is delta*2^32
  pb += (uint32)(int32)(fr*(float)(kn - kick)); // the post-wrap part of this sample already uses the new kick
  kick = kn;
  th[w++ & 127] = t*2^-32;
}
a = soft_clip(gs*sine_lookup(pa));
p = soft_clip(gs*sine_lookup(pb));
dy = 0.55a + 0.45p;
rg = 1.25*a*p;
out[i] = dy + ring*(rg - dy);
side[i] = 0.2*(p - a)*(1 - ring);  // root left, partner right on headphones; the mono speaker is untouched

WHY THIS FORM: the kick is computed once per A cycle from theta_n and only distributed inside the cycle. B's phase is therefore continuous (no clicks), and the once-per-cycle map is exactly theta_n+1 = theta_n + Omega - (K/2pi)*sin(2pi*theta_n) at any pitch.
Do NOT replace it with a smooth coupling pulse. In the prototype, a Hann pulse 1/8 cycle wide shrank the 3/2 tongue from 0.07 to 0.01 and nearly erased 4/3 and 5/3.

STAIRCASE (wave): when |K - stairK| > 0.01, recompute 8 of the 256 Omega points per block. Each point runs the theta map for 50 transient and 100 measured iterations, with float theta wrapped to [0,1) and the shared sine table; W is the mean advance. A full refresh takes 32 blocks (0.19 s).

PROTOTYPE (sample-level at 220 Hz), locked share of the RATIO range:
- K = 0.6: 36 %.
- K = 1.0: 64 %. 1/1 and 2/1 0.16 each; 3/2 0.07; 4/3 and 5/3 0.03; 5/4 and 7/4 0.02; 6/5, 7/5, 8/5, 9/5, 9/7, 11/8 and 13/8 0.01.
- K = 1.4: 77 %. 3/2 0.13; 4/3 0.08; 5/3 0.07.
These match the ideal map. Chaos (Lyapunov > 0): none at K <= 1; 17-27 % of positions for K 1.2-2.0; 61 % at K 3.5.

## Controls

A RATIO (0..1, bare ratio Omega = 1 + A, linear, from unison to the octave above). With PULL up, the glide sticks on 1/1, 6/5, 5/4, 4/3, 7/5, 3/2, 8/5, 5/3, 7/4, 9/5 and 2/1. Widest first: unison and octave, then the fifth, then the fourth and major sixth, then the major third and harmonic seventh. Between plateaus there is beating, which slows to a stop as each one catches. With PULL at 0 it is a plain gliding dyad.

B PULL (0..1, coupling K). 0-0.6 maps linearly to K 0-1: the tongues grow until, at 0.6, the devil's staircase is complete. 0.6-1 maps to K = 1 + 2.5*((B-0.6)/0.4)^1.5, up to 3.5. The finger hears: a free beating dyad, then magnetic snapping, then everything locked, then a partner that slips, stutters and warbles chaotically, with hysteresis and sudden momentary locks.

C RING (0..1, linear crossfade from the dyad to the ring product x1.25). At 0: root plus partner. At 1: only their product. Locked ratios then become a hollow pitched tone on f0/q (3/2 gives a voice an octave below), and unlocked ones a clanging bell. Locking is heard as 'the clang turns into a note'.

## Picture

pts (joined, last 96 iterates): each A cycle, the partner's phase theta_n becomes a point on a circle: x = 0.5 + 0.42*(padH/padW)*cos, y = 0.5 + 0.42*sin. Joined in order, a lock at p/q traces the star polygon {q/p}:
- 4/3 and 5/3: a triangle.
- 5/4 and 7/4: a square.
- 6/5 and 9/5: a pentagon.
- 7/5 and 8/5: a pentagram.
- 9/7: a heptagram.
- 3/2: a bar.
- Unison: a point.
Just outside a tongue, the star slowly rotates at exactly the beat rate you hear. Unlocked, it fills in as a spirograph rosette. In the chaotic zone it scribbles, then suddenly crystallizes into a star.

grid (32x16): the Arnold-tongue map, precomputed in init, with RATIO across and PULL up. Bright wedges rise from each just interval (brightness 1/q), with dim fog where it is chaotic. The current (RATIO, PULL) cell is lit as a cursor, so you see which tongue you are in.

wave (256): the devil's staircase (heard ratio against RATIO) for the current PULL. It has flat steps at the just intervals and becomes a complete fractal staircase at PULL 0.6.

## CPU budget

Calibration as measured on this device: ~9 cycles per scalar VFP op, ~45 per sine_lookup, ~25-30 per divide, ~1 per integer op; 1 % is about 227 cycles per sample.

Per sample (~350 cycles = 1.5 %):
- 2 integer phase adds, 2 integer increment ramps and a wrap compare: ~6 cycles.
- 2 sine_lookups: ~90.
- 2 soft_clip shapers, ~85 each including the divide: ~170.
- Dyad, ring, crossfade and side, ~9 float ops: ~85.

Per A-cycle wrap (one map step): 1 sine_lookup + 1 divide + ~10 float ops + 2 conversions, about 200 cycles. Even at 2 kHz this adds only ~9 cycles per sample.

Staircase refresh while PULL moves: 8 points x 150 iterations x ~45 cycles = 54k cycles per block, about +210 cycles per sample (+0.9 %). Zero when PULL is still.

Scope publish: copy 96 points and 512 grid cells, ~3k cycles 30 times a second (negligible).

Total: ~1.5 % steady, ~2.4 % peak. The tongue map runs in init() only (~100k iterations, ~10 ms at startup). Memory: ~4 KB.

## Discovery

RATIO sweeps find just intervals by themselves, including ones no scale quantizer offers. The 7/5, 9/7, 11/8 and 13/8 tongues are narrow but real, and LATCH can hold them.

Near a tongue edge the dyad beats slowly. The finger sets the beat rate, and the rotating star shows it.

Past PULL 0.6, overlapping tongues give hysteresis: the interval you land on depends on the direction you came from, so the gesture is part of the sound. Chaotic slips stutter, then suddenly lock for a moment.

RING makes locking a timbral event: a clang that turns into a note an octave or more down.

For the rock opera:
- Through DRIVE, RATIO around 0.5 is a one-finger power chord whose fifth tunes itself beatless.
- RATIO 1.0 is an octave stack.
- Y on PULL makes harmony melt and break.
- In GENERATE, every phrase note carries its own locked partner.

## Risks and acceptance

COUPLING FORM: it must be a once-per-cycle kick spread inside the next cycle. Smooth pulses lose the tongues (see prototype).

SAMPLING ERROR AT HIGH NOTES: handled by the exact-wrap correction. theta_n is taken from the sub-sample overshoot and the new kick applies from the wrap instant, so the map is exact at any pitch.

PITCH TRACKING: the root A is the exact scale note. The partner is the deliberate, controllable deviation. Locked ratios are exact just intervals: 5/4 is 14 cents below equal temperament, 7/4 is 31 cents below, 6/5 is 16 cents above. PULL 0 gives the plain bare ratio, and RING 1 deliberately moves the perceived pitch to f0/q.

INSIDE A TONGUE the partner's per-cycle frequency alternates slightly (period-q FM). This is zero at the tongue centre and grows toward the edges: a faint f0/q buzz near edges, with a beatless average ratio throughout.

CLICKS: none, because B's phase is continuous. Per-cycle frequency steps are FM: |delta| <= 0.16 f0 at K = 1, up to 0.56 f0 at K = 3.5, which is the intended rough end.

ALIASING: soft_clip(2.2x) sines carry little above the 9th harmonic. Ring doubles the bandwidth, so the shaping gain drops to 1.2 above 1.5 kHz. Strong per-cycle FM at high PULL and high pitch can alias; optionally cap K above 3 kHz.

LEVEL: the dyad peaks at about 1 and the ring is scaled x1.25 for equal loudness, so no AGC is needed. Output is bounded by construction.

OVERFLOW: |delta*incA| <= 0.56*1.2e9 < 2^31. Use float for incB + kick.

MULTISTABILITY at K > 1 means a RATIO position does not uniquely set the interval. This is intended (direction-dependent). Reset pb on notes from silence so attacks are repeatable.

OFFLINE TESTS:
- RATIO sweep at PULL 0.6, logging the per-cycle winding number: plateau widths should match the list above.
- The spectrogram should show the partner snapping.
- PULL 0.9: positive Lyapunov exponent on about 25 % of positions.
- Fuzz: no NaN, |out| < 2.

Prototypes: scratchpad/proto/circle3.py and lyap.py

## As built (2026-11-26)

Implemented in `src/audio/eng_accord.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently.

- Controls: RATIO, PULL, RING; defaults 0.48, 0.50, 0.00.
- Lab: CHECK PASSED: 0 failed, 0 warnings. Worst raw peak in the 189 extreme cases was 1.78 (ring product plus DC-blocker transient when chaotic unison locks flip phase). Block-size independence 0.2480 vs 0.2482. 60 s wandering-macro run: dc -0.00002. Scope picture valid: wave 256, 96 joined points, grid 32x16.
- CPU (lab bench, median): 4 %.

- **RATIO**: Bare partner ratio 1 + RATIO, from unison up to the octave. With PULL up, the glide sticks on just intervals: wide plateaus at 1/1, 2/1 and 3/2, smaller ones at 4/3, 5/3, 5/4, 7/4 and 6/5, and narrow ones at 7/5, 8/5, 9/5 and 11/8. The partner beats between them. Because the tongues bend away from the big 1/1 tongue, the heard interval can sit well away from the bare ratio (at K=1, RATIO 0.25 locks to 6/5).
- **PULL**: Circle-map coupling K. From 0 to 0.6 it maps linearly to K 0..1: a free beating dyad, then magnetic snapping, then a complete devil's staircase at 0.6. From 0.6 to 1 it maps to K 1..3.5: period doubling (period 4 around 0.75, which adds subharmonics), chaotic slips and warble, with hysteresis. Near the top the partner collapses onto unison or the octave. Above about 2.5 kHz the part of K above 1 is eased off.
- **RING**: Crossfade from the dyad (root 0.55 + partner 0.45) to the ring product (x1.25). Locked ratios become a hollow tone on f0/q (3/2 gives a voice an octave below), and unlocked ratios a clanging bell. The side signal (root left, partner right) fades out as RING rises.

### Differences from the design above

1. Default RATIO 0.48 and PULL 0.5 instead of 0.5/0.45. At exactly 0.5 the bare ratio is already 3/2, so PULL did nothing audible below about 0.7 and the tour's PULL sweep showed nothing. At 0.48 the default is still a locked, beatless fifth, but PULL is audible straight away (lower it and the fifth unlocks into beating).
2. A phase jitter of +/-1e-5 cycles is added to each map step. With exact integer phases and a symmetric start, the fifth's unstable {0, 1/2} orbit was held forever beyond K=1.41: the lab showed a dead-stable 1.5000 up to PULL 0.9. With the jitter the partner leaves unstable orbits as a physical oscillator does, and period doubling and chaos appear where the map predicts. The jitter state is reset in reset() and on notes from silence, so attacks stay repeatable.
3. The shaping gain fades smoothly from 2.2 to 1.2 as the partner frequency goes from 1.5 to 3 kHz, instead of stepping at f0 = 1500 Hz; a step would click during glides. The optional high-pitch cap is implemented: the part of K above 1 fades out as the partner goes from 2.5 to 5 kHz, and the locking range K <= 1 is untouched.
4. Locked tongue-map cells with q >= 7 are floored at 0.22, because 1.15-0.15q would go negative at q=8.
5. A 12 Hz DC blocker on the output: a locked unison's ring product carries up to 0.6 of DC. The spec's 'no DC' requirement makes it necessary.
6. 'Notes from silence' is detected as: trigger, gate previously off, and the last 256 samples of the memory ring all below 0.002 (about -54 dB). Without a ring, the gate must have been off for at least 1 s. The envelope continues from its current level, so resetting phases at every trigger would click.
7. The kick is clamped to +/-0.56*inc at block start, so a huge downward pitch jump at high K cannot run the partner backwards for a whole long cycle.

### Review

Approved: it builds, passes the lab, stays within budget, and the circle-map idea works. I re-ran everything myself.

### Polish after review

- PULL is concave below 0.6 (K = u(2-u)), so snapping starts around PULL 0.25 instead of 0.45 (the tongues of q >= 3 grow like K^q and the lower half of a linear map was nearly inert).
- Chaos (K above 1) is eased off for roots above about 600 Hz (down to 35 % at 2 kHz) as well as for high partners, so the top of PULL stays a warble instead of broadband noise on high notes.
- The staircase in the picture is drawn for the coupling actually heard.
- The output passes a transparent-to-1.0 peak bound that never exceeds 1.5: the worst raw peak over the 189 extreme cases went from 1.78 to 1.47, the tour level stayed at -11.2 dB, DC -0.0001.

### Known issues

At high PULL and mid-to-high notes the chaotic zone is still a rough noise band (intended), now milder above 600 Hz. Worst-block bench figures on the shared device are noise; medians are 2.8-4 %.

XRUN's silent dropouts (found while fixing FROST after the merge, 2026-11-27; not measured on ACCORD itself): with XRUN in its silent detent (BUFFER below 0.03) a dropout holds the instrument's output at exact silence for up to 0.45 s while the voice may still be audible. A note struck then passes the 'from silence' test (the last 256 samples of the memory below 0.002), so the oscillators restart at phase 0 over the audible release, and XRUN replays that jump in its catch-up. In FROST's XRUN check the 256-sample test read silent over an audible voice in 5,396 of 23,894 blocks. FROST now looks back 0.5 s instead; doing the same here would also stop a re-strike less than 0.5 s after silence from starting at the known state, so it is left as it is for now.

### Addendum (2026-11-26): notes after a pause that did not reach sleep

Audited because the reviews of the module's second batch found this kind of defect in five of its seven engines. The synth snaps pitch and macros to their targets while its envelope is below 1e-4, but resets the engine only on a wake from sleep (with the effects on, 1.6 s after the sound died, 8 s after a page-2 or page-3 effect ran). Measured on the device with a harness that runs the real `Synth` around the engine: note A (MIDI 50, 3 s), a pause of 0.5-10 s, note B (MIDI 57; the defaults, or RATIO 0.30 / PULL 0.80 / RING 0.10, where K is about 1.9 and the interval depends on where the partner starts); release 0.62; effects off, on, on with SWARM, on with RUIN. The reference is the same timeline with the engine reset at B, as after a sleep.

- Clean with the effects off or on, and with SWARM: by the time the synth re-aims the voice (its envelope below -80 dB) the delay, reverb and SWARM have decayed, the memory ring reads as silent and B starts from the known state.
- Defect: with RUIN, whose loop replays the past into the memory, the ring never read as silent, so none of the 10 re-aimed notes started from the known state. With the defaults the fifth still locked (1.5003 against 1.4997 after a sleep); at PULL 0.80, in the chaotic zone, four of five wandered differently from the note after a sleep (partner-to-root ratio over 0.4-1.0 s 1.015-1.040 against 1.032).
- Fix (`render()`): a block whose start values differ from the last block's end values (NaN never counts) resets the engine, as a sleep would, and a note after `reset()` or such a re-aim starts from the known state whatever the memory holds. The memory test stays for the same note struck again, which nothing re-aims.
- After: all 26 re-aimed notes (the 10 with RUIN among them) start from the known state and match the reference (1.4997 and 1.0318). The 14 notes after a sleep are unchanged, and the 24 struck in an audible release continue as before, by design (a restart there would click).
- Notes struck in an audible release are unchanged and were already clean: over 151 onsets in sequencer phrases with rests (12 phrases at 90-167 bpm, blocks split as `Sequencer::render()` splits them) the third difference in the onset piece is 0.79-0.93x the note's own on average (worst 2.15x), whatever the length of the piece.
- Lab: CHECK PASSED, 0 failed, 0 warnings (defaults 0.48 / 0.50 / 0.00).
