#!/usr/bin/env bash
# Sync, then compile natively on the PocketCHIP.  Extra arguments go to make
# (e.g. scripts/build.sh clean all).  The full log is kept in logs/build.log.
. "$(dirname "$0")/common.sh"
"$REPO_ROOT/scripts/sync.sh"

mkdir -p "$REPO_ROOT/logs"
say "Building on $FRAGMENTS_HOST"
start=$(date +%s)
set +e
# build/BUILT_ID records which source the binaries really came from: deploy.sh
# refuses to install binaries left over from an earlier, successful build.  The
# build holds a lock that sync.sh also takes, so a sync from another checkout
# waits instead of changing the sources half-way through; and the id is only
# recorded if it is still the one the build started with.
target "cd ~/$FRAGMENTS_DEV_DIR && exec 8>~/$FRAGMENTS_DEV_DIR.lock && flock 8 && id=\$(cat .build-id) && rm -f build/BUILT_ID && nice make ${*:-all} 2>&1 && test \"\$(cat .build-id)\" = \"\$id\" && echo \"\$id\" > build/BUILT_ID" | tee "$REPO_ROOT/logs/build.log"
rc=${PIPESTATUS[0]}
set -e
echo "build exit status $rc after $(( $(date +%s) - start )) s (log: logs/build.log)"
exit "$rc"
