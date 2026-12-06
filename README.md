# vlcRegexLibrary

**vlcRegexLibrary** (`libvlcregex`) is a fast, lightweight, and memory-safe C library designed to parse PCRE-like regular expressions into a structured Abstract Syntax Tree (AST), compile them into bytecode, and execute matches on an optimized backtracking Virtual Machine (VM).

Built with **Flex**, **Bison**, and **GNU Autotools / Libtool**, it compiles into both shared (`.so`) and static (`.a`) libraries with zero external runtime dependencies.

## Key Features

* **Rich PCRE-like Syntax Support**: Capturing, non-capturing, atomic, named, and branch-reset groups (`(?|...)`), inline flags (`(?i)`, `(?J)`, etc.), lookarounds, word boundaries (`\b`, `\B`), backreferences, subroutines/recursion, and conditional expressions.
* **Full UTF-8 & Unicode Support**: Native UTF-8 decoding, Unicode general categories, special PCRE2 properties (`\p{Any}`, `\p{Xan}`, `\p{Xps}`, `\p{Xsp}`, `\p{Xuc}`, `\p{Xwd}`, `\p{Lc}`), scripts, blocks (`\p{...}`, `\P{...}`, `\p{^...}`), and normalized codepoint representation (`\x{...}`, `\o{...}`, `\N{U+...}`).
* **Binary-Safe Parsing**: Handles patterns with embedded NUL bytes (`\0`) via explicit length-based input (`vlcregex_parse(pattern, len, ...)`).
* **Arena-Based Memory Management**: Fast allocation and single-call cleanup (`vlcregex_ast_free`), verified with Valgrind for zero memory leaks.
* **Bytecode Compiler & Optimized VM**: Compiles AST nodes into compact bytecode with literal `memchr` prefix fast-skip, trailing required-character quick-reject (preventing quadratic backtracking on `.*x`), 256-bit start-byte bitmaps, character-class deduplication, zero-allocation backtrack frames, specialized repetition opcodes (`CHAR_PLUS`, `CLASS_PLUS`, `ANY_PLUS`, `*_STAR`, `*_REPEAT`), and native VM execution for possessive quantifiers (`*+`, `++`, `?+`, `{m,n}+`), atomic groups (`(?>...)`), fixed-length lookarounds (`(?=...)`, `(?!...)`, `(?<=...)`, `(?<!...)`), backreferences (`\1`, `\g{n}`, `\g{-n}`, `\k<name>`, `(?P=name)`, `\g{name}`), Unicode properties, scripts, and blocks (`\p{...}`, `\P{...}`, `\p{Latin}`, `\p{InCyrillic}`), full non-ASCII case folding (`(?i)`), and recursive subroutines (`(?R)`, `(?1)`, `(?-1)`, `(?&name)`).
* **Structured Error Reporting**: Thread-safe, reentrant scanner and parser returning exact line/column spans and descriptive error messages without writing to `stderr`.

## PCRE2 Compatibility & Extensions

Syntax alignment targets **PCRE2 10.42**.

* **Aligned PCRE2 Behavior**:
  * Accepts empty patterns, unclosed `\Q...\E` literal quoting to end-of-pattern, literal `{` when not forming a valid quantifier, `\C` single code units (outside `[...]`), quantifiable lookarounds, `\K` outside lookarounds, and octal fallback (`\10`–`\777`) when preceding capture groups are fewer.
  * Enforces the `65535` repetition bound limit on `{n,m}`, rejects `\K` inside lookaround assertions, and rejects quantifiers on position assertions (`\b`, `\B`, `^`, `$`, `\A`, `\Z`, `\z`).
* **Library Extensions & Intentional Differences**:
  * `\uHHHH` / `\UHHHH` (e.g. `\u0041`): 4-hex-digit Unicode escape extension (not part of standard PCRE2 syntax; use `\x{0041}` or `\N{U+0041}` for strict PCRE2 compatibility).
  * `\<` and `\>`: GNU/ERE-style word-boundary start/end assertions outside `[...]`.
  * Ambiguous decimal escapes such as `\108` or `\1012` without enough preceding groups are rejected with a diagnostic suggesting `\g{N}` or `\o{...}`.
  * Variable-length lookbehinds (e.g. `(?<=a*)`) are accepted in the AST and left to the execution engine.
  * Subjects are expected to be valid UTF-8 and are not validated up front. A byte sequence that is not valid UTF-8 (invalid, truncated, overlong, surrogate or above U+10FFFF) is never matched by `.`, by a character class or by a Unicode property; ASCII literals around it still match. `start_offset` must fall on a character boundary, otherwise `vlc_vm_exec` returns `VLC_MATCH_ERROR`. PCRE2 in UTF mode instead rejects the whole invalid subject with an error.

## Benchmarks

Comparison between **vlcRegexLibrary** (x86_64 JIT) and **PCRE2 10.42** (`PCRE2_JIT_COMPLETE`) running `test_script/bench_jit` (lower is better; `< 1.00x` means `vlc-JIT` is faster than `PCRE2-JIT`):

| Pattern | Matches | vlc-JIT (ms) | PCRE2-JIT (ms) | Ratio |
| :--- | ---: | ---: | ---: | ---: |
| `[A-Za-z]+` | 753,697 | 27.80 | 33.00 | **0.84x** |
| `\d{4}-\d{2}-\d{2}` | 107,671 | 6.32 | 4.93 | 1.28x |
| `[^ ]+` | 538,356 | 24.63 | 30.43 | **0.81x** |
| `\p{Lu}\p{Ll}+` | 53,754 | 29.45 | 26.62 | 1.11x |
| `\b\w+\b` | 1,615,065 | 90.47 | 74.10 | 1.22x |
| `\w+ing\b` | 53,544 | 8.37 | 23.32 | **0.36x** |
| `[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}` | 107,671 | 20.39 | 23.76 | **0.86x** |
| `(\w+)@(\w+)\.com` | 26,664 | 5.43 | 20.44 | **0.27x** |
| `(?i)error` | 80,854 | 7.76 | 6.02 | 1.29x |

