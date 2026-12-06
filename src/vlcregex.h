/*
   Copyright (C) 2013-2026 Vincenzo Lo Cicero
   Author: Vincenzo Lo Cicero.
   e-mail: vincenzolocicero68@gmail.com

   This file is part of vlcRegexLibrary.

   vlcRegexLibrary is free software: you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation, either version 3 of the License, or
   (at your option) any later version.

   vlcRegexLibrary is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with vlcRegexLibrary.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef VLCREGEX_H
#define VLCREGEX_H

/*
 * vlcRegexLibrary - single public header.
 *
 * Include only this file:   #include <vlcregex/vlcregex.h>
 *
 *   1. High-level API   compile a pattern, match, find_all, replace
 *   2. Front-end        parser (pattern -> AST) and bytecode compiler
 *   3. VM               backtracking virtual machine on the compiled bytecode
 *   4. JIT              x86_64 native code generator (used automatically by
 *                       the high-level API when available)
 *
 * Types (AST, bytecode program, RegexError, ...) are defined in ast.h,
 * vlc_regex_parser.h and vlc_regex_compile.h, which this header includes.
 * Subjects are UTF-8; offsets and the ovector are in bytes.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "ast.h"
#include "vlc_regex_parser.h"
#include "vlc_regex_compile.h"

/* ---- internal portability helpers (used by the JIT and the VM) ---- */

/* The JIT is available on x86_64 with GCC or Clang (Linux, macOS, BSD, MinGW). */
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#define VLC_JIT_SUPPORTED 1
#endif

#if defined(_WIN32)
#define VLC_HIDDEN
#if defined(VLC_JIT_SUPPORTED)
/* The generated machine code follows the System V AMD64 calling convention: on
 * Windows the entry point and every C helper it calls are declared sysv_abi,
 * so the compiler converts at the boundary and the code generator is shared. */
#define VLC_JIT_ABI __attribute__((sysv_abi))
#endif
#else
#define VLC_HIDDEN __attribute__((visibility("hidden")))
#endif
#ifndef VLC_JIT_ABI
#define VLC_JIT_ABI
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ======================================================================
 * 1. HIGH-LEVEL API
 * ====================================================================== */

/* Compile and execution option flags */
typedef enum {
    VLCREGEX_NONE      = 0,
    VLCREGEX_CASELESS  = 1u << 0, /* case-insensitive matching ((?i)) */
    VLCREGEX_MULTILINE = 1u << 1, /* ^ and $ match around newlines ((?m)) */
    VLCREGEX_DOTALL    = 1u << 2, /* . matches newlines too ((?s)) */
    VLCREGEX_ANCHORED  = 1u << 3, /* match only at start_offset */
    VLCREGEX_NOTEMPTY  = 1u << 4  /* reject zero-length matches */
} vlcregex_flags_t;

/* Default maximum number of VM steps before aborting with VLC_MATCH_STEP_LIMIT.
 * Pass 0 to vlcregex_set_step_limit() to disable the limit. */
#define VLCREGEX_DEFAULT_STEP_LIMIT 10000000ULL

/* Return codes of the exec functions */
typedef enum {
    VLC_MATCH_NOMATCH = 0,
    VLC_MATCH_OK = 1,
    VLC_MATCH_ERROR = -1,
    VLC_MATCH_STEP_LIMIT = -2
} vlc_match_status_t;

typedef struct vlcregex vlcregex_t;

/* Callback of vlcregex_find_all: return non-zero to stop. */
typedef int (*vlcregex_match_cb)(const size_t *ovector,
                                 size_t ovector_size,
                                 void *user_data);

vlcregex_t *vlcregex_compile(const char *pattern,
                             size_t pattern_len,
                             RegexError *out_err);

vlcregex_t *vlcregex_compile_opts(const char *pattern,
                                  size_t pattern_len,
                                  uint32_t compile_flags,
                                  RegexError *out_err);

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

