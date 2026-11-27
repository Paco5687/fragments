# BITROT (engine)

Design proposal (lens: chip-native), prototyped by its designer in Python before being proposed.

**The voice is one 32-byte page of the PocketCHIP's MLC NAND: a chiptune wave stored as charge in 128 two-bit cells. The charge leaks, is disturbed by being read (faster at high notes) and flickers, and an ECC scrubber periodically repairs the page. When the damage is beyond correction, the scrubber keeps the damage as the new truth. Your finger moves the read voltage through the rot.**

## Why it is unusual

Closest relatives: Basinski's Disintegration Loops (tape shedding as it plays), Konami SCC and Game Boy wave RAM (32-sample wavetables), wavetable synths with 'bit' or 'decay' modulation, data-corruption and bitcrusher plug-ins, circuit-bent toys. None of them models the physics of the storage medium:
- MLC Gray-coded levels (L0 = 11 erased, L1 = 10, L2 = 00, L3 = 01), so one level of drift flips exactly one bit
- retention leakage proportional to stored charge
- read disturb proportional to how often the page is read, which here is the pitch
- random-telegraph-noise flicker
- shiftable read reference voltages (the read-retry trick)
- BCH-style ECC with a hard correction limit
- a data randomizer, as in the sunxi NAND driver that made the CHIP's MLC usable, which keeps the rot uniform

The result is a wavetable that ages, heals and evolves by natural selection: a mutation is kept only when the damage outran the repair, so the timbre has a life cycle.

It is CHIP-native to the bone: this device's flash really decays and the kernel logs its bit-flips and scrubs; the 32-step wave is the PICO-8/SCC heritage; and when a page dies it is remapped to one of eight PICO-8-inspired spare pages.

## Algorithm

Reference prototype: scratchpad/proto/chipnative/bitrot.py, with test_bitrot.py.

STATE
- float v[128]: cell charge in level units (L0 = 0 .. L3 = 3)
- float leak[128] = exp(0.8*N(0,1)): fixed at init from a seeded LCG; the page's personality
- float rtn_amp[128]: about 10 % of cells get 0.06-0.20, the rest 0; int8 rtn_sign[128]
- uint8 golden[32] (what ECC believes is true), page[32] (current read), prbs[32] (randomizer bytes of the current write)
- uint32 seed (the write counter)
- uint8 spare (0..7) and const int8 kFactory[8][32]: triangle, tilted saw, saw, square, 25 % pulse, organ (triangle + octave triangle), phaser-like (sine + saw), 7-bit-LFSR periodic noise
- float tab[32], tab_prev[32]; uint32 phase; float scrub_t, wear; Lcg rng
- Gray tables: kLevelToBits = {3,2,0,1}, kBitsToLevel = {2,3,1,0}

program(data)
- seed++; prbs = 32 bytes of xorshift32 seeded with seed*2654435761 + 0x9E3779B9.
- Each byte k uses cells 4k..4k+3, holding bits 7-6, 5-4, 3-2 and 1-0: bits = ((data[k] ^ prbs[k]) >> (6-2c)) & 3; v[4k+c] = kBitsToLevel[bits] + 0.07*gauss (sum of 4 uniforms).
- wear += 1.

read(delta)
- ve = v + rtn_amp*rtn_sign
- L = clamp((int)(ve - delta + 1.5) - 1, 0, 3). The thresholds are 0.5+delta, 1.5+delta and 2.5+delta; the argument is always positive, so truncation is floor.
- page[k] = (OR over c of kLevelToBits[L] << (6-2c)) ^ prbs[k]

PER BLOCK
1. On trigger: program(golden). Every note is a fresh write.
2. Physics, with dt = n/rate:
   lambda = 0 if ROT < 0.02, else 1.5*10^(-3.5*(1-ROT)) per second
   dis = 0.25*f/440; wearf = 1 + min(1.5, wear/4000)
   for each cell (NEON, 4 cells per op): v += lambda*dt*[dis*max(0, 1.2-v) - 0.35*leak_i*wearf*(v+0.6)]; v = max(v, -0.6)
   Leakage pulls charge toward erased; read disturb lifts low cells, more at high pitch. Low notes fade toward erasure, high notes fizz.
