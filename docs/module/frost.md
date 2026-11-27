# FROST (engine)

Design proposal (lens: chaos-math), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. Where these notes speak of the device's speaker, read a single speaker or earbuds on that jack: what they say about a mono sum still applies to one.

**Self-writing wave RAM. One cycle of the waveform is a 64-cell coupled map lattice that is folded through a sine map and blurred once per cycle. The note crystallizes from a sine into a square, splits into octave-down growls, frays into pitched chaos and finally boils, all while staying on pitch. Each note is grown from whatever the instrument just played.**

## Why it is unusual

It is a Kaneko coupled map lattice used as an oscillator. The CML is the standard model of spatiotemporal chaos (Kaneko 1984). Here, space is the 64 points of one cycle and time is successive cycles. Put another way, it is a Buchla-style sine wavefolder applied to the waveform's own previous cycle rather than to an oscillator. The folds accumulate, so the waveform gets memory and dynamics: crystallization, frozen domain patterns, period doubling, intermittency and turbulence.

Closest relatives, and why they differ:
- Wavefolders (Buchla 259, Make Noise DPO) are static and have no memory.
- Karplus-Strong recirculates a cycle, but the cycle only decays.
- Wavetable scanners (PPG, Waldorf, Serum) read tables that never rewrite themselves.
- Game Boy (32-step) and Famicom Disk System (64-step) wave RAM is written by a programmer. FROST's 64-cell table writes itself.

CHIP-native: each note crystallizes out of the instrument's own ~12 s memory, so its timbre is a fossil of what was just played. The 32x16 heat map is exactly the classic space-time picture of these lattices. I know of no instrument that runs a CML as its oscillator.

## Algorithm

STATE (fixed arrays, nothing allocated after init):
- float x[64]: the lattice.
- float fx[64]: scratch.
- float rd[65], prv[65]: read tables (index 64 is a copy of 0).
- float tmpl[64] = sin(2*pi*i/64), filled in init.
- uint32 phase; float mean, g, g_t; int wrapc, skip; bool need_seed.
- Scope rings: st[16][32] and rm (256 return-map pairs).

reset(): phase = 0; need_seed = true. This is cheap; the seeding itself happens in render.

RENDER, PER BLOCK:
- if (need_seed || b.trigger) seed().
- Integer increment ramp exactly as in GLASS: inc = b.inc0; dinc = (int32)(b.inc1 - b.inc0)/n.
- The macros ramp linearly across the block but are only evaluated at generation updates.
- f0 = inc1 * rate / 2^32.

PER SAMPLE:
old = phase; inc += dinc; phase += inc;
if (phase < old && ++wrapc >= skip) { wrapc = 0; generation(A(i), B(i), C(i)); }
k = phase >> 26; f = (phase & 0x03FFFFFF) * (1/67108864.f);
y = rd[k] + (rd[k+1]-rd[k])*f;
yp = prv[k] + (prv[k+1]-prv[k])*f;
g += (g_t - g)*0.002f;
out[i] = (y - mean)*g;
side[i] = 0.35f*(y - yp)*g;  // has_side() = true. Crystals stay mono; period doubling and chaos spread wide on headphones; the mono speaker keeps the full mid.

GENERATION (once per note cycle):
- b = FOLD(A), piecewise-linear through (0,0.75) (0.12,1.0) (0.25,1.3) (0.45,2.2) (0.55,2.4) (0.65,2.7) (0.78,3.0) (0.9,3.35) (1,3.8).
- eps = 0.03 + 0.42*B.
- kap = max(0.45*C^3, 0.10*clamp((1.1-b)/0.35, 0, 1)). The floor keeps the sine end audible.
- s = b/(2*pi) * 2^31.
Steps:
1) For each i: fx[i] = sine_lookup((uint32)(int32)(s*x[i]) << 1), which equals sin(b*x[i]). Because |b*x/2pi| <= 0.61, the int32 cannot overflow.
2) For each i (indices mod 64): v = (1-eps)*fx[i] + 0.5f*eps*(fx[i-1]+fx[i+1]); x[i] = (1-kap)*v + kap*tmpl[i]; sum += x[i]; sq += x[i]*x[i]. This is a synchronous (Jacobi) update: fx holds the whole old generation, so patterns cannot drift.
3) mean = sum/64; rms = sqrt(max(sq/64 - mean^2, 0)); g_t = clamp(0.5/max(rms, 0.1), 0.5, 3).
4) prv = rd; rd[i] = x[i]. Above f0 = 1 kHz use 0.25*x[i-1] + 0.5*x[i] + 0.25*x[i+1] instead. Then rd[64] = rd[0].
5) skip = max(1, ceil(f0/2500)).
6) Scope: every gs-th generation, push the row x[0], x[2] .. x[62] into st, where gs = 2*round(f0/240) + 1 (odd, so period-2 alternation stays visible). Also push 16 return-map pairs (x_old[4j], x_new[4j]).
Everything stays in [-1, 1] by construction: the sine, then convex combinations.

SEED (note from silence, or engine just selected):
- Scan the MemoryRing backwards every 256 samples over <= 3 s for the newest |s| > 0.01.
- If found: take 64 samples spanning one period of the NEW note, ending there (offsets round(j*L/64) with L = rate/f0), and normalize to peak 1. Call these m[j].
- If not found: m[j] = deterministic hash noise seeded by the MIDI note, so each scale degree has its own crystal.
- x[j] = clamp(0.4*tmpl[j] + 0.5*m[j], -1, 1). The template at half weight keeps the fundamental strongest.
- Any non-finite value becomes 0.

LEGATO TRIGGER (note changes while sounding): x[j] = clamp(x[j] + 0.3*m[j]). The crystal absorbs the moment instead of resetting.

OFFLINE PROTOTYPE (64-cell Python model):
- b 1.2-2.2: period-1 crystal with a square spectrum (H3/H1 0.33, H5/H1 0.19).
- b 2.4: period 2.
- b 2.7: period 4 or 8.
- b 3.0: chaos with the domain walls intact, so the pitch is kept.
- b >= 3.3: walls multiply (28-61) and H1 collapses unless leashed.

