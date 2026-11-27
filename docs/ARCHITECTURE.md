# Architecture

This describes the instrument as built and the decisions behind it, several
of them first made for the hardware prototype (`src/proto/`). What applies
only to the prototype is marked as such, and so are planned parts.

## Layers

```
src/app/main.cpp          the instrument: setup, event loop, shutdown, log, --bench/--selftest
src/app/touch_mode        TOUCH mode: pad, control strip, panels, keyboard shortcuts
src/app/generate_mode     GENERATE mode: phrase grid, new/mutate/undo/evolve, shape panel, slots, MIDI export
src/app/capture_mode      CAPTURE mode: recordings list, playback, rename, delete, setup
src/app/header            the shared title bar: mode tag, record light, meter, battery
src/capture/recorder      Capture: history ring, take detection, memory spool, disk thread, playback
src/capture/library       recordings folder: metadata, favourites, rename, delete
src/audio/synth           voice + envelope + effects + output stage (an AudioSource)
src/audio/sequencer       plays a phrase on the synth, splitting blocks at step boundaries
src/core/phrase           phrase model, seeded generator (five strategies), mutation, transposition
src/core/midi_file        Standard MIDI File export;  src/core/phrase_store = phrase slots
src/audio/engine.h        SoundEngine interface (v2: init, side signal, memory ring, scope picture)
src/audio/engines         PURE, GLASS, DRIFT, DUST
src/audio/module.h        the module: where the engines and effects below are registered
src/audio/eng_*           THROAT, MORPHO, ROOM, NAND, ACCORD, WIRES, HIVE, SPIRAL, GHOST, BOUNCE, FROST, BITROT (one engine per file pair)
src/audio/effect.h        StereoEffect interface for effects pages 2 and 3
src/audio/fx_*            RUIN, SWARM (page 2); CATMAP, ZENO, XRUN (page 3)
src/audio/fx.h            drive, resonant low-pass, delay, chorus, reverb, parameter mappings
src/ui/scope_view         draws an engine's or effect's live picture behind the pad / on FX pages 2 and 3
src/platform/flash_daemon asks the root helper to pause the flash health daemon only while playing
tests/lab/                offline DSP lab: one engine or effect, rendered, checked and timed on the device
src/core/scale            scales and the degree-based note model
src/core/settings         persistent state and presets (versioned text, atomic writes)
src/ui/widgets            buttons, choice grids, sliders
src/gfx/                  Surface (XRGB8888 backbuffer + dirty rect), primitives, fonts
src/platform/fb           /dev/fb0: query, mmap, present dirty rectangle
src/platform/input        evdev: discovery by capability, touch state machine, keys
src/platform/audio        AudioOutput: the ALSA thread; calls an AudioSource per period
src/platform/console      VT graphics mode, termios, signal handling, restore
src/platform/touchcal     calibration fit and config file
src/platform/battery      AXP209 fuel gauge and charge state (read-only I2C)
src/proto/                hardware validation prototype and its calibration screen
src/tools/vtrun.c         root helper: switch VT, drop to the user, always switch back
```

## Threads

| Thread | Does | Must never |
|---|---|---|
| Audio | render one period, blocking `snd_pcm_writei`, recover from underruns | allocate, lock, touch files |
| Main/UI | `poll()` on input, map to parameters, redraw ≤ 30 fps when dirty | block the audio thread |
| Disk | watches the audio history, decides when takes start and end, writes them to flash when it is quiet, reads files for playback | be waited on by the audio thread |

The UI and the audio thread share no locks. The UI steers the synth through
an array of `std::atomic<float>` parameters (lock-free on ARMv7), normalised
0..1 except the pitch (a MIDI note number), the engine number and a note
counter that changes with each new note, and hands the sequencer its phrase
through one atomic per step. The audio thread reports its level, load and
underruns through atomics and its pictures through a sequence lock
(`ScopeBox`, below); everything the synth plays reaches the disk thread, and
a take being played back comes the other way, through lock-free rings
(`capture/ring.h`). There is no event queue: the voice is monophonic and the
sequencer runs on the audio thread itself. Polyphony would need a small
lock-free FIFO for note events.

## Decisions

**The audio path is a chain of wrappers.** `Synth` ← `Sequencer` ← `Capture`,
each an `AudioSource` around the one before. The sequencer is transparent
when stopped; when playing it renders the synth in pieces that end exactly
at step boundaries and note ends (at least 16 samples, unless the block ends
sooner), so timing does not depend on the block size. It reads the phrase
from one atomic per step; a phrase edited mid-loop is simply heard from the
next step.

