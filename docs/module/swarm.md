# SWARM (effect)

Design proposal (lens: voice-body), prototyped by its designer in Python before being proposed.

> **Correction, 2026-11-27:** the PocketCHIP has no built-in speaker; its sound leaves through the headphone jack. Where these notes speak of the device's speaker, read a single speaker or earbuds on that jack: what they say about a mono sum still applies to one.

**Four creatures live in your mix and call its bass, low-mid, high-mid and treble bands in a rhythm they invent themselves. Their call clocks are Kuramoto oscillators, so one control sweeps from frogs taking turns (an even, rotating four-way hocket), through crickets drifting in polyrhythm, to fireflies or pacemaker cells firing as one lub-dub heartbeat. They learn the tempo from the notes you play.**

## Why it is unusual

Closest existing things: trance gates and multiband slicers (in the style of Sugar Bytes Effectrix/Turnado), autopanners and tremolos, rhythmic multi-effects (Eventide, Elektron), Euclidean rhythm generators. Kuramoto patches exist only as Max/VCV curiosities. All of those play a rhythm you program or sync. SWARM has no tempo and no pattern:
- The rhythm emerges from four coupled oscillators. Kuramoto coupling with a second-harmonic term, which I found is needed for repulsion to give an even rotation instead of two pairs.
- It entrains to your note-ons the way adaptive-frequency oscillators (Righetti, Buchli and Ijspeert) and fireflies do, and each note startles it.
- One knob crosses real ecological regimes: alternation, independence, synchrony. As the swarm synchronises it grows the 'dub' of a heartbeat, the way pacemaker cells make one heart.
- The creatures chirp: each call raises its band's resonance and croaks downward, so whatever engine is playing sounds sung by a choir of impossible animals.

## Algorithm

Four creatures, one per band of the post-reverb mix. Each 'calls' (gates and resonates) its band whenever its call clock wraps. The four clocks are Kuramoto phase oscillators coupled through their mean field and updated once per block; the relative-phase dynamics stay below about 10 Hz, so 172 updates per second are plenty.

STATE (per creature i = 0..3): Chamberlin SVF (low, band); f_i, q_i; phase th_i in cycles; envelope e_i (block start and end); route. Shared: w0 (Hz; rest 1.2 = 72 bpm), samples since the last note-on, gate_prev, a side-flip flag for creature 3.
clear(): th = {0.10, 0.30, 0.35, 0.80}, w0 = 1.2, filters zeroed. Deterministic.

CONSTANTS:
- band centres fc = {160, 520, 1700, 5200} Hz;
- detune d = {-1.5, -0.5, 0.5, 1.5} x 0.04;
- resting q = 0.8 (Q 1.25), calling q down to 0.25 (Q 4);
- call decay tau = 0.10 cycle; 'dub' offset 0.28 cycle;
- routing: creature 0 to both channels (the bass is never one-sided), 1 left, 2 right, 3 switches side on every call (it flies).

PER BLOCK:
1. Note-on = gate && !gate_prev.
   - On a note-on: IOI = samples since the last note-on / fs. If 0.06 < IOI < 2.5 s: rate = 1/IOI, folded by octaves into [0.6, 2.4) Hz; w0 += 0.35*(rate - w0). This is the learned tempo; a 16th-note sequence at 120 BPM folds to a 2 Hz cycle, so the 4-way rotation lands on 16ths.
   - Startle: th_i -= 0.6*sin(2*pi*th_i)/(2*pi), pulling everyone towards calling.
   - With no note-on for 8 s, w0 relaxes towards 1.2 Hz with a 4 s time constant.
