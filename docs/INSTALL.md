# Installing FRAGMENTS on a PocketCHIP

Three ways, from the easiest:

1. [A release package](#1-a-release-package) — no compiler, about ten minutes.
2. [From the source, on the device](#2-from-the-source-on-the-device) — the
   PocketCHIP compiles it itself.
3. [With a development server](#3-with-a-development-server) — if you want to
   change the code.

All three end with the same root-owned install under `/opt/fragments`, and
none of them changes how the PocketCHIP boots until you say so. Updating is in
[UPDATING.md](UPDATING.md); a PocketCHIP that is not on your network yet, or
whose password is still the default, is in [CHIP-SETUP.md](CHIP-SETUP.md);
when something goes wrong, [TROUBLESHOOTING.md](TROUBLESHOOTING.md).

## Before you start

**What it has been tested on.** FRAGMENTS has been built, installed and played
on one PocketCHIP so far: kernel `4.4.13-ntc-mlc`, a Debian 8 "jessie" system
(it reports itself as Raspbian 8) with the Xfce desktop started by LightDM.
The instrument itself uses only the framebuffer, the input devices and ALSA,
so it should behave the same on other PocketCHIP images with that kernel, but
nobody has tried yet. The `desktop` command and the boot switch are known to
fit only an image whose desktop is started by LightDM; see
[Other images](#other-images). Reports are welcome as
[issues](https://github.com/Paco5687/fragments/issues).

**You need:**

- a PocketCHIP that boots, with its keyboard and touchscreen working;
- headphones, or a speaker with its own amplifier, in the headphone jack: the
  PocketCHIP has **no built-in speaker**;
- the PocketCHIP on your Wi-Fi ([CHIP-SETUP.md](CHIP-SETUP.md#wi-fi)), or
  another way to copy one file to it;
- the password of its user `chip`, for `sudo`.

You can type the commands on the PocketCHIP's own keyboard, in its terminal,
or from another computer over SSH (`ssh chip@<its address>`; a freshly flashed
PocketCHIP may need its SSH server installed first:
[CHIP-SETUP.md](CHIP-SETUP.md#ssh)): both work for everything on this page
except playing.

**What the install changes** outside the home directory of `chip`:
`/opt/fragments` (the releases), two links in `/usr/local/bin` (`fragments`
and `desktop`) and one sudo rule, `/etc/sudoers.d/fragments`, which lets
`chip` run two root-owned helpers without a password
([BOOT.md](BOOT.md#the-password-less-rule-precisely) says exactly what that
gives away). Booting into the instrument, which is optional, adds four more
small changes ([below](#boot-straight-into-fragments)).
[Everything can be removed again](#removing-it).

## 1. A release package

The package holds the programs as compiled on a PocketCHIP. They need only
libraries that the tested image already has (ALSA, libsndfile, the C and C++
runtimes); `install.sh` checks, and names any that are missing on yours.

On the PocketCHIP:

```bash
curl -L -o fragments-pocketchip.tar.gz https://github.com/Paco5687/fragments/releases/latest/download/fragments-pocketchip.tar.gz
```

(With `wget`, add `--no-iri`: the PocketCHIP's old `wget` otherwise garbles
the address GitHub redirects it to, and stops with `ERROR 403`.)

```bash
tar xzf fragments-pocketchip.tar.gz
```

```bash
cd fragments-*-pocketchip && ./install.sh
```

(If an older package was unpacked here before, more than one folder matches:
name the new one instead of the `*`.)

`install.sh` runs the instrument's self-test (a minute or two, silent), then
asks for the `chip` password once and installs. Run it as `chip`, not with
`sudo`. `./install.sh --check` does everything except the install.

If the PocketCHIP cannot reach GitHub at all (a certificate error: check its
[clock](CHIP-SETUP.md#the-clock) first), download the file on another computer
and copy it over:

```bash
scp fragments-pocketchip.tar.gz chip@<its address>:
```

Each release page also has a `.sha256` file; `sha256sum fragments-pocketchip.tar.gz`
on the PocketCHIP should print the same number.

Then [try it](#try-it).

## 2. From the source, on the device

The PocketCHIP compiles FRAGMENTS itself, with its own GCC 4.9. A build from
scratch takes about five minutes.

It needs a compiler and two header packages, which the image does not have
until you install them. This only works if `apt-get` on your PocketCHIP can
still reach a package archive: see [CHIP-SETUP.md](CHIP-SETUP.md#packages-apt).
Look before you install; `-s` only simulates:

```bash
sudo apt-get install -s build-essential pkg-config libasound2-dev libsndfile1-dev
```

If the list is short and removes nothing, run it again without `-s`. Do **not**
run `apt-get upgrade` or `dist-upgrade` on a PocketCHIP: its kernel and
graphics packages are unmaintained, and an upgrade can leave it unable to
boot.

Then, with `git` (`sudo apt-get install git`, if it is missing):

```bash
git clone https://github.com/Paco5687/fragments.git
```

```bash
cd fragments && ./install.sh
```

Without `git`, the source also comes as an archive:

```bash
wget -O fragments.tar.gz https://github.com/Paco5687/fragments/archive/refs/heads/main.tar.gz
```

```bash
tar xzf fragments.tar.gz && cd fragments-main && ./install.sh
```

`install.sh` tells you which of the tools are missing, compiles, runs the
self-test and installs, as above.

Then [try it](#try-it).

## 3. With a development server

For working on the code: the repository lives on another Linux computer, whose
scripts copy the source to the PocketCHIP, compile and test it there over SSH,
and install it. [DEVELOPMENT.md](DEVELOPMENT.md) describes the set-up, and
[BOOT.md](BOOT.md) the staged install:

```bash
scripts/build.sh      # copy the source to the PocketCHIP and compile it there
scripts/test.sh       # silent automated checks
scripts/deploy.sh     # install it (sudo on the device asks for the chip password)
```

## Try it

FRAGMENTS and the desktop never run at the same time: the instrument draws
straight on the screen. So, before the boot is changed, the desktop has to
step aside by hand.

1. Close what is open on the desktop, then send the device to its text
   terminal. Over SSH is the tried way; from the desktop's own terminal it
   should work too, but has not been tried:

   ```bash
   sudo /opt/fragments/bin/fragments-desktop stop
   ```

2. On the PocketCHIP's own keyboard, log in as `chip`.
3. Type `fragments`. Touch the pad: you should hear it in the headphones.
   [MANUAL.md](MANUAL.md) explains the screen. **ESC** leaves the instrument.
4. Type `desktop` to get the desktop back. A reboot does the same: the boot
   has not been changed.

If the pad plays in the wrong place under your finger, calibrate the
touchscreen: [CALIBRATION.md](CALIBRATION.md). To see what is installed (this
and `fragments --version` and `fragments --diagnostics` work from anywhere,
also over SSH and while the desktop is up):

```bash
sudo /opt/fragments/bin/fragments-appliance status
```

## Boot straight into FRAGMENTS

Optional, and one command to undo. Do it once the round trip above works:

```bash
sudo /opt/fragments/bin/fragments-appliance enable-boot
```

From the next boot the PocketCHIP logs `chip` in on its first console, counts
down three seconds (any key stops it and leaves you at the terminal) and
starts the instrument. ESC gives the terminal; `fragments` and `desktop`
switch between the two. The command changes the default boot target, adds an
auto-login for the first console, a hook at the end of `~/.profile` and a rule
that makes a short press of the power button shut down cleanly; it saves the
originals in `/var/backups/fragments`. [BOOT.md](BOOT.md) describes all of it,
and what to do if the device comes up with a blank screen.

To boot into the desktop again, exactly as before:

```bash
sudo /opt/fragments/bin/fragments-appliance disable-boot
```

## Removing it

```bash
sudo /opt/fragments/bin/fragments-appliance uninstall
```

This undoes the boot change, and removes the two commands, the sudo rule and
`/opt/fragments`. Your recordings, presets and settings stay where they are
(`~/.local/share/fragments` and `~/.config/fragments`); delete those two
folders yourself if you want them gone too. The saved originals in
`/var/backups/fragments` also stay.

- If you ran `secure-ssh` ([CHIP-SETUP.md](CHIP-SETUP.md#ssh)) and want
  password logins back, run
  `sudo /opt/fragments/bin/fragments-appliance open-ssh` **before**
  uninstalling: afterwards that command is gone, and the original
  configuration has to be copied back by hand from `/var/backups/fragments`.
- If the PocketCHIP was booting into FRAGMENTS, reboot afterwards
  (`sudo reboot`) to return to the desktop.

## Other images

- **The `desktop` command** starts LightDM and then waits for an Xfce session
  to end, which is how it knows that you logged out. On an image with another
  desktop it should still start it, but it cannot tell when you leave it:
  reboot, or run `sudo /opt/fragments/bin/fragments-desktop stop`, to get the
  terminal back. On an image without LightDM it does nothing useful.
- **`fragments`** refuses to start while LightDM is running, on any image.
- **The flash health daemon** (`ubihealthd`) is paused while you play, because
  on the tested kernel it interrupts the sound every 42 seconds
  ([HARDWARE.md](HARDWARE.md)). An image without it loses nothing.
- **The sound card** is opened as `hw:0,0`. `fragments --diagnostics` reports
  what the instrument finds: screen, touchscreen, keyboard, sound card.

If you try FRAGMENTS on another image, the output of `fragments --diagnostics`
in an [issue](https://github.com/Paco5687/fragments/issues) would help the
next person.
