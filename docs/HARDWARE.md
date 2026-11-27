# Hardware and software discovery

Collected on 2026-11-25 with `scripts/discover-target.sh` (raw output:
[hardware-discovery.txt](hardware-discovery.txt)) and `fragments-proto --info`.
Everything here was read from the device; nothing was installed or changed.

## Confirmed

| Item | Value |
|---|---|
| OS | Raspbian GNU/Linux 8 (jessie), armhf, glibc 2.19 |
| Kernel | 4.4.13-ntc-mlc, not preemptible, jiffy-resolution scheduler clock |
| CPU | 1 × ARMv7 Cortex-A8 (Allwinner R8), VFPv3 + NEON |
| RAM | 491 MB total, ~370 MB available with the desktop running, no swap |
| Storage | UBIFS on NAND, 6.6 GB, 5.6 GB free |
| Toolchain | GCC/G++ 4.9.2, GNU Make 4.0, pkg-config 0.28, git 2.1.4, rsync 3.1.1 |
| Libraries | ALSA 1.0.28 (dev), libsndfile 1.0.25 (dev); SDL 1.2 and SDL2 runtime only |
| User | `chip` is in `video`, `input`, `audio` (and `sudo`, password required) |
| Limits | `rtprio` 0, `memlock` 64 kB — no real-time scheduling or `mlockall` as shipped |

### Display

- `/dev/fb0`: 480×272 visible and virtual (no page flipping), 32 bpp,
  stride 1920 bytes, 522 240 bytes mapped, XRGB8888 (R 8@16, G 8@8, B 8@0, no alpha).
- The X desktop uses the **armsoc DRM driver**, not fbdev. `/dev/fb0` is the
  kernel's fbdev emulation and is *not* what X shows: drawing to it while the
  desktop is on screen is invisible. FRAGMENTS therefore needs its own text
  virtual terminal, which also matches the "desktop and instrument are
  mutually exclusive" requirement.
- Console cursor blink is already off; fbcon is the console driver.

### Input

| Device | Name | Notes |
|---|---|---|
| Touchscreen | `1c25000.rtp` (sun4i_ts) | resistive, single touch, `ABS_X`/`ABS_Y` 0..4095, `BTN_TOUCH`; no pressure axis |
| Keyboard | `tca8418` | has ESC, letters, digits, arrows; key repeat supported |
| Power button | `axp20x-pek` | `KEY_POWER` only; ignored by FRAGMENTS |

- Both axes are inverted relative to the screen. The X11 calibration on this
  image is `3980 226 3564 343` (raw value at left, right, top, bottom); the
  prototype uses it as its default until a native calibration exists.
- The PocketCHIP keyboard cannot produce Ctrl+Alt+F*n*, and the image has no
  `kbd` package (`chvt`, `openvt` are missing). Switching virtual terminals
  needs a program with root rights — hence `fragments-vtrun`.

### Audio

- Card 0 `sun4i-codec`, device `hw:0,0`. Formats S16_LE and S32_LE, 1–2
  channels, 8–192 kHz, period 32–32768 frames, buffer 64–262144 frames.
- Negotiated by the prototype: 44 100 Hz, stereo, S16_LE, 256 × 4 frames (23.2 ms).
- `~/.asoundrc` routes the `default` device through dmix with an 8192-frame
  (186 ms) buffer. FRAGMENTS opens `hw:0,0` directly instead; the two cannot
  play at the same time, which is fine because the desktop is not running
  while the instrument is.
- Mixer levels were left exactly as found (Power Amplifier 89 %, −7 dB).

### Battery

- The kernel exposes only `axp20x-usb` under `/sys/class/power_supply`; there
  is no battery device in sysfs.
- The AXP209 power chip answers on `/dev/i2c-0`, address 0x34, and `chip` is
  in the `i2c` group. FRAGMENTS reads three registers, read-only, every 15
  seconds: 0x00 (external power present), 0x01 (charging), 0xB9 (fuel gauge
  percentage), plus 0x78/0x79 (battery voltage) for diagnostics. Nothing is
  ever written to the chip, which the kernel's own driver also uses.
- **This image runs a battery script every 3 seconds, as root, that writes two
  files to the NAND flash each time** (`chip-battery-status-update.timer` →
  `/usr/local/sbin/chip-battery-update-status` →
  `/usr/local/lib/chip-battery-status/{percentage,charging}`). It feeds the
  desktop's panel indicator. That is about 58 000 small flash writes a day.
  It was first suspected of causing the audio dropouts; measurement showed it
  does not (see "NAND health daemon" below). It is still needless flash wear.
  **Nothing has been changed**; pointing the script at `/run` (RAM) needs the
  owner's approval.
- FRAGMENTS falls back to those files only if the chip cannot be read.

### NAND health daemon — the cause of the audio dropouts

`ubihealthd -d /dev/ubi0 -r 86400 ...` reads every one of the flash's 2042
erase blocks (2 MB each) once a day to catch bit errors early: one block
every 42.3 seconds. On this non-preemptible kernel each read stops **every**
user process for 200–450 ms.

Evidence, 2026-11-25:

- A 23-minute playing session logged underruns at 56.83, 98.41, 140.13 and
  182.10 s: intervals of 41.6, 41.7 and 42.0 s. The two earlier prototype
  runs (27.5 s; 27.07 and 110.60 s) fit the same 41.8 s period.