3. RTN: each of the ~13 RTN cells flips sign when rng.next() < 0.03*2^32 (an integer compare; about 3.4 Hz flicker).
4. Scrubber, driven by C (SCRUB):
   - C >= 0.97: FORMAT. golden = kFactory[spare]; program() whenever page != golden.
   - 0.03 < C < 0.97: interval = 4 s*64^(-(C-0.03)/0.94), from 4 s down to 62 ms. When it expires: e = popcount(read(0) ^ golden).
     e = 0: nothing.
     e <= 10 (ECC t = 10): program(golden). 'Fixable bit-flip, scrubbed.'
     e > 10 and the read page's AC RMS < 0.08: dead block. spare = (spare+1) & 7; golden = kFactory[spare]; wear = 0. 'Remapped to spare.'
     e > 10 otherwise: golden = read(0). 'Uncorrectable, kept': a mutation.
     After the e > 10 cases, program(golden).
   - C <= 0.03: never scrubbed.
5. Table:
   - page = read(delta) with delta = 0.65*(2*READ - 1); s_k = (int8)page[k]/128.
   - Mip: steps = 32 >> m, using the smallest m with steps*inc1/2^32 <= 0.5; average groups of 2^m.
   - Remove the mean; gain = min(4, 0.45/rms, 0.95/peak); tab = (s - mean)*gain. Normalising after the mip keeps high notes at full level.
   - Rebuild tab_prev from the previous page at the same mip level and crossfade per sample. Every flip, scrub or READ move lands as a 5.8 ms crossfade, so nothing clicks.

PER SAMPLE: polyBLEP-corrected zero-order hold. The steps stay steps but are band-limited.
  inc += dinc; phase += inc; idx = phase >> (32 - log2(steps)); pos = phase & (step_len - 1); x += 1/n
  cur = tp[idx] + (tn[idx] - tp[idx])*x
  if (pos < inc):                 a step happened during this sample
      t = pos*inv_inc; out = cur - 0.5*(cur - val(idx-1))*(1-t)^2
  else if (step_len - pos <= inc): a step arrives before the next sample
      t = (pos - step_len)*inv_inc; out = cur + 0.5*(val(idx+1) - cur)*(1+t)^2
  else: out = cur
  Both tests are integer compares; inv_inc = 1/inc is computed once per block.

reset() keeps golden and the cells: the page is non-volatile. has_side() is false.

Optional hook to keep accidents: expose golden[32] as 64 hex characters so presets and take .meta files can store and reload a grown page.

## Controls

A READ (0..1, linear: read-reference offset delta = -0.65 .. +0.65 levels; the centre is the nominal read).
- Near the centre nothing changes. On a fresh page there are 0 bit errors anywhere between 0.30 and 0.65.
- Moving out, the dotted threshold lines slide into the clouds of cells and bits flip one by one: a stepped glitch-morph (7 errors at 0.2, about 90-100 of 256 at either edge).
- On a rotted page the clean spot moves down. Sliding down performs read-retry and heals the sound: you chase the original wave through the rot.

B ROT (0..1, exponential time compression).
- 0: the physics is frozen.
- 0.5: about 20 bit errors after ~11 s.
- 0.8: about 21 errors after 1 s and 80-90 by 3 s.
- 1: notes crumble within about half a second.
- What you hear is how fast time passes for the flash: from a stable chip voice, through a slow fizz creeping into each held note, to every note crumbling like a digital decay envelope. Each note re-writes the page, so a melody re-crumbles note by note.

C SCRUB (0..1).
- 0: no ECC. Free rot all the way to noise or erasure.
- 0.03-0.97: scrub interval from 4 s down to 62 ms. Slow scrubs are audible snap-backs to the clean wave; fast scrubs become a shimmering flutter between rotted and clean.
- Top 3 %: FORMAT to the factory page (pristine).
- Where the scrub is slightly too slow for the rot, the repair fails, the damaged wave is kept and the timbre takes a permanent step. Prototype: ROT 0.9 with SCRUB 0.35 gave a new wave about every second (61 mutations in 60 s); ROT 0.85 with SCRUB 0.6 gave 184 clean repairs and no mutations. Gentle evolution lives at the boundary between the two.

## Picture

The pad becomes a NAND threshold-voltage diagram you can play.
- pts, not joined, 248 points: the 128 cells as dots, x = (i+0.5)/128, y = (v_eff+0.6)/4.2, forming four horizontal bands of charge (L0..L3). Plus the three read-reference lines as dotted rows (40 dots each) at y = (k - 0.5 + delta + 0.6)/4.2, sliding with READ. You watch charge sink out of the bands (leakage), creep up from the erased band (read disturb, faster on high notes), single dots flicker (RTN), and everything snap back to the band centres on each scrub.
- grid, 32x8: the page's bits. Column = sample, row = bit 7..0. A correct 1 is 0.5, a correct 0 is 0.06, a bit that differs from golden is 1.0. The rot lights up and a scrub wipes it dark.
- wave, 256 points (8 per step): the current 32-step waveform, so you see the chip wave mutate.