int vlcregex_find_all(const vlcregex_t *re,
                      const char *subject,
                      size_t subject_len,
                      size_t start_offset,
                      uint32_t exec_flags,
                      vlcregex_match_cb cb,
                      void *user_data);

char *vlcregex_replace(const vlcregex_t *re,
                       const char *subject,
                       size_t subject_len,
                       const char *replacement,
                       size_t replacement_len,
                       uint32_t exec_flags,
                       bool replace_all,
                       size_t *out_len);

void vlcregex_set_step_limit(vlcregex_t *re, uint64_t max_steps);

uint64_t vlcregex_get_step_limit(const vlcregex_t *re);

int vlcregex_capture_count(const vlcregex_t *re);

void vlcregex_free(vlcregex_t *re);

/* ======================================================================
 * 2. FRONT-END: parser (pattern -> AST) and bytecode compiler
 * ====================================================================== */

/* Parses a pattern into an AST. Returns non-zero on success. */
int  vlcregex_parse(const char *pattern, size_t len,
                    RegexAstResult *outResult, RegexError *outError);
void vlcregex_ast_free(RegexAstResult *result);

vlc_bytecode_prog_t *vlc_regex_compile_ast(AstArena *arena,
                                           const nodeType *ast_root,
                                           uint32_t capture_count);

vlc_bytecode_prog_t *vlc_regex_compile_ast_ex(AstArena *arena,
                                              const nodeType *ast_root,
                                              uint32_t capture_count,
                                              const RegexNamedGroup *named_groups,
                                              int named_group_count);

vlc_bytecode_prog_t *vlc_regex_compile_ast_flags(AstArena *arena,
                                                 const nodeType *ast_root,
                                                 uint32_t capture_count,
                                                 const RegexNamedGroup *named_groups,
                                                 int named_group_count,
                                                 uint32_t initial_flags);

void vlc_bytecode_dump(const vlc_bytecode_prog_t *prog);

/* ======================================================================
 * 3. VM
 * ====================================================================== */

/* Executes the bytecode (or the AST fallback if needs_ast_fallback is set).
 * subject: input buffer (not necessarily NUL-terminated).
 * start_offset: initial search offset within [0, subject_len].
 * ovector: ovector_size entries ([start, end] pairs; (size_t)-1 if unset).
 * Returns VLC_MATCH_OK, VLC_MATCH_NOMATCH or VLC_MATCH_ERROR. */
int vlc_vm_exec(const vlc_bytecode_prog_t *prog,
                const uint8_t *subject,
                size_t subject_len,
                size_t start_offset,
                size_t *ovector,
                size_t ovector_size);

int vlc_vm_exec_opts(const vlc_bytecode_prog_t *prog,
                     const uint8_t *subject,
                     size_t subject_len,
                     size_t start_offset,
                     uint32_t exec_flags,
                     size_t *ovector,
                     size_t ovector_size);

/* ======================================================================
 * 4. JIT (x86_64)
 * ====================================================================== */

typedef struct {
    uint8_t *code;
    size_t map_size;
    void *fn;
    uint8_t bm_tab[256];
    bool use_bm;
} vlc_jit_prog_t;

/* Returns NULL when the program cannot be compiled: use the VM instead. */
vlc_jit_prog_t *vlc_jit_compile(const vlc_bytecode_prog_t *prog);

/* Returns VLC_MATCH_OK / VLC_MATCH_NOMATCH, or a negative value when the
 * JIT code gives up (the caller must then run the VM). */
int vlc_jit_exec(const vlc_jit_prog_t *jit,
                 const vlc_bytecode_prog_t *prog,
                 const uint8_t *subject,
                 size_t subject_len,
                 size_t init_sp,
                 bool search_mode,
                 size_t *ovector,
                 size_t ovector_size);

void vlc_jit_free(vlc_jit_prog_t *jit);

#ifdef __cplusplus
}
#endif

#endif /* VLCREGEX_H */