**Phrases are deterministic and stored as scale steps.** One 24-bit seed plus
the SHAPE settings always give the same phrase; rhythm and pitches draw from
separate random streams so that changing a pitch control leaves the rhythm
alone. Steps hold scale indices, so key, mode and octave changes re-voice a
phrase instead of invalidating it, and the same indices go to MIDI export.
A phrase file is the notes plus the complete settings text.

**Capture is a tap, not a stage.** `Capture` wraps the synth as an
`AudioSource`: the audio thread copies each finished block into a 12-second
history ring and does nothing else. The disk thread reads that history by
absolute position, which is what makes pre-roll free (a take simply starts
three seconds before the note that triggered it) and lets "is this worth
keeping?" be answered before anything is stored. Playback is mixed in after
the tap, so a take is never recorded twice. Both the take and the live
sound have already been through the limiter, so the sum is left exactly as
it is unless it is louder than the louder of the two and than the knee:
only that overshoot, where peaks of the same sign coincide, is bent over
with the limiter's curve into the room left below full scale
(`limit_mix16`). A take or the live sound alone passes bit for bit, nothing
switches when a take starts or stops, and coinciding peaks are rounded off
instead of being clipped flat.

**Nothing is written to flash while music is sounding.** Measured on the
device: writing a take as it was played gave 18 underruns a minute, because
any sizeable NAND write freezes every process (see BENCHMARKS.md). Syncing
in small pieces only reduced it. So takes are spooled in memory, 256 kB at a
time, and committed in 64 kB steps only after 1.5 s of silence, with every
write followed by a sync so that the kernel has no deferred flush to spring
later. On exit the sound is stopped first and the rest is written afterwards.
The honest cost is that a power cut loses whatever had not been written yet;
the manual says so. A take is written as `NAME.wav.part` with its header
brought up to date at every step and renamed when complete, so a take cut
short by a power cut is recovered on the next start instead of being left
as a broken file. At 5 % battery, or with more than 96 MB or seven takes
waiting, the takes are written regardless. The settings are written five
seconds after the last deliberate change, and a preset, a phrase or a MIDI
export as soon as the player asks for it, whether or not anything is
sounding.

**All timing in capture is counted in audio frames, not wall-clock time.**
Pre-roll, timeouts and minimum lengths are frame counts over the history, so
the logic is deterministic and the self-test can feed it audio faster than
real time and still check take lengths to within a block.

**A take's sidecar holds the whole sound.** The `.meta` file ends with the
same text as the settings file, so any recording can be turned back into the
patch that made it.

**Direct framebuffer on a text VT.** X on this device scans out a DRM buffer,
so `/dev/fb0` is only visible from a text console. The process puts its VT in
`KD_GRAPHICS` (stops fbcon drawing and blanking) and restores `KD_TEXT` on
every exit path, including fatal signals. `--restore-tty` and `fragments-vtrun`
cover the one case a process cannot handle itself, `SIGKILL`.

**Exclusive input grab.** `EVIOCGRAB` on the touchscreen and keyboard keeps
keystrokes from also being typed into the shell underneath. If no keyboard is
found the instrument exits by itself after 60 s (the prototype after 30 s)
rather than trapping the user.

**Devices by capability.** The touchscreen is "absolute X and Y plus
BTN_TOUCH"; a keyboard is "has ESC, Q and A" (which excludes the power
button). Event numbers are never hardcoded. Extra USB keyboards are picked up
automatically, but only those present at start-up: the devices are looked
for once, when the program starts, so one plugged in later is not seen.

**Integer per-sample audio path (the prototype).** The prototype's test voice
uses a 32-bit phase accumulator, a 2048-entry Q15 sine table with linear
interpolation and Q15 gain; floating point is used once per block for
smoothing and `exp2f`. Measured cost: ~0.6 % of a block per voice. The
instrument kept the 32-bit phase and the interpolated 2048-entry table but
computes in float (see *Float DSP in RunFast mode* below).

**Smoothing in two stages.** Pitch, timbre controls and amplitude are
one-pole smoothed per block, then ramped linearly per sample between block
endpoints, so neither touch jitter nor block boundaries are audible as steps.
In the instrument the time constants are the player's GLIDE (10 ms to 0.5 s)
for the pitch, 20 ms for the three engine controls, and the player's ATTACK
(1 ms to 2 s) and RELEASE (5 ms to 4 s) for the amplitude, with 4 ms for the
fade when the engine changes; the prototype's are fixed (pitch 12 ms, timbre
25 ms, attack 6 ms, release 90 ms). A note that starts from silence snaps to
the new pitch instead of gliding from the previous touch.

**Clean stop.** Shutdown fades the output over one period (5.8 ms), drains
ALSA, blanks the framebuffer, releases input, restores the console, then
prints its summary.

