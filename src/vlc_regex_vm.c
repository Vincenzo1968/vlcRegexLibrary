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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#include "vlcregex.h"


static bool class_matches_byte(const vlc_char_class_t *cls, uint8_t b);

/* ASCII-only case folding (the VM does not apply Unicode case folding). */
static inline bool ci_char_eq(uint8_t a, uint8_t b, bool ci) {
    if (a == b) return true;
    if (!ci) return false;
    uint8_t la = (uint8_t)(a | 0x20u);
    return la == (uint8_t)(b | 0x20u) && la >= 'a' && la <= 'z';
}

/* c < 0x80 */
static inline bool ci_class_match(const vlc_char_class_t *cc, uint8_t c, bool ci) {
    if (!ci) return class_matches_byte(cc, c);
    /* membership of the letter in either case, then apply the negation once */
    const uint8_t *raw = (const uint8_t *)cc->bits;
    bool in = ((raw[c >> 3] >> (c & 7u)) & 1u) != 0;
    uint8_t l = (uint8_t)(c | 0x20u);
    if (!in && l >= 'a' && l <= 'z') { uint8_t o = (uint8_t)(c ^ 0x20u); in = ((raw[o >> 3] >> (o & 7u)) & 1u) != 0; }
    return cc->negated ? !in : in;
}

/* Decodes the UTF-8 character at s[sp] (sp < len). Returns its length in bytes,
 * or 0 if the sequence is invalid, truncated, overlong, a surrogate or > U+10FFFF. */
static inline size_t utf8_decode(const uint8_t *s, size_t len, size_t sp, uint32_t *cp) {
    uint8_t b = s[sp];
    size_t n; uint32_t c, min;
    if (b < 0x80u) { *cp = b; return 1; }
    if (b >= 0xC2u && b <= 0xDFu) { n = 2; c = b & 0x1Fu; min = 0x80u; }
    else if ((b & 0xF0u) == 0xE0u) { n = 3; c = b & 0x0Fu; min = 0x800u; }
    else if (b >= 0xF0u && b <= 0xF4u) { n = 4; c = b & 0x07u; min = 0x10000u; }
    else return 0;
    if (len - sp < n) return 0;
    for (size_t i = 1; i < n; i++) {
        uint8_t x = s[sp + i];
        if ((x & 0xC0u) != 0x80u) return 0;
        c = (c << 6) | (x & 0x3Fu);
    }
    if (c < min || c > 0x10FFFFu || (c >= 0xD800u && c <= 0xDFFFu)) return 0;
    *cp = c;
    return n;
}

/* One character matched by the class at s[sp] (sp < len): length in bytes, or 0. */
static inline size_t class_step(const vlc_char_class_t *cc, const uint8_t *s, size_t len, size_t sp, bool ci) {
    uint8_t b = s[sp];
    if (b < 0x80u) return ci ? (ci_class_match(cc, b, true) ? 1 : 0) : cc->tab[b];
    uint32_t cp;
    size_t n = utf8_decode(s, len, sp, &cp);
    if (n == 0) return 0;
    bool in = false;
    for (uint32_t i = 0; i < cc->nranges; i++) {
        if (cp >= cc->ranges[2 * i] && cp <= cc->ranges[2 * i + 1]) { in = true; break; }
    }
    if (!in) {
        for (uint32_t i = 0; i < cc->nuprops; i++) {
            if (unicode_prop_match(cc->uprops[i], cp)) { in = true; break; }
        }
    }
    if (!in && ci) {
        uint32_t fcp = unicode_case_fold(cp);
        if (fcp != cp) {
            if (fcp < 0x80u) in = (((cc->bits[fcp >> 5] >> (fcp & 31u)) & 1u) != 0);
            else {
                for (uint32_t i = 0; i < cc->nranges; i++) {
                    if (fcp >= cc->ranges[2 * i] && fcp <= cc->ranges[2 * i + 1]) { in = true; break; }
                }
                for (uint32_t i = 0; !in && i < cc->nuprops; i++) {
                    if (unicode_prop_match(cc->uprops[i], fcp)) in = true;
                }
            }
        }
    }
    return (in != cc->negated) ? n : 0;
}

size_t vlc_class_step_utf8(const vlc_char_class_t *cc, const uint8_t *s, size_t len, size_t sp, bool ci) {
    return class_step(cc, s, len, sp, ci);
}

/* One character matched by '.' (anything but \n) at s[sp]: length in bytes, or 0. */
static inline size_t any_step(const uint8_t *s, size_t len, size_t sp, bool dotall) {
    uint8_t b = s[sp];
    if (b < 0x80u) return (b == (uint8_t)'\n' && !dotall) ? 0 : 1;
    uint32_t cp;
    return utf8_decode(s, len, sp, &cp);
}

