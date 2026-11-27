#!/usr/bin/env bash
# Make the screenshots, sound samples and spectrograms that README.md shows.
#
#   scripts/readme-media.sh
#   BIN=fragments-dev/build/fragments scripts/readme-media.sh   # another build
#
# On the PocketCHIP, in ~/fragments-lab/readme-media (apart from everything the
# player keeps), with the installed instrument unless BIN names another one:
#   - every screen the self-running demo opens (--demo 0..18), and the pad
#     playing each of the sixteen engines, saved with --screenshot;
#   - each factory sound played offline (--render), and a GENERATE phrase
#     recorded by CAPTURE into a scratch folder (--data-dir);
#   - the WAV files compressed to Ogg Vorbis by the device's own libsndfile
#     (a converter of a few lines, compiled there; nothing is installed).
#     and, for the listening page, to MP3 by its LAME library.
# Here: the raw results go to lab-out/readme-media/ (git-ignored); the
# screenshots become PNGs (scaled 2x), the spectrograms are drawn, and what the
# README links to is written to docs/media/.
#
# Nothing here makes a sound: the demos run with --mute and the null audio
# device, and --render never opens the sound card.  Every run gets a scratch
# HOME, so the player's settings, presets, recordings and run log are not
# touched.  The device's screen shows each demo while it runs (about ten
# minutes in all), and the demos still read the touchscreen and keyboard:
# leave the device alone meanwhile, or a stray touch ends up in the pictures
# and the GENERATE take.  It refuses to start while the instrument is running,
# and it holds the lab lock so that no lab build competes with it.
source "$(dirname "$0")/common.sh"
require_target

BIN="${BIN:-/opt/fragments/current/bin/fragments}"
raw="$REPO_ROOT/lab-out/readme-media"
media="$REPO_ROOT/docs/media"

say "Making the media on the device (its screen shows each demo; no sound)"
target "BIN=$(printf '%q' "$BIN") bash -s" <<'REMOTE'
set -eu
R="$HOME/fragments-lab/readme-media"
case "$BIN" in /*) ;; *) BIN="$HOME/$BIN" ;; esac
[ -x "$BIN" ] || { echo "no instrument at $BIN"; exit 2; }
if pgrep -x fragments >/dev/null || pgrep -x fragments-proto >/dev/null; then
    echo "FRAGMENTS is running on the device: leave it with ESC first"; exit 3
fi
exec 9>/tmp/fragments-lab.lock
flock -w 900 9 || { echo "the lab lock stayed busy for 15 minutes"; exit 4; }
rm -rf "$R"
mkdir -p "$R/home" "$R/shots" "$R/wav" "$R/ogg" "$R/data"

# One self-running demo with a scratch HOME; its last frame is the screenshot.
demo() {   # NAME N SECONDS HOME [ARGS...]
    local name=$1 n=$2 t=$3 h=$4
    shift 4
    if ! HOME="$h" nice -n 19 "$BIN" --demo "$n" --mute --no-grab --device null \
            --timeout "$t" --screenshot "$R/shots/$name.ppm" "$@" >"$R/shots/$name.log" 2>&1 \
       || [ ! -s "$R/shots/$name.ppm" ]; then
        echo "demo $n ($name) failed:"; tail -5 "$R/shots/$name.log"; exit 5
    fi
    echo "  $name"
}

echo "screens (default settings):"
# These two also record, into the scratch folder: a GENERATE phrase, then the
# self-playing pad (whose finger is down at 18.8 s, in its second phrase).
demo 13-generate 13 24 "$R/home" --data-dir "$R/data"
demo 00-touch 0 18.8 "$R/home" --data-dir "$R/data"
for s in 01:key 02:scale 03:range 04:y-axis 05:sound 06:fx 07:presets 08:help \
         14:generate-shape 15:generate-save 16:engines 17:fx-page-2 18:fx-page-3; do
    demo "${s%%:*}-${s#*:}" $((10#${s%%:*})) 1.5 "$R/home"
done
# the CAPTURE screens list the takes just recorded
for s in 09:capture 10:capture-setup 11:capture-rename 12:capture-confirm; do
    demo "${s%%:*}-${s#*:}" $((10#${s%%:*})) 1.5 "$R/home" --data-dir "$R/data"
done
grep '^version' "$R/home/.local/share/fragments/logs/fragments-last.log" | sed 's/^version *: *//' >"$R/version.txt"

echo "the pad with each engine:"
e=0
for name in pure glass drift dust throat morpho room nand accord wires hive spiral ghost bounce frost bitrot; do
    h="$R/engine-home/$name"
    mkdir -p "$h/.config/fragments"
    printf '# FRAGMENTS settings\nversion 4\nengine %d\n' "$e" >"$h/.config/fragments/state.conf"
    demo "engine-$(printf %02d $((e + 1)))-$name" 0 18.8 "$h"
    e=$((e + 1))
