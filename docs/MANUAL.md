# FRAGMENTS user manual

Covers what exists today: **TOUCH mode** with sixteen sound engines and three
pages of effects, **GENERATE mode**, which makes phrases for you to shape, and
**CAPTURE mode**, which records what you play. SAMPLE mode, looping and live
MIDI are not built yet.

The mode tag in the title bar, or **TAB**, steps through TOUCH → GENERATE →
CAPTURE.

## Starting and stopping

On the PocketCHIP itself, type `fragments` at its text console. It will not
start while the Linux desktop is running (log out of the desktop first), and
there is no desktop icon: installing a release removes the old one. From
another computer:

```bash
ssh -t pocketchip fragments-dev/target/fragments.sh
```

It asks for the `chip` password once (to switch the display to its own
terminal); the instrument itself runs as `chip`.

Once appliance mode is installed ([BOOT.md](BOOT.md)) none of that is needed:
the PocketCHIP boots into the instrument, **ESC** returns to a terminal,
`fragments` starts it again and `desktop` opens the Linux desktop.

**ESC** exits, saves your settings and returns you to where you were.

While you play, the launcher pauses the PocketCHIP's flash health daemon,
which otherwise interrupts the sound for a moment every 42 seconds. It is
resumed after 20 seconds of quiet (the flash needs it: it is what keeps old
data readable), after 20 minutes without a touch or key press, and when you
exit.

## The screen

![TOUCH mode](manual-touch.png)

- **Title bar** — the mode tag (tap it for the next mode: TOUCH → GENERATE → CAPTURE),
  the record light, a summary (in TOUCH the key, the scale — or `CHROM` or
  `FREE` outside `SCALE` pitch mode — and the pad's note range; in GENERATE
  the key, scale and tempo; in CAPTURE the number of takes and their size),
  an `FX` light (green when effects are on), an output level meter, audio
  CPU load (or `XR` and a count, such as `XR3`, in red if audio underruns
  have happened; `NO SND` in red if the sound card could not be opened), and
  the battery. In TOUCH mode, tap anywhere else on the title bar for the
  keyboard shortcut list.
- **Record light** — a hollow amber square means auto-capture is armed; a red
  dot with `AUTO` or `REC` means a take is being recorded; a dark hollow
  square means auto-capture is off or recording is not available.
- **Battery** — level bar and percentage. A lightning bolt means external
  power: amber while charging, grey when not charging (normally because the
  battery is full). The bar turns amber at 30 %; at 15 %, unless charging,
  the bar and the percentage turn red.
- **Pad** — left to right is pitch, bottom to top is the parameter named in
  its top-left corner. While a note sounds, its column lights up (except in
  `FREE` pitch mode) and the note name is shown large. With one of the
  module's engines, the pad also shows what the engine is doing (above:
  ACCORD's partner voice tracing its orbit over the map of the intervals it
  can lock to).
- **Control strip** — eight buttons along the bottom.

## Playing

Touch the pad to play; slide to move between notes and shape the sound.

| Button | What it does |
|---|---|
| **KEY** | choose the root note (12 choices) |
| **SCALE** | choose one of 15 scales and modes |
| **RANGE** | pitch mode — `SCALE` (only notes of the scale, equal-width columns), `CHROMATIC` (all twelve), `FREE` (continuous, no steps) — plus the pad's lowest octave (1–6) and width (1–4 octaves) |
| **Y AXIS** | what up/down controls: the engine's three controls, `CUTOFF`, `RESO`, `DRIVE`, `DLY MIX`, `DLY FB`, `CHORUS`, `REVERB`, `VOLUME`, and the amounts of the five effects on the second and third effects pages |
| **HOLD** | `OFF` (sound only while touching), `LATCH` (the note keeps sounding after you lift; the next touch moves it), `DRONE` (sounds at once and never stops by itself) |
| **SOUND** | `ENGINE` opens a picker with all sixteen engines; below it the engine's three controls, volume, attack, release, glide |
| **FX** | drive, filter, chorus, delay, reverb and the effects on/off switch; `MORE FX >` turns to the second page (RUIN and SWARM) and the third (CATMAP, ZENO and XRUN) |
| **PRESET** | 24 slots: tap to load, hold for a moment to save your own |