/* Word character for \b/\B: ASCII definition (same as PCRE2 default). */
static inline bool is_word_char(uint8_t c) {
    return c == '_' || (c >= '0' && c <= '9') ||
           (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

typedef struct {
    size_t ret_pc;
    uint32_t gid;
    size_t *saved_slots;
} vlc_call_frame_t;

typedef struct
{
    size_t pc;
    size_t sp;
    size_t *saved_slots;
    vlc_call_frame_t *saved_calls;
    uint32_t call_depth;
    uint32_t restore;
    size_t range_min;
    bool snap_heap;
} vlc_bt_frame_t;

static void free_call_frames(vlc_call_frame_t *cf, uint32_t depth) {
    if (!cf) return;
    for (uint32_t i = 0; i < depth; i++) free(cf[i].saved_slots);
    free(cf);
}

static vlc_call_frame_t *clone_call_frames(const vlc_call_frame_t *src, uint32_t depth, size_t slot_count, size_t ovector_size) {
    if (depth == 0) return NULL;
    vlc_call_frame_t *dst = calloc(depth, sizeof(vlc_call_frame_t));
    if (!dst) return NULL;
    for (uint32_t i = 0; i < depth; i++) {
        dst[i].ret_pc = src[i].ret_pc;
        dst[i].gid = src[i].gid;
        if (src[i].saved_slots && ovector_size > 0) {
            dst[i].saved_slots = malloc(slot_count * sizeof(size_t));
            if (!dst[i].saved_slots) { free_call_frames(dst, i); return NULL; }
            memcpy(dst[i].saved_slots, src[i].saved_slots, ovector_size * sizeof(size_t));
        }
    }
    return dst;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((weak))
#endif
int vlc_ast_match_fallback(const nodeType *ast_root,
                           const uint8_t *subject,
                           size_t subject_len,
                           size_t start_offset,
                           size_t *ovector,
                           size_t ovector_size)
{
    (void)ast_root;
    (void)subject;
    (void)subject_len;
    (void)start_offset;
    (void)ovector;
    (void)ovector_size;
    /* Nessun fallback disponibile: segnala errore invece di un falso "nessuna corrispondenza". */
    return VLC_MATCH_ERROR;
}

static int run_from_pos_ex(const vlc_bytecode_prog_t *prog,
                           const uint8_t *subject,
                           size_t subject_len,
                           size_t init_sp,
                           size_t *ovector,
                           size_t ovector_size,
                           uint32_t exec_flags,
                           uint64_t *io_steps,
                           uint64_t step_limit,
                           size_t *out_skip_to,
                           bool *out_commit_abort);


static bool class_matches_byte(const vlc_char_class_t *cls, uint8_t b) {
    const uint8_t *raw = (const uint8_t *)cls->bits;
    bool in_set = ((raw[b >> 3] >> (b & 7u)) & 1u) != 0;
    return cls->negated ? !in_set : in_set;
}

static void free_bt_stack_ex(vlc_bt_frame_t *stack, size_t stack_top, const size_t *p0, const size_t *p1) {
    for (size_t i = 0; i < stack_top; i++) {
        if (stack[i].saved_slots && ((uintptr_t)stack[i].saved_slots < (uintptr_t)p0 || (uintptr_t)stack[i].saved_slots >= (uintptr_t)p1)) free(stack[i].saved_slots);
        free_call_frames(stack[i].saved_calls, stack[i].call_depth);
    }
}

static int run_from_pos_ex(const vlc_bytecode_prog_t *prog,
                           const uint8_t *subject,
                           size_t subject_len,
                           size_t init_sp,
                           size_t *ovector,
                           size_t ovector_size,
                           uint32_t exec_flags,
                           uint64_t *io_steps,
                           uint64_t step_limit,
                           size_t *out_skip_to,
                           bool *out_commit_abort) {
    size_t stack_cap = 256;
    size_t stack_top = 0;
    bool stack_heap = false;
    size_t slot_count = (ovector_size > 0) ? ovector_size : 2;
    vlc_bt_frame_t stack_bt_buf[256];
    vlc_bt_frame_t *stack = stack_bt_buf;
    size_t stack_slots_buf[32];
    bool slots_heap = (slot_count > 32);
    size_t *slots = slots_heap ? malloc(slot_count * sizeof(size_t)) : stack_slots_buf;
    if (!slots) {
        return VLC_MATCH_ERROR;
    }

    for (size_t i = 0; i < ovector_size; i++) {
        slots[i] = (size_t)-1;
    }
    if (ovector_size > 0) slots[0] = init_sp;
    const bool need_slot_snap = ((prog->capture_count > 0 || prog->has_kappa) && ovector_size > 0);
    size_t pool_buf[256 * 16]; size_t pool_used = 0;

    size_t marks[VLC_MAX_MARKS];
    if (prog->mark_count > 0) {
        for (uint32_t i = 0; i < prog->mark_count && i < VLC_MAX_MARKS; i++) marks[i] = (size_t)-1;
    }
    size_t bt_marks[VLC_MAX_BT_MARKS], look_saved_sp[VLC_MAX_BT_MARKS], look_saved_bt[VLC_MAX_BT_MARKS];
    vlc_call_frame_t call_stack[VLC_MAX_CALL_DEPTH];
    uint32_t call_depth = 0;

    size_t pc = 0;
    size_t sp = init_sp;
    uint64_t steps = io_steps ? *io_steps : 0;

    while (pc < prog->code_len) {
        if (step_limit > 0 && ++steps > step_limit) {
            if (io_steps) *io_steps = steps;
            while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
            free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
            if (stack_heap) free(stack);
            if (slots_heap) free(slots);
            return VLC_MATCH_STEP_LIMIT;
        }

        const vlc_insn_t *in = &prog->code[pc];

        switch (in->op) {
            case VLC_OP_NOP:
                pc++;
                break;

            case VLC_OP_CHAR:
                if (sp < subject_len && ci_char_eq(subject[sp], in->ch, in->flags & 1)) {
                    sp++;
                    pc++;
                } else {
                    goto backtrack;
                }
                break;

            case VLC_OP_ANY: {
                size_t n = (sp < subject_len) ? any_step(subject, subject_len, sp, (in->flags & 2) != 0) : 0;
                if (n) {
                    sp += n;
                    pc++;
                } else {
                    goto backtrack;
                }
                break;
            }

            case VLC_OP_CLASS: {
                size_t n = (sp < subject_len && in->class_id < prog->classes_len)
                    ? class_step(&prog->classes[in->class_id], subject, subject_len, sp, in->flags & 1) : 0;
                if (n) {
                    sp += n;
                    pc++;
                } else {
                    goto backtrack;
                }
                break;
            }

            case VLC_OP_CHAR_STAR:
            case VLC_OP_CHAR_PLUS:
            case VLC_OP_CLASS_STAR:
            case VLC_OP_CLASS_PLUS:
            case VLC_OP_ANY_STAR:
            case VLC_OP_ANY_PLUS:
            case VLC_OP_CHAR_REPEAT:
            case VLC_OP_CLASS_REPEAT: {
                /* Greedy repetition of a single atom. Counts and positions are in
                 * characters: a class or '.' consumes a whole UTF-8 sequence. */
                const bool ci = (in->flags & 1) != 0;
                const bool dotall = (in->flags & 2) != 0;
                const vlc_char_class_t *cc = NULL;
                int kind;   /* 0 = byte, 1 = class, 2 = any */
                size_t min_r, max_r;
                if (in->op == VLC_OP_CHAR_STAR || in->op == VLC_OP_CHAR_PLUS || in->op == VLC_OP_CHAR_REPEAT) kind = 0;
                else if (in->op == VLC_OP_ANY_STAR || in->op == VLC_OP_ANY_PLUS) kind = 2;
                else {
                    kind = 1;
                    if (in->class_id >= prog->classes_len) goto backtrack;
                    cc = &prog->classes[in->class_id];
                }
                if (in->op == VLC_OP_CHAR_REPEAT || in->op == VLC_OP_CLASS_REPEAT) {
                    min_r = (size_t)(in->slot >> 16);
                    max_r = (size_t)(in->slot & 0xFFFFu);
                } else {
                    min_r = (size_t)in->slot;
                    max_r = (size_t)-1;
                }
                const uint8_t ch = in->ch;
                size_t min_pos = sp;   /* position after min_r characters */
                size_t cnt = 0;
                while (cnt < max_r && sp < subject_len) {
                    size_t n;
                    if (kind == 0) n = ci_char_eq(subject[sp], ch, ci) ? 1 : 0;
                    else if (kind == 1) n = class_step(cc, subject, subject_len, sp, ci);
                    else n = any_step(subject, subject_len, sp, dotall);
                    if (n == 0) break;
                    sp += n;
                    cnt++;
                    if (cnt == min_r) min_pos = sp;
                }
                if (cnt < min_r) goto backtrack;
                size_t npc = (pc + 1 < prog->code_len && prog->code[pc + 1].op == VLC_OP_NOP) ? (pc + 2) : (pc + 1);
                bool at_end = (npc + 1 < prog->code_len &&
                               prog->code[npc].op == VLC_OP_SAVE &&
                               prog->code[npc].slot == 1 &&
                               prog->code[npc + 1].op == VLC_OP_MATCH);
                if (!(in->flags & 0x04) && !at_end && sp > min_pos) {
                    size_t bsp = sp;
                    if (1) {
                        if (stack_top == stack_cap) {
                            size_t new_cap = stack_cap * 2;
                            vlc_bt_frame_t *tmp = stack_heap
                                ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                                : malloc(new_cap * sizeof(vlc_bt_frame_t));
                            if (!tmp) {
                                while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            if (!stack_heap) { memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t)); stack_heap = true; }
                            stack = tmp; stack_cap = new_cap;
                        }
                        size_t *snap = NULL; bool sheap = false;
                        if (need_slot_snap) {
                            sheap = (pool_used + slot_count > 256 * 16);
                            snap = sheap ? malloc(slot_count * sizeof(size_t)) : (pool_buf + pool_used);
                            if (!sheap) pool_used += slot_count;
                            if (!snap) {
                                while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            memcpy(snap, slots, ovector_size * sizeof(size_t));
                        }
                        vlc_call_frame_t *csnap = (call_depth > 0) ? clone_call_frames(call_stack, call_depth, slot_count, ovector_size) : NULL;
                        stack[stack_top++] = (vlc_bt_frame_t){ .pc = pc + 1, .sp = bsp, .saved_slots = snap, .saved_calls = csnap, .call_depth = call_depth, .range_min = min_pos + 1u, .snap_heap = sheap };
                    }
                }
                pc++;
                break;
            }

            case VLC_OP_JUMP:
                pc = (size_t)in->target;
                break;

            case VLC_OP_SPLIT: {
                size_t alt_pc = (in->target >= 0) ? (size_t)in->target : (pc + 1);
                if (stack_top == stack_cap) {
                    size_t new_cap = stack_cap * 2;
                    vlc_bt_frame_t *tmp = stack_heap
                        ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                        : malloc(new_cap * sizeof(vlc_bt_frame_t));
                    if (!tmp) {
                        while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                        if (stack_heap) free(stack);
                        if (slots_heap) free(slots);
                        return VLC_MATCH_ERROR;
                    }
                    if (!stack_heap) {
                        memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t));
                        stack_heap = true;
                    }
                    stack = tmp;
                    stack_cap = new_cap;
                }

                size_t *snap = NULL; bool sheap = false;
                if (need_slot_snap) {
                    sheap = (pool_used + slot_count > 256 * 16);
                    snap = sheap ? malloc(slot_count * sizeof(size_t)) : (pool_buf + pool_used);
                    if (!sheap) pool_used += slot_count;
                    if (!snap) {
                        while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                        if (stack_heap) free(stack);
                        if (slots_heap) free(slots);
                        return VLC_MATCH_ERROR;
                    }
                    memcpy(snap, slots, ovector_size * sizeof(size_t));
                }

                vlc_call_frame_t *csnap = (call_depth > 0) ? clone_call_frames(call_stack, call_depth, slot_count, ovector_size) : NULL;
                stack[stack_top++] = (vlc_bt_frame_t){
                    .pc = alt_pc,
                    .sp = sp,
                    .saved_slots = snap,
                    .saved_calls = csnap,
                    .snap_heap = sheap,
                    .call_depth = call_depth
                };
                pc++;
                break;
            }

            case VLC_OP_SAVE:
                if ((size_t)in->slot < ovector_size) {
                    slots[in->slot] = sp;
                }
                pc++;
                break;

            case VLC_OP_SAVE_END: {
                size_t st = (in->class_id < VLC_MAX_MARKS) ? marks[in->class_id] : (size_t)-1;
                if ((size_t)in->slot < ovector_size) {
                    if (st != (size_t)-1) slots[in->slot - 1u] = st;
                    slots[in->slot] = sp;
                }
                pc++;
                break;
            }

            case VLC_OP_ANCHOR_BOS:
                if (sp == 0) pc++; else goto backtrack;
                break;

            case VLC_OP_ANCHOR_EOS:
                if (sp == subject_len) pc++; else goto backtrack;
                break;

            case VLC_OP_ANCHOR_EOS_NL:
                if (sp == subject_len || (sp + 1 == subject_len && subject[sp] == (uint8_t)'\n')) pc++;
                else goto backtrack;
                break;

            case VLC_OP_MARK: {
                if (in->slot >= VLC_MAX_MARKS) {
                    while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                    if (stack_heap) free(stack);
                    if (slots_heap) free(slots);
                    return VLC_MATCH_ERROR;
                }
                if (stack_top == stack_cap) {
                    size_t new_cap = stack_cap * 2;
                    vlc_bt_frame_t *tmp = stack_heap
                        ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                        : malloc(new_cap * sizeof(vlc_bt_frame_t));
                    if (!tmp) {
                        while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                        if (stack_heap) free(stack);
                        if (slots_heap) free(slots);
                        return VLC_MATCH_ERROR;
                    }
                    if (!stack_heap) {
                        memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t));
                        stack_heap = true;
                    }
                    stack = tmp;
                    stack_cap = new_cap;
                }
                stack[stack_top++] = (vlc_bt_frame_t){ .pc = 0, .sp = marks[in->slot],
                                                       .saved_slots = NULL, .restore = in->slot + 1u };
                marks[in->slot] = sp;
                pc++;
                break;
            }

            case VLC_OP_LOOP_BACK:
                if (in->slot < VLC_MAX_MARKS && marks[in->slot] == sp) {
                    pc++;                       /* iterazione vuota: esci dal ciclo */
                } else {
                    pc = (size_t)in->target;
                }
                break;

            case VLC_OP_ANCHOR_BOL:
                if (sp == 0 || (sp < subject_len && subject[sp - 1] == (uint8_t)'\n')) {  /* (?m)^: not after a trailing newline */
                    pc++;
                } else {
                    goto backtrack;
                }
                break;

            case VLC_OP_ANCHOR_EOL:
                if (sp == subject_len || (sp < subject_len && subject[sp] == (uint8_t)'\n')) {
                    pc++;
                } else {
                    goto backtrack;
                }
                break;

            case VLC_OP_WORD_BOUNDARY: {
                bool prev_word = (sp > 0) && is_word_char(subject[sp - 1]);
                bool curr_word = (sp < subject_len) && is_word_char(subject[sp]);
                bool is_boundary = (prev_word != curr_word);
                if ((in->ch == (uint8_t)'b') == is_boundary) pc++;
                else goto backtrack;
                break;
            }

            case VLC_OP_BT_SAVE:
                if (in->slot >= VLC_MAX_BT_MARKS) goto backtrack;
                bt_marks[in->slot] = stack_top; pc++; break;
            case VLC_OP_BT_CUT:
                if (in->slot < VLC_MAX_BT_MARKS && stack_top > bt_marks[in->slot]) {
                    free_bt_stack_ex(stack + bt_marks[in->slot], stack_top - bt_marks[in->slot], pool_buf, pool_buf + 256 * 16);
                    stack_top = bt_marks[in->slot];
                }
                pc++; break;
            case VLC_OP_LOOK_START: {
                uint32_t reg = in->slot & 0xFFFFu; bool is_neg = (in->slot >> 16) != 0;
                if (reg >= VLC_MAX_BT_MARKS) goto backtrack;
                look_saved_sp[reg] = sp;
                if (is_neg) {
                    if (stack_top == stack_cap) {
                        size_t nc = stack_cap * 2;
                        vlc_bt_frame_t *t = stack_heap ? realloc(stack, nc * sizeof(*t)) : malloc(nc * sizeof(*t));
                        if (!t) { while (call_depth > 0) free(call_stack[--call_depth].saved_slots); free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16); if (stack_heap) free(stack); if (slots_heap) free(slots); return VLC_MATCH_ERROR; }
                        if (!stack_heap) { memcpy(t, stack, stack_top * sizeof(*t)); stack_heap = true; }
                        stack = t; stack_cap = nc;
                    }
                    size_t *snap = NULL; bool sheap = false;
                    if (need_slot_snap) {
                        sheap = !(stack_top < 256 && slot_count <= 16);
                        snap = sheap ? malloc(slot_count * sizeof(size_t)) : (pool_buf + stack_top * slot_count);
                        if (!snap) { while (call_depth > 0) free(call_stack[--call_depth].saved_slots); free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16); if (stack_heap) free(stack); if (slots_heap) free(slots); return VLC_MATCH_ERROR; }
                        memcpy(snap, slots, ovector_size * sizeof(size_t));
                    }
                    stack[stack_top++] = (vlc_bt_frame_t){ .pc = (size_t)in->target, .sp = sp, .saved_slots = snap };
                }
                look_saved_bt[reg] = stack_top;
                pc++; break;
            }
            case VLC_OP_LOOK_END: {
                uint32_t reg = in->slot & 0xFFFFu; bool is_neg = (in->slot >> 16) != 0;
                if (stack_top > look_saved_bt[reg]) { free_bt_stack_ex(stack + look_saved_bt[reg], stack_top - look_saved_bt[reg], pool_buf, pool_buf + 256 * 16); stack_top = look_saved_bt[reg]; }
                if (is_neg) { if (stack_top > 0) { stack_top--; if (stack[stack_top].saved_slots && ((uintptr_t)stack[stack_top].saved_slots < (uintptr_t)pool_buf || (uintptr_t)stack[stack_top].saved_slots >= (uintptr_t)(pool_buf + 256 * 16))) free(stack[stack_top].saved_slots); } goto backtrack; }
                sp = look_saved_sp[reg]; pc++; break;
            }
            case VLC_OP_LOOKBEHIND: {
                size_t steps = (size_t)in->slot, cur = sp;
                while (steps > 0) { if (cur == 0) goto backtrack; cur--; while (cur > 0 && (subject[cur] & 0xC0u) == 0x80u) cur--; steps--; }
                sp = cur; pc++; break;
            }
            case VLC_OP_BACKREF: {
                size_t gid = (size_t)in->slot;
                if (gid * 2 + 1 >= ovector_size) goto backtrack;
                size_t gs = slots[gid * 2], ge = slots[gid * 2 + 1];
                if (gs == (size_t)-1 || ge == (size_t)-1 || ge < gs) goto backtrack;
                size_t rlen = ge - gs;
                if (sp + rlen > subject_len) goto backtrack;
                if (!(in->flags & 1)) {
                    if (rlen > 0 && memcmp(subject + gs, subject + sp, rlen) != 0) goto backtrack;
                    sp += rlen;
                } else {
                    size_t p1 = gs, p2 = sp;
                    while (p1 < ge) {
                        uint32_t c1, c2;
                        size_t n1 = utf8_decode(subject, ge, p1, &c1), n2 = utf8_decode(subject, subject_len, p2, &c2);
                        if (n1 == 0 || n2 == 0 || unicode_case_fold(c1) != unicode_case_fold(c2)) goto backtrack;
                        p1 += n1; p2 += n2;
                    }
                    sp = p2;
                }
                pc++; break;
            }
            case VLC_OP_UTF8_CHAR: {
                uint32_t cp; size_t n = (sp < subject_len) ? utf8_decode(subject, subject_len, sp, &cp) : 0;
                if (n > 0 && unicode_case_fold(cp) == in->slot) { sp += n; pc++; } else goto backtrack;
                break;
            }
            case VLC_OP_UPROP: {
                uint32_t cp; size_t n = (sp < subject_len) ? utf8_decode(subject, subject_len, sp, &cp) : 0;
                if (n > 0 && unicode_prop_match((int)(int32_t)in->slot, cp)) { sp += n; pc++; } else goto backtrack;
                break;
            }
            case VLC_OP_NAMED_BACKREF: {
                size_t nidx = (size_t)in->slot;
                if (nidx >= (size_t)prog->named_group_count) goto backtrack;
                const RegexNamedGroup *ng = &prog->named_groups[nidx];
                size_t gs = (size_t)-1, ge = (size_t)-1;
                for (int k = ng->count - 1; k >= 0; k--) {
                    size_t g = (size_t)ng->groupIds[k];
                    if (g * 2 + 1 < ovector_size && slots[g * 2] != (size_t)-1 && slots[g * 2 + 1] != (size_t)-1) {
                        gs = slots[g * 2]; ge = slots[g * 2 + 1]; break;
                    }
                }
                if (gs == (size_t)-1 || ge < gs) goto backtrack;
                size_t rlen = ge - gs;
                if (sp + rlen > subject_len) goto backtrack;
                if (!(in->flags & 1)) {
                    if (rlen > 0 && memcmp(subject + gs, subject + sp, rlen) != 0) goto backtrack;
                    sp += rlen;
                } else {
                    size_t p1 = gs, p2 = sp;
                    while (p1 < ge) {
                        uint32_t c1, c2;
                        size_t n1 = utf8_decode(subject, ge, p1, &c1), n2 = utf8_decode(subject, subject_len, p2, &c2);
                        if (n1 == 0 || n2 == 0 || unicode_case_fold(c1) != unicode_case_fold(c2)) goto backtrack;
                        p1 += n1; p2 += n2;
                    }
                    sp = p2;
                }
                pc++; break;
            }
            case VLC_OP_CALL: {
                uint32_t gid = in->slot;
                if (!prog->group_entry || gid > prog->capture_count || prog->group_entry[gid] < 0 || call_depth >= VLC_MAX_CALL_DEPTH) goto backtrack;
                size_t *snap = NULL;
                if (need_slot_snap) {
                    snap = malloc(slot_count * sizeof(size_t));
                    if (!snap) goto backtrack;
                    memcpy(snap, slots, ovector_size * sizeof(size_t));
                }
                call_stack[call_depth++] = (vlc_call_frame_t){ .ret_pc = pc + 1, .gid = gid, .saved_slots = snap };
                pc = (size_t)prog->group_entry[gid];
                break;
            }
            case VLC_OP_RETURN: {
                uint32_t gid = in->slot;
                if (call_depth > 0 && call_stack[call_depth - 1].gid == gid) {
                    vlc_call_frame_t cf = call_stack[--call_depth];
                    if (ovector_size > 0 && cf.saved_slots) memcpy(slots, cf.saved_slots, ovector_size * sizeof(size_t));
                    free(cf.saved_slots);
                    pc = cf.ret_pc;
                } else {
                    pc++;
                }
                break;
            }
            case VLC_OP_COND_CHECK: {
                bool ok = false;
                if (in->ch == 0) {
                    size_t g = (size_t)in->slot;
                    ok = (g * 2 + 1 < ovector_size && slots[g * 2] != (size_t)-1 && slots[g * 2 + 1] != (size_t)-1);
                } else if (in->ch == 1) {
                    size_t nidx = (size_t)in->slot;
                    if (nidx < (size_t)prog->named_group_count) {
                        const RegexNamedGroup *ng = &prog->named_groups[nidx];
                        for (int k = 0; k < ng->count; k++) {
                            size_t g = (size_t)ng->groupIds[k];
                            if (g * 2 + 1 < ovector_size && slots[g * 2] != (size_t)-1 && slots[g * 2 + 1] != (size_t)-1) { ok = true; break; }
                        }
                    }
                } else if (in->ch == 2) {
                    ok = (call_depth > 0);
                } else if (in->ch == 3) {
                    ok = (call_depth > 0 && call_stack[call_depth - 1].gid == in->slot);
                }
                if (ok) pc++; else pc = (size_t)in->target;
                break;
            }
            case VLC_OP_NEWLINE_SEQ: {
                if (sp >= subject_len) goto backtrack;
                if (subject[sp] == '\r') { sp += (sp + 1 < subject_len && subject[sp + 1] == '\n') ? 2u : 1u; pc++; break; }
                uint32_t cp; size_t n = utf8_decode(subject, subject_len, sp, &cp);
                if (n == 0 || (cp != 0x0Au && cp != 0x0Bu && cp != 0x0Cu && cp != 0x85u && cp != 0x2028u && cp != 0x2029u)) goto backtrack;
                sp += n; pc++; break;
            }
            case VLC_OP_CODE_UNIT:
                if (sp >= subject_len) goto backtrack;
                sp++; pc++; break;
            case VLC_OP_GRAPHEME: {
                if (sp >= subject_len) goto backtrack;
                uint32_t cp; size_t n = utf8_decode(subject, subject_len, sp, &cp);
                if (n == 0) goto backtrack;
                sp += n;
                while (sp < subject_len) {
                    uint32_t mcp; size_t mn = utf8_decode(subject, subject_len, sp, &mcp);
                    if (mn == 0 || !unicode_prop_match(UPROP_Mark, mcp)) break;
                    sp += mn;
                }
                pc++; break;
            }
            case VLC_OP_VERB: {
                uint8_t code = in->ch;
                if (code == 1) goto backtrack;
                if (code == 2) {
                    if (ovector_size > 1 && slots[1] == (size_t)-1) slots[1] = sp;
                    if ((exec_flags & VLCREGEX_NOTEMPTY) && ovector_size >= 2 && slots[0] == slots[1]) goto backtrack;
                    if (ovector_size > 0) memcpy(ovector, slots, ovector_size * sizeof(size_t));
                    while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                    free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                    if (stack_heap) free(stack);
                    if (slots_heap) free(slots);
                    if (io_steps) *io_steps = steps;
                    return VLC_MATCH_OK;
                }
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                stack_top = 0;
                if (code == 4 && out_skip_to && (*out_skip_to == (size_t)-1 || sp > *out_skip_to)) *out_skip_to = sp;
                if (code == 5 && out_commit_abort) *out_commit_abort = true;
                pc++; break;
            }
            case VLC_OP_MATCH:
                /* VLCREGEX_NOTEMPTY: an empty match is a failure, so backtrack and try the
                 * remaining alternatives (e.g. "(|a)" or "a*?" can still match "a"). */
                if ((exec_flags & VLCREGEX_NOTEMPTY) && ovector_size >= 2 && slots[0] == slots[1]) {
                    goto backtrack;
                }
                if (ovector_size > 0) {
                    memcpy(ovector, slots, ovector_size * sizeof(size_t));
                }
                while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                if (stack_heap) free(stack);
                if (slots_heap) free(slots);
                if (io_steps) *io_steps = steps;
                return VLC_MATCH_OK;

            default:
                /* Unknown opcode: defensive error instead of infinite loop. */
                while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
                if (stack_heap) free(stack);
                if (slots_heap) free(slots);
                return VLC_MATCH_ERROR;
        }
        continue;

    backtrack:
        if (stack_top == 0) {
            while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
            if (stack_heap) free(stack);
            if (slots_heap) free(slots);
            if (io_steps) *io_steps = steps;
            return VLC_MATCH_NOMATCH;
        }
        vlc_bt_frame_t f = stack[--stack_top];
        if (f.restore) { marks[f.restore - 1u] = f.sp; goto backtrack; }
        if (f.range_min > 0) {
            size_t rmin = f.range_min - 1u, psp = f.sp - 1u;
            while (psp > rmin && (subject[psp] & 0xC0u) == 0x80u) psp--;
            f.sp = psp;
            if (psp > rmin) {
                stack[stack_top++] = f;
                while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
                if (f.call_depth > 0 && f.saved_calls) {
                    vlc_call_frame_t *cd = clone_call_frames(f.saved_calls, f.call_depth, slot_count, ovector_size);
                    if (cd) { memcpy(call_stack, cd, f.call_depth * sizeof(vlc_call_frame_t)); call_depth = f.call_depth; free(cd); }
                }
                pc = f.pc; sp = psp;
                if (ovector_size > 0 && f.saved_slots) memcpy(slots, f.saved_slots, ovector_size * sizeof(size_t));
                continue;
            }
        }
        while (call_depth > 0) free(call_stack[--call_depth].saved_slots);
        if (f.call_depth > 0 && f.saved_calls) {
            memcpy(call_stack, f.saved_calls, f.call_depth * sizeof(vlc_call_frame_t));
            call_depth = f.call_depth;
            free(f.saved_calls);
        }
        pc = f.pc;
        sp = f.sp;
        if (ovector_size > 0 && f.saved_slots) {
            memcpy(slots, f.saved_slots, ovector_size * sizeof(size_t));
        }
        if (f.saved_slots && ((uintptr_t)f.saved_slots < (uintptr_t)pool_buf || (uintptr_t)f.saved_slots >= (uintptr_t)(pool_buf + 256 * 16))) free(f.saved_slots);
    }

    free_bt_stack_ex(stack, stack_top, pool_buf, pool_buf + 256 * 16);
    if (stack_heap) free(stack);
    if (slots_heap) free(slots);
    if (io_steps) *io_steps = steps;
    return VLC_MATCH_NOMATCH;
}