2. K = 0.7*(aux - 0.5); snap |K| < 0.02 to 0 so 'free' can be found by finger. K1 = K*w0; K2 = min(K, 0)*0.5*w0.
3. Mean fields, via the sine table: c1, s1 = means of cos and sin of 2*pi*th; c2, s2 = means of cos and sin of 4*pi*th.
4. For each i: rate_i = w0*(1 + d_i) + K1*(s1*cos(2*pi*th_i) - c1*sin(2*pi*th_i)) + K2*(s2*cos(4*pi*th_i) - c2*sin(4*pi*th_i)). This equals K*R*sin(psi - th), so no atan2 or hypot is needed. Clamp rate_i >= 0.1*w0. th_i += rate_i*n/fs; when th_i >= 1, subtract 1 and a call starts.
5. Envelope at block end: e_i = exp(-th_i/tau) + D*exp(-(th_i - 0.28)/tau)*[th_i >= 0.28], with D = 0.6*max(K, 0)/0.35, so the 'dub' appears as the swarm synchronises. It ramps from the previous value across the block, so every call attack lasts at least 5.8 ms and is click-free. Creature 0 may rise by at most 0.5 per block.
6. Chirp: fc_i during a call = fc_i*(1 - 0.2*(1 - exp(-th_i/tau))), so each call croaks downward. q_i = 0.8 - 0.55*e_i (but >= 0.5 for creature 0); f_i = 2*sin(pi*fc_i/fs); stepped per block.
7. Gains: wet_i = e_i*q_i*amount*1.5 (multiplying by q normalises the band-pass peak to unity; 1.5 is makeup for the gating). dry = 1 - 0.9*amount. Both ramped.

PER SAMPLE:
  mid = 0.5f*(l + r);
  for each i:  low_i += f_i*band_i;  hp = mid - low_i - q_i*band_i;  band_i += f_i*hp;
               c = band_i*wet_i;  wet_i += dwet_i;  add c to its channel (both channels for creature 0)
  l = dry*l + wetL;  r = dry*r + wetR;  dry += ddry;
Bypassed entirely when amount < 0.002; states are cleared on the next enable. There is no internal source, so silence in gives exact silence out.

PROTOTYPE CHECK (scratchpad/proto/voice_body/swarm_check.py; 4 creatures updated once per 256-sample block, w0 = 2 Hz):
- K = -0.35: a near-even 4-way rotation, call gaps 104-163 ms around an ideal 125 ms.
- K = -0.15: a swung hocket, 81-215 ms.
- K = 0: drifting polyrhythm (order parameter about 0.3).
- K = +0.15: a flammed unison, four calls within about 70 ms (R = 0.95).
- K = +0.35: a tight unison within 30 ms (R = 0.99).
- Note-ons every 0.5 s at K = 0 entrain the swarm to R = 0.86 within 3 s.
- Without the second-harmonic term, K = -0.35 collapsed into two antiphase pairs (gaps of 12 and 226 ms), which is why K2 is there.

## Controls

Suggested defaults: SWARM 0.5, SYNC 0.8.

AMOUNT, named SWARM (0..1, Y-assignable). 0 = bypass. 0.3 = the creatures' calls accent and colour the mix. 1 = the mix exists only when a creature calls (dry at 10 %, wet x1.5). Sweeping goes from a living shimmer on top of the sound to the sound being chopped into the swarm's rhythm.

AUX, named SYNC (0..1; K = 0.7*(SYNC - 0.5)):
- 0: an even, rotating four-way hocket, like frogs taking turns. Four calls per cycle walk across bass, low-mid, high-mid and treble, ping-ponging left and right.
- 0.3: a swung, limping hocket.
- 0.5: free. Each creature keeps its own tempo (±6 %), so the patterns slowly phase like Steve Reich's Piano Phase.
- 0.6: loose clusters and flams.
- 0.75: a flammed unison.
- 1: one tight lub-dub heartbeat, the fireflies or pacemaker cells.

Tempo is deliberately not a control. It is learned from your note-ons (octave-folded to a 0.6-2.4 Hz cycle) and rests at 72 bpm.

## Picture

