#!/usr/bin/env bash
# Copy the source tree to the build directory on the PocketCHIP.
# Only ~/fragments-dev is touched: user recordings, samples and configuration
# live elsewhere and are never synced, overwritten or deleted.
. "$(dirname "$0")/common.sh"
require_target

# Only rewrite the id file when it changes, so make does not rebuild needlessly.
id=$(build_id)
[ "$(cat "$REPO_ROOT/.build-id" 2>/dev/null)" = "$id" ] || echo "$id" > "$REPO_ROOT/.build-id"
# The device-side rsync waits for a build in progress (see build.sh).
rsync -az --delete --rsync-path="flock ~/$FRAGMENTS_DEV_DIR.lock rsync" \
    --exclude '.git/' --exclude 'build/' --exclude 'backups/' --exclude 'exports/' \
    --exclude 'logs/' --exclude '.claude/' --exclude 'lab-out/' \
    --exclude '/docs/media/' \
    -e "ssh ${SSH_OPTS[*]}" \
    "$REPO_ROOT/" "$FRAGMENTS_HOST:$FRAGMENTS_DEV_DIR/"
echo "synced $(cat "$REPO_ROOT/.build-id") -> $FRAGMENTS_HOST:~/$FRAGMENTS_DEV_DIR"
