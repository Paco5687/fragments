# Appliance mode: booting into FRAGMENTS

Two stages, on purpose. Stage 1 installs the commands and changes nothing
about how the device starts, so the whole instrument ↔ desktop round trip can
be tried while a plain reboot still brings back the desktop as always. Stage 2
changes the boot, and is one command to undo.

**State on 2026-11-25: both stages have been run by the owner and the device
boots into FRAGMENTS.**

| Check | Result | Evidence |
|---|---|---|
| Stage 1 install | done | release `86365b2` root-owned under `/opt/fragments`; both commands and the sudo rule present |
| Terminal → `fragments` → ESC → `desktop` → log out → terminal → `fragments` | **worked** | owner's report |
| Stage 2 boot change | done | default target `multi-user.target`, tty1 auto-login drop-in, hook in `~/.profile` |
| Reboot goes straight into the instrument | **worked** | owner's report; one minute after boot the instrument was running on tty8 from `/opt`, started by the tty1 login, with the desktop stopped |
| Health daemon paused while it runs | yes | `ubihealthd` in state `T` with the guardian process alive |
| Once-per-boot guard | set | `/dev/shm/fragments-autostart.1000` present |
| A take in progress survives a reboot | **yes** | the session before the reboot ended with `exit : signal` and its 91-second take was written during shutdown |
| SSH after the boot change | works | this table was gathered over it |

Since 2026-11-28 the device runs release `0.1.0+e91c514` (v0.1.0, installed
from its release package with `./install.sh`), with `7d15952-dirty-92ca1a`
kept as the previous release for `scripts/rollback.sh`; the table records the first release, `86365b2`, which
the installer has since removed (it keeps the four newest). The health daemon
is now paused only while someone plays,
not for as long as the instrument runs (changed 2026-11-26; see
[HARDWARE.md](HARDWARE.md)).

Not exercised yet: the 3-second key bypass, the `no-autostart` flag,
`restore-desktop.sh`, `rollback.sh`, and
the power button.

## How the device boots today

As the image ships, and again after `disable-boot`
(`scripts/restore-desktop.sh`):

1. systemd boots to `graphical.target`.
2. `lightdm` starts X on tty7 and logs `chip` in automatically (Xfce).
3. `chip-local.service` then runs `/usr/sbin/chip.local`, which re-announces
   the input devices to X ten seconds later.
4. A normal login prompt also runs on tty1.

Wi-Fi is a system-wide NetworkManager connection with its key stored
system-wide, so the network — and SSH — come up without the desktop.

## What appliance mode looks like

```
power on → Linux → tty1 logs chip in → "FRAGMENTS starts in 3 seconds" → instrument
                                           │ any key
                                           ▼
                                        terminal:  fragments   desktop
```

- **ESC** in the instrument returns to that terminal.
- **`fragments`** starts the instrument again.
- **`desktop`** starts the existing desktop exactly as before (through
  LightDM, auto-login, same session). Logging out of it returns to the
  terminal.
- The two never run together. `fragments` refuses while the desktop is up;
  `desktop` refuses while the instrument is running.
- Connecting over SSH never starts anything.

## Stage 1 — install (boot unchanged)

```bash
scripts/build.sh
scripts/deploy.sh          # sudo asks for the chip password
```

This creates, all root-owned:

| Path | What |
|---|---|
| `/opt/fragments/releases/<build>/bin/` | the instrument, the root helper, the command scripts |
| `/opt/fragments/current`, `previous`, `bin` | symlinks; `scripts/rollback.sh` swaps current and previous |
| `/usr/local/bin/fragments`, `/usr/local/bin/desktop` | the two commands |
| `/etc/sudoers.d/fragments` | lets `chip` run two root-owned helpers without a password |

It also removes the development launcher (`~/bin/fragments`) and the desktop
icon, which would shadow or contradict the installed commands.

### The password-less rule, precisely

```
chip ALL=(root) NOPASSWD: /opt/fragments/bin/fragments-vtrun, /opt/fragments/bin/fragments-desktop
```

- `fragments-vtrun` gives a command its own virtual terminal and runs it **as
  the calling user, never as root or anyone else**; may pause **only**
  `ubihealthd`, with a guardian that always resumes it; can switch the display
  to a terminal. Nothing else.
- `fragments-desktop` starts or stops LightDM (running the image's own
  `/usr/sbin/chip.local` after a start, as boot does) and switches back to
  tty1. Nothing else.

The installer validates the rule with `visudo` before installing it and
checks the whole sudo configuration afterwards, removing the rule again if
that check fails. A broken file in `/etc/sudoers.d` can lock sudo, so this
matters.

What the rule gives away: anything running as `chip` can, without a password,
start or stop the desktop, switch the display, or keep the flash health daemon
paused for as long as it keeps a process alive. `chip` already has full sudo
with its password, and the device should stay on a trusted network.

### Try the round trip before changing the boot

Close anything open on the desktop first.

1. From the development server, send the device to its terminal:

   ```bash
   ssh -t pocketchip sudo /opt/fragments/bin/fragments-desktop stop
   ```