/* Case-insensitive (ASCII fold) search for a letter, 16 bytes at a time. */
static const uint8_t *ci_memchr_letter(const uint8_t *s, size_t n, uint8_t c) {
    const uint8_t lo = (uint8_t)(c | 0x20u);
#if defined(__SSE2__)
    const __m128i vlo = _mm_set1_epi8((char)lo), vbit = _mm_set1_epi8(0x20);
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        __m128i v = _mm_loadu_si128((const __m128i *)(s + i));
        uint32_t m = (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_or_si128(v, vbit), vlo));
        if (m) return s + i + (unsigned)__builtin_ctz(m);
    }
    for (; i < n; i++) if ((uint8_t)(s[i] | 0x20u) == lo) return s + i;
#else
    for (size_t i = 0; i < n; i++) if ((uint8_t)(s[i] | 0x20u) == lo) return s + i;
#endif
    return NULL;
}
static bool ci_prefix_eq(const uint8_t *s, const uint8_t *p, size_t n) {
    for (size_t k = 0; k < n; k++) {
        uint8_t a = s[k], b = p[k];
        if (a == b) continue;
        uint8_t la = (uint8_t)(a | 0x20u), lb = (uint8_t)(b | 0x20u);
        if (la != lb || la < 'a' || la > 'z') return false;
    }
    return true;
}
__attribute__((visibility("hidden")))
extern int vlc_jit_exec_ex(const vlc_jit_prog_t *jit, const vlc_bytecode_prog_t *prog,
                           const uint8_t *subject, size_t subject_len, size_t init_sp,
                           bool search_mode, size_t *ovector, size_t ovector_size,
                           size_t *out_skip_to, bool *out_commit_abort);
