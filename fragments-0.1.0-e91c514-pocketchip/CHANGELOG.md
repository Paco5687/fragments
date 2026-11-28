# Changelog

## Unreleased

- **Anyone with a PocketCHIP can install it (2026-11-27)** — until now
  FRAGMENTS could only be installed from a development server.
  - `install.sh`, run on the PocketCHIP itself: compiles if it is in a copy of
    the source, runs the self-test, asks for sudo once and performs the same
    root-owned install as `scripts/deploy.sh`. `--check` stops before the
    install.
  - `scripts/package.sh` makes a release package of the programs as built on
    the device, with the appliance scripts, `install.sh`, the licences and
    the guides, so a PocketCHIP needs no compiler and no packages.
  - Four guides: `docs/INSTALL.md` (three ways to install, trying it, booting
    into it, removing it), `docs/UPDATING.md`, `docs/CHIP-SETUP.md` (what a
    PocketCHIP needs today, now that its maker's servers are gone: power,
    sound, Wi-Fi, passwords, SSH, the clock, packages, reflashing; each
    statement marked as tested here, documented by the maker, or reported by
    other owners, with sources) and `docs/TROUBLESHOOTING.md`.
  - The `fragments` command now runs `--version`, `--diagnostics`,
    `--selftest`, `--bench`, `--help` and `--restore-tty` directly, so their
    output reaches the terminal they were typed in, also over SSH and while
    the desktop or the instrument is running. Before, it sent them to the
    instrument's own screen, where nobody could read them.
  - FRAGMENTS has still been installed and played on one device only; the
    guides say so, and what is known to fit only its image.
- **A listening page (2026-11-27)** — <https://paco5687.github.io/fragments/>
  plays the README's sounds in the browser, because GitHub shows the README
  without its audio players. `tools/listen_page.py` makes `docs/index.html`
  from the README's own text and tables (nothing is written twice), in the
  instrument's colours: every factory sound and the GENERATE take with a
  player and its spectrogram, a playhead that runs across the picture, a click
  on the picture to play from that point, and the sixteen engine pictures.
  `scripts/readme-media.sh` now also makes MP3 copies with the device's LAME
  library, for browsers that cannot play Ogg Vorbis. No scripts or fonts are
  loaded from anywhere else.
- **Open source (2026-11-27)** — FRAGMENTS is published under the MIT licence
  (`LICENSE`). Before publishing, the documents lost what belonged to one
  person's set-up: a device's network address and host-key fingerprints, notes
  on the state of its passwords and SSH, and paths into the development
  machine's scratch folders. The public history starts here.
- **Round pictures are round (2026-11-27)** — ACCORD, MORPHO, SPIRAL and FROST
  drew their pictures for the prototype's 468 x 186 pad, but the TOUCH pad is
  474 x 203, so their circles came out about 8 % taller than wide. They now
  take the pad's shape from one constant, `kPadAspect` in
  `src/audio/engine.h`. The effects' pictures were right all along: the FX
  pages keep a 468 x 186 box for them. `tools/scope2png.py` draws an engine
  at the pad's size and, with `--fx`, an effect at its box. Only the pictures
  change, not the sound.
- **The documents follow the code, and there is no speaker (2026-11-27)** —
  gathering the README's facts showed about sixty places where the manual,
  the architecture and benchmark notes, the development and boot guides,
  some module notes, this changelog and the code's comments had fallen
  behind the code. Each was checked against the code and corrected, and each
  correction checked again by a second reviewer; measured values stay as
  measured, and past entries and design sections stay as history.
  - The PocketCHIP has no built-in speaker: its sound leaves through the
    headphone jack. The module's design notes assumed a small mono speaker,
    and the manual, the architecture notes and the README repeated it. They
    now say so, and the design notes carry a dated correction.
  - The program's own texts: `--demo` says the run log is still written,
    `--data-dir` that phrases and MIDI exports move too, `--diagnostics`
    that PAUSED means the instrument is playing, and two self-test labels
    give the limiter's −3.1 dBFS knee and what the engine stress test really
    turns up.