It is compelling because it is literally true: every bright pixel is a flipped bit you are hearing, and the dotted lines move under your finger.

## CPU budget

Same calibration as ROOM: about 18 cycles per float op, 35 per conversion, 3 per integer op, 10 per load; all per-sample tests are integer compares.

Per sample:
- integer phase, index and position: about 12
- crossfade and cur (3 flops, 2 loads): about 74
- two integer step tests: about 6
- BLEP branch (1 conversion, 6 flops, 2 loads, about 181). It is active on 2*steps*f/rate of samples: about 32 % at 220 Hz (about 58 on average) and up to every sample at the top of a mip band (181).
- store: about 5
- per sample: about 155 typical, about 278 worst

Per block, about 16k cycles (about 64 per sample):
- physics: 128 cells with NEON 4-wide, about 3k
- quantise and pack: 128 x ~65 = 8.3k
- table rebuild and normalise: about 4k
- scrub (popcount plus re-programming 128 cells, about 10k) at most every 62 ms: at most 4 per sample amortised

Scope at 30 fps: about 1,100 values, about 17 per sample.

Total: about 236 cycles typical (about 1.0 %), about 360 worst (1.6 %). A scalar physics loop instead of NEON adds about 80, giving about 1.9 % worst. Budget is 6 %. Memory is under 4 KB.

## Discovery

- Every held note is a new experiment. The same page rots differently at different pitches (read disturb) and in a different order every time (a fresh randomizer seed per write).
- The ratchet keeps survivors. After a few minutes of drone the instrument has grown waves nobody designed, and they persist across notes and silences (the page is non-volatile) until you FORMAT.
- Dead pages are remapped to the next spare, so a long session walks through the eight PICO-8-inspired families, each then mutating its own way.
- READ can rest on a knife-edge. Park it where a cluster of cells sits on a threshold and RTN makes those bits flicker: a living sizzle that exists only at that finger position.
- In GENERATE every step re-writes the page. ROT turns a phrase into a cascade of crumbling notes, and the SCRUB/ROT balance decides whether the phrase's timbre evolves over the loop.
- With the optional 64-character page saved in a preset or take sidecar, a grown wave becomes a keepable instrument.

Audition renders: scratchpad/proto/chipnative/bitrot_mutations.wav, bitrot_read_sweep.wav

## Risks and acceptance

- Aliasing: a 32-step wave is rich. polyBLEP on every step plus mip averaging (at most 0.5 steps per sample) measured, with Blackman-Harris analysis of the prototype: inharmonic energy -46 dB at 220 Hz, -36 dB at 880 Hz, -30 dB at 1.3-1.8 kHz, -27 dB at 2.6 kHz. That is on par with DRIFT's polyBLEP saws and fits a chip voice. If the top is too harsh: render at 2x with a 7-tap half-band decimator (about +150 cycles), or lower the mip threshold to 0.35.
- Pitch: the page is always exactly one period. The prototype measured 0.00 cents from 65 Hz to 2.6 kHz; rot changes timbre, never pitch.
- Level: RMS normalisation (max gain 4, peak cap 0.95) measured -13.5 dB at every pitch when pristine and -13.5 to -14.5 dB fully rotted. Normalising after the mip fixed a 10 dB drop at high notes seen in the first version. An erased page is remapped instead of being allowed to go silent.
- Clicks: tables crossfade every block. Scrub snaps are 5.8 ms crossfades; stretch them to 3 blocks if they feel too abrupt.
- Stagnation: without the randomizer, mutations drift toward low-charge 'fossil' pages and evolution stops (prototype: 2 mutations in 60 s). With it, evolution continues (61 in 60 s). Keep the randomizer.
- The timescale constants (the lambda range, disturb 0.25, leak 0.35, ECC t = 10, RTN 3 %) have not been tuned by ear. Start from these and tune by listening; seeded LCGs make every offline run reproducible.
- FORMAT at the top 3 % of SCRUB is a hidden threshold. Document it in the manual and show it (for example, the bit grid flashes clean).


## As built (2026-11-26)

