# Running the hardware prototype

`fragments-proto` turns the screen into one XY pad: left–right is pitch
(C3–C6, continuous), up–down is timbre (pure sine at the bottom, brighter
towards the top). It exists to answer questions only a person at the device
can answer.

![Prototype screen, scaled 2x](proto-screenshot.png)

*What the screen should look like. This is the frame the program rendered on the
device during a remote demo run (its own `--screenshot`, scaled 2×) — not a
photo of the panel.*

## Physical test results (2026-11-25)

Two runs by the owner on the device, started over SSH with
`target/proto.sh --timeout 120`, build `0.1.0+32aad07`.

| Check | Result | Evidence |
|---|---|---|
| Picture visible and readable | **yes** | owner's report |
| Switch from the X desktop to VT 8 and back | **works** | both runs returned to tty7; X was not restarted (same PID, `Xorg.0.log` untouched) |
| Console graphics mode and restore | **works** | log: `console : /dev/tty8 (graphics mode while running)` |
| Touch tracks the finger | **yes** | owner's report; 32 touches, 700 move events logged |
| Touch accuracy | **accurate after calibration** (was 2–3 mm up and to the right with the X11-derived default) | owner's report; saved values `4042,208,3693,258` — [CALIBRATION.md](CALIBRATION.md) |
| Sound from touch, pitch/timbre respond | **yes** ("fun sounds") | owner's report |
| Sound free of clicks and dropouts | **not confirmed** | owner heard "some noises"; one or two underruns per run were logged |
| Keyboard | **works** | R, C, B, V, N, G, SPACE and ESC logged with correct names |
| UP/DOWN volume | **not pressed** | — |
| ESC exits cleanly | **works** | run 1: `exit : ESC` |
| `--timeout` exits cleanly | **works** | run 2: `exit : timeout` |

The prototype has no on-screen buttons, and only ESC, UP and DOWN do
anything; other keys are just shown in the `KEY` line.

## What was verified remotely beforehand

- It compiles and runs on the device; framebuffer, touchscreen, keyboard and
  sound card are all found and opened as the `chip` user.
- The rendered frame reaches `/dev/fb0` (read back and inspected).
- 44.1 kHz stereo playback runs with the UI animating; see
  [BENCHMARKS.md](BENCHMARKS.md) for the underrun finding.

## Still open

Whether the tone is clean, and the UP/DOWN keys (see the table above).

## Run it

**Before the first run:** save anything open on the PocketCHIP desktop. The
test switches the display away from X and back; that normally just works, but
it has only been done twice on this device (both fine); a crash of the X
driver would log the desktop session out (LightDM would start a fresh one).

Either at the PocketCHIP, in its terminal:

```bash
~/fragments-dev/target/proto.sh --timeout 120
```

or from the development server:

```bash
ssh -t pocketchip fragments-dev/target/proto.sh --timeout 120
```

`sudo` asks for the `chip` password: root is needed once, to switch virtual
terminals. The prototype itself runs as `chip`. `--timeout 120` makes it
return by itself after two minutes even if ESC turns out not to work; leave
it off once ESC is known good.

## Checklist

1. **Picture** — dark screen, amber `FRAGMENTS` title top-left, a grid with
   `C3 C4 C5 C6` along the bottom, green status text top-right. Text sharp
   and readable? Colours right (amber, not blue)?
2. **Touch** — press each of the five green `+` targets. Does the crosshair
   land on them? Note which way it is off, if it is. The `RAW` line shows the
   raw coordinates.
3. **Sound** — is there a tone while touching, silence when released? Moving
   right raises pitch, moving up makes it brighter? Any clicks on touch or
   release, zipper noise while sliding, dropouts?
4. **Keys** — press a few; the `KEY` line should name them. UP/DOWN change
   the volume bar and the loudness.
5. **Status line** — `XR` is the underrun count (turns red when non-zero);
   note the number after a minute of playing.
6. **Exit** — ESC. The desktop (or your terminal) should come back, and the
   keyboard should type normally.

Afterwards, on the development server:

```bash
scripts/logs.sh
```

shows what the run recorded: every touch-down with raw and screen
coordinates, raw extremes, keys seen, underruns, render times, exit reason.
That log is enough to correct the calibration.

## If something goes wrong

| Symptom | Recovery |
|---|---|
| ESC does nothing | wait for the timeout, or from the server: `ssh pocketchip pkill fragments-proto` |
| Screen stays black/garbled after exit | `ssh -t pocketchip sudo pkill fragments-vtrun` (it runs as root); if still stuck, tell me what you see before rebooting |
| Desktop session logged out | X restarted; log in again (auto-login). Report it — it decides how phase 9 switches modes |
| No sound | check `scripts/logs.sh` for an `audio : ERROR` line (a desktop app may hold the sound card) |

## Options

`fragments-proto --help` lists them. Useful ones: `--calibrate`
([CALIBRATION.md](CALIBRATION.md)), `--info` (probe and exit), `--selftest`,
`--cal X0,X1,Y0,Y1`, `--period N --periods N`, `--device NAME`,
`--demo --mute --no-grab` (silent self-running test used by `scripts/test.sh`),
`--screenshot FILE`.
