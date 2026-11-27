# CATMAP (effect)

Design proposal (lens: chaos-math), prototyped by its designer in Python before being proposed.

**Arnold's cat map applied to time. The last 1.45 s is cut into a 5x5 grid of slices and shuffled by the chaotic cat map. Lift your finger and the phrase loops through the map's ten iterations: eight scrambles, plus an exact reversal halfway. On the tenth pass it reassembles itself whole.**

## Why it is unusual

The cat map ((x,y) -> (2x+y, x+y) mod N; Arnold & Avez 1968) is the textbook chaotic, mixing map. Yet on a finite N x N grid it is exactly periodic: the period is half the Pisano period of N. Verified: N = 5 gives 10, N = 7 gives 8, N = 10 gives 30. With slice coordinates centred on the middle slice, the half-period iterate is the exact reversal (verified rank correlation -1.00; every other iterate 0.00). So the effect scrambles chaotically and is guaranteed to come home.

Closest relatives: Ableton Beat Repeat, Elektron/Octatrack slice randomizers, iZotope Stutter Edit, Glitch2, Make Noise Morphagene, Mutable Clouds/Beads and Chase Bliss Mood. Their shuffles are random or user-patterned and never recur. Reverse delays only reverse.

It is the only effect in the chain that works on phrase time, and it makes the instrument's motto literal: Discover, Manipulate, Capture, Revisit.

## Algorithm

CONSTANTS:
- N = 5 (25 slices).
- C = 2560 samples per slice (58 ms).
- W = 64000 samples per window (1.451 s).
- Ring: 2^17 samples per channel (2.97 s).
- XF = 128-sample slice crossfade.
- P = 10.

STATE:
- float ringL[131072], ringR[131072]: 1 MB, allocated in init; int16 storage halves it.
- uint8 perm[10][25]: built in init.
- uint32 w: write counter.
- j: slice 0..24; o: offset 0..2559.
- uint32 base (start of the window being replayed), src, cont (continuation of the previous slice).
- k, kq.
- mode: ECHO, DREAM or IDLE.
- int off (samples since the gate fell), pass.
- float pg (pass gain), fade, mix (smoothed), winpeak, lastpeak.
- bool valid.

PERM (init): for k = 0..9 and j = 0..24: x = j%5 - 2, y = j/5 - 2. Apply (x,y) -> ((2x+y) mod 5, (x+y) mod 5) k times, using centred residues -2..2. Then perm[k][j] = (y+2)*5 + (x+2). With this centring, k = 5 is j -> 24-j (exact reversal), k = 10 is the identity, and slice 12 is a fixed pivot.

PER SAMPLE:
if (mode != DREAM) { ringL[w & mask] = l; ringR[w & mask] = r; winpeak = max(winpeak, |l| + |r|); }
w++;
t = o < XF ? o/XF : 1;
s = (src + o) & mask; c = (cont + o) & mask;
wl = ringL[s]*t + ringL[c]*(1-t);  // wr likewise
g = mix*pg*fade*(valid ? 1 : 0);
l += g*wl; r += g*wr;
if (++o == C) {
  o = 0;
  cont = src + C;  // in DREAM: wrap inside the frozen window, base + ((slice+1) % 25)*C
  if (++j == 25) { j = 0; window_boundary(); }
  if (mode == ECHO) k = kq;
  src = base + perm[k][j]*C;
}

WINDOW BOUNDARY:
- ECHO: base = w - W (the window just completed); lastpeak = winpeak; winpeak = 0; valid = true once a whole window has been recorded.
- DREAM: pass++; k = (k0 + pass) % 10; pg *= 0.93. During pass 10 (back on the starting permutation), fade ramps from 1 to 0; then mode = IDLE (dry only).

PER BLOCK:
- Mix target = amount^2, smoothed per sample (~20 ms).
- kq = min(9, (int)(aux*10)), applied only at slice boundaries.
- If gate: off = 0. A running DREAM fades out over 50 ms, then ECHO resumes with valid = false (wet muted until one fresh window exists).
- If not gate: off += n. When mode == ECHO && off >= 13230 (0.3 s) && lastpeak > 0.003 && at least 8 slices are non-silent, enter DREAM:
  - base = (gate-fall position + 6615) - W, i.e. the phrase's last 1.45 s including 0.15 s of release.
  - k0 = kq; pass = 0; pg = 1; j = o = 0.
  - Writes stop, so the frozen window survives the 16 s dream.
- clear(): reset counters and set valid = false. No 1 MB memset on the audio thread.
- amount < 0.002: skip the reads, but keep writing so the echo is ready.

## Controls

