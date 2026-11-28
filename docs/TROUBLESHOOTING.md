# When something goes wrong

Two commands answer most questions. Neither changes anything:

```bash
fragments --diagnostics
```

```bash
sudo /opt/fragments/bin/fragments-appliance status
```

The first reports what the instrument finds: screen, touchscreen, keyboard,
sound card, battery, the folders it uses. The second reports what is installed
and how the device boots. After every session the instrument also writes what
happened to `~/.local/share/fragments/logs/fragments-last.log`.

If you ask for help in an
[issue](https://github.com/Paco5687/fragments/issues), the output of those two
commands and that log say most of what is needed.

## Installing

| What you see | What to do |
|---|---|
| `wget` stops with `ERROR 403: Server failed to authenticate the request` | The PocketCHIP's old `wget` garbles the address GitHub redirects a release download to. Use `curl -L -o FILE ADDRESS` as in [INSTALL.md](INSTALL.md#1-a-release-package), or `wget --no-iri` |
| `curl`, `wget` or `git` fails with a certificate error | Check the date (`date`): a PocketCHIP that has not reached a time server can be years off ([CHIP-SETUP.md](CHIP-SETUP.md#the-clock)). Otherwise download on another computer and copy the file over with `scp` ([INSTALL.md](INSTALL.md#1-a-release-package)) |
| `install.sh`: "run this as the normal user" | Run it as `chip`, without `sudo`; it asks for sudo itself |
| `install.sh`: "cannot compile, missing: ..." | Install what it lists ([INSTALL.md](INSTALL.md#2-from-the-source-on-the-device)), or use a release package, which needs no compiler |
| `apt-get` cannot find or download packages | The package addresses the PocketCHIP came with are gone: [CHIP-SETUP.md](CHIP-SETUP.md#packages-apt) |
| "the build fails its self-test" | Nothing was installed. The lines marked `FAIL` say what differs on your device: please report them |
| `ssh` answers `Permission denied (publickey)` | The PocketCHIP accepts keys only (`secure-ssh` was run) and does not know this computer's key. Log in from a computer whose key it has, or type on the PocketCHIP's own keyboard; from either, add the new computer's public key as a line in `~/.ssh/authorized_keys`, or bring password logins back with `sudo /opt/fragments/bin/fragments-appliance open-ssh` ([BOOT.md](BOOT.md#ssh)) |
| `sudo` does not accept the password | It is the password of `chip` (on a fresh image, `chip`: [CHIP-SETUP.md](CHIP-SETUP.md#passwords)) |

## Starting

| What you see | What to do |
|---|---|
| "The Linux desktop is running, and FRAGMENTS does not run alongside it." | Stop the desktop first: `sudo /opt/fragments/bin/fragments-desktop stop`, then log in on the PocketCHIP's own keyboard and type `fragments` ([INSTALL.md](INSTALL.md#try-it)) |
| "FRAGMENTS is already running." | It is on the PocketCHIP's screen; ESC on its keyboard leaves it |
| "Cannot start FRAGMENTS from here: the password-less helper is not set up." | The sudo rule is missing: run the installer again, and look at `sudo /opt/fragments/bin/fragments-appliance status` |
| After a crash the screen keeps the instrument's last picture, and the terminal shows no text | Type `/opt/fragments/bin/fragments --restore-tty` on the PocketCHIP's keyboard, blind if need be: it puts the terminal back into text mode. A reboot always does |
| The PocketCHIP boots to a terminal, not the instrument | The start-up runs once per boot, on the first console only. Type `fragments`. `sudo /opt/fragments/bin/fragments-appliance status` shows whether the boot change and its hook are in place and whether the `no-autostart` bypass is on |
| Nothing on the screen after a boot | [BOOT.md](BOOT.md#recovery): SSH still works, and `disable-boot` brings the desktop boot back |

## Sound

| What you hear | What to do |
|---|---|
| Nothing at all | The PocketCHIP has no speaker: plug headphones into the jack. Push the plug in fully; a half-inserted plug gives one channel or none |
| Still nothing | Look at the title bar. `NO SND` in red means the sound card could not be opened (another program has it; the desktop must not be running). Otherwise check the level: the SOUND panel's `VOLUME`, and the card's own mixer with `alsamixer` (the output control is `Power Amplifier`) |
| A short gap about every 42 seconds | The flash health daemon. FRAGMENTS pauses it while you play, through its root helper; if `fragments` printed "starting without the root helper", the sudo rule is missing ([HARDWARE.md](HARDWARE.md)) |
| Occasional clicks or gaps, and a red `XR` count in the title bar | The system was busy with something else for a moment. Close other programs and SSH sessions that are doing work; compiling on the device while playing always causes them |
| Low notes are weak in small headphones | Try the GHOST engine: it builds low notes from overtones alone |

## The pad

| What you see | What to do |
|---|---|
| The crosshair is beside the finger | Calibrate the touchscreen: [CALIBRATION.md](CALIBRATION.md) |
| Notes stick when two fingers touch | The panel is resistive and reads one touch; two give a point between them |
| No reaction to touch at all | `fragments --diagnostics` must list a `[touch]` device. If the desktop also ignores touch, it is the hardware or its ribbon cable |

## Recording and storage

| What you see | What to do |
|---|---|
| `STORAGE LOW: AUTO-CAPTURE OFF` | Less than 500 MB is free. Delete takes in CAPTURE, or copy them off first: they are plain WAV files in `~/.local/share/fragments/recordings/` (`scp`, or `scripts/export-recordings.sh` from a development server) |
| A take is missing its end after the power went | Takes are written to the flash in quiet moments; what was still in memory is lost with the power. A take that was being written is recovered at the next start and marked `recovered` |

## The device itself

Not specific to FRAGMENTS; from other owners' reports, see
[CHIP-SETUP.md](CHIP-SETUP.md).

| What you see | What to do |
|---|---|
| It switches off suddenly | Usually power: a better supply and a short cable ([CHIP-SETUP.md](CHIP-SETUP.md#power-and-battery)) |
| Wi-Fi stalls | Its power saving: `sudo iwconfig wlan0 power off` ([CHIP-SETUP.md](CHIP-SETUP.md#wi-fi)) |
| The date is wrong after every start | The CHIP has no clock battery; it sets the time from the network ([CHIP-SETUP.md](CHIP-SETUP.md#the-clock)) |
| It no longer boots at all | Reflashing: [CHIP-SETUP.md](CHIP-SETUP.md#reflashing) |

## Getting back to where you were

- **The release before this one:** `sudo /opt/fragments/bin/fragments-appliance rollback` ([UPDATING.md](UPDATING.md#going-back)).
- **The desktop boot:** `sudo /opt/fragments/bin/fragments-appliance disable-boot`.
- **No FRAGMENTS at all:** `sudo /opt/fragments/bin/fragments-appliance uninstall`; recordings, presets and settings stay.
- **Factory sounds and settings:** delete `~/.config/fragments/state.conf` for the default settings, or a file in `~/.local/share/fragments/presets/` to get that slot's factory sound back.
