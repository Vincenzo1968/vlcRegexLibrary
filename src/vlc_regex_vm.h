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

#ifndef VLC_REGEX_VM_H
#define VLC_REGEX_VM_H

#include <stddef.h>
#include <stdint.h>

#include "vlc_regex_compile.h"
#include "vlc_regex_parser.h"

/* --- Compile and execution option flags --- */
typedef enum {
    VLCREGEX_NONE      = 0,
    VLCREGEX_CASELESS  = 1u << 0, /* case-insensitive matching ((?i)) */
    VLCREGEX_MULTILINE = 1u << 1, /* ^ and $ match around newlines ((?m)) */
    VLCREGEX_DOTALL    = 1u << 2, /* . matches newlines too ((?s)) */
    VLCREGEX_ANCHORED  = 1u << 3, /* match only at start_offset */
    VLCREGEX_NOTEMPTY  = 1u << 4  /* reject zero-length matches */
} vlcregex_flags_t;

/* --- High-level simplified API wrapper --- */
typedef struct vlcregex vlcregex_t;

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

char *vlcregex_replace(const vlcregex_t *re,
                       const char *subject,
                       size_t subject_len,
                       const char *replacement,
                       size_t replacement_len,
                       uint32_t exec_flags,
                       bool replace_all,
                       size_t *out_len);

int vlcregex_capture_count(const vlcregex_t *re);

void vlcregex_free(vlcregex_t *re);

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VLC_MATCH_NOMATCH = 0,
    VLC_MATCH_OK = 1,
    VLC_MATCH_ERROR = -1
} vlc_match_status_t;

// Executes the bytecode (or the AST fallback if needs_ast_fallback is enabled).
// subject: input buffer (not necessarily null-terminated, provided subject_len is accurate).
// start_offset: initial search offset within [0, subject_len].
// ovector: array of size ovector_size (containing [start, end] pairs; -1 if not captured).
// Returns VLC_MATCH_OK (>= 1), VLC_MATCH_NOMATCH (0), or VLC_MATCH_ERROR (< 0).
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

#ifdef __cplusplus
}
#endif

#endif // VLC_REGEX_VM_H
