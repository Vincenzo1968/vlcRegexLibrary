#!/bin/bash
set -u

FAST_MODE=0
if [ "${1:-}" = "--fast" ]; then
  FAST_MODE=1
fi

PREFIX="${PREFIX:-/usr/local}"
RETOIT="${RETOIT:-$PREFIX/bin/retoit}"
ITTORE="${ITTORE:-$PREFIX/bin/ittore}"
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
if [ ! -f "$LIBDIR/libvlcregex.so" ] || [ ! -f "$LIBDIR/libvlcregex.a" ] || [ ! -f "$INCDIR/vlc_regex_parser.h" ]; then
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
  local expect_ok="$2" # 1 = deve uscire 0, 0 = deve uscire != 0 (ma != 42 e non crash)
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

  if [ "$rc" -ge 129 ] && [ "$rc" -le 192 ]; then
    echo "[FAIL][CRASH rc=$rc] $label"
    cat "$err"
    cat "$log"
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

valid_regexes=(
  'a' 'ab' 'abc'
  '[a-z]' '[0-9]' '[^a-z]' '[abc]' '[-a]' '[a-]' '[]a]' '[^]a]'
  '[a\]]' '[a\-c]' '[\^a]' '[\\a]' '[.]' '[[:^digit:]]' '[[:alpha:][:digit:]]'
  'a*' 'a+' 'a?' 'a*?' 'a+?' 'a??' 'a*+' 'a++' 'a?+'
  'a{3}' 'a{2,5}' 'a{2,}' 'a{0,}' 'a{2,3}?' 'a{2,}?' 'a{2}?b' 'a{2,3}+b' 'a{2,}?b' 'a{0,}?b' 'a*+b'
  '.' '\d' '\D' '\w' '\W' '\s' '\S' '\.' 'a\\b' 'a\\' 'a"b'
  '\t\n\r\v\f\a\e' '\0' '\012' '[\012]' '\x41' '\x{1F600}' '\u0041' '[\x41]' '[\u0041]'
  '\Q.*+?()\E' '\Qàèì\E' 'a(?#commento)b' '[a(?#c)b]'
  '(ab)+' 'a|b' '(a|b)c' 'a(b|c)d'
  '(a|b)\1' '(a)(b)\2' '((a)\2)' '(?:ab)+c' '(?:a)(b)\1'
  '(a)\g{1}0' '(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)\10'
  '^$' '^abc$' '^a.*b$' '^a|b$' 'a|^b' 'a$|b' '(^a)'
  '\Aabc\z' '\A^a$\z' 'foo\Kbar' '\ba\B' '\<a\>'
  '(?=a)b' '(?!a)b' '(?<=a)b' '(?<!a)b' 'a(?=b)'
  '\p{L}' '\P{Nd}' '[\p{Lm}\p{Z}]' '\p{Zs}\p{Me}' '\p{Hebrew}\p{Hiragana}'
  '\p{Inherited}' '\p{InGujarati}' '[\p{InCyrillic}]' '\X'
  'a|'
  '\.+'
  '()' '(?:)' '(a|)' '(|a)' '(a||b)' 'a|' '|a' '(?=)' '()+' 'foo\Kbar|baz'
  '[\x{20}-\x{7e}]' '[\x20-\x7e]' '[\u0041-\u005a]' '[\012-\015]' '[\0-\037]' '[\101-\132]' '[\x41-Z]' '[A-\x5a]'
  '(?<id>\d+)-(a)\2\k<id>' "(?'w'\w+)\k'w'" '(?P<a>x)(?P=a)' '(?<n>a)\g{n}' '(?<a>(?<b>x)\k<b>\k<a>)'
  '(?i)ciao' '(?-i)ciao' '(?im-s)a' '(?i:abc)' '(?ms:^a.*b$)' '(?i)(?<id>\d+)\k<id>'
  '\cM'
  '[\cA-\cZ]'
  '\((?:[^()]++|(?R))*\)'
  '(a)(?(1)yes|no)|foo(*SKIP)(*F)'
  '(?|(a)|(b))\1'
  '(?x) a b # commento'
  '\h\H\V\R\N' '[\h\H\V]' '\o{101}\o{12}[\o{101}-\o{132}]' '\N{U+0041}' '\p{^L}\P{^L}\p{^Latin}\P{^InCyrillic}' '(?x: a + ) b' '(?x) [a b] \ \#' '(?x)(?-x) a b' $'(?x) a # comm\n b' '(?|(a)(b)|(c))(?2)' '(?|(?<m>a)|(?<m>b))\k<m>' '(?|(?:(a)|(b))|(c))(d)\3' '(?|(?<a>x)|(?<a>y))(?J)(?<a>z)'
  '[a-c-e]' '[a-c--e]' '[[:digit:]-a]' '(a)(?(-1)x|y)' '(?(+1)x|y)(a)'
  '(?<!foo)(?>\d+|bar)'
  '(?<n>a)(?&n)'
  '(a)(?-1)' '(?+1)(a)' 'a(?R)?b' '(a)(?1)+' '(a)?(?(1)b|c)+' '(?(R)a|b){2,3}?'
  '(?<n>a)\g<n>' "(?<n>a)\g'n'" '(a)\g<1>' "(a)\g'1'" '\g<0>' "\g'0'" '(a)\g<-1>' '\g<+1>(a)'
  '(?(2)x)(a)(b)' '(?(zz)a)(?<zz>b)' '(?(R1)a)(x)' '(?(R&zz)a)(?<zz>b)'
  '(?J)(?<m>a)(?<m>b)' '(?J:(?<m>a)(?<m>b))' '(?<m>a)(?:(?J)(?<m>b))' '(?iJ)(?<m>a)(?<m>b)\k<m>'
  '\0\Q1\E' '\01\Q2\E' 'a\Eb' '[\Qa-z\E]' 'a\Kb|c' '^a\Kbc$' '\c"' '[\c"]' '\c\' '[\c\]'
  '(a)\g1' '(a)\g-1' '(a)\g{-1}' '(a)(b)\g{-2}\g{-1}0' '(a\g{-1})' '\g{+1}(a)' '\g+2(a)(b)'
  '\2(a)(b)' '(?:\2|(a))+(b)' '\g{10}(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)' '(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)\10' '\k<n>(?<n>a)' '(?P=n)(?<n>a)'
  '(*MARK:x)a' '(*:x)' '(*SKIP:x)b' '(*PRUNE:p)(*THEN:t)(*COMMIT:c)' '(*ACCEPT:a)|(*FAIL:f)' '(*MARK:a b "c" \d è)' '(*SKIP:)'
  'à' 'à+' '[àè]' '[à-è]' 'perché' '€+' '[€£]' '😀+'
  '\10' '\101' '\17' '\377' '\101a' '(a)\101' '(a)\10' '(a)(b)\2' '(a)\1'
  '(?=a)+' '(?=a)*' '(?!a)?' '(?=a){2}' '(?<=a)?' '(?<!a){2,3}' '(?=a)+?b' '(?!a)*+b' '(?=a)?(?=b)' 'a(?=b)+c' '(?:(?=a))+'
  'a\K' '\Kb' '\K' '\K\K' 'a\Kb\Kc' '(a\Kb|c)' '(?:\K)+' 'a\K|b\K'
  'a{x}' 'a{' 'a{1' 'a{1,2' 'a{}' '{' '{{name}}' '${var}' 'x{,3}' 'a{2}b{' '[{]'
  ''
  '\p{Any}' '\P{Any}' '\p{^Any}' '\p{Xan}' '\P{Xan}' '\p{Xps}' '\p{Xsp}' '\p{Xuc}' '\p{Xwd}' '\p{Lc}' '[\p{Xan}\p{Xwd}]'
  '\Qab\' '\Q\' '\Q\\E' '\Q[a-z]\E' '\Q\E'
  '\C' '\C+' 'a\Cb'
  'a{65535}' 'a{0,65535}' 'a{65535,}' 'a{,65535}'
  '\10(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)'
  '(?:\b)+' '(?=a)\K' '(?(?=a)\K|b)'
)

