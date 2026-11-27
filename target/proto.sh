#!/bin/sh
# Run the hardware validation prototype on the PocketCHIP's own screen.
#
# From a local text console (tty1..6) it just runs.  From the X desktop or an
# SSH session it asks sudo to switch to a spare virtual terminal first, and
# switches back to where you were when you press ESC.
#
#   ~/fragments-dev/target/proto.sh [fragments-proto options]
DIR=$(cd "$(dirname "$0")/.." && pwd)
BIN=$DIR/build/fragments-proto
VTRUN=$DIR/build/fragments-vtrun
[ -x "$BIN" ] || BIN=$(dirname "$0")/fragments-proto      # installed layout
[ -x "$VTRUN" ] || VTRUN=$(dirname "$0")/fragments-vtrun
[ -x "$BIN" ] || { echo "fragments-proto is not built yet" >&2; exit 1; }

case "$(tty 2>/dev/null)" in
    /dev/tty[0-9]*)
        "$BIN" "$@"; rc=$?
        [ $rc -eq 0 ] || "$BIN" --restore-tty
        exit $rc ;;
    *)
        echo "Switching the PocketCHIP display to the prototype (ESC on its keyboard returns)."
        exec sudo "$VTRUN" -c 8 -- "$BIN" "$@" ;;
esac
