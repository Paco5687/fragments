# Development environment

```
Windows workstation ── Claude Desktop ── SSH ──> Linux development server ── SSH/rsync ──> PocketCHIP
                                                 (repository, scripts)                    (native build, runs)
```

The repository on the development server is the source of truth. The
PocketCHIP only ever receives copies, in `~/fragments-dev` (the source) and in
`~/fragments-lab` (the DSP lab and the README media), and never needs the
server, the network or SSH to run the instrument.

The specification suggests `/srv/fragments` for the repository. It currently
lives in `~/fragments` because `/srv` is root-owned on this server; nothing
depends on the path, so it can be moved at any time.

The development server has no C/C++ compiler. All compilation happens on the
PocketCHIP.

## SSH

- Host alias `pocketchip` in `~/.ssh/config` → `chip@<your device's
  address>:22`. The scripts only ever use the alias (`FRAGMENTS_HOST` in
  `scripts/common.sh` changes it).
- Dedicated key `~/.ssh/pocketchip_ed25519` (no passphrase, used only for this
  host, `IdentitiesOnly yes`). The public half is in
  `~chip/.ssh/authorized_keys` on the device.
- `StrictHostKeyChecking yes`, with the device's ED25519 host key pinned. To
  confirm it out-of-band, run this **on the PocketCHIP's own keyboard and
  screen** and compare it with the fingerprint `ssh` showed you:

  ```bash
  ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub
  ```

- The device runs OpenSSH 6.7. No legacy algorithms had to be enabled; the
  only host-scoped compatibility setting is `WarnWeakCrypto no`, which
  silences the client's post-quantum key-exchange warning for this host.
- No passwords, keys or other secrets are stored in the repository
  (`.gitignore` blocks the usual file names as a second line of defence).
- Every script first checks key login with `BatchMode=yes`, which never
  prompts, so SSH never asks for a password and no script sends one. Where
  root is needed (`deploy.sh`, `rollback.sh`, `install-boot.sh`,
  `restore-desktop.sh`) the script opens an interactive session and `sudo` on
  the device asks you for the `chip` password; `install-boot.sh` also asks you
  to type `yes` first.