Implemented in `src/audio/eng_bitrot.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently. Not heard yet: everything below comes from lab numbers, spectrograms and pictures.

- Controls: READ, ROT, SCRUB; defaults 0.50, 0.75, 0.40.
- Lab: CHECK PASSED: 0 failed, 0 warnings. The worst raw peak over the 189 extreme cases is 1.33 (the peak cap is 1.4). Macros jumping every block stay bounded. Block-size independence (each pass on a fresh engine, as the reviewer fixed the lab's test): rms 0.2283 with 256-sample blocks, 0.2284 with 16..215-sample blocks. The 60 s wandering test: rms 0.2383 in the first 5 s, 0.2352 in the last 5 s, dc -0.00000, no runaway. (All numbers in this list are after the polish below; before it the check gave the same except a wander of 0.2386 / 0.2360.) Reset in the middle of a note is safe; an empty memory ring is harmless (the engine does not read it). Scope valid: wave 256, points 248 (128 cells and 3 x 40 reference dots, not joined), grid 32x8. No compiler warnings with -Wall -Wextra on GCC 4.9.2. The scalar fallback (built with -mfpu=vfpv3-d16, no NEON) also compiles cleanly and gives the same page evolution bit for bit (error curves, scrub outcomes, READ sweep).
- Tour at the defaults: D3 -12.8 dB, A4 -12.9, sweep A (READ) -12.4, sweep B (ROT) -12.2, sweep C (SCRUB) -12.5, phrase -12.8, tail -28.5, whole render -12.9 dB; dc at most 0.0001; raw engine peak 1.343. The spectrogram shows the rot creeping into the held notes and the scrub snap-backs, the READ sweep glitching at both ends and clean between, a mutation kept from the top of the ROT sweep through the SCRUB sweep, and FORMAT bringing the organ wave back at 17.9 s.
- Pristine holds (ROT 0): level -12.8, -12.9, -13.0, -13.1, -13.3 dB at 220, 880, 1397, 1760, 2637 Hz; inharmonic (aliased) energy -45.4, -36.4, -31.1, -30.0, -26.6 dB (Blackman-Harris analysis). The prototype, analysed the same way: -45.9, -36.4, -31.2, -30.0, -26.7 dB, as the design says. A noise-like page (READ 0.05) at 880 Hz: -29.7 dB. At the top levels, after the polish: -13.5 dB at MIDI 108, -13.8 at MIDI 114 and -15.6 at MIDI 126, in tune (lab holds of the organ page).
- Scope: the cells sit in four bands with the three dotted references between them; the bands sag as the charge leaks and snap back at each scrub; wrong bits light up in the grid; a FORMAT or a remap flashes the whole grid (the erased page) and the new page's bits fade back in over about 0.15 s.
- CPU (lab bench, median, after the polish): 0.56 % (defaults, D3), 0.67 % (defaults, A5), 0.58 % (all macros at 1, D3: FORMAT while rotting at full speed), 0.50 % (all at 0, C2). 95th percentile 1.4-1.6 %. The bench's worst blocks (up to 90 %) were contention from other builders' processes: the reviewer, timing every block as the minimum of 5 runs, found the true worst block at 1.38-1.67 %, always one that publishes the picture.

- **READ**: Moves the three read reference voltages together, delta = -0.65 .. +0.65 levels (linear) around the nominal 0.5, 1.5 and 2.5. It changes only what you hear and see; the scrubber always reads at the nominal references. On a fresh page there are no bit errors anywhere from 0.30 to 0.70; then 2 of 256 at 0.25, 9 at 0.20, 61 at 0.10, 90 at 0, and 3 at 0.75, 10 at 0.80, 63 at 0.90, 99 at 1. Bits flip one by one as the dotted lines slide into the bands: a stepped glitch-morph. Leakage moves charge down, so on a rotted page the clean spot moves down too, and sliding down heals the sound (read-retry). Where a flickering cell sits on a reference, its bit toggles a few times a second.
- **ROT**: Time compression of the cell physics: lambda = 1.5 * 10^(-3.5 * (1 - ROT)) seconds of flash time per second, frozen below 0.02. Bit errors on a held note with no scrub: ROT 0.5: 1 at 3 s, 9 at 8 s, 18 at 11 s; ROT 0.75: 2 at 0.5 s, 9 at 1 s, 37 at 2 s; ROT 0.8: 7 at 0.5 s, 21 at 1 s, 82 at 3 s; ROT 1: 36 at 0.25 s, 69 at 0.5 s, 105 at 1 s. Leakage pulls the charge towards erased (each cell at its own fixed rate), read disturb lifts the low cells (faster at high notes), and every write wears the block (leakage x1 rising to x2.5 over 6000 writes). Every note rewrites the page, so a melody re-crumbles note by note.
- **SCRUB**: Never scrubbed at 0.03 and below. From there to 0.97, an ECC pass every 4 s down to 62 ms (exponential) at the nominal references. 10 bit errors or fewer are corrected and the page rewritten (a snap-back); more are uncorrectable and the damaged page becomes the new truth (a mutation), unless the block is dead: its page reads as erased, or it has had 3000 writes. A dead block is remapped to the next of the eight factory pages (organ, phaser, periodic noise, triangle, tilted saw, saw, square, 25 % pulse, round and round; a fresh chip starts on the organ) with its wear back at 0. The top 3 % is FORMAT: the page goes back to the current factory wave and is kept pristine (rewritten at its first bit error); the bit grid flashes on the way in.

### Timescale constants, tuned by the lab's numbers

The design's constants (lambda 1.5 * 10^(-3.5 * (1 - ROT)), disturb 0.25, leak 0.35, ECC t = 10, RTN 3 % per 256 samples, program spread 0.07) are unchanged: on the device the C++ engine reproduces every number the design quotes, so there was nothing to correct. A lab-only harness (not in the repository) drove the engine on the device and read its page:
- Bit errors, held, no scrub, MIDI 57: ROT 0.5: 18 after 11 s (design: about 20). ROT 0.8: 21 after 1 s, 82 at 3 s (design: about 21, and 80-90 by 3 s). ROT 1: 69 at 0.5 s (design: crumbles within about half a second). READ on a fresh page: 0 errors from 0.30 to 0.70, 9 at 0.2, 90 and 99 at the edges (design: 0 from 0.30 to 0.65, 7 at 0.2, 90-100 at the edges). Read disturb, ROT 0.8 after 3 s: 82 errors at MIDI 45 and 57, 90 at MIDI 93.
- Scrub outcomes, 60 s held at MIDI 57: ROT 0.9 / SCRUB 0.35: 61 mutations (design: 61). ROT 0.85 / SCRUB 0.6: 186 clean repairs and no mutation (design: 184 and none).
- The boundary over the plane (60 s at MIDI 57, mutations/repairs): SCRUB 0.3: ROT 0.70 1/48, 0.75 46/3. SCRUB 0.4: 0.75 0/77, 0.80 68/9. SCRUB 0.5: 0.75 4/108, 0.80 0/119, 0.85 95/24. SCRUB 0.6: 0.80 5/168, 0.85 0/186, 0.90 131/55. SCRUB 0.7: 0.85 2/265, 0.90 0/290, 0.95 185/105. SCRUB 0.8: 0.90 7/395, 1.0 265/187. Nothing mutates below ROT 0.6. The wall is sharp (about 0.05 of ROT from a mutation a minute to one at every pass), with a few rare mutations up to 0.1 below it.
- Wear moves the wall with time, and that is where the gentle evolution comes from. Held at MIDI 50, mutations per 90 s over 15 minutes: 0, 3, 6, 6, 14, 21, 24, 29, 36, 40 at the defaults (ROT 0.75 / SCRUB 0.4), and 2, 1, 3, 7, 9, 10, 12, 8, 18, 23 at ROT 0.7 / SCRUB 0.3. The defaults give 77 repairs and no mutation in the first minute at MIDI 38, 50, 62, 86 and 98: a rot-and-repair cycle of 0.78 s (about 5 bit errors before each pass) from the first note, with evolution arriving after a couple of minutes.
- Phrases (0.4 s notes, 60 s): ROT 0.75 / SCRUB 0.4: 26 repairs, no mutation (each note rewrites the page). ROT 0.85 / SCRUB 0.5: 66 repairs, 24 mutations (the phrase's timbre evolves over the loop). ROT 0.92 / SCRUB 0.5: 68 mutations (a noise-like page within seconds).

### Differences from the design above

1. The dead-block test. The design remaps an uncorrectable page whose AC RMS is below 0.08. With the randomizer that never happens: an erased page decodes to the inverse of the write's PRBS, which is noise at full level, not silence. A Python model of the prototype's physics (it reproduces the prototype's own numbers exactly: 21/60/82 errors, 61 mutations, 184 repairs) found 0 remaps in 36 settings x 120 s (ROT 0.8-1, SCRUB 0.04-0.3, MIDI 36-81). The scrubber now also retires a block whose raw page (before the randomizer comes off) reads as erased, at most 32 zero bits of 256 (the way the kernel's NAND layer recognises erased pages), or which has had 3000 writes (MLC endurance); the AC-RMS test stays. Results: MIDI 45, ROT 1, SCRUB 0.1: 94 remaps in 300 s (the voice walks through the factory pages, one per pass); MIDI 57: 10 remaps and 10 mutations in 60 s; MIDI 81: no remap and 40 mutations in 120 s (read disturb holds the erased cells up, so high notes fizz instead of dying, as the design describes). Worn out: ROT 0.85 / SCRUB 0.75 (about 5 writes a second) remapped after about 9.5 and 19 minutes. Without the wear-out a long session at moderate settings never reaches the spare pages.
2. Level: target RMS 0.5 and peak cap 1.4 instead of 0.45 and 0.95. The organ page (the first factory page, crest factor 2.42) hit the 0.95 cap, which held it at RMS 0.39: the tour sat at -14.0 to -15.0 dB per segment with a raw peak of 0.950. Now the segments are -12.2 to -12.9 dB with a raw peak of 1.343, and the worst raw peak in the check is 1.33.
3. The table morph. Instead of the per-block crossfade from tab_prev, the played wave (32 points) follows the page through a one-pole with a 3 ms time constant (k = 1 - exp(-n / (0.003 * rate))), and each block crossfades linearly from the last block's table to the new one. A flip, a scrub or a READ move is the same ~3 ms morph at any block size (rms 0.2283 vs 0.2284 above).
4. Mip level: the level goes up (fewer steps) exactly at half a step per sample, using the faster end of the block's pitch ramp, and comes back only when the finer level would be below 0.47, so vibrato on a boundary does not flip it. A block that changes level plays both tables at the finer level (the coarser one repeated), so the change is crossfaded too. The design rebuilds tab_prev at the new level, which would make the wave jump at the block boundary (up to half a step on a noisy page). A new note after a pause that never reached sleep (the synth sets the new pitch before the block but does not call reset(), so inc0 differs from the last block's inc1) starts exactly as after reset(): the wave straight from the page, the level for the new pitch, no crossfade. Its envelope starts from zero, so nothing clicks (added after the review, see the polish below).
5. Random telegraph noise flips at 5.17 per second per flickering cell: the prototype's 3 % per 256-sample block, independent of block size and identical at 256. The page's personality (each cell's leakiness, which 13 cells flicker) uses the prototype's seed and draw order.
6. The scrub clock subtracts the interval instead of restarting at 0, so the interval is exact rather than rounded up to whole blocks (186 repairs instead of the prototype's 184 at ROT 0.85 / SCRUB 0.6). The scrub clock, the wear, the write counter and the flicker states survive reset() along with the page; only the playback starts again.
7. The picture: a right 1 in the bit grid is 0.3 instead of 0.5 (a wrong bit 1.0, a right 0 0.06). At 0.5 the grid's brick pattern drowned the cell bands and the dotted references on the pad, and a wrong bit was barely twice as bright as a right one. A FORMAT entry and a remap flash the whole grid (an erased page reads all ones) and fade with a 0.12 s time constant while the new page's bits show through, so the FORMAT threshold is visible. The wave is drawn at 1/1.4 so that the peak cap fits.
8. The pitch is clamped to about 0.2 Hz .. 13.3 kHz (phase increment 20,000 .. 1.3e9; 1e9 before the review), which keeps 1/inc defined and every MIDI note in tune. The BLEP's 1/inc comes from the faster end of the block's ramp, so its t stays inside its window during a glide. Its two residual windows overlap wherever a level holds more than half a step per sample: in a block that moves to a coarser level (that block is played at the finer one) and on the top level above MIDI 124. Both corrections are added there since the review. (The first version applied only one of them, and this item wrongly said the windows never overlap; see the polish below.)

### Review

Approved with defects: no critical or major defect; two minor (one found in a second pass) and two polish, all applied below. The reviewer re-ran everything on the device with a harness of their own (it includes the engine's .cpp to reach its helpers). popcount8 (all 256 values) and the Gray decode against kBitsToLevel (all 1024 cases): no mismatch. The READ sweep and the bit-error curves reproduce the numbers above. Scrub outcomes, case by case: 1-10 wrong bits are corrected, 11 and 12 kept as a mutation; a page with 0 or 20 raw zero bits is remapped as erased, one with 40 mutates; a worn block (3000 writes) is remapped at 20 errors and corrected at 5; a flat page is remapped, a nearly flat one (AC RMS 0.087) mutates; the remaps run 6 7 0 1 2 3 4 5. Event timing does not depend on the block size: with 256, 64 and 16..215-sample blocks, 186/185/185 repairs (0/1/1 mutations) at ROT 0.85 / SCRUB 0.6, 61/61/61 mutations at ROT 0.9 / SCRUB 0.35, and 5.27-5.37 flicker flips per cell per second. Scrubs, mutations, remaps and FORMAT show no click: a block next to an event stays within the range of the others (worst first-difference energy relative to its neighbours 1.2-5.3 near events, 1.2-5.5 elsewhere, in six scenarios). Vibrato of 0.2-1 semitone across every level boundary: no level change. NEON and scalar builds are bit-identical in 7 scenarios (output hashes and final pages). CPU, timing every block as the minimum of 5 runs: medians 0.50-0.61 %, and the true worst block is 1.38-1.67 %, always one that publishes the picture (publish_scope takes about 55 us); the lab bench's 88 % worst blocks were contention. Aliasing of the organ, square and periodic-noise pages from 110 Hz to 10 kHz is 15-20 dB below a naive zero-order hold at every pitch (organ -48.1 dB at 110 Hz, -36.4 at 880 Hz, -27.2 at 2637 Hz, -24.1 at 10 kHz; naive -31.0, -19.4, -12.5, -7.2). Distinct from NAND in sound and picture.

### Polish after review

- Defect 4 (minor, from the reviewer's second pass): a new note after a pause that never reached sleep played its first block at the old, finer mip level: While the synth is awake its envelope is 0 but render() keeps running at the old pitch; on the new note it sets the new pitch and macros before the block (inc0 = inc1 = new pitch) without calling reset(), so an upward jump played its first block at the old level from the first sample, at 1.7-3.4 steps per sample. That is the normal path for new notes whenever the effects keep the synth awake. Applied the suggested fix: a member prev_inc1_ holds the last block's inc1, and a block whose inc0 differs (the synth never jumps inc0 otherwise, and only while its envelope is below 1e-4) sets snap_ at the top of render(), so the note starts as after reset(): the wave straight from the page, the level for the new pitch, no crossfade. The double BLEP below cannot cover this case: above 1 step per sample more than one step passes in a sample. (Inharmonic energy in that first block, before -> after, the reviewer's measurement against the same state after reset(): organ MIDI 40 -> 100 -23.0 -> -29.3 dB; the defaults, MIDI 50 -> 98 -25.3 -> -36.3; a noise-like page 40 -> 100 -15.0 -> -28.9, 40 -> 110 -7.5 -> -22.5; from the second block on the output was already identical. After the fix the no-reset output is bit-identical to the reset path in all 7 jump scenarios, confirmed on my build with the reviewer's harness: before, the first block differed from the reset output by -5.6 to -24.1 dB; after, it is identical.) The snap also removes the ~12 ms blend from the old READ value that the 3 ms page morph made under the attack.
- Defect 1 (minor): the top mip level lost up to 10 dB on the organ and triangle pages: Applied as suggested. normalise() takes the make-up limit as a parameter, and levels 3 and 4 (4 and 2 steps per cycle, above 2.8 kHz) may make up 16 x (kMaxGainTop) instead of 4 x; the 1.4 peak cap still bounds them. Averaging half a cycle nearly cancels a cosine-phase fundamental, which the organ (the page a fresh chip starts on) and the triangle have, and 4 x could not bring it back. (Pristine pages, dB at MIDI 114 / 120 / 126, the reviewer's harness on my build: before, organ -23.0 / -23.7 / -24.2, triangle -20.8 / -21.4 / -22.0, the other four pages -13.5 / -14.1 / -14.7; after, all six pages -13.5 / -14.1 / -15.2 (MIDI 126 now plays in tune, see defect 3); MIDI 108 and below unchanged. Lab holds of the organ page after the fix, steady part: MIDI 108 -13.5 dB, MIDI 114 -13.8 dB, MIDI 126 -15.6 dB.)
- Defect 2 (polish): the two BLEP corrections were either-or: Applied as suggested: the second window test is its own `if` and adds its residual. The windows overlap only above half a step per sample: in a block that moves up a level (it is played at the old, finer level) and on the top level above MIDI 124. Elsewhere nothing changes. The reviewer's 7 fingerprint scenarios keep their scrub events and final pages, and 5 keep their output hash. The glide sweep changes (b2c5588c -> 5d41fc26) because its level changes are exactly the blocks concerned. The phrase changes (3c48f128 -> bcb837c1) only through defect 4's snap, because that harness jumps the pitch at full level (the synth never does). NEON and scalar builds stay bit-identical in all 7. (A table played one level finer than its pitch allows, as in such a block, the reviewer's harness: organ at 2637 Hz -21.1 -> -39.8 dB, periodic noise -11.5 -> -21.9 dB; the reviewer's Python model at 0.79 steps per sample: -31 / -26 / -19 dB -> -42 / -33 / -26. Legato glides at GLIDE 0 reach 0.59-0.79 steps per sample in such a block.)
- Not applied: raising the mip threshold (the reviewer's optional idea): The reviewer's numbers are mixed. A smooth page aliases less one level finer at about 1 step per sample (organ at 2637 Hz -39.8 dB against -27.2 at its own level; at 5000 Hz -29.1 against -24.2), but a noise-like page aliases more (periodic noise -21.9 against -26.7 at 2637 Hz, -18.9 against -24.2 at 5000 Hz). Rot drives every page towards noise, and a finer level costs more BLEP work per sample, so the threshold stays at half a step per sample.
- Defect 3 (polish): the pitch clamp at 1e9 played every note from MIDI 123.6 to 127 at 10.27 kHz: Raised to 1.3e9 (13.3 kHz), now that overlapping BLEP windows are summed (MIDI 127 is 1.22e9: two steps at 0.57 steps per sample). (Lab hold at MIDI 126: 11839.8 Hz, in tune to 0.00 cents; the old clamp played 10267.8 Hz, 2.5 semitones flat. Level -15.6 dB, inharmonic -30.9 dB.)
- Corrected in the text above: deviation 8 said the BLEP's two windows never overlap (they do, in a block that moves up a level and on the top level above MIDI 124), and the CPU line gave the lab bench's 88 % worst blocks without saying they were contention (the true worst block is about 1.7 %, a block that publishes the picture).
- After the polish: CHECK PASSED: 0 failed, 0 warnings, worst raw peak 1.33, block-size independence 0.2283 vs 0.2284 (the lab's test now runs each pass on a fresh engine), wander 0.2383 / 0.2352. The tour is identical to before (segments -12.2 to -12.9 dB, raw peak 1.343). Bench median 0.56 / 0.67 / 0.58 / 0.50 % against 0.54 / 0.64 / 0.55 / 0.48 % before (the second window test now always runs); 95th percentile 1.38-1.55 %; worst block 4.9 % in one case and 88-90 % in the other three, again contention. No compiler warnings (NEON and scalar builds).

### Known issues

1. Not heard yet. The rot, repair and mutation timings match the design's numbers, not an ear.
2. The optional golden[32] hex export (presets, take sidecars) is not implemented: there is no integration path yet. Until then the page is non-volatile only while the instrument runs: reset() keeps it, but a restart begins again on a fresh organ page.
3. The SCRUB/ROT boundary is a wall: about 0.05 of ROT (or of SCRUB) from a mutation a minute to one at every pass. Gentle evolution needs a careful setting, or arrives by itself as the block wears. Mutating at every pass, the page turns noise-like within a few mutations. Held long enough, any setting near the wall gets there, until the worn block is retired or you FORMAT.
4. Wear changes the sound over a session. Every note and every repair is a write, and leakage rises from x1 to x2.5 over 6000 writes. The wear-out rule retires the block at the next uncorrectable pass after 3000 writes: about 10 minutes at ROT 0.85 / SCRUB 0.75, about 40 minutes of holding at the defaults, about 25 minutes at two notes a second. That throws away a grown page. FORMAT does not reset the wear (as with real flash); only a remap does. At ROT 1, FORMAT rewrites the page about 20 times a second (196 writes in 10 s), so holding FORMAT at full rot wears a block out in about 2.5 minutes.
5. Time passes for the flash whenever render() runs, and the synth keeps rendering through pauses until it sleeps. With effects on (sleep after 1.6 s, or 8 s after a page-2/3 effect ran) a pause keeps aging and scrubbing the page, with read disturb at the old pitch, so it can mutate or even remap between notes; with effects off the synth sleeps after 4 quiet blocks and the flash stops. How much the timbre evolves between notes therefore depends on the FX switch. The playback phase also runs on through such a pause (harmless: the next note starts from a silent envelope).
6. At the extreme corner (ROT 0.95 and up, slow scrubs, low and middle notes) nearly every pass finds the page erased and remaps it, so a held note steps through the factory pages every few seconds. Striking, but it may surprise.
7. Read disturb changes the rot only a little in numbers (about 10 % more bit errors at MIDI 93 than at MIDI 57 after 3 s at ROT 0.8). Its clearest effect is at extreme rot: low notes die and are remapped, high notes keep fizzing.
8. CPU: the lab bench ran on a busy device, and its worst blocks (up to 88 %) were contention. The reviewer's per-block minimum of 5 runs puts the true worst block at 1.38-1.67 %, always a block that publishes the picture (publish_scope takes about 55 us); the medians are far inside the budget either way.
9. Files (git-ignored): lab-out/bitrot/ holds the final tour.wav, scope.txt and scope-format.txt (rot, scrub passes and a FORMAT entry, from the harness; draw it with tools/scope2png.py). The lab-only harness (`#define private public` around the header; errors, events, grid, life, phrase, scope commands), the scalar-vs-NEON check and the analysis scripts are in lab-out/bitrot-harness/.
