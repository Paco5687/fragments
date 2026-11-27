#!/usr/bin/env bash
# Install the last successful build on the PocketCHIP as a root-owned release:
#
#   /opt/fragments/releases/<build-id>/bin/   one directory per release
#   /opt/fragments/current  -> the active release     (previous -> the one before)
#   /usr/local/bin/fragments, /usr/local/bin/desktop  the two commands
#   /etc/sudoers.d/fragments                          password-less rule for the two root helpers
#
# This does NOT change how the device boots (see install-boot.sh).  It needs
# root on the device, so sudo asks you for the chip password; this script
# never sees it.  Recordings, presets and settings are not touched.
. "$(dirname "$0")/common.sh"
require_target
id=$(cat "$REPO_ROOT/.build-id" 2>/dev/null) || die "nothing built yet: run scripts/build.sh"
case "$id" in *-dirty|*-dirty-*) echo "note: deploying an uncommitted build ($id)";; esac
target "test \"\$(cat ~/$FRAGMENTS_DEV_DIR/build/BUILT_ID 2>/dev/null)\" = '$id' && test -x ~/$FRAGMENTS_DEV_DIR/build/fragments" \
    || die "the binaries on the device were not built from $id (or the last build failed): run scripts/build.sh"
say "Self-test of build $id before installing"
target "~/$FRAGMENTS_DEV_DIR/build/fragments --selftest | grep -E 'FAIL' ; test \${PIPESTATUS[0]} -eq 0" \
    || die "the build fails its self-test; not installing"
say "Installing (sudo will ask for the chip password)"
exec ssh -t "$FRAGMENTS_HOST" "sudo ~/$FRAGMENTS_DEV_DIR/target/appliance/fragments-appliance install"