amount = MIX (0..1, squared taper, 0 = bypass): the level of the scrambled echo and of the dream. On the Y axis, it fades the remix in and out under your playing.

aux = TWIST (0..1, quantized to k = 0..9, applied at slice boundaries):
- 0: a straight 1.45 s echo.
- 0.5 (k = 5): an exact slice-reversed echo.
- Every other position: one of eight deterministic, fully decorrelated scrambles.
TWIST is also where the dream starts.

gate (implicit): 0.3 s after the last note ends, DREAM begins. The last 1.45 s loops through k, k+1, ... k+10 (mod 10), about -0.6 dB per pass, with the last pass fading out. That is about 16 s that end exactly where they began. Any new touch cancels it within 50 ms.

## Picture

Effects have no ScopeData in the current interface. If the second effects page gets one:

pts (25 dots): output slice j plotted against source slice perm[k][j]. The identity is the diagonal, k = 5 is the anti-diagonal, and other k show the cat map's sheared lattice pattern. During DREAM the dots jump to a new pattern every pass and snap back onto the diagonal on the tenth: the cat-map image demonstration, applied to time.

grid (25 cells used, 5x5 blocks within the 32x16 map): each block is shaded by its source time, with the slice now playing lit. That gives a smooth gradient at k = 0, an inverted one at k = 5, and a scramble otherwise.

Fallback without a scope: the TWIST readout shows 'k 3/10' and 'DREAM 4/10'.

## CPU budget

Per sample (stereo, ~85-95 cycles total = ~0.4 % against a 3 % budget):
- 2 ring writes and 2 ring reads at integer indices kept by counters (no division, ~10 int ops).
- 2 multiply-adds with the smoothed mix: ~5 float ops, ~50 cycles.
- The reads run sequentially 1.45 s back in a 1 MB buffer, larger than the 256 KB L2. That is about one DRAM line fill per 16 samples per channel at ~150 cycles each, so ~20 cycles per sample.
- Slice crossfades (128 of every 2560 samples) add 2 reads and 4 ops: +3 cycles on average.

DREAM is cheaper because there are no writes.

Permutation table: 250 bytes, built in init. Memory: 1 MB as float, or 0.5 MB as int16.

## Discovery

Lift your finger and the last 1.45 s becomes a 16-second dream: the phrase, eight distinct scrambles, the exact reversal at pass five, and the original again. Every permutation is deterministic, so a scramble that makes a new melody out of your phrase can be found again: same phrase plus same TWIST gives the same remix.

CAPTURE records the dream automatically, so accidental interludes are kept, and 'Revisit' becomes literal: chaos that is guaranteed to come home. Act transitions for the opera come almost for free.

While you play, TWIST turns the echo into a live remix of what you played 1.45 s ago; k = 5 is an instant backwards echo.

It also works on the new engines: scrambled FROST crystals and ACCORD locks.

In GENERATE mode, long rests can bloom into short dream fills.

## Risks and acceptance

LATENCY is the design: the echo is the previous 1.45 s window, so it is a remix, not a delay to play tightly against. MIX sets how prominent it is.

CLICKS: a 128-sample crossfade joins each slice to the continuation of the previous one. TWIST only changes at slice boundaries, and DREAM entry and exit fade over 50 ms.

FROZEN WINDOW OVERWRITTEN during the 16 s dream: ring writes stop in DREAM, and crossfade continuations wrap inside the frozen window.

SYNTH SLEEP: the synth sleeps after 1.6 s below -80 dB. A mostly silent frozen window could leave cross-pass gaps longer than that and end the dream early. Mitigation: require at least 8 non-silent slices to start a dream, or let the synth query an is_active() flag. Otherwise the dream keeps the output up; its last pass fades to exact zero, and then the synth sleeps normally. clear() resets counters only.

GENERATE MODE toggles the gate between notes. The 0.3 s threshold ignores normal gaps; long rests bloom into short dreams that the next note cancels. Either keep these as 'dream fills' or suppress them with a sequencer-running flag.

AFTER A DREAM the echo is stale for one window, so the wet signal stays muted until a fresh window exists.

STEREO: both channels use the same permutation, so the image is preserved.

BOUNDED: output = dry + gains <= 1 times stored input. There is no feedback path, so no instability, and exact silence follows the dream's final fade.

OFFLINE TESTS:
- Click-train input with TWIST 0: an exact copy one window later.
- TWIST 0.5: the reversed slice order (check by cross-correlation).
- DREAM: pass 10 equals pass 0 sample-for-sample (times gain).
- Fuzz amount, aux and gate per block: no NaN, and no clicks above -60 dB at slice joins.

