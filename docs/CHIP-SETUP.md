# Getting a PocketCHIP ready

Next Thing Co., which made the PocketCHIP, closed in 2018, and its servers
went with it. The device still works, but some things that used to be one
click now take a little care. This page collects what a PocketCHIP needs
before [FRAGMENTS can be installed](INSTALL.md).

**How to read it.** Three kinds of statement are kept apart:

- **Tested** — done on the PocketCHIP FRAGMENTS is developed on (kernel
  `4.4.13-ntc-mlc`, a Debian 8 "jessie" system that reports itself as
  Raspbian 8, Xfce desktop).
- **Documented** — from Next Thing Co.'s own documentation, as archived.
- **Reported** — from other owners' write-ups; not tried here. Each has its
  source at the [end](#sources), with the date it was read.

Corrections and reports from other devices are welcome as
[issues](https://github.com/Paco5687/fragments/issues).

## Power and battery

- **Documented:** the PocketCHIP charges its 3.7 V LiPo battery through the
  micro-USB socket of the CHIP inside, from a 5 V supply; Next Thing Co. gave
  about five hours of use. [N2]
- **Reported:** sudden shutdowns are usually a matter of power: a weak supply,
  a long or thin cable, or the power chip's 900 mA input limit. Try a short
  cable and a supply of 1.5 A or more first. [R6][R7]
- **Tested:** FRAGMENTS shows the battery level and whether it is charging in
  its title bar, read from the power chip.
- A battery that has swollen is dangerous: stop using and charging it.

## Sound

- **Documented:** "PocketC.H.I.P. does not have a built-in speaker". Sound
  comes out of the 3.5 mm jack on the top edge. [N2]
- **Documented:** the jack has four contacts: tip left, first ring right,
  second ring ground, sleeve composite video. Ordinary three-contact
  headphones work for sound. [N1]
- **Tested:** FRAGMENTS plays in stereo through that jack (ALSA device
  `hw:0,0`, the `sun4i-codec` card).
- **Documented:** class-compliant USB sound adapters work with the CHIP [N1];
  FRAGMENTS has not been tried with one (`fragments --device NAME` chooses
  another ALSA device).

## Wi-Fi

**Documented:** on the PocketCHIP's home screen, the Wi-Fi symbol opens the
network settings. [N2] From a terminal, NetworkManager's tools do the same
[N1]:

```bash
nmcli device wifi list
```

```bash
sudo nmcli device wifi connect 'NAME OF YOUR NETWORK' password 'ITS PASSWORD' ifname wlan0
```

`nmtui` gives the same as menus. **Tested:** both tools are on the tested
device, which joins its saved network by itself at every boot.

To find the PocketCHIP's address, for SSH or `scp`:

```bash
ip addr show dev wlan0
```

**Reported:** Wi-Fi that stalls after a while is its power saving;
`sudo iwconfig wlan0 power off` switches it off until the next boot. [R6][R8]

Keep the PocketCHIP on a network you trust. Its system is from 2016 and gets
no security updates, so it should not be reachable from the Internet.

## Passwords

**Documented:** on a fresh image the user is `chip` with the password `chip`,
and `root` has the same password. [N2] Anyone on the same network can know
that. Change both before anything else:

```bash
passwd
```

```bash
sudo passwd root
```

## SSH

Typing on another computer is easier than on the PocketCHIP's keyboard.

- **Reported:** a freshly flashed PocketCHIP has no SSH server; owners install
  it with `sudo apt-get install openssh-server` (see [Packages](#packages-apt)
  first). [R1][R2][R3]
- **Tested:** on the tested device the server is installed and starts at
  boot, and `ssh chip@<its address>` works.

Once you can log in with a key instead of the password (`ssh-copy-id
chip@<its address>` from your computer), FRAGMENTS can close the rest, after
it is installed:

```bash
sudo /opt/fragments/bin/fragments-appliance secure-ssh
```

That allows keys only and no `root` logins, and keeps the original
configuration for `open-ssh` to put back ([BOOT.md](BOOT.md#ssh)). The
PocketCHIP's own keyboard and screen always work regardless.

## The clock

**Reported:** the CHIP has no battery-backed clock, so until it has reached a
time server its date can be years off, and then package signatures and
`https` downloads fail with errors about certificates or keys. [R4] Check with
`date`; once Wi-Fi is up the system normally sets the time by itself. To set
it by hand:

```bash
sudo date -s '2026-11-27 21:00'
```

## Packages (apt)

A release package of FRAGMENTS needs **no** packages at all
([INSTALL.md](INSTALL.md#1-a-release-package)). You need `apt-get` only to
compile on the device, or to add an SSH server or `git`.

**Reported:** the package addresses a PocketCHIP was shipped with no longer
serve it [R4][R5], so `/etc/apt/sources.list` has to point somewhere that
does.

- **Tested:** the tested device's system is Raspbian-based, and its
  `/etc/apt/sources.list` is this one line, which installed the compiler and
  the header packages in November 2026:

  ```
  deb http://legacy.raspbian.org/raspbian jessie main contrib non-free
  ```

  Use it only if `cat /etc/os-release` on your device says Raspbian too.

- **Reported**, for the stock Debian-based image [R4][R5]: Debian keeps
  jessie in its archive, which serves the PocketCHIP's `armhf` packages
  (checked on 2026-11-27 [D1]):

  ```
  deb http://archive.debian.org/debian/ jessie main contrib non-free
  deb http://archive.debian.org/debian-security jessie/updates main contrib non-free
  ```

  The archive's signatures have expired, so `apt-get` also needs to be told
  not to mind, in `/etc/apt/apt.conf`:

  ```
  Acquire::Check-Valid-Until "0";
  APT::Get::AllowUnauthenticated "true";
  ```

  The second line switches signature checking off altogether: it is what
  owners report using, and it means trusting your network. Remove it again
  once the packages are installed. Next Thing Co.'s
  own package repository is gone; mirrors of it come and go (one is listed
  under [Reflashing](#reflashing)), and FRAGMENTS needs nothing from it.

Whatever the source, on a PocketCHIP:

- keep a copy of the file you change (`sudo cp /etc/apt/sources.list
  /etc/apt/sources.list.orig`);
- run `sudo apt-get update`, then **simulate** every install first with `-s`
  and read what it would add and remove;
- never run `apt-get upgrade`, `dist-upgrade` or `autoremove`: the kernel and
  the graphics packages are unmaintained, and an upgrade can leave the device
  unable to start its screen or to boot.

## Downloading from GitHub

- **Tested:** `curl`, `wget` and `git` on the tested device reach
  `github.com` over HTTPS (November 2026). Its `wget` (1.16) needs `--no-iri`
  for release downloads, which GitHub redirects to a signed address; `curl -L`
  needs nothing.
- If yours cannot, with an error about a certificate: check [the
  clock](#the-clock) first. **Reported** for jessie: an expired root
  certificate that the system still lists can be the cause, and removing it
  from `/etc/ca-certificates.conf` the cure. [R9]
- Otherwise download on another computer and copy the file over with
  `scp file chip@<its address>:` (which needs [SSH](#ssh)) or on a USB stick
  (not tried here).

## The touchscreen

FRAGMENTS reads the touchscreen directly and has its own calibration, apart
from the desktop's: [CALIBRATION.md](CALIBRATION.md). The desktop's
calibration (`xinput_calibrator`) does not affect it, and its does not affect
the desktop.

## Reflashing

Only if the system no longer boots, or you want a clean start: it erases
everything on the device. None of this has been tried here; it is where
owners report finding what is needed.

- **The image and the tools.** The Internet Archive's "C.H.I.P. Flash
  Collection" holds the last PocketCHIP image (`stable-pocketchip-b126`), the
  flashing scripts (`CHIP-tools`) and a copy of Next Thing Co.'s package
  repository, with a README giving the command. [A1] A fuller mirror of the
  old sites, images and community wiki answered at
  `https://www.shot.org/mirrors/chip/` on 2026-11-27 [A2]; the long-standing
  mirror at `chip.jfpossibilities.com`, which some flashing tools download
  from, was refusing connections that day.
- **How.** From a Linux computer, with `sunxi-tools`, `fastboot` and
  `u-boot-tools` installed. The CHIP is taken out of the PocketCHIP's case and
  started in its "FEL" mode by a wire between the FEL and GND pins of header
  U14 while power is applied. [N1][A1][R10]
- **What goes wrong.** [R10][R11][R12]
  - The scripts fail with `fastboot: invalid option -- 'i'` on a current
    `fastboot`: the options `-i 0x1f3a` and `-u` have to be removed from them.
  - A time-out waiting for FEL is usually USB power: a short cable, a USB 2
    port or a powered hub.
  - There are two kinds of flash chip (Hynix 8 GB and Toshiba 4 GB), with an
    image for each; the script detects which, and a mismatch does not boot.
  - A real Linux computer is reported to work better than a virtual machine.

After reflashing you are back at the default passwords and the dead package
addresses: start again from [Passwords](#passwords).

## Sources

Read on 2026-11-27.

Next Thing Co.'s documentation, as archived:

- [N1] C.H.I.P. documentation — <https://web.archive.org/web/20180528102419/https://docs.getchip.com/chip.html>
- [N2] PocketC.H.I.P. documentation — <https://web.archive.org/web/20180420205504/https://docs.getchip.com/pocketchip.html>

Archives:

- [A1] C.H.I.P. Flash Collection, Internet Archive — <https://archive.org/details/C.h.i.p.FlashCollection>
- [A2] A mirror of the CHIP sites, images and wiki — <https://www.shot.org/mirrors/chip/>
- [D1] Debian's archive of jessie — <http://archive.debian.org/debian/dists/jessie/>

Owners' reports:

- [R1] nytpu, PocketCHIP set-up guide (2021) — <https://www.shot.org/mirrors/chip/2021-04-15.gmi>
- [R2] schotty.com, PocketCHIP notes — <https://schotty.com/General_Linux/PocketCHIP/>
- [R3] dag7dev, PocketCHIP flashing guide (2023) — <https://gist.github.com/dag7dev/dac7b81a2cd6dbc484de94e184c7fa2b>
- [R4] JF Possibilities, notes on its CHIP package mirror (archived 2025) — <http://web.archive.org/web/20251021201026/http://chip.jfpossibilities.com/chip/debian/>
- [R5] senorlocksmith, jessie sources (2024) — <https://gist.githubusercontent.com/senorlocksmith/696ec7517c4022bab19ae717f056735b/raw>
- [R6] chip-community wiki, Troubleshooting (mirror) — <https://www.shot.org/mirrors/chip/archive.org/websites/www.chip-community.org/index.php/Troubleshooting/>
- [R7] Jonathan McDowell, "Repurposing my C.H.I.P." (2023) — <https://www.earth.li/~noodles/blog/2023/04/repurposing-my-chip.html>
- [R8] fordsfords, wlan_pwr — <https://raw.githubusercontent.com/fordsfords/wlan_pwr/gh-pages/README.md>
- [R9] OSSO, "Let's Encrypt root certificate validation on jessie" (2021) — <https://www.osso.nl/blog/2021/letsencrypt-root-certificate-validation-on-jessie/>
- [R10] Thore-Krug, Flash-CHIP (README and issues) — <https://github.com/Thore-Krug/Flash-CHIP>
- [R11] verticalgrain, flashing notes and comments (to 2025) — <https://gist.github.com/verticalgrain/deae2821213a891747e08e2d6492808a>
- [R12] chip-community wiki, Flash from command line (mirror) — <https://www.shot.org/mirrors/chip/archive.org/websites/www.chip-community.org/index.php/Flash_from_command_line/>