done

echo "factory sounds:"
HOME="$R/home" nice -n 19 "$BIN" --render "$R/wav" >"$R/render.log" 2>&1 || { cat "$R/render.log"; exit 6; }
echo "  $(ls "$R"/wav/preset-*.wav | wc -l) rendered"
# the first take is the GENERATE phrase (that demo ran first)
take=$(ls -tr "$R"/data/recordings/*.wav | head -1)
cp "$take" "$R/wav/generate-phrase.wav"

cat >"$R/wav2ogg.c" <<'C'
/* WAV -> Ogg Vorbis with libsndfile, for the README's sound samples */
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char** argv) {
    static float buf[4096 * 2];
    SF_INFO ii, oi;
    SNDFILE *in, *out;
    sf_count_t n;
    double q;
    if (argc != 4) { fprintf(stderr, "usage: wav2ogg IN.wav OUT.ogg QUALITY(0..1)\n"); return 2; }
    memset(&ii, 0, sizeof(ii));
    memset(&oi, 0, sizeof(oi));
    if (!(in = sf_open(argv[1], SFM_READ, &ii))) { fprintf(stderr, "%s: %s\n", argv[1], sf_strerror(NULL)); return 1; }
    if (ii.channels < 1 || ii.channels > 2) { fprintf(stderr, "%s: not mono or stereo\n", argv[1]); return 1; }
    oi.samplerate = ii.samplerate;
    oi.channels = ii.channels;
    oi.format = SF_FORMAT_OGG | SF_FORMAT_VORBIS;
    if (!(out = sf_open(argv[2], SFM_WRITE, &oi))) { fprintf(stderr, "%s: %s\n", argv[2], sf_strerror(NULL)); return 1; }
    q = atof(argv[3]);
    if (sf_command(out, SFC_SET_VBR_ENCODING_QUALITY, &q, sizeof(q)) != SF_TRUE)
        fprintf(stderr, "%s: quality not set, using the default\n", argv[2]);
    while ((n = sf_readf_float(in, buf, 4096)) > 0)
        if (sf_writef_float(out, buf, n) != n) { fprintf(stderr, "%s: %s\n", argv[2], sf_strerror(out)); return 1; }
    sf_close(in);
    return sf_close(out) ? 1 : 0;
}
C
nice -n 19 gcc -O2 -Wall -o "$R/wav2ogg" "$R/wav2ogg.c" -lsndfile

echo "compressing to Ogg Vorbis:"
for f in "$R"/wav/*.wav; do
    b=$(basename "$f" .wav)
    case "$b" in preset-[0-9]-*) b="preset-0${b#preset-}" ;; esac
    nice -n 19 "$R/wav2ogg" "$f" "$R/ogg/$b.ogg" 0.4
done
ls -l "$R"/ogg/*.ogg | awk '{s += $5; n++} END {printf "  %d files, %.1f MB\n", n, s / 1e6}'

# MP3 copies for the listening page (docs/index.html), for browsers that cannot
# play Ogg Vorbis.  The image has LAME's library but not its headers, so the
# few functions used are declared in the converter; without the library this
# step is skipped.
lame=$(ls /usr/lib/*/libmp3lame.so.0 2>/dev/null | head -1)
if [ -n "$lame" ]; then
    cat >"$R/wav2mp3.c" <<'C'
