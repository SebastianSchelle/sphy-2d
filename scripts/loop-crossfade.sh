#!/usr/bin/env bash
# Makes an audio file loopable: blends its end into its start, so it can be
# repeated without a click. The result is shorter by the length of the fade.
#
# Usage: scripts/loop-crossfade.sh [-d seconds] [-o output] <audio file>
#   -d  length of the crossfade, default 0.5
#   -o  output file. Default: replace the file, the original is kept next to it
#       as <file>.orig (ignored by the game)

set -euo pipefail

usage() { sed -n '2,/^$/s/^# \{0,1\}//p' "$0"; exit "${1:-1}"; }
fail() { echo "Error: $*" >&2; exit 1; }

duration=0.5
output=""
while getopts "d:o:h" opt; do
    case "$opt" in
        d) duration="$OPTARG" ;;
        o) output="$OPTARG" ;;
        h) usage 0 ;;
        *) usage ;;
    esac
done
shift $((OPTIND - 1))
[[ $# -eq 1 ]] || usage
input="$1"

command -v ffmpeg >/dev/null && command -v ffprobe >/dev/null \
    || fail "ffmpeg is required"
[[ -f "$input" ]] || fail "$input not found"
[[ "$duration" =~ ^[0-9]*\.?[0-9]+$ ]] || fail "invalid duration: $duration"

replace=false
if [[ -z "$output" || "$output" -ef "$input" ]]; then
    replace=true
    output="$input"
    [[ ! -e "$input.orig" ]] \
        || fail "$input.orig already exists, the file was already crossfaded"
fi

probe() {
    ffprobe -v error -select_streams a:0 -show_entries "stream=$1" \
        -of default=nk=1:nw=1 "$input" | head -n 1
}
rate="$(probe sample_rate)"
codec="$(probe codec_name)"
channels="$(probe channels)"
[[ -n "$rate" ]] || fail "$input is no audio file"
# Count the decoded samples, headers of compressed files are not exact
bytes="$(ffmpeg -v error -i "$input" -map 0:a:0 -f s16le - | wc -c)"
samples=$((bytes / 2 / channels))
fade="$(awk -v d="$duration" -v r="$rate" 'BEGIN { printf "%d", d * r }')"
((fade > 0)) || fail "the crossfade is too short"
((samples >= 2 * fade)) \
    || fail "the file is too short for a crossfade of $duration s"
len=$((samples - fade))

# Same format as before
args=()
ext="${output##*.}"
if [[ "${input##*.}" == "$ext" ]]; then
    case "$codec" in
        pcm_*|flac) args=(-c:a "$codec") ;;
        vorbis) args=(-c:a libvorbis -q:a 6) ;;
    esac
fi

tmp="$(mktemp -d "$(dirname "$output")/.loop-XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
# The end fades out while the start fades in, with constant power
ffmpeg -v error -i "$input" -filter_complex "
    [0:a:0]asplit=2[a][b];
    [a]atrim=start_sample=$len,asetpts=PTS-STARTPTS[end];
    [b]atrim=end_sample=$len,asetpts=PTS-STARTPTS[start];
    [end][start]acrossfade=ns=$fade:c1=qsin:c2=qsin[out]" \
    -map "[out]" "${args[@]}" "$tmp/out.$ext"

if $replace; then
    mv "$input" "$input.orig"
fi
mv "$tmp/out.$ext" "$output"
echo "$output: $samples -> $len samples ($rate Hz), crossfade $duration s"
if $replace; then
    echo "Original: $input.orig"
fi