Effects do not publish ScopeData in the current interface, so this part is optional. The effect could expose phase[4] and env[4] through relaxed atomics, and the second FX page could draw the swarm ring: four dots on a circle at angle 2*pi*th_i, brightness = env_i, plus the mean-field arrow (length R1) from the centre. You would see the creatures spread to four corners (hocket), wander (free), clump (sync), and jump together on every note (startle): the textbook Kuramoto picture, live, in about 40 lines of UI code. If nothing is added, the rhythm is the display. Phases and envelopes are computed once per block anyway, so exporting them costs nothing on the audio thread.

## CPU budget

Calibration as for the engines: about 14 cycles per scalar VFP op, so the 3 % effect budget is about 680 cycles, or about 48 ops.

Per sample:
- mid: 2
- four Chamberlin SVFs: 4 x 6 = 24
- envelope ramps: 4
- gating multiplies: 4
- routing adds: 4, plus 1 for creature 0's second channel
- output (2 mul + 2 add) with dry ramp: 5
About 44 VFP ops, no divides, no float compares: about 620 cycles, about 2.7 %.

Per block: 16 table lookups for the mean fields, 8 for the coupling terms, 4 envelope exponentials (expf or a small table), 4 sinf for the SVF coefficients: about 1,200 cycles, about 5 cycles per sample.

Total about 2.8 %, inside the 3 % budget. Optional NEON: the four SVFs form one float32x4, which brings it to about 0.6 %. State is about 200 bytes.

## Discovery

- There is no tempo knob. Play a rhythm and the creatures learn it; stop and they keep your groove, drifting at their own pace; hold a drone and they invent a rhythm of their own.
- Each note startles them into a unison burst that relaxes into a hocket (low SYNC) or a heartbeat (high SYNC): call and response with a colony.
- In GENERATE mode the swarm locks to the sequencer and turns any engine into a self-organising 16th-note hocket across four bands and both channels.
- Sweeping SYNC crosses ecological regimes in seconds. The free setting phases like Reich, and the transitions in between (partial locking, phase slips that sound like stumbles) are full of grooves no one programmed.
- Over THROAT (growling drone plus whistle) or MORPHO (a living timbre) it becomes the 'choir of impossible creatures'.
- The start state and the learning rule are both deterministic, so replaying the same notes from silence recreates a take's swarm.

## Risks and acceptance

- Clicks from gating: every call attack spans at least one block (a 5.8 ms ramp). The 160 Hz creature is limited to +0.5 per block, keeps q >= 0.5, and goes to both channels.
- Level: gating removes energy, so the wet path has x1.5 makeup and the output limiter catches peaks; band-pass outputs are normalised by q (unity peak).
- SVF stability: Chamberlin with f <= 0.73 (5.2 kHz) and q >= 0.25 is well inside its stable region, and the chirps only lower fc.
- Tempo learning: outlier intervals (< 60 ms, > 2.5 s) are ignored, rates are octave-folded and relax slowly. It can lock to half or double tempo, which is still musical.
- Kuramoto: phases wrap every block and rates are clamped >= 0.1*w0, so no creature runs backwards. Only bounded sines, products and sums are involved, so it cannot produce NaN.
- Mono speaker: every creature is present in L+R; only the stereo motion is lost.
- CPU: 2.8 % is close to the 3 % effect cap. NEON or 3 creatures are the fallbacks.

OFFLINE ACCEPTANCE:
- White-noise input, onset detection per band. At SYNC 0, four calls per cycle with a gap coefficient of variation < 0.35. At SYNC 1, all four bands start within 30 ms.
- A note-on train at 2 Hz reaches an order parameter > 0.8 within 3 s.
- A click detector on the 160 Hz band output.
- Exact zeros after the input stops.

## As built (2026-11-26)

Implemented in `src/audio/fx_swarm.{h,cpp}`, checked in the offline lab on the device (`scripts/lab.sh`), reviewed independently, fixed after review.

