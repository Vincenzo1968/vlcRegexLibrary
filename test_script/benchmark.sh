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
    EXTRA_FLAGS=""
    if pkg-config --exists libpcre2-8 2>/dev/null; then
        EXTRA_FLAGS="-DHAVE_PCRE2 $(pkg-config --cflags --libs libpcre2-8)"
    elif [ -f /usr/include/pcre2.h ] || [ -f /usr/local/include/pcre2.h ]; then
        EXTRA_FLAGS="-DHAVE_PCRE2 -lpcre2-8"
    fi
    gcc -Wall -Wextra -O3 -I/usr/local/include "$ROOT_DIR/examples/bench_vlcregex.c" \
        -L/usr/local/lib -lvlcregex $EXTRA_FLAGS -o /tmp/bench_vlcregex
    BENCH="/tmp/bench_vlcregex"
    trap 'rm -f /tmp/bench_vlcregex' EXIT
fi

"$BENCH" "$ITERATIONS"
