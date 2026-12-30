#!/bin/bash
# This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
# Copyright (C) 2026 The OpenDJ contributors.
#
# Plays four decks in one or two builds of OpenDJ, at each buffer size in turn,
# and writes the app's own measurements (OPENDJ_PERF_LOG) as one JSON line
# every ten seconds. Two builds are alternated round by round, so that drift in
# the machine (heat, background work) falls on both alike.
set -euo pipefail

usage() {
    cat <<'USAGE'
Usage: scripts/benchmark-macos.sh --tracks DIR --out DIR [options] APP [APP]

  --tracks DIR     Folder whose first four audio files (by name) are loaded
  --out DIR        Where the logs go, one .jsonl per run
  --buffers LIST   Buffer sizes in frames (default: "64 128 256")
  --rate HZ        Sample rate (default: 48000)
  --seconds N      Measured seconds per run (default: 300; 3600 for a stress test)
  --warmup N       Seconds played before measuring (default: 30)
  --rounds N       Runs per build and buffer size (default: 3)
  --stems N        Also separate the stems of decks 1..N while playing
  --visuals        Also open the MilkDrop visuals once the decks play, with
                   the presets from ~/Library/OpenDJ/presets if there are any.
                   The music is then heard: the visuals listen after the
                   master level, so it is not set to zero
  -h, --help       Show this help

APP is an OpenDJ.app bundle. Each run uses the device OpenDJ picks by itself
(a connected controller's own audio if there is one, otherwise the system's
default output). Master and headphone levels are set to zero, so nothing is
heard while every stage still runs; with --visuals the master stays up. A deck that reaches the end of its
track starts again from the top, so the tracks may be shorter than a run.
Each run gets an empty home folder, so your settings are neither read nor
changed. Keep the screen unlocked and awake: a locked session gets no audio.
Summarise with: python3 scripts/summarise-benchmark.py DIR
USAGE
}

tracks="" out="" buffers="64 128 256" rate=48000 seconds=300 warmup=30 rounds=3 stems=0 visuals=0
apps=()
while (($#)); do
    case "$1" in
        --tracks) tracks="$2"; shift 2 ;;
        --out) out="$2"; shift 2 ;;
        --buffers) buffers="$2"; shift 2 ;;
        --rate) rate="$2"; shift 2 ;;
        --seconds) seconds="$2"; shift 2 ;;
        --warmup) warmup="$2"; shift 2 ;;
        --rounds) rounds="$2"; shift 2 ;;
        --stems) stems="$2"; shift 2 ;;
        --visuals) visuals=1; shift ;;
        -h|--help) usage; exit 0 ;;
        -*) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
        *) apps+=("$1"); shift ;;
    esac
done

if [[ -z "$tracks" || -z "$out" || ${#apps[@]} -lt 1 || ${#apps[@]} -gt 2 ]]; then
    usage >&2; exit 2
fi
for app in "${apps[@]}"; do
    [[ -x "$app/Contents/MacOS/OpenDJ" ]] || { echo "Not an OpenDJ app: $app" >&2; exit 2; }
done

# The perf log and tracks must be absolute paths: the app does not run from here.
mkdir -p "$out"
out="$(cd "$out" && pwd)"
tracks="$(cd "$tracks" && pwd)"

screen_locked() {
    ioreg -n Root -d1 -a | grep -A1 CGSSessionScreenIsLocked | grep -q true
}

label_of() {
    # A label for the log names: the bundle's name, with dashes made safe.
    basename "$1" .app | tr ' -' '__'
}

if (( ${#apps[@]} == 2 )) && [[ "$(label_of "${apps[0]}")" == "$(label_of "${apps[1]}")" ]]; then
    echo "Both apps are called $(basename "${apps[0]}"); copy one to another name, or their logs would mix." >&2
    exit 2
fi

home="$(mktemp -d)"
trap 'rm -rf "$home"' EXIT

# The empty home hides the stem models installed in yours: name them instead,
# unless they are named already.
if (( stems > 0 )); then
    models="$HOME/.local/share/opendj/models"
    # The Core ML build first, as the app chooses: it needs both weight files.
    if [[ -z "${OPENDJ_STEM_MODEL_ONNX:-}" && -f "$models/htdemucs_v4_coreml.onnx" \
          && -f "$models/htdemucs_v4_coreml.weights1" && -f "$models/htdemucs_v4_coreml.weights2" ]]; then
        export OPENDJ_STEM_MODEL_ONNX="$models/htdemucs_v4_coreml.onnx"
    fi
    if [[ -z "${OPENDJ_STEM_MODEL_ONNX:-}" && -f "$models/htdemucs_v4.onnx" ]]; then
        export OPENDJ_STEM_MODEL_ONNX="$models/htdemucs_v4.onnx"
    fi
    if [[ -z "${OPENDJ_STEM_MODEL:-}" && -f "$models/htdemucs_v4.xml" ]]; then
        export OPENDJ_STEM_MODEL="$models/htdemucs_v4.xml"
    fi
fi

for round in $(seq 1 "$rounds"); do
    for buffer in $buffers; do
        order=("${apps[@]}")
        if (( ${#apps[@]} == 2 && round % 2 == 0 )); then order=("${apps[1]}" "${apps[0]}"); fi
        for app in "${order[@]}"; do
            if screen_locked; then echo "The screen is locked: stopping." >&2; exit 1; fi
            name="$(label_of "$app")-$buffer-r$round"
            echo "$(date +%T) $name"
            rm -rf "$home"; mkdir -p "$home"
            status=0
            extra=()
            if (( stems > 0 )); then extra+=(OPENDJ_BENCH_STEMS="$stems"); fi
            if (( visuals )); then
                extra+=(OPENDJ_BENCH_VISUALS=1)
                # The empty home has no presets, and projectM's idle one alone
                # is not what anybody watches. Linked, not copied: a pack is
                # hundreds of megabytes.
                if [[ -d "$HOME/Library/OpenDJ/presets" ]]; then
                    mkdir -p "$home/Library/OpenDJ"
                    ln -s "$HOME/Library/OpenDJ/presets" "$home/Library/OpenDJ/presets"
                fi
            fi
            env CFFIXED_USER_HOME="$home" XDG_CACHE_HOME="$home/.cache" \
                OPENDJ_PERF_LOG="$out/$name.jsonl" OPENDJ_BENCH_TRACKS="$tracks" \
                OPENDJ_BENCH_BUFFER="$buffer" OPENDJ_BENCH_RATE="$rate" \
                OPENDJ_BENCH_SECONDS="$seconds" OPENDJ_BENCH_WARMUP="$warmup" \
                ${extra[@]+"${extra[@]}"} \
                caffeinate -dims "$app/Contents/MacOS/OpenDJ" > "$out/$name.out" 2>&1 &
            pid=$!
            # The app quits by itself; this only stops one that hangs.
            limit=$(( seconds + warmup + 180 ))
            while kill -0 "$pid" 2>/dev/null && (( limit > 0 )); do sleep 5; limit=$(( limit - 5 )); done
            if kill -0 "$pid" 2>/dev/null; then
                echo "  did not quit in time; stopped" >&2
                kill "$pid" 2>/dev/null || true
            fi
            wait "$pid" || status=$?
            echo "$(date +%T)   exit $status"
            sleep 5
        done
    done
done
echo "Logs are in $out"
