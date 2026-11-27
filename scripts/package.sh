#!/usr/bin/env bash
# Make a release package from the last successful build on the PocketCHIP:
#
#   scripts/package.sh              ->  dist/fragments-pocketchip.tar.gz
#
# The package holds the three programs as built on the device, the appliance
# scripts, install.sh, the licences and the guides: everything a PocketCHIP
# needs to install FRAGMENTS without a compiler (docs/INSTALL.md).  Unpacked,
# it has the layout of the source tree, so install.sh and
# `fragments-appliance install` work in it unchanged.
#
# Only committed builds are packaged: the build id names the commit the
# programs came from.  Nothing is changed on the device.
. "$(dirname "$0")/common.sh"
require_target

id=$(cat "$REPO_ROOT/.build-id" 2>/dev/null) || die "nothing built yet: run scripts/build.sh"
now=$(build_id)
case "$id$now" in *-dirty*) die "uncommitted changes (built: $id, tree now: $now): commit, then run scripts/build.sh again" ;; esac
[ "$id" = "$now" ] || die "build $id is not the current commit ($now): run scripts/build.sh"
target "test \"\$(cat ~/$FRAGMENTS_DEV_DIR/build/BUILT_ID 2>/dev/null)\" = '$id'" \
    || die "the programs on the device were not built from $id (or the last build failed): run scripts/build.sh"
version=$(sed -n 's/^VERSION *:= *//p' "$REPO_ROOT/Makefile")
name="fragments-$version-$id-pocketchip"

say "Self-test of build $id"
target "~/$FRAGMENTS_DEV_DIR/build/fragments --selftest | grep -E 'FAIL' ; test \${PIPESTATUS[0]} -eq 0" \
    || die "the build fails its self-test; not packaging"

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
top="$stage/$name"
mkdir -p "$top/build" "$top/target" "$top/docs"
rsync -a -e "ssh ${SSH_OPTS[*]}" \
    "$FRAGMENTS_HOST:$FRAGMENTS_DEV_DIR/build/fragments" \
    "$FRAGMENTS_HOST:$FRAGMENTS_DEV_DIR/build/fragments-proto" \
    "$FRAGMENTS_HOST:$FRAGMENTS_DEV_DIR/build/fragments-vtrun" \
    "$FRAGMENTS_HOST:$FRAGMENTS_DEV_DIR/build/BUILT_ID" "$top/build/"
[ "$(cat "$top/build/BUILT_ID")" = "$id" ] || die "the build on the device changed while packaging"
echo "$id" > "$top/.build-id"
cp -a "$REPO_ROOT/target/appliance" "$top/target/"
cp -a "$REPO_ROOT/install.sh" "$REPO_ROOT/LICENSE" "$REPO_ROOT/CHANGELOG.md" "$top/"
for f in INSTALL.md UPDATING.md CHIP-SETUP.md TROUBLESHOOTING.md MANUAL.md BOOT.md CALIBRATION.md HARDWARE.md DEVELOPMENT.md THIRD-PARTY.md; do
    cp -a "$REPO_ROOT/docs/$f" "$top/docs/"
done
cat > "$top/README.txt" <<TXT
FRAGMENTS $version (build $id) for the PocketCHIP
https://github.com/Paco5687/fragments

On the PocketCHIP, in this folder:

    ./install.sh

It checks the programs, asks for sudo once and installs them under
/opt/fragments.  It does not change how the device boots, and it never touches
recordings, presets or settings.  docs/INSTALL.md explains every step,
docs/UPDATING.md how to update or go back, docs/MANUAL.md how to play.

The programs were compiled on a PocketCHIP (Debian 8 "jessie", armhf) and need
only libraries the tested image already has (install.sh checks).  The source for this exact build is
commit $id of the repository above.  MIT licence (LICENSE); the embedded font
has its own (docs/THIRD-PARTY.md).
TXT

mkdir -p "$REPO_ROOT/dist"
# One file name for every release, so that the address in docs/INSTALL.md
# (.../releases/latest/download/fragments-pocketchip.tar.gz) never changes;
# the folder inside carries the version and the build.
out="$REPO_ROOT/dist/fragments-pocketchip.tar.gz"
tar -C "$stage" --owner=0 --group=0 --numeric-owner --mode=go-w -czf "$out" "$name"
( cd "$REPO_ROOT/dist" && sha256sum fragments-pocketchip.tar.gz > fragments-pocketchip.tar.gz.sha256 )
say "Package"
tar -tzvf "$out" | awk '{printf "  %9d  %s\n", $3, $6}'
ls -l "$out" | awk '{print "  " $5 " bytes  " $9}'
cat "$out.sha256"