- Controls: SWARM, SYNC; defaults 0.50, 0.20.
- Lab: CHECK PASSED: 0 failed, 0 warnings (defaults SWARM 0.5, SYNC 0.2). The bypass at amount 0 from reset differs by exactly 0. 25 settings stay finite, with a peak of 1.41 against an input peak of about 0.6, below the 2.0 warning. The peak was 1.18 before; the higher makeup at SWARM 1 raised it, and the wet soft clip keeps the wet sum under 1.5. At amount 1 with aux 0, 0.5 and 1, the output falls below -80 dB at 3.0 s, the moment the input stops. Controls that jump every block with 16-215-sample blocks stay finite and bounded. The scope picture is valid. My two files compile with no warnings; the only warnings come from tests/lab/lab.cpp (unused functions).
- CPU (lab bench, median): 0.74 %.

- **SWARM**: SWARM (amount): 0 is an exact bypass (below 0.002 nothing is touched). At low values the creatures' resonant, croaking calls ride on top of a nearly full dry mix. Dry = 1 - 0.9*SWARM^2, so the dry is 0.78 at 0.5 and 0.1 at 1. Wet makeup is 2.8*(1 + 0.8*SWARM^2), into a soft clip at +-1.5. At 1 the mix exists almost only when a creature calls, chopped into the swarm's rhythm across four bands and both channels, about 5 dB under dry.
- **SYNC**: SYNC (aux; K = 0.7*(SYNC-0.5), snapped to 0 within +/-0.02): 0 is repulsive coupling, an even rotating four-way hocket (the bass, the low-mid on the left, the high-mid on the right, the treble creature flying side to side). 0.2 (default) is the same hocket with a slight limp. 0.3 is a swung, limping hocket. 0.5 is free: each creature keeps its own tempo (+/-6 %) and the parts phase against each other. 0.6-0.75 gives clusters and flams. 1 is one tight unison heartbeat (spread under 12 ms) with a growing 'dub' 0.28 cycle after each call. Tempo is never a control. It is learned from note-on intervals (folded into 0.6-2.4 Hz) and rests at 1.2 Hz. On every note-on, any creature within 0.1 cycle of calling calls at once, and the rest are pulled towards calling.

### Differences from the design above

1. Start phases {0.80, 0.55, 0.30, 0.05} instead of {0.10, 0.30, 0.35, 0.80}, so the hocket walks bass -> low-mid -> high-mid -> treble from reset. Still deterministic.
2. Syllables (an addition): each call is shaped by a (1-x^2)^2 pulse train at 16/23/31/43 Hz, depth 0.65, so each call is a croak or trill.
3. Per-call variation (an addition): a deterministic LCG draw scales the centre by +-8 % and the syllable rate by +-12 %. reset() restarts the LCG.
4. Chirp depth 0.30 instead of 0.20.
5. Makeup 2.8*(1 + 0.8*SWARM^2) instead of 1.5, with a soft clip at +-1.5 on the wet sum only. SWARM 1 sits about 5 dB under dry, not 13 dB.
6. Dry = 1 - 0.9*SWARM^2 instead of 1 - 0.9*SWARM.
7. Envelope limits are per sample (rise of at least 5.8 ms, 11.6 ms for the bass; fall of at least 12 ms, 25 ms for the bass). Filter f and q are ramped per sample.
8. The call and 'dub' envelopes are latched state that decays with the creature's phase advance, instead of exp(-th/tau) recomputed from the phase. Free-running they are identical. Under startles they cannot be cut or re-raised. The dub latches once per call.
9. The startle adds a firing zone: a creature past 0.9 cycle calls at once on a note-on. The sin pull for the others gets a +0.02-cycle forward bias. Both are deterministic.
10. Detune is scaled by (1 - 2.4*max(K,0)), so SYNC 1 is one tight heartbeat. Without this it is a 46 ms flam, which fails the spec's own 30 ms acceptance.
11. The default SYNC is 0.2 instead of 0.8, so the default is the rotating hocket rather than a multiband pump.
12. The spec says effects cannot publish a picture. They can, and this one does: the ring, the call envelopes and the call history.

### Review

