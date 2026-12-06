# vlcRegexLibrary C API Reference

Include the single public header in your application:

```c
#include <vlcregex/vlcregex.h>
```

Compile and link using `pkg-config`:

```bash
gcc app.c \$(pkg-config --cflags --libs vlcregex) -o app
```

---

## 1. Constants, Flags, and Return Codes

### Option Flags (`vlcregex_flags_t`)

Option flags can be combined with bitwise OR (`|`) and passed to `vlcregex_compile_opts()`, `vlcregex_exec_opts()`, `vlcregex_find_all()`, or `vlcregex_replace()`:

| Flag | Value | Description |
| :--- | :--- | :--- |
| `VLCREGEX_NONE` | `0` | Default matching behavior. |
| `VLCREGEX_CASELESS` | `1u << 0` | Case-insensitive matching (equivalent to `(?i)`). |
| `VLCREGEX_MULTILINE` | `1u << 1` | `^` and `$` match at line boundaries around `\n` (equivalent to `(?m)`). |
| `VLCREGEX_DOTALL` | `1u << 2` | `.` matches newline characters `\n` as well (equivalent to `(?s)`). |
| `VLCREGEX_ANCHORED` | `1u << 3` | Match only at `start_offset`; do not advance the search position on failure. |
| `VLCREGEX_NOTEMPTY` | `1u << 4` | Reject zero-length matches; backtrack to find a non-empty alternative if available. |

### Return Codes (`vlc_match_status_t`)

| Code | Value | Meaning |
| :--- | ---: | :--- |
| `VLC_MATCH_OK` | `1` | A match was found and written to `ovector`. |
| `VLC_MATCH_NOMATCH` | `0` | No match was found in the subject. |
| `VLC_MATCH_ERROR` | `-1` | Invalid arguments (`NULL` pointers, `start_offset > subject_len`, `start_offset` inside a multi-byte UTF-8 sequence) or internal allocation failure. |
| `VLC_MATCH_STEP_LIMIT` | `-2` | Execution aborted because the VM step limit was exceeded (e.g., catastrophic backtracking). |

> **Note:** Both `VLC_MATCH_ERROR` and `VLC_MATCH_STEP_LIMIT` are negative (`< 0`).

### Step Limit Constant

* `VLCREGEX_DEFAULT_STEP_LIMIT` (`10000000ULL`): Default maximum number of VM steps executed during a single match call before aborting with `VLC_MATCH_STEP_LIMIT`.

---

## 2. High-Level Compilation & Execution API

### `vlcregex_compile` / `vlcregex_compile_opts`

```c
vlcregex_t *vlcregex_compile(const char *pattern,
                             size_t pattern_len,
                             RegexError *out_err);

vlcregex_t *vlcregex_compile_opts(const char *pattern,
                                  size_t pattern_len,
                                  uint32_t compile_flags,
                                  RegexError *out_err);
```

Parses `pattern` (of explicit byte length `pattern_len`, allowing embedded NUL bytes `\0`), compiles it into bytecode, and builds an x86_64 JIT program when supported.

* **Parameters**:
  * `pattern`: Pointer to the pattern bytes (must not be `NULL`).
  * `pattern_len`: Byte length of `pattern`.
  * `compile_flags`: Bitwise OR of `vlcregex_flags_t` (`VLCREGEX_NONE`, `VLCREGEX_CASELESS`, `VLCREGEX_MULTILINE`, `VLCREGEX_DOTALL`).
  * `out_err`: Optional pointer to a `RegexError` struct populated on failure (`hasError`, `line`, `firstColumn`, `lastColumn`, `message`).
* **Returns**: Heap-allocated `vlcregex_t *` handle on success (release with `vlcregex_free()`), or `NULL` on syntax/compilation error.

---

### `vlcregex_exec` / `vlcregex_exec_opts`

```c
int vlcregex_exec(const vlcregex_t *re,
                  const char *subject,
                  size_t subject_len,
                  size_t start_offset,
                  size_t *ovector,
                  size_t ovector_size);

int vlcregex_exec_opts(const vlcregex_t *re,
                       const char *subject,
                       size_t subject_len,
                       size_t start_offset,
                       uint32_t exec_flags,
                       size_t *ovector,
                       size_t ovector_size);
```

Searches `subject` starting at byte offset `start_offset` for the first match.

* **Parameters**:
  * `re`: Compiled regex handle.
  * `subject`: Input buffer (need not be NUL-terminated; may be `NULL` only if `subject_len == 0`).
  * `subject_len`: Byte length of `subject`.
  * `start_offset`: Starting byte offset (`0 <= start_offset <= subject_len`). Must lie on a valid UTF-8 character boundary.
  * `exec_flags`: Bitwise OR of execution flags (`VLCREGEX_ANCHORED`, `VLCREGEX_NOTEMPTY`).
  * `ovector`: Output array of byte offsets storing `[start, end)` pairs: `ovector[0..1]` is the full match, `ovector[2g..2g+1]` is capture group `g`. Unset groups receive `(size_t)-1`. May be `NULL` if `ovector_size == 0`.
  * `ovector_size`: Number of `size_t` elements in `ovector`.