- A probe that sleeps 20 ms at a time and watches `ubihealthd`'s CPU counter
  saw stalls of 442 ms and 216 ms, 41.96 s apart, each in the same step in
  which `ubihealthd` consumed CPU. Nothing else stalled in 95 s.
- 86 400 s ÷ 2042 blocks = 42.3 s.

Consequences:

- Real-time priority for the audio thread would **not** help: the whole
  system is held inside the kernel, not out-competed by another process.
- No playable buffer size covers 450 ms.
- The daemon protects the MLC flash and must not be removed. Pausing it
  (`SIGSTOP`) while the instrument is playing and resuming it (`SIGCONT`)
  afterwards only delays its daily sweep by the length of the session.

**Fix (approved by the owner, 2026-11-25):** `target/fragments.sh` starts the
instrument through `fragments-vtrun -p ubihealthd`. The root helper pauses the
daemon once the display has switched and resumes it when the instrument
exits. Resuming does not rely on that helper surviving: before pausing
anything it forks a guardian that waits on a pipe and sends `SIGCONT` the
moment the helper is gone, whether it exited, crashed or was killed. Nothing
is installed and no system file is changed; a reboot always restores the
daemon regardless. Each run log says whether the daemon was paused, and
`fragments --diagnostics` reports its current state.

**Confirmed 2026-11-25.** A 259-second session with the daemon paused (six of
its 42-second cycles) logged one underrun instead of the six or more expected,
and the worst block took 20 ms instead of 200–450 ms. Afterwards the daemon
was running again and the display was back on the desktop. If the daemon is
ever found paused with no instrument running: `sudo pkill -CONT ubihealthd`.

Starting the instrument directly from a text console, without the helper,
does not pause the daemon.

**Changed 2026-11-26: paused only while someone plays.** In appliance mode
the instrument runs for days, and pausing the daemon for a whole session
meant it almost never ran. That matters on this device: the 2026-11-26 audit
found 30 erase blocks already past the daemon's bit-flip thresholds (42 and
56 of a possible 64), so the MLC flash is losing data retention and the
sweeps are what refresh those blocks. The helper now keeps the daemon running
and listens on a pipe (file descriptor 9, `FRAGMENTS_CONTROL_FD`) instead.
The instrument checks once a second: it writes `P` when it starts making sound
and `R` after 20 s of quiet; after 20 minutes with no touch or key press, a
drone that is still sounding counts as quiet. Before every signal the helper
checks that the process really is the root-owned `/usr/sbin/ubihealthd`, so a
reused process number can never be stopped by mistake. The guardian still
continues the daemon if anything dies, and the pipe closing (the instrument
exiting or crashing) continues it too. Each run log reports how often and for
how long the daemon was paused.

### System maintenance jobs (not changed)

Two standard Debian jobs still write to the flash on a timer and are heard as
a dropout if they land while you play:

- `systemd-tmpfiles-clean` runs 15 minutes after boot and every 24 h after
  that (one underrun at exactly its start time was found in a session log).
- `cron.daily` runs at 06:25 UTC (there is no anacron): `updatedb` walks the
  whole root filesystem and writes the locate database, plus `mandb`,
  `logrotate` and a dpkg backup. It has never run on this device because the
  device has never been on at 06:25; the first run is the heaviest.
  `ionice` does not help on UBIFS.

Nothing was changed, because both are system changes for the owner to decide.
Options, from least to most invasive: avoid playing around 06:25 UTC; disable
only the locate database (`sudo chmod -x /etc/cron.daily/mlocate`, which
`run-parts` then skips; undo with `chmod +x`); or move the `cron.daily` line in
`/etc/crontab` to an hour the instrument is never played.

### Flash writes freeze the system too

Not only the health daemon's reads: writing a recording to the NAND as it was
played caused 18 underruns a minute (225 ms stalls on each sync). This is why
FRAGMENTS keeps takes in memory and writes them only when nothing is sounding,
unless memory runs short, too many takes are waiting or the battery is almost
empty (see [BENCHMARKS.md](BENCHMARKS.md) and
[ARCHITECTURE.md](ARCHITECTURE.md)), and why settings are saved on a delay
rather than as controls move.

### MIDI

- `/dev/snd/seq` exists; `snd-seq`, `snd-seq-midi`, `snd-usbmidi-lib` and
  `snd-usb-audio` modules are present. USB MIDI host support looks feasible;
  nothing has been tested with a real controller.

### Session and boot

- systemd, default target `graphical.target`; LightDM auto-logs `chip` into
  Xfce on tty7 (`X ... vt7 -novtswitch`). A getty is running on tty1.
- Details and the appliance plan: [BOOT.md](BOOT.md).

## Design consequences

1. **Render on a text VT, never under X.** Confirmed necessary, not just preferred.
2. **XRGB8888 fast path.** The backbuffer format equals the device format, so
   presenting is a row `memcpy`; other depths go through a slower generic path.
3. **Measure with the wall clock.** `CLOCK_THREAD_CPUTIME_ID` advances in 5 ms
   steps on this kernel and cannot be used for DSP load.
4. **The NAND health daemon stalls the whole system every 42 seconds** for
   200–450 ms (see above). This, not CPU load, is what causes audio dropouts.
   It is paused only while someone plays, because the aging flash needs it.
5. **No `rtprio`, no `memlock`.** Granting the `audio` group a small real-time
   priority is a narrow, reversible change (one file in
   `/etc/security/limits.d/`), but it is a system change and has not been made.
