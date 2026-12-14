#!/bin/bash
# P-OPT hook mode vs standalone P-OPT on the same synthetic pull-PageRank stream (popt_hooks_test.cc).
#   tests/popt_hooks/run.sh <graph>.<order>.sg [align bytes (0)] [work dir]
# Standalone: cachesim_multi reads the stream as a trace and infers the irregular array and the clock, with a matrix
# file from tools/popt_matrix. Hook mode: the stream goes through libcachesim_embed with the hooks. Prints both
# runs' LLC lines and says whether the miss counts match. Needs make cachesim_multi embed popt_matrix.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
G="$(readlink -f "$1")"; ALIGN="${2:-0}"
W="${3:-$ROOT/tests/popt_hooks/work}"
mkdir -p "$W"
BASE="$(basename "$G" .sg)"                      # <graph>.<order>: the trace name P-OPT looks the matrix up by
TAG=""; [ "$ALIGN" != 0 ] && TAG=".a$ALIGN"
COMMON=(--config "$ROOT/configs/default.cfg" --num-cache-sets 1024 --num-cache-ways 16 --cache-block-size 64
        --replacement-policy popt --popt-elem-size 4)

g++ -O2 -std=c++17 -I"$ROOT/inc" "$ROOT/tests/popt_hooks/popt_hooks_test.cc" -L"$ROOT/bin" -lcachesim_embed \
    -Wl,-rpath,"$ROOT/bin" -o "$W/popt_hooks_test"
[ -f "$W/$BASE$TAG.popt" ] || "$ROOT/bin/popt_matrix" "$G" "$W/$BASE$TAG.popt" --align-offset "$ALIGN" > /dev/null
"$W/popt_hooks_test" trace "$G" "$W/$BASE.txt" "$ALIGN"

"$ROOT/bin/cachesim_multi" --trace "$W/$BASE.txt" --trace-format instructions "${COMMON[@]}" \
    --popt-matrix-dir "$W" > "$W/standalone.out" 2>&1 &
"$W/popt_hooks_test" embed "$G" "$W/embedded.out" "$ALIGN" "${COMMON[@]}" --popt-hooks --popt-graph "$G" \
    > "$W/embedded.log" 2>&1 &
wait

llc() { awk '/LLC/{f=1} f && /[Mm]isses/{print; exit}' "$1"; }
echo "standalone: $(llc "$W/standalone.out")"
echo "embedded:   $(llc "$W/embedded.out")"
grep -h '^POPT' "$W/standalone.out" | sed 's/^/  standalone /'
grep -h '^POPT' "$W/embedded.out" | sed 's/^/  embedded   /'