Prototype: scratchpad/proto/catperm.py

## As built (2026-11-26)

Implemented in `src/audio/fx_catmap.{h,cpp}` (`fr::CatmapEffect`), checked in the offline lab on the device (`scripts/lab.sh`) and with a separate harness for the design's offline tests, reviewed independently, fixed after review (the numbers below are for the fixed version). Not heard yet: everything below was judged from numbers, spectrograms and pictures.

- Controls: MIX, TWIST; defaults 0.60, 0.00 (lab: `-DLAB_DEF_AMOUNT=0.6 -DLAB_DEF_AUX=0`).
- Lab: CHECK PASSED: 0 failed, 0 warnings. Bypass difference 0. 25 settings finite with peak 0.97 (input peak about 0.6). Tails at amount 1 fall below -80 dB at 19.2 s (aux 0), 19.3 s (aux 0.5) and 19.3 s (aux 1), with the input stopping at 3 s: the dream runs from 3.35 s to about 19.3 s and ends in exact silence. Controls jumping every block with 16..215-sample blocks stay finite and bounded. Scope picture valid (grid 30 x 12, 120-124 points). No compiler warnings from the two files.
- Tour (lab render, defaults MIX 0.6 TWIST 0): given settings -13.0 dB RMS (peak 0.97), amount sweep -11.8 dB (peak 1.10), aux sweep -12.4 dB (peak 0.84), tail -25.0 dB (peak 0.23; this is the dream at MIX 0.6 from 12.35 s), above -80 dB until 28.22 s with the input stopped at 12 s, then exact silence; DC within 0.0002. The spectrogram shows the frozen window's notes and gaps re-cut into a new rhythm for 16 s.
- Harness (on the device, `~/fragments-lab/catmap-harness`; the class opened with `#define private public`):
  1. Click train, TWIST 0, MIX 1: from 1.45 s on, the output minus the input equals the input 64000 samples earlier, bit for bit (200472 samples, 193 echoed clicks, 0 differ) with 256-, 16..215- and 1..300-sample blocks. Nothing is added before the first window is complete; its first 128 samples fade in.
  2. TWIST 0.5: 3 windows (192000 samples, crossfades included) equal the reversed-slice-order prediction exactly; by correlation the output slices play input slices 24 23 ... 1 0 (rank correlation -1.00).
  3. DREAM, k0 = 0, 3, 6, 9: the dream starts 0.500 s after the fall. Pass 10 equals 0.93^10 (1 - u) x pass 0 to within 1.9e-6 (pass peak 0.79) everywhere except the first 128 samples (pass 0 crossfades from the echo, pass 10 from pass 9). Passes 1..9 are pass 0's slices permuted as predicted (error 4.5e-6). Exact silence after the 11th pass (19.49 s for a fall at 3.03 s).
  4. Clicks at slice joins: a 0.5 sine (55, 220, 1000 Hz) through all ten TWIST positions, the wet high-passed (4th order, 4 kHz; 8 kHz for the 1 kHz sine): echo joins -86.0, -86.4 and -79.9 dBFS, dream joins (entry, passes, final fade) -86.0, -86.6 and -79.9 dBFS (the input's own floor through the same filter: -149, -108 and -82 dBFS).
  5. A note 2.8 s into a dream, after it stopped recording (gate, gate + note_start(), or note_start() alone): the wet falls to exactly 0 within 50.0 ms of the note's block, and the echo returns 1.50 s after the note with the new phrase (a fresh window, on a grid that starts at the end of the fade); with no new input it stays silent. A note 0.2 s into a dream: the echo is heard again right after the fade, and from then on the wet equals the input one window earlier to 6e-8 (float rounding of dry + wet).
  6. Block-size independence (phrase, release, dream; the host cuts blocks at gate changes, as the sequencer does): with constant controls the largest difference to 256-sample blocks is 3.0e-6 (16..215), 3.6e-6 (1..300), 2.3e-5 (single frames), wet peak 0.55; the dream starts on the same sample. With MIX swept and TWIST stepped: 6e-4, 4e-4 and 6.1e-3, which is the host sampling the controls once per block.
  7. Fuzz (120 s: random MIX/TWIST including NaN and +-Inf, gates with rests of 0.9 s, note_start(), reset(), blocks of 1..300, 1 % of blocks with NaN/Inf/-1e30 input; 2 dreams): no non-finite output; garbage input is clamped to +-64 (largest output 75.4: a clamped dry sample plus an echo).
  8. The lab's source and gate with the synth's sleep rule: MIX 1 TWIST 0: dream 3.35-19.32 s, pass RMS -13.4, -14.2, ... -19.2 dB (-0.64 dB per pass), pass 10 -23.9 dB (fading), below -80 dB from 19.24 s, the synth would sleep at 27.24 s. A 60 ms blip after 3 s of silence and a phrase peaking at -50 dBFS do not dream. A phrase with a 1.5 s release dreams from 0.51 s after the fall.
  9. After review: the refractory period (a breath 0.1 s longer than the threshold starts a dream that the next note cuts; a 0.3 s note; a long rest: the second dream begins 1.100 s after the last fall, exactly 1.500 s after the first one began); a held note starting at a reset dreams exactly as without one (0.3 s: neither, 0.5-1.3 s: both); the picture is published in blocks 5, 11, 17, 23 after a reset.
- CPU (lab bench, median): 0.28 % (0.28 % in all three cases; 95th percentile 0.59-0.60 %; worst block 0.8-4.5 %). Before review it was 0.38 % without the read prefetch; the design estimated 0.4 %.

- **MIX** (amount): the level of the echo and of the dream, MIX^2 (smoothed over 20 ms), added to the untouched dry signal: 0.6 (default) = 0.36 (-8.9 dB), 1 = the window at full level. Below 0.002 nothing is read and the input passes bit for bit, but recording goes on, so the echo is ready when MIX comes up. Everything is recorded all the time (2.97 s ring), the dry signal only: there is no feedback, the output is the dry plus at most 1x a recorded sample.
- **TWIST** (aux): the cat-map iterate k = round(10 TWIST), clamped to 9, with a little hysteresis: k = 0 only below 0.05, k = 5 for 0.45..0.55, k = 9 from 0.85 to 1. reset() forgets the last choice, so every restart takes the same k for the same TWIST. FX page 3 names k (ECHO, MAP 1..9, REVERSED) by the same rule, applied to the iterate the effect publishes (see "After the merge: the TWIST readout" below). It changes only at a slice boundary, through the crossfade. While you play, the echo replays the last completed 1.45 s window one window later with its 25 slices (58 ms each) in the order of iterate k: 0 = a straight 1.45 s echo (sample for sample), 0.5 = the slices in reverse order (each slice still plays forwards), every other position one of eight scrambles with zero rank correlation to the original order. TWIST is also where the dream starts, and a dream in progress ignores it.
- **gate**: 0.5 s after the gate falls (the lab's 0.15 s gaps between notes and the sequencer's usual rests never reach it), the window that ends 0.15 s after the fall is frozen and dreams: 11 passes over iterates k0, k0+1, ... k0+10 (mod 10), one window each, the level falling smoothly by 0.63 dB per pass, the eleventh pass (iterate k0 again: the first pass, sample for sample) fading linearly to exact silence: 16.0 s. The passes run through all ten iterates, so with TWIST 0 the dream is: the phrase, four scrambles, the phrase in reversed slice order (pass 5), four scrambles, the phrase again, fading out. A dream needs a fully recorded window with a peak of at least -50 dBFS and 8 of its 25 slices above -60 dBFS; a lone blip or a whisper does not dream. After a reset() the window before it counts as recorded silence, so the first gesture after a wake-up dreams like any other. No dream begins within 1.5 s of the last one's start: a decision that falls inside that time waits, if the rest goes on. Recording goes on through the first 1.1 s of a dream. Any note (the gate, or note_start() on its own) fades a dream out in 50 ms. If that happens within the first 1.1 s, the echo goes on right after the fade, from the gapless recording; after a longer dream it waits for a fresh window (1.5 s). After a dream that ran to the end the effect is silent until the next note. A held gate (HOLD: LATCH, DRONE) never lets it dream; the echo then runs on its own.
- **Picture**: on the left, the permutation as 25 dots (x = output slice, y = the source slice it plays; the diagonal at k = 0, the anti-diagonal at 5, sheared lattices otherwise) in a square box with corner marks, the slice now playing ringed. On the right, the 25 slices as a 5 x 5 mosaic in playing order (row by row), each block shaded by the time it comes from (a gradient at k = 0, inverted at 5, scrambled otherwise), the slice now playing lit. Under the mosaic, the ten iterates as a row of cells, the one in use lit; in a dream the ones already visited glow, so the row fills up pass by pass and the lit cell comes back to where it started. While nothing plays (the first window after a reset, a muted echo, after a dream, MIX 0) the mosaic is dimmed and nothing is lit. Heat map 30 x 12 (square cells on the pad), 124 points, published 30 times a second.

### Differences from the design above

1. **Crossfade shape.** The slice crossfade is 6t^5 - 15t^4 + 10t^3 over the same 128 samples instead of the linear t = o/128. On a 0.5 sine (55/220/1000 Hz, all ten TWIST positions) the high-passed wet at the joins measured -48.7 dBFS with the linear ramp, failing the design's own -60 dB test; smoothstep gave -71.5 dBFS, this shape -79.9 to -86.4 dBFS. The weights still sum to 1 (c + (s - c) t), so TWIST 0 remains an exact copy.
2. **Dream continuations are not wrapped.** The design wraps the crossfade continuation inside the frozen window (after source slice 24 the continuation reads slice 0). That is a hard jump from the window's end back to its start: -11.3 dBFS (220 Hz), -13.7 dBFS (55 Hz) and -25.6 dBFS (1 kHz) clicks in every pass, with any crossfade shape. The continuation is now always the true one, prev + 2560: after slice 24 it reads the first 128 of the 6615 samples recorded between the window's end and the dream's start, which nothing overwrites during a dream (dream joins now -79.9 to -86.4 dBFS, the same as echo joins). Pass 10 still equals pass 0.
3. **The write counter stops when recording stops.** The ring holds a gapless recording; positions are counted in recorded samples. After review, a dream also keeps recording for as long as the writes cannot reach its frozen window: 1.1 s, with room kept back for a cancel's 50 ms of writes. A dream ended within that time leaves the recording gapless, and the echo goes on at once on a new window grid. After a longer dream the echo stays muted until a whole fresh window exists, as designed. See "Polish after review", defect 1.
4. **The pass gain falls continuously.** It falls linearly from 0.93^p to 0.93^(p+1) across pass p, instead of a x0.93 step at the pass boundary. A step lands on the crossfade's continuation (7 % of the level at once, a click). Measured: -0.64 dB per pass (pass RMS -13.4 -> -19.2 dB over passes 0..9), and pass 10 = 0.93^10 (1 - u) x pass 0 to 1.8e-6.
5. **Dream entry.** The decision falls exactly 0.5 s after the fall (see 13), sample-accurate inside a block rather than at the next block, or at the end of the refractory period (see 14). The entry then waits until the echo is past a slice crossfade (at most 128 samples, 2.9 ms), and the dream's first slice crossfades out of the echo's stream (or fades in from silence when the echo was muted). The design set j = o = 0 directly, which would cut the echo mid-slice.
6. **Dream conditions.** They are computed on the frozen window itself, from per-256-sample peaks kept for the whole ring, instead of on the last echo window's |l| + |r| peak. The conditions: the window was fully recorded since the last reset or the last gap in recording (after a reset, the blanked window before it counts as recorded silence), its peak (max of |l|, |r|) is at least 0.003 (-50 dBFS), and at least 8 of its 25 slices peak at 0.001 (-60 dBFS) or more. Measured: a 60 ms blip after 3 s of silence and a phrase peaking near -50 dBFS do not dream; the lab's phrase does.
7. **TWIST quantisation.** k = round(10 TWIST), clamped to 9, with +-0.1 hysteresis, instead of floor(10 TWIST). 0.5 then sits in the middle of k = 5's range (0.45..0.55) instead of on its lower edge, where 0.4999 gives k = 4. 0 is still the straight echo. The end ranges are uneven: k = 0 covers only 0..0.05, and k = 9 covers 0.85..1, because round gives 10 above 0.95 and that is clamped to 9.
8. **MIX smoothing** is exponential per block (20 ms) with a linear ramp inside the block, rather than per sample. With constant controls the output matches across 256, 16..215, 1..300 and single-frame blocks to within 2.3e-5.
9. **After a dream.** As designed, a dream that ran to the end leaves the effect silent until the next note. The design did not say when the echo returns: at the next window boundary once a fresh window exists. After a dream that a note ends: at once after the 50 ms fade if the dream was still recording, else 1.5 s later (defect 1). note_start() on its own also ends a dream (the lab never calls it; the harness tests both paths).
10. **Garbage input is never recorded.** A block containing a NaN, an Inf or |x| >= 64 is clamped in place (NaN -> 0, others to +-64), so the dry signal after CATMAP is clamped too. Sane input is never touched (the bypass difference is 0).
11. **Ring format.** Float, L/R interleaved (1 MB, calloc'd and memset in init so that no page faults hit the audio thread), not int16. The bench median is 0.28 % (0.38 % before the read prefetch was added after review), so halving the cache misses was not needed, and the TWIST 0 echo stays bit-exact.
12. **The picture exists.** The design assumed effects have no ScopeData; they do. It shows the design's dots and 5 x 5 blocks side by side, plus the row of iterates (see above).
13. **Threshold 0.5 s instead of 0.3 s** (after review). The sequencer leaves 0.32 s gaps between notes three or four sixteenths apart at 100 BPM. With 0.3 s, GENERATE at its default settings made about 22 dream fills a minute shorter than 0.3 s. With 0.5 s it makes 3.1 fills a minute, and the echo is heard 99.1 % of the time. See "Polish after review" for the table.
14. **Refractory period** (after review, new): no dream begins within 1.5 s of the last one's start. A decision that falls inside that time waits instead of being dropped, so a real stop right after a fill still dreams.

### Review

Approved with defects: one major (behavioural), one minor, and three wrong statements in this section. The DSP itself checked out exhaustively. The reviewer instrumented every ring write and every weighted ring read against a 64-bit shadow of what was recorded where: 0 violations over hundreds of millions of reads, including 1275 resets at awkward moments and the crossing of w_ = 2^32. They rebuilt the permutations independently and found:
- the click train exact at TWIST 0 and 0.5;
- the dream within 7.1e-6 of a reference model;
- the cancel fade exact;
- the ring's pages committed in init;
- block-size differences within 5.4e-6;
- slice joins at -76..-86 dBFS above 4 kHz.

Major: every pause of 0.3 s or more muted the echo for 1.5-2.9 s. Three things combined: a dream stopped recording at once, a note reset the ring's freshness, and the echo kept the dream's slice grid. At MIX 0.6 the echo was heard:
- 65/41/24 % of the time in touch playing with 15/30/50 % long pauses;
- 0.0-0.1 % in GENERATE-like loops at 120 BPM with rests of 3-6 steps (it never came back between fills);
- 39 % at 100 BPM.

The reviewer prototyped and verified a fix (keep recording at the start of a dream, reset the freshness only after a dream that really stopped recording, restart the echo's grid when a cancel ends). They asked for a refractory period against the more frequent fills this allows, and for a decision on the 0.3 s threshold from harness numbers.

Minor: after every reset() (every wake from sleep, every time the chain is switched on), a gesture shorter than about 1.35 s could not dream; without a reset, a 0.3 s note does.

Polish: "shorter than about 1.6 s" should have been about 1.35 s. "0.95..1 is k = 9" was wrong. The echo's return time after a cancel ("2.80 s") depended on the slice grid.

### Polish after review

- **Defect 1 (major): every pause of 0.3 s or more muted the echo.** I took the reviewer's fix, read and rewritten in my own code, and added a refractory period and a later threshold.
  - **Recording during a dream.** A dream keeps recording from its entry for as long as the writes cannot reach its frozen window: `rec_left_ = room - 2205 - 512`, which is 48920 frames (1.11 s) with the 0.5 s threshold. The 2205 frames are a cancel's writes; room for them is always kept back. A dream that a note ends within that time leaves a gapless recording, and `fresh_` is untouched. Only a dream that really stopped recording (`rec_gap_`) clears it, when recording resumes (at the cancel, or at the natural end).
  - **The echo after a cancel.** When a cancel's 50 ms fade ends, the echo starts a new window grid (`j_ = o_ = 0`, `base_ = w_ - kWindow`). If the last window is fresh, it plays at once, fading in through the slice crossfade from silence (`cw_ = 0`); otherwise it plays after one fresh window.
  - **Refractory period (new).** No dream begins within 1.5 s of the last one's start. A decision that falls inside that time waits, if the rest goes on, so a real stop right after a fill still dreams. The window is still the one that ends 0.15 s after that fall. A guard refuses a window that could no longer be frozen safely; with these constants it never fires.
  - **Threshold 0.5 s instead of the design's 0.3 s.** The real sequencer's gate leaves gaps of 0.32 s between notes three or four sixteenths apart at 100 BPM. With 0.3 s these became dream fills of a few milliseconds.
  - **Numbers.** From my scenario harness on the device, MIX 0.6. It runs the reviewer's touch and loop models, plus a model of the real GENERATE: `core/phrase.cpp`'s rhythm generator at the default settings, 6 seeds, and the sequencer's gate timing. Each cell is echo heard (% of the time) / dreams per minute, with those shorter than 0.3 s in brackets:

| | touch, 15 / 30 / 50 % long pauses | loop 120 BPM, rests <= 3 steps | GENERATE 80 BPM | GENERATE 100 BPM (default) | GENERATE 120 BPM |
|---|---|---|---|---|---|
| as reviewed | 65.2 / 40.5 / 24.2 | 0.0 / 29.5 | 3.3 / 20.0 (14.8) | 0.0 / 25.0 (21.6) | 50.0 / 14.9 (14.8) |
| fix only, 0.3 s | 89.6 / 79.3 / 71.6 | 55.1 / 59.0 | 86.1 / 34.9 (19.8) | 89.5 / 43.7 (40.3) | 94.0 / 22.5 (22.4) |
| fix + 1.5 s refractory, 0.3 s | 89.9 / 80.5 / 74.4 | 80.8 / 29.5 | 88.2 / 32.5 (22.2) | 93.2 / 25.1 (21.9) | 96.5 / 15.0 (15.0) |
| fix + refractory, 0.4 s | 91.3 / 83.2 / 78.0 | 85.7 / 29.5 | 94.3 / 12.6 (10.0) | 96.7 / 12.6 (12.5) | 99.0 / 3.8 (3.7) |
| fix + refractory, 0.5 s (as built) | 92.7 / 86.2 / 81.3 | 90.8 / 29.5 | 96.5 / 12.6 (10.0) | 99.1 / 3.1 (3.1) | 99.6 / 3.8 (3.7) |

  - **When the echo returns.** For a note 0.2 or 1.0 s into a dream, the echo is heard again 0.06 s after the note; as reviewed it took 2.70 and 1.90 s. For a note 3.0 s in, after recording had stopped, it takes 1.50 s; as reviewed it was 1.5-2.9 s, depending on the grid.
  - **Verification.** I adapted the reviewer's instrumented harness to the new rules: the shadow counts the post-reset blank as recorded, and the pending test aims at the new threshold. On the final code, all of it passes:
    - permutations identical to the independent reference;
    - click trains bit-exact at TWIST 0 and 0.5;
    - the dream within 5.2e-6 (passes 0-9) and 7.9e-6 (pass 10) of the reference model;
    - after a cancelled long dream the wet is exactly 0 until the echo returns 1.501 s after the note; after a short dream it returns 0.051 s after the note;
    - resets at six awkward moments, each with an exact bypass afterwards;
    - fuzz 3 x 300 s (716 resets, 78 dreams, including the 2^32 crossing) and 2 x 300 s with dreams running to pass 10: 0 ring violations.

    Reads go at most 128355 samples behind the write head, plus up to 2205 more during a cancel's fade (128662 seen), so writes always stay at least 512 samples clear of a frozen window. My own harness passes too.
- **Defect 2 (minor): after reset() a gesture shorter than about 1.35 s could not dream.** reset() stays cheap: it sets a counter and zeroes the 251 level entries of the last window. `process()` then blanks the 64128 frames before the reset point at 8 frames per processed sample. That takes 0.18 s at any block size (16 KB per 256-frame block) and ends long before the first possible decision, 0.5 s after a fall. From then on those frames count as recorded silence (`fresh_ += kBlank`). init() credits them at once, since its ring is zero already.
  - Held note starting at a reset, as reviewed: 0.3-1.3 s no dream, 1.4 s dreams (without a reset: from 0.3 s).
  - After the fix: 0.3-1.4 s dream, both with and without a reset; 0.1-0.2 s do not, either way.
  - My harness gives the same answer with and without a reset for five gesture lengths.
- **Defect 3 (polish, this section):**
  - "0.95..1 is k = 9" was wrong. k = round(10 TWIST), clamped to 9: k = 0 covers only 0..0.05, and k = 9 covers 0.85..1. The integrated UI names k (ECHO, MAP 1..9, REVERSED) instead of a percentage; since the fix below it applies the effect's rule to the iterate the effect publishes.
  - "Shorter than about 1.6 s" (that was the time from reset to decision, not the phrase length) is gone with defect 2.
  - "2.80 s later" depended on the slice grid; the numbers above replace it.
  - I also noted that a held gate (HOLD: LATCH, DRONE) never lets CATMAP dream.
- **Integrator request (from XRUN's review): picture phase.** The picture counter now starts a quarter period after reset(); ZENO uses a half, XRUN three quarters. After the synth resets every effect at once, CATMAP builds its picture in 256-frame blocks 5, 11, 17, 23 (harness), RUIN and SWARM in 6, 12, 18, 24.
- **Reviewer's note, applied: read prefetch.** One PLD per 64-byte line, 48 frames ahead, on the slice and on the crossfade continuation; no write prefetch. Lab bench median 0.38 % -> 0.28 % in all three cases.

### After the merge: the TWIST readout (2026-11-27)

A review of the merged tree found two faults in how TWIST was named and restarted:

- FX page 3's readout rounded 10 TWIST, but the effect moves to another iterate only when |10 TWIST - k| > 0.6. So at every boundary, on the side of approach, the label named the next map 2-3 px (of the slider's 224) before the effect took it. Sliding up from MAP 4, px 101-103 (TWIST 0.451-0.460) read REVERSED while MAP 4 played, and a finger stopped there kept hearing MAP 4.
- reset() kept kq_set_. After a wake from sleep, the chain switched on or a tail running out, the hysteresis still counted from the old k, so the same stored TWIST could start another map than after an app start.

The fix:

- The effect publishes kq_ (the iterate TWIST has chosen, played from the next slice boundary) through a relaxed `std::atomic<int>` whenever it quantises TWIST. The UI reads it as `Synth::catmap_iterate()`, like XRUN's `stall_count()`.
- reset() clears kq_set_ and publishes -1. The next block takes round(10 TWIST), clamped to 9, with no history.
- The readout shows the published k, unless there is none or |10 TWIST - k| > 0.6; then it shows what the effect takes at its next block, min(round(10 TWIST), 9), with the same float expressions as the effect. The UI reads the value every frame and redraws page 3 when it changes, so a reset, or a choice the effect makes after the finger has stopped, shows at once.

Measured, before -> after:

- Float32 replay of both rules (the slider as widgets.cpp maps a touch, one block per pixel). A full sweep: wrong labels 21 up and 20 down of 225 positions -> 0 and 0. Every end pixel approached from below and from above by a fresh effect: 21 and 20 -> 0 and 0. A restart at every pixel after both approaches: 41 of 450 start another map than a fresh effect -> 0. A random walk (10 x 20000 UI frames with jumps, resets and 0-3 blocks per frame): wrong labels drawn 10439 of 200000 -> 0, at rest 7494 of 143005 -> 0.
- Device harness (`~/fragments-lab/fix-catmap-h`): the real effect, before and after, run with flush-to-zero as on the audio thread, and the readout as touch_mode.cpp computes it. Sweep 21 / 20 -> 0 / 0. End pixels 21 / 20 -> 0 / 0. Restarts, the map identified from the output (a position-coded input at MIX 1, the second window after the reset): 41 of 450 played another map than a fresh effect, with the label wrong in 41 -> 0 and 0. Random walk (200000 UI frames, 10082 resets): 7387 of 142592 labels wrong -> 0. The published value equalled kq_ after every block.
- Lab check: CHECK PASSED, 0 failed, 0 warnings, the same numbers as before. The tour render (MIX 0.6, TWIST 0) is bit-identical before and after: only a restart with TWIST resting in a hysteresis band plays differently.
- Whole-instrument build (`~/fragments-lab/fix-catmap`): no warnings; `--selftest` passes (79 PASS, 0 FAIL).

### Known issues

- Not heard yet. MIX 0.6 / TWIST 0 as defaults, the -0.63 dB per pass, the linear final fade, the dream thresholds, the 0.5 s threshold and the 1.5 s refractory period were chosen from numbers only.
- Rests of more than 0.5 s between sequenced notes (GENERATE at slow tempi or low density, any sequence with long rests) still start dreams that the next note ends within 50 ms ('dream fills'), at most one every 1.5 s. Model of the real GENERATE: 3.1 fills a minute at 100 BPM and 12.6 at 80 BPM (density 0.55), most shorter than 0.3 s. The echo goes on right after each fill. The interface has no sequencer-running flag to suppress them.
- The echo needs one full window after every reset(), so it starts 1.45 s after the chain is switched on or the synth wakes from sleep (dreams do not wait: the window before a reset counts as silence). After a dream that stopped recording (one that ran longer than 1.1 s), the next dream again needs a fully recorded window: a phrase that starts during or right after such a dream dreams only if it lasts about 1.35 s. This keeps the old phrase out of the new window, as the design's freshness rule intends.
- During a dream's first 1.1 s the ring records the input as usual. A second dream's window can therefore include what was played while the first one began, though never the dream's own output (nothing wet is ever recorded).
- A dream at low MIX from a quiet window can sink below the synth's sleep threshold (1e-4) before its 16 s are over. The synth then sleeps after 8 s and reset() cuts the dream, at a level below -80 dB.
- A dream ignores TWIST changes (it runs from the iterate it started on) and keeps running at MIX 0 if MIX is pulled down during it. Both are as designed.
- With MIX swept continuously, block sizes change the output by up to 1 % (single-frame blocks) because the host samples the controls once per block; with 16..215-frame blocks the difference is 0.1 %.
- The picture's row of iterates lights the one in use, which follows TWIST's choice at the next slice boundary (up to 58 ms later); the readout names the choice at once. After a restart that takes another k, that is one picture (33 ms) with the old one lit, during the first slice, which is silent (harness).
