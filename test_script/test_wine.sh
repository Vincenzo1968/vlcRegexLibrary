#!/bin/bash
# Cross-compiles the library with MinGW-w64 and runs the tests under wine, to check the
# Windows build (including the x86_64 JIT, which runs with the Windows calling convention).
#
#   sudo apt install gcc-mingw-w64-x86-64 wine64 flex bison
#   test_script/test_wine.sh
#
# Everything is built in a temporary directory; the source tree is not modified.
set -u

CC="${CC:-x86_64-w64-mingw32-gcc}"
AR="${AR:-x86_64-w64-mingw32-ar}"
WINE="${WINE:-}"
if [ -z "$WINE" ]; then
  for w in wine64 wine; do command -v "$w" >/dev/null 2>&1 && { WINE="$w"; break; }; done
fi
for t in "$CC" "$AR" flex bison; do
  command -v "$t" >/dev/null 2>&1 || { echo "Error: '$t' not found (see the header of this script)." >&2; exit 1; }
done
[ -n "$WINE" ] || { echo "Error: wine not found." >&2; exit 1; }

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
export WINEDEBUG=-all WINEPREFIX="${WINEPREFIX:-$HOME/.wine}"

mkdir -p "$tmp/src" "$tmp/inc/vlcregex"
cp "$ROOT"/src/*.c "$ROOT"/src/*.h "$ROOT"/src/*.l "$ROOT"/src/*.y "$tmp/src/" 2>/dev/null
rm -f "$tmp"/src/parser.c "$tmp"/src/parser.h "$tmp"/src/lexer.c "$tmp"/src/lexer.h
(cd "$tmp/src" && flex -f -L -Ca lexer.l && bison -vd -o parser.c parser.y) >"$tmp/gen.log" 2>&1 \
  || { echo "flex/bison failed:"; cat "$tmp/gen.log"; exit 1; }
cp "$tmp"/src/*.h "$tmp/inc/vlcregex/"

echo "=== 1. cross-compiling libvlcregex ($CC) ==="
objs=()
for f in arena fwdrefs symtab unicode_tables ast parser lexer vlc_regex_parser vlc_regex_compile vlc_regex_vm vlc_regex_jit; do
  if ! "$CC" -std=gnu11 -O2 -Wall -Wextra -I"$tmp/src" -c "$tmp/src/$f.c" -o "$tmp/$f.o" 2>"$tmp/$f.log"; then
    echo "[FAIL] compiling $f.c"; cat "$tmp/$f.log"; exit 1
  fi
  grep -E "warning|error" "$tmp/$f.log" | head -5
  objs+=("$tmp/$f.o")
done
"$AR" rcs "$tmp/libvlcregex.a" "${objs[@]}" || exit 1
echo "[OK] libvlcregex.a"

fail=0
run() {   # label, exe name, source
  local label="$1" name="$2" src="$3"
  echo; echo "=== $label ==="
  if ! "$CC" -std=gnu11 -O2 -I"$tmp/inc" -I"$tmp/src" "$src" "$tmp/libvlcregex.a" -static -o "$tmp/$name.exe" 2>"$tmp/$name.log"; then
    echo "[FAIL] compile"; cat "$tmp/$name.log"; fail=1; return
  fi
  if timeout 300 "$WINE" "$tmp/$name.exe"; then echo "[OK] $name"; else echo "[FAIL] $name (exit $?)"; fail=1; fi
}
run "2. tests/test_libvlcregex" test_libvlcregex "$ROOT/tests/test_libvlcregex.c"
run "3. test_script/wine_check (JIT vs VM)" wine_check "$ROOT/test_script/wine_check.c"

echo
if [ "$fail" -eq 0 ]; then echo "RESULT: ALL WINE TESTS PASSED"; else echo "RESULT: SOME WINE TESTS FAILED"; fi
exit "$fail"