echo "=== 0. INSTALLED C LIBRARY CHECK (/usr/local/lib & /usr/local/include) ==="
cat <<'CEOF' > "$tmpdir/api_check.c"
#include <assert.h>
#include <string.h>
#include <vlc_regex_parser.h>

int main(void)
{
    RegexAstResult res;
    RegexError err;

    assert(vlcregex_parse("a\0b", 3, &res, &err) == 1);
    assert(res.root != NULL);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("(?J)(?<m>a)(?<m>b)\\k<m>", 23, &res, &err) == 1);
    assert(res.groupCount == 2);
    assert(res.namedGroupCount == 1);
    assert(strcmp(res.namedGroups[0].name, "m") == 0);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("(?(2)x)(a)", 10, &res, &err) == 0);
    assert(err.hasError == 1 && err.message[0] != '\0');
    return 0;
}
CEOF

if [ "$FAST_MODE" -eq 1 ]; then
  echo "=== MODALITÀ FAST: saltati i test roundtrip/ittore ==="
  echo "============================================================"
  echo "RIEPILOGO VALGRIND (FAST): $pass passati, $fail falliti"
  [ "$fail" -eq 0 ]
  exit $?
fi

if gcc -Wall -Wextra -pedantic -I"$INCDIR" "$tmpdir/api_check.c" -L"$LIBDIR" -lvlcregex -o "$tmpdir/api_shared"; then
  run_vg "libvlcregex.so (installed shared library)" 1 "$tmpdir/api_shared"
