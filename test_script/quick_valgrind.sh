#!/bin/bash
set -u

PREFIX="${PREFIX:-/usr/local}"
RETOIT="${RETOIT:-$PREFIX/bin/retoit}"
ITTORE="${ITTORE:-$PREFIX/bin/ittore}"
RETOEN="${RETOEN:-$PREFIX/bin/retoen}"
ENTORE="${ENTORE:-$PREFIX/bin/entore}"
INCDIR="$PREFIX/include"
LIBDIR="$PREFIX/lib"
[ -d "$PREFIX/lib64" ] && [ ! -e "$LIBDIR/libvlcregex.so" ] && LIBDIR="$PREFIX/lib64"

if ! command -v valgrind >/dev/null 2>&1; then
  echo "Error: valgrind not found in PATH." >&2
  exit 1
fi
if [ ! -x "$RETOIT" ] || [ ! -x "$ITTORE" ]; then
  echo "Error: installed binaries not found ($RETOIT / $ITTORE). Run 'sudo make install' first." >&2
  exit 1
fi
if [ ! -f "$LIBDIR/libvlcregex.so" ] || [ ! -f "$LIBDIR/libvlcregex.a" ] || [ ! -f "$INCDIR/vlcregex/vlcregex.h" ]; then
  echo "Error: installed library files not found in $LIBDIR / $INCDIR." >&2
  exit 1
fi

tmpdir=$(mktemp -d)
trap 'rm -rf "$tmpdir"' EXIT

VG_OPTS=(
  --leak-check=full
  --show-leak-kinds=all
  --errors-for-leak-kinds=all
  --track-origins=yes
  --error-exitcode=42
)

pass=0
fail=0

run_vg() {
  local label="$1"
  local expect_ok="$2"
  shift 2

  local log="$tmpdir/vg.log"
  local out="$tmpdir/out.txt"
  local err="$tmpdir/err.txt"

  valgrind "${VG_OPTS[@]}" --log-file="$log" "$@" >"$out" 2>"$err"
  local rc=$?

  if [ "$rc" -eq 42 ]; then
    echo "[FAIL][VALGRIND] $label"
    cat "$log"
    fail=$((fail + 1))
    return 1
  fi
  if [ "$rc" -gt 128 ]; then
    echo "[FAIL][CRASH rc=$rc] $label"
    cat "$err"
    fail=$((fail + 1))
    return 1
  fi
  if [ "$expect_ok" -eq 1 ] && [ "$rc" -ne 0 ]; then
    echo "[FAIL][RC=$rc != 0] $label"
    cat "$err"
    fail=$((fail + 1))
    return 1
  fi
  if [ "$expect_ok" -eq 0 ] && [ "$rc" -eq 0 ]; then
    echo "[FAIL][ATTESO ERRORE, RC=0] $label"
    fail=$((fail + 1))
    return 1
  fi

  echo "[OK] $label"
  pass=$((pass + 1))
  return 0
}

echo "=== 1. INSTALLED C API CHECK (AST + JIT + VM + STEP LIMIT + REPLACE) ==="
cat <<'CEOF' > "$tmpdir/quick_api.c"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <vlcregex/vlcregex.h>

int main(void)
{
    RegexAstResult res;
    RegexError err;
    size_t ov[8];

    assert(vlcregex_parse("a\0b", 3, &res, &err) == 1);
    assert(res.root != NULL);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("(?J)(?<m>a)(?<m>b)\\k<m>", 23, &res, &err) == 1);
    assert(res.groupCount == 2 && res.namedGroupCount == 1);
    vlcregex_ast_free(&res);

    /* JIT + Unicode property classes + atomic group + replace */
    const char *pat = "(?>[\\p{Lu}\\p{Ll}]+)-(\\d+)";
    vlcregex_t *re = vlcregex_compile(pat, strlen(pat), &err);
    assert(re != NULL);
    assert(vlcregex_exec(re, "ID: \xc3\x80lfa-42!", 14, 0, ov, 8) == VLC_MATCH_OK);
    size_t rlen = 0;
    char *rep = vlcregex_replace(re, "ID: \xc3\x80lfa-42!", 14, "[$1]", 4, VLCREGEX_NONE, true, &rlen);
    assert(rep != NULL && strcmp(rep, "ID: [42]!") == 0);
    free(rep);
    vlcregex_free(re);

    /* VM + configurable step limit */
    const char *evil = "^(a+)+\\1b";
    re = vlcregex_compile(evil, strlen(evil), &err);
    assert(re != NULL);
    vlcregex_set_step_limit(re, 200);
    assert(vlcregex_exec(re, "aaaaaaaaaaaaaaaaaaaaaaaaaxb", 27, 0, ov, 4) == VLC_MATCH_STEP_LIMIT);
    vlcregex_free(re);

    return 0;
}
CEOF