Panels that pick one thing (KEY, SCALE, Y AXIS) close when you choose. The
others stay open; to close one, tap its button again, tap `CLOSE` (SOUND and
FX have one) or press Backspace or Enter. On the second or third effects page
the FX button turns back to the first page.

Changing key or octave, or switching between two seven-note modes, while a
note is latched moves that note with it: it stays on the same step of the
scale, so a held note can be auditioned in every mode. A scale with a
different number of notes, a new width or a new pitch mode keeps the note's
place on the pad instead.

SPACE silences a latched note or drone until the next touch.

## Sound engines

![SOUND panel](manual-sound.png)

Each engine has three controls of its own and remembers them when you switch
away and back.

| Engine | Character | Control 1 | Control 2 | Control 3 |
|---|---|---|---|---|
| **PURE** | a clean tone | SHAPE: sine → rounded square | HARMONICS: adds the octave, then the twelfth | VIBRATO depth |
| **GLASS** | struck bells, metal | RATIO: from pure, through bell-like, to clangorous | BRIGHTNESS: how hard it is struck; the brightness fades after each new note | SHIMMER: a second detuned voice that slowly beats |
| **DRIFT** | pads, swarms, big saws | DETUNE between its three oscillators | COLOUR: dark and round → bright and buzzy | DRIFT: how far each oscillator wanders by itself |
| **DUST** | lo-fi, crushed, noisy | GRIT: sample-rate and bit reduction | NOISE: tone → noise tuned to the note | FLUTTER: unsteady, worn-tape pitch |

Shared by all engines: ATTACK (1 ms – 2 s), RELEASE (5 ms – 4 s), GLIDE
(10 ms – 0.5 s between notes) and VOLUME.

### The strange five

![The engine picker](manual-engines.png)

The module adds five engines you will not find on an ordinary synthesizer. Each
shows what it is doing as a picture behind the pad. Several of them listen
to the instrument's own last twelve seconds of sound, so they answer what
you just played: the same touch sounds different after different music.

| Engine | Control 1 | Control 2 | Control 3 |
|---|---|---|---|
| **THROAT** — overtone singing | OVERTON: which harmonic the whistle sits on; sweeping plays the natural harmonic series in tune over the drone | FOCUS: an open "aaa" tightens into the piercing whistle | GROWL: rough, then the drone drops an octave (kargyraa), then two, then snarling chaos, a strange lock an octave and a fifth down, chaos again |
| **MORPHO** — a living organism | FEED: the climate it lives in — below about 45 % it settles into a still lattice; then a throb (about twice a second), a slow breath around 80 %, a fast flutter at the top | GROWTH: the speed of life; at 0 it freezes exactly as it is (keep a happy accident) | WARP: how the body is read as a wave — low is hollow (no fundamental), high is full |
| **ROOM** — *I am sitting in a room* | AGO: how far back the room listens, 0.125 to 11.3 s; small moves scrub the past like tape | RING: from the raw past replayed as a loop, through a coloured room, to pure singing resonance | WALLS: what the room is made of, with a detent at each material — string (0), pipe (⅓), drum and room (⅔), bell (1) |
| **NAND** — flash memory that rots | WEAR: how many bits have failed; at the top whole bit planes flip | BITS: which bits rot — fine fizz, crunchy steps, sign flips | SCRUB: how often an error-correction pass rewrites the damage; with high WEAR it bakes it in |
| **ACCORD** — one finger, two voices | RATIO: where the second voice sits, unison to octave | PULL: how strongly it snaps onto just intervals; beyond about 60 % it slips, stutters and warbles, and at the very top collapses onto unison or the octave | RING: from the two voices to their ring-modulated product (a locked fifth becomes a hollow voice an octave below) |

- **THROAT** is Tuvan overtone singing under one finger. Start with Y on
  OVERTON and slide up and down: the whistle steps through harmonics 3 to 16
  of the note you hold, always in tune with it — including the "blue"
  seventh and the eleventh, which no piano has. Turn GROWL up slowly: rough
  at 0.2, a full octave down at 0.45 (kargyraa), two octaves down around
  0.55–0.65, snarling chaos from 0.7, and a sudden eerie lock an octave and
  a fifth below around 0.85.