else
  echo "[FAIL] Failed to compile against $LIBDIR/libvlcregex.so"
  fail=$((fail + 1))
fi

if gcc -Wall -Wextra -pedantic -I"$INCDIR" "$tmpdir/api_check.c" "$LIBDIR/libvlcregex.a" -o "$tmpdir/api_static"; then
  run_vg "libvlcregex.a (installed static library)" 1 "$tmpdir/api_static"
else
  echo "[FAIL] Failed to compile against $LIBDIR/libvlcregex.a"
  fail=$((fail + 1))
fi
echo

if [ "$FAST_MODE" -eq 1 ]; then
  if [ -x "./tests/test_diff_pcre2" ]; then
    run_vg "test_diff_pcre2 (VM + fuzzing)" 1 libtool --mode=execute ./tests/test_diff_pcre2
  fi
  echo "============================================================"
  echo "RIEPILOGO VALGRIND (FAST): $pass passati, $fail falliti"
  [ "$fail" -eq 0 ]
  exit $?
fi

echo "=== 1. TEST VALIDI + ROUNDTRIP CON VALGRIND ===" 
for r in "${valid_regexes[@]}"; do
  if run_vg "retoit: $r" 1 "$RETOIT" "$r"; then
    cp "$tmpdir/out.txt" "$tmpdir/full.txt"
    run_vg "ittore (completo): $r" 1 "$ITTORE" "$tmpdir/full.txt" || true

    grep -v '^#' "$tmpdir/full.txt" \
      | sed '/^[[:space:]]*$/d' \
      | sed 's|/\*[^*]*\*/||g' > "$tmpdir/clean.txt"
    run_vg "ittore (pulito): $r" 1 "$ITTORE" "$tmpdir/clean.txt" || true
  fi
done

echo
echo "=== 2. TEST DIRETTI ITTORE (DISAMBIGUAZIONE CIFRE & COMMENTI) ==="
printf '(\n"a"\n)\nseguito da gruppo 1\nseguito da "0"\n' > "$tmpdir/it_digit.txt"
run_vg "ittore backref+digit" 1 "$ITTORE" "$tmpdir/it_digit.txt"
if [ "$(tr -d '[:space:]' < "$tmpdir/out.txt")" != '(a)\g{1}0' ]; then
  echo "[FAIL][OUTPUT ATTESO '(a)\\g{1}0'] ottenuto: $(cat "$tmpdir/out.txt")"
  fail=$((fail + 1))
else
  echo "[OK] output verificato: $(tr -d '[:space:]' < "$tmpdir/out.txt")"
  pass=$((pass + 1))
