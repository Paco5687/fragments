#!/usr/bin/env bash
# Copy recordings, loops, phrases, MIDI exports and metadata from the
# PocketCHIP to exports/ in the repository (git-ignored).  Nothing is deleted
# on either side; files already copied are skipped.
. "$(dirname "$0")/common.sh"
require_target
dest="${1:-$REPO_ROOT/exports}"
mkdir -p "$dest"
for d in recordings loops phrases exports metadata presets; do
    rsync -az --ignore-existing -e "ssh ${SSH_OPTS[*]}" \
        "$FRAGMENTS_HOST:$FRAGMENTS_DATA_DIR/$d/" "$dest/$d/" 2>/dev/null || true
done
find "$dest" -type f | wc -l | sed "s|^|files now in $dest: |"
