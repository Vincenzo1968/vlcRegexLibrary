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

#include "vlc_regex_vm.h"

#ifndef VLC_VM_MAX_BACKTRACK_STEPS
#define VLC_VM_MAX_BACKTRACK_STEPS 10000000u
#endif

static bool class_matches_byte(const vlc_char_class_t *cls, uint8_t b);

static inline bool ci_char_eq(uint8_t a, uint8_t b, bool ci) {
    if (a == b) return true;
    if (!ci) return false;
    return tolower((unsigned char)a) == tolower((unsigned char)b);
}

static inline bool ci_class_match(const vlc_char_class_t *cc, uint8_t c, bool ci) {
    if (class_matches_byte(cc, c)) return true;
    if (!ci) return false;
    uint8_t lo = (uint8_t)tolower((unsigned char)c);
    uint8_t up = (uint8_t)toupper((unsigned char)c);
    if (lo != c && class_matches_byte(cc, lo)) return true;
    if (up != c && class_matches_byte(cc, up)) return true;
    return false;
}

/* Word character for \b/\B: ASCII definition (same as PCRE2 default). */
static inline bool is_word_char(uint8_t c) {
    return c == '_' || (c >= '0' && c <= '9') ||
           (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

typedef struct
{
    size_t pc;
    size_t sp;
    size_t *saved_slots;
    uint32_t restore; /* 0 = normal frame; r+1 = restore marks[r] = sp */
} vlc_bt_frame_t;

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

static int run_from_pos(const vlc_bytecode_prog_t *prog,
                        const uint8_t *subject,
                        size_t subject_len,
                        size_t init_sp,
                        size_t *ovector,
                        size_t ovector_size);


static bool class_matches_byte(const vlc_char_class_t *cls, uint8_t b) {
    const uint8_t *raw = (const uint8_t *)cls->bits;
    bool in_set = ((raw[b >> 3] >> (b & 7u)) & 1u) != 0;
    return cls->negated ? !in_set : in_set;
}

static void free_bt_stack(vlc_bt_frame_t *stack, size_t stack_top) {
    for (size_t i = 0; i < stack_top; i++) {
        free(stack[i].saved_slots);
    }
}

static int run_from_pos(const vlc_bytecode_prog_t *prog,
                        const uint8_t *subject,
                        size_t subject_len,
                        size_t init_sp,
                        size_t *ovector,
                        size_t ovector_size) {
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
    const bool need_slot_snap = (prog->capture_count > 0 && ovector_size > 2);

    size_t marks[VLC_MAX_MARKS];
    for (size_t i = 0; i < VLC_MAX_MARKS; i++) marks[i] = (size_t)-1;

    size_t pc = 0;
    size_t sp = init_sp;
    uint32_t steps = 0;

    while (pc < prog->code_len) {
        if (++steps > VLC_VM_MAX_BACKTRACK_STEPS) {
            free_bt_stack(stack, stack_top);
            if (stack_heap) free(stack);
            if (slots_heap) free(slots);
            return VLC_MATCH_ERROR;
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

            case VLC_OP_ANY:
                if (sp < subject_len && subject[sp] != (uint8_t)'\n') {
                    sp++;
                    pc++;
                } else {
                    goto backtrack;
                }
                break;

            case VLC_OP_CLASS: {
                if (sp < subject_len && in->class_id < prog->classes_len &&
                    ci_class_match(&prog->classes[in->class_id], subject[sp], in->flags & 1)) {
                    sp++;
                    pc++;
                } else {
                    goto backtrack;
                }
                break;
            }

            case VLC_OP_CHAR_STAR:
            case VLC_OP_CHAR_PLUS: {
                size_t start_sp = sp;
                size_t min_r = (size_t)in->slot;
                uint8_t ch = in->ch;
                while (sp < subject_len && ci_char_eq(subject[sp], ch, in->flags & 1)) sp++;
                if (sp - start_sp < min_r) goto backtrack;
                bool at_end = (pc + 2 < prog->code_len &&
                               prog->code[pc + 1].op == VLC_OP_SAVE &&
                               prog->code[pc + 1].slot == 1 &&
                               prog->code[pc + 2].op == VLC_OP_MATCH);
                if (!at_end && sp > start_sp + min_r) {
                    for (size_t bsp = start_sp + min_r; bsp < sp; bsp++) {
                        if (stack_top == stack_cap) {
                            size_t new_cap = stack_cap * 2;
                            vlc_bt_frame_t *tmp = stack_heap
                                ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                                : malloc(new_cap * sizeof(vlc_bt_frame_t));
                            if (!tmp) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            if (!stack_heap) { memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t)); stack_heap = true; }
                            stack = tmp; stack_cap = new_cap;
                        }
                        size_t *snap = NULL;
                        if (need_slot_snap) {
                            snap = malloc(slot_count * sizeof(size_t));
                            if (!snap) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            memcpy(snap, slots, ovector_size * sizeof(size_t));
                        }
                        stack[stack_top++] = (vlc_bt_frame_t){ .pc = pc + 1, .sp = bsp, .saved_slots = snap };
                    }
                }
                pc++;
                break;
            }

            case VLC_OP_CLASS_STAR:
            case VLC_OP_CLASS_PLUS: {
                if (in->class_id >= prog->classes_len) goto backtrack;
                const vlc_char_class_t *cc = &prog->classes[in->class_id];
                size_t start_sp = sp;
                size_t min_r = (size_t)in->slot;
                while (sp < subject_len && ci_class_match(cc, subject[sp], in->flags & 1)) sp++;
                if (sp - start_sp < min_r) goto backtrack;
                bool at_end = (pc + 2 < prog->code_len &&
                               prog->code[pc + 1].op == VLC_OP_SAVE &&
                               prog->code[pc + 1].slot == 1 &&
                               prog->code[pc + 2].op == VLC_OP_MATCH);
                if (!at_end && sp > start_sp + min_r) {
                    for (size_t bsp = start_sp + min_r; bsp < sp; bsp++) {
                        if (stack_top == stack_cap) {
                            size_t new_cap = stack_cap * 2;
                            vlc_bt_frame_t *tmp = stack_heap
                                ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                                : malloc(new_cap * sizeof(vlc_bt_frame_t));
                            if (!tmp) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            if (!stack_heap) { memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t)); stack_heap = true; }
                            stack = tmp; stack_cap = new_cap;
                        }
                        size_t *snap = NULL;
                        if (need_slot_snap) {
                            snap = malloc(slot_count * sizeof(size_t));
                            if (!snap) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            memcpy(snap, slots, ovector_size * sizeof(size_t));
                        }
                        stack[stack_top++] = (vlc_bt_frame_t){ .pc = pc + 1, .sp = bsp, .saved_slots = snap };
                    }
                }
                pc++;
                break;
            }

            case VLC_OP_ANY_STAR:
            case VLC_OP_ANY_PLUS: {
                size_t start_sp = sp;
                size_t min_r = (size_t)in->slot;
                if (sp < subject_len) {
                    const uint8_t *nl = memchr(subject + sp, '\n', subject_len - sp);
                    sp = nl ? (size_t)(nl - subject) : subject_len;
                }
                if (sp - start_sp < min_r) goto backtrack;
                bool at_end = (pc + 2 < prog->code_len &&
                               prog->code[pc + 1].op == VLC_OP_SAVE &&
                               prog->code[pc + 1].slot == 1 &&
                               prog->code[pc + 2].op == VLC_OP_MATCH);
                if (!at_end && sp > start_sp + min_r) {
                    for (size_t bsp = start_sp + min_r; bsp < sp; bsp++) {
                        if (stack_top == stack_cap) {
                            size_t new_cap = stack_cap * 2;
                            vlc_bt_frame_t *tmp = stack_heap
                                ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                                : malloc(new_cap * sizeof(vlc_bt_frame_t));
                            if (!tmp) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            if (!stack_heap) { memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t)); stack_heap = true; }
                            stack = tmp; stack_cap = new_cap;
                        }
                        size_t *snap = NULL;
                        if (need_slot_snap) {
                            snap = malloc(slot_count * sizeof(size_t));
                            if (!snap) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            memcpy(snap, slots, ovector_size * sizeof(size_t));
                        }
                        stack[stack_top++] = (vlc_bt_frame_t){ .pc = pc + 1, .sp = bsp, .saved_slots = snap };
                    }
                }
                pc++;
                break;
            }

            case VLC_OP_CHAR_REPEAT: {
                size_t start_sp = sp;
                size_t min_r = (size_t)(in->slot >> 16);
                size_t max_r = (size_t)(in->slot & 0xFFFFu);
                size_t limit = (subject_len - sp < max_r) ? (sp + (subject_len - sp)) : (sp + max_r);
                uint8_t ch = in->ch;
                while (sp < limit && ci_char_eq(subject[sp], ch, in->flags & 1)) sp++;
                if (sp - start_sp < min_r) goto backtrack;
                bool at_end = (pc + 2 < prog->code_len &&
                               prog->code[pc + 1].op == VLC_OP_SAVE &&
                               prog->code[pc + 1].slot == 1 &&
                               prog->code[pc + 2].op == VLC_OP_MATCH);
                if (!at_end && sp > start_sp + min_r) {
                    for (size_t bsp = start_sp + min_r; bsp < sp; bsp++) {
                        if (stack_top == stack_cap) {
                            size_t new_cap = stack_cap * 2;
                            vlc_bt_frame_t *tmp = stack_heap
                                ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                                : malloc(new_cap * sizeof(vlc_bt_frame_t));
                            if (!tmp) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            if (!stack_heap) { memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t)); stack_heap = true; }
                            stack = tmp; stack_cap = new_cap;
                        }
                        size_t *snap = NULL;
                        if (need_slot_snap) {
                            snap = malloc(slot_count * sizeof(size_t));
                            if (!snap) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            memcpy(snap, slots, ovector_size * sizeof(size_t));
                        }
                        stack[stack_top++] = (vlc_bt_frame_t){ .pc = pc + 1, .sp = bsp, .saved_slots = snap };
                    }
                }
                pc++;
                break;
            }

            case VLC_OP_CLASS_REPEAT: {
                if (in->class_id >= prog->classes_len) goto backtrack;
                const vlc_char_class_t *cc = &prog->classes[in->class_id];
                size_t start_sp = sp;
                size_t min_r = (size_t)(in->slot >> 16);
                size_t max_r = (size_t)(in->slot & 0xFFFFu);
                size_t limit = (subject_len - sp < max_r) ? (sp + (subject_len - sp)) : (sp + max_r);
                while (sp < limit && ci_class_match(cc, subject[sp], in->flags & 1)) sp++;
                if (sp - start_sp < min_r) goto backtrack;
                bool at_end = (pc + 2 < prog->code_len &&
                               prog->code[pc + 1].op == VLC_OP_SAVE &&
                               prog->code[pc + 1].slot == 1 &&
                               prog->code[pc + 2].op == VLC_OP_MATCH);
                if (!at_end && sp > start_sp + min_r) {
                    for (size_t bsp = start_sp + min_r; bsp < sp; bsp++) {
                        if (stack_top == stack_cap) {
                            size_t new_cap = stack_cap * 2;
                            vlc_bt_frame_t *tmp = stack_heap
                                ? realloc(stack, new_cap * sizeof(vlc_bt_frame_t))
                                : malloc(new_cap * sizeof(vlc_bt_frame_t));
                            if (!tmp) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            if (!stack_heap) { memcpy(tmp, stack, stack_top * sizeof(vlc_bt_frame_t)); stack_heap = true; }
                            stack = tmp; stack_cap = new_cap;
                        }
                        size_t *snap = NULL;
                        if (need_slot_snap) {
                            snap = malloc(slot_count * sizeof(size_t));
                            if (!snap) {
                                free_bt_stack(stack, stack_top);
                                if (stack_heap) free(stack);
                                if (slots_heap) free(slots);
                                return VLC_MATCH_ERROR;
                            }
                            memcpy(snap, slots, ovector_size * sizeof(size_t));
                        }
                        stack[stack_top++] = (vlc_bt_frame_t){ .pc = pc + 1, .sp = bsp, .saved_slots = snap };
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
                        free_bt_stack(stack, stack_top);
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

                size_t *snap = NULL;
                if (need_slot_snap) {
                    snap = malloc(slot_count * sizeof(size_t));
                    if (!snap) {
                        free_bt_stack(stack, stack_top);
                        if (stack_heap) free(stack);
                        if (slots_heap) free(slots);
                        return VLC_MATCH_ERROR;
                    }
                    memcpy(snap, slots, ovector_size * sizeof(size_t));
                }

                stack[stack_top++] = (vlc_bt_frame_t){
                    .pc = alt_pc,
                    .sp = sp,
                    .saved_slots = snap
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
                    free_bt_stack(stack, stack_top);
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
                        free_bt_stack(stack, stack_top);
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
                if (sp == 0 || (sp > 0 && subject[sp - 1] == (uint8_t)'\n')) {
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

            case VLC_OP_MATCH:
                if (ovector_size > 0) {
                    memcpy(ovector, slots, ovector_size * sizeof(size_t));
                }
                free_bt_stack(stack, stack_top);
                if (stack_heap) free(stack);
                if (slots_heap) free(slots);
                return VLC_MATCH_OK;

            default:
                /* Unknown opcode: defensive error instead of infinite loop. */
                free_bt_stack(stack, stack_top);
                if (stack_heap) free(stack);
                if (slots_heap) free(slots);
                return VLC_MATCH_ERROR;
        }
        continue;

    backtrack:
        if (stack_top == 0) {
            if (stack_heap) free(stack);
            if (slots_heap) free(slots);
            return VLC_MATCH_NOMATCH;
        }
        vlc_bt_frame_t f = stack[--stack_top];
        if (f.restore) {
            marks[f.restore - 1u] = f.sp;
            goto backtrack;
        }
        pc = f.pc;
        sp = f.sp;
        if (ovector_size > 0 && f.saved_slots) {
            memcpy(slots, f.saved_slots, ovector_size * sizeof(size_t));
        }
        if (f.saved_slots) free(f.saved_slots);
    }

    free_bt_stack(stack, stack_top);
    if (stack_heap) free(stack);
    if (slots_heap) free(slots);
    return VLC_MATCH_NOMATCH;
}

static const uint8_t *find_next_candidate(const vlc_bytecode_prog_t *prog,
                                          const uint8_t *subject,
                                          size_t subject_len,
                                          size_t start_pos) {
    if (!prog->has_literal_prefix || prog->literal_prefix_len == 0) {
        return subject + start_pos;
    }

    const uint8_t first = prog->literal_prefix[0];
    const size_t plen = prog->literal_prefix_len;
    size_t pos = start_pos;

    while (pos < subject_len) {
        const uint8_t *hit = memchr(subject + pos, (int)first, subject_len - pos);
        if (!hit) {
            return subject + subject_len;
        }
        size_t idx = (size_t)(hit - subject);
        if (plen == 1) {
            return hit;
        }
        if (idx + plen <= subject_len &&
            memcmp(hit, prog->literal_prefix, plen) == 0) {
            return hit;
        }
        pos = idx + 1;
    }

    return subject + subject_len;
}

int vlc_vm_exec(const vlc_bytecode_prog_t *prog,
                const uint8_t *subject,
                size_t subject_len,
                size_t start_offset,
                size_t *ovector,
                size_t ovector_size) {
    if (!prog || (!subject && subject_len > 0) || start_offset > subject_len) {
        return VLC_MATCH_ERROR;
    }

    if (prog->needs_ast_fallback) {
        return vlc_ast_match_fallback(prog->ast_root, subject, subject_len,
                                      start_offset, ovector, ovector_size);
    }

    // Direct fast-path for pure string literals (es. "ERROR")
    if (prog->is_pure_literal && prog->has_literal_prefix && prog->literal_prefix_len > 0) {
        if (start_offset >= subject_len) return VLC_MATCH_NOMATCH;
        const uint8_t *cand = find_next_candidate(prog, subject, subject_len, start_offset);
        size_t s0 = (size_t)(cand - subject);
        if (s0 + prog->literal_prefix_len > subject_len) return VLC_MATCH_NOMATCH;
        if (ovector_size > 0) ovector[0] = s0;
        if (ovector_size > 1) ovector[1] = s0 + prog->literal_prefix_len;
        for (size_t k = 2; k < ovector_size; k++) ovector[k] = (size_t)-1;
        return VLC_MATCH_OK;
    }

    // Direct fast-path for repeated single-atom patterns: SAVE 0 -> CHAR_PLUS|CLASS_PLUS -> SAVE 1 -> MATCH */
    if (!prog->has_ci &&
        prog->code_len == 4 &&
        prog->code[0].op == VLC_OP_SAVE && prog->code[0].slot == 0 &&
        prog->code[2].op == VLC_OP_SAVE && prog->code[2].slot == 1 &&
        prog->code[3].op == VLC_OP_MATCH) {
        const vlc_insn_t *in = &prog->code[1];
        size_t min_r = (size_t)in->slot;
        if (in->op == VLC_OP_CHAR_PLUS) {
            uint8_t ch = in->ch;
            size_t pos = start_offset;
            while (pos < subject_len) {
                const uint8_t *hit = memchr(subject + pos, (int)ch, subject_len - pos);
                if (!hit) return VLC_MATCH_NOMATCH;
                size_t s0 = (size_t)(hit - subject);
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
            while (pos < subject_len) {
                while (pos < subject_len && !class_matches_byte(cc, subject[pos])) pos++;
                if (pos >= subject_len) return VLC_MATCH_NOMATCH;
                size_t s0 = pos;
                pos++;
                while (pos < subject_len && class_matches_byte(cc, subject[pos])) pos++;
                if (pos - s0 >= min_r) {
                    if (ovector_size > 0) ovector[0] = s0;
                    if (ovector_size > 1) ovector[1] = pos;
                    for (size_t k = 2; k < ovector_size; k++) ovector[k] = (size_t)-1;
                    return VLC_MATCH_OK;
                }
            }
            return VLC_MATCH_NOMATCH;
        }
    }

    size_t pos = start_offset;
    while (pos <= subject_len) {
        if (prog->has_literal_prefix && prog->literal_prefix_len > 0 && pos < subject_len) {
            const uint8_t *cand = find_next_candidate(prog, subject, subject_len, pos);
            pos = (size_t)(cand - subject);
            if (pos >= subject_len) {
                break;
            }
        } else if (prog->has_start_bitmap && pos < subject_len) {
            const uint8_t *bm = prog->start_bitmap;
            while (pos < subject_len && !(bm[subject[pos] >> 3] & (uint8_t)(1u << (subject[pos] & 7u)))) pos++;
            if (pos >= subject_len) break;
        }

        int rc = run_from_pos(prog, subject, subject_len, pos, ovector, ovector_size);
        if (rc != VLC_MATCH_NOMATCH) {
            return rc;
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

vlcregex_t *vlcregex_compile(const char *pattern,
                             size_t pattern_len,
                             RegexError *out_err) {
    if (!pattern) return NULL;
    vlcregex_t *re = calloc(1, sizeof(vlcregex_t));
    if (!re) return NULL;

    if (!vlcregex_parse(pattern, pattern_len, &re->ast, out_err)) {
        free(re);
        return NULL;
    }

    re->prog = vlc_regex_compile_ast(&re->ast.arena, re->ast.root,
                                     (uint32_t)re->ast.groupCount);
    if (!re->prog) {
        if (out_err) {
            out_err->hasError = 1;
            out_err->line = 1;
            out_err->firstColumn = 1;
            out_err->lastColumn = 1;
            snprintf(out_err->message, sizeof(out_err->message), "bytecode compilation failed");
        }
        vlcregex_ast_free(&re->ast);
        free(re);
        return NULL;
    }

    return re;
}

int vlcregex_exec(const vlcregex_t *re,
                  const char *subject,
                  size_t subject_len,
                  size_t start_offset,
                  size_t *ovector,
                  size_t ovector_size) {
    if (!re || !re->prog) return VLC_MATCH_ERROR;
    return vlc_vm_exec(re->prog, (const uint8_t *)subject, subject_len,
                       start_offset, ovector, ovector_size);
}

int vlcregex_capture_count(const vlcregex_t *re) {
    return re ? re->ast.groupCount : -1;
}

void vlcregex_free(vlcregex_t *re) {
    if (!re) return;
    vlcregex_ast_free(&re->ast);
    free(re);
}