## Controls

A FOLD (0..1, mapped to the sine-map gain b through the piecewise-linear table above). The finger hears:
- 0-0.1: a sine.
- 0.1-0.45: it rounds into a hollow square as odd harmonics bloom.
- 0.5-0.6: an octave-down growl appears (period 2).
- 0.6-0.7: a 4-cycle stutter.
- 0.7-0.85: a rough 'fry' that keeps the pitch (chaos inside frozen domains).
- 0.9-1: the crystal breaks and boils into hiss with a ghost of the note.

B BLUR (0..1, coupling eps = 0.03 + 0.42*B, linear). Low: hard digital edges and every cell chaotic on its own (buzz, crackle). High: a rounded, darker, synchronized lattice. Fossils smooth out, and chaos becomes one coherent roar instead of hiss.

C LEASH (0..1, pull toward a sine template, kappa = 0.45*C^3; cubic so the first half is subtle).
- 0-0.45: the crystal keeps its fossil pattern and is free to go wild.
- 0.5-0.7: fossils erode toward a plain 50 % square, and the fundamental re-emerges from the boil.
- 0.8-1: the note is pinned (H1 back to 0.75-0.85 of a square's, even in the boil) while the timbre still churns every cycle.
Let go and the chaos regrows differently every time.

## Picture

grid (32x16): Kaneko's space-time diagram, live.
- Each row is one lattice generation (cells 0, 2 .. 62; value (x+1)/2), newest at the top.
- A row is pushed every gs-th generation. gs is odd and about f0/120, so period-2 alternation stays visible.
- A crystal shows as vertical stripes (the fossil pattern). Period doubling shows as horizontal banding. Chaos inside domains flickers within fixed stripes. Turbulence boils as speckle with wandering defects.
- Tightening LEASH snaps the picture into two clean bands.

wave (256): the current cycle (the lattice, interpolated). Plateaus are crystal domains and jagged stretches are chaos; it is literally the waveform being played.

pts (256 dots, not joined): the return map (x_t, x_t+1) of 16 cells over the last 16 generations. A crystal shows two tight dots, period 2 shows four, chaos traces a dotted sine-fold curve, and turbulence is a cloud. It shows the shape of the map you are folding with.

Why it is compelling: all three layers are the oscillator's actual state, and 32x16 is exactly the resolution at which these lattice pictures are famous.

## CPU budget

Calibration from this device's BENCHMARKS.md: the resonant low-pass costs 0.5 % (about 113 cycles per sample) for about 13 scalar float ops. That is about 9 cycles per VFP op, because the A8's VFP is not pipelined. Integer ops cost about 1 cycle, one sine_lookup about 45 cycles, and 1 % CPU is about 227 cycles per sample.

Per sample (~110 cycles): phase add and wrap test (~4 cycles), plus two interpolated table reads, mean subtraction, gain smoothing and side (~10 float ops and 1 int-to-float).

Per generation, once per note cycle (~14,500 cycles): 64 cells x [sine map: 1 mul + float-to-int + sine_lookup, ~95; coupling and leash, 7 ops, ~65; statistics, 3 ops, ~30; read-table copy or smoothing, ~30].

Average = 110 + 14,500 x f0/44,100 cycles per sample:
- 110 Hz: ~145 cycles (0.6 %).
- 440 Hz: ~255 (1.1 %).
- 880 Hz: ~400 (1.8 %).
- 1.76 kHz: ~690 (3.0 %).
- Above 2.5 kHz generations are capped at 2,500/s, so the worst case is ~930 cycles (4.1 %).

Other costs:
- Scope publish: ~1,500 cycles, 30 times a second (negligible).
- Seeding: <= 517 memory probes + 64 reads, ~80k cycles once per note from silence. That is a one-off 1.4 % blip in a single block.
- Optional NEON: the 64-cell update vectorizes (polynomial sine, 16 quad ops per stage) to about 2k cycles per generation.

Memory: about 2 KB.

## Discovery

Every note from silence crystallizes out of the last moment of sound in the instrument's memory. Play DRIFT or GLASS, switch to FROST and touch a note: you get a 'fossil' of the previous sound, a domain pattern with its own spectrum. In the prototype this gave 4-10 domain walls and a different harmonic balance per source. FROST notes then seed later FROST notes, so a session grows a lineage of crystals.

The lattice is multistable: the same settings host many patterns, and history picks one. LATCH or DRONE holds an accident indefinitely, and CAPTURE keeps it.

Other things to find:
- FOLD 0.5-0.6 drops an octave on demand (period 2). Periodic windows (period 3 and friends) hide inside the chaotic band.
- LEASH is a freeze/thaw gesture: tighten it to pin the note, release it and the chaos regrows differently every time (sensitive dependence).
- In the boil at low BLUR, spatiotemporal intermittency gives islands of clean tone bursting into crackle: rhythm for free.
- Legato notes perturb the crystal rather than reset it, so a melody evolves the timbre as it goes.

## Risks and acceptance

SILENCE AT THE BOTTOM: with b < 1 the lattice decays to zero. Mitigation: a built-in leash floor of 0.10 below b = 1.1. In the prototype, b 0.6-0.9 then gives a pure sine (amplitude 0.22-0.47, H3 < 3 %).

PITCH READING AS H2 OR H3 when a note crystallizes from memory. Mitigation: the template at half weight in the seed. In the prototype, saw-cluster, bell and noise seeds all kept H1 strongest. At 0.2 weight, H2 or H3 can win; that could be offered as a deliberate 'harmonic flip' option.

TURBULENCE LOSES THE FUNDAMENTAL: unleashed, H1 falls to 0.04-0.15. This is intended above FOLD 0.85. In the prototype, LEASH 0.8-1 restored H1 to 0.57-0.85 while the timbre still churned.

DRIFT OR DETUNE: none. The synchronous symmetric update plus the phase accumulator keep pitch exact. Prototype: zero harmonic-1 phase drift over 1000 generations in crystal and period-2 regimes; 0.54 rad per 1000 generations in turbulence, which is 0.15 cent.

LEVEL: per-generation mean subtraction removes DC exactly, and an AGC targets 0.5 rms with gain limited to 0.5-3.

ALIASING: a 64-cell crystal has a square-like spectrum up to the 32nd harmonic, which folds above about 700 Hz. Steady states fold onto (near-)harmonics because each generation is exactly periodic. Mitigations: 3-tap read smoothing above 1 kHz, and BLUR. Chaotic regimes are noise anyway.

SEAM: in chaotic regimes the new generation starts at the cycle boundary, an intrinsic step like hard sync. Optional fix: an 8-sample crossfade from old to new.

HIGH NOTES: above 2.5 kHz generations skip cycles, so period 2 sounds two octaves down there. Document this.

NUMERICAL SAFETY: NaN/Inf is impossible because |x| <= 1 by construction; sanitize the memory seed. The (int32)(s*x) << 1 trick avoids int32 overflow. Exact silence after release comes from the synth envelope.

OFFLINE TESTS:
- FOLD sweep at 220 Hz. The spectrogram should show odd harmonics, then f0/2 lines near 0.55, f0/4 near 0.65, and broadband above 0.85.
- 30 s crystal drone: the FFT peak should be exactly at f0.
- 60 s fuzz of random notes and macros per block: no NaN, |out| < 3.
- After release: exact zeros.

Prototype models: scratchpad/proto/cml*.py

## As built (2026-11-26)

Implemented in `src/audio/eng_frost.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently. Not heard yet: everything below is judged from spectra, numbers and pictures (a side harness built on the device from `tests/lab/lab.cpp` added FOLD/BLUR/LEASH steps and sweeps, high-note benches, seeding-block timing, a fuzz and a NaN test).

- Controls: FOLD, BLUR, LEASH; defaults 0.40, 0.35, 0.25. The default is a fresh crystal with its fossil pattern intact, halfway between the sine and the octave-down growl, so FOLD reveals the whole route in both directions.
- Lab (after the review's fixes; the lab now uses a fresh engine per block-size pass and reports a per-channel peak): CHECK PASSED: 0 failed, 0 warnings. The 189 extreme cases have a worst raw peak of 1.25, per channel 1.30 (the AGC's cap). Macros jumping every block are bounded. Block-size independence: rms 0.2262 with 256-sample blocks, 0.2263 with 16..215-sample blocks; the engine alone is bit-identical across block sizes (Polish 2). reset() mid-note is safe. 60 s wander: rms 0.2206 (first 5 s), 0.2448 (last 5 s), dc -0.00005. An empty ring is harmless. Scope valid: wave 256, 256 dots, grid 32x16. No compiler warnings.
- Scope (drawn with `tools/scope2png.py`): the pictures look as the design describes.
  - A crystal is vertical stripes (the fossil walls show as narrow stripes) with two tight return-map dots on the diagonal.
  - Period 2 is horizontal banding with four dot clusters.
  - Chaos inside domains flickers within fixed stripes, and the dots trace the two arcs of the fold.
  - The boil is speckle with zigzag patches and a dotted sine-fold curve.
  - Raising LEASH erodes the fossil into a plain square, spreads the crystal's dots along the diagonal and snaps the boil into two broad bands.
  - The diagram fills within about 48 generations of a new note (0.33 s at D3).
- Tour (after the review's fixes), rms per segment:
  - D3 defaults -12.8 dB, A4 defaults -12.8 dB;
  - sweep A -12.9 dB, sweep B -12.3 dB, sweep C -12.2 dB;
  - phrase -12.8 dB, tail -28.5 dB, whole render -12.9 dB.
  Raw engine peak 1.12, per channel 1.30; dc 0.0001 or less in every segment; side/mid 0.13 in the FOLD sweep and 0.00-0.01 elsewhere (crystals are mono).
- Side harness: a 60 s fuzz (random notes over MIDI 0-127, macros in -0.2..1.2 jumping inside blocks, random gates, triggers and resets, blocks of 1-256 samples) gave 0 non-finite samples, max |out| 1.11, max |side| 0.45. NaN macros and NaN pitch every few blocks gave 0 non-finite samples and recovered to normal level (rms 0.485).
- The design's offline tests:
  - FOLD sweep at 220 Hz (20 s, BLUR 0.35, LEASH 0):
    - a sine up to FOLD 0.12 (H3 -34 dB);
    - odd harmonics only from 0.15 to 0.5 (H3 -9.7 dB, H5 -14.3 dB, H2 below -74 dB). That holds for this render's symmetric crystal; crystals grown from other memory are lopsided, with H2 at -8 to -11 dB re H1 at FOLD 0.3-0.66;
    - f0/2 from about 0.52 (-15 dB re H1 at 0.55, -11.7 dB from 0.6);
    - f0/4 and 3f0/4 at 0.65-0.72 (-32 to -28 dB and -25 to -22 dB);
    - pitched chaos at 0.75-0.85 (H1 at 0.97-0.99 of a square's at the same rms);
    - from 0.875 H1 collapses (0.03-0.21) into a broadband boil.
  - 30 s crystal drone (A3, defaults): the H1 phase in 29 one-second windows spreads 0.0000 rad; frequency error 0.000000 Hz; the 29 s DFT is 136-147 dB down at +-1 and +-2 Hz. The peak is exactly at f0.
  - LEASH in the boil (FOLD 0.95, 220 Hz, BLUR 0.35): H1 is 0.09 of a square's at LEASH 0, 0.12 at 0.5, 0.98 / 0.99 / 0.97 at 0.8 / 0.9 / 1. The cycle-to-cycle side stays 0.16-0.23 of the mid (it still churns), and the centroid falls from 5.5 kHz to 0.34 kHz.
  - After release: the engine has no DC (tour segments dc <= 0.0001; per-generation mean removal), so the synth's envelope ends in exact zeros.
- CPU (lab bench, median, after the review's fixes): 1.21 % (defaults at A5, the highest of the lab's four cases). D3 defaults 0.76 %, all macros at 1 0.76 %, all at 0 (C2) 0.67 %. The overall worst is 2.84 % near 2.5 kHz (below). The worst-block column is device contention (4-258 % in identical runs).
  - Side harness (the reviewer's bench, same method), at notes the lab's four cases do not cover, median:
    - defaults at MIDI 50 / 81 / 93: 0.79 / 1.23 / 1.85 %;
    - MIDI 98 / 99 / 100 (skip 2) / 108: 2.62 / 2.79 / 1.93 / 2.67 %;
    - all macros at 1 at MIDI 99: 2.84 %; a slow sweep from MIDI 90 to 99: 2.24 %.
    Before the review the same bench gave 0.71 / 1.04 / 1.47, 1.79 / 1.83 / 1.31 / 1.61, 1.88 and 1.63 %. Most of the rise is the band limit's passes at high notes (Polish 3). The scalar build, before the review, measured 4.86 % at MIDI 99.
  - The block that seeds a note (memory scan, fossil, 4 silent generations), caches evicted, median:
    - MIDI 50: 123 us (2.1 % of a 256-frame block) when sound is found, and 218 us (3.8 %) for the worst case, a fully silent ring scanned end to end;
    - MIDI 99: 244 us and 343 us (5.9 %); the block's own 14 generations account for 158 us of that.
    It happens once per note after a pause.

- **FOLD**: the sine-map gain b, 0.75..3.8 through the piecewise-linear table, with one breakpoint added (see 4 below).
  - 0-0.12: a sine (the leash floor holds it).
  - 0.15-0.48: a crystal, square-like with odd harmonics, plus whatever walls the fossil left.
  - 0.49-0.62: period 2, the octave-down. In fresh notes f0/2 is -13 to -19 dB re H1 from 0.55, weaker just above 0.49.
  - 0.62-0.70: period 4 and 8 (f0/4 -45 to -34 dB, 3f0/4 -38 to -25 dB).
  - 0.70-0.83: chaos inside frozen domains, still pitched; a period-3 window hides near 0.77.
  - Above 0.83 (b > pi) cells change sign, walls multiply and H1 collapses: hiss with a ghost of the note.
  Above 2.5 kHz a generation lasts 2 cycles (4 above 5 kHz, 8 above 10 kHz), so period 2 sounds two (three, four) octaves down there.
- **BLUR**: neighbour coupling eps 0.03..0.45.
  - In the crystal it sets how rounded the walls are and whether small fossil domains survive.
  - In chaos, churn falls with it: the cycle-to-cycle side is 0.37 of the mid at 0, 0.14 at 1 (FOLD 0.95). Turbulence is one coherent roar from about 0.75 (2-3 % of the power above 5 kHz).
  - Brightness is not monotonic. The brightest boil is at about 0.25 (74 % above 5 kHz): neighbouring cells lock into zigzag patterns, which the sine map's negative slope favours at medium coupling. BLUR 0 (cells nearly independent) has the most churn but is darker (18 % above 5 kHz).
- **LEASH**: pull toward the sine template, kappa = 0.45*C^3 (with the design's floor below b = 1.1).
  - Up to about 0.45 it does little; the fossil and the chaos are free.
  - Around 0.6-0.7 the boil is multistable: H1 comes back in some states (0.76) and not in others (0.38).
  - From 0.8 the note is pinned (H1 0.97-0.99 of a square's) while the timbre keeps churning.
  Letting go regrows the chaos differently every time.

### Differences from the design above

1. The memory snippet loses its mean before it is normalised. A period of a high note is a short piece of a slower remembered sound, often of one sign. A one-signed seed crystallizes into a single domain, which is silence once the table's mean is removed.
   - Holds at MIDI 84 / 96 / 108, seeded from the lab's past (a saw phrase at 147-440 Hz), measured -45.5 / -49.2 / -49.0 dB rms over a 2 s render. They now measure -14.7 dB, the same render including its 1 s release.
   - In the Python model, 16 of 270 memory seeds (6 %, all with LEASH 0) collapsed into one domain without the change, and 0 of 270 with it.
2. Every new seed first crystallizes silently: 4 generations at b = min(b, pi/2), with the note's own BLUR and LEASH. At b = pi/2 the fixed points +-1 are superstable. Started raw, the cells reach the attractor at different times, land in opposite phases of the 2-cycle and cancel each other's f0/2.
   - Fresh notes at 220 Hz from one seed (BLUR 0.35, LEASH 0), f0/2 re H1 at FOLD 0.50 / 0.55 / 0.60 / 0.62 / 0.64 / 0.66 / 0.68:
     - before: -28.5 / -27.8 / -27.9 / -26.9 / -27.4 / -24.6 / -22.0 dB;
     - after: -23.9 / -17.3 / -15.9 / -15.0 / -16.2 / -16.3 / -16.0 dB.
   - In the model, over five seeds, f0/2 is 5-8 dB stronger. The chaotic regimes' statistics after the transient are unchanged.
   - Legato perturbations are not re-crystallized.
3. The AGC differs from the design's in four ways. The design uses g_t = clamp(0.5/rms, 0.5, 3) of each generation's cells, smoothed per sample at 0.002.
   - (a) The rms is that of the cycle actually played: the linearly interpolated, smoothed table, (2*sum(r^2) + sum(r*r_next)) / 3N.
   - (b) The gain is capped so that the played cycle never peaks above 1.3.
   - (c) When the target falls (louder or peakier), the gain snaps down at the cycle's seam. Rises are smoothed as designed.
   - (d) The level is held: it jumps up at once and falls with a 50 ms time constant.
   Evidence:
   - Check worst raw peak: 2.92 before, 1.30 after. The worst case was a lopsided crystal at MIDI 24, FOLD 0.5, BLUR 0, LEASH 0.5: mean -0.8, a narrow domain of the other sign, table peak 1.7 at rms 0.3.
   - The note-start peaks of 1.6-2.2 (the gain lagging the first generations) are gone.
   - (a): a frozen many-walled lattice played at -17.1 to -17.5 dB in the tour against -13 dB elsewhere (10.2-11.2 s, after FOLD visits 1 and returns with low BLUR). It now plays at -13.6 to -13.7 dB.
   - (d) keeps (c) from pumping the gain in every chaotic cycle. It costs about 1 dB: FOLD 0.58 measures -13.4 to -13.7 dB, against -12.4 to -12.5 dB with the design's AGC.
   - The octave-down is the same with either AGC: f0/2 -19.2 / -13.4 / -16.8 dB at 55 / 110 / 220 Hz, against -18.9 / -13.5 / -16.9 dB.
4. FOLD table: a breakpoint is added at (0.60, 2.60), and (0.65, 2.70) moves to (0.70, 2.72). The rest is unchanged.
   - The single sine map doubles to period 4 at b = 2.62 and reaches chaos at about 2.72.
   - With the design's table, period 4 filled only FOLD 0.627-0.65 (0.64-0.66 in the lattice), not the "0.6-0.7 four-cycle stutter" the controls describe.
   - Now period 4/8 spans 0.62-0.70: f0/4 -45 to -34 dB and 3f0/4 -38 to -25 dB re H1 in fresh notes at 220 Hz.
5. A note after a pause grows a new crystal: a trigger after at least 0.25 s without gate reseeds, not only the first render after reset().
   - The synth calls reset() only when it wakes from sleep. With the default release (0.62, tau 0.315 s) that is about 3.6 s after the release (amp below 1e-5, then 4 quiet blocks), and 1.6 s or 8 s later still with effects on.
   - Without this, almost every note in normal playing would be a legato perturbation.
   - Legato notes and re-strikes within 0.25 s perturb as designed. Event prints in the side harness: re-strikes after 0.1 s and 0.2 s perturb, after 0.3 s and 0.6 s they reseed. In the tour, A4 and D4 (0.5 s gaps) reseed and the phrase notes (0.15 s gaps) perturb.
   - Such a reseed snaps exactly as after a sleep (phase 0; the read tables, the gain and the side go straight to the new crystal) when the voice is known to be silent: the synth has re-aimed it since the gate was last on (it does so only while its envelope is below 1e-4), or the instrument's output has been below 0.002 for the last 0.5 s (this also catches the same note struck again, which nothing re-aims). Otherwise the reseed takes effect at the next cycle's seam, not mid-cycle: in an audible release, and also when the voice is already inaudible but not yet below -80 dB while the effects keep the output sounding (known issue 9). Until 2026-11-27 only a sleep snapped (see the addendum at the end).
6. The optional seam crossfade is in: 8 samples, at most an eighth of a cycle, applied to mid and side. The side fades from the old cycle's own side, kept in a third table. Since the review the crossfade carries on across block boundaries, and the old cycle fades out at its own gain and side gain (Polish 2, 5 and 6).
   - At 55 Hz the seams are the largest sample-to-sample jumps. The largest jump over rms went from 0.54 to 0.30 (period 2), 0.64 to 0.20 (chaos) and 2.47 to 0.63 (turbulence). The 99.9th percentile is 2-3x smaller.
   - The power above 5 kHz is about 0 either way. At 220 Hz the cell transitions dominate and nothing changes.
   - It costs a few operations in 8 samples per generation.
7. NEON: the generation runs four cells at a time. The parts are the sine map (u reflected into [-pi/2, pi/2], then an odd polynomial to r^11, error below 1e-7), the coupling and leash, the table, its variance and its peak.
   - The scalar path (sine_lookup, as designed) remains for non-NEON builds.
   - The two paths match to 0.1 dB in every line where the lattice is not chaotic, and statistically in chaos.
   - Side-harness bench, back to back: MIDI 99 (the 2.5 kHz cap) 4.86 % -> 1.80 %, MIDI 108 4.03 -> 1.58 %, A5 1.83 -> 1.02 %, D3 0.83 -> 0.67 %.
8. Smaller changes:
   - The read table is band-limited by a pitch-dependent number of circular [1 2 1]/4 passes, from 689 Hz up, instead of the design's single pass above 1 kHz (Polish 3).
   - The skip count is a power of two (Polish 4), from the higher of the block's two increments; that bounds the generation rate in a downward glide.
   - The row stride gs follows the generation rate (f0/skip), not f0.
   - The return map is drawn square in the middle of the pad.
   - The wave shown is the played cycle times the gain times 1.2.
   - A snap seed sets the gain and the level directly.
9. The memory scan covers the whole ring, not 3 s (Polish 1).
10. After a reseed without a snap, the side is muted for one generation and then faded in (Polish 5).
11. The AGC caps each channel's peak (|mid| + |side|), not only the mid (Polish 7).

### Review

Approved with defects: one major, three minor and several polish items.

The reviewer verified on the device:
- real-time safety: no allocation, bounded loops;
- NaN-proofing, including garbage memory rings (NaN, Inf, 1e30, denormals, a NULL or empty ring) and garbage increments (0, 0xFFFFFFFF);
- the sine map's overflow bound: |x| stays within 1 + 1e-7, and the int32 conversion would only overflow at 1.65;
- the NEON path against the scalar one;
- CPU at MIDI 93-108: at most 1.88 % median, and the seeding block at most 4.8 % of a block;
- the picture.

FROST is clearly distinct from MORPHO. A reseed without a snap is clean apart from defect 5: gaps under 0.25 s perturb, and gaps of 0.25-4 s reseed at the next seam with continuous phase.

### Polish after review

The before-numbers are the reviewer's. The after-numbers come from the same harness (their `frost_h.cpp`, with the fixed engine as `FrostEngine` and a test-only hash-seed counter compiled into a copy) and from the lab.

- Defect 1 (major): the fossil was missed after a pause in the default configuration.
  - With the effects on, the synth stays awake 1.6 s (8 s after a page-2 or page-3 effect) writing silence after the sound dies, and the scan only looked 3 s back.
  - The scan now covers the whole valid ring minus the snippet's span (11.5 s of a full ring). It tests one sample in 1024 (about 500 probes, as many as the old 517) and prefetches 8 probes ahead.
  - The 0.01 threshold stays: the fossil should come from the sound itself, not the far end of a reverb wash.
  - Evidence, with the synth's note and sleep logic around the engine (note A at MIDI 50, a gap of 1 / 3.5 / 6 / 8 / 10 s, note B at MIDI 57; release 0.62 and 0.75; effects off, on, and on with a page-2 effect, which like any page-2 or page-3 effect keeps the synth awake 8 s): B fell back to hash noise in 15 of 30 cases before and in 0 of 30 after.
  - In the reviewer's timeline model the fossil is found in 18 of 21 release/effects cases (6 of 21 before). The 3 misses are beyond the 11.9 s ring itself (known issue 5).
  - Seeding block, caches evicted, median: the reviewer measured 208 us (3.6 %) at MIDI 50 and 278 us (4.8 %) at MIDI 99 for 3.5 s of silence, with the 3 s scan. Now it is 162 / 288 us for the same case and 218 / 343 us (3.8 / 5.9 %) for the worst case, a fully silent ring scanned end to end. At MIDI 99, 158 us of that is the block's own 14 generations.
- Defect 2 (minor): the seam crossfade was cut off at block ends. Its counter, its step and the old cycle's gain are now members, zeroed in reset() and on a snap seed.
  - Block identity (same input in 256 vs 16 and 16..215-sample blocks, MIDI 33/45/57, period 2 to turbulence): up to 0.32 (0.67 x rms) apart before; 0 samples differ in all 8 comparisons after.
  - Largest sample step at MIDI 33, over rms, before (256/16/16..215-sample blocks) -> after (all three):
    - period 2: 0.30/0.47/0.47 -> 0.16;
    - chaos: 0.46/0.79/0.72 -> 0.19;
    - turbulence: 0.63/0.97/0.94 -> 0.36;
    - turbulence at BLUR 0.1: 0.58/1.83/2.04 -> 0.49.
- Defect 3 (minor): aliasing above about 1.5 kHz. The design's premise was wrong: a steady crystal's aliases land at |k f0 - m fs|, between the harmonics.
  - The 900-1100 Hz blend is replaced by P circular [1 2 1]/4 passes per pitch, with P = ln 0.1 / (2 ln cos(pi ka/64)) and ka = fs/(2 f_hi), capped at 16. That puts the table harmonic at Nyquist 20 dB down.
  - P is used fractionally: whole passes plus one blended pass, so glides do not step in brightness. It starts at 689 Hz (P = 0) and is about 1.5 at 1 kHz and 12 at 2.5 kHz.
  - The NEON pass takes its neighbours from vext on whole vectors, so there are no guard cells and no scalar stores between passes.
  - Off-harmonic energy re total on a steady crystal at the defaults (before -> after):

    | MIDI | Before | After |
    |---|---|---|
    | 79 | -26.8 | -34.1 dB |
    | 84 | -30.8 | -40.3 dB |
    | 90 | -27.1 | -42.2 dB |
    | 96 | -22.0 | -44.9 dB |
    | 99 | -20.0 | -41.5 dB |
    | 102 | -18.5 | -41.8 dB |
    | 108 | -15.6 | -31.0 dB |

  - Below 5 kHz it is now -48 to -53 dB at every note (before -24 to -34 dB at MIDI 96-108).
  - The reviewer's rounded-up P gives -38.9 dB at MIDI 79; the fractional P gives a little less there, but it never steps.
  - The cost is in the top harmonics, all above 6 kHz, at MIDI 96 / 99 / 102 (dB re H1, before -> after):
    - H3: -9.8 -> -11.0, -9.6 -> -11.4, -9.5 -> -12.0;
    - H5: -11.6 -> -15.2, -14.9 -> -20.4, -15.3 -> -22.9;
    - H7: -16.0 -> -23.4, -19.5 -> -30.6, -21.1 -> -36.5.
  - CPU: the reviewer estimated 0.3-0.5 % in NEON at the cap. Measured: MIDI 99 1.83 -> 2.79 %, MIDI 108 1.61 -> 2.67 %, MIDI 93 1.47 -> 1.85 % (A5 1.04 -> 1.23 %, no passes below 689 Hz). The first NEON version (unaligned loads and scalar guard cells between the passes) took MIDI 99 to 3.25 %.
- Defect 4 (polish): with skip 3 (MIDI 112-118), period 2 sounded at f0/6. Skip is now rounded up to a power of two (1, 2, 4, 8).
  - FOLD 0.55 / 0.66 (dB re H1):
    - MIDI 112: f0/6 went from -29.5 / -24.8 to -104 / -98, and period 2 now sounds at f0/8 (-32.2 / -27.3);
    - MIDI 116: f0/6 from -28.9 / -24.3 to -87 / -82, f0/8 -31.5 / -26.9;
    - MIDI 124 (skip 8): f0/16 at -35.0 / -30.8.
  - Skip 2 (f0/4) is unchanged. The doc now says two, three or four octaves down.
- Defect 5 (polish): a one-cycle stereo spit when a note reseeds without a snap.
  - Fix: after such a reseed the side is muted for one generation and faded in over the next. The seam crossfade also fades the old cycle's own side at the side gain it actually played with.
  - The first attempt (muting only the new side) still left the spit in one 2.5 ms window. The crossfade faded out "the old cycle's own side" computed from the tables, which is exactly new crystal minus old note, without the mute.
  - Engine side in the first 60 ms after B at FOLD 0.40, before -> after:
    - the spit window: 0.150 -> 0.001 (gap 1 s), 0.290 -> 0.017 (gap 3.5 s);
    - the rest is at most 0.046, the new crystal settling, like after a snap seed (0.067).
  - Through the synth's envelope, the side in a note's first 60 ms is now 0.013-0.031 for every reseed (the reviewer measured 0.10-0.16 without a snap).
  - The ramp counts down in samples: an integer test per sample, because a float compare that feeds a branch stalls the A8.
- Defect 6 (polish, optional): taken. The old cycle fades out at its own gain; the snap-down applies to the new cycle only.
  - Largest seam step in MIDI 33 turbulence: 0.39 -> 0.36 x rms (BLUR 0.35) and 0.53 -> 0.49 (BLUR 0.1).
- Defect 7 (polish): the 1.3 cap covered only the mid. The AGC now caps the channel peak, max |r| + 0.35*|r - prev| over the cycle's knots; the per-channel envelope is convex between knots, so the knots bound it.
  - The per-channel peak was 1.57-1.58 on the reviewer's grid; it is now 1.300 there.
  - The 120 s fuzz gives 1.298, the check 1.30 (raw peak 1.25), the tour 1.299, and MIDI 33 turbulence 1.30 (was 1.39-1.43).
- Defect 8 (polish): code and docs.
  - write_table is no longer const; it writes into its own scratch buffers.
  - f_hi is clamped to at least 1 Hz like f0.
  - Known issue 8 (registration) is gone, and known issue 5 is rewritten for the new scan.
  - The FOLD sweep's "H2 below -74 dB" is qualified: memory-grown crystals have H2 at -8 to -11 dB re H1.
  - Also checked after the fixes:
    - garbage rings, a NULL or empty ring, and NaN/Inf macros with NaN pitch and zero or huge increments: 0 non-finite samples;
    - the reviewer's 120 s fuzz: 0 non-finite;
    - the scalar (non-NEON) path compiles without warnings.

### Known issues

1. The octave-down and four-cycle lines depend on the fossil and the history.
   - f0/2 is -12 to -24 dB re H1 across seeds and pitches. A slow FOLD sweep gives the strongest (-11.7 dB).
   - f0/4 reaches about -28 dB. The sine map's period-4 orbit is nearly period 2, so the stutter is subtle.
2. A note may read as H2 or H3. In the model, 48 of 60 random saw snippets kept H1 strongest at FOLD 0.4; the 10th percentile of H1 over the strongest harmonic is 0.79. The design's 0.4 template weight is kept.
3. Multistability surprises are possible. After FOLD visits the boil and comes back with low BLUR, a frozen many-walled crystal (bright, weak H1) can persist until a new note, more BLUR or more LEASH clears it. It is by design ("history picks one").
4. BLUR is not monotonic in brightness in the boil; the brightest point is about 0.25.
5. The memory scan now covers the whole ring (11.5 s of a full one). The timeline model finds the fossil after a pause in 18 of its 21 release/effects cases (6 of 21 with the old 3 s scan). The 3 misses are releases of 0.70 and above combined with a page-2 effect that kept the synth awake for 8 s (any page-2 or page-3 effect does): their last sound lies 12.3-16.4 s back, beyond the 11.9 s ring itself. Those notes, and notes after more than about 11 s of awake silence, still fall back to the key's hash-noise crystal.
6. The snippet's period comes from the block's pitch, which is mid-glide when a note is struck during another note's release.
7. CPU was measured on a busy device; the worst-block column is device noise. Please re-bench, including a note near 2.5 kHz (MIDI 98-99), which the lab's bench cases do not cover.
8. A note within 0.25 s of the gate going off still perturbs, even when the synth has re-aimed the voice (a release below about 0.25 falls below -80 dB in that time): it starts with the old note's last cycle, under its attack from below -80 dB. With the effects off the synth sleeps 4 blocks after the envelope reaches zero, so only a note in the 30-55 ms between -80 dB and the sleep perturbs (release 0: 0.046-0.075 s after the gate-off; release 0.20: 0.180-0.232 s); a note after the sleep snaps.
9. While the memory ring keeps sounding (RUIN's loop, CATMAP's echo and dream, as in BOILING ICE, or a long reverb), the same note with the same macros is not snapped: nothing re-aims it and the ring is not silent, so until the synth sleeps it reseeds at the next seam like a note in an audible release. A different note, or moved macros, snaps only once the envelope is below -80 dB, where the synth re-aims the voice. Before that, while the voice is already inaudible (about -55 to -80 dB) but the effects still sound, any note reseeds at the seam and still starts with the old note's last cycle, as before the fix. With the default release (0.62) and effects that is a note 2.0-2.4 s after the release (bit-identical to HEAD; from 2.6 s it matches the after-sleep note). With RUIN or CATMAP sounding it lasts until about 2.9 s (the grid's different-note and moved-macro cases at 2.5 s: -18 to -26 dB re a snap in the first 10 ms, unchanged).
10. XRUN in its silent detent can hide a short note from its onset. A dropout that starts with a note after silence and lasts until the next note leaves the memory silent for 0.5 s over an audible release, so the next note snaps while audible and the jump is replayed in the catch-up. Measured with LOAD 1, BUFFER 0, a 0.1 s note and the next one 0.27-0.37 s after its release, 360 trials per ATTACK: none at ATTACK 0.30; 2 at 0.70 (envelope -15.7 dB; the output's largest sample step in the next second 0.028 -> 0.031 and 0.036); 9 at 1.0 (envelope -34 dB; at most 0.0097 -> 0.0122).

### Addendum (2026-11-27): notes after a pause that did not reach sleep

The review of the merged second batch confirmed in FROST the defect the first batch fixed in five engines. The synth snaps pitch and macros to their targets while its envelope is below 1e-4, but resets the engine only on a wake from sleep (with the effects on, 1.6 s after the sound died, 8 s after a page-2 or page-3 effect ran). FROST snapped only after `reset()`, so a note after an awake pause took the reseed without a snap. Until the first wrap it played the previous note's last cycle (band-limited for the old pitch) at the old gain; the side was muted for a generation; the gain settled with the 50 ms level release. The same note after a sleep starts straight from the new crystal.

- Fix (`render()`):
  - The engine keeps the last block's end values (inc1, a1, b1, c1) and flags a block whose start values differ, as THROAT and ACCORD do (NaN never counts). The synth makes such a jump only below -80 dB. The flag is cleared when the gate opens and in `reset()`.
  - A trigger after the 0.25 s gap snaps when the flag is set, or when `recently_silent()` finds the instrument's output below 0.002 (-54 dB, before the volume) for the last 0.5 s. The snap starts from phase 0, so it is exactly `reset()` plus the snap seed. The memory test covers the same note struck again with the same macros, which re-aims nothing, and any note in a tail that quiet.
  - Unchanged: gaps under 0.25 s perturb, and a note struck in an audible release reseeds at the next seam, with the side muted for a generation (defect 5).
- The memory test looks back 0.5 s, where ACCORD's looks at 256 samples. The ring is what is heard of the voice, and every stage plays the dry voice at once (SWARM at least a tenth of it, ZENO on every pulse: its gain reaches unity within any 0.5 s) except XRUN in its silent detent (BUFFER below 0.03). XRUN plays exact silence for up to 0.45 s over an audible voice and replays the voice afterwards, so a snap there would be heard in the catch-up. The test reads the newest 256 samples, then one in 64 (about 600 reads, prefetched), only for a trigger after the gap that the synth did not re-aim.
- Measured on the device with a harness that runs the real `Synth` around the engine, built from HEAD (c6680a2) and from the fix: note A (3 s), a pause of 0.5 / 1.5 / 2.5 / 3.2 / 4.5 / 6 / 8 / 10 s, note B; release 0.62; effects off, on, on with SWARM 0.5, RUIN 0.3, CATMAP 0.25 (BOILING ICE's) or XRUN at LOAD 1 in the silent detent; B at MIDI 57 with the same or moved macros, the same note (50 to 50), and 99 to 38. The reference is the same timeline with the engine reset at B, as after a sleep. 192 cases:
  - 69 notes the synth re-aimed: none matched the reference before; all 69 are sample for sample identical to it over B's first second now.
  - 26 notes not re-aimed but with the output silent for 0.5 s (16 of them the same note; the rest struck in a tail with the envelope at -69 dB): none before, all 26 now.
  - 28 notes after a sleep and 69 struck in an audible release or with the ring sounding (RUIN, CATMAP, the reverb's tail): the engine's output is bit-identical before and after. Among them are the four XRUN cases at a 0.5 s gap, where the newest 256 samples read silent over an envelope at -14 dB.
  - A second pass with release 0.75 and the same note (48 cases): the 12 with the output silent for 0.5 s (the envelope at -52 dB or below) now match the reference; the 35 struck in an audible release or with the ring sounding, and the one after a sleep, are bit-identical before and after. Among those 35 are three XRUN cases (gaps of 0.5, 3.2 and 4.5 s) where the newest 256 samples read silent over an envelope at -6, -37 and -52 dB.
  - The defect before, against a snap at the running phase (the verifier's measure; dry voice, dB re the snap): 0-10 ms -31.6 to -8.6 dB and 0-30 ms -41.7 to -18.7 dB for 50 to 57; -20.2 to -9.0 and -29.3 to -16.2 dB with the macros moved (the engine's level in B's first 30 ms -7.7 to -7.0 dB against -7.6 to -6.2 dB after a sleep); -20.6 to -8.2 and -30.0 to -18.1 dB for the same note; -22.7 to -3.2 and -28.8 to -9.8 dB for 99 to 38. The side in B's first 30 ms was -50.5 to -40.1 dB against -43.5 to -33.8 dB after a sleep (99 to 38: -66.4 to -40.0 against -35.1 to -32.2 dB).
- XRUN check (LOAD 1, BUFFER 0, releases 0.62 and 0.75, 2.5 s after each of 72 note-offs, block by block; notes of 0.6-0.9 s at ATTACK 0.30, see known issue 10 for short notes with a slow attack): the dry voice was audible (peak above 0.004) in 23,894 of 30,960 awake blocks. In 5,396 of those the newest 256 samples of the ring read silent; the 0.5 s look never did (a dense 0.5 s check neither).
- Sequencer phrases with rests (12 phrases at 90-167 bpm, 1-5 rests, blocks split as `Sequencer::render()` splits them, effects off and on): with release 0.62, 95 onsets perturb and 197 reseed after at least 0.25 s, the quietest of them after a piece peaking at 0.017. The engine's output is bit-identical before and after. With release 0.40, 12 onsets come after a re-aim and now snap.
- Fuzz, 120 s through the synth: releases 0 / 0.2 / 0.4 / 0.62, effects off, on and XRUN, 1,180 notes, NaN macros, knobs moved in silence (thousands of re-aims), and every other sample of the ring's newest 0.5 s overwritten 16 times with NaN, Inf, 1e30 or denormals. 0 non-finite samples; max |mid| 1.152, max |side| 0.531 (before: 0, 1.152, 0.523).
- Cost, B's first block (caches evicted, min of 7, before -> after): a re-aimed note 157 -> 158 us (MIDI 57); a note in an audible release 124-126 -> 126-127 us (the test stops at the newest sample); the same note after a silent pause 155 -> 215 us at MIDI 50 and 277 -> 345 us at MIDI 99, because the test then reads its whole 0.5 s (69 us alone from cold caches); the worst case, a ring silent end to end at MIDI 99, 346 -> 413 us (6.0 -> 7.1 % of a 256-frame block). It happens once per such note.
- Lab: CHECK PASSED, 0 failed, 0 warnings, with the same figures as before (defaults 0.40 / 0.35 / 0.25); the tour render is bit-identical before and after.