* **Returns**: `VLC_MATCH_OK`, `VLC_MATCH_NOMATCH`, `VLC_MATCH_ERROR`, or `VLC_MATCH_STEP_LIMIT`.

---

### `vlcregex_find_all`

```c
typedef int (*vlcregex_match_cb)(const size_t *ovector,
                                 size_t ovector_size,
                                 void *user_data);

int vlcregex_find_all(const vlcregex_t *re,
                      const char *subject,
                      size_t subject_len,
                      size_t start_offset,
                      uint32_t exec_flags,
                      vlcregex_match_cb cb,
                      void *user_data);
```

Iterates over all non-overlapping matches in `subject` starting from `start_offset`, invoking `cb` for each match.

* **Zero-length match handling**: When a match has zero length (`ovector[0] == ovector[1]`), the next iteration retries at the same position with `VLCREGEX_NOTEMPTY | VLCREGEX_ANCHORED`; if that fails, it advances by one UTF-8 code point before resuming normal search.
* **Callback**: If `cb` is non-`NULL` and returns a non-zero integer, iteration stops early and `vlcregex_find_all()` returns the number of matches found so far.
* **Returns**: Total number of matches found (`>= 0`), or a negative `vlc_match_status_t` code (`VLC_MATCH_ERROR` or `VLC_MATCH_STEP_LIMIT`) on failure.

---

### `vlcregex_replace`

```c
char *vlcregex_replace(const vlcregex_t *re,
                       const char *subject,
                       size_t subject_len,
                       const char *replacement,
                       size_t replacement_len,
                       uint32_t exec_flags,
                       bool replace_all,
                       size_t *out_len);
```

Builds a newly allocated NUL-terminated string where the first match (if `replace_all == false`) or all non-overlapping matches (if `replace_all == true`) are replaced by `replacement`.

* **Replacement template syntax**:
  * `$$`: Literal `$`
  * `$&` or `$0`: Entire matched substring
  * `$1` .. `$99`: Capture group by number (if unset or out of range, expands to empty string)
  * `\1` .. `\9`: Capture group `1`–`9` (backreference shorthand)
  * `${1}` or `$<1>`: Explicit numbered capture group
  * `${name}` or `$<name>`: Named capture group (resolves to the most recently participating group with that name)
* **Parameters**:
  * `out_len`: Optional pointer receiving the byte length of the returned string (excluding the trailing NUL).
* **Returns**: Heap-allocated NUL-terminated string (caller must `free()`), or `NULL` on error (`VLC_MATCH_ERROR`, `VLC_MATCH_STEP_LIMIT`, or out-of-memory).

---

### `vlcregex_set_step_limit` / `vlcregex_get_step_limit`

```c
void vlcregex_set_step_limit(vlcregex_t *re, uint64_t max_steps);
uint64_t vlcregex_get_step_limit(const vlcregex_t *re);
```

Configures or queries the maximum number of VM execution steps permitted per match operation on `re`.

* Passing `0` disables the step limit (unlimited steps).
* Any non-zero value `N` caps execution at `N` steps, returning `VLC_MATCH_STEP_LIMIT` (`-2`) if exceeded.

---

### `vlcregex_capture_count` / `vlcregex_free`

```c
int vlcregex_capture_count(const vlcregex_t *re);
void vlcregex_free(vlcregex_t *re);
```

* `vlcregex_capture_count()` returns the highest capture group number (`>= 0`), or `-1` if `re == NULL`.
* `vlcregex_free()` frees the JIT code buffer, AST arena, bytecode program, and `vlcregex_t` handle. Safe to call with `NULL`.

---

## 3. UTF-8 Behavior on Invalid Subjects

Subjects are treated as UTF-8 byte streams without performing an upfront full-buffer validation pass:

1. **Boundary check on `start_offset`**: If `start_offset < subject_len` and `subject[start_offset]` is a UTF-8 continuation byte (`0x80`–`0xBF`), execution immediately returns `VLC_MATCH_ERROR`.
2. **Invalid UTF-8 sequences during matching**: Any malformed, truncated, overlong, surrogate (`U+D800`–`U+DFFF`), or out-of-range (`> U+10FFFF`) byte sequence is **never** matched by `.` (`VLC_OP_ANY`), character classes (`[a-z]`, `[^a]`, `\d`, `\w`, `\s`, `\p{...}`), Unicode properties (`\p{...}`), or grapheme clusters (`\X`).
3. **ASCII & raw byte constructs around invalid bytes**:
   * Exact ASCII literals (e.g., `"foo"`) still match valid ASCII bytes adjacent to malformed sequences.
   * `\C` (`VLC_OP_CODE_UNIT`) consumes a single raw byte regardless of UTF-8 validity.
   * During unanchored search scans, invalid leading bytes that fail to match are skipped byte-by-byte so valid UTF-8 characters later in the buffer can still match.