static const uint8_t *find_next_candidate(const vlc_bytecode_prog_t *prog,
                                          const uint8_t *subject,
                                          size_t subject_len,
                                          size_t start_pos) {
    if (!prog->has_literal_prefix || prog->literal_prefix_len == 0) {
        return subject + start_pos;
    }

    const uint8_t first = prog->literal_prefix[0];
    const size_t plen = prog->literal_prefix_len;
    const bool ci = prog->has_ci;
    const bool first_is_letter = ((first | 0x20u) >= 'a' && (first | 0x20u) <= 'z');
    size_t pos = start_pos;

    while (pos < subject_len) {
        const uint8_t *hit;
        if (ci && first_is_letter) hit = ci_memchr_letter(subject + pos, subject_len - pos, first);
        else hit = memchr(subject + pos, (int)first, subject_len - pos);
        if (!hit) {
            return subject + subject_len;
        }
        size_t idx = (size_t)(hit - subject);
        if (plen == 1) {
            return hit;
        }
        if (idx + plen <= subject_len &&
            (ci ? ci_prefix_eq(hit, prog->literal_prefix, plen)
                : memcmp(hit, prog->literal_prefix, plen) == 0)) {
            return hit;
        }
        pos = idx + 1;
    }

    return subject + subject_len;
}

