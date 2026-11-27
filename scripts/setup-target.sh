#!/usr/bin/env bash
# Prepare the PocketCHIP for FRAGMENTS development.  Repeatable.
#
# Creates only directories inside ~chip.  No packages, no APT, no sudo.
# /opt/fragments is created by scripts/deploy.sh, ROOT-owned: it holds
# programs that a password-less sudo rule runs as root, so it must never
# belong to chip.
. "$(dirname "$0")/common.sh"
require_target

say "Creating user directories"
target "mkdir -p ~/$FRAGMENTS_DEV_DIR ~/$FRAGMENTS_CONFIG_DIR \
    ~/$FRAGMENTS_DATA_DIR/{recordings,samples,loops,phrases,presets,exports,metadata,logs} && \
    ls -d ~/$FRAGMENTS_DEV_DIR ~/$FRAGMENTS_CONFIG_DIR ~/$FRAGMENTS_DATA_DIR/*"

say "Checking hardware access groups (no changes made)"
target 'for g in video input audio; do id -nG | tr " " "\n" | grep -qx $g && echo "  ok: in group $g" || echo "  MISSING: group $g"; done'

if [ "${1:-}" = "--system" ]; then
    die "--system is gone: it made $FRAGMENTS_PREFIX writable by chip, which would let the
  password-less sudo rule run anything as root.  scripts/deploy.sh creates it root-owned."
fi
target "if [ ! -e $FRAGMENTS_PREFIX ]; then echo '  $FRAGMENTS_PREFIX not created yet: scripts/deploy.sh creates it'; \
        elif [ \"\$(stat -c %U $FRAGMENTS_PREFIX)\" != root ]; then echo '  WARNING: $FRAGMENTS_PREFIX is not owned by root: run scripts/deploy.sh to fix it'; \
        else echo '  $FRAGMENTS_PREFIX is installed and root-owned'; fi"
