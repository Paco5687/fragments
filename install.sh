#!/bin/sh
# Install FRAGMENTS on this PocketCHIP.  Run it ON THE DEVICE, as the normal
# user (chip), from its own keyboard or over SSH:
#
#   ./install.sh
#
# In a release package the programs are already built.  In a copy of the
# source (git clone, or a source archive) it compiles them first, which takes
# about five minutes and needs g++, make and the ALSA and libsndfile headers
# (docs/INSTALL.md says how to get them).
#
# What it does: checks the build with its own self-test, then asks for sudo
# once and installs the release, root-owned, under /opt/fragments with the
# `fragments` and `desktop` commands (target/appliance/fragments-appliance
# install).  It does NOT change how the device boots, and it never touches
# recordings, presets or settings.  Run it again to update: the release it
# replaces is kept for `fragments-appliance rollback`.
#
#   ./install.sh --check     everything up to the install, without sudo
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
cd "$ROOT"
check_only=no
case "${1:-}" in
    "") ;;
    --check) check_only=yes ;;
    *) sed -n '2,19p' "$ROOT/install.sh" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac

say() { printf '== %s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

[ "$(id -u)" != 0 ] || die "run this as the normal user, not as root or with sudo: it asks for sudo itself"
[ "$(uname -m)" = armv7l ] || die "this is not a PocketCHIP (machine type $(uname -m)): run install.sh on the device itself"
[ -e /dev/fb0 ] || die "no framebuffer (/dev/fb0) here: FRAGMENTS draws on the PocketCHIP's own screen"
[ -x target/appliance/fragments-appliance ] || die "target/appliance is missing: this is not a complete copy of FRAGMENTS"

have_build() {
    [ -x build/fragments ] && [ -x build/fragments-proto ] && [ -x build/fragments-vtrun ] && [ -s .build-id ] \
        && [ "$(cat build/BUILT_ID 2>/dev/null)" = "$(cat .build-id)" ]
}

if [ -f Makefile ] && [ -d src ]; then
    # a copy of the source: name the build, then compile what is missing or out of date
    if [ -d .git ] && command -v git >/dev/null 2>&1; then
        # the commit alone (as scripts/common.sh names builds): tags do not count
        id=$(git rev-parse --short HEAD 2>/dev/null || echo local)
        git diff --quiet HEAD 2>/dev/null || id="$id-dirty-$(git diff HEAD | cksum | cut -d' ' -f1)"
    elif [ -s .build-id ]; then
        id=$(cat .build-id)
        # a source archive unpacked over an older one is a new build
        case "$id" in local-*) [ -z "$(find Makefile src -newer .build-id | head -n 1)" ] || id="local-$(date +%Y%m%d-%H%M)" ;; esac
    else
        id="local-$(date +%Y%m%d-%H%M)"
    fi
    missing=
    for tool in g++ gcc make pkg-config; do command -v "$tool" >/dev/null 2>&1 || missing="$missing $tool"; done
    if [ -z "$missing" ]; then
        pkg-config --exists alsa || missing="$missing libasound2-dev"
        pkg-config --exists sndfile || missing="$missing libsndfile1-dev"
    fi
    [ -z "$missing" ] || die "cannot compile, missing:$missing
  Install them first (see docs/INSTALL.md):
    sudo apt-get install build-essential pkg-config libasound2-dev libsndfile1-dev
  or use a release package, which needs no compiler."
    [ "$(cat .build-id 2>/dev/null)" = "$id" ] || echo "$id" > .build-id
    say "Compiling build $id (about five minutes from scratch)"
    rm -f build/BUILT_ID
    nice make all
    [ "$(cat .build-id)" = "$id" ] || die "the source changed while it was compiling: run install.sh again"
    echo "$id" > build/BUILT_ID
fi
have_build || die "no complete build here (build/fragments, build/BUILT_ID and .build-id must agree)"
id=$(cat .build-id)

lost=$(ldd build/fragments 2>/dev/null | grep 'not found' || true)
[ -z "$lost" ] || die "this system lacks libraries the programs need:
$lost
  Install them (docs/CHIP-SETUP.md, Packages):  sudo apt-get install libasound2 libsndfile1"

say "Self-test of build $id (a minute or two, silent)"
log=$(mktemp)
if ! build/fragments --selftest > "$log" 2>&1; then
    grep FAIL "$log" || tail -5 "$log"
    rm -f "$log"
    die "the build fails its self-test on this device; not installing"
fi
echo "  $(grep -c '^  PASS' "$log") checks passed"
rm -f "$log"

if [ "$check_only" = yes ]; then
    say "Build $id is ready; nothing was installed (--check)"
    exit 0
fi

say "Installing build $id (sudo asks for your password)"
sudo "$ROOT/target/appliance/fragments-appliance" install

cat <<'TXT'

Installed.  How the device boots has NOT changed.

FRAGMENTS and the desktop never run at the same time.  To try it, close what
is open on the desktop, then send the device to its text terminal (over SSH
is the tried way):

  sudo /opt/fragments/bin/fragments-desktop stop

On the PocketCHIP's own keyboard, log in as chip and type:

  fragments     the instrument (ESC leaves it)
  desktop       the desktop again (so does a reboot)

Sound comes out of the headphone jack: the PocketCHIP has no speaker.

Once that round trip works, this makes the PocketCHIP boot straight into
FRAGMENTS (and `disable-boot` undoes it):

  sudo /opt/fragments/bin/fragments-appliance enable-boot

docs/INSTALL.md has the details, and how to update and remove everything.
TXT