static int vlc_vm_exec_internal(const vlc_bytecode_prog_t *prog,
                                const uint8_t *subject,
                                size_t subject_len,
                                size_t start_offset,
                                uint32_t exec_flags,
                                size_t *ovector,
                                size_t ovector_size);

int vlc_vm_exec(const vlc_bytecode_prog_t *prog,
                const uint8_t *subject,
                size_t subject_len,
                size_t start_offset,
                size_t *ovector,
                size_t ovector_size) {
    return vlc_vm_exec_internal(prog, subject, subject_len, start_offset, 0, ovector, ovector_size);
}

int vlc_vm_exec_opts(const vlc_bytecode_prog_t *prog,
                     const uint8_t *subject,
                     size_t subject_len,
                     size_t start_offset,
                     uint32_t exec_flags,
                     size_t *ovector,
                     size_t ovector_size) {
    return vlc_vm_exec_internal(prog, subject, subject_len, start_offset, exec_flags, ovector, ovector_size);
}

static int vlc_vm_exec_internal(const vlc_bytecode_prog_t *prog,
                                const uint8_t *subject,
                                size_t subject_len,
                                size_t start_offset,
                                uint32_t exec_flags,
                                size_t *ovector,
                                size_t ovector_size) {
    if (!prog || (!subject && subject_len > 0) || start_offset > subject_len) {
        return VLC_MATCH_ERROR;
    }

    /* start_offset must fall on a UTF-8 character boundary */
    if (start_offset < subject_len && (subject[start_offset] & 0xC0u) == 0x80u) {
        return VLC_MATCH_ERROR;
    }

    if (prog->has_required_char) {
        if (start_offset >= subject_len || memchr(subject + start_offset, (int)prog->required_char, subject_len - start_offset) == NULL)
            return VLC_MATCH_NOMATCH;
    }
    if (prog->needs_ast_fallback) {
        return vlc_ast_match_fallback(prog->ast_root, subject, subject_len,
                                      start_offset, ovector, ovector_size);
    }

    // Direct fast-path for pure string literals (es. "ERROR")
    if (exec_flags == 0 && prog->is_pure_literal && prog->has_literal_prefix && prog->literal_prefix_len > 0) {
        if (start_offset >= subject_len) return VLC_MATCH_NOMATCH;
        const uint8_t *cand = find_next_candidate(prog, subject, subject_len, start_offset);
        size_t s0 = (size_t)(cand - subject);
        if (s0 + prog->literal_prefix_len > subject_len) return VLC_MATCH_NOMATCH;
        if (ovector_size > 0) ovector[0] = s0;
        if (ovector_size > 1) ovector[1] = s0 + prog->literal_prefix_len;
        for (size_t k = 2; k < ovector_size; k++) ovector[k] = (size_t)-1;
        return VLC_MATCH_OK;
    }

    // Direct fast-path for repeated single-atom patterns:
    // SAVE 0 -> [WORD_BOUNDARY ->] CHAR_PLUS|CLASS_PLUS -> [WORD_BOUNDARY ->] SAVE 1 -> MATCH
    if (exec_flags == 0 && !prog->has_ci &&
        (prog->code_len == 4 || prog->code_len == 6) &&
        prog->code[0].op == VLC_OP_SAVE && prog->code[0].slot == 0) {
        
        bool has_wb = (prog->code_len == 6);
        size_t idx_plus = has_wb ? 2 : 1;
        size_t idx_save = has_wb ? 4 : 2;
        size_t idx_match = has_wb ? 5 : 3;

        if ((!has_wb || (prog->code[1].op == VLC_OP_WORD_BOUNDARY && prog->code[1].ch == 'b' && prog->code[3].op == VLC_OP_WORD_BOUNDARY && prog->code[3].ch == 'b')) &&
            prog->code[idx_save].op == VLC_OP_SAVE && prog->code[idx_save].slot == 1 &&
            prog->code[idx_match].op == VLC_OP_MATCH) {
            
            const vlc_insn_t *in = &prog->code[idx_plus];
            size_t min_r = (size_t)in->slot;
            if (in->op == VLC_OP_CHAR_PLUS) {
                uint8_t ch = in->ch;
                size_t pos = start_offset;
                while (pos < subject_len) {
                    const uint8_t *hit = memchr(subject + pos, (int)ch, subject_len - pos);
                    if (!hit) return VLC_MATCH_NOMATCH;
                    size_t s0 = (size_t)(hit - subject);
                    
                    if (has_wb && s0 > 0 && subject[s0 - 1] == ch) {
                        size_t s1 = s0 + 1;
                        while (s1 < subject_len && subject[s1] == ch) s1++;
                        pos = s1;
                        continue;
                    }

                    size_t s1 = s0 + 1;
                    while (s1 < subject_len && subject[s1] == ch) s1++;
                    if (s1 - s0 >= min_r) {
                        if (ovector_size > 0) ovector[0] = s0;
                        if (ovector_size > 1) ovector[1] = s1;
                        for (size_t k = 2; k < ovector_size; k++) ovector[k] = (size_t)-1;
                        return VLC_MATCH_OK;
                    }
                    pos = s1;
                }
                return VLC_MATCH_NOMATCH;
            } else if (in->op == VLC_OP_CLASS_PLUS && in->class_id < prog->classes_len) {
                const vlc_char_class_t *cc = &prog->classes[in->class_id];
                size_t pos = start_offset;
                const uint8_t *tab = cc->tab;
                while (pos < subject_len) {
                    size_t n;
                    /* find the first character of the class */
                    while (pos < subject_len) {
                        uint8_t t = tab[subject[pos]];
                        if (t == 1) break;
                        if (t == 2 && class_step(cc, subject, subject_len, pos, false) != 0) break;
                        pos++;
                    }
                    if (pos >= subject_len) return VLC_MATCH_NOMATCH;
                    
                    bool prev_is_word = false;
                    if (pos > 0) {
                        if (subject[pos - 1] < 0x80) {
                            prev_is_word = (tab[subject[pos - 1]] != 0);
                        } else {
                            /* UTF-8 safe boundary check: back up to the start of the previous character. */
                            size_t p = pos - 1;
                            while (p > 0 && (subject[p] & 0xC0) == 0x80) p--;
                            prev_is_word = (class_step(cc, subject, subject_len, p, false) != 0);
                        }
                    }
                    if (has_wb && prev_is_word) {
                        while (pos < subject_len) {
                            uint8_t t = tab[subject[pos]];
                            if (t == 1) pos++;
                            else if (t == 2 && (n = class_step(cc, subject, subject_len, pos, false)) != 0) pos += n;
                            else break;
                        }
                        continue;
                    }

                    size_t s0 = pos, cnt = 0;
                    while (pos < subject_len) {
                        uint8_t t = tab[subject[pos]];
                        if (t == 1) { pos++; cnt++; }
                        else if (t == 2 && (n = class_step(cc, subject, subject_len, pos, false)) != 0) { pos += n; cnt++; }
                        else break;
                    }
                    if (cnt >= min_r) {
                        if (ovector_size > 0) ovector[0] = s0;
                        if (ovector_size > 1) ovector[1] = pos;
                        for (size_t k = 2; k < ovector_size; k++) ovector[k] = (size_t)-1;
                        return VLC_MATCH_OK;
                    }
                }
                return VLC_MATCH_NOMATCH;
            }
        }
    }

    bool custom_step_limit = (prog->step_limit != 0 && prog->step_limit != VLCREGEX_DEFAULT_STEP_LIMIT);
    if (prog->jit && !custom_step_limit && exec_flags == 0 && !prog->needs_ast_fallback && !prog->has_literal_prefix) {
        bool can_search = !prog->starts_bos;
        int rc = vlc_jit_exec((const vlc_jit_prog_t *)prog->jit, prog, subject, subject_len, start_offset, can_search, ovector, ovector_size);
        if (rc != -2) return rc;
    }

    uint64_t total_steps = 0;
    const uint64_t step_limit = prog->step_limit;
    size_t pos = start_offset;
    while (pos <= subject_len) {
        /* With VLCREGEX_ANCHORED the match must start exactly at start_offset: no skipping ahead. */
        if (!(exec_flags & VLCREGEX_ANCHORED) && prog->has_literal_prefix && prog->literal_prefix_len > 0 && pos < subject_len) {
            const uint8_t *cand = find_next_candidate(prog, subject, subject_len, pos);
            pos = (size_t)(cand - subject);
            if (pos >= subject_len) {
                break;
            }
        } else if (!(exec_flags & VLCREGEX_ANCHORED) && prog->has_start_bitmap && pos < subject_len) {
            const uint8_t *bm = prog->start_bitmap;
            while (pos < subject_len && !(bm[subject[pos] >> 3] & (uint8_t)(1u << (subject[pos] & 7u)))) pos++;
            if (pos >= subject_len) break;
        }

        if (pos < subject_len && (subject[pos] & 0xC0u) == 0x80u) { pos++; continue; }

        size_t local_ov[2] = { (size_t)-1, (size_t)-1 };
        size_t *use_ov = ((exec_flags & VLCREGEX_NOTEMPTY) && ovector_size < 2) ? local_ov : ovector;
        size_t use_ov_sz = ((exec_flags & VLCREGEX_NOTEMPTY) && ovector_size < 2) ? 2 : ovector_size;
        size_t skip_to = (size_t)-1;
        bool commit_abort = false;
        int rc = -2;
        if (prog->jit && !custom_step_limit && exec_flags == 0) {
            bool can_search = (!prog->starts_bos && !prog->has_literal_prefix);
            rc = vlc_jit_exec_ex((const vlc_jit_prog_t *)prog->jit, prog, subject, subject_len, pos, can_search, use_ov, use_ov_sz, &skip_to, &commit_abort);
            if (can_search && rc == VLC_MATCH_NOMATCH) return VLC_MATCH_NOMATCH;
        }
        if (rc == -2) {
            if (step_limit > 0 && total_steps >= step_limit) {
                return VLC_MATCH_STEP_LIMIT;
            }
            rc = run_from_pos_ex(prog, subject, subject_len, pos, use_ov, use_ov_sz, exec_flags, &total_steps, step_limit, &skip_to, &commit_abort);
        }
        if (rc == VLC_MATCH_OK && (exec_flags & VLCREGEX_NOTEMPTY) && use_ov[0] == use_ov[1]) {
            rc = VLC_MATCH_NOMATCH;
        }
        if (rc != VLC_MATCH_NOMATCH) {
            return rc;
        }
        if (exec_flags & VLCREGEX_ANCHORED) return VLC_MATCH_NOMATCH;
        if (prog->starts_bos) return VLC_MATCH_NOMATCH;
        if (commit_abort) return VLC_MATCH_NOMATCH;
        if (skip_to != (size_t)-1 && skip_to > pos) { pos = skip_to; continue; }
        if (prog->has_lead_plus_skip && pos < subject_len) {
            size_t idx = 1; while (idx < prog->code_len && prog->code[idx].op == VLC_OP_SAVE) idx++;
            const vlc_insn_t *lin = &prog->code[idx]; bool lci = (lin->flags & 1) != 0; size_t adv = pos;
            if (lin->op == VLC_OP_CHAR_PLUS) { while (adv < subject_len && ci_char_eq(subject[adv], lin->ch, lci)) adv++; }
            else if (lin->op == VLC_OP_CLASS_PLUS && lin->class_id < prog->classes_len) {
                const vlc_char_class_t *lcc = &prog->classes[lin->class_id]; size_t st;
                while (adv < subject_len && (st = class_step(lcc, subject, subject_len, adv, lci)) > 0) adv += st;
            }
            if (adv > pos + 1) { pos = adv; continue; }
        }
        pos++;
    }

    return VLC_MATCH_NOMATCH;
}

