#!/usr/bin/env bash
# Offline DSP laboratory for ONE engine or effect, built and run on the
# PocketCHIP without touching the instrument's build tree or anything installed.
#
#   scripts/lab.sh NAME engine|effect CLASS HEADER "SOURCES" [-D...] -- COMMAND [ARGS...]
#
#   scripts/lab.sh ghost engine GhostEngine audio/eng_ghost.h "src/audio/eng_ghost.cpp" -- render out/tour.wav
#   scripts/lab.sh ghost engine GhostEngine audio/eng_ghost.h "src/audio/eng_ghost.cpp" -- check
#   scripts/lab.sh ghost engine GhostEngine audio/eng_ghost.h "src/audio/eng_ghost.cpp" -DLAB_DEF_A=0.3 -- bench
#
# COMMAND is one of: render out/X.wav [opts] | check | bench [opts] | scope out/X.txt [opts]
# (see tests/lab/lab.cpp).  Output files must be written under out/; they are
# copied back to lab-out/NAME/ in the repository (git-ignored).
#
# - The sources go to ~/fragments-lab/NAME on the device, apart from ~/fragments-dev.
# - Builds and benchmarks hold a lock on the device (/tmp/fragments-lab.lock), so
#   parallel workers queue instead of overloading its single core and 491 MB of RAM.
#   Builds, renders and checks run at nice 19; only a benchmark runs at normal
#   priority.
# - Nothing here makes a sound: the lab never opens the sound card.
. "$(dirname "$0")/common.sh"

[ $# -ge 5 ] || die "usage: scripts/lab.sh NAME engine|effect CLASS HEADER \"SOURCES\" [-DLAB_DEF_...] -- COMMAND [ARGS...]"
name=$1 kind=$2 cls=$3 header=$4 sources=$5
shift 5
defs=()
while [ $# -gt 0 ] && [ "$1" != "--" ]; do defs+=("$1"); shift; done
[ "${1:-}" = "--" ] && shift
[ $# -ge 1 ] || die "no command given (render | check | bench | scope)"
case "$name" in ""|*/*|.*) die "bad name '$name'";; esac
case "$kind" in engine) KIND=ENGINE ;; effect) KIND=EFFECT ;; *) die "kind must be engine or effect" ;; esac
require_target

remote="fragments-lab/$name"
local_out="$REPO_ROOT/lab-out/$name"
mkdir -p "$local_out"

target "mkdir -p ~/$remote"
rsync -az --delete -e "ssh ${SSH_OPTS[*]}" \
    "$REPO_ROOT/src" "$REPO_ROOT/tests" "$FRAGMENTS_HOST:$remote/"

# the build configuration as a stamp file, so that changing only -D defaults rebuilds
config="$KIND $cls $header $sources ${defs[*]:-}"
target "cd ~/$remote && mkdir -p build/lab && printf '%s\n' $(printf '%q' "$config") > build/lab/config.new && \
    { cmp -s build/lab/config.new build/lab/config.stamp && rm -f build/lab/config.new || mv build/lab/config.new build/lab/config.stamp; }"

# build: one at a time on the device
target "cd ~/$remote && flock /tmp/fragments-lab.lock nice -n 19 make -s -f tests/lab/Makefile \
    LAB_KIND=$KIND LAB_CLASS=$(printf '%q' "$cls") LAB_HEADER=$(printf '%q' "$header") \
    LAB_SRC=$(printf '%q' "$sources") LAB_DEFS=$(printf '%q' "${defs[*]:-}") 2>&1" \
    || die "build failed (see the compiler messages above)"

# run: a benchmark holds the lock so that no build competes for the CPU, and
# runs at normal priority; everything else runs at the lowest priority, so
# that other workers' renders barely skew a benchmark and a playing
# instrument keeps the core
lock="nice -n 19"
[ "$1" = bench ] && lock="flock /tmp/fragments-lab.lock"
set +e
target "cd ~/$remote && mkdir -p out && rm -f out/* && $lock ./lab $(printf '%q ' "$@")"
rc=$?
set -e
rsync -az -e "ssh ${SSH_OPTS[*]}" "$FRAGMENTS_HOST:$remote/out/" "$local_out/" 2>/dev/null || true
[ -z "$(ls -A "$local_out" 2>/dev/null)" ] || echo "outputs: lab-out/$name/"
exit $rc
