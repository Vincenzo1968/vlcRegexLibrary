# vlcRegexLibrary

**vlcRegexLibrary** (`libvlcregex`) is a fast, lightweight, and memory-safe C library designed to parse PCRE-like regular expressions into a structured Abstract Syntax Tree (AST).

Built with **Flex**, **Bison**, and **GNU Autotools / Libtool**, it compiles into both shared (`.so`) and static (`.a`) libraries with zero external runtime dependencies.

## Key Features

* **Rich PCRE-like Syntax Support**: Capturing, non-capturing, atomic, named, and branch-reset groups (`(?|...)`), inline flags (`(?i)`, `(?J)`, etc.), lookarounds, backreferences, subroutines/recursion, and conditional expressions.
* **Full UTF-8 & Unicode Support**: Native UTF-8 decoding, Unicode general categories, scripts, blocks (`\p{...}`, `\P{...}`), and normalized codepoint representation (`\x{...}`, `\o{...}`, `\N{U+...}`).
* **Binary-Safe Parsing**: Handles patterns with embedded NUL bytes (`\0`) via explicit length-based input (`vlcregex_parse(pattern, len, ...)`).
* **Arena-Based Memory Management**: Fast allocation and single-call cleanup (`vlcregex_ast_free`), verified with Valgrind for zero memory leaks.
* **Structured Error Reporting**: Thread-safe, reentrant scanner and parser returning exact line/column spans and descriptive error messages without writing to `stderr`.

## Directory Structure

* `src/` — Core library source files, Flex lexer, Bison grammar, Unicode tables, and public C headers.
* `examples/` — Sample CLI applications built on top of `libvlcregex`:
  * `retoit` (*Regexp to Italian*): Translates regular expressions into human-readable Italian explanations.
  * `ittore` (*Italian to Regexp*): Reconstructs regular expressions from structured Italian descriptions.
* `tests/` — Unit tests verifying AST generation, binary inputs, and memory safety.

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
* Public headers (`vlc_regex_parser.h`, `ast.h`, `unicode_tables.h`) into `/usr/local/include`
* Example binaries (`retoit`, `ittore`) into `/usr/local/bin`

## Quick Start (C API)

```c
#include <stdio.h>
#include <string.h>
#include <vlc_regex_parser.h>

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

## License

This project is licensed under the **GNU General Public License v3.0** — see the [LICENSE](LICENSE) file for details.