- **A README with pictures and sounds (2026-11-27)** — `README.md` is now a
  full guide: the 24 factory sounds as Ogg Vorbis samples (a player, a plain
  link and a spectrogram each) and a GENERATE take, all nineteen demo
  screens, the pad with each of the sixteen engines, the effects chain, a
  short manual written from the code, the hardware, installing, developing
  and an updated status. Its facts were gathered from the code and checked by
  independent reviewers; where a document and the code disagree, it follows
  the code. The new `scripts/readme-media.sh` makes every picture and sound on
  the device from the installed release, into `docs/media/` (about 6.4 MB):
  no sound, a scratch HOME so nothing of the player's is touched, and the lab
  lock. `scripts/sync.sh` no longer copies `docs/media/` to the device.
- **Merged, reviewed and fixed together (2026-11-27)** — the second batch,
  the first-batch pause fixes, the transparent limiter and the diagnostics
  fix below were each built and tested on its own branch, then merged (only
  this changelog conflicted). A review of the combined code (five areas,
  every finding checked by a second reviewer) confirmed five code defects
  and a dozen out-of-date documents. All are fixed, each fix checked again
  by a third:
  - Playing over a take no longer clips. Take playback is added after the
    limiter, and since phase 4 a hard clamp flattened coinciding peaks by
    2–5 dB; the hotter new limiter made that more frequent. Now the sum is
    left exactly as it is unless it is louder than the louder of the two
    (and than −3.1 dBFS), and only that overshoot is bent over with the
    limiter's curve into the room left below full scale. The live sound or
    a take alone passes bit for bit, nothing switches when a take starts or
    stops, and the sum never goes beyond full scale.
  - WIRES: a note after a pause that did not reach sleep (the same note
    again, a tap at another pad height, a note late in a long release)
    started 13–17 dB too quiet and without its gust, because the output
    normaliser kept the last note's peak. It now starts as after a sleep,
    below MIDI 89; in the whistle range the old whistle sounds on through
    the release, so a note there is left alone (wires.md, known issue 8).
  - HIVE: the scent memory evaporated through the silence the synth
    renders while it stays awake, so with the effects on a pause erased
    most of it (×0.14 after 10 s with a page-2/3 effect). It now ages only
    while a note is held and for 1 s after.
  - FROST: a note after such a pause played the previous note's last cycle
    at the old gain until the first wrap; it now starts from the new
    crystal, as after a sleep.
  - FX page 3: CATMAP's TWIST readout names the map the effect really
    plays (it follows the effect's hysteresis), and a restarted CATMAP
    takes its map from TWIST afresh.
  - `--diagnostics` reports a sound card held by another program (normally
    the running instrument) as BUSY and leaves the exit status alone, so
    `scripts/test.sh` passes while the instrument runs and notes the
    untested card as INFO; any other audio, display or input problem still
    fails.
  - `.gitignore` covers Claude Code's session worktrees
    (`.claude/worktrees/`): untracked, they made every build from the main
    checkout "dirty", and `deploy.sh` noted each as an uncommitted build.
  - Documents brought up to date: the manual's and README's counts, the
    architecture's file map, the module notes' known issues, the Synth CPU
    table (re-measured on the merged build: ROOM with every effect on all
    three pages 17.0 %, everything about 0.75 points cheaper than with the
    old limiter).
  - Known, not changed: XRUN's silent dropouts can make ACCORD restart its
    oscillators over an audible release (accord.md, known issues).
- **A transparent output limiter (2026-11-26)** — not heard yet; judged
  from measurements only ([BENCHMARKS.md](docs/BENCHMARKS.md#output-limiter-2026-11-26)):
  - The old limiter, `soft_clip` on every sample, has no linear part. It
    coloured every engine and effect at every level: third-order distortion
    at −31 to −41 dB on the factory sounds at the default volume. In the
    module's second batch it put products at −39 dB on SPIRAL's pure sines
    and GHOST's missing fundamental back at −42 dB.
  - The new one, `output_limit`, is exactly linear up to −3.1 dBFS and bends
    only what goes above, with the same curve squeezed into the last 3 dB,
    so it still reaches full scale smoothly (at +4.1 dBFS). It has no memory,
    so it cannot pump or click, and NaN becomes silence. At the default
    volume 18 of the 24 factory sounds come out bit for bit and the other six
    bend only their loudest peaks (−53 dB or less); GHOST's lost harmonics
    stay at its own floor (−105 dB and below). Everything is 0.1–0.4 LU
    louder; at full volume about 1 LU louder, about as saturated, slightly
    harsher in the most driven peaks.
  - A gain-riding peak limiter was measured and rejected: at full volume it
    pumped on every factory sound and made the top of the volume control
    up to 5 LU quieter.
  - Cheaper: about 0.75 points less CPU in every case of `--bench` (PURE
    alone 4.2 → 3.4 %), because the old curve divided twice per frame.
  - `--old-limiter` brings the old curve back, live or with `--render`, to
    compare by ear. `--selftest` checks the new curve, and the lab's WAV
    writer uses it.
  - To listen for: at the default volume pure tones should lose a faint
    rough haze (SINE CHOIR, PURE LEAD, GLASS BELL; SPIRAL, HIVE and GHOST in
    the second batch), and GHOST's phantom low note should sound more like
    a phantom. Nothing should get quieter or click. At full volume, check
    that the saturation is no harsher than before.
- **The strange module, second batch (2026-11-26)** — not heard yet either;
  judged from spectrograms, pictures, numbers and harnesses on the device:
  - Seven engines: WIRES (an Aeolian harp: wind locks three waveguide wires
    onto their overtones, with overblowing hysteresis and harmonic chords),
    HIVE (twelve sine birds flock to the note's overtones and to a memory of
    the notes you just played), SPIRAL (a playable Shepard-Risset staircase
    that rises or falls forever and lands back in key), GHOST (notes whose
    pitch is never physically there: residue pitch, a phantom octave,
    Huggins dichotic pitch), BOUNCE (a ball on a table vibrating at the
    note: undertones, chaotic growl, a bouncing rhythm), FROST (a coupled
    map lattice as the waveform, grown from the instrument's own memory),
    BITROT (one page of MLC flash whose charge leaks, healed or mutated by
    ECC).
  - Three effects on a new third effects page: CATMAP (the last 1.45 s
    scrambled by Arnold's cat map; it dreams ten passes and comes home),
    ZENO (a Risset eternal accelerando tremolo), XRUN (the machine's own
    dropouts played on purpose: a frozen buffer buzz, then a 2x catch-up).
  - The five page-2/3 effects form one chain after the reverb (RUIN → SWARM
    → CATMAP → ZENO → XRUN), each with its own amount and second control, all
    usable at once; three more Y-axis targets; settings format version 4
    (older files load with the third page off).
  - UI: a 4 × 4 engine picker; FX page 3 shows the effect you last touched,
    with its picture; a centre mark on sliders whose middle means "still"
    (SPIRAL's CLIMB, ZENO's RUSH); the FX light flashes amber on each of
    XRUN's deliberate stalls (the red XR counter still counts only real
    dropouts); 24 preset slots with eight new factory sounds (AEOLIAN,
    MURMURATION, ENDLESS, SUB GHOST, UNDERTONE, BOILING ICE, LEAKY PAGE,
    CAT DREAM).
  - Each module was reviewed independently and the review's verified fixes
    were applied (each design file ends with its review and polish notes).
    Five reviews found a major defect, all fixed: WIRES ticked on every
    glide, GHOST clicked on a same-pitch re-tap while a control moved, HIVE
    clicked (and placed the flock around the old note) on notes started in
    a release tail, CATMAP muted its echo for seconds after every pause,
    FROST missed the memory "fossil" after a pause with effects on.
  - Lab: builds, renders and checks run at nice 19 and only a benchmark at
    normal priority; the block-size check gives each pass a fresh engine
    (engines may keep state across `reset()` on purpose); check and render
    report a per-channel peak (|mid| + |side|) as well.
- **The strange module (2026-11-26)** — not heard yet; every sound was judged
  from spectrograms, pictures and numbers only:
  - Five engines: THROAT (Tuvan overtone singing: a drone whose whistle walks
    the harmonic series, and a growl that period-doubles into kargyraa and
    chaos), MORPHO (a living reaction-diffusion organism as the oscillator,
    born from the instrument's own recent sound), ROOM (Lucier's *I am
    sitting in a room*, played: the instrument's past re-sung through a
    resonant room tuned to your note), NAND (chip waves burned into a
    simulated flash page that rots bit by bit), ACCORD (one finger, two
    voices pulled into just intervals by a circle map).
  - Two effects on a second effects page: RUIN (a Basinski-style
    disintegrating tape loop of everything you play) and SWARM (four
    Kuramoto-coupled creatures that call the mix's bands in their own
    rhythm, from frog hocket to heartbeat).
  - Engine interface v2: one allocation point (`init`), a stereo side
    signal, the instrument's last 11.9 s as a memory ring, and a live
    picture published lock-free and drawn behind the pad.
  - UI: an engine picker (3×3) in the SOUND panel, FX page 2 with the
    effects' pictures, Y-axis targets for both effects, 16 preset slots with
    eight new factory sounds (SYGYT, KARGYRAA, MITOSIS, HEARTBEAT, I AM
    ROOM, BELL ROOM, BIT ROT, FROG CHOIR). Settings format version 3.
  - `tests/lab` and `scripts/lab.sh`: an offline DSP lab on the device
    (render, 189 extreme-setting checks, tails, CPU) used to build all of it.
  - Seventeen designs were written (`docs/module/`); seven were built.
- **The first five engines after a pause (2026-11-26)** — the synth re-aims a
  silent voice (snaps pitch and macros below -80 dB) without resetting the
  engine until it sleeps, and while awake keeps writing silence into the
  memory ring. Audited with a harness around the real synth on the device;
  details in each engine's as-built notes:
  - THROAT starts such a note as after a sleep: its whistle no longer slides
    in from the last note's harmonic.
  - MORPHO no longer carries the last note's gain, warp and table into the
    next one, and grows its creature from the sound before a pause even when
    the four seconds back are silence.
  - ROOM's next note no longer fades out after a silent past: its input
    levels are taken afresh instead of from the last phrase.
  - NAND finds the last sound anywhere in the memory, not only in the last
    4 s, so a pause with the effects on no longer burns a ROM page; its new
    page starts clean.
  - ACCORD's notes after such a pause start from its known state again.
- **Stability audit (2026-11-26)** of the whole project and the device's
  configuration; everything confirmed was fixed except where noted:
  - Flash health daemon: paused only while someone is actually playing (a
    pipe from the instrument to the root helper), never for days. The flash
    is already showing retention loss (30 blocks past the daemon's bit-flip
    thresholds), so its sweeps matter. The helper checks the target is the
    root-owned `/usr/sbin/ubihealthd` before every signal, bounds every VT
    wait to 2 s and ignores SIGPIPE.
  - Recordings: a take that ended 13.5–27 h after the previous one could be
    discarded (32-bit position wrap) — fixed; takes are written as
    `.wav.part` and recovered after a power cut; automatic capture stops below
    500 MB free and nothing is written below 200 MB (the root filesystem is
    shared with the system); automatic capture pauses after 20 minutes
    without a touch or key press; at 5 % battery takes are written at once;
    the library keeps the newest 512 takes, not the first 512.
  - Power button: `enable-boot` now installs a udev rule so a short press
    shuts down cleanly outside the desktop (it did nothing before).
  - SSH: new `fragments-appliance secure-ssh` / `open-ssh` (keys only, no
    root logins, validated with `sshd -t`, original saved).
  - Deploy: refuses binaries that were not built from the synced source
    (`build/BUILT_ID`); dirty trees get a content fingerprint in their id.
  - Sound: effects switch on and off with a one-block crossfade and are
    cleared when the synth sleeps (no stale echo replay); DRIVE has no
    threshold click; DRIFT's wander timers count samples (block-size
    independent); a stopped phrase no longer swoops the pitch.
  - Settings: values are parsed as doubles, NaN/inf and absurd numbers are
    ignored; seeds keep full precision; MUTATE no longer creeps toward empty
    or crowded phrases.
  - UI: switching modes mid-gesture releases the old screen's touch; loading
    a phrase slot refreshes the pad.
  - Scripts: `setup-target.sh --system` explains instead of failing as root;
    `lab-out/` is not synced to the device; `test.sh` runs everything except
    `--diagnostics` with the null audio device, counts recordings correctly
    and checks all 17 screens (18 since the second batch); the desktop waiter survives SIGHUP.
  - Documented, not changed: the daily `systemd-tmpfiles-clean` and the
    06:25 UTC `cron.daily` (locate database) can cause a dropout while
    playing ([docs/HARDWARE.md](docs/HARDWARE.md)).
- **Second review (2026-11-26), of the fixes and the module's integration**
  (five reviewers, one skeptic per finding):
  - Critical, caught before it shipped: the settings field table had 64
    slots and the module needs 70. Loading any settings file overwrote the
    quit flag and the saved console state, so the instrument would have
    quit at start with the console left in graphics mode. The table is now
    sized with room to spare, bounds-checked, and the self-test round-trips
    every engine's controls.
  - Presets and phrase slots saved by older versions load with FX page 2
    off, instead of inheriting whatever is currently set.
  - Storage below 200 MB: a take with nothing on the flash yet is no longer
    saved as an empty 0-second file reported as saved; a take dropped as
    too short no longer leaves a `.part` file that reappeared as
    "recovered".
  - Switching modes mid-press no longer loads the preset or phrase slot
    under the finger (screens get `cancel_touch()`).
  - Build scripts: a sync waits for a build in progress, and BUILT_ID is
    only written if the sources did not change during the build; the build
    id is the same whichever directory a script runs from; deploy's
    "uncommitted build" note works again.
  - The silent `null` audio device is paced to real time (it never blocks),
    so test runs no longer render and record audio as fast as the CPU can.
  - `secure-ssh` also refuses a key file with no readable key, and lists
    the keys that will still work.
  - FX page 2 effects are told about every note start (`note_start()`),
    including notes re-struck while the gate stays held (LATCH, DRONE).
  - Not changed (documented): if the very first VT switch times out, the
    root helper exits without cancelling the queued switch; low severity,
    and the helper cannot be tested without root. Also: `deploy.sh` checks
    the build id and installs without holding the build lock, so a sync and
    build from another checkout during the deploy's sudo prompt could slip
    in (do not build from two checkouts at once while deploying).
- **Final verification (2026-11-26)**: on the TOUCH pad, an engine's
  picture no longer hides the grid lines, note names and Y-axis label; the
  effects on/off crossfade lasts 256 samples however small the sequencer's
  blocks are; manual and help corrected (the mode tag steps TOUCH →
  GENERATE → CAPTURE; presets are a 4 × 4 grid, keys 1–8 load the first
  eight; what a latched note keeps when the scale changes; what `uninstall`
  leaves behind).
- **Audio hardening**: DRIVE no longer produces DC (saturating an asymmetric
  wave such as a 25 % pulse or a rotted NAND page made up to 3 % of full
  scale, which the delay's feedback could multiply); a 3 Hz DC blocker on
  the synth output, before the memory the listening engines read, catches
  anything else; the synth's and recorder's large buffers are faulted in
  before the audio thread starts (RUIN's first pass took 414 page faults on
  the audio thread before its fix).
- **Phase 5, generative music:**
  - GENERATE mode: a looping phrase shown as a step grid; NEW, MUTATE, UNDO
    (16 levels), EVOLVE (self-mutating every second pass), tap-to-transpose.
  - Deterministic generator with five methods (walk, motif, arpeggio, call
    and response, weighted) and six shaping controls; one seed plus settings
    always reproduces a phrase.
  - Phrases are scale steps: key, mode and octave changes re-voice a playing
    phrase. Sound keys and presets work while it plays.
  - Sample-accurate sequencer in the audio path (steps start within 16
    samples of their time).
  - Eight phrase slots storing notes, seed, key, scale, tempo, sound and
    shape; the phrase on screen is restored at the next start.
  - Standard MIDI File export of a phrase.
  - Takes recorded from a phrase are marked GENERATE and carry the seed.
  - Mode tag / TAB now cycle TOUCH, GENERATE, CAPTURE.
  - Installed on the appliance (release 3998b49); not yet heard.
- **Phase 9, appliance mode** (installed by the owner on 2026-11-25; the
  device boots into the instrument and the round trip to the desktop works):
  - `scripts/deploy.sh` installs a root-owned release under `/opt/fragments`
    with `fragments` and `desktop` commands and a validated password-less
    sudo rule for the two root helpers; `rollback.sh` switches back.
  - `fragments-vtrun` narrowed for password-less use: the command always runs
    as the caller, only `ubihealthd` may be paused, plus `--activate` and
    `--check`.
  - The instrument and the desktop are mutually exclusive; `desktop` starts
    the existing LightDM session unchanged and returns to the terminal when
    it is logged out.
  - `scripts/install-boot.sh` / `restore-desktop.sh`: boot to tty1 with
    auto-login and a once-per-boot, never-over-SSH start hook with a 3-second
    bypass; three reversible changes, originals saved.
- **Phase 4, capture:**
  - Automatic capture: anything played for more than two seconds becomes a
    take, starting three seconds before the first note and ending after four
    seconds of silence. Manual recording with the same run-up. All four
    values are adjustable.
  - Takes are 16-bit stereo WAV plus a text sidecar with time, mode, engine,
    key, scale, range, tempo, preset and the complete sound settings.
  - CAPTURE mode: list, playback (mixed over live playing, never re-recorded),
    favourites, rename from the keyboard, delete with confirmation, storage
    information. Mode tag in the title bar and TAB switch modes; a record
    light shows armed / recording.
  - Takes are held in memory while music sounds and written to flash in quiet
    moments, after measuring that flash writes cause audible dropouts.
  - Title bar shared between modes.
  - `scripts/install-launcher.sh`: a `fragments` command and a desktop icon on
    the PocketCHIP, so it can be started without SSH.
  - Not yet used by hand.
- **Sound** (after the first play test found PURE "very single tone"):
  - Three new engines: GLASS (phase-modulation bells with a strike envelope),
    DRIFT (three band-limited saws that wander), DUST (crushed tone and
    pitched noise). Each engine has three controls and remembers them.
  - PURE reworked: SHAPE now goes from sine to a rounded square, and it gains
    vibrato.
  - Stereo chorus and a feedback-delay-network reverb; the output is now
    stereo.
  - Eight factory presets built into the program; a slot only becomes a file
    when you save your own sound there.
  - SOUND and FX are separate panels with larger sliders; pitch mode moved
    into the RANGE panel; keys E (next engine) and X (effects panel).
  - Settings format version 2, with migration from version 1.
  - `--render DIR` and `tools/analyze_wav.py` for checking sounds numerically.
- **Battery and charging indicator** in the title bar, read directly from the
  AXP209 power chip (read-only).
- Heard on the device and approved ("much better").
- Audio dropouts traced: `ubihealthd` reads one flash block every 42.3 s and
  freezes all user processes for 200–450 ms. The image's battery script, which
  writes to NAND every 3 seconds, was suspected first and cleared; it is
  still needless wear and has not been changed.
- `fragments-vtrun -p NAME` pauses a process for the session and guarantees it
  is resumed (guardian process); the launcher uses it for `ubihealthd`.
  Approved by the owner and confirmed: one underrun in a 259 s session, worst
  block 20 ms, against a dropout every 42 s before.
- **Phase 3, core instrument** — new `fragments` binary:
  - TOUCH mode: XY pad with scale-locked, chromatic and free pitch; 12 keys;
    15 scales and modes; octave and width; eight Y-axis targets; hold, latch
    and drone; control strip and panels sized for 480×272.
  - PURE engine (sine/triangle morph, added harmonics), amplitude envelope,
    glide, and a degree-based note model so held notes follow key and mode
    changes.
  - Effects: drive, resonant low-pass, feedback delay, output soft limiter;
    one switch bypasses them.
  - Persistence: versioned settings file with debounced atomic writes; eight
    presets with the previous version kept on overwrite.
  - `--diagnostics`, `--bench`, `--selftest`; keyboard shortcuts and an
    on-screen shortcut list.
  - Audio output split from the sound source (`AudioOutput` / `AudioSource`);
    the audio thread runs the FPU in RunFast mode.
  - Not yet played or heard on the device.
- Touchscreen calibration: `--calibrate` (five targets, least-squares fit,
  saved atomically to `~/.config/fragments/touch.cal`) and `--selftest`.
  Added after the physical test showed the X11-derived default is 2–3 mm off;
  confirmed accurate on the device after calibrating.

## 0.1.0 — 2026-11-25 — hardware validation prototype

- Development environment: dedicated SSH key and `pocketchip` host alias,
  repository, sync/build/test/logs/backup/export/deploy/rollback scripts.
- Hardware discovery report and design consequences.
- `fragments-proto`: direct framebuffer UI, evdev touch and keyboard, ALSA
  sine/phase-modulation voice with smoothed pitch, timbre and amplitude,
  clean ESC exit with console restore, per-run log.
- `fragments-vtrun`: switches to a spare virtual terminal, runs a command as
  the normal user, and always switches back.
- Physical test passed on 2026-11-25: picture, touch, keyboard, sound, VT
  switch to and from the desktop, ESC and timeout exits. Still open: touch
  accuracy at the targets, and 1–2 audio underruns per run.
