# XRUN (effect)

Design proposal (lens: chip-native), prototyped by its designer in Python before being proposed.

**The PocketCHIP's own audio failure, played on purpose. Random or note-synced 'system stalls' freeze the output into the buzz of a DMA ring buffer cycling stale audio. Then the missed music rushes out at double speed until it has caught up, so time is never lost, only folded.**

## Why it is unusual

Closest relatives: Ableton Beat Repeat, iZotope Stutter Edit, dBlue Glitch, Gross Beat (tape stop/start), CD-skip and 'wounded CD' aesthetics (Yasunao Tone, Oval). Those repeat beat-length slices or slow time down. XRUN reproduces this machine's own measured failure:
1. The loop is the hardware ring: R = 64..8192 frames, the actual ALSA geometries of this instrument and the desktop's dmix. 256x4 = 1024 frames gives a 43 Hz motorboat, 256 gives a 172 Hz buzz (about F3), 8192 gives a 186 ms stutter. Freezes are pitched buzzes, not rhythmic repeats.
2. Stall timing comes from the device's own logs: about one stall every 42.3 s at low LOAD (the NAND health daemon's heartbeat), durations of 20-450 ms (scheduler hiccup up to a flash-read freeze), plus note-on 'load spikes' and note-off 'flash writes' taken from the gate.
3. Time debt is repaid: audio that arrived during the stall is replayed at exactly 2x until the read head meets the write head. Every glitch ends with an octave-up catch-up chirp as long as the stall, and the music is back in sync.

I know of no glitch effect that conserves time across a stall this way. It turns the red 'XR n' underrun counter in the instrument's own title bar into a performance.

## Algorithm

Reference prototype: scratchpad/proto/chipnative/xrun.py

STATE
- float hl[32768], hr[32768]: stereo history, 0.74 s, 256 KB, allocated in init; uint w = absolute write count
- state: RUN, STALL or CATCH
- loop source {ls, R, p, left, stall_start}; fast source {rp}
- crossfade counter xf (32 samples) and the previous source; refractory counter; prev_gate; Lcg rng (seeded, so renders are deterministic)

PER BLOCK
- R = 0 if BUFFER < 0.03 (silent dropout: what a stopped ALSA stream sounds like), else 64*2^(7*(BUFFER-0.03)/0.97) frames: 64 .. 8192, continuous, with powers of two at BUFFER = 0.03 + 0.97k/7.
- lambda = 0 if LOAD < 0.02, else (1/42.3 s)*(42.3/0.15)^((LOAD-0.02)/0.98) stalls per second: from one per 42.3 s up to one per 150 ms. p_block = 1 - exp(-lambda*n/rate).
- Triggers, only in RUN and outside a 50 ms refractory period: at random with p_block; on a gate rising edge with probability LOAD^1.5; on a gate falling edge with probability 0.5*LOAD^1.5. The trigger sample is placed randomly inside the block.
- Stall length T = 0.02 s*22.5^(u^1.5) with u uniform: median about 60 ms, maximum 450 ms (the measured range).

PER SAMPLE
- Always write the input into the history.
- RUN: out = in. Bit-exact passthrough, zero latency.
- STALL (entered with a 32-sample crossfade from live):
  ls = w - R at the stall: the last R frames already played, i.e. the DMA ring.
  out = h[ls+p]; p = (p+1) mod R.
  Over the last 24 samples of each lap, blend toward h[ls+p-R] (the audio that led into the ring) so the lap joins seamlessly. R = 0 outputs silence.
  After T samples, go to CATCH.
- CATCH (entered with a 32-sample crossfade from the loop):
  rp starts at the stall's first unplayed frame; out = 0.5*(h[rp] + h[rp+1]) (a 2-tap anti-alias average); rp += 2.
  The lag w - rp shrinks by one per sample, so catch-up lasts exactly T.
  When rp reaches the write head, go to RUN with no crossfade: the positions coincide and only the speed changes. A crossfade here would let the 2x reader overtake the write head into stale history; that bug appeared in the prototype and was fixed this way.

## Controls