On every device: change the default `chip` password
(`ssh -t pocketchip passwd`), and, once key login is trusted, run
`fragments-appliance secure-ssh` (keys only, no root logins; see
[BOOT.md](BOOT.md#ssh)).

## Directories

| Where | Path | Purpose |
|---|---|---|
| Server | `~/fragments` | repository |
| Server | `logs/`, `backups/`, `exports/` | script output, git-ignored |
| Device | `~/fragments-dev` | synced source + `build/` (disposable) |
| Device | `/opt/fragments` | production install (appliance mode; see [BOOT.md](BOOT.md)) |
| Device | `~/.config/fragments` | configuration |
| Device | `~/.local/share/fragments/{recordings,samples,loops,phrases,presets,exports,metadata,logs}` | user data; never synced over, never deleted by scripts |

## Scripts

All run on the development server. `FRAGMENTS_HOST` (the SSH host alias) and
`FRAGMENTS_DEV_DIR` (the build tree) can be overridden from the environment.
The other variables at the top of `scripts/common.sh` are read by only some
scripts: the programs use `~/.config/fragments` and `~/.local/share/fragments`
regardless, and everything that installs or runs a release uses
`/opt/fragments`.

| Script | What it does | Changes on the device |
|---|---|---|
| `discover-target.sh` | hardware/software report | none |
| `setup-target.sh` | creates the device directories above, except `/opt/fragments` | home directory only; `/opt/fragments` is created root-owned by `deploy.sh` (`--system` is gone) |
| `sync.sh` | rsync source to `~/fragments-dev` (not `docs/media/`, which the device does not need) | `~/fragments-dev` only |
| `build.sh [make args]` | sync + `make` on the device; log in `logs/build.log` | `~/fragments-dev/build` |
| `test.sh` | silent automated checks, then lists the physical checks | overwrites the last-run logs; its demo runs draw on the screen |
| `logs.sh [--system]` | shows run logs (and kernel messages) | none |
| `backup.sh` | pulls user data and boot/desktop config to `backups/` | none |
| `export-recordings.sh [dir]` | pulls recordings, loops, phrases, exports, metadata and presets | none |
| `deploy.sh` | refuses binaries not built from the synced source, self-tests the build, then installs it root-owned under `/opt/fragments` with the `fragments` / `desktop` commands and the sudo rule | `/opt/fragments`, `/usr/local/bin`, `/etc/sudoers.d/fragments`; asks for sudo |
| `rollback.sh` | switches back to the previously installed release | swaps `/opt/fragments/current` and `previous`; asks for sudo |
| `install-boot.sh` | boot into FRAGMENTS (backup, typed confirmation, then sudo) | default target, tty1 auto-login, `~/.profile` hook, power-button udev rule (originals saved in `/var/backups/fragments`) |
| `restore-desktop.sh` | boot to the desktop again, exactly as before | reverses the four changes above |
| `install-launcher.sh` | development convenience: `fragments` command and desktop icon from the build tree | home directory only; superseded by `deploy.sh`, which removes them |
| `lab.sh NAME engine\|effect CLASS HEADER "SOURCES" [-D...] -- COMMAND` | builds one engine or effect into the offline DSP lab and runs `render`, `check`, `bench` or `scope` on it; results in `lab-out/NAME/` | `~/fragments-lab/NAME` only; never opens the sound card |
| `package.sh` | makes the release package `dist/fragments-pocketchip.tar.gz` (and its `.sha256`) from the last build, which must be of the current, committed source: the three programs, the appliance scripts, `install.sh`, the licences and the guides | none (reads the build, runs its self-test) |
| `readme-media.sh` | makes the README's pictures and sounds from the installed release (or `BIN=...`): every `--demo` screen and the pad with each engine (`--screenshot`), every factory sound (`--render`) and a GENERATE take, compressed to Ogg Vorbis on the device, plus spectrograms; writes `docs/media/`, raw files in `lab-out/readme-media/`. About ten minutes; leave the device alone meanwhile, because the demos still read the touchscreen and keyboard | `~/fragments-lab/readme-media` only; draws on the screen, never makes a sound, uses a scratch HOME |

See [BOOT.md](BOOT.md) for the staged procedure and recovery.

**Without a development server.** `install.sh` in the repository's root runs
on the PocketCHIP itself: in a copy of the source it compiles, in a release
package the programs are already there; either way it runs the self-test and
then `sudo target/appliance/fragments-appliance install`, the same install
`deploy.sh` performs ([INSTALL.md](INSTALL.md)). **A release** is a tag, the
package from `scripts/package.sh` and its checksum, published with
`gh release create`; the file name never changes, so the address in
INSTALL.md always fetches the latest.

**Developing against an appliance.** The device now boots into the instrument,
which holds the sound card. `scripts/build.sh` still works at any time, but it
competes for the single core and can make a playing instrument stutter; build
when nobody is playing, or press ESC on the device first. While the instrument
is running, `--diagnostics` cannot test the sound card: it reports it busy,
which is not a failure (`scripts/test.sh` notes it as INFO). The build tree in
`~/fragments-dev` and the installed release in `/opt/fragments` are separate: a
build changes nothing installed or running; `scripts/deploy.sh` installs it,
and a running instrument picks it up only when it is next started.

## Build

```bash
scripts/build.sh            # incremental
scripts/build.sh clean all  # from scratch
```

C++ flags: `-std=c++11 -fno-exceptions -fno-rtti -O2 -g -Wall -Wextra`, plus
`-mcpu=cortex-a8 -mfpu=neon -mfloat-abi=hard` when built on the device
(`armv7l`). `fragments` links ALSA, libsndfile, pthread, libm and librt;
`fragments-proto` the same without libsndfile. The version string is
`0.1.0+<build id>`: `git describe --always` of the commit, with `-dirty-` and a
fingerprint of the changes added for an uncommitted build
(`scripts/common.sh`).

## Running on the device

```bash
ssh -t pocketchip fragments-dev/target/fragments.sh              # the instrument
ssh -t pocketchip fragments-dev/target/proto.sh --calibrate      # touch calibration
ssh pocketchip fragments-dev/build/fragments --diagnostics       # report, no display needed
ssh pocketchip fragments-dev/build/fragments --bench             # CPU cost per stage
```

The first two take over the PocketCHIP's screen and need the `chip` sudo
password once (to switch virtual terminals). The instrument's launcher also
pauses the flash health daemon while it is played; see
[HARDWARE.md](HARDWARE.md).

## The DSP lab: new engines and effects without listening

`tests/lab` builds one engine or effect on its own, with the device's real
compiler, and runs it with no sound card (`scripts/lab.sh`, above). Commands:

- `render out/X.wav [--mode tour|hold|phrase] [--note N] [--seconds S]
  [--a --b --c | --amount --aux]` — an engine's tour is 24 s: a low note, a
  high note, a held note with each control swept in turn, a D Dorian phrase
  and the tail. An effect's tour is 30 s of a test signal through it: 4 s at
  the given settings, the amount and then the second control swept, and the
  tail after the input stops at 12 s.
- `check` — for engines: 189 extreme settings (peak, NaN), control jumps,
  partial blocks of 16–215 frames, reset mid-note, a 60 s wander (runaway,
  DC), an empty memory ring and a valid picture. For effects: exact
  bypass at amount 0, a 25-setting grid, tails below −80 dB within 42 s,
  control jumps and partial blocks.
- `bench` — median, 95th percentile and worst of 2000 blocks.
- `scope out/X.txt` — the engine's (or effect's) picture at several moments.

`tools/spectrogram.py` and `tools/scope2png.py` turn the results into images
on the development server (`scope2png.py` draws an engine's picture at the
TOUCH pad's 474 x 203, and with `--fx` an effect's at its FX-page box,
468 x 186). Builds and benchmarks take a lock on the device
(`/tmp/fragments-lab.lock`), so several can be started at once without one
skewing another's timing; builds, renders and checks run at the lowest CPU
priority (nice 19) and only a benchmark runs at normal priority, so a
benchmark is barely disturbed by other workers' renders and a playing
instrument keeps the core. A new engine is registered in `src/audio/module.h`,
`EngineId`, `kEngineInfo` and `kEngineDefaults` in `src/core/settings.*` and
`MODULE_SRCS` in the `Makefile` (the synth holds up to `Synth::kMaxEngines`
= 20; the self-test checks that the synth and the settings agree). A new
effect also needs a slot: `Synth::kFxSlots`, its `P_FX*` parameters and stage
bit, `kNumFxSlots` and a `Settings` pair, and a place on an effects page in
`src/app/touch_mode.cpp`. `fragments --bench` then times it in the real
synth.

**The listening page.** `docs/index.html` is what GitHub Pages serves at
<https://paco5687.github.io/fragments/>: the README's sounds with working
players (Ogg Vorbis, with MP3 copies for browsers that need them) and the
engine pictures. `tools/listen_page.py` writes it from the README's *Listen*
and *The sixteen engines* sections, so edit the README and run the tool, never
the page; `scripts/readme-media.sh` runs it at its end, and
`tools/listen_page.py --check` tells whether the page is current.

## Rules for the device

No `apt upgrade`/`dist-upgrade`/`autoremove`, no kernel or graphics-stack
changes, no SDL development packages, no swap on NAND, no reboot without the
owner, no boot changes before phase 9 is approved. Simulate (`apt-get -s`)
before installing anything, and prefer not installing anything.

## Regenerating the fonts

```bash
tools/psf2c.py > src/gfx/font_data.cpp   # needs console-setup-linux fonts on the server
```
