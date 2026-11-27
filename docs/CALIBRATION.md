# Touchscreen calibration

The PocketCHIP's resistive panel reports raw values of 0–4095 on each axis,
both inverted relative to the screen. FRAGMENTS maps them to pixels with four
numbers: the raw value at the left, right, top and bottom screen edges.

## Calibrate

```bash
ssh -t pocketchip fragments-dev/target/proto.sh --calibrate
```

(or `~/fragments-dev/target/proto.sh --calibrate` in a terminal on the device).

Without a development server:

- **In a copy of the source on the device** ([INSTALL.md](INSTALL.md#2-from-the-source-on-the-device)),
  from its folder: `target/proto.sh --calibrate`. From the desktop or over SSH
  it asks for the `chip` password, to switch the screen.
- **Installed from a release package**, the calibration tool is
  `/opt/fragments/bin/fragments-proto`. Run it from the text terminal on the
  PocketCHIP's own screen (where `fragments` is typed), not over SSH:

  ```bash
  /opt/fragments/bin/fragments-proto --calibrate
  ```

  This last way follows from how the tool is built, but has not been tried on
  the tested device yet; if the terminal's text does not come back afterwards,
  `/opt/fragments/bin/fragments --restore-tty`, typed blind, restores it.

Five targets appear one at a time: four corners, then the centre. Press the
centre of each with the finger — or stylus — you will actually play with,
hold for a moment, and lift. The target turns green while it is reading.
After the fifth the result is saved and the normal pad opens so you can try
the green `+` marks straight away. ESC cancels and keeps the old values.

Calibrate the way you play: a fingertip and a stylus land in slightly
different places, and the fit absorbs whichever you use.

## What it does

- Takes the median of the raw readings during each press (ignoring the
  first, least reliable one), so a little wobble does not matter.
- Fits each axis by least squares over the five points.
- Asks for a target again if the tap was too short or landed in the same
  spot as the previous target's. Refuses the result if the fit leaves any
  target more than 14 px from its tap; in that case nothing is saved.
- Writes `~/.config/fragments/touch.cal` atomically (temporary file, fsync,
  rename), so a power cut cannot leave a half-written file. An incomplete or
  unreadable file is ignored and the default is used.

## Precedence

1. `--cal X0,X1,Y0,Y1` on the `fragments-proto` command line (one run only;
   the instrument has no such option)
2. `~/.config/fragments/touch.cal`
3. Built-in default `3980,226,3564,343`, copied from this image's X11
   configuration. On the test device it put the crosshair 2–3 mm up and to
   the right of the finger; calibrating on 2026-11-25 gave
   `4042,208,3693,258`, which the owner confirmed as accurate.

`fragments-proto --info` shows the values in use and where they came from.
To go back to the default, delete the file:

```bash
ssh pocketchip rm .config/fragments/touch.cal
```

The X desktop's own calibration (`/etc/X11/xorg.conf`) is separate and is
not touched.