2. On the PocketCHIP: log in as `chip` at the prompt.
3. Type `fragments`. Play. Press **ESC**: you should be back at the prompt.
4. Type `desktop`. The desktop should appear, as it always has.
5. Log out of the desktop (Xfce menu → Log Out). You should be back at the
   terminal.
6. Type `fragments` once more to confirm it relaunches. ESC.

If anything goes wrong at any point, **reboot**: the boot has not been
changed, so the device comes up in the desktop as usual. To check without
touching the device:

```bash
ssh -t pocketchip sudo /opt/fragments/bin/fragments-appliance status
```

## Stage 2 — boot into FRAGMENTS

Only after stage 1's round trip has worked:

```bash
scripts/install-boot.sh      # takes a backup, asks you to type yes, then sudo
```

It changes exactly four things, and does not reboot:

| Change | Where | Undone by |
|---|---|---|
| default target → `multi-user.target` | systemd | restoring the saved original |
| auto-login for `chip` on tty1 | `/etc/systemd/system/getty@tty1.service.d/fragments-autologin.conf` | deleting the file |
| a marked three-line hook | end of `~/.profile` | deleting the lines between the markers |
| the power button handed to systemd-logind (clean shutdown) | `/etc/udev/rules.d/71-fragments-power-key.rules` | deleting the file |

The original default target and a copy of `~/.profile` are saved in
`/var/backups/fragments/` the first time. The hook only calls
`/opt/fragments/bin/fragments-session`, which starts the instrument **only**
on tty1, **never** over SSH, and **once per boot**: after ESC, a crash, or a
logout you get a shell, never a restart loop.

Then reboot the PocketCHIP yourself when ready.

## Recovery

| Situation | What to do |
|---|---|
| Want a terminal instead of the instrument, this boot | press any key during the 3-second countdown |
| Want it not to auto-start at all, for now | `ssh pocketchip 'touch ~/.config/fragments/no-autostart'` (delete the file to re-enable) |
| Want the old desktop boot back | `scripts/restore-desktop.sh`, or on the device: `sudo /opt/fragments/bin/fragments-appliance disable-boot` — then reboot |
| The instrument crashes at start | it returns to the shell on tty1; `desktop` and SSH both still work |
| The new release misbehaves | `scripts/rollback.sh` |
| Nothing on screen, no login on tty1 | SSH still works (network does not depend on the display): run `scripts/restore-desktop.sh`, reboot |
| The health daemon was left paused: `sudo /opt/fragments/bin/fragments-appliance status` shows the flash daemon `PAUSED` with no instrument running | `sudo pkill -CONT ubihealthd` (a reboot also clears it) |
| Remove everything | `ssh -t pocketchip sudo /opt/fragments/bin/fragments-appliance uninstall` — recordings, presets and settings are kept, and so are the saved originals in `/var/backups/fragments`; if you used `secure-ssh`, run `open-ssh` first if you want the original SSH settings back |

The one case with no remote way out is "no screen **and** no network". Then
the device needs its keyboard: at the tty1 countdown press a key, log in if
asked, and run the `disable-boot` command above. That is why stage 1 is tried
first, with the boot untouched.

## Powering off

From the terminal: `sudo poweroff`.

**The power button** (short press) shuts the PocketCHIP down cleanly once the
power-button rule is installed: the system asks the instrument to quit, the
instrument writes any unsaved take first, then the device powers off. The
button is the AXP209's `axp20x-pek` input device, which the stock image only
handles inside the desktop; outside it a press did nothing. `enable-boot`
installs `/etc/udev/rules.d/71-fragments-power-key.rules`, which hands the
button to systemd-logind; `disable-boot` removes it. If appliance mode was
enabled before this rule existed, run `enable-boot` once more (it is safe to
repeat; it only rewrites its own files):

```bash
ssh -t pocketchip sudo /opt/fragments/bin/fragments-appliance enable-boot
```

**Holding** the button for several seconds is the hardware's own cut-off: it
removes power at once, and a take that had not been written is lost.

## SSH

The PocketCHIP image accepts SSH logins with a password, `root` included, on
every network it joins, and `chip` comes with a well-known default password.
Once your key works (`ssh pocketchip` without a password prompt):

```bash
ssh -t pocketchip sudo /opt/fragments/bin/fragments-appliance secure-ssh
```

```bash
ssh -t pocketchip passwd
```

`secure-ssh` refuses to do anything unless `~/.ssh/authorized_keys` has a key
in it, saves the original configuration in `/var/backups/fragments/`, puts
`PermitRootLogin no` and `PasswordAuthentication no` first in
`/etc/ssh/sshd_config`, checks the result with `sshd -t` and only then reloads
SSH. Open sessions stay connected. `open-ssh` puts the original back. The
keyboard and screen of the device itself always work regardless.

## Not covered yet

- The instrument started this way asks the root helper to pause the health
  daemon while it is being played (see [HARDWARE.md](HARDWARE.md)). If the
  sudo rule is missing it still starts on a local console, but without the
  pause (a dropout every 42 seconds while playing), and says so.
- The image's 3-second battery script still writes to flash; unchanged.
- The daily system maintenance jobs can still cause a dropout; see
  [HARDWARE.md](HARDWARE.md#system-maintenance-jobs-not-changed).