fi

printf 'uno o più "abc"\n' > "$tmpdir/it_str_quant.txt"
run_vg "ittore stringa multi-char +" 1 "$ITTORE" "$tmpdir/it_str_quant.txt"
if [ "$(tr -d '[:space:]' < "$tmpdir/out.txt")" != '(?:abc)+' ]; then
  echo "[FAIL][OUTPUT ATTESO '(?:abc)+'] ottenuto: $(cat "$tmpdir/out.txt")"
  fail=$((fail + 1))
else
  echo "[OK] output verificato: $(tr -d '[:space:]' < "$tmpdir/out.txt")"
  pass=$((pass + 1))
fi

printf '2 ripetizioni di "ciao" riluttante\n' > "$tmpdir/it_str_quant2.txt"
run_vg "ittore stringa multi-char {2}?" 1 "$ITTORE" "$tmpdir/it_str_quant2.txt"
if [ "$(tr -d '[:space:]' < "$tmpdir/out.txt")" != '(?:ciao){2}?' ]; then
  echo "[FAIL][OUTPUT ATTESO '(?:ciao){2}?'] ottenuto: $(cat "$tmpdir/out.txt")"
  fail=$((fail + 1))
else
  echo "[OK] output verificato: $(tr -d '[:space:]' < "$tmpdir/out.txt")"
  pass=$((pass + 1))
fi

printf 'opzioni "z"\n' > "$tmpdir/bad_flags.txt"
run_vg "ittore opzioni non valide" 0 "$ITTORE" "$tmpdir/bad_flags.txt"

printf '// commento\n# altro\n/* multi\nlinea */\n"a"\nseguito da "b"\n' > "$tmpdir/it_comments.txt"
run_vg "ittore commenti" 1 "$ITTORE" "$tmpdir/it_comments.txt"

printf '99999999999 ripetizioni di "a"\n' > "$tmpdir/bad_num.txt"
run_vg "ittore numero troppo grande" 0 "$ITTORE" "$tmpdir/bad_num.txt"

printf 'gruppo 2\nseguito da (\n"a"\n)\n' > "$tmpdir/bad_fwd.txt"
run_vg "ittore riferimento in avanti inesistente" 0 "$ITTORE" "$tmpdir/bad_fwd.txt"

printf 'gruppo relativo -1\n' > "$tmpdir/bad_rel.txt"
run_vg "ittore riferimento relativo inesistente" 0 "$ITTORE" "$tmpdir/bad_rel.txt"

printf 'controllo backtracking "MARK"\n' > "$tmpdir/bad_mark.txt"
run_vg "ittore MARK senza nome" 0 "$ITTORE" "$tmpdir/bad_mark.txt"

echo
echo "=== 3. STRESS TEST FILE > 4096 BYTE (readLine) ==="
{
  for _ in $(seq 1 200); do
    echo "# riga di commento piuttosto lunga per superare abbondantemente i 4096 byte"
  done
  echo '"a"'
  echo 'seguito da "b"'
} > "$tmpdir/big_ok.txt"
run_vg "ittore file >4KB valido" 1 "$ITTORE" "$tmpdir/big_ok.txt"

{
  for _ in $(seq 1 200); do
    echo "# riga di commento piuttosto lunga per superare abbondantemente i 4096 byte"
  done
  printf 'parola_non_valida_senza_newline'
} > "$tmpdir/big_err.txt"
run_vg "ittore file >4KB con errore senza newline" 0 "$ITTORE" "$tmpdir/big_err.txt"