- **MORPHO**'s oscillator is a ring of 64 cells of a reaction-diffusion
  chemistry (a Turing pattern), born from what the instrument played a few
  seconds ago. Every note after a pause grows a new creature from that
  memory: you hear its birth as a short, noisy bloom that settles into a
  tone. It divides, throbs and travels on its own while you hold a note;
  you are shaping the conditions it lives in more than the sound itself.
  The picture shows its body and, behind it, its history (Y-shaped forks
  are cells dividing).
- **ROOM** replays the instrument's own recent output through a resonant
  room tuned to the note under your finger, generation after generation,
  until only the room's own chord is left — Alvin Lucier's piece, played.
  Play something first (any engine), then switch to ROOM and hold a note.
- **NAND**: every new phrase burns the last sound you played into a tiny
  chip-wave "flash page" (32 words of 16 bits, like a Game Boy's wave RAM).
  Then the page rots, bit by bit, with the failure patterns of real worn-out
  flash. A new page is burned when you start playing again after a rest of
  about ¾ second; until then the damage stays, and with WEAR high and SCRUB
  on, the error correction bakes scars into the page for good. Play a sound
  on another engine, switch to NAND and touch: you hear a copy of it, and a
  copy of that copy the next time.
- **ACCORD** adds a partner voice that a circle map pulls into fifths,
  fourths, thirds and the harmonic seventh. Slide RATIO with PULL in the
  middle and it sticks on each interval in turn, beating between them; the
  widest plateaus are unison, octave and fifth. The picture behind the pad is
  the map of those plateaus (Arnold tongues) with the partner's orbit drawn
  over it: a line for a locked fifth, a pentagon for 9/5, a rosette when
  free, a scribble in chaos. The root always stays exactly on your note.

### Seven more

A second batch adds seven more engines. Like the first five, each draws what
it is doing behind the pad.

| Engine | Control 1 | Control 2 | Control 3 |
|---|---|---|---|
| **WIRES** — an Aeolian harp | WIND: how hard the wind blows. The wires jump up the overtone series (the note, its octave, the twelfth, two octaves …); on the way down each harmonic holds on a little longer, so the same height plays different notes going up and coming down | GUSTS: from a steady, glassy chord to wires that flutter, breathe and flip between chords by themselves; part of the gusting is your own playing from six seconds ago | GAUGE: from one slowly beating unison to three wires of different thickness locking onto different harmonics — chords from the harmonic series (4 : 5 : 6 is a major triad) |
| **HIVE** — a singing flock | SWARM: from birds spread across many overtones (an open chord) to a tight, beating murmuration | HUNGER: from a free, swirling, out-of-tune cloud to birds landing exactly on the note's overtones; also how quickly they follow a new note | SCENT: from the note's own overtones to the notes you played in the last seconds, gathered into a chord around it |
| **SPIRAL** — an endless staircase | CLIMB: in the middle it stands still, in key; above the middle it rises forever, below it falls forever; back to the middle and it glides back into key | STACK: the ladder's step, with a detent on each: octaves (the classic Shepard tone), sevenths, sixths, fifths, tritone, fourths, thirds; between the detents, microtonal clouds | HELIX: at 0 every octave of the pad sounds alike (leaps fold into steps); at 1 a focused tone in its own register |
| **GHOST** — the missing fundamental | LIFT: takes away the low harmonics one by one while the pitch stays; at the top only a whistling band of high harmonics is left | SHIFT: slides every partial off the harmonic series (bells; a pitch that seems to bend while the note stays put); the middle detent drops the note a phantom octave, the top one is harmonic again | VANISH: on headphones the tone moves inside your head, then lives only as a faint pitch in noise; through a single speaker it dissolves into wind |
| **BOUNCE** — a ball on a shaking table | SHAKE: from a ball resting on the table (a pure hum; every note drops a new ball that clatters and settles) through buzzing chatter to undertone windows — an octave and a fifth down, an octave down — with chaotic growl between them | ELASTIC: from a clay ball (quick, tidy patterns) to a superball (long flights, more chaos; on low notes a free bouncing rhythm) | SKIN: what you hear — felt (the ball's flight itself, a hollow undertone voice), wood (a rattle of clicks), steel (the table ringing like metal percussion) |
| **FROST** — a waveform that writes itself | FOLD: a sine rounds into a hollow square, then an octave-down growl, a four-cycle stutter, a rough fry that keeps the pitch, and at the top a boil with only a ghost of the note | BLUR: from hard digital edges and crackle to a rounder, darker sound; chaos becomes one coherent roar | LEASH: pulls the wave back toward a sine; low leaves the crystal free, high pins the note even in the boil while the timbre keeps churning |
| **BITROT** — a leaking flash page | READ: where the chip reads its cells; in the middle the wave is clean, toward either end bits flip one by one; on a rotted page sliding down heals the sound | ROT: how fast time passes for the flash, from frozen to every note crumbling within half a second | SCRUB: how often error correction repairs the page; when the damage outruns it, the damage is kept as the new wave. The top 3 % is FORMAT: back to a clean factory wave |

- **WIRES** sings the harmonic series the way wind sings in telegraph wires.
  Put WIND on the Y axis (preset AEOLIAN does): sweeping up and down plays
  the overblowing, and the jumps come at different heights in each
  direction. Every note from silence starts with a breath of wind, and a
  wire takes up to a third of a second to lock; between two lock bands a
  wire falls quiet and out of tune, so the chords are found by feel.
- **HIVE** remembers the notes you played for about twelve seconds of
  playing; silence and switching to other engines do not erase that memory
  (a restart does), only playing on does. Play a
  phrase, hold one note and raise SCENT: the flock builds the phrase into a
  chord around it, and over the next seconds the chord dissolves back into
  overtones. Every new note startles the birds; legato moves make them
  chase the new note in staggered swoops.
- **SPIRAL** is the Shepard-Risset illusion made playable: with CLIMB on the
  Y axis (preset ENDLESS) the pad becomes a tension fader that rises or
  falls forever and always lands in key when you return to the middle. On
  the minor-third detent with CLIMB low it is an endless diminished descent.
  The picture is the pitch spiral itself; it spins while the ladder climbs.
- **GHOST** makes the note you hear out of overtones alone. With LIFT up
  only the overtones sound and your ear supplies the bass, so low notes keep
  their weight even on earbuds or a small speaker that cannot play them.
  VANISH is a headphone effect: through a single speaker its second half is
  just wind. As VANISH rises the tone also
  leaves drive, filter, delay and chorus (they work on the middle of the
  stereo image), while the noise keeps them.
- **BOUNCE** drops a new ball with every note. The ball and table form a
  chaotic system with several possible patterns at the same settings, so
  striking the same note again can land on a different undertone; the
  picture behind the pad (impact phase against impact strength) collapses
  to a few bright points exactly when the growl snaps into a clean
  undertone. On the lowest notes the undertones fall below hearing.
- **FROST** grows each note after a short pause (a quarter of a second) from
  the last moment of sound in the instrument's memory, so its timbre is a
  fossil of what you just played; notes played legato disturb the crystal
  instead of replacing it. Pull LEASH down to let the chaos regrow, up to
  freeze the note: it never regrows the same way twice. The picture is the
  lattice's history (newest row on top).
- **BITROT** keeps its page while you play other engines and through
  silence (but not when the instrument restarts), and every note writes it
  afresh. A page that dies is replaced by the next of eight factory waves,
  so a long session walks through them, each mutating in its own way. The
  picture is the page's 128 cells as dots in four bands of charge, with the
  read thresholds as dotted lines that move with READ; the grid above shows
  the page's bits, flipped ones bright.

## Effects

In signal order:

| Control | Range | Effect |
|---|---|---|
| DRIVE | 0–100 % | soft saturation, level-compensated |
| FILTER CUTOFF | 80 Hz – 12 kHz | resonant low-pass; always in the chain while effects are on, so even fully open it gently rounds off the top above about 12 kHz (`EFFECTS OFF` removes it) |
| RESONANCE | 0–100 % | emphasis at the cutoff (never self-oscillates) |
| DELAY TIME | 30 ms – 1 s | changes glide like tape rather than clicking |
| DELAY FEEDBACK | 0–100 % | repeats; internally capped at 90 % and darkened each pass |
| DELAY MIX | 0–100 % | echo level |
| CHORUS | 0–100 % | thickens the sound and spreads it into stereo |
| REVERB | 0–100 % | room to hall: more is both louder and longer (0.8 – 4.2 s) |

`EFFECTS OFF` bypasses all of them. The output then passes through a
limiter that leaves the sound untouched up to about 3 dB below full scale and
rounds off only the peaks that go higher, so no combination of settings can
clip harshly. At the default volume most sounds never reach it; turn the
volume up and the loudest peaks are rounded off, more as you go.

Chorus and reverb are stereo. The PocketCHIP has no built-in speaker: the
sound leaves through its headphone jack, so the width is heard on headphones
or a stereo line out.

Whatever the pad's Y axis is assigned to is the same value as its slider:
moving one moves the other.

### Second page: RUIN and SWARM

![FX page 2](manual-fx2.png)

`MORE FX >` on the effects panel turns to two more effects, after the
reverb, and on to a third page with three more. Each has an amount and a
second control; at amount 0 an effect is completely out of the sound, and any
of the five can run at the same time. The right half of the page shows each
one working.

| Effect | Amount | Second control | What it is |
|---|---|---|---|
| **RUIN** | KEEP: how loud the ruins are and how long they last, from a faint echo of the last 4.8 s to a dense loop that hardly fades; 0 for a second threads fresh tape | ROT: the tape's clock — at the bottom the tape heals; at 30 % (where it starts) the first holes open within a minute or two and the loop is dust after about ten minutes of playing; at the top it crumbles in under a minute | everything you play is overdubbed onto a tape loop whose oxide flakes off at fixed places and spreads, pass after pass, like William Basinski's *Disintegration Loops*. While you hold a note the old layer is gently erased, so new playing replaces old memories and silence lets them persist |
| **SWARM** | SWARM: from creatures accenting the mix to the mix existing only when one of them calls | SYNC: from four creatures taking turns (frogs; where it starts), through each keeping its own tempo (slowly phasing) and loose clusters, to one tight heartbeat with a "dub" after each beat (fireflies) | four creatures live in the bass, low-mid, high-mid and treble of your sound and call them in a rhythm they invent. Their tempo is learned from the notes you play and rests at 72 bpm; each new note startles them |

Both keep running for a while after you stop playing, so their tails are
heard; the synth sleeps once they have died away. A RUIN loop that nobody
plays into any more crumbles to dust within about half a minute, and the next
phrase starts on a new reel. `EFFECTS OFF` bypasses them too.

### Third page: CATMAP, ZENO and XRUN

![FX page 3](manual-fx3.png)

These come after RUIN and SWARM, in this order. Touch an effect's slider to
see its description and its picture below; `< BACK` returns to the first
page. A mark in the middle of a slider (ZENO's RUSH here, SPIRAL's CLIMB on
the SOUND panel) shows where the control holds still.

| Effect | Amount | Second control | What it is |
|---|---|---|---|
| **CATMAP** | MIX: how loud the scrambled echo and the dream are | TWIST: which of the cat map's ten scrambles the echo uses, shown as `ECHO` (a straight echo of the last 1.45 s), `MAP 1`–`MAP 4`, `REVERSED` in the middle (the same slices in reverse order) and `MAP 6`–`MAP 9` | Arnold's cat map applied to time. The last 1.45 s is cut into 25 slices and replayed a window later in the scrambled order. Lift your finger and, half a second later, the last phrase starts to dream: ten passes through the map's scrambles, one of them the exact reversal, each a little quieter — and a last pass that comes home to where it began (at `ECHO`, the phrase as you played it) and fades away (about 16 s). A new note ends the dream at once. The same phrase at the same TWIST always gives the same remix. With HOLD on (LATCH or DRONE) the note never ends, so CATMAP only echoes |
| **ZENO** | DEPTH: from a gentle shimmer to the sound existing only on the beats; the loudness stays the same up to 70 %, then falls by up to 2 dB | RUSH: in the middle a five-layer polyrhythmic tremolo stands still; to the right it speeds up forever, to the left it slows down forever (an octave of tempo every 3.3 s at the ends) | Risset's eternal accelerando: five pulse layers an octave of tempo apart; as they speed up, the fastest fades away and a new slowest fades in, so it accelerates forever and never gets anywhere. A note after half a second of rest puts the downbeat on the note. With SPIRAL it makes a sound that rises and accelerates forever |
| **XRUN** | LOAD: how hard the machine is working — from never stalling, through one stall every 42 s (the period of the flash health daemon that once caused real dropouts here), to stalls every few hundred milliseconds; notes starting and ending can trigger them too | BUFFER: the size of the stuck buffer, shown in frames — `SILENT` at the bottom detent (a plain dropout); then a 689 Hz shriek (64 frames), a 172 Hz buzz (256), the instrument's own buffer as a 43 Hz motorboat (1024, where it starts) and a 186 ms stutter at the top (8192) | the PocketCHIP's own audio failure, played on purpose. A stall freezes the output into the buzz of a buffer replaying stale sound; then the music you missed rushes out at double speed, an octave up, until it has caught up, so no time is lost. Between stalls the sound passes untouched. The FX light in the title bar flashes amber on each deliberate stall; the red `XR` counter still counts only real dropouts |

CATMAP's dream is a tail like RUIN's: the synth stays awake until it has
faded.

## Presets

24 slots, in a 4 × 6 grid (keys 1–8 load the first eight; 9–24 are on
the panel only). Each starts as a **factory sound** that
changes the sound, the effects (and switches them on) and the pad's Y axis,
but keeps your key, scale, range, HOLD and tempo:

- 1–8: DRIFT PAD, GLASS BELL, PURE LEAD, DUST RADIO, SUPERSAW, FM METAL, SINE
  CHOIR, NOISE WIND.
- 9–16, the module: SYGYT and KARGYRAA (THROAT's whistle and growl), MITOSIS
  and HEARTBEAT (MORPHO; HEARTBEAT with a SWARM heartbeat), I AM ROOM and
  BELL ROOM (ROOM; I AM ROOM with RUIN), BIT ROT (NAND with RUIN), FROG CHOIR
  (ACCORD's two voices, with SWARM taking turns, and RUIN).
- 17–24, the module's second batch: AEOLIAN (WIRES with RUIN; Y plays the wind), MURMURATION
  (HIVE; Y turns the cloud into a chord, with CATMAP re-cutting the past),
  ENDLESS (SPIRAL's octave staircase with Y on CLIMB, over ZENO rushing),
  SUB GHOST (GHOST: low notes heard an octave down, with no low notes in
  them), UNDERTONE (BOUNCE's octave-down window, with RUIN; Y walks through
  the undertone windows), BOILING ICE (FROST boiling on a leash, with CATMAP;
  Y freezes and thaws it), LEAKY PAGE (BITROT; Y chases the wave through the
  rot, while XRUN stutters underneath), CAT DREAM (GLASS bells into CATMAP:
  play a short phrase and let go).

Hold a slot to save your own sound there (shown as `YOUR SOUND`); that
stores everything, including key, scale and tempo. Loading never changes the
volume, the recording preferences, or GENERATE's method, length, seed,
EVOLVE and SHAPE controls other than TEMPO.

Saving over your own preset keeps the previous one as `preset-N.conf.bak`.
To get a factory sound back, delete that slot's file (see below).

## Generating phrases

![GENERATE mode](manual-generate.png)

GENERATE makes a looping phrase and lets you push it around until it turns
into something. The grid shows the phrase: time runs left to right in
sixteenth notes, pitch runs bottom to top in steps of the current scale, and
the lit column is where it is playing.

| Button | What it does |
|---|---|
| **PLAY** | start / stop the loop (SPACE) |
| **NEW** | a completely new phrase, from a new seed (N) |
| **MUTATE** | change a few notes or rhythms of this one (M) |
| **UNDO** | step back through up to 16 earlier versions (U, or Backspace with no panel open) |
| **EVOLVE** | when on, the phrase mutates by itself every second pass; off freezes it (V) |
| **SHAPE** | how phrases are made: the method, length, tempo and six controls (S) |
| **SAVE** | eight phrase slots, and MIDI export (W) |
| **MODE** | on to CAPTURE |

Tap the upper half of the grid to move the whole phrase up one scale step,
the lower half to move it down (T and Shift+T). To close the SHAPE or SAVE
panel, tap its button again (SAVE also has `CLOSE`) or press Enter or
Backspace.

**A phrase is stored as scale steps, not as fixed notes.** Change the key,
the scale or the octave while it plays — the arrow keys, `,` and `.` all work
here — and the same phrase is heard in the new mode. So do the sound keys:
**E** changes engine, **1–8** load sound presets (Shift saves), **F** toggles
effects, **−** and **=** change the volume. And if you switch to TOUCH mode
while it plays, the pad's up/down axis still shapes the sound.

### SHAPE

| Control | Effect |
|---|---|
| WALK / MOTIF / ARP / CALL / WEIGHTED | the method: a wandering line; a short idea repeated at different heights; chord tones up and down; a question and its mirrored answer ending on the root; each note drawn by chance with the root and chord tones favoured |
| 8 / 16 / 32 STEPS | loop length |
| TEMPO | 40–240 BPM |
| DENSITY | how many steps carry a note |
| SYNCOPATION | on the beat → pushed onto the off-beats |
| REPETITION | how much later bars copy earlier ones |
| LEAPS | neighbouring notes → wider jumps |
| NOTE LENGTH | short and detached → held |
| CHAOS | how much MUTATE and EVOLVE change at a time |

Choosing a method or a length, or moving any SHAPE control but TEMPO and
CHAOS, rebuilds the phrase **from the same seed**, so you hear one idea
change character rather than a new idea each time. The seed is shown under
the grid; the same seed and settings always give the same phrase.

### Keeping a phrase

- **SAVE → hold a slot** stores the phrase with all the current settings:
  key, scale, tempo, sound, effects, SHAPE and the rest. **Tap a slot** to
  bring all of that back, except the volume and the recording preferences.
  Saving over a slot keeps the previous one as a `.bak` file.
- **EXPORT AS MIDI FILE** writes one pass of the phrase, at the current key,
  scale and tempo, to `~/.local/share/fragments/exports/` as a standard MIDI
  file for a DAW. `scripts/export-recordings.sh` fetches it.
- The phrase on screen when you exit is there again next time.
- Anything the phrase plays is captured like anything else; those takes'
  `.meta` files say `GENERATE` and carry the seed.

## Capturing what you play

![CAPTURE mode](manual-capture.png)

**You do not have to do anything.** With auto-capture on (the default),
anything you play for more than a couple of seconds becomes a take, including
the three seconds *before* your first note, so an idea is caught even if you
only realise afterwards that it was one. A take ends after four seconds of
silence, of which it keeps the first second. Short taps and blips are
ignored, and a take that reaches ten minutes carries on in a new one.

Press **C** (or the `REC` button in CAPTURE mode) to record by hand instead:
it starts at once, keeps the same three seconds of run-up, and runs until you
press it again, silences included. Pressed during an automatic take, it
turns that take into a manual one. **A** switches auto-capture on and off.

Tap the mode tag in the title bar, or press **TAB**, until you reach CAPTURE
mode (twice from TOUCH):

| Button | What it does |
|---|---|
| **REC** | start / stop a manual recording (shows the running time) |
| **AUTO** | auto-capture on / off |
| **PLAY** | play or stop the selected take (or tap the selected row) |
| **FAV** | mark the take as a favourite (a diamond appears beside it) |
| **NAME** | type a name on the keyboard, then ENTER |
| **DELETE** | asks first; nothing is ever deleted automatically |
| **SETUP** | run-up length, the silence that ends a take, the level that counts as silence, the shortest take worth keeping; and how much room is left |
| **MODE** | back to TOUCH |

Each row shows when the take was made (or its name, with the time below
it), its length, the engine, key and scale it was played with, and `auto` or
`manual`. The list holds the newest 512 takes. Keys: ↑ ↓ select, ENTER or
SPACE play, F favourite, N name, BACKSPACE or DELETE delete (then Y to
confirm; any other key keeps the take), S setup (BACKSPACE or DELETE closes
it). While you type a name, C and A are just letters and TAB does nothing;
ESC still exits FRAGMENTS, and the name is lost.
You can keep playing in TOUCH mode over a take that is playing back; playback
is never recorded again.

### What a take is

Two files in `~/.local/share/fragments/recordings/`:

- `20261125-184502.wav` — 16-bit stereo, 44.1 kHz, ready for a DAW
  (about 10.6 MB a minute; the device has room for roughly nine hours).
- `20261125-184502.meta` — plain text: when, auto or manual, length, mode,
  engine, key, scale, range, tempo, preset, and the complete sound settings,
  so the exact sound can be recovered later.

Naming a take adds the name to both files (`20261125-184502_dark-pad.wav`).
To copy everything to the development server: `scripts/export-recordings.sh`.

### One thing to know

Takes are kept in memory while music is sounding and written to the flash in
the quiet moments between phrases, and when you exit. This device freezes
briefly whenever its flash is written, and that would be heard as a dropout.

The cost: **if the battery dies or the device is switched off before a take
has reached the flash, the part not written yet is lost.** Writing starts
after 1.5 s of silence and runs about fifteen times faster than real time, so
a minute of playing needs about four more seconds of quiet. A take that a
power cut interrupts is not thrown away: the next start finds it, keeps
everything written up to that moment and marks it `recovered`.

- A drone that never stops is held in memory for up to about nine minutes;
  beyond that it is written while it plays, and short dropouts may be heard.
- When the battery is down to 5 % and not charging, everything is written at
  once, dropouts or not.
- If nobody touches the instrument or presses a key for 20 minutes,
  automatic capture pauses until the next touch or key press, so a forgotten
  drone cannot fill the flash.
- Recordings share the flash with the operating system. With less than
  500 MB free, automatic capture stops and the title bar says
  `STORAGE LOW: AUTO-CAPTURE OFF` (manual recording still works); below
  200 MB nothing more is written at all.

## Scales

Chromatic; the seven modes — Ionian (major), Dorian, Phrygian, Lydian,
Mixolydian, Aeolian (minor), Locrian; major and minor pentatonic; blues;
harmonic minor; melodic minor; whole tone; diminished. Custom scales are not
implemented.

## Keyboard

These are TOUCH mode's keys; GENERATE and CAPTURE have their own, given in
their sections. ESC, TAB, C and A work in every mode (while you type a take's
name, only ESC does).

| Key | Action |
|---|---|
| ESC | exit to the terminal |
| ← → | key down / up a semitone |
| ↑ ↓ | octave up / down |
| , . | previous / next scale |
| P | pitch mode: free / chromatic / scale |
| H | hold: off / latch / drone |
| Y | next Y-axis target |
| E | next sound engine |
| F | effects on / off |
| SPACE | silence |
| TAB | next mode: TOUCH → GENERATE → CAPTURE |
| C | start / stop a manual recording |
| A | auto-capture on / off |
| − = (or keypad − +) | volume down / up |
| 1–8 | load preset 1–8 (9–24 from the PRESET panel) |
| Shift + 1–8 | save preset 1–8 |
| K, S, R | key, scale, range panels |
| O, X, M | sound, effects, preset panels |
| Backspace, Enter | close the open panel |
| / | this list on screen |

Held down, only ← → and the volume keys repeat. Playing notes from the
keyboard is planned, not built. The number keys may move when the other
modes arrive.

## What is saved, and where

- **Settings** (key, scale, range, engine, sound, effects, volume…) are
  written to `~/.config/fragments/state.conf` five seconds after you stop
  changing things, and on exit if a change is still waiting. Sweeping the pad
  does not by itself cause a write, so a value set only with the pad's Y axis
  is kept only if another change is saved after it. Files from earlier
  versions are converted when read.
- **Your presets** are `~/.local/share/fragments/presets/preset-N.conf`.
- **Phrases** (the eight slots, and the one on screen at exit) are in
  `~/.local/share/fragments/phrases/`, and MIDI exports in
  `~/.local/share/fragments/exports/`.
- **Recordings** are `~/.local/share/fragments/recordings/` (see above). They
  are never touched by software updates, test runs or presets.
- **Touch calibration** is `~/.config/fragments/touch.cal`
  ([CALIBRATION.md](CALIBRATION.md)).
- **The last run's log** is `~/.local/share/fragments/logs/fragments-last.log`
  (each run of the instrument replaces it, test runs included).

Settings, presets, phrases and calibration are small text files, written
atomically, and safe to copy with `scp`.
Deleting `state.conf` returns the instrument to its defaults (DRIFT in D
Dorian).

## Checking the installation

```bash
ssh pocketchip fragments-dev/build/fragments --diagnostics
```

`--bench` measures the CPU cost of every engine and effect; `--render DIR`
writes each factory sound as a WAV file without using the sound card.