Not approved at first; the fixes are described above. The concept is remarkable, and most of it was built cleanly. I ran the lab myself under a separate key, swarmrev. CHECK PASSED with 0 failures and 0 warnings, exact bypass, peak 1.18 and a tail at -138 dB. Bench median is 0.66-0.68 % and the 95th percentile 1.4-1.75 %. The worst-block outliers (88-295 %) are device contention: RuinEffect, benched as a control, showed 437 %. Tour levels: -14.8, -14.1 and -14.4 dB, with no DC. The scope picture is excellent. At SYNC 0 the heat map shows a textbook four-step rotating staircase with the creatures spread to four corners of the ring. At SYNC 0.8 they clump into one burst with the mean-field arrow. My Python port of the exact code confirms a hocket gap cv of 0.20, independent phasing at 0.5, and R 0.98-0.99 clusters above 0.75. Syllable croaks, per-call variation and chirps make the calls sound like creatures rather than gate blips, and the code is real-time clean. Approval is blocked by one fixable defect. At high SYNC, sequenced or fast notes make the startle cut the 'dub' with a 3 ms fall: 0.26-0.5 envelope drops, a bass click with small blocks, at the default SYNC 0.8 too. A slower fall (about 12 ms, 25 ms for the bass) plus a latched dub envelope fixes it. To make it more remarkable: (1) let a note-on fire any creature that is about to call, so playing gets an instant answer instead of off-beat calls for several seconds; (2) tighten SYNC 1 into a true single heartbeat by shrinking the detune as K grows; (3) consider a default SYNC around 0.25 (swung hocket), since the rotating four-band, two-channel hocket is the most distinctive sound here and 0.8 reads more like a multiband pump; (4) at SWARM 1 the RMS sits about 9 dB under dry, so a little more makeup into soft_clip on the wet sum would keep it from feeling like a level drop.

### Polish after review

- Integration: the synth now reports every note start through StereoEffect::note_start(), including notes re-struck while the gate stays held (LATCH, DRONE, slides between steps), so the colony learns its tempo from them and is startled by them (the "legato is invisible" issue below the review is resolved). The gate edge still counts too, for hosts that only pass the gate (the lab).
- Default SYNC in the instrument is 0.2 (the rotating hocket), as this builder recommended.

### Known issues

- Bypass stays alive in the instrument for 45 s at most. The swarm keeps running (clocks, learning, startle, picture) only while process() is called, as it is with amount 0. Synth::render goes on calling process() for kFxHotBlocks (45 s) after the amount falls to 0.0005 or less, then calls reset() and stops; a synth that falls asleep resets it sooner. In the instrument, the learned tempo and phases therefore live on while SWARM is at 0, and are lost after 45 s. On re-entry after that, the swarm restarts from its deterministic start state. That is musically fine, but the 'stays in step while bypassed' idea holds only within those 45 s.
- The bench worst-block figures (90-180 % this run) come from device contention with other engineers' jobs. The per-block work is constant; the median is 0.74 % and the 95th percentile 1.5-1.9 %. Re-bench on an idle device if the worst figure matters.
- The scalar (non-NEON) fallback was updated in the same way (it uses the scalar wet_clip), but the lab builds only the NEON path, so this run did not compile or measure it. Earlier it cost 4.2 %, above the 3 % budget. The instrument builds with NEON.
- The lab's fixed 2 Hz gate cannot exercise sequencer-rate or free (no notes) behaviour. The no-notes hocket, the SYNC 1 spread and the envelope falls under fast note-ons were verified with the control-rate Python model of the new code, not in audio.
- Hocket evenness drops when notes are slow, about 0.5 s apart (gap cv 0.41 at SYNC 0 and 0.5 at the default 0.2), because each note pulls everyone towards calling. With 16th notes it is 0.22-0.37.
- At SWARM 1 the wet sum is soft-clipped at 1.5. Peaks reached 1.41 in the lab, so loud resonant material is gently saturated there.
- Nobody has listened to it yet: makeup, the clip, the firing zone and the default SYNC were tuned from numbers and pictures only.
