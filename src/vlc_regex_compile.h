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

#ifndef VLC_REGEX_COMPILE_H
#define VLC_REGEX_COMPILE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "ast.h"
#include "vlc_regex_parser.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VLC_MAX_LITERAL_PREFIX 32
#define VLC_MAX_MARKS 256
#define VLC_MAX_CLASS_RANGES 64
#define VLC_MAX_CLASS_PROPS 16
#define VLC_MAX_BT_MARKS 64
#define VLC_MAX_CALL_DEPTH 64

typedef enum {
    VLC_OP_NOP = 0,
    VLC_OP_CHAR,
    VLC_OP_ANY,
    VLC_OP_CLASS,
    VLC_OP_CHAR_PLUS,
    VLC_OP_CLASS_PLUS,
    VLC_OP_ANY_PLUS,
    VLC_OP_CHAR_STAR,
    VLC_OP_CLASS_STAR,
    VLC_OP_ANY_STAR,
    VLC_OP_CHAR_REPEAT,
    VLC_OP_CLASS_REPEAT,
    VLC_OP_JUMP,
    VLC_OP_SPLIT,
    VLC_OP_SAVE,
    VLC_OP_ANCHOR_BOL,
    VLC_OP_ANCHOR_EOL,
    VLC_OP_ANCHOR_BOS,    /* ^ e \A: solo inizio subject */
    VLC_OP_ANCHOR_EOS,    /* \z: solo fine subject */
    VLC_OP_ANCHOR_EOS_NL, /* $ e \Z: fine subject o prima del \n finale */
    VLC_OP_SAVE_END,      /* slot = 2g+1, class_id = registro mark: chiude il gruppo g (inizio = mark, fine = sp) */
    VLC_OP_MARK,          /* slot = registro: memorizza sp all'inizio di un'iterazione */
    VLC_OP_LOOP_BACK,     /* target = inizio ciclo; esce se l'iterazione non ha consumato nulla */
    VLC_OP_WORD_BOUNDARY, /* \b (ch='b') or \B (ch='B'): zero-width word boundary */
    VLC_OP_BT_SAVE,
    VLC_OP_BT_CUT,
    VLC_OP_LOOK_START,
    VLC_OP_LOOK_END,
    VLC_OP_LOOKBEHIND,
    VLC_OP_BACKREF,
    VLC_OP_NAMED_BACKREF,
    VLC_OP_UTF8_CHAR,
    VLC_OP_UPROP,
    VLC_OP_CALL,
    VLC_OP_RETURN,
    VLC_OP_COND_CHECK,
    VLC_OP_NEWLINE_SEQ,
    VLC_OP_CODE_UNIT,
    VLC_OP_GRAPHEME,
    VLC_OP_VERB,
    VLC_OP_MATCH
} vlc_op_t;

/* Character class over Unicode code points (the VM works on UTF-8 subjects):
 * - bits: members below U+0080 (bit n = code point n);
 * - ranges: nranges inclusive [lo,hi] pairs of code points >= U+0080;
 * - negated: complements the membership test (valid characters only). */
typedef struct {
    uint32_t bits[8];
    bool negated;
    const uint32_t *ranges;
    uint32_t nranges;
    int uprops[VLC_MAX_CLASS_PROPS];
    uint32_t nuprops;
    bool has_ci_ranges;
    /* Lookup by first byte: 1 = ASCII member, 0 = ASCII non-member,
     * 2 = byte >= 0x80 (multi-byte character: ranges must be consulted). */
    uint8_t tab[256];
    uint8_t ci_tab[256];
} vlc_char_class_t;

typedef struct {
    vlc_op_t op;
    int32_t target;
    uint32_t slot;
    uint32_t class_id;
    uint8_t ch;
    uint8_t flags;   /* bit 0: case-insensitive instruction */
} vlc_insn_t;

typedef struct {
    AstArena *arena;
    const nodeType *ast_root;

    vlc_insn_t *code;
    size_t code_len;
    size_t code_cap;

    vlc_char_class_t *classes;
    size_t classes_len;
    size_t classes_cap;

    uint8_t literal_prefix[VLC_MAX_LITERAL_PREFIX];
    size_t literal_prefix_len;
    bool has_literal_prefix;
    bool is_pure_literal;
    uint8_t start_bitmap[32];
    bool has_start_bitmap;
    bool anchored_bol;
    bool starts_bos;         /* first instruction is ANCHOR_BOS: a match can only start at subject offset 0 */
    bool has_lead_plus_skip;
    bool has_kappa;
    bool case_insensitive;   /* compile-time state: (?i) in effect */
    uint8_t flags_sm;        /* compile-time state: bit0 = (?s) dotall, bit1 = (?m) multiline */
    bool has_ci;             /* any instruction has flags & 1 (post-pass) */
    uint8_t required_char;
    bool has_required_char;
    uint8_t fixed_off_char;
    uint8_t fixed_off_pos;
    bool has_fixed_off;
    uint8_t literal_suffix[32];
    uint8_t literal_suffix_len;

    uint32_t capture_count;
    uint32_t mark_count;
    uint32_t bt_mark_count;
    const RegexNamedGroup *named_groups;
    int named_group_count;
    int32_t *group_entry;
    bool needs_ast_fallback;
    uint32_t initial_flags;
    bool compile_error;
    void *jit;
} vlc_bytecode_prog_t;

vlc_bytecode_prog_t *vlc_regex_compile_ast(AstArena *arena,
                                           const nodeType *ast_root,
                                           uint32_t capture_count);

vlc_bytecode_prog_t *vlc_regex_compile_ast_ex(AstArena *arena,
                                              const nodeType *ast_root,
                                              uint32_t capture_count,
                                              const RegexNamedGroup *named_groups,
                                              int named_group_count);

vlc_bytecode_prog_t *vlc_regex_compile_ast_flags(AstArena *arena, const nodeType *ast_root, uint32_t capture_count, const RegexNamedGroup *named_groups, int named_group_count, uint32_t initial_flags);

void vlc_bytecode_dump(const vlc_bytecode_prog_t *prog);

#ifdef __cplusplus
}
#endif

#endif // VLC_REGEX_COMPILE_H
