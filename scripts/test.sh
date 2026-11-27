#!/usr/bin/env bash
# Automated checks that need nobody at the device.  They are SILENT and grab no
# input, but they do use the display: the demo runs draw on the screen
# (/dev/fb0) and blank it when they exit, over whatever it was showing.  They
# cannot tell you whether the picture is visible, the touch lands under your
# finger, or sound is audible -- those are listed at the end as the physical
# checks only a person can do.
. "$(dirname "$0")/common.sh"
require_target
BIN="\$HOME/$FRAGMENTS_DEV_DIR/build/fragments-proto"
APP="\$HOME/$FRAGMENTS_DEV_DIR/build/fragments"
fail=0
check() { # check "description" command...
    local desc=$1; shift
    if out=$("$@" 2>&1); then printf '  PASS  %s\n' "$desc"; else printf '  FAIL  %s\n%s\n' "$desc" "$out" | sed '2,$s/^/        /'; fail=1; fi
}

# how many recordings there are before any test runs
recordings_before=$(target "ls ~/$FRAGMENTS_DATA_DIR/recordings 2>/dev/null | wc -l")

say "Automated checks (remote, silent)"
check "binaries are present"              target "test -x $BIN && test -x $APP"
check "calibration maths and file handling" target "$BIN --selftest"
check "hardware probe (--info)"           target "$BIN --info --device null"
check "5 s muted demo run exits cleanly"  target "$BIN --demo --mute --no-grab --device null --timeout 5"
check "framebuffer geometry is 480x272"   target "$BIN --info --device null | grep -q 'visible 480x272'"
check "touchscreen and keyboard found"    target "$BIN --info --device null | grep -c '\\[touch\\]\\|\\[keyboard\\]' | grep -qx 2"

# Underruns are reported, not failed: on this device they depend on background
# system activity (see docs/BENCHMARKS.md) and a 5 s sample cannot judge them.
printf '  INFO  %s\n' "$(target "grep -o 'underruns [0-9]*' ~/$FRAGMENTS_DATA_DIR/logs/proto-last.log") in the 5 s demo run (null device, paced in software: says nothing about the sound card)"

say "Instrument (fragments)"
check "scales, settings, presets, synth limits (--selftest)" target "$APP --selftest"
check "factory sounds render offline (--render)"              target "$APP --render /tmp/fragments-render-test && rm -rf /tmp/fragments-render-test"
check "diagnostics (--diagnostics)"                          target "$APP --diagnostics"
# A busy sound card is reported, not failed: the installed instrument holds it
# while it runs, so --diagnostics could not test it.  ($out is that check's output.)
if printf '%s\n' "$out" | grep -q '^audio *: BUSY'; then
    printf '  INFO  %s\n' "sound card busy (normally the running instrument): --diagnostics did not test it"
fi
check "5 s muted self-playing run exits cleanly"             target "$APP --demo 0 --mute --no-grab --device null --timeout 5"
check "self-playing run did not write settings"              target "grep -q 'never saved' ~/$FRAGMENTS_DATA_DIR/logs/fragments-last.log"
for n in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18; do
    check "screen $n opens and closes"                         target "$APP --demo $n --mute --no-grab --device null --timeout 0.5"
done
check "20 s live run records a take into a scratch folder"   target "rm -rf /tmp/fragments-test-data && HOME=/tmp/fragments-test-home $APP --demo 0 --mute --no-grab --device null --timeout 20 --data-dir /tmp/fragments-test-data >/dev/null && ls /tmp/fragments-test-data/recordings/*.wav /tmp/fragments-test-data/recordings/*.meta >/dev/null; rc=\$?; rm -rf /tmp/fragments-test-data /tmp/fragments-test-home; exit \$rc"
check "test runs left the real recordings folder alone"      target "test \"\$(ls ~/$FRAGMENTS_DATA_DIR/recordings 2>/dev/null | wc -l)\" = '$recordings_before'"
printf '  INFO  %s\n' "$(target "grep -o 'underruns [0-9]*' ~/$FRAGMENTS_DATA_DIR/logs/fragments-last.log") in the last instrument run (null device: real underruns only show when played)"

say "Last run summary"
target "sed 's/^/  /' ~/$FRAGMENTS_DATA_DIR/logs/fragments-last.log" || true

cat <<'TXT'

== Physical checks (need a person at the PocketCHIP) -- see docs/MANUAL.md and docs/CALIBRATION.md
  [ ] the title bar, the pad and the control strip are visible and the text is readable
  [ ] the crosshair follows the finger and sits right under it
  [ ] a note is audible; left-right changes pitch, up-down the parameter named on the pad
  [ ] no clicks when touching/releasing; no dropouts while moving
  [ ] LEFT/RIGHT change the key and UP/DOWN the octave in the title bar; - and = the volume
  [ ] ESC returns to the previous screen with a working keyboard
TXT
exit $fail
