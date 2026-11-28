# FRAGMENTS

<img src="docs/media/engines/engine-13-ghost.png" width="720" alt="The FRAGMENTS TOUCH screen on the PocketCHIP while the GHOST engine plays. Behind the pad's fifteen note columns, D3 to D5, GHOST draws its picture: a green waveform over an amber heat map of the harmonics it is made of. A finger low on the pad sounds G3, shown large at the top right. The control strip along the bottom reads KEY D, SCALE DORIAN, RANGE 3 +2, Y AXIS SHIFT, HOLD OFF, SOUND GHOST, FX ON, PRESET --.">

An experimental musical discovery instrument for the original PocketCHIP.
*Discover. Manipulate. Capture. Revisit.*

**[Listen to it in your browser](https://paco5687.github.io/fragments/)** · **[Install it on a PocketCHIP](docs/INSTALL.md)** · [get a PocketCHIP ready](docs/CHIP-SETUP.md) · [update](docs/UPDATING.md) · [troubleshooting](docs/TROUBLESHOOTING.md)

FRAGMENTS turns a PocketCHIP into a small, self-contained instrument. In
TOUCH mode the screen is a pad played with one finger, through sixteen sound
engines and three pages of effects; GENERATE makes looping phrases for you to
push around; CAPTURE records what you play, starting three seconds before your
first note. The instrument is one C++11 program, compiled on the PocketCHIP
itself (Allwinner R8, 480×272 touchscreen, Raspbian Jessie), and it drives the
Linux framebuffer, evdev and ALSA directly — no X, no SDL, no network. The device
boots straight into it. Development happens on a separate Linux server that
syncs, builds and tests over SSH.

Every picture and sound on this page was made on 2026-11-27 by
[`scripts/readme-media.sh`](scripts/readme-media.sh) on the device, from build
`0.1.0+7d15952-dirty-92ca1a`
([docs/media/made-with.txt](docs/media/made-with.txt)), with default settings.
The sounds are offline renders and one automatic take, not recordings of
someone playing. As of 2026-11-28 neither that build nor release 0.1.0, which
followed it, has been played on the device yet. TOUCH mode, the four classic engines and the first eight sounds
have been heard there on earlier releases; the strange module's first batch
is still waiting for the owner's
verdict; its second batch, the new output limiter and the fixes for notes
played after a pause are installed but not yet heard (see [Status](#status)).

## Contents

- [Listen](#listen)
- [Screens](#screens)
- [The sixteen engines](#the-sixteen-engines)
- [Effects](#effects)
- [Playing it](#playing-it)
- [The hardware, and how FRAGMENTS uses it](#the-hardware-and-how-fragments-uses-it)
- [Installing and running it on the device](#installing-and-running-it-on-the-device)
- [Developing](#developing)
- [Status](#status)
- [Repository layout](#repository-layout)
- [Documentation](#documentation)
- [Credits and licences](#credits-and-licences)

## Listen

The twenty-four factory sounds, each rendered by the installed build with
`fragments --render`, and one phrase from GENERATE mode.

### How the samples were made

- **One phrase for every sound.** Each factory sound plays the same eight
  notes, D3 F3 A3 D4 A3 C4 F4 D4 in D Dorian, one every 0.6 s and each held
  for 0.45 s, at the default volume with its effects on.
- **The pad's up/down axis moves.** While the phrase plays, the sound's own
  Y-axis control rises evenly from 20 % to 90 %, as if the finger slid up the
  pad. This overrides the value stored in the preset, so each sample covers
  the range of that control rather than one setting of it.
- **8 s or 14 s.** Sounds 1–8 play the phrase once in an 8 s file. Sounds
  9–24 play it twice in 14 s, with a longer tail, because the module's sounds
  "grow, listen to the past and decay over time".
- **A warm-up for the engines that listen to the past.** MORPHO, ROOM, NAND,
  WIRES and FROST work on the instrument's own recent sound. Before their
  seven sounds (MITOSIS, HEARTBEAT, I AM ROOM, BELL ROOM, BIT ROT, AEOLIAN
  and BOILING ICE) the phrase is played for 5.5 s on DRIFT PAD and not
  written, so they are heard as they are played: after something else. These
  seven files therefore open in the tail of that warm-up rather than in
  silence.
- **Nothing post-processed.** No normalising, fading or editing. Each file is
  the program's own 16-bit, 44.1 kHz stereo output, compressed to Ogg Vorbis
  by the device's libsndfile at quality 0.4 (a variable bit rate; these files
  average 97 kbit/s, 3.8 MB in all). The uncompressed renders peak between
  −6.1 and −0.7 dBFS.
- **Through the new limiter.** The renders pass through the transparent output
  limiter installed on 2026-11-27, which has not been heard on the device yet.
  `fragments --render DIR --old-limiter` writes the same files through the old
  one, for comparison.

### Reading the spectrograms

Next to each sample is a picture of it, drawn by `tools/spectrogram.py` from
the uncompressed WAV file:

- Time runs from left to right across the whole file (8 s, 14 s or 26.5 s in
  480 pixels).
- The strip on top is the level: the left channel in amber above the right
  channel in green.
- Below it is the spectrum of both channels mixed, with frequency on a
  logarithmic scale from 40 Hz at the bottom to 11 kHz at the top. Dark is
  quiet, amber to white is loud, over a range of 90 dB.
- Faint dotted lines mark the A's, from A1 (55 Hz) to A8 (7040 Hz), and every
  whole second. The phrase's notes lie between the A2 and A4 lines: D3 is
  147 Hz, F4 349 Hz.

Each sound also has a player and a plain link to its file. Some Markdown
viewers, GitHub's among them, remove `<audio>` players; the plain links remain,
and the [listening page](https://paco5687.github.io/fragments/) plays every
sound in the browser, with a playhead running across its picture.

### The first eight

The original sounds, on the four classic engines. All eight have been heard on
the device.

<table>
<tr>
<td>
<b>1&nbsp; DRIFT PAD</b><br>
DRIFT &middot; sweeps <code>CUTOFF</code><br>
A slow pad on DRIFT's three wandering saws, with chorus and a long reverb. The sweep opens the filter from about 220&nbsp;Hz to 7.3&nbsp;kHz.<br>
<audio controls preload="none" src="docs/media/audio/preset-01-drift-pad.ogg"></audio><br>
<a href="docs/media/audio/preset-01-drift-pad.ogg">preset-01-drift-pad.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-01-drift-pad.png" width="360" alt="Level and spectrogram of 1 DRIFT PAD"></td>
</tr>
<tr>
<td>
<b>2&nbsp; GLASS BELL</b><br>
GLASS &middot; sweeps <code>BRIGHT</code><br>
A struck bell: two-operator phase modulation whose brightness flares on each new note and then fades. The sweep strikes harder and harder.<br>
<audio controls preload="none" src="docs/media/audio/preset-02-glass-bell.ogg"></audio><br>
<a href="docs/media/audio/preset-02-glass-bell.ogg">preset-02-glass-bell.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-02-glass-bell.png" width="360" alt="Level and spectrogram of 2 GLASS BELL"></td>
</tr>
<tr>
<td>
<b>3&nbsp; PURE LEAD</b><br>
PURE &middot; sweeps <code>CUTOFF</code><br>
A clean lead with vibrato, a 58&nbsp;ms glide between notes and a resonant filter, which the sweep opens from about 220&nbsp;Hz to 7.3&nbsp;kHz.<br>
<audio controls preload="none" src="docs/media/audio/preset-03-pure-lead.ogg"></audio><br>
<a href="docs/media/audio/preset-03-pure-lead.ogg">preset-03-pure-lead.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-03-pure-lead.png" width="360" alt="Level and spectrogram of 3 PURE LEAD"></td>
</tr>
<tr>
<td>
<b>4&nbsp; DUST RADIO</b><br>
DUST &middot; sweeps <code>GRIT</code><br>
A lo-fi, crushed tone with an unsteady, worn-tape pitch and a little drive. The sweep raises GRIT, the sample-rate and bit reduction.<br>
<audio controls preload="none" src="docs/media/audio/preset-04-dust-radio.ogg"></audio><br>
<a href="docs/media/audio/preset-04-dust-radio.ogg">preset-04-dust-radio.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-04-dust-radio.png" width="360" alt="Level and spectrogram of 4 DUST RADIO"></td>
</tr>
<tr>
<td>
<b>5&nbsp; SUPERSAW</b><br>
DRIFT &middot; sweeps <code>CUTOFF</code><br>
DRIFT detuned wide and turned bright, with heavy chorus and some drive. The sweep opens the filter.<br>
<audio controls preload="none" src="docs/media/audio/preset-05-supersaw.ogg"></audio><br>
<a href="docs/media/audio/preset-05-supersaw.ogg">preset-05-supersaw.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-05-supersaw.png" width="360" alt="Level and spectrogram of 5 SUPERSAW"></td>
</tr>
<tr>
<td>
<b>6&nbsp; FM METAL</b><br>
GLASS &middot; sweeps <code>RATIO</code><br>
GLASS struck hard, with drive. The sweep moves RATIO from nearly pure, through bell-like, towards clangorous.<br>
<audio controls preload="none" src="docs/media/audio/preset-06-fm-metal.ogg"></audio><br>
<a href="docs/media/audio/preset-06-fm-metal.ogg">preset-06-fm-metal.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-06-fm-metal.png" width="360" alt="Level and spectrogram of 6 FM METAL"></td>
</tr>
<tr>
<td>
<b>7&nbsp; SINE CHOIR</b><br>
PURE &middot; sweeps <code>HARM</code><br>
An almost pure sine with vibrato, a slow attack, wide chorus and a long reverb. The sweep adds harmonics: the octave, then the twelfth.<br>
<audio controls preload="none" src="docs/media/audio/preset-07-sine-choir.ogg"></audio><br>
<a href="docs/media/audio/preset-07-sine-choir.ogg">preset-07-sine-choir.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-07-sine-choir.png" width="360" alt="Level and spectrogram of 7 SINE CHOIR"></td>
</tr>
<tr>
<td>
<b>8&nbsp; NOISE WIND</b><br>
DUST &middot; sweeps <code>NOISE</code><br>
Noise tuned to the note, through a resonant filter and a long reverb, with a slow attack. The sweep turns the tone into noise.<br>
<audio controls preload="none" src="docs/media/audio/preset-08-noise-wind.ogg"></audio><br>
<a href="docs/media/audio/preset-08-noise-wind.ogg">preset-08-noise-wind.ogg</a> (8&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-08-noise-wind.png" width="360" alt="Level and spectrogram of 8 NOISE WIND"></td>
</tr>
</table>

### The strange module, first batch

Sounds for the first five of the module's engines and the two effects on FX
page 2, installed on the device on 2026-11-26. The owner has not given any
feedback on them yet; they were judged from spectrograms, pictures and
numbers.

<table>
<tr>
<td>
<b>9&nbsp; SYGYT</b><br>
THROAT &middot; sweeps <code>OVERTON</code><br>
THROAT's whistle: a drone with a piercing overtone whistle and no growl. The sweep walks the whistle up the drone's harmonics, from about the 6th to the 15th, always in tune.<br>
<audio controls preload="none" src="docs/media/audio/preset-09-sygyt.ogg"></audio><br>
<a href="docs/media/audio/preset-09-sygyt.ogg">preset-09-sygyt.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-09-sygyt.png" width="360" alt="Level and spectrogram of 9 SYGYT"></td>
</tr>
<tr>
<td>
<b>10&nbsp; KARGYRAA</b><br>
THROAT &middot; sweeps <code>GROWL</code><br>
THROAT's growl. The sweep walks GROWL down the period-doubling route: rough, a full octave down (kargyraa), two octaves down, snarling chaos, and near the top the strange lock an octave and a fifth below.<br>
<audio controls preload="none" src="docs/media/audio/preset-10-kargyraa.ogg"></audio><br>
<a href="docs/media/audio/preset-10-kargyraa.ogg">preset-10-kargyraa.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-10-kargyraa.png" width="360" alt="Level and spectrogram of 10 KARGYRAA"></td>
</tr>
<tr>
<td>
<b>11&nbsp; MITOSIS</b><br>
MORPHO &middot; sweeps <code>FEED</code> &middot; after a warm-up<br>
MORPHO's living tissue: a ring of 64 cells of a reaction-diffusion chemistry, born from what the instrument played a few seconds before. The sweep takes FEED from a still lattice through a throb and a slow breath to a fast flutter.<br>
<audio controls preload="none" src="docs/media/audio/preset-11-mitosis.ogg"></audio><br>
<a href="docs/media/audio/preset-11-mitosis.ogg">preset-11-mitosis.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-11-mitosis.png" width="360" alt="Level and spectrogram of 11 MITOSIS"></td>
</tr>
<tr>
<td>
<b>12&nbsp; HEARTBEAT</b><br>
MORPHO + SWARM (SWARM 50&nbsp;%, SYNC 90&nbsp;%) &middot; sweeps <code>GROWTH</code> &middot; after a warm-up<br>
MORPHO with SWARM's four creatures calling almost as one heartbeat. The sweep raises GROWTH, the speed of life.<br>
<audio controls preload="none" src="docs/media/audio/preset-12-heartbeat.ogg"></audio><br>
<a href="docs/media/audio/preset-12-heartbeat.ogg">preset-12-heartbeat.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-12-heartbeat.png" width="360" alt="Level and spectrogram of 12 HEARTBEAT"></td>
</tr>
<tr>
<td>
<b>13&nbsp; I AM ROOM</b><br>
ROOM + RUIN (KEEP 30&nbsp;%, ROT 20&nbsp;%) &middot; sweeps <code>RING</code> &middot; after a warm-up<br>
Alvin Lucier's room at the pipe detent, re-singing the instrument's own recent sound, with RUIN's tape loop underneath. The sweep raises RING from the raw past replayed as a loop, through a coloured room, to pure singing resonance.<br>
<audio controls preload="none" src="docs/media/audio/preset-13-i-am-room.ogg"></audio><br>
<a href="docs/media/audio/preset-13-i-am-room.ogg">preset-13-i-am-room.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-13-i-am-room.png" width="360" alt="Level and spectrogram of 13 I AM ROOM"></td>
</tr>
<tr>
<td>
<b>14&nbsp; BELL ROOM</b><br>
ROOM &middot; sweeps <code>WALLS</code> &middot; after a warm-up<br>
ROOM set for walls of bell. The sweep slides WALLS through the room's materials, from between string and pipe towards bell.<br>
<audio controls preload="none" src="docs/media/audio/preset-14-bell-room.ogg"></audio><br>
<a href="docs/media/audio/preset-14-bell-room.ogg">preset-14-bell-room.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-14-bell-room.png" width="360" alt="Level and spectrogram of 14 BELL ROOM"></td>
</tr>
<tr>
<td>
<b>15&nbsp; BIT ROT</b><br>
NAND + RUIN (KEEP 55&nbsp;%, ROT 40&nbsp;%) &middot; sweeps <code>WEAR</code> &middot; after a warm-up<br>
NAND's chip wave, a copy of the last sound played, rotting bit by bit in a simulated flash page, with RUIN's crumbling tape loop on top. The sweep raises WEAR, how many bits have failed.<br>
<audio controls preload="none" src="docs/media/audio/preset-15-bit-rot.ogg"></audio><br>
<a href="docs/media/audio/preset-15-bit-rot.ogg">preset-15-bit-rot.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-15-bit-rot.png" width="360" alt="Level and spectrogram of 15 BIT ROT"></td>
</tr>
<tr>
<td>
<b>16&nbsp; FROG CHOIR</b><br>
ACCORD + RUIN (KEEP 40&nbsp;%, ROT 30&nbsp;%) + SWARM (SWARM 75&nbsp;%, SYNC 10&nbsp;%) &middot; sweeps <code>SWARM</code><br>
ACCORD's two voices pulled onto a fifth, with SWARM's creatures taking turns like frogs. The sweep raises SWARM's amount, from creatures accenting the mix to the mix sounding only when one of them calls.<br>
<audio controls preload="none" src="docs/media/audio/preset-16-frog-choir.ogg"></audio><br>
<a href="docs/media/audio/preset-16-frog-choir.ogg">preset-16-frog-choir.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-16-frog-choir.png" width="360" alt="Level and spectrogram of 16 FROG CHOIR"></td>
</tr>
</table>

### The strange module, second batch

Sounds for the module's other seven engines and the three effects on FX
page 3. They came with the release installed on 2026-11-27 and have **not
been heard on the device**: everything said about them comes from
spectrograms, pictures, numbers and test harnesses on the device.

<table>
<tr>
<td>
<b>17&nbsp; AEOLIAN</b><br>
WIRES + RUIN (KEEP 20&nbsp;%, ROT 30&nbsp;%) &middot; sweeps <code>WIND</code> &middot; after a warm-up<br>
An Aeolian harp: three wires tuned to the note, blown by a simulated wind. The sweep is the wind: the wires jump up the overtone series as it rises.<br>
<audio controls preload="none" src="docs/media/audio/preset-17-aeolian.ogg"></audio><br>
<a href="docs/media/audio/preset-17-aeolian.ogg">preset-17-aeolian.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-17-aeolian.png" width="360" alt="Level and spectrogram of 17 AEOLIAN"></td>
</tr>
<tr>
<td>
<b>18&nbsp; MURMURATION</b><br>
HIVE + CATMAP (MIX 25&nbsp;%, TWIST <code>MAP 4</code>) &middot; sweeps <code>HUNGER</code><br>
HIVE's twelve sine birds as a tight, swirling cloud, with CATMAP re-cutting the last 1.45&nbsp;s. The sweep raises HUNGER: the birds land on the note's overtones and the cloud turns into a chord.<br>
<audio controls preload="none" src="docs/media/audio/preset-18-murmuration.ogg"></audio><br>
<a href="docs/media/audio/preset-18-murmuration.ogg">preset-18-murmuration.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-18-murmuration.png" width="360" alt="Level and spectrogram of 18 MURMURATION"></td>
</tr>
<tr>
<td>
<b>19&nbsp; ENDLESS</b><br>
SPIRAL + ZENO (DEPTH 45&nbsp;%, RUSH 80&nbsp;%) &middot; sweeps <code>CLIMB</code><br>
SPIRAL's octave staircase over ZENO's tremolo, which rushes forever. The sweep takes CLIMB across its range: falling, then still and in key in the middle, then rising.<br>
<audio controls preload="none" src="docs/media/audio/preset-19-endless.ogg"></audio><br>
<a href="docs/media/audio/preset-19-endless.ogg">preset-19-endless.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-19-endless.png" width="360" alt="Level and spectrogram of 19 ENDLESS"></td>
</tr>
<tr>
<td>
<b>20&nbsp; SUB GHOST</b><br>
GHOST &middot; sweeps <code>LIFT</code><br>
Low notes heard an octave down, with no low notes in them: SHIFT sits on its phantom-octave detent. The sweep raises LIFT, taking away the low partials one by one: the phantom octave is strongest at the start, and towards the top only a whistling band of high partials is left.<br>
<audio controls preload="none" src="docs/media/audio/preset-20-sub-ghost.ogg"></audio><br>
<a href="docs/media/audio/preset-20-sub-ghost.ogg">preset-20-sub-ghost.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-20-sub-ghost.png" width="360" alt="Level and spectrogram of 20 SUB GHOST"></td>
</tr>
<tr>
<td>
<b>21&nbsp; UNDERTONE</b><br>
BOUNCE + RUIN (KEEP 20&nbsp;%, ROT 20&nbsp;%) &middot; sweeps <code>SHAKE</code><br>
A ball on a table that shakes at the note, its SKIN near felt. The sweep shakes harder: from buzzing chatter through the undertone windows and the chaotic growl between them.<br>
<audio controls preload="none" src="docs/media/audio/preset-21-undertone.ogg"></audio><br>
<a href="docs/media/audio/preset-21-undertone.ogg">preset-21-undertone.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-21-undertone.png" width="360" alt="Level and spectrogram of 21 UNDERTONE"></td>
</tr>
<tr>
<td>
<b>22&nbsp; BOILING ICE</b><br>
FROST + CATMAP (MIX 25&nbsp;%, TWIST <code>MAP 4</code>) &middot; sweeps <code>LEASH</code> &middot; after a warm-up<br>
FROST folded almost to the top, into a boil, with CATMAP re-cutting the past. The sweep tightens LEASH, from a free boil to the note pinned while the timbre keeps churning.<br>
<audio controls preload="none" src="docs/media/audio/preset-22-boiling-ice.ogg"></audio><br>
<a href="docs/media/audio/preset-22-boiling-ice.ogg">preset-22-boiling-ice.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-22-boiling-ice.png" width="360" alt="Level and spectrogram of 22 BOILING ICE"></td>
</tr>
<tr>
<td>
<b>23&nbsp; LEAKY PAGE</b><br>
BITROT + XRUN (LOAD 30&nbsp;%, BUFFER <code>1024 FRAMES</code>) &middot; sweeps <code>READ</code><br>
BITROT's leaking flash page, with XRUN's deliberate stalls underneath: the 43&nbsp;Hz motorboat of a stuck 1024-frame buffer, then a catch-up at double speed. The sweep moves READ across the page: clean in the middle, bits flipping towards either end.<br>
<audio controls preload="none" src="docs/media/audio/preset-23-leaky-page.ogg"></audio><br>
<a href="docs/media/audio/preset-23-leaky-page.ogg">preset-23-leaky-page.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-23-leaky-page.png" width="360" alt="Level and spectrogram of 23 LEAKY PAGE"></td>
</tr>
<tr>
<td>
<b>24&nbsp; CAT DREAM</b><br>
GLASS + CATMAP (MIX 70&nbsp;%, TWIST <code>ECHO</code>) &middot; sweeps <code>BRIGHT</code><br>
Short GLASS strikes into CATMAP at a straight echo. Half a second after the last note the phrase starts to dream; the dream lasts about 16&nbsp;s, so the file holds only its first four seconds or so.<br>
<audio controls preload="none" src="docs/media/audio/preset-24-cat-dream.ogg"></audio><br>
<a href="docs/media/audio/preset-24-cat-dream.ogg">preset-24-cat-dream.ogg</a> (14&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/preset-24-cat-dream.png" width="360" alt="Level and spectrogram of 24 CAT DREAM"></td>
</tr>
</table>

### A GENERATE phrase

<table>
<tr>
<td>
<b>A GENERATE take</b><br>
MOTIF, seed 1977, 16 steps at 100&nbsp;BPM &middot; DRIFT in D Dorian, all settings at their defaults<br>
<audio controls preload="none" src="docs/media/audio/generate-phrase.ogg"></audio><br>
<a href="docs/media/audio/generate-phrase.ogg">generate-phrase.ogg</a> (26.5&nbsp;s)
</td>
<td><img src="docs/media/spectrograms/generate-phrase.png" width="360" alt="Level and spectrogram of the GENERATE take: three seconds of silence, then the looping phrase"></td>
</tr>
</table>

This one is not a render but a take: CAPTURE's automatic recording, made
while the self-running GENERATE demo (`--demo 13`) played the phrase the
default settings make (the MOTIF method, seed 1977, 16 steps at 100 BPM) on
the default sound, DRIFT in D Dorian. It is the 0:27 take in the CAPTURE
screenshot below. The first 3 s are silence: automatic capture keeps 3 s
from before the first sound, and as the demo plays from the moment it
starts, its history held nothing yet. Then the 2.4 s loop plays about ten
times.

## Screens

All nineteen screens the self-running demo opens (`--demo 0` to `18`), saved
with `--screenshot` from the installed release with default settings, and
scaled 2× from the 480×272 panel. The take times, the free space and the
battery level are the device's own at the moment the pictures were made.

### TOUCH

<table>
<tr>
<td><img src="docs/media/screens/00-touch.png" width="400" alt="TOUCH mode played by the demo's synthetic finger"><br>The pad, played by the demo's synthetic finger: DRIFT in D Dorian over two octaves (<code>D3-D5</code>), the Y axis on <code>COLOUR</code>. The finger sits on the line between F and G, sounding G3 (the G column is lit), and the red <code>AUTO</code> light shows a take being recorded. DRIFT draws no picture, so the pad shows only its grid.</td>
<td><img src="docs/media/screens/08-help.png" width="400" alt="The keyboard shortcut list"><br>The <code>KEYBOARD SHORTCUTS</code> list, opened with <code>/</code> or a tap on the title bar anywhere but the mode tag. Only TOUCH has one.</td>
</tr>
</table>

### Panels

<table>
<tr>
<td><img src="docs/media/screens/01-key.png" width="400" alt="The KEY panel"><br><code>KEY (ROOT NOTE)</code>: twelve roots, <code>D</code> chosen.</td>
<td><img src="docs/media/screens/02-scale.png" width="400" alt="The SCALE panel"><br><code>SCALE</code>: the fifteen scales and modes, <code>DORIAN</code> chosen.</td>
</tr>
<tr>
<td><img src="docs/media/screens/03-range.png" width="400" alt="The RANGE panel"><br><code>RANGE</code>: the pitch mode (<code>SCALE</code>, <code>CHROMATIC</code>, <code>FREE</code>), <code>LOWEST OCTAVE</code> 1–6 and <code>WIDTH IN OCTAVES</code> 1–4.</td>
<td><img src="docs/media/screens/04-y-axis.png" width="400" alt="The Y AXIS panel"><br><code>Y AXIS</code>: what up and down on the pad controls. The engine's three controls (here DRIFT's, <code>COLOUR</code> chosen), eight sound and effect controls, and the amounts of the five module effects.</td>
</tr>
<tr>
<td><img src="docs/media/screens/05-sound.png" width="400" alt="The SOUND panel"><br><code>SOUND</code>: the engine (tap it for the picker), its three controls, <code>VOLUME</code>, <code>ATTACK</code>, <code>RELEASE</code> and <code>GLIDE</code>, all at their defaults.</td>
<td><img src="docs/media/screens/16-engines.png" width="400" alt="The engine picker"><br>The engine picker, <code>ENGINE - EACH REMEMBERS ITS OWN SETTINGS</code>: all sixteen engines with their tags.</td>
</tr>
<tr>
<td><img src="docs/media/screens/06-fx.png" width="400" alt="FX page 1"><br>FX page 1 at its defaults: drive, filter, chorus, delay and reverb, <code>EFFECTS ON</code> and <code>MORE FX &gt;</code>.</td>
<td><img src="docs/media/screens/17-fx-page-2.png" width="400" alt="FX page 2"><br>FX page 2: RUIN and SWARM, each with an amount and a second control, a description and a live picture (empty here: an effect draws only while something sounds and its amount is above 0, or was in the last 45&nbsp;s; both amounts are at their default 0&nbsp;%).</td>
</tr>
<tr>
<td><img src="docs/media/screens/18-fx-page-3.png" width="400" alt="FX page 3"><br>FX page 3: CATMAP, ZENO and XRUN. <code>TWIST</code> reads <code>ECHO</code>, <code>BUFFER</code> reads <code>1024 FRAMES</code>, and the mark on <code>RUSH</code> shows where it holds still.</td>
<td><img src="docs/media/screens/07-presets.png" width="400" alt="The PRESET panel"><br><code>PRESETS - TAP TO LOAD, HOLD TO SAVE YOUR OWN</code>: the 24 factory sounds.</td>
</tr>
</table>

### GENERATE

<table>
<tr>
<td><img src="docs/media/screens/13-generate.png" width="400" alt="GENERATE mode playing a phrase"><br>GENERATE playing at 100&nbsp;BPM: the MOTIF phrase from seed 1977, seven notes in sixteen steps, the sounding note in cream.</td>
<td><img src="docs/media/screens/14-generate-shape.png" width="400" alt="The SHAPE panel"><br><code>SHAPE</code>: the five methods, <code>8</code>, <code>16</code> or <code>32 STEPS</code>, <code>TEMPO</code> and six controls, at their defaults.</td>
</tr>
<tr>
<td><img src="docs/media/screens/15-generate-save.png" width="400" alt="The SAVE panel"><br><code>PHRASES - TAP TO LOAD, HOLD TO SAVE THIS ONE</code>: eight phrase slots (all <code>EMPTY</code> here) and <code>EXPORT AS MIDI FILE</code>.</td>
<td></td>
</tr>
</table>

### CAPTURE

<table>
<tr>
<td><img src="docs/media/screens/09-capture.png" width="400" alt="CAPTURE mode listing three takes"><br>CAPTURE listing the three takes recorded while these pictures were made: the GENERATE phrase (0:27) and two from the self-playing pad, newest first.</td>
<td><img src="docs/media/screens/10-capture-setup.png" width="400" alt="The SETUP panel"><br><code>SETUP</code>: the four capture settings at their defaults, and the room left on the device that day.</td>
</tr>
<tr>
<td><img src="docs/media/screens/11-capture-rename.png" width="400" alt="Naming a recording"><br><code>NAME THIS RECORDING</code>: type on the keyboard, then ENTER.</td>
<td><img src="docs/media/screens/12-capture-confirm.png" width="400" alt="The delete question"><br><code>DELETE THIS RECORDING?</code> <code>KEEP</code> is highlighted; a tap on <code>DELETE</code> or the Y key deletes, a tap on <code>KEEP</code> or any other key keeps the take.</td>
</tr>
</table>

## The sixteen engines

An engine is one monophonic voice with a character of its own and three
controls, which it remembers when you switch away and back. The synth around
it owns the pitch and its GLIDE, the envelope (ATTACK, RELEASE), the effects,
VOLUME and the output stage, and these work the same way for every engine.
Engines 1–4 are the classic ones, heard on the device. Engines 5–9 are the
strange module's first batch (installed, no feedback yet) and 10–16 its
second (installed, not heard yet); each of the twelve draws what it is doing
behind the pad.

<table>
<tr>
<td><img src="docs/media/engines/engine-01-pure.png" width="200" alt="The pad with PURE: only the grid, the classic engines draw no picture"><br><b>PURE</b> &mdash; CLEAN TONE</td>
<td><img src="docs/media/engines/engine-02-glass.png" width="200" alt="The pad with GLASS: only the grid"><br><b>GLASS</b> &mdash; BELLS, METAL</td>
<td><img src="docs/media/engines/engine-03-drift.png" width="200" alt="The pad with DRIFT: only the grid"><br><b>DRIFT</b> &mdash; WANDERING SAWS</td>
<td><img src="docs/media/engines/engine-04-dust.png" width="200" alt="The pad with DUST: only the grid"><br><b>DUST</b> &mdash; LO-FI, NOISE</td>
</tr>
<tr>
<td><img src="docs/media/engines/engine-05-throat.png" width="200" alt="THROAT's picture: the mouth's response curve with the drone's harmonics as dots, over a scrolling harmonic piano roll"><br><b>THROAT</b> &mdash; OVERTONE SONG</td>
<td><img src="docs/media/engines/engine-06-morpho.png" width="200" alt="MORPHO's picture: its history as a kymograph, the cell ring as a membrane and the body as a wave"><br><b>MORPHO</b> &mdash; LIVING TISSUE</td>
<td><img src="docs/media/engines/engine-07-room.png" width="200" alt="ROOM's picture: a waterfall of generations, the room's modes as dots and the output waveform"><br><b>ROOM</b> &mdash; LUCIER'S ROOM</td>
<td><img src="docs/media/engines/engine-08-nand.png" width="200" alt="NAND's picture: the flash page's bits as a grid and the corrupted single cycle as a wave"><br><b>NAND</b> &mdash; ROTTING FLASH</td>
</tr>
<tr>
<td><img src="docs/media/engines/engine-09-accord.png" width="200" alt="ACCORD's picture: the partner voice's orbit over the map of intervals it can lock to"><br><b>ACCORD</b> &mdash; TWO VOICES</td>
<td><img src="docs/media/engines/engine-10-wires.png" width="200" alt="WIRES' picture: the loudest wire's standing wave, the vortex street and the harmonic staircase"><br><b>WIRES</b> &mdash; AEOLIAN HARP</td>
<td><img src="docs/media/engines/engine-11-hive.png" width="200" alt="HIVE's picture: the twelve birds with trails, the perch landscape as a wave and the scent memory"><br><b>HIVE</b> &mdash; FLOCKING BIRDS</td>
<td><img src="docs/media/engines/engine-12-spiral.png" width="200" alt="SPIRAL's picture: the pitch spiral with a spike per partial, over a scrolling spectrogram"><br><b>SPIRAL</b> &mdash; ENDLESS STAIR</td>
</tr>
<tr>
<td><img src="docs/media/engines/engine-13-ghost.png" width="200" alt="GHOST's picture: the harmonic ladder and the residue waveform"><br><b>GHOST</b> &mdash; PHANTOM PITCH</td>
<td><img src="docs/media/engines/engine-14-bounce.png" width="200" alt="BOUNCE's picture: the table surface, the ball's arcs and the impacts"><br><b>BOUNCE</b> &mdash; BOUNCING BALL</td>
<td><img src="docs/media/engines/engine-15-frost.png" width="200" alt="FROST's picture: the lattice's history and the cycle being played"><br><b>FROST</b> &mdash; FROZEN CHAOS</td>
<td><img src="docs/media/engines/engine-16-bitrot.png" width="200" alt="BITROT's picture: the page's cells as dots in four charge bands with the read thresholds as dotted lines, its bits and its wave"><br><b>BITROT</b> &mdash; LEAKING CELLS</td>
</tr>
</table>

Each picture is the pad 18.8 s into the self-playing demo (`--demo 0`) with
that engine and otherwise default settings: the finger is low on the pad,
near the line between F and G, so most pictures sound G3 (which frame is
caught, and so the note, varies a little from run to run), with the Y axis on
the engine's second control. PURE,
GLASS, DRIFT and DUST draw no picture; the twelve module engines draw theirs
behind the pad's grid about 30 times a second.

| # | Engine | Controls | What it does |
|---|---|---|---|
| 1 | **PURE** — CLEAN TONE | SHAPE, HARMONICS, VIBRATO | *clean sine that rounds into a soft square.* HARMONICS adds the octave, then the twelfth; VIBRATO sets the depth of a 5.2 Hz vibrato. |
| 2 | **GLASS** — BELLS, METAL | RATIO, BRIGHTNESS, SHIMMER | *struck bells and metallic tones.* Phase modulation with a strike: RATIO goes from pure through bell-like to clangorous, and the brightness fades after each new note. |
| 3 | **DRIFT** — WANDERING SAWS | DETUNE, COLOUR, DRIFT | *three wandering oscillators, pads and swarms.* Three band-limited saws that each wander on their own. The default engine. |
| 4 | **DUST** — LO-FI, NOISE | GRIT, NOISE, FLUTTER | *lo-fi, bit-crushed and noisy.* A rough tone and noise tuned to the note through a sample-rate and bit crusher, with worn-tape flutter. |
| 5 | **THROAT** — OVERTONE SONG | OVERTON, FOCUS, GROWL | *a drone that whistles its own harmonics.* Tuvan overtone singing: the whistle steps through harmonics 3 to 16 in tune, and GROWL drops the drone an octave (kargyraa), then two, then into chaos. |
| 6 | **MORPHO** — LIVING TISSUE | FEED, GROWTH, WARP | *a living organism grown from your past.* The oscillator is a ring of 64 cells of a reaction-diffusion chemistry, born from the last few seconds of sound; it divides, throbs and travels while you hold a note. |
| 7 | **ROOM** — LUCIER'S ROOM | AGO, RING, WALLS | *your past, re-sung through a room.* Alvin Lucier's *I am sitting in a room*, played: the instrument's own recent output, through a resonant room tuned to your note, generation after generation. |
| 8 | **NAND** — ROTTING FLASH | WEAR, BITS, SCRUB | *chip waves in flash memory that rots.* Each new phrase burns the last sound into a tiny chip-wave page, which then rots like worn-out flash while error correction repairs it or bakes in scars. |
| 9 | **ACCORD** — TWO VOICES | RATIO, PULL, RING | *one finger, two voices that lock into chords.* A circle map pulls a partner voice onto fifths, fourths, thirds and the harmonic seventh; the root stays exactly on your note. |
| 10 | **WIRES** — AEOLIAN HARP | WIND, GUSTS, GAUGE | *wind locks three wires onto their overtones.* The wind climbs the overtone series in jumps and holds each harmonic a little longer on the way down. |
| 11 | **HIVE** — FLOCKING BIRDS | SWARM, HUNGER, SCENT | *birds that flock to your notes and overtones.* Twelve sine birds perch on the note's overtones, or on the notes you played in roughly the last twelve seconds of playing. |
| 12 | **SPIRAL** — ENDLESS STAIR | CLIMB, STACK, HELIX | *a staircase that rises or falls forever.* A playable Shepard-Risset staircase: still and in key in the middle of CLIMB, rising forever above it, falling forever below. |
| 13 | **GHOST** — PHANTOM PITCH | LIFT, SHIFT, VANISH | *the pitch you hear is never physically there.* The note is made of overtones alone and your ear supplies the fundamental, so even earbuds or a small speaker that cannot play low notes give a bass. |
| 14 | **BOUNCE** — BOUNCING BALL | SHAKE, ELASTIC, SKIN | *a ball on a shaking table grows undertones.* From a pure hum through buzzing chatter to undertones an octave and a fifth, or an octave, down, with chaotic growl between them. |
| 15 | **FROST** — FROZEN CHAOS | FOLD, BLUR, LEASH | *a waveform that rewrites itself every cycle.* One cycle is a 64-cell coupled map lattice that folds itself, grown from the last moment of sound in the memory; the pitch stays exact. |
| 16 | **BITROT** — LEAKING CELLS | READ, ROT, SCRUB | *a flash page that leaks, heals and mutates.* The voice is one 32-byte page of MLC flash whose charge leaks; READ moves through the rot, and SCRUB repairs it or keeps the damage as the new wave. |

MORPHO, ROOM, NAND, WIRES and FROST work on the instrument's own last
11.9 seconds of sound, taken after the effects, so the same touch sounds
different after different music; HIVE remembers the notes you played rather
than the sound. Nine engines (THROAT, MORPHO, ROOM, ACCORD, WIRES, HIVE,
SPIRAL, GHOST, FROST) make their own stereo image, heard on headphones or a
stereo line out (the PocketCHIP has no built-in speaker). The instrument plays
one note at a time, though several engines layer voices inside that note:
DRIFT's three saws, GLASS's SHIMMER voice, ACCORD's two voices, WIRES' three
wires, HIVE's twelve birds and SPIRAL's ten partials. The manual describes
every control:
[Sound engines](docs/MANUAL.md#sound-engines),
[The strange five](docs/MANUAL.md#the-strange-five) and
[Seven more](docs/MANUAL.md#seven-more); the design notes are in
[docs/module/](docs/module/).

## Effects

Everything you play runs through one chain, in this order:

```
engine (mono, plus a stereo side from nine engines) → envelope
  → DRIVE → low-pass FILTER → DELAY → CHORUS (mono to stereo, + side) → REVERB      FX page 1
  → RUIN → SWARM                                                                    FX page 2
  → CATMAP → ZENO → XRUN                                                            FX page 3
  → DC blocker (3 Hz) → memory tap → VOLUME → limiter → 16-bit output               always on
```

| Page | Effect | Controls | What it does |
|---|---|---|---|
| 1 | Drive | `DRIVE` | soft saturation, level-compensated; 0 is exactly dry |
| 1 | Low-pass filter | `FILTER CUTOFF` 80 Hz – 12 kHz, `RESONANCE` | resonant low-pass, always in the chain while effects are on; it never self-oscillates |
| 1 | Delay | `DELAY TIME` 30 ms – 1 s, `DELAY FEEDBACK`, `DELAY MIX` | time changes glide like tape; feedback capped at 90 % and darkened on each pass |
| 1 | Chorus | `CHORUS` | thickens the sound and spreads it into stereo |
| 1 | Reverb | `REVERB` | room to hall: more is both louder and longer (0.8–4.2 s) |
| 2 | **RUIN** | `KEEP`, `ROT` | *a tape loop of everything you play, slowly disintegrating*: overdubbed onto 4.8 s of virtual tape whose oxide flakes off and spreads, pass after pass, after William Basinski's *Disintegration Loops* |
| 2 | **SWARM** | `SWARM`, `SYNC` | *four creatures call your mix in a rhythm of their own*: they live in its bass, low-mid, high-mid and treble, from frogs taking turns to one tight heartbeat; their tempo is learned from your notes and rests at 72 bpm |
| 3 | **CATMAP** | `MIX`, `TWIST` (`ECHO`, `MAP 1`–`MAP 4`, `REVERSED`, `MAP 6`–`MAP 9`) | *the cat map scrambles your last 1.45 s; let go and it dreams*: Arnold's cat map applied to time, 25 slices replayed a window later; half a second after you let go, the phrase dreams through the map's ten iterations and back to where it started (about 16 s) |
| 3 | **ZENO** | `DEPTH`, `RUSH` | *a tremolo that speeds up forever and never gets faster*: Risset's eternal accelerando, five pulse layers an octave of tempo apart; still in the middle of RUSH |
| 3 | **XRUN** | `LOAD`, `BUFFER` (`SILENT`, then 64 to 8192 `FRAMES`) | *the machine's own dropouts, played on purpose*: a stall freezes the output into the buzz of a stuck buffer, then the missed music rushes out at double speed, so no time is lost |

- **EFFECTS ON / OFF** (the button on every FX page, or F) bypasses the whole
  chain from DRIVE to XRUN, with a 5.8 ms crossfade. The output stage after it
  always runs. Factory sounds always switch the effects on.
- **Pages 2 and 3** each hold effects with an amount and a second control. At
  amount 0 an effect is completely out of the sound; all five can run at once,
  and each keeps running for 45 s after its amount reaches 0, so its tail can
  finish. All five amounts are off by default. The FX light in the title bar
  flashes amber on each of XRUN's deliberate stalls; the red `XR` counter
  still counts only real dropouts.
- **The pad's Y axis** can be given to the amount of any of the five, or to
  `CUTOFF`, `RESO`, `DRIVE`, `DLY MIX`, `DLY FB`, `CHORUS`, `REVERB` or
  `VOLUME`. Whatever it controls is the same value as its slider: moving one
  moves the other.
- **The memory tap** after the DC blocker is what MORPHO, ROOM, NAND, WIRES
  and FROST listen to: the instrument's own last 11.9 s, mixed to mono.
- **Stereo.** The chorus, the reverb, SWARM (its creatures call from the left,
  the right or both), ZENO (its pulse layers drift across the image) and nine
  engines make stereo. The PocketCHIP has no built-in speaker: everything
  leaves through its headphone jack, so the width is heard on headphones or a
  stereo line out.

**The output limiter.** The last stage, new on 2026-11-26, is linear up to
0.7 of full scale (−3.1 dBFS): anything quieter comes out bit for bit, with no
harmonics and no intermodulation. Above that it bends the peaks over smoothly,
reaching full scale only at +4.1 dBFS. It has no memory, so it cannot pump or
click. At the default volume 18 of the 24 factory sounds never reach the knee;
the other six (DRIFT PAD, SINE CHOIR, KARGYRAA, MITOSIS, FROG CHOIR, ENDLESS)
bend only their highest peaks. The old limiter coloured every sound at every
level, at −31 to −41 dB on the factory sounds at the default volume, and gave
GHOST back the fundamental it removes. The new one is installed but
**not heard yet**: it was judged from measurements only.
`fragments --old-limiter` brings the old curve back, live on the device or
with `--render`, to compare by ear. Details:
[BENCHMARKS.md](docs/BENCHMARKS.md#output-limiter-2026-11-26).

## Playing it

The full manual is [docs/MANUAL.md](docs/MANUAL.md). This is the short
version, written from the code.

### Starting and stopping

The PocketCHIP boots into the instrument. **ESC** always leaves it, from
every mode, panel and overlay: it saves any settings not yet saved, writes
any takes still held in memory to the flash, and returns to the terminal on
the first console. There, `fragments` starts the instrument again and
`desktop` opens the Linux desktop; log out of the desktop to come back. The
two never run together. ESC also quits while you are typing a take's name,
and that name is lost.

While you play, the flash health daemon is paused, because it otherwise
interrupts the sound for a moment every 42 seconds. It runs again after
20 seconds of quiet, after 20 minutes with no touch or key press, and when you
exit: the ageing flash needs it.

### The screen

- **Title bar**, left to right: `FRAGMENTS`; the mode tag (tap it for the next
  mode, TOUCH → GENERATE → CAPTURE); the record light; a summary (in TOUCH the
  key, the scale — or `CHROM` or `FREE` outside `SCALE` pitch mode — and the
  note range, such as `D DORIAN D3-D5`; in GENERATE the key, scale and tempo;
  in CAPTURE the number of takes and their size); the `FX`
  light, green while effects are on; the output level; the audio load; and
  the battery. In TOUCH, a tap anywhere else on the title bar opens the
  shortcut list.
- **Record light**: a hollow amber square means automatic capture is armed; a
  red dot with `AUTO` or `REC` means a take is being recorded; a dark square
  means auto-capture is off or recording is not available.
- **Audio load** is the share of real time the sound takes, by the wall
  clock. It turns into `XR` and a count, in red, once the sound has dropped
  out, and reads `NO SND` in red if the sound card could not be opened.
- **Battery**: a bar and the percentage. The bar is amber from 30 % down, and
  red from 15 % down when not charging. A lightning bolt means external power:
  amber while charging, grey when not.
- **Notices** replace the summary for a moment: green for 2 s, or red for 4 s
  for a warning such as `STORAGE LOW: AUTO-CAPTURE OFF`.

### TOUCH mode

Touch the pad to play. Left to right is pitch; bottom to top is the control
named in the pad's top-left corner (`^ COLOUR` by default). In `SCALE` pitch
mode the pad has one column per note of the scale plus the root on top, 15
columns for the default D Dorian over two octaves; `CHROMATIC` has one per
semitone; `FREE` is continuous. A fresh touch, or sliding into another column,
starts a new note. While a note sounds, its column lights up and its name is
shown large; with one of the module's engines, the engine's picture fills the
pad behind the grid.

| Button | What it does |
|---|---|
| **KEY** | the root note, one of 12 |
| **SCALE** | one of 15 scales and modes |
| **RANGE** | the pitch mode (`SCALE`, `CHROMATIC`, `FREE`), the lowest octave (1–6) and the width (1–4 octaves) |
| **Y AXIS** | what up and down controls: one of 16 targets |
| **HOLD** | `OFF` (sound only while touching), `LATCH` (the note keeps sounding after you lift; the next touch moves it), `DRONE` (sounds at once and never stops by itself) |
| **SOUND** | the engine and its three controls, `VOLUME`, `ATTACK`, `RELEASE` and `GLIDE` |
| **FX** | the three effects pages and the effects on/off switch |
| **PRESET** | the 24 sound slots |

KEY, SCALE and Y AXIS close as soon as you choose; SOUND and the FX pages
have a `CLOSE` button; RANGE and PRESET close when you tap their button again
(or press Backspace or Enter). SPACE silences a latched note or drone until
the next touch. Changing key or octave, or switching between two seven-note
modes, moves a held note with it, on the same step of the scale.

### Presets

Twenty-four slots in a 4 × 6 grid: tap a slot to load it, hold it for 0.7 s
to save your own sound there (it then reads `YOUR SOUND`). Keys 1–8 load and
Shift+1–8 save the first eight. Every slot starts as a factory sound built
into the program, and becomes a file only when you save there.

- **A factory sound** sets the engine and its three controls, ATTACK, RELEASE,
  GLIDE, every effect on all three pages and the Y-axis target, and switches
  the effects on. It keeps your key, scale, pitch mode, range, HOLD, tempo
  and volume.
- **Your own preset** brings back everything, key and scale included, except
  the volume, the recording preferences and the phrase generator's method,
  length, seed, EVOLVE and six SHAPE controls; the tempo does come back with
  it.
- Saving over your own preset keeps the previous file as
  `preset-N.conf.bak`. To get a factory sound back, delete that slot's file in
  `~/.local/share/fragments/presets/`.

### GENERATE mode

GENERATE makes a looping phrase and lets you push it around until it turns
into something. Time runs left to right in sixteenth notes, pitch bottom to
top in steps of the current scale.

| Button | Key | What it does |
|---|---|---|
| **PLAY** | SPACE | start or stop the loop |
| **NEW** | N | a new phrase from a new seed |
| **MUTATE** | M | change a few notes or rhythms of this one |
| **UNDO** | U | step back through up to 16 earlier versions |
| **EVOLVE** | V | when on, the phrase mutates by itself every second pass |
| **SHAPE** | S | the method (`WALK`, `MOTIF`, `ARP`, `CALL`, `WEIGHTED`), 8, 16 or 32 steps, `TEMPO` (40–240 BPM), and `DENSITY`, `LEAPS`, `SYNCOPATION`, `NOTE LENGTH`, `REPETITION`, `CHAOS (MUTATE / EVOLVE)` |
| **SAVE** | W | eight phrase slots, and `EXPORT AS MIDI FILE` |
| **MODE** | | on to CAPTURE |

- Tap the upper half of the grid to move the whole phrase up a scale step,
  the lower half to move it down (T and Shift+T). Notes at the edge of the
  range fold back.
- Choosing a method or a length, or moving DENSITY, LEAPS, SYNCOPATION, NOTE
  LENGTH or REPETITION, rebuilds the phrase **from the same seed** (TEMPO and
  CHAOS do not), so one idea changes character; the same seed and settings
  always give the same phrase.
- A phrase is stored as scale steps, so changing the key, scale or octave
  re-voices it as it plays. In TOUCH mode the pad's up and down still shape
  the sound of a playing phrase, but the pad plays no notes of its own.
- A phrase slot keeps the phrase with the complete settings it was made with.
  `EXPORT AS MIDI FILE` writes one pass, as a standard MIDI file, to
  `~/.local/share/fragments/exports/`.

### CAPTURE mode

**You do not have to do anything.** With automatic capture on (the default),
anything louder than −50 dB for more than two seconds becomes a take, which
begins three seconds *before* the first sound and ends after four seconds of
silence. Press **C** (or `REC` in CAPTURE) to record by hand instead, silences
included, until you press it again; **A** switches automatic capture on and
off.

- A take is two files in `~/.local/share/fragments/recordings/`: a 16-bit
  stereo 44.1 kHz WAV (about 10.6 MB a minute) and a `.meta` text file with
  the mode, engine, key, scale, seed and the complete sound settings.
- Takes are kept in memory while music sounds and written to the flash in the
  quiet moments between phrases, and on exit, because every flash write
  freezes the device for a moment. A power cut loses what has not been written
  yet; a take it interrupts is recovered at the next start and marked
  `recovered`.
- The browser lists the takes newest first: `PLAY` (playback is mixed in
  after the recording point, so it is never recorded again), `FAV`, `NAME`,
  `DELETE` (it asks first: a tap on `DELETE` or the Y key deletes, any other
  key keeps) and `SETUP`. Nothing is ever deleted automatically.
  `scripts/export-recordings.sh` copies everything to the development server.
- Below 500 MB free, automatic capture stops; below 200 MB nothing more is
  written. After 20 minutes with no touch or key press, automatic capture
  pauses until the next one.

### Keyboard

Everywhere: **ESC** quits, **TAB** goes to the next mode, **C** starts or
stops a manual recording, **A** switches automatic capture.

| Key | In TOUCH |
|---|---|
| ← → | key down / up a semitone |
| ↑ ↓ | octave up / down |
| `,` `.` | previous / next scale |
| P | pitch mode: `FREE` → `CHROM` → `SCALE` |
| H | HOLD: `OFF` → `LATCH` → `DRONE` |
| Y | next Y-axis target |
| E | next engine |
| F | effects on / off |
| SPACE | silence |
| `-` `=` (or keypad − +) | volume down / up |
| 1–8, Shift+1–8 | load, save preset 1–8 |
| K, S, R | KEY, SCALE, RANGE panels |
| O, X, M | SOUND, FX, PRESET panels |
| Backspace, Enter | close the open panel |
| / | the shortcut list |

- **In GENERATE:** SPACE play, N new, M mutate, U undo, V evolve, T and
  Shift+T transpose, S shape, W save; Enter or Backspace closes a panel, and
  Backspace with no panel open is UNDO. The arrows, `,` `.`, E, F, the volume
  keys, 1–8 and Shift+1–8 work as in TOUCH.
- **In CAPTURE:** ↑ ↓ select, Enter or SPACE play, F favourite, N name,
  S setup, Backspace or the Delete key deletes (then Y to confirm; any other
  key keeps). While you type a name: a–z, 0–9 and `-`, Backspace, Enter; C, A
  and TAB do not act then.

Playing notes from the keyboard is planned, not built.

### What is saved, and where

| What | Where | When |
|---|---|---|
| Settings | `~/.config/fragments/state.conf` | 5 s after you stop changing things (not while a finger is on the pad), and on exit |
| Your presets | `~/.local/share/fragments/presets/preset-N.conf` | at once when you save |
| Phrases | `~/.local/share/fragments/phrases/` | slots at once; the phrase on screen on exit |
| MIDI exports | `~/.local/share/fragments/exports/` | at once |
| Recordings | `~/.local/share/fragments/recordings/` | in quiet moments and on exit |
| Run log | `~/.local/share/fragments/logs/fragments-last.log` | at the end of every run |
| Touch calibration | `~/.config/fragments/touch.cal` | by the calibration screen ([CALIBRATION.md](docs/CALIBRATION.md)) |

Settings, presets, phrases, MIDI exports, take details and the calibration are
written atomically (the run log is simply overwritten). Sweeping the pad does
not by itself cause a settings write. Deleting `state.conf` returns the
instrument to its defaults, DRIFT in D Dorian. Updates, test runs and presets
never touch the recordings.

## The hardware, and how FRAGMENTS uses it

| | The PocketCHIP, as found on 2026-11-25 |
|---|---|
| Processor | Allwinner R8: one ARMv7 Cortex-A8 core, VFPv3 and NEON |
| Memory | 491 MB; about 370 MB available with the desktop running; no swap |
| Storage | UBIFS on MLC NAND flash, 6.6 GB, 5.6 GB free |
| Screen | 480 × 272, a 32-bit XRGB8888 framebuffer (`/dev/fb0`), no page flipping |
| Touch | resistive, single touch (`sun4i_ts`), both axes inverted |
| Keyboard | `tca8418`: ESC, letters, digits, arrows; it cannot produce Ctrl+Alt+F*n* |
| Sound | `sun4i-codec` (`hw:0,0`), stereo, out of the headphone jack; there is no built-in speaker |
| Power | AXP209 power chip; power button `axp20x-pek` |
| System | Raspbian GNU/Linux 8 (jessie), kernel 4.4.13-ntc-mlc (not preemptible), GCC 4.9.2, ALSA 1.0.28, libsndfile 1.0.25 |

- **Its own terminal.** The desktop draws through a DRM driver, so drawing to
  `/dev/fb0` under X would be invisible. FRAGMENTS runs on its own text virtual
  terminal (tty8), switched to by a small root helper, `fragments-vtrun`,
  which runs the instrument as the normal user and always switches back: the
  keyboard cannot switch terminals and the image has no `chvt`.
- **Drawing.** Everything is drawn into a backbuffer in the screen's own pixel
  format, and only the changed rectangle is copied to the framebuffer, one
  `memcpy` per row: at most 30 frames a second, and only when something
  changed. The text is four Terminus bitmap fonts, built in.
- **Input.** The evdev devices are found by what they can do, not by number,
  and grabbed exclusively, so no keystroke reaches the terminal underneath.
  The touchscreen has its own calibration.
- **Sound.** ALSA's `hw:0,0` directly, not the desktop's mixing device:
  44.1 kHz, 16-bit stereo, periods of 256 frames, four to a buffer of 1024
  frames (23.2 ms). The audio thread runs its floating-point unit in RunFast
  mode (flush-to-zero, default NaN). The image allows no real-time priority,
  so it runs at normal priority.
- **Three threads, no locks on the sound.** The audio thread renders one
  period at a time and never allocates, locks or touches a file. The UI talks
  to it through atomics, an engine's picture comes back through a sequence
  lock, and recordings leave through a ring buffer to a disk thread that
  never keeps the audio thread waiting.
- **The flash.** The NAND health daemon (`ubihealthd`) reads one flash block
  every 42.3 s, and on this kernel each read freezes every process for
  200–450 ms, which is heard as a dropout. FRAGMENTS asks the root helper to
  pause the daemon only while it is making sound. Writing to the flash
  freezes the system too, so takes are written only in quiet moments and
  settings are saved on a delay.
- **The battery** is read straight from the AXP209 over I2C every 15 s,
  read-only.
- **No X, no SDL, no network.** C++11 without exceptions or RTTI and without
  the standard containers; memory is allocated before the audio thread
  starts, and large buffers are touched once beforehand so it never takes a
  page fault.

| Measured on the device | |
|---|---|
| Sound engine, asleep | 0.03 % of the CPU |
| One engine alone (with the shared output stage) | 2.4 % (BITROT) to 6.2 % (ROOM) |
| DRIFT with every effect on all three pages | 13.7 % |
| The heaviest case, ROOM with every effect | 17.0 %, under a fifth of the CPU |
| RunFast mode | DRIFT with every effect: 16.6 % without it, 13.7 % with it |
| Sequencer timing | every step within −1 to +16 samples (0.4 ms) of its time, at 120 BPM |
| Dropouts | 85 underruns in 1392 s with the flash daemon running (some while the device was also compiling); 1 in 259 s with it paused, worst block 20 ms |
| Drawing | 4.2 ms per frame while a finger moves (phase 3, before the engines' pictures; not measured since) |
| Recording | about 10.6 MB a minute; written about fifteen times faster than real time; up to 96 MB (about nine minutes) held in memory |

The CPU figures come from `fragments --bench` on the build merged just before
the installed release (`0.1.0+c6680a2`); the installed release itself has not
been benchmarked. The title bar's load figure reads higher than these, because
it is wall-clock time and the screen is drawn on the same single core. Not
measured yet: the delay from touch to sound, the instrument's memory use, the
battery life, and dropouts with the daemon paused only while sound is made
(the scheme since 2026-11-26).

## Installing and running it on the device

**To install FRAGMENTS on your own PocketCHIP, follow
[docs/INSTALL.md](docs/INSTALL.md)**: a release package and one command,
`./install.sh`, on the device, with no compiler and no second computer.
[docs/CHIP-SETUP.md](docs/CHIP-SETUP.md) gets a PocketCHIP ready for it (Wi-Fi,
passwords, SSH, packages, reflashing), [docs/UPDATING.md](docs/UPDATING.md)
covers updates and going back, and
[docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) what to do when something
goes wrong. The rest of this section describes how the install works and how
it was set up on the device FRAGMENTS is developed on, from a development
server.

FRAGMENTS runs as an appliance: a root-owned release under `/opt/fragments`
that the PocketCHIP boots into. It was set up in two stages, on purpose
([docs/BOOT.md](docs/BOOT.md)). The first installs the commands and leaves the
boot alone, so the round trip between instrument and desktop can be tried
while a plain reboot still brings back the desktop; the second changes the
boot, and is one command to undo.

```bash
scripts/build.sh            # sync to the PocketCHIP and compile there
scripts/deploy.sh           # stage 1: install the build; sudo asks for the chip password
scripts/install-boot.sh     # stage 2, after the round trip: boot into FRAGMENTS from the next boot
                            # (it does not reboot); takes a backup, asks you to type yes, then sudo
```

Between the stages, try the round trip on the device, from its terminal:
`fragments`, ESC, `desktop`, log out, `fragments`
([BOOT.md](docs/BOOT.md#try-the-round-trip-before-changing-the-boot)).

`deploy.sh` refuses binaries that were not built from the synced source and
runs the build's own `--selftest` first; it never changes how the device
boots, and it leaves recordings, presets and settings alone. Each release goes
into `/opt/fragments/releases/<build>/`, with `current` and `previous` links
and the `fragments` and `desktop` commands in `/usr/local/bin`.

```
power on → Linux → tty1 logs chip in → "FRAGMENTS starts in 3 seconds" → instrument
                                           │ any key
                                           ▼
                                        terminal:  fragments   desktop
```

- **ESC** in the instrument returns to that terminal. **`fragments`** starts
  it again; **`desktop`** starts the existing desktop exactly as before, and
  logging out of it returns to the terminal. The two never run together.
- The instrument starts by itself only on the first console, once per boot,
  and never over SSH: after ESC, a crash or a logout you get a shell, never a
  restart loop.

**On the device now:** release `0.1.0+e91c514`, the published
[v0.1.0](https://github.com/Paco5687/fragments/releases/tag/v0.1.0), installed
on 2026-11-28 at 02:54 UTC from its release package with `./install.sh`, the
way [docs/INSTALL.md](docs/INSTALL.md) describes. The previous release,
`7d15952-dirty-92ca1a`, is kept for rollback, and `/opt/fragments/releases`
also still holds `7d15952` and `2aa245f` (the module's first batch); the
installer keeps the four newest.
`scripts/rollback.sh` swaps `current` and `previous`; running it twice returns
to where you started. An older release such as `2aa245f`, which knows nine
engines and sixteen preset slots, brings a sound set on one of the second
batch's engines back as ACCORD, ignores FX page 3, and does not see presets
saved in slots 17–24 (their files stay). Once the older release has saved its
settings they are in its format, which this release reads with FX page 3 off.

**Recovery** (from [BOOT.md](docs/BOOT.md#recovery)):

| Situation | What to do |
|---|---|
| A terminal instead of the instrument, this boot | press any key during the 3-second countdown |
| No auto-start for now | `ssh pocketchip 'touch ~/.config/fragments/no-autostart'` (delete the file to re-enable) |
| The old desktop boot back | `scripts/restore-desktop.sh`, or on the device `sudo /opt/fragments/bin/fragments-appliance disable-boot`, then reboot |
| The instrument crashes at start | it returns to the shell on tty1; `desktop` and SSH still work |
| The new release misbehaves | `scripts/rollback.sh` |
| Nothing on screen, no login on tty1 | SSH still works: `scripts/restore-desktop.sh`, then reboot |
| The flash daemon left paused with no instrument running (`sudo /opt/fragments/bin/fragments-appliance status` shows `PAUSED` on its `flash daemon` line) | `sudo pkill -CONT ubihealthd`; a reboot also clears it |
| Remove everything | `ssh -t pocketchip sudo /opt/fragments/bin/fragments-appliance uninstall` (recordings, presets and settings are kept) |

The one case with no remote way out is no screen *and* no network: then press
a key at the tty1 countdown, log in if asked, and run the `disable-boot`
command above. The key bypass, the `no-autostart` flag, `restore-desktop.sh`,
`rollback.sh` and the power button have not been tried on the device yet.

**Powering off.** From the terminal, `sudo poweroff`. A short press of the
power button shuts down cleanly once the power-button rule is installed: the
instrument writes any unsaved take first. `enable-boot` has installed that
rule only since 2026-11-26, a day after appliance mode was set up on this
device, so whether the rule is there is not recorded;
`sudo /opt/fragments/bin/fragments-appliance status` shows it, and running
`enable-boot` once more adds it. Holding the button cuts the power at once,
and a take not yet written is lost.

**SSH.** The PocketCHIP image accepts SSH logins with a password, `root`
included. `fragments-appliance secure-ssh` (keys only, no root logins, the
original saved) and a new `chip` password close that: do both once key login
works. See [BOOT.md](docs/BOOT.md#ssh).

**What has been changed on the device outside the `chip` home directory:**
`/opt/fragments` (the releases), two links in `/usr/local/bin` (`fragments`,
`desktop`), one sudo rule (`/etc/sudoers.d/fragments`), the default boot
target, a tty1 auto-login drop-in, and `/var/backups/fragments` (the originals
`enable-boot` saved). Since 2026-11-26 `enable-boot` also installs a udev rule
for the power button, and `secure-ssh`, if it is ever run, rewrites
`/etc/ssh/sshd_config`. `fragments-appliance uninstall` removes all of it
except `/var/backups/fragments` and the SSH change (run `open-ssh` first to
put the original SSH configuration back); `scripts/restore-desktop.sh` undoes
the boot change alone. The instrument pauses the flash health daemon only
while it is being played.

## Developing

```
Windows workstation ── Claude Desktop ── SSH ──> Linux development server ── SSH/rsync ──> PocketCHIP
                                                 (repository, scripts)                    (native build, runs)
```

The repository on the development server is the source of truth; the
PocketCHIP receives copies of the source (in `~/fragments-dev`, and in
`~/fragments-lab` for the DSP lab, where this README's media are also made)
and needs neither the server nor the network to run the instrument. The server
has no C/C++ compiler: everything is compiled on the PocketCHIP with its own
GCC 4.9.2. The scripts reach the device as `pocketchip`, an SSH host alias
with a dedicated key, and never ask for an SSH password; anything that needs
sudo asks you for the `chip` password, and `install-boot.sh` also asks you to
type yes.

```bash
scripts/build.sh        # sync to the PocketCHIP and compile there (a few minutes clean)
scripts/test.sh         # silent automated checks + the list of physical checks
scripts/logs.sh         # what the last run on the device recorded
scripts/deploy.sh       # install the last good build as the appliance
```

To try a build on the device before deploying it, press ESC on the device
first, then run `ssh -t pocketchip fragments-dev/target/fragments.sh`: it runs
the build tree's binary on its own terminal and asks for the `chip` password
once. A build changes nothing that is running until `scripts/deploy.sh`
installs it, but it competes for the single core, so build when nobody is
playing.

| Script | What it does | Changes on the device |
|---|---|---|
| `discover-target.sh` | read-only hardware and software report | none |
| `setup-target.sh` | creates the working directories | home directory only |
| `sync.sh` | copies the source to `~/fragments-dev` | `~/fragments-dev` only |
| `build.sh [make args]` | sync, then `make` on the device; log in `logs/build.log` | `~/fragments-dev/build` |
| `test.sh` | silent automated checks, then the physical checks to do by hand | writes the run log |
| `logs.sh [--system]` | shows the run logs (and kernel messages) | none |
| `backup.sh` | pulls user data and the boot and desktop configuration to `backups/` | none |
| `export-recordings.sh [dir]` | pulls recordings, phrases, MIDI exports and presets to `exports/`; deletes nothing | none |
| `deploy.sh` | checks and self-tests the last build, then installs it root-owned | `/opt/fragments`, `/usr/local/bin`, `/etc/sudoers.d/fragments`; asks for sudo |
| `rollback.sh` | switches back to the previously installed release | `/opt/fragments/current`, `previous`; asks for sudo |
| `install-boot.sh` | boot into FRAGMENTS (backup, typed confirmation, then sudo) | default target, tty1 auto-login, `~/.profile` hook, power-button udev rule, the saved originals in `/var/backups/fragments` |
| `restore-desktop.sh` | boot to the desktop again, exactly as before | reverses the boot changes |
| `install-launcher.sh` | the old development launcher and desktop icon; superseded by `deploy.sh`, which removes them; do not run it on the appliance: its `~/bin/fragments` comes first on the PATH and would start the build tree instead of the installed release | home directory only |
| `lab.sh` | builds one engine or effect into the offline DSP lab and runs it | `~/fragments-lab/NAME`; never opens the sound card |
| `readme-media.sh` | makes this README's screenshots, samples and spectrograms | `~/fragments-lab/readme-media`; draws on the screen, makes no sound |

**Tests.** `scripts/test.sh` runs 31 checks on the device, against the last
build in `~/fragments-dev/build` (not the installed release): 6 on the
prototype and the platform (binaries present, the calibration self-test, the
hardware probe, a muted demo, the 480×272 screen, touchscreen and keyboard
found) and 25 on the instrument (`--selftest`, `--render`, `--diagnostics`, a
muted self-playing run that must not save settings, each of the 18 screens of
`--demo 1` to `18`, a 20 s run that records into a scratch folder, and the
real recordings left alone). Underruns are reported, not failed, and
so is a sound card held by the running instrument. `fragments --selftest`
alone holds 79 checks: scales, settings, presets, the output limiter, every
engine for 8 s with its three controls, VOLUME, DRIVE, RESONANCE, DELAY
FEEDBACK and MIX, CHORUS, REVERB and all five page-2/3 effects at maximum (the
filter half open) and then decaying to exact silence, the phrase generator,
the sequencer, MIDI export and capture. `test.sh` writes the instrument's run
log in the real home directory, replacing the last session's log (fetch it
first with `scripts/logs.sh` if it matters), and its demos draw on the
device's screen, so do not run it while someone is playing.

**The DSP lab.** `scripts/lab.sh NAME engine|effect CLASS HEADER "SOURCES" -- COMMAND`
builds one engine or effect on its own on the device, with no sound card, and
runs `render` (a tour of notes and control sweeps), `check` (189 extreme
settings, control jumps, partial blocks, tails), `bench` (median, 95th
percentile and worst of 2000 blocks) or `scope` (its picture). Results land in
`lab-out/NAME/`; `tools/spectrogram.py` and `tools/scope2png.py` turn them into
pictures. Every engine and effect of the module was built this way. Adding an
engine touches `src/audio/module.h`, `src/core/settings.*` and the `Makefile`
([DEVELOPMENT.md](docs/DEVELOPMENT.md#the-dsp-lab-new-engines-and-effects-without-listening)).

**This README's pictures and sounds** are made by one script, from the
installed release unless `BIN` names another build:

```bash
scripts/readme-media.sh
BIN=fragments-dev/build/fragments scripts/readme-media.sh
```

On the device, in `~/fragments-lab/readme-media`, it saves every demo screen
(`--demo 0` to `18`) and the pad with each of the sixteen engines with
`--screenshot`, renders every factory sound with `--render`, records the
GENERATE take into a scratch folder, and compresses the WAV files to Ogg
Vorbis with a converter of a few lines compiled there against the device's
libsndfile (nothing is installed). Back on the server it turns the
screenshots into PNGs scaled 2× (`tools/fb2png.py`), draws the spectrograms
(`tools/spectrogram.py --width 480`) and rewrites `docs/media/`; the raw files
and a table of levels stay in `lab-out/readme-media/`. Nothing makes a sound
(the demos are muted on the null audio device, and `--render` never opens the
sound card), and every run gets a scratch home directory, so the player's
settings, presets, recordings and run log are untouched. It refuses to start
while the instrument is running and holds the lab lock. It takes about ten
minutes, during which the device's screen shows each demo; the demos still
read the touchscreen and keyboard, so leave the device alone meanwhile.

**Rules for the device:** no `apt upgrade`, `dist-upgrade` or `autoremove`, no
kernel or graphics-stack changes, no SDL development packages, no swap on
NAND, no reboot without the owner; simulate (`apt-get -s`) before installing
anything, and prefer not installing anything.

## Status

**The PocketCHIP boots straight into FRAGMENTS.** Phases 1–5 and 9 are done
and installed. The device runs release `0.1.0+e91c514`
([v0.1.0](https://github.com/Paco5687/fragments/releases/tag/v0.1.0)),
installed on 2026-11-28 at 02:54 UTC from the release package with
`./install.sh`. `scripts/test.sh` passed 31 of 31 checks on that build, the
installed programs are byte-identical to the package's, and the installed
binary passes its own `--selftest`, 79 of 79.

**As of 2026-11-28 this release has not been played yet**: the player's own run log
(`~/.local/share/fragments/logs/fragments-last.log`) is still from a session
of `2aa245f` that ended with ESC at 13:25 UTC on 2026-11-27. So the strange
module's second batch — seven engines (WIRES, HIVE, SPIRAL, GHOST, BOUNCE,
FROST, BITROT), a third effects page (CATMAP, ZENO, XRUN) and eight more
factory sounds — the transparent output limiter and the fixes for notes played
after a pause are installed but not yet heard. The first batch (THROAT,
MORPHO, ROOM, NAND, ACCORD; RUIN and SWARM; engine pictures; eight factory
sounds) and the fixes from a stability audit of the project and the device,
both installed on 2026-11-26, have had no feedback from the owner yet. Still
to build: SAMPLE mode, looping, live MIDI and in-app export.

| Area | State |
|---|---|
| **Installed release** | `0.1.0+e91c514` (v0.1.0) since 2026-11-28, installed from the release package with `./install.sh`; `7d15952-dirty-92ca1a` kept for rollback; **not played yet** |
| SSH key auth, `pocketchip` host alias | done |
| Hardware/software discovery | done — [docs/HARDWARE.md](docs/HARDWARE.md) |
| Sync / native build / test / log / backup scripts | done; `scripts/readme-media.sh` makes this README's media |
| Framebuffer renderer, fonts, drawing primitives, widgets | verified on the panel (prototype); the TOUCH screen seen on the panel by the owner while playing; the other instrument screens checked from screenshots only |
| evdev touch + keyboard, native calibration | verified by hand |
| ALSA output | audible and playable. The dropout every 42 s (NAND health daemon) was fixed by pausing the daemon while playing, confirmed on 2026-11-25 for a whole-session pause (one underrun in 259 s); about one ordinary underrun in four minutes remains. The present scheme, paused only while sound is made (2026-11-26), has not been measured yet ([docs/BENCHMARKS.md](docs/BENCHMARKS.md)) |
| Console/VT handling, ESC exit, restore | verified: X → VT 8 → X, ESC and timeout exits |
| **TOUCH mode** — XY pad, key, 15 scales, scale/chromatic/free pitch, range, Y-axis targets, hold/latch/drone | played on the device: works well. This release's additions to it (the 4 × 4 engine picker, FX page 3, centre marks on sliders) are installed but not played yet |
| **Engines** — PURE, GLASS, DRIFT, DUST | heard on the device: "much better" than the first, plain PURE; 2.6–3.4 % CPU each |
| **Effects** — drive, low-pass, delay, stereo chorus, stereo reverb | heard on the device; DRIFT with every effect on all three pages uses 13.7 % CPU |
| **Output limiter** — linear up to −3.1 dBFS (`--old-limiter` brings the old one back) | installed 2026-11-27; measured, **not heard yet** — [docs/BENCHMARKS.md](docs/BENCHMARKS.md#output-limiter-2026-11-26) |
| **Factory presets** — the first eight sounds | heard on the device |
| **Strange module, first batch** — THROAT, MORPHO, ROOM, NAND, ACCORD engines; RUIN and SWARM effects (FX page 2); engine pictures; eight more presets | installed 2026-11-26; built and checked offline on the device (renders, spectrograms, extreme-setting checks, CPU); **no feedback from the owner yet**. Its fixes for notes played after a pause came with 7d15952 and are **not heard yet** — [docs/MANUAL.md](docs/MANUAL.md#the-strange-five), design notes in [docs/module/](docs/module/) |
| **Strange module, second batch** — WIRES, HIVE, SPIRAL, GHOST, BOUNCE, FROST, BITROT engines; CATMAP, ZENO, XRUN effects (FX page 3); eight more presets | built and checked offline on the device the same way; installed 2026-11-27; **not heard yet** — [docs/MANUAL.md](docs/MANUAL.md#seven-more) |
| **Battery and charging indicator** | built; read 79 % charging, then 70 % on battery after unplugging; **not yet confirmed by eye on the panel** |
| **Persistence** — settings, 24 presets (saving over your own keeps the previous one as `.bak`) | built and self-tested on the device |
| **GENERATE mode** — seeded phrase generator (five methods), sequencer, mutate / evolve / undo, transposition, phrase slots, MIDI file export | built and installed; self-tests pass on the device; **no feedback from the owner yet** |
| **CAPTURE mode** — automatic and manual recording with pre-roll, metadata, browser, playback, favourites, rename, delete | automatic capture is producing takes in real use (two by the last count, one saved during a reboot); the browser, playback, naming and deleting have **no feedback from the owner yet** |
| `fragments --diagnostics`, `--bench`, `--selftest`, `--render` | done; `--diagnostics` reports a sound card held by the running instrument as BUSY rather than failing |
| **Appliance mode** — root-owned install in `/opt/fragments`, `fragments` and `desktop` commands, mutual exclusion, boot into the instrument, recovery | **installed and working**: the device boots into FRAGMENTS, ESC gives a terminal, `desktop` and `fragments` switch between the two — [docs/BOOT.md](docs/BOOT.md). The bypass, `no-autostart`, restore and rollback paths and the power button not yet exercised; whether the power-button rule is on the device is not recorded |
| SSH hardening (`secure-ssh`) and a new `chip` password | available — [docs/BOOT.md](docs/BOOT.md#ssh) |
| Custom scales, keyboard-played notes | planned |
| In-app export to USB storage; MIDI export of touch playing | planned (takes are plain WAV + text and `scripts/export-recordings.sh` fetches them) |
| SAMPLE mode; GRAIN engine; looping; live USB MIDI | planned (phases 6–8) |

### Planned

SAMPLE mode, with a GRAIN engine behind the same engine interface; looping;
live USB MIDI (the kernel modules are present, but nothing has been tried with
a controller); custom scales; notes played from the keyboard; export to USB
storage from inside the instrument; MIDI export of touch playing.

Waiting for the owner, as the documents list it:

1. Play this release, with the CHANGELOG's list of what to listen for (pure
   tones should lose a faint rough haze; GHOST's phantom low note should sound
   more like a phantom; nothing should get quieter or click), and compare
   `fragments` with `fragments --old-limiter`.
2. Try the recovery paths not yet exercised: the 3-second bypass,
   `no-autostart`, `restore-desktop.sh`, `rollback.sh` and the power button.
3. Decide about the daily maintenance jobs that can still cause a dropout
   ([HARDWARE.md](docs/HARDWARE.md#system-maintenance-jobs-not-changed)).
4. Decide whether the image's battery script, which writes two files to the
   flash every 3 seconds, may be pointed at `/run`
   ([HARDWARE.md](docs/HARDWARE.md#battery)).

## Repository layout

```
src/app/        the instrument: main loop, title bar, TOUCH, GENERATE and CAPTURE modes (fragments)
src/capture/    recorder (history ring, takes, playback) and the recordings library
src/audio/      synth, sound engines, effects, sequencer; module.h registers the module's engines and effects
src/core/       scales, settings and presets, phrases and the phrase generator, MIDI files, helpers
src/ui/         touch widgets, engine pictures
src/gfx/        drawing primitives and embedded fonts
src/platform/   framebuffer, evdev input, ALSA output, console/VT, calibration, battery, flash daemon, diagnostics
src/proto/      hardware validation prototype (fragments-proto)
src/tools/      fragments-vtrun: run a command on its own virtual terminal
tests/lab/      offline DSP lab: render, check and time one engine or effect on the device
install.sh      build (if needed) and install, run on the PocketCHIP itself
scripts/        development-server scripts (sync, build, test, deploy, lab, package, README media, ...)
target/         scripts that run on the PocketCHIP; target/appliance/ holds the installed commands
tools/          generators and converters used on the development server
docs/           documentation; docs/module/ the module's design notes; docs/media/ this README's media
```

## Documentation

- [docs/INSTALL.md](docs/INSTALL.md) — installing it on a PocketCHIP: release
  package, from the source on the device, or with a development server
- [docs/UPDATING.md](docs/UPDATING.md) — updating, and going back to the
  release before
- [docs/CHIP-SETUP.md](docs/CHIP-SETUP.md) — getting a PocketCHIP ready today:
  power, sound, Wi-Fi, passwords, SSH, packages, reflashing, with sources
- [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) — what to do when
  something goes wrong
- [docs/MANUAL.md](docs/MANUAL.md) — playing it: screen, controls, keyboard
  shortcuts, sound engines, effects, presets, GENERATE, CAPTURE, what is saved
- [docs/HARDWARE.md](docs/HARDWARE.md) — what the device actually is, and what
  that means for the design; the raw survey is
  [docs/hardware-discovery.txt](docs/hardware-discovery.txt)
- [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) — environment, SSH, build,
  deploy, scripts, the DSP lab
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — structure and the decisions
  behind it
- [docs/HARDWARE-PROTOTYPE.md](docs/HARDWARE-PROTOTYPE.md) — running and
  checking the prototype
- [docs/CALIBRATION.md](docs/CALIBRATION.md) — touchscreen calibration
- [docs/BENCHMARKS.md](docs/BENCHMARKS.md) — measurements on the real hardware
- [docs/BOOT.md](docs/BOOT.md) — appliance mode: installing, booting into the
  instrument, recovery, power button, SSH
- [docs/module/](docs/module/) — design notes for the strange module's engines
  and effects (all seventeen built), each ending with its as-built notes and
  review: [throat](docs/module/throat.md), [morpho](docs/module/morpho.md),
  [room](docs/module/room.md), [nand](docs/module/nand.md),
  [accord](docs/module/accord.md), [wires](docs/module/wires.md),
  [hive](docs/module/hive.md), [spiral](docs/module/spiral.md),
  [ghost](docs/module/ghost.md), [bounce](docs/module/bounce.md),
  [frost](docs/module/frost.md), [bitrot](docs/module/bitrot.md),
  [ruin](docs/module/ruin.md), [swarm](docs/module/swarm.md),
  [catmap](docs/module/catmap.md), [zeno](docs/module/zeno.md),
  [xrun](docs/module/xrun.md)
- [docs/THIRD-PARTY.md](docs/THIRD-PARTY.md) — font licence
- [The listening page](https://paco5687.github.io/fragments/) — `docs/index.html`,
  made from this README by `tools/listen_page.py` and served by GitHub Pages
- [docs/media/](docs/media/) — this README's screenshots, engine pictures,
  sound samples and spectrograms, made by `scripts/readme-media.sh`
  ([made-with.txt](docs/media/made-with.txt) names the release)
- `docs/manual-*.png` and `docs/proto-screenshot.png` — the screenshots shown
  in the manual and the prototype guide
- [CHANGELOG.md](CHANGELOG.md)

Not written yet, because the features do not exist yet: a guide to in-app
export, and notes on live MIDI.

## Credits and licences

- **Terminus Font.** The four bitmap fonts are glyphs of Terminus Font, under
  the SIL Open Font License 1.1, "Copyright (c) 2010 Dimitar Toshkov Zhekov,
  with Reserved Font Name 'Terminus Font'". Only the bitmaps for printable
  ASCII are embedded, unmodified, in `src/gfx/font_data.cpp`, generated by
  `tools/psf2c.py` from the `console-setup-linux` console fonts. The full
  notice and licence are in [docs/THIRD-PARTY.md](docs/THIRD-PARTY.md), the
  only third-party material it lists.
- **Libraries.** At run time the programs use the device's own ALSA,
  libsndfile, C library and C++ runtime; none of them is part of this
  repository.
- **Ideas.** The module's designs name the work they draw on: Alvin Lucier's
  *I am sitting in a room* (ROOM), William Basinski's *Disintegration Loops*
  (RUIN), Tuvan overtone singing (THROAT), Gray-Scott reaction-diffusion
  (MORPHO), Arnold's circle map and cat map (ACCORD, CATMAP), Kuramoto
  oscillators (SWARM), Shepard tones and Risset's endless glissando and
  eternal accelerando (SPIRAL, ZENO), Huggins' dichotic pitch (GHOST) and
  Kaneko's coupled map lattices (FROST).
- **FRAGMENTS itself** is open source under the MIT licence: see
  [LICENSE](LICENSE). The embedded font keeps its own licence (above).