if gcc -Wall -Wextra -pedantic -I"$INCDIR" "$tmpdir/quick_api.c" -L"$LIBDIR" -lvlcregex -o "$tmpdir/quick_api"; then
  run_vg "libvlcregex.so (C API smoke test)" 1 "$tmpdir/quick_api"
else
  echo "[FAIL] Failed to compile quick_api.c"
  fail=$((fail + 1))
fi

echo
echo "=== 2. ROUNDTRIP VALIDO (retoit -> ittore) ==="
r_ok='^(?<year>\d{4})-(?:\p{Lu}\p{Ll}+)-\k<year>$'
if run_vg "retoit: $r_ok" 1 "$RETOIT" "$r_ok"; then
  cp "$tmpdir/out.txt" "$tmpdir/full.txt"
  run_vg "ittore (completo): $r_ok" 1 "$ITTORE" "$tmpdir/full.txt" || true
  grep -v '^#' "$tmpdir/full.txt" | sed '/^[[:space:]]*$/d' | sed 's|/\*[^*]*\*/||g' > "$tmpdir/clean.txt"
  run_vg "ittore (pulito): $r_ok" 1 "$ITTORE" "$tmpdir/clean.txt" || true
fi
if run_vg "retoen: $r_ok" 1 "$RETOEN" "$r_ok"; then
  cp "$tmpdir/out.txt" "$tmpdir/full_en.txt"
  run_vg "entore (completo): $r_ok" 1 "$ENTORE" "$tmpdir/full_en.txt" || true
  grep -v '^#' "$tmpdir/full_en.txt" | sed '/^[[:space:]]*$/d' | sed 's|/\*[^*]*\*/||g' > "$tmpdir/clean_en.txt"
  run_vg "entore (pulito): $r_ok" 1 "$ENTORE" "$tmpdir/clean_en.txt" || true
fi

echo
echo "=== 3. TEST DIRETTO ITTORE (DISAMBIGUAZIONE) ==="
printf '(\n"a"\n)\nseguito da gruppo 1\nseguito da "0"\n' > "$tmpdir/it_digit.txt"
if run_vg "ittore backref+digit" 1 "$ITTORE" "$tmpdir/it_digit.txt"; then
  if [ "$(tr -d '[:space:]' < "$tmpdir/out.txt")" != '(a)\g{1}0' ]; then
    echo "[FAIL][OUTPUT ATTESO '(a)\\g{1}0'] ottenuto: $(cat "$tmpdir/out.txt")"
    fail=$((fail + 1))
  else
    echo "[OK] output verificato: $(tr -d '[:space:]' < "$tmpdir/out.txt")"
    pass=$((pass + 1))
  fi
fi

echo
echo "=== 4. TEST NEGATIVI (ERROR HANDLING SENZA LEAK) ==="
run_vg "retoit invalida: (?J)(?<m>a)(?-J)(?<m>b)" 0 "$RETOIT" '(?J)(?<m>a)(?-J)(?<m>b)' || true

printf 'gruppo 2\nseguito da (\n"a"\n)\n' > "$tmpdir/bad_fwd.txt"
run_vg "ittore riferimento in avanti inesistente" 0 "$ITTORE" "$tmpdir/bad_fwd.txt" || true

echo
echo "============================================================"
echo "RIEPILOGO QUICK VALGRIND: $pass passati, $fail falliti"
[ "$fail" -eq 0 ]