echo
echo "=== 4. TEST NEGATIVI (GESTIONE ERRORI SENZA LEAK) ==="
invalid_regexes=(
  'a\K+' '\K*' '\K?' '\108' '\1012' '\18' '\1' '\8'
  'a\'
  '('
  '(abc'
  ')'
  '[z-a]'
  '[è-à]'
  'a{5,2}'
  '(a)\2'
  '((a)\3)'
  '\1'
  '\p{Inesistente}'
  '\P{BloccoInesistente}'
  '[:alpha:]'
  '[[:bogus:]]'
  '*'
  '[\x7e-\x20]' '[\u005a-\u0041]' '[\015-\012]' '[\x41-0]'
  '\k<inesistente>' '(?P=inesistente)' '(?z)a'
  '(*INVALID)'
  '\g0' '(a)\g{-2}' '\g{-1}(a)' '\g{+1}' '(a)\g+1' '\2(a)' '\k<n>(?<m>a)' '(?<m>a)\k<m>\k<n>' '(a(?<n>b)\3)'
  '(*MARK)' '(*MARK:)' '(*:)' '(*BOH:x)' '(*SKIP:x' '\3(a)(b)|['
  '\G' '\c' '[\A]' '[\R]' '[\N]' '[\h-a]' '[a-\V]' '\o{}' '\o{8}' '\o{7777777}' '\N{U+110000}' '\p{^}' 'a(?#x' '(?#' 'a{2147483648}' 'a{1,99999999999999999999}' '\99999999999' '(?99999999999)'
  '(a|[z-a])'
  '(?(1)yes|no)|foo(*SKIP)(*F)'
  '(?(2)x)(a)' '(?(zz)a)' '(?(R2)a)(x)' '(?(<R1>)a)(x)' '(?(R&zz)a)(?<yy>b)'
  '(?2)(a)' '(?&zz)(?<yy>a)' '(?-1)(a)' '(?+2)(a)'
  '\g<>' "\g''" '\g<+0>' '\g<-0>' '\g<99999999999>' '\g<zz>' "\g'zz'" '\g<2>(a)'
  '(?<m>b)(?<m>b)' '(?J)(?<m>a)(?-J)(?<m>b)' '(?:(?J)(?<m>a))(?<m>b)' '(?J:(?<m>a))(?<m>b)'
  '(?|(?<a>x)|(?<b>y))' '(?J)(?|(?<a>x)|(?<b>y))' '(?|(a)|(b))\2' '(?|(?<a>x)|(?<a>y)(?<a>z))' '(?|(?<m>a)|(b))(?<m>c)'
  '[\d-a]' '[a-\w]' '[\s-z]' '(?(DEFINE)a|b)' '(?(-1)a)(x)' '(?(+2)a)(x)'
  '\Qab\E\' '\Q\\E\' '\\Qab\'
  'a{65536}' 'a{1,65536}' 'a{65536,}' 'a{,65536}'
  '(?=\K)' '(?!a\K)' '(?<=\K)' '(?<!a\K)' '(?=(a\K))' '(?(?=\K)a|b)'
  '\b+' '\b*' '\b?' '\b{2}' '\B+' '\B*' '\B?' '\B{1,2}' '\<+' '\>*'
  '[\C]'
)

for r in "${invalid_regexes[@]}"; do
  run_vg "retoit invalida: $r" 0 "$RETOIT" "$r" || true
done

printf 'parola_sconosciuta\n' > "$tmpdir/bad1.txt"
run_vg "ittore parola sconosciuta" 0 "$ITTORE" "$tmpdir/bad1.txt"

printf '(\n"a"\n)\nseguito da gruppo 2\n' > "$tmpdir/bad2.txt"
run_vg "ittore gruppo inesistente" 0 "$ITTORE" "$tmpdir/bad2.txt"

printf 'un carattere corrispondente al codice ottale 777\n' > "$tmpdir/bad3.txt"
run_vg "ittore ottale > 377" 0 "$ITTORE" "$tmpdir/bad3.txt"

printf 'un carattere corrispondente al codice ottale 89\n' > "$tmpdir/bad4.txt"
run_vg "ittore ottale con cifre non ottali" 0 "$ITTORE" "$tmpdir/bad4.txt"

printf 'un carattere corrispondente al codice unicode {12345}\n' > "$tmpdir/bad5.txt"
run_vg "ittore unicode > 4 cifre" 0 "$ITTORE" "$tmpdir/bad5.txt"

echo
echo "============================================================"
echo "RIEPILOGO VALGRIND: $pass passati, $fail falliti"
[ "$fail" -eq 0 ]
