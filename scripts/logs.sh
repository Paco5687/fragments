#!/usr/bin/env bash
# Show FRAGMENTS logs from the PocketCHIP.  --system adds recent kernel
# messages about audio, input and the framebuffer.
. "$(dirname "$0")/common.sh"
require_target
say "FRAGMENTS logs (~/$FRAGMENTS_DATA_DIR/logs)"
target "cd ~/$FRAGMENTS_DATA_DIR/logs 2>/dev/null && for f in *.log; do [ -f \"\$f\" ] || continue; echo \"--- \$f (\$(date -r \"\$f\" '+%F %T'))\"; tail -n 200 \"\$f\"; done" || echo "(no logs yet)"
if [ "${1:-}" = "--system" ]; then
    say "Kernel messages"
    target "dmesg | grep -iE 'sun4i|codec|alsa|rtp|tca8418|fb0|drm|underrun|oom|usb' | tail -n 60" || true
fi