// --- High-level simplified API implementation ---
struct vlcregex {
    RegexAstResult ast;
    vlc_bytecode_prog_t *prog;
};

vlcregex_t *vlcregex_compile_opts(const char *pattern, size_t pattern_len, uint32_t compile_flags, RegexError *out_err) {
    if (!pattern) {
        if (out_err) { out_err->hasError = 1; out_err->line = 1; out_err->firstColumn = 1; out_err->lastColumn = 1; snprintf(out_err->message, sizeof(out_err->message), "NULL pattern"); }
        return NULL;
    }
    vlcregex_t *re = calloc(1, sizeof(vlcregex_t));
    if (!re) return NULL;
    if (!vlcregex_parse(pattern, pattern_len, &re->ast, out_err)) { free(re); return NULL; }
    re->prog = vlc_regex_compile_ast_flags(&re->ast.arena, re->ast.root, (uint32_t)re->ast.groupCount, re->ast.namedGroups, re->ast.namedGroupCount, compile_flags);
    if (re->prog) re->prog->jit = vlc_jit_compile(re->prog);
    if (!re->prog) {
        if (out_err) { out_err->hasError = 1; out_err->line = 1; out_err->firstColumn = 1; out_err->lastColumn = 1; snprintf(out_err->message, sizeof(out_err->message), "bytecode compilation failed"); }
        vlcregex_ast_free(&re->ast); free(re); return NULL;
    }
    return re;
}