amount = LOAD (0..1): how hard the machine is working.
- 0: never stalls.
- Just above 0: about one stall every 42.3 s (the health daemon's real period).
- 0.3: about one every 8 s, plus 16 % of note-ons.
- 0.6: about 0.7 per second, plus about half the note-ons.
- 1: constantly drowning (a stall every ~150 ms, plus every note edge).

aux = BUFFER (0..1, exponential ring size).
- Bottom detent: silent dropouts (the authentic ALSA xrun).
- Then 64 frames (a 689 Hz shriek), 256 (172 Hz buzz), 1024 (43 Hz motorboat: FRAGMENTS' own buffer), up to 8192 (186 ms stutter: the desktop dmix buffer).
- Moving BUFFER during a stall-heavy passage plays the buzz pitch (rate/R) like a second instrument.

## Picture

Effects don't publish ScopeData, so this lives on the second effects page. A small circle represents the DMA ring (circumference proportional to R) with a rotating play head:
- RUN: the head sweeps and the ring fills with the live waveform.
- STALL: the drawn arc freezes and the head laps the same stretch, with the lap rate (the buzz frequency) shown in Hz under it.
- CATCH: the head spins at double speed until it meets the write head.

The effect must never increment the real underrun counter (the red 'XR n' in the title bar), so genuine dropouts stay diagnosable. Instead, the FX light can flash amber on each deliberate stall.

## CPU budget

Per sample, stereo, by state:
- RUN: 2 stores plus index, about 25 cycles (0.11 %).
- STALL: 2 loads plus an integer lap counter, about 40; the 24 seam samples of each lap add 4 flops, about +72 on those samples.
- CATCH: 4 loads, 2 adds, 2 multiplies, about 112.
- Transition crossfades (32 samples): about 150.
- Per block: at most 3 LCG draws and one exp, about 300 cycles, about 1 per sample.

Worst case about 160 cycles per sample = 0.7 % CPU; typical 0.1-0.5 %. Budget is 3 %. Memory: 256 KB.

## Discovery

- In GENERATE with LOAD around 0.4, the sequencer's notes trigger stalls on their onsets, so the glitches land on the grid. The phrase gains freezes and 2x 'fills' that recur differently each pass: breaks it was never programmed with.
- Moving BUFFER during a stall plays the buzz pitch: a parasitic second melody.
- Note-off stalls catch reverb tails and freeze them into short drones before rushing them out.
- Silent mode at high LOAD is a stuttering 'machine dying' texture for the opera's darker acts. On ROOM, the stalls are re-sung by the room on later passes.
- Every stall is deterministic for a given seed and recorded automatically by CAPTURE.

Audition render (a 220 Hz tone with note gates, LOAD 0.55, BUFFER 1024): scratchpad/proto/chipnative/xrun_demo.wav

## Risks and acceptance

- Clicks: every state change is crossfaded over 32 samples and every loop seam is blended over 24. Prototype check, 10 s of a 220 Hz sine at four ring sizes: the largest sample-to-sample step was 0.039-0.046, against 0.031 for the octave-up catch-up content itself, so there are no discontinuities. The catch-up-to-live switch has no crossfade by design, because the read and write positions coincide.
- Level: the output never exceeds the input's peak (loops replay what was played; the 2-tap average cannot exceed its inputs). There is no gain stage.
- Aliasing: the 2x catch-up uses a 2-tap average (-3 dB at 11 kHz); mild aliasing above that is acceptable in a glitch. A 5-tap half-band is a cheap upgrade.
- Confusion with real failures: keep the real XR counter honest, as above.
- Timing: RUN adds no latency, and the time debt is always repaid (lag at most 450 ms against a 740 ms buffer), so there is no drift.
- LOAD = 1 is a deliberate extreme; the default is 0.
- XRUN sits after the reverb, so reverb tails are frozen and rushed too (that is the point). Placing it before the reverb would smear the stalls instead; worth trying both.

## As built (2026-11-26)

Implemented in `src/audio/fx_xrun.{h,cpp}` (class `XrunEffect`), checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently, fixed after review. Not heard yet: everything below was judged from numbers, spectrograms, sample-exact comparisons with the input and scope pictures.

- Controls: LOAD, BUFFER; defaults 0.45, 0.5843 (lab: `-DLAB_DEF_AMOUNT=0.45 -DLAB_DEF_AUX=0.5843`). LOAD 0.45 is the suggested playing value; the instrument starts every effect at 0, as the design says. BUFFER 0.5843 is exactly R = 1024 frames, FRAGMENTS' own buffer (43 Hz); 0.584 would give 1023. The integrator has set `settings.cpp` and the presets to 0.5843.
- Lab (after the review's polish): CHECK PASSED: 0 failed, 0 warnings. The bypass at amount 0 from reset differs by exactly 0. 25 settings stay finite with a peak of 0.97, which is the test input's own peak: the output never exceeds its input. At amount 1 with aux 0, 0.5 and 1, the output falls below -80 dB at 3.0, 3.1 and 3.2 s, with the input stopping at 3 s (a glitch in progress finishes its catch-up first). Controls jumping every block with 16..215-sample blocks stay finite and bounded. The scope picture is valid. My two files compile with no warnings; the only warnings come from `tests/lab/lab.cpp` (unused functions).
- Tour (LOAD 0.45, BUFFER 0.5843): given settings peak 0.973, -13.7 dB RMS; sweep amount 0.823, -12.7 dB; sweep aux 0.663, -13.0 dB; tail -136.8 dB, below -80 dB from the moment the input stops. DC is within 0.001 and side/mid 0.00, because the stereo image passes untouched. These are the test source's own levels: there is no gain stage.
- Side harness on the device: `lab-out/xrun-harness/` holds its source, build script and outputs. These figures were measured before the review's polish, which changed the seeding, the catch-up filter and the silent fades. After it, bit-exactness, block-size independence, the ring audit and the peak bound were confirmed again (see Polish after review).
  - Passthrough and time: at LOAD 1, over 120 s of the lab source, all 7721 whole blocks spent running came out bit-exact, including those right after a glitch. Every catch-up repays its stall exactly, so no latency is left behind. The output peak is 0.891 against an input peak of 0.973.
  - Block size: 15 s of the lab source at LOAD 0.45, 0.8 and 1 come out bit-identical in 256-sample, 1-sample and 16..215-sample blocks.
  - Rates, with no notes, 16-sample blocks and 300-3600 s per LOAD. Random stalls per second of running time:

    | LOAD | measured | design λ |
    |---|---|---|
    | 0.02 | 0.0229 | 0.0236 |
    | 0.1 | 0.0370 | 0.0375 |
    | 0.3 | 0.117 | 0.1185 |
    | 0.45 | 0.266 | 0.281 |
    | 0.6 | 0.628 | 0.667 |
    | 0.8 | 2.00 | 2.11 |
    | 1 | 6.30 | 6.67 |

    Including the time spent in glitches, the rates are 0.25/s at LOAD 0.45, 0.54/s at 0.6, 1.31/s at 0.8 and 2.30/s at 1, where the machine glitches 52 % of the time. The median stall is 58-67 ms and the longest 447 ms. Every catch-up median equals its stall median.
  - Note edges, 1000 s per case. A note-on that arrives only through note_start() (legato, gate held) stalls with probability 0.165 / 0.295 / 0.456 / 1.0 at LOAD 0.3 / 0.45 / 0.6 / 1, against LOAD^1.5 = 0.164 / 0.302 / 0.465 / 1. Gate edges alone (the lab) give 0.161 / 0.307 / 0.473 / 1.0. Gate edges with note_start() in the same block (the synth) give exactly the same counts, so they count as one note-on, not two. Note-offs give 0.093 / 0.155 / 0.246 / 0.533 against 0.5 LOAD^1.5 = 0.082 / 0.151 / 0.232 / 0.5, plus random stalls.
  - A 220 Hz tone with note gates at LOAD 0.55 and R 1024 (the prototype's audition setting) gives 11 stalls in 10 s. Each is a buzz on the harmonics of 43 Hz, followed by an octave-up catch-up of the same length, at a constant level of -9.2 dB. Its spectrogram matches the prototype's `xrun_demo.wav` in character; both are in `lab-out/xrun-harness/`.
- Scope: the ring is 64 points and the write-head nub 1. In a stall or catch-up, the time-debt wedge adds up to 24 rays of 3 points and the play head 5, so at most 142 points. The wave has 256 values (the time-debt line) and the grid is 128x1 (stall and catch-up bands). Pictures by state, at the pad's size and at the effects page's real size (about 83-90 x 33-36 px), are in `lab-out/xrun-harness/` (`review_pics_*` before and after the review) and `lab-out/xrun/scope*.png`.
- CPU (lab bench, median, after the review's polish): 0.09 % (LOAD 0.45, BUFFER 0.5843), 0.60 % (LOAD 1, BUFFER 1), 0.49 % (LOAD 1, BUFFER 0). The 95th percentiles were 1.24, 1.80 and 1.44 %, and the worst blocks 3.3, 87.9 and 2.5 %; the one large outlier is device contention, since a block's work is bounded and small. Before the review the figures were 0.09 / 0.57 / 0.49 % median and 1.8 / 2.3 / 1.2 % at the 95th percentile. While the machine runs the cost is a NEON interleave of the input into the history. Stalls and catch-ups are per-sample code (the catch-up's half-band in NEON), and the picture is about 30 us every 1/30 s.

- **LOAD**: LOAD (amount, used as it comes, since it is a probability) is how hard the machine works. At 0 it never stalls and is an exact bypass; while the machine runs, the effect is a bit-exact wire with no latency at any setting. From 0.02, random stalls are a Poisson process at lambda = (1/42.3 s) x 282^((LOAD - 0.02)/0.98), counted in running time: one per 42 s at 0.02, one per 8.4 s at 0.3, 0.28/s at 0.45, 0.67/s at 0.6 and 6.7/s at 1. No stall can start during a stall, during its catch-up or within 50 ms after it, so at LOAD 1 about 2.3 stalls per second actually happen. Every note-on stalls with probability LOAD^1.5, within 5.8 ms of the edge. A note-on is the synth's note_start() (which includes legato notes) or a rising gate, counted once per block. Every note-off stalls with half that probability. A stall lasts 20 ms x 22.5^(u^1.5): 20-450 ms, median 60 ms, mean 108 ms, whatever LOAD is. It is followed by a catch-up of the same length at exactly 2x. Lowering LOAD never cuts a glitch short: the time debt is always repaid.
- **BUFFER**: BUFFER (aux, smoothed over 30 ms) is the DMA ring the stall cycles. Below 0.03 (the bottom detent) a stall is a silent dropout: a 64-sample fade, silence, then the catch-up. From 0.03, R = 64 x 2^(7(BUFFER - 0.03)/0.97) frames, rounded to whole frames, with powers of two at 0.03 + 0.97k/7 (the values below land exactly on them; 0.446, 0.584 and 0.861 give 513, 1023 and 4087):

  | BUFFER | R (frames) | sound |
  |---|---|---|
  | 0.03 | 64 | a 689 Hz shriek |
  | 0.1686 | 128 | |
  | 0.3071 | 256 | 172 Hz, about F3 |
  | 0.4457 | 512 | |
  | 0.5843 | 1024 | a 43 Hz motorboat, FRAGMENTS' own buffer |
  | 0.7229 | 2048 | |
  | 0.86143 | 4096 | |
  | 1 | 8192 | 5.4 Hz, a 186 ms stutter |

  Each lap's length is read from BUFFER when that lap's seam begins, so moving BUFFER during a stall bends the buzz pitch lap by lap. Whether a stall is silent is decided when it starts.

### Differences from the design above

1. Note-ons come from the synth's note_start() as well as from the gate. note_start() reports every new note, including legato notes and re-strikes that the gate cannot show (LATCH, DRONE, sequencer slides), so every sequencer note can be a load spike. The rising gate stays as a fallback for hosts that only pass the gate, such as the lab. The two are merged into one note-on per block with one draw, so the first note after a rest, which the synth reports both ways, is not counted twice. Note-offs are the gate's falling edge. Evidence: the note-edge figures above.
2. Random stalls use an exponential hazard budget counted in samples instead of p_block = 1 - exp(-lambda n / rate) per block with a random sample inside it. The Poisson statistics are the same, but a stall lands on an exact sample whatever the block size.
   - The budget is in double precision. As a float it drifted by tens of samples between block sizes at low LOAD: comparing 256-sample with 16..215-sample blocks at LOAD 0.45, 17025 of 1.3 M samples differed. In double, the outputs are bit-identical (see above).
   - A note edge's stall lands uniformly within 256 samples (5.8 ms) of the edge, as the prototype placed it inside its 256-sample blocks. With smaller blocks it waits for its sample.
3. BUFFER is read once per lap, when the lap's 24-sample seam begins, instead of once per stall. This lets moving BUFFER during a stall play the buzz pitch, as "Discovery" describes; with R frozen per stall that would only work across stalls. The seam blends towards the frames before the next lap's start, so a change of R joins as smoothly as a plain lap. Evidence: with BUFFER swept 0.2..1 every 0.7 s at LOAD 1 under a 220 Hz sine, the worst step inside stalls is 0.0447, the same as with a fixed ring (0.044-0.045 at R 128..1108).
4. The generator is seeded once, by the constructor and init(), with 0x5d8fa865 instead of the prototype's 0xBADC0DE. reset() lets it run on (after review, defect 1), so every phrase after a pause makes fresh decisions, while renders from init() still reproduce.
   - The seed matters for the start after init(), which is what the lab, offline renders and the first phrase after start-up hear. The prototype's 0xBADC0DE starts unrepresentatively: its first 100 stalls average 84 ms against 108 (median 44 ms against 60), and its first 100 hazard budgets average 0.78 instead of 1. In the harness, its random rate per running second came out 29 % (LOAD 0.02), 29 % (0.1), 26 % (0.3) and 17 % (0.45) above lambda.
   - 0x5d8fa865 was picked from 3000 candidates for the most uniform start. Its largest sqrt(n) x KS distance over the first 32..1024 draws, also counting every second and every third draw, is 0.85, against 1.64 for 0xBADC0DE. Its first 100 and 200 stalls have a median of 60.1 ms, its budgets average 0.97 and 1.04, and it gives the rates above.
   - Over 20000 draws both seeds agree with the design; only the start differs.
5. History from before reset() is never looped.
   - reset() runs on the audio thread, so it does not clear the 256 KB history. Instead it marks the history stale, and the first stall after a reset zeroes the part of it the ring could reach that was written before the reset (at most 8217 frames, 64 KB, once). The picture reads stale frames as silence.
   - Without this, a stall within 186 ms of switching the FX chain on could replay audio from before it was switched off.
   - Evidence: 1 s of a loud sine, then reset(), then silence with LOAD 1 and a note-on gives 3 stalls and an output of exactly 0, at R 8192, 1024 and 64.
6. Guards not in the design:
   - The history never keeps NaN or anything above 1e6; such values are stored as 0, while the output in RUN is left untouched.
   - A stall is at least 128 samples, so the crossfades can never overlap. This only matters below about 6.4 kHz.
   - The longest stall is shortened above about 54 kHz, so that the ring, its seam and the 2x reader always stay inside the 0.74 s history.
7. After reset() the machine may stall at once, with no 50 ms refractory at the start, so the first note after a rest can be a load spike like any other. (Before the review this held only above LOAD 0.696, because reset() re-seeded and the first note-on always drew 0.581; see defect 1.)
8. The picture follows the design's ring (round on the pad, its size growing with R, its audio wrapped round it and frozen in a stall), but shows the play head through the time debt (after review, defect 4):
   - The head's real lap phase turns 5-689 times a second, which 30 pictures a second can only show as a random angle. Instead, in STALL the head sweeps the frozen ring clockwise from the top, one lap per stall, and the debt fills in behind it as a wedge. In CATCH it runs on and eats the wedge ahead of it until it meets the write head (a nub on top of the ring). RUN is a hollow ring.
   - So a stall grows a wedge on the right and a catch-up shrinks one on the left, which stays readable in the effects page's real box (about 83-90 x 33-36 px with 3x3-pixel points, `TouchMode::draw_fx_info`), where the old spoke, ring and debt arc merged into one glyph.
   - The ring's radius grows with log2 R, from 0.17 of the pad height at 64 frames to 0.38 at 8192, because 64..8192 is 128:1.
   - There is no Hz readout under the ring: digits made of dots are an unreadable smudge at the box's size, so the ring's size stands for R.
   - Added: the last 2.5 s of time debt as a line on the right, over bands that mark stalls (brighter) and catch-ups.
9. XrunEffect exposes phase() (0 RUN, 1 STALL, 2 CATCH) and stall_count() (stalls played since start-up; never reset, wraps). Both are atomics, safe to read from the UI thread. The integrator added `Synth::xrun_stalls()` and flashes the FX light amber when the count changes. The effect has no access to the real underrun counter, so the title bar's "XR n" stays honest.
10. The 2x catch-up reads through the design's optional 5-tap half-band (-1 0 9 16 9 0 -1, /32) instead of the 2-tap average (after review, defect 6). Each output is held within the range of its five taps, so the output still never exceeds the input. The last sample of each catch-up, whose outer tap is not written yet, keeps the 2-tap average.
11. A silent dropout fades out and back in over 64 samples instead of 32 (after review; a buzzing stall keeps 32).
12. LOAD at 0 cancels a note's stall that is still waiting for its sample (after review, defect 3).

### Review

Approved with defects: two minor, four polish, nothing critical or major. The reviewer built an independent harness (the module's source compiled with every history read and write hooked) and verified:

- The ring: a shadow map of every slot showed 0 bad reads and 0 bad writes at 8, 22, 44.1, 48, 96 and 192 kHz, with the write counter starting just below 2^31 and 2^32. The catch-up reader always ended exactly on the write head.
- Passthrough and bypass: 60 s at amount 0 with random 1..256-sample blocks, gates, legato notes, moving BUFFER and resets came out bit-exact in every block. After LOAD 1 -> 0 the output was the input again within 0.5 s.
- Block-size independence for fixed controls (0 samples differ at LOAD 0.02-1), the stall rates per second of hazard time (0.94-1.06 of lambda), one draw per note edge, NaN, Inf and huge input (nothing bad left in the history), and the one-off zeroing after reset() (80 us, 1.4 % of a block).
- Crossfades: the peak of a 4th-order 2 kHz high-pass around each event, for 0.5-amplitude sines at 55, 110 and 220 Hz. In a buzzing stall, the stall-start and catch-start ticks (catch start -31 to -37 dBFS) are no louder than the lap-seam tick the buzz repeats every lap (-29 to -33 dBFS), and the return to live is -36 to -49 dBFS. So no longer crossfade is needed there. For a silent dropout at 55 Hz, the stall start measured -36.9 dBFS with 32 samples, -43.6 with 64 and -49.5 with 128: 64 samples would buy 6.6 dB at no cost.

The defects:
1. reset() re-seeded the generator, so every phrase after a wake replayed the same decisions.
2. The picture cost 69 us at R 8192, 1.2 % of a block every sixth block, more than the audio.
3. A note's stall scheduled up to 255 samples ahead still fired after LOAD went to 0.
4. In STALL and CATCH the spoke landed at a random angle each frame, and in the real ~83 x 33 px box ring, spoke and arc merged into one glyph.
5. BUFFER 0.584 gives 1023 frames, not 1024.
6. The 2-tap catch-up lets about a fifth of a broadband source's power alias (a 20 kHz partial lands at 4.1 kHz at -16.5 dB).

### Polish after review

Before -> after figures come from the reviewer's harness, recompiled against the polished code (`lab-out/xrun-harness/review_xr.cpp`), and from mine.

- Defect 1 (minor): reset() re-seeded the generator, so every phrase after a wake replayed the same decisions. The generator is now seeded only by the constructor and init(), so renders from init() still reproduce. reset() lets it run on and draws a fresh hazard budget. (The reviewer's test: 8 phrases of different rhythms at LOAD 0.45, reset() before each, noting which note edges stall. Before: every phrase began `...X`. The first note-on, the first note-off and the second note-on never stalled, the second note-off always did, the first random stall always came 1.111/lambda in, and the first note after a wake could stall only above LOAD 0.696. After: 8 different patterns. The first note-on stalls in 3 of 8 phrases (LOAD^1.5 = 0.30), and the first random stall comes at 0.38-2.73 s or not within the phrase. The reviewer's exactness test compared a reset effect with a fresh one and now reports 7 differences; these are this fix. With the generator state copied across, the reset effect matches a fresh one exactly: 0 samples differ after 40, 400 and 4000 blocks of loud history, and runs whose write counter starts just below 2^31 or 2^32 also differ in 0 samples. Loud history, reset() and silence still give 0 non-zero output samples in 50 trials.)
- Defect 2 (minor, CPU): the picture cost 69 us at R 8192. Before, each ring dot took the peak of up to 15 frames spread over its stretch of the ring, which spread the reads over 64 KB of history; the cost was mostly memory and VFP compares. Each dot now reads two neighbouring frames (one cache line) and compares squares, and the points are clamped with NEON. A first try with 3 spread frames only got to 45.5 us. As the coordinator asked, the picture's counter starts 3/4 of the way through its period after reset(), so it is not built in the same block as RUIN's, SWARM's, CATMAP's (1/4) or ZENO's (1/2). The reviewer's bench, before -> after:
  - update_scope() alone (RUN, R 8192): 69.3 -> 29.5 us, 0.5 % of a block.
  - process(), median / 95th percentile of 4000 blocks:

    | Setting | Before | After |
    |---|---|---|
    | amount 0.45, aux 0.58 | 0.09 / 1.59 % | 0.09 / 1.18 % |
    | amount 1, aux 1 | 0.54 / 2.14 % | 0.56 / 1.69 % |
    | amount 1, aux 0 | 0.49 / 1.09 % | 0.49 / 1.43 % |
    | amount 1, aux 0.03 | 0.61 / 1.43 % | 0.61 / 1.63 % |
    | amount 0, aux 0.5 | 0.07 / 1.58 % | 0.07 / 0.70 % |

  - The last row is the 45 s hot period after LOAD reaches 0, where the picture is all the work. On average the picture now costs about 0.09 % instead of 0.2 %.
  - With the picture switched off, the 95th percentiles at LOAD 1 rose from about 0.8 to 1.17 %. That is the half-band of defect 6 in blocks that are wholly catch-up, and it is why the silent and 64-frame rows went up a little.
- Defect 3 (polish): a note's stall scheduled up to 255 samples ahead still fired after LOAD went to 0. LOAD at 0 now cancels it before the triggers are worked out. (Note-on at LOAD 1 in a 16-sample block, LOAD 0 from the next block: 188 of 188 trials stalled after LOAD reached 0 -> 0 of 188. 60 s at amount 0 with random blocks, gates, legato notes, moving BUFFER and resets: still 0 blocks not bit-exact.)
- Defect 4 (polish): in STALL and CATCH the spoke landed at a random angle each frame, and in the real box the three states were hard to tell apart. The play head is now shown through the time debt (difference 8). In STALL it sweeps the frozen ring clockwise from the top, one lap per stall, and the debt fills in behind it as a wedge of rays. In CATCH it runs on and eats the wedge until it meets the write head, a nub on top of the ring. RUN is a hollow ring. The inner debt arc is gone, since the wedge is the debt. (Pictures in RUN, early STALL, late STALL and CATCH for silent, 64, 1024 and 8192-frame rings, drawn at 83 x 33 px like `TouchMode::draw_fx_info` and at the pad's size: `lab-out/xrun-harness/review_pics_box_83x33_{before,after}.png` and `review_pics_pad_{before,after}.png`. After: a hollow ring, a wedge filling on the right, an almost full disc, a wedge on the upper left.)
- Defect 5 (polish): BUFFER 0.584 gives 1023 frames. The docs now say 0.5843 throughout, and the BUFFER table lists values that land exactly on the powers of two (0.446, 0.584 and 0.861 give 513, 1023 and 4087 in the code's float arithmetic). The lab defines already used 0.5843. The integrator set `settings.cpp` and the presets to 0.5843.
- Defect 6 (polish, accepted by the design): the 2-tap catch-up aliased. The catch-up now reads through the design's optional 5-tap half-band, -1 0 9 16 9 0 -1 (/32), centred on the reader.
  - Its negative taps could ring about 3 % past a step, so each output is held within the range of its five taps (a few NEON min/max operations). The output therefore still never exceeds the input.
  - The last sample of each catch-up, whose outer tap is not written yet, keeps the 2-tap average, so the reader never looks past the write head. The reviewer's ring audit, rerun with the half-band's reads hooked as well, passes with 0 problems at 8-192 kHz and across the counter wraps, including its check that no output exceeds the input's peak.
  - Alias of a 0.5 sine inside 20 s of catch-ups, measured, before -> after:

    | Sine | Alias at | Before | After |
    |---|---|---|---|
    | 12 kHz | 20.1 kHz | -3.7 dB | -8.0 dB |
    | 15 kHz | 14.1 kHz | -6.3 dB | -17.3 dB |
    | 18 kHz | 8.1 kHz | -10.9 dB | -34.6 dB |
    | 20 kHz | 4.1 kHz | -16.7 dB | -57.5 dB |

    These match the filters' responses exactly. White noise's aliased share of the catch-up's power falls from 18.2 % to 4.7 %. The price is a softer top octave during catch-ups: -4.3 dB at 10 kHz, against -2.4.
  - Output peak against input peak: white noise 0.500 -> 0.500, the lab source 0.973 -> 0.894.
  - The scalar (VFP) path was compiled with -mfpu=vfpv3-d16 and gives the same aliasing and sync figures.
- Crossfades (the reviewer's decision): buzzing stalls keep 32 samples. For silent dropouts I took the reviewer's option, so they fade out and back in over 64 samples.
  - Reviewer's 2 kHz high-pass peak (max over 43 events), BUFFER 0, before -> after:

    | Sine | Stall start | Catch start |
    |---|---|---|
    | 55 Hz | -36.9 -> -43.6 dBFS | -37.0 -> -43.6 dBFS |
    | 110 Hz | -37.0 -> -43.6 dBFS | -37.3 -> -43.5 dBFS |
    | 220 Hz | -37.3 -> -43.5 dBFS | -36.1 -> -41.3 dBFS |

    Buzzing stalls are unchanged.
  - The return to live is now about 1.2 dB louder (-48.7 -> -47.5 dBFS at 55 Hz, -36.4 -> -35.1 at 220 Hz), but it is still the quietest event. The cause is that the last catch-up sample's 2-tap average sits half a sample later than the half-band before it.
- Re-run after the polish: CHECK PASSED with 0 failed and 0 warnings. Bypass differs by 0, the peak is 0.97, and the tails fall below -80 dB at 3.0, 3.1 and 3.2 s. The tour gives given settings 0.973 / -13.7 dB, sweep amount 0.823 / -12.7 dB, sweep aux 0.663 / -13.0 dB, and a tail of -136.8 dB, below -80 dB as soon as the input stops. The reviewer's fixed-control block test differs in 0 samples in every case. The lab bench median is 0.09 / 0.60 / 0.49 %.

### Known issues

- Not heard yet.
- Clicks, measured. I checked the design's claim by comparing the largest sample-to-sample step during stalls and catch-ups with the content's own largest step. The harness ran at LOAD 1 in 1-sample blocks, 20 s (51 stalls) per case.
  - For a 220 Hz sine of amplitude 0.5, the content steps by 0.0157 (0.0313 at 2x). The worst glitch step is 0.048-0.056 depending on R, largest at R 1108 (BUFFER 0.6), so it is at most 1.8 times the catch-up content's own step. That is a little above the design's "0.039-0.046 against 0.031".
  - The worst steps come in the 32-sample crossfade from the ring into the catch-up. The stall-start crossfade gives 0.016-0.037, the lap seams 0.016-0.045, and the catch-up itself 0.0313 (its content). The switch back to live gives 0.039, which is 2.5 content steps: no crossfade is needed there, as designed.
  - For bass the 0.73 ms crossfades are short. With a 55 Hz sine the stall start reaches 0.021 and the catch-up start 0.031, which is 3.9 times the content's own 2x step (0.0078), so bass notes get a soft tick where a stall starts and where its catch-up starts.
  - The reviewer's high-pass measurement (see Review) puts those ticks no louder than the tick the buzz itself repeats at every lap seam, so buzzing stalls keep 32 samples (the reviewer's decision). Silent dropouts, which have no buzz to hide them, now fade over 64 samples.
  - These step figures were measured before the review. The polish changed only silent dropouts' fades and the catch-up's filter, whose 220 Hz content step is the same 0.0313.
  - With the lab's test source (saws and noise hits), no glitch step exceeds the content's own (at most 0.774, which is its own largest step).
- At staccato note-ons the ring often holds the gap before the note. The load spike is then a short dropout followed by the attack rushing out at 2x, rather than a buzz. The pitched buzz comes from legato playing, sustained sounds, reverb tails and note-offs. This is authentic, since the ring is what was already played, but it shapes the first impression.
- LOAD 1 glitches about half of the time (52 % in the harness), as the design intends ("constantly drowning").
- Silent dropouts can fool an engine's "the output has been silent" test (found after the merge, 2026-11-27): ACCORD's looks at 256 samples, so a note struck during a dropout can restart its oscillators over an audible release, and the catch-up replays the jump (accord.md, known issues). FROST looks back 0.5 s and is safe except when a dropout hides a short note from its onset (frost.md, known issue 10).
- The catch-up's half-band still lets some content alias: 4.7 % of white noise's power, mostly from 11-15 kHz, which lands at 14-22 kHz. It also softens the catch-up's top octave: -4.3 dB at 10 kHz, -6 dB at 11 kHz, where the 2-tap average gave -2.4 and -3 dB.
- At the effects page's real size (about 83-90 x 33-36 px, 3x3-px points) the ring's waveform bumps show only faintly. The states read through the wedge (hollow in RUN, filling on the right in a stall, shrinking on the left in a catch-up) and through the time-debt line on the right.
