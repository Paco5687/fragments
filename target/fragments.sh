#!/bin/sh
# Run FRAGMENTS on the PocketCHIP's own screen.
#
# From a local text console (tty1..6) it just runs.  From the X desktop or an
# SSH session it asks sudo to switch to a spare virtual terminal first, and
# switches back to where you were when you press ESC.
#
#   ~/fragments-dev/target/fragments.sh [fragments options]
DIR=$(cd "$(dirname "$0")/.." && pwd)
BIN=$DIR/build/fragments
VTRUN=$DIR/build/fragments-vtrun
[ -x "$BIN" ] || BIN=$(dirname "$0")/fragments      # installed layout
[ -x "$VTRUN" ] || VTRUN=$(dirname "$0")/fragments-vtrun
[ -x "$BIN" ] || { echo "fragments is not built yet (scripts/build.sh)" >&2; exit 1; }

case "$(tty 2>/dev/null)" in
    /dev/tty[0-9]*)
        "$BIN" "$@"; rc=$?
        [ $rc -eq 0 ] || "$BIN" --restore-tty
        exit $rc ;;
    *)
        echo "Switching the PocketCHIP display to FRAGMENTS (ESC on its keyboard returns)."
        # -p ubihealthd: the NAND health daemon freezes the whole system for up
        # to half a second every 42 s; it is paused while playing and always
        # resumed afterwards (docs/HARDWARE.md).
        exec sudo "$VTRUN" -c 8 -p ubihealthd -- "$BIN" "$@" ;;
esac