**Calibration as four numbers.** Raw value at the left, right, top and bottom
screen edges, fitted per axis from five tapped targets and stored in a
versioned text file written atomically. See [CALIBRATION.md](CALIBRATION.md).

**No privileged instrument.** `chip` already has `video`, `input` and `audio`.
Root is needed only to give the instrument its own virtual terminal and to
pause the flash health daemon while it plays, and that lives in a ~400-line
helper that drops privileges before running anything.

**One log file per run, written at exit.** Logging never writes to NAND while
playing.

**Sound source separate from the output.** `AudioOutput` owns ALSA and the
real-time loop and asks an `AudioSource` for one period at a time. The same
`Synth` object is driven by ALSA when playing and by a plain loop in `--bench`
and `--selftest`, so what is measured and tested is exactly what plays.

**Engines make tone; the synth does the rest.** A `SoundEngine` gets a phase
increment, three macro controls ramped across the block and a new-note flag,
and writes mono float samples. The chain is engine (+ side) → envelope →
drive → filter → delay → chorus (mono to stereo) + side → reverb → RUIN →
SWARM → CATMAP → ZENO → XRUN → memory tap → volume → limiter. Switching engine fades the old one out
over a few milliseconds first. Pitch smoothing, envelope, effects, volume and
limiting are shared, so each new engine is small and those stages work the
same way for every engine. Engines can still differ inside their own tone:
several keep their own level control and click guards (THROAT's output trim,
ROOM's normalised loop, ACCORD restarting its oscillators only after
silence).

**Engine interface v2: memory, stereo and a picture.** Four additions made
the module's engines possible without special cases in the synth:

- `init(rate, max_frames)` is the only place an engine may allocate; it runs
  once, before the audio thread exists. An engine that cannot get its memory
  is replaced by PURE at the same index, so engine numbers in settings and
  presets never shift. `reset()` runs on the audio thread and only clears.
- An engine may write a stereo *side* signal next to its mono output; it is
  added after the chorus (left + side, right − side), so stereo engines keep
  their width through the shared chain and still fold to a sensible mono when
  the two channels are summed (the PocketCHIP has no built-in speaker; its
  sound leaves through the headphone jack).
- A `MemoryRing` holds the instrument's own last 11.9 s of output (after the
  effects, before the volume), written only while the synth is awake.
  Engines that listen to the past (MORPHO, ROOM, NAND, WIRES, FROST) read
  it, and ACCORD checks it for silence before restarting its oscillators;
  nothing writes to it but the synth.
- A `ScopeBox` lets the audio thread publish a small picture (a waveform,
  points, a heat-map grid) about 30 times a second through a sequence lock.
  The UI copies it out without ever blocking the audio thread and draws it
  behind the pad, so each engine shows what it is doing.

**The second and third effects pages are five `StereoEffect` slots.** RUIN
and SWARM (page 2), then CATMAP, ZENO and XRUN (page 3) process the stereo
signal after the reverb, in that order; XRUN, which imitates the output
buffer failing, is last. Each has its own amount and second control, and any
combination can run at once. Amount 0 from reset is an exact bypass; an
effect stays running for 45 s after its amount reaches zero so its tail can
finish, and the synth only goes to sleep after 8 s of quiet when one of them
ran. Switching the effects on or off crossfades the whole chain over
256 samples (5.8 ms), so nothing clicks.

**Every engine and effect is built and judged offline first.** `tests/lab`
compiles one engine or effect on the device with the real compiler and runs
it with no sound card: a scripted tour (24 seconds for an engine: notes,
held note with control sweeps, a phrase; 30 seconds for an effect, its input
stopping at 12), peak and NaN checks at extreme settings (189 for an engine,
25 for an effect) and in partial blocks, DC and reset-mid-note checks for
engines, bypass and tail-length checks for effects, and a 2000-block CPU
benchmark. Spectrograms and scope pictures are rendered on the development
server, so sounds can be judged without listening.

**Notes are scale steps, not pitches.** The pad stores which column is held
and derives the pitch from key, scale and range each time. Changing mode or
key re-voices a held note instead of dropping it, and GENERATE's phrases are
made of the same indices.

**Normalised settings.** Every continuous control is stored 0..1; the audio
code owns the mapping to seconds and hertz and the UI calls the same
functions for its readouts. The settings file is table-driven: unknown keys
are ignored, missing keys keep defaults, values are clamped on load, and
older versions are migrated (version 1 → 2 renamed two keys and renumbered
the Y-axis targets). Each engine keeps its own three control values.