vlcregex_t *vlcregex_compile(const char *pattern, size_t pattern_len, RegexError *out_err) {
    return vlcregex_compile_opts(pattern, pattern_len, VLCREGEX_NONE, out_err);
}

int vlcregex_exec_opts(const vlcregex_t *re, const char *subject, size_t subject_len, size_t start_offset, uint32_t exec_flags, size_t *ovector, size_t ovector_size) {
    if (!re || !re->prog) return VLC_MATCH_ERROR;
    return vlc_vm_exec_opts(re->prog, (const uint8_t *)subject, subject_len, start_offset, exec_flags, ovector, ovector_size);
}

int vlcregex_exec(const vlcregex_t *re, const char *subject, size_t subject_len, size_t start_offset, size_t *ovector, size_t ovector_size) {
    return vlcregex_exec_opts(re, subject, subject_len, start_offset, VLCREGEX_NONE, ovector, ovector_size);
}

static size_t next_utf8_boundary(const uint8_t *s, size_t len, size_t pos) {
    if (pos >= len) return len + 1;
    pos++;
    while (pos < len && (s[pos] & 0xC0u) == 0x80u) pos++;
    return pos;
}

int vlcregex_find_all(const vlcregex_t *re, const char *subject, size_t subject_len, size_t start_offset, uint32_t exec_flags, vlcregex_match_cb cb, void *user_data) {
    if (!re || !re->prog || (!subject && subject_len) || start_offset > subject_len) return VLC_MATCH_ERROR;
    size_t ov_sz = ((size_t)re->ast.groupCount + 1u) * 2u, stack_ov[32];
    bool ov_heap = (ov_sz > 32);
    size_t *ov = ov_heap ? malloc(ov_sz * sizeof(size_t)) : stack_ov;
    if (!ov) return VLC_MATCH_ERROR;
    int count = 0; size_t pos = start_offset; uint32_t cur_flags = exec_flags;
    while (pos <= subject_len) {
        int rc = vlc_vm_exec_opts(re->prog, (const uint8_t *)subject, subject_len, pos, cur_flags, ov, ov_sz);
        if (rc < 0) { if (ov_heap) free(ov); return rc; }
        if (rc == VLC_MATCH_NOMATCH) {
            if ((cur_flags & VLCREGEX_NOTEMPTY) && !(exec_flags & VLCREGEX_NOTEMPTY) && pos < subject_len) { cur_flags = exec_flags; pos = next_utf8_boundary((const uint8_t *)subject, subject_len, pos); continue; }
            break;
        }
        count++;
        if (cb && cb(ov, ov_sz, user_data) != 0) break;
        if (exec_flags & VLCREGEX_ANCHORED) break;
        pos = ov[1];
        cur_flags = (ov[1] > ov[0]) ? exec_flags : (exec_flags | VLCREGEX_NOTEMPTY | VLCREGEX_ANCHORED);
    }
    if (ov_heap) free(ov);
    return count;
}