/* stereo 16-bit WAV -> MP3 (128 kbit/s) with libsndfile and libmp3lame */
#include <sndfile.h>
#include <stdio.h>
#include <string.h>
typedef struct lame_global_struct lame_t;
lame_t* lame_init(void);
int lame_set_in_samplerate(lame_t*, int);
int lame_set_num_channels(lame_t*, int);
int lame_set_brate(lame_t*, int);
int lame_set_quality(lame_t*, int);
int lame_set_bWriteVbrTag(lame_t*, int);
int lame_init_params(lame_t*);
int lame_encode_buffer_interleaved(lame_t*, short pcm[], int frames, unsigned char* out, int out_size);
int lame_encode_flush(lame_t*, unsigned char* out, int out_size);
int lame_close(lame_t*);
int main(int argc, char** argv) {
    static short pcm[4096 * 2];
    static unsigned char out[4096 * 2 + 7200];
    SF_INFO ii;
    SNDFILE* in;
    FILE* f;
    lame_t* l;
    sf_count_t n;
    int m;
    if (argc != 3) { fprintf(stderr, "usage: wav2mp3 IN.wav OUT.mp3\n"); return 2; }
    memset(&ii, 0, sizeof(ii));
    if (!(in = sf_open(argv[1], SFM_READ, &ii))) { fprintf(stderr, "%s: %s\n", argv[1], sf_strerror(NULL)); return 1; }
    if (ii.channels != 2) { fprintf(stderr, "%s: not stereo\n", argv[1]); return 1; }
    if (!(f = fopen(argv[2], "wb"))) { perror(argv[2]); return 1; }
    l = lame_init();
    lame_set_in_samplerate(l, ii.samplerate);
    lame_set_num_channels(l, 2);
    lame_set_brate(l, 128);
    lame_set_quality(l, 5);
    lame_set_bWriteVbrTag(l, 0);
    if (!l || lame_init_params(l) < 0) { fprintf(stderr, "lame would not start\n"); return 1; }
    while ((n = sf_readf_short(in, pcm, 4096)) > 0) {
        m = lame_encode_buffer_interleaved(l, pcm, (int)n, out, sizeof(out));
        if (m < 0 || fwrite(out, 1, m, f) != (size_t)m) { fprintf(stderr, "%s: encoding failed\n", argv[2]); return 1; }
    }
    m = lame_encode_flush(l, out, sizeof(out));
    if (m > 0) fwrite(out, 1, m, f);
    lame_close(l);
    sf_close(in);
    return fclose(f) ? 1 : 0;
}
C
    nice -n 19 gcc -O2 -Wall -o "$R/wav2mp3" "$R/wav2mp3.c" -lsndfile "$lame"
    echo "MP3 copies:"
    mkdir -p "$R/mp3"
    for f in "$R"/wav/*.wav; do
        b=$(basename "$f" .wav)
        case "$b" in preset-[0-9]-*) b="preset-0${b#preset-}" ;; esac
        nice -n 19 "$R/wav2mp3" "$f" "$R/mp3/$b.mp3"
    done
    ls -l "$R"/mp3/*.mp3 | awk '{s += $5; n++} END {printf "  %d files, %.1f MB\n", n, s / 1e6}'
else
    echo "no libmp3lame on the device: no MP3 copies"
fi

python3 - "$R"/wav/*.wav >"$R/levels.txt" <<'PY'
import audioop, math, os, sys, wave
db = lambda x: 20 * math.log10(x) if x > 0 else -999.0
for p in sys.argv[1:]:
    w = wave.open(p)
    d = w.readframes(w.getnframes())
    sw = w.getsampwidth()
    print("%-28s %5.1f s  peak %6.1f dBFS  rms %6.1f dBFS" % (
        os.path.basename(p), w.getnframes() / float(w.getframerate()),
        db(audioop.max(d, sw) / 32768.0), db(audioop.rms(d, sw) / 32768.0)))
PY
REMOTE

say "Copying the results to lab-out/readme-media/"
rm -rf "$raw"
mkdir -p "$raw"
rsync -az -e "ssh ${SSH_OPTS[*]}" --exclude home/ --exclude engine-home/ --exclude data/ \
    "$FRAGMENTS_HOST:fragments-lab/readme-media/" "$raw/"
cat "$raw/levels.txt"

say "Writing docs/media/"
rm -rf "$media/screens" "$media/engines" "$media/audio" "$media/spectrograms"
mkdir -p "$media/screens" "$media/engines" "$media/audio" "$media/spectrograms"
for f in "$raw"/shots/*.ppm; do
    b=$(basename "$f" .ppm)
    case "$b" in engine-*) d="$media/engines" ;; *) d="$media/screens" ;; esac
    python3 "$REPO_ROOT/tools/fb2png.py" "$f" "$d/$b.png" x2 >/dev/null
done
cp "$raw"/ogg/*.ogg "$media/audio/"
[ -d "$raw/mp3" ] && cp "$raw"/mp3/*.mp3 "$media/audio/"
echo "spectrograms:"
for f in "$raw"/wav/*.wav; do
    b=$(basename "$f" .wav)
    case "$b" in preset-[0-9]-*) b="preset-0${b#preset-}" ;; esac
    python3 "$REPO_ROOT/tools/spectrogram.py" "$f" "$media/spectrograms/$b.png" --width 480 >"$raw/$b.spectrum.txt"
    echo "  $b"
done
printf 'Made by scripts/readme-media.sh from %s on %s.\n' "$(cat "$raw/version.txt")" "$(date -u +%Y-%m-%d)" \
    >"$media/made-with.txt"
cat "$media/made-with.txt"
python3 "$REPO_ROOT/tools/listen_page.py"
du -sh "$media"/screens "$media"/engines "$media"/audio "$media"/spectrograms