**Pad Y is a slider.** The pad's vertical axis writes the same settings field
as the corresponding slider. A sweep does not schedule a write to NAND; only
deliberate changes do, five seconds after the last one, and on exit.

**Float DSP in RunFast mode, with a sleep state.** The audio thread sets
flush-to-zero and default-NaN. When no note is held and the echoes have
decayed below −80 dB for longer than the longest delay, the synth stops
computing and writes zeros (0.03 % CPU).

**Limiter last, and transparent at normal levels.** The output stage is a
3 Hz DC blocker, the memory tap, the volume (2v², so the default 0.6 is
×0.72 and 1.0 is ×2), the limiter and the conversion to 16 bits, which turns
the synth's full scale of ±1 into ±32000 (0.2 dB below the 16-bit maximum;
the dBFS figures here are relative to ±1). The limiter (`output_limit` in
`audio/tables.h`) passes everything up to 0.7 (−3.1 dBFS) through unchanged,
bit for bit. Above that knee the old `soft_clip` curve,
scaled into the last 3 dB, bends the signal over with continuous slope and
curvature and reaches full scale exactly at 1.6 (+4.1 dBFS). It has no
memory, so it cannot pump or click; it is monotonic, never goes beyond ±1,
and turns NaN into silence. At the default volume 18 of the 24 factory
sounds never reach the knee, and the others bend only their loudest peaks. Turning the volume up still makes
them louder, with the peaks rounded off. The lab's WAV writer uses the same
function.

Until 2026-11-26 the limiter was `soft_clip` itself over the whole range. It
has no linear part, so it added third-order distortion to everything at
every level: −31 to −41 dB on the 24 factory sounds at the default volume, a
haze of products on pure-sine engines, and the low harmonics that GHOST
removes came back. `--old-limiter` brings it back, live or with `--render`,
to compare by ear. A gain-riding peak limiter was measured too: it keeps
loud steady tones clean, but at full volume it was riding the gain for
47–86 % of every factory sound and by up to 12 dB (pumping), and it
made the top of the volume control up to 5 LU quieter. The
figures are in [BENCHMARKS.md](BENCHMARKS.md#output-limiter-2026-11-26).
`--selftest` checks the curve (linear below the knee, smooth, bounded,
monotonic, NaN-safe) and, for every engine, holds the volume, the engine's
controls and every effect fully up (the filter half open, at full
resonance) for eight seconds to check that the output stays within full
scale.

**Factory presets live in the program, not on disk.** A slot with no file
loads its built-in sound; nothing is written until the player saves there, so
an update can improve factory sounds without touching anyone's own.

**Battery by reading, never writing.** The power chip is shared with the
kernel driver, so the indicator does single-register reads every 15 seconds
and nothing else.

**The flash health daemon is paused only while someone is playing.**
`ubihealthd` freezes every process for up to half a second every 42 seconds,
and nothing in user space can schedule around a kernel-level stall. But the
flash also needs the daemon: its sweeps are what rewrite blocks whose bits are
fading. So the root launcher no longer pauses it for the whole session.
Instead it hands the instrument one end of a pipe (file descriptor 9): the
instrument, checking once a second, writes `P` when sound starts and `R`
after 20 s of quiet (an instrument nobody has touched for 20 minutes counts
as quiet), and the launcher stops and continues the daemon accordingly. A
guardian process still guarantees it is continued if anything dies, and the
launcher checks that the process it signals really is the root-owned
`/usr/sbin/ubihealthd` every time (see [HARDWARE.md](HARDWARE.md)). The
instrument itself still never runs as root.

**Appliance mode is staged and reversible.** The commands are installed
first and the boot is changed only afterwards, so the round trip between
instrument and desktop can be proven while a reboot still restores the old
behaviour. Boot changes are four small edits with the originals saved; the
auto-start runs once per boot, only on tty1, never over SSH, and can be
skipped with a key press or a flag file (see [BOOT.md](BOOT.md)).

**The root surface is two small programs.** Everything that runs as root
without a password goes through `fragments-vtrun` (its own VT, pause one
named daemon, drop to the caller) or `fragments-desktop` (start/stop
LightDM). They are installed root-owned so that a password-less rule for
them is not a way to become root.

**Test modes leave the player's settings and recordings alone.** `--demo`
runs are scripted input for remote checks and screenshots; they do not save
settings or the phrase, and record only into a folder given with
`--data-dir`. Like a normal run, though, they replace the run log
(`~/.local/share/fragments/logs/fragments-last.log`).

## Planned structure

SAMPLE mode (the GRAIN engine behind the `SoundEngine` interface), live MIDI
and looping. All seventeen of the module's designs (`docs/module/`) are now
built; each design file ends with its as-built notes and review.