static bool buf_append(char **buf, size_t *len, size_t *cap, const char *src, size_t n) {
    if (!n) return true;
    if (*len + n + 1 > *cap) {
        size_t nc = *cap ? *cap * 2 : 128;
        while (nc < *len + n + 1) nc *= 2;
        char *nb = realloc(*buf, nc);
        if (!nb) return false;
        *buf = nb; *cap = nc;
    }
    memcpy(*buf + *len, src, n); *len += n; return true;
}

static int resolve_named_slot(const vlcregex_t *re, const char *name, size_t nlen, const size_t *ov, size_t ov_sz) {
    for (int i = 0; i < re->ast.namedGroupCount; i++) {
        const RegexNamedGroup *ng = &re->ast.namedGroups[i];
        if (strlen(ng->name) == nlen && !memcmp(ng->name, name, nlen)) {
            for (int k = ng->count - 1; k >= 0; k--) {
                size_t g = (size_t)ng->groupIds[k];
                if (g * 2 + 1 < ov_sz && ov[g * 2] != (size_t)-1 && ov[g * 2 + 1] != (size_t)-1) return (int)g;
            }
            return ng->count ? ng->groupIds[0] : -1;
        }
    }
    return -1;
}

char *vlcregex_replace(const vlcregex_t *re, const char *subject, size_t subject_len, const char *rep, size_t rep_len, uint32_t exec_flags, bool replace_all, size_t *out_len) {
    if (!re || !re->prog || (!subject && subject_len) || (!rep && rep_len)) return NULL;
    size_t ov_sz = ((size_t)re->ast.groupCount + 1u) * 2u, stack_ov[32];
    bool ov_heap = (ov_sz > 32);
    size_t *ov = ov_heap ? malloc(ov_sz * sizeof(size_t)) : stack_ov;
    if (!ov) return NULL;
    char *res = NULL; size_t rlen = 0, rcap = 0, last_emit = 0, pos = 0; uint32_t cur_flags = exec_flags;
    while (pos <= subject_len) {
        int rc = vlc_vm_exec_opts(re->prog, (const uint8_t *)subject, subject_len, pos, cur_flags, ov, ov_sz);
        if (rc < 0) { free(res); if (ov_heap) free(ov); return NULL; }
        if (rc == VLC_MATCH_NOMATCH) {
            if ((cur_flags & VLCREGEX_NOTEMPTY) && !(exec_flags & VLCREGEX_NOTEMPTY) && pos < subject_len) { cur_flags = exec_flags; pos = next_utf8_boundary((const uint8_t *)subject, subject_len, pos); continue; }
            break;
        }
        if (!buf_append(&res, &rlen, &rcap, subject + last_emit, ov[0] - last_emit)) { free(res); if (ov_heap) free(ov); return NULL; }
        for (size_t i = 0; i < rep_len; ) {
            if (rep[i] == '$' && i + 1 < rep_len) {
                char c = rep[i + 1];
                if (c == '$') { if (!buf_append(&res, &rlen, &rcap, "$", 1)) { free(res); if (ov_heap) free(ov); return NULL; } i += 2; continue; }
                if (c == '&' || c == '0') { if (!buf_append(&res, &rlen, &rcap, subject + ov[0], ov[1] - ov[0])) { free(res); if (ov_heap) free(ov); return NULL; } i += 2; continue; }
                if (c >= '1' && c <= '9') {
                    size_t gid = (size_t)(c - '0'); i += 2;
                    if (i < rep_len && rep[i] >= '0' && rep[i] <= '9') { gid = gid * 10 + (size_t)(rep[i] - '0'); i++; }
                    if (gid * 2 + 1 < ov_sz && ov[gid * 2] != (size_t)-1 && ov[gid * 2 + 1] != (size_t)-1 && !buf_append(&res, &rlen, &rcap, subject + ov[gid * 2], ov[gid * 2 + 1] - ov[gid * 2])) { free(res); if (ov_heap) free(ov); return NULL; }
                    continue;
                }
                if (c == '{' || c == '<') {
                    char cl = (c == '{') ? '}' : '>'; size_t j = i + 2;
                    while (j < rep_len && rep[j] != cl) j++;
                    if (j < rep_len) {
                        size_t nlen = j - (i + 2); const char *nm = rep + i + 2; int gid = 0; bool dig = (nlen > 0);
                        for (size_t d = 0; d < nlen; d++) { if (nm[d] >= '0' && nm[d] <= '9') gid = gid * 10 + (nm[d] - '0'); else dig = false; }
                        if (!dig) gid = resolve_named_slot(re, nm, nlen, ov, ov_sz);
                        if (gid >= 0 && (size_t)gid * 2 + 1 < ov_sz && ov[(size_t)gid * 2] != (size_t)-1 && !buf_append(&res, &rlen, &rcap, subject + ov[(size_t)gid * 2], ov[(size_t)gid * 2 + 1] - ov[(size_t)gid * 2])) { free(res); if (ov_heap) free(ov); return NULL; }
                        i = j + 1; continue;
                    }
                }
            } else if (rep[i] == '\\' && i + 1 < rep_len && rep[i + 1] >= '1' && rep[i + 1] <= '9') {
                size_t gid = (size_t)(rep[i + 1] - '0'); i += 2;
                if (gid * 2 + 1 < ov_sz && ov[gid * 2] != (size_t)-1 && ov[gid * 2 + 1] != (size_t)-1 && !buf_append(&res, &rlen, &rcap, subject + ov[gid * 2], ov[gid * 2 + 1] - ov[gid * 2])) { free(res); if (ov_heap) free(ov); return NULL; }
                continue;
            }
            if (!buf_append(&res, &rlen, &rcap, rep + i, 1)) { free(res); if (ov_heap) free(ov); return NULL; }
            i++;
        }
        last_emit = ov[1];
        if (!replace_all || (exec_flags & VLCREGEX_ANCHORED)) break;
        pos = ov[1]; cur_flags = (ov[1] > ov[0]) ? exec_flags : (exec_flags | VLCREGEX_NOTEMPTY | VLCREGEX_ANCHORED);
    }
    if (!buf_append(&res, &rlen, &rcap, subject + last_emit, subject_len - last_emit)) { free(res); if (ov_heap) free(ov); return NULL; }
    if (!res && !(res = malloc(1))) { if (ov_heap) free(ov); return NULL; }
    res[rlen] = '\0'; if (out_len) *out_len = rlen; if (ov_heap) free(ov); return res;
}

void vlcregex_set_step_limit(vlcregex_t *re, uint64_t max_steps) {
    if (re && re->prog) re->prog->step_limit = max_steps;
}

uint64_t vlcregex_get_step_limit(const vlcregex_t *re) {
    return (re && re->prog) ? re->prog->step_limit : 0;
}

int vlcregex_capture_count(const vlcregex_t *re) { return re ? re->ast.groupCount : -1; }
void vlcregex_free(vlcregex_t *re) { if (!re) return; if (re->prog && re->prog->jit) vlc_jit_free((vlc_jit_prog_t *)re->prog->jit); vlcregex_ast_free(&re->ast); free(re); }