## Directory Structure

* `src/` — Core library source files, Flex lexer, Bison grammar, Unicode tables, and public C headers.
* `examples/` — Sample CLI applications built on top of `libvlcregex`:
  * `retoit` (*Regexp to Italian*): Translates regular expressions into human-readable Italian explanations.
  * `ittore` (*Italian to Regexp*): Reconstructs regular expressions from structured Italian descriptions.
* `tests/` — Unit tests and PCRE2 differential fuzzing suite verifying AST generation, bytecode VM execution, binary inputs, and memory safety.

## Building and Installing

Make sure you have `gcc`, `make`, `autoconf`, `automake`, `libtool`, `flex`, and `bison` installed.

```bash
autoreconf -i
./configure
make -j$(nproc)
make check
sudo make install
sudo ldconfig
```

This installs:
* Shared and static libraries (`libvlcregex.so`, `libvlcregex.a`) into `/usr/local/lib`
* Public headers into `/usr/local/include`. Application code only needs `#include <vlcregex.h>`: it declares the whole API, grouped as high-level API, front-end (parser/compiler), VM and JIT. (`vlc_regex_parser.h`, `vlc_regex_compile.h`, `ast.h`, ... hold the data types and are included by it; `vlc_regex_vm.h` and `vlc_regex_jit.h` are compatibility wrappers.)
* Example binaries (`retoit`, `ittore`) into `/usr/local/bin`

## Quick Start (C API)

### 1. High-Level Compile & Match (`vlcregex.h`)

```c
#include <stdio.h>
#include <string.h>
#include <vlcregex.h>

int main(void)
{
    const char *pattern = "([a-z]+)-(\\d+)";
    const char *subject = "Order id: item-42!";
    RegexError err;
    size_t ovector[6] = {(size_t)-1, (size_t)-1, (size_t)-1, (size_t)-1, (size_t)-1, (size_t)-1};

    vlcregex_t *re = vlcregex_compile(pattern, strlen(pattern), &err);
    if (!re) {
        fprintf(stderr, "Compile error at col %d:%d: %s\n",
                err.firstColumn, err.lastColumn, err.message);
        return 1;
    }

    if (vlcregex_exec(re, subject, strlen(subject), 0, ovector, 6) == VLC_MATCH_OK) {
        printf("Full match [%zu..%zu]: %.*s\n",
               ovector[0], ovector[1], (int)(ovector[1] - ovector[0]), subject + ovector[0]);
        printf("Group 1: %.*s, Group 2: %.*s\n",
               (int)(ovector[3] - ovector[2]), subject + ovector[2],
               (int)(ovector[5] - ovector[4]), subject + ovector[4]);
    }

    vlcregex_free(re);
    return 0;
}
```

### 2. AST Inspection (`vlcregex.h`)

```c
#include <stdio.h>
#include <string.h>
#include <vlcregex.h>

int main(void)
{
    const char *pattern = "^(?<year>\\d{4})-(?:\\d{2})-\\k<year>$";
    RegexAstResult res;
    RegexError err;

    if (!vlcregex_parse(pattern, strlen(pattern), &res, &err)) {
        fprintf(stderr, "Parse error at col %d:%d: %s\n",
                err.firstColumn, err.lastColumn, err.message);
        return 1;
    }

    printf("Parsed successfully! Total groups: %d, Named groups: %d\n",
           res.groupCount, res.namedGroupCount);

    vlcregex_ast_free(&res);
    return 0;
}
```

Compile your program linking against `-lvlcregex`:

```bash
gcc example.c -lvlcregex -o example
```

## TODO

Possible improvements, in order of importance.

1. **Capture-group edge cases.** In a few very unusual patterns (nested quantified groups combined with backreferences to the group itself) a capture group can be reported as set where PCRE2 leaves it unset, or with a different span. The overall match is unaffected. Differential testing against PCRE2 found these only in randomly generated patterns; they still need to be minimized and fixed.
2. **Step limit.** Patterns with exponential backtracking stop with an error once the VM step limit is reached. A configurable limit (and a dedicated error code) in the API would let applications choose their own trade-off.
3. **JIT coverage.** The x86_64 JIT handles literals, classes (including Unicode ranges), alternation, quantifiers, anchors, word boundaries and up to 7 capture groups. Backreferences, lookarounds, Unicode properties (`\p{..}` inside classes), recursion, conditionals and verbs fall back to the VM automatically.
4. **Other architectures.** The JIT is x86_64 only; other platforms use the VM.
5. **Wider differential testing.** Extend the random pattern generator with recursion, conditionals, backtracking verbs, `\p{Script}`, `\X` and branch reset groups, and run the tests under ASan/UBSan in addition to Valgrind.
6. **Installation layout.** Install the headers into a `vlcregex/` subdirectory of the include path (the type headers have generic names such as `ast.h` and `arena.h`) and add a `pkg-config` file.
7. **Documentation.** A reference manual for the API (`vlcregex_find_all`, `vlcregex_replace`, flags, return codes, UTF-8 behavior on invalid subjects).

## License

This project is licensed under the **GNU General Public License v3.0** — see the [LICENSE](LICENSE) file for details.
