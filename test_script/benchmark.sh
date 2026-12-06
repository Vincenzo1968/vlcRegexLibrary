#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(dirname "$SCRIPT_DIR")"
ITERATIONS="${1:-10000}"

if [ -x "$ROOT_DIR/examples/bench_vlcregex" ]; then
    BENCH="$ROOT_DIR/examples/bench_vlcregex"
elif command -v bench_vlcregex >/dev/null 2>&1; then
    BENCH="$(command -v bench_vlcregex)"
else
    echo "Compiling standalone benchmark in /tmp..."
    gcc -Wall -Wextra -O3 -I"$ROOT_DIR/include" "$ROOT_DIR/examples/bench_vlcregex.c" \
        -L"$ROOT_DIR/src/.libs" -Wl,-rpath,"$ROOT_DIR/src/.libs" \
        -lvlcregex -o /tmp/bench_vlcregex
    BENCH="/tmp/bench_vlcregex"
    trap 'rm -f /tmp/bench_vlcregex' EXIT
fi

"$BENCH" "$ITERATIONS"
