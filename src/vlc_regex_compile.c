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

#include "vlcregex.h"

static void *prog_alloc(vlc_bytecode_prog_t *p, size_t sz) {
    if (!p || !p->arena || sz == 0) {
        if (p) p->compile_error = true;
        return NULL;
    }
    void *ptr = arenaAlloc(p->arena, sz);
    if (!ptr) p->compile_error = true;
    return ptr;
}

typedef struct { uint32_t r[2 * VLC_MAX_CLASS_RANGES]; uint32_t n; int p[VLC_MAX_CLASS_PROPS]; uint32_t np; } rng_t;

static bool rng_add(rng_t *g, uint32_t lo, uint32_t hi) {
    if (!g || g->n >= VLC_MAX_CLASS_RANGES) return false;
    g->r[2 * g->n] = lo; g->r[2 * g->n + 1] = hi; g->n++;
    return true;
}

static size_t utf8_encode(uint32_t cp, uint8_t out[4]) {
    if (cp < 0x80u) { out[0] = (uint8_t)cp; return 1; }
    if (cp < 0x800u) { out[0] = (uint8_t)(0xC0u | (cp >> 6)); out[1] = (uint8_t)(0x80u | (cp & 0x3Fu)); return 2; }
    if (cp >= 0xD800u && cp <= 0xDFFFu) return 0;
    if (cp < 0x10000u) {
        out[0] = (uint8_t)(0xE0u | (cp >> 12)); out[1] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (uint8_t)(0x80u | (cp & 0x3Fu)); return 3;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = (uint8_t)(0xF0u | (cp >> 18)); out[1] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu)); out[3] = (uint8_t)(0x80u | (cp & 0x3Fu)); return 4;
    }
    return 0;
}

static void fill_posix_bits(uint8_t bits[32], int kind);
static bool fill_special_shorthand(uint8_t bits[32], unsigned char c, bool *out_neg) {
    if (out_neg) *out_neg = false;
    switch (c) {
        case 'd': fill_posix_bits(bits, AST_POSIX_DIGIT); return true;
        case 'D': fill_posix_bits(bits, AST_POSIX_DIGIT); if (out_neg) *out_neg = true; return true;
        case 'w': fill_posix_bits(bits, AST_POSIX_WORD);  return true;
        case 'W': fill_posix_bits(bits, AST_POSIX_WORD);  if (out_neg) *out_neg = true; return true;
        case 's': fill_posix_bits(bits, AST_POSIX_SPACE); return true;
        case 'S': fill_posix_bits(bits, AST_POSIX_SPACE); if (out_neg) *out_neg = true; return true;
        default: return false;
    }
}

/* Apply inline flag string to case-insensitive state. Handles "i", "-i",
   "im-s", "i-i" (last occurrence wins). */
static bool apply_icase_flag(const char *flags, bool current) {
    if (!flags) return current;
    bool result = current, neg = false;
    for (const char *p = flags; *p; p++) {
        if (*p == '-') { neg = true; continue; }
        if (*p == 'i') result = !neg;
        neg = false;
    }
    return result;
}

/* Applies the s (dotall) and m (multiline) letters of an inline flag string. */
static uint8_t apply_sm_flags(const char *flags, uint8_t current) {
    if (!flags) return current;
    uint8_t r = current; bool neg = false;
    for (const char *q = flags; *q; q++) {
        if (*q == '-') { neg = true; continue; }
        if (*q == 's') r = neg ? (uint8_t)(r & ~1u) : (uint8_t)(r | 1u);
        if (*q == 'm') r = neg ? (uint8_t)(r & ~2u) : (uint8_t)(r | 2u);
        neg = false;
    }
    return r;
}

static bool get_node_byte_ctx(const nodeType *node, uint8_t *out_b, bool in_set) {
    if (!node || node->type != typeCon) return false;
    if (node->type1 == AST_SPECIALCHAR) {
        unsigned char c = (unsigned char)node->u.con.value.cVal;
        if (strchr("dDwWsShHVRNX", c) != NULL) return false;
        if (!in_set && (c == 'b' || c == 'B' || c == '<' || c == '>')) return false;
        if (node->hasCodepoint && node->codepoint <= 0x7Fu) {
            *out_b = (uint8_t)node->codepoint;
            return true;
        }
        *out_b = (uint8_t)c;
        return true;
    }
    if (node->hasCodepoint && node->codepoint <= 0x7Fu) {
        *out_b = (uint8_t)node->codepoint;
        return true;
    }
    return false;
}
/* Literal code point >= U+0080 (matched as a multi-byte UTF-8 sequence). */
static bool get_node_cp(const nodeType *node, uint32_t *out_cp) {
    if (!node || node->type != typeCon || node->type1 == AST_SPECIALCHAR) return false;
    if (node->hasCodepoint && node->codepoint >= 0x80u) { *out_cp = node->codepoint; return true; }
    return false;
}

static bool get_node_byte(const nodeType *node, uint8_t *out_b) {
    return get_node_byte_ctx(node, out_b, false);
}

static void set_bit(uint8_t bits[32], uint8_t b) {
    bits[b >> 3] |= (uint8_t)(1u << (b & 7u));
}

static void fill_posix_bits(uint8_t bits[32], int kind) {
    for (int c = 0; c < 256; c++) {
        bool m = false;
        switch (kind) {
            case AST_POSIX_DIGIT:  m = (c >= '0' && c <= '9'); break;
            case AST_POSIX_LOWER:  m = (c >= 'a' && c <= 'z'); break;
            case AST_POSIX_UPPER:  m = (c >= 'A' && c <= 'Z'); break;
            case AST_POSIX_ALPHA:  m = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); break;
            case AST_POSIX_ALNUM:  m = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); break;
            case AST_POSIX_WORD:   m = (c == '_') || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); break;
            case AST_POSIX_SPACE:  m = (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'); break;
            case AST_POSIX_BLANK:  m = (c == ' ' || c == '\t'); break;
            case AST_POSIX_XDIGIT: m = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); break;
            case AST_POSIX_ASCII:  m = (c >= 0 && c <= 127); break;
            case AST_POSIX_CNTRL:  m = (c >= 0 && c <= 31) || (c == 127); break;
            case AST_POSIX_GRAPH:  m = (c >= 33 && c <= 126); break;
            case AST_POSIX_PRINT:  m = (c >= 32 && c <= 126); break;
            case AST_POSIX_PUNCT:  m = (c >= 33 && c <= 47) || (c >= 58 && c <= 64) || (c >= 91 && c <= 96) || (c >= 123 && c <= 126); break;
            default: break;
        }
        if (m) set_bit(bits, (uint8_t)c);
    }
}

static bool collect_set_bits(const nodeType *node, uint8_t bits[32], rng_t *g) {
    if (!node) return false;
    if (node->type == typeOpr) {
        if (node->type1 == AST_SET_ITEMS && node->u.opr.nops == 2) {
            return collect_set_bits(node->u.opr.op[0], bits, g) &&
                   collect_set_bits(node->u.opr.op[1], bits, g);
        }
        if (node->type1 == AST_RANGE && node->u.opr.nops == 2) {
            uint32_t a = 0, b = 0; uint8_t t = 0;
            if (get_node_byte_ctx(node->u.opr.op[0], &t, true)) a = t;
            else if (!get_node_cp(node->u.opr.op[0], &a)) return false;
            if (get_node_byte_ctx(node->u.opr.op[1], &t, true)) b = t;
            else if (!get_node_cp(node->u.opr.op[1], &b)) return false;
            if (a > b || b > 0x10FFFFu) return false;
            for (uint32_t c = a; c <= b && c < 0x80u; c++) set_bit(bits, (uint8_t)c);
            if (b >= 0x80u) return rng_add(g, a < 0x80u ? 0x80u : a, b);
            return true;
        }
        return false;
    }
    uint8_t ch = 0;
    if (get_node_byte_ctx(node, &ch, true)) { set_bit(bits, ch); return true; }
    { uint32_t cp = 0; if (get_node_cp(node, &cp)) return cp <= 0x10FFFFu && rng_add(g, cp, cp); }
    if (node->type == typeCon && node->type1 == AST_SPECIALCHAR) {
        uint8_t tmp[32] = {0}; bool neg = false;
        if (fill_special_shorthand(tmp, (unsigned char)node->u.con.value.cVal, &neg)) {
            for (int i = 0; i < 32; i++) bits[i] |= neg ? (uint8_t)~tmp[i] : tmp[i];
            if (neg) return rng_add(g, 0x80u, 0x10FFFFu); /* \D \W \S: every non-ASCII character */
            return true;
        }
    }
    if (node->type == typeCon && node->type1 == AST_UNICODE_PROP) {
        int pid = node->u.con.value.iVal;
        for (uint32_t c = 0; c < 0x80u; c++) if (unicode_prop_match(pid, c)) set_bit(bits, (uint8_t)c);
        if (!g || g->np >= VLC_MAX_CLASS_PROPS) return false;
        g->p[g->np++] = pid; return true;
    }
    if (node->type == typeCon && (node->type1 == AST_UNICODE_SCRIPT || node->type1 == AST_UNICODE_SCRIPT_NEG)) {
        int sid = unicode_script_id(node->u.con.value.strVal);
        if (sid < 0) return false;
        if (node->type1 == AST_UNICODE_SCRIPT_NEG) sid = -sid;
        for (uint32_t c = 0; c < 0x80u; c++) if (unicode_prop_match(sid, c)) set_bit(bits, (uint8_t)c);
        if (!g || g->np >= VLC_MAX_CLASS_PROPS) return false;
        g->p[g->np++] = sid; return true;
    }
    if (node->type == typeCon && (node->type1 == AST_UNICODE_BLOCK || node->type1 == AST_UNICODE_BLOCK_NEG)) {
        const UnicodeBlockInfo *bi = findUnicodeBlock(node->u.con.value.strVal);
        if (!bi) return false;
        uint32_t lo = (uint32_t)strtoul(bi->from + 2, NULL, 16), hi = (uint32_t)strtoul(bi->to + 2, NULL, 16);
        if (node->type1 == AST_UNICODE_BLOCK) {
            for (uint32_t c = lo; c <= hi && c < 0x80u; c++) set_bit(bits, (uint8_t)c);
            return (hi < 0x80u) ? true : rng_add(g, lo < 0x80u ? 0x80u : lo, hi);
        } else {
            for (uint32_t c = 0; c < 0x80u; c++) if (c < lo || c > hi) set_bit(bits, (uint8_t)c);
            if (lo > 0x80u && !rng_add(g, 0x80u, lo - 1u)) return false;
            return (hi >= 0x10FFFFu) ? true : rng_add(g, hi < 0x80u ? 0x80u : (hi + 1u), 0x10FFFFu);
        }
    }
    switch (node->type1) {
        case AST_POSIX_DIGIT: case AST_POSIX_LOWER: case AST_POSIX_UPPER:
        case AST_POSIX_ALPHA: case AST_POSIX_ALNUM: case AST_POSIX_WORD:
        case AST_POSIX_SPACE: case AST_POSIX_BLANK: case AST_POSIX_XDIGIT:
        case AST_POSIX_ASCII: case AST_POSIX_CNTRL: case AST_POSIX_GRAPH:
        case AST_POSIX_PRINT: case AST_POSIX_PUNCT:
            fill_posix_bits(bits, node->type1);
            return true;
        default: return false;
    }
}

static bool extract_prefix_rec(const nodeType *node, uint8_t *buf, size_t cap, size_t *out_len, bool *hit_stop) {
    if (!node || *hit_stop || *out_len >= cap) { *hit_stop = true; return (*out_len > 0); }
    uint8_t b = 0;
    if (get_node_byte(node, &b)) { buf[(*out_len)++] = b; return true; }
    { uint32_t cp = 0; uint8_t e[4];
      if (get_node_cp(node, &cp)) {
          size_t n = utf8_encode(cp, e);
          if (n == 0 || *out_len + n > cap) { *hit_stop = true; return (*out_len > 0); }
          memcpy(buf + *out_len, e, n); *out_len += n; return true;
      } }
    if (node->type != typeOpr) {
        if (node->type1 == AST_INLINE_FLAGS && *out_len == 0) return true; /* leading (?i)/(?s)/... : transparent */
        if (node->type1 != AST_EMPTY) *hit_stop = true;
        return (*out_len > 0);
    }
    switch (node->type1) {
        case AST_GROUP: case AST_NAMED_GROUP: case AST_NONCAP_GROUP: case AST_ATOMIC_GROUP:
            if (node->u.opr.nops >= 1) return extract_prefix_rec(node->u.opr.op[node->u.opr.nops - 1], buf, cap, out_len, hit_stop);
            *hit_stop = true; return (*out_len > 0);
        case AST_CONCATENATION:
            if (node->u.opr.nops == 2) {
                if (!extract_prefix_rec(node->u.opr.op[0], buf, cap, out_len, hit_stop)) return (*out_len > 0);
                if (!*hit_stop) extract_prefix_rec(node->u.opr.op[1], buf, cap, out_len, hit_stop);
            }
            return (*out_len > 0);
        case AST_PLUS: case AST_LAZY_PLUS: case AST_POSSESSIVE_PLUS:
            if (node->u.opr.nops >= 1) extract_prefix_rec(node->u.opr.op[0], buf, cap, out_len, hit_stop);
            *hit_stop = true; return (*out_len > 0);
        case AST_REPRANGE: case AST_LAZY_REPRANGE: case AST_POSSESSIVE_REPRANGE:
            if (node->u.opr.nops == 3 && node->u.opr.op[0]->u.con.value.iVal >= 1) {
                extract_prefix_rec(node->u.opr.op[2], buf, cap, out_len, hit_stop);
                if (node->u.opr.op[0]->u.con.value.iVal != 1 || node->u.opr.op[1]->u.con.value.iVal != 1) *hit_stop = true;
                return (*out_len > 0);
            }
            *hit_stop = true; return (*out_len > 0);
        case AST_OR:
            if (node->u.opr.nops == 2) {
                uint8_t lbuf[VLC_MAX_LITERAL_PREFIX], rbuf[VLC_MAX_LITERAL_PREFIX];
                size_t llen = 0, rlen = 0, i = 0; bool ls = false, rs = false;
                extract_prefix_rec(node->u.opr.op[0], lbuf, cap, &llen, &ls);
                extract_prefix_rec(node->u.opr.op[1], rbuf, cap, &rlen, &rs);
                size_t common = (llen < rlen) ? llen : rlen;
                while (i < common && lbuf[i] == rbuf[i] && *out_len < cap) buf[(*out_len)++] = lbuf[i++];
                *hit_stop = true; return (i > 0);
            }
            *hit_stop = true; return (*out_len > 0);
        default: *hit_stop = true; return (*out_len > 0);
    }
}

static void set_ci_ascii_bit(uint8_t bits[32], uint8_t b, bool ci) {
    set_bit(bits, b);
    if (ci) {
        uint8_t l = (uint8_t)(b | 0x20u);
        if (l >= 'a' && l <= 'z') {
            set_bit(bits, l);
            set_bit(bits, (uint8_t)(l ^ 0x20u));
        }
    }
}

static bool compute_start_bits_ci(const nodeType *node, uint8_t bits[32], bool *ci) {
    if (!node) return false;
    uint8_t b = 0;
    if (get_node_byte(node, &b)) { set_ci_ascii_bit(bits, b, *ci); return true; }
    { uint32_t cp = 0; uint8_t e[4];
      if (get_node_cp(node, &cp)) {
          if (utf8_encode(cp, e) == 0) return false;
          set_bit(bits, e[0]);
          if (*ci) {
              uint32_t fcp = unicode_case_fold(cp);
              if (fcp < 0x80u) set_ci_ascii_bit(bits, (uint8_t)fcp, true);
              else if (fcp != cp && utf8_encode(fcp, e) > 0) set_bit(bits, e[0]);
          }
          return true;
      } }
    if (node->type == typeCon) {
        if (node->type1 == AST_SPECIALCHAR) {
            uint8_t tmp[32] = {0}; bool neg = false;
            if (fill_special_shorthand(tmp, (unsigned char)node->u.con.value.cVal, &neg)) {
                for (int i = 0; i < 32; i++) bits[i] |= neg ? (uint8_t)~tmp[i] : tmp[i];
                return true;
            }
        }
        switch (node->type1) {
            case AST_POSIX_DIGIT: case AST_POSIX_LOWER: case AST_POSIX_UPPER:
            case AST_POSIX_ALPHA: case AST_POSIX_ALNUM: case AST_POSIX_WORD:
            case AST_POSIX_SPACE: case AST_POSIX_BLANK: case AST_POSIX_XDIGIT:
            case AST_POSIX_ASCII: case AST_POSIX_CNTRL: case AST_POSIX_GRAPH:
            case AST_POSIX_PRINT: case AST_POSIX_PUNCT:
                fill_posix_bits(bits, node->type1);
                if (*ci) {
                    for (uint8_t c = 'a'; c <= 'z'; c++) {
                        if ((bits[c >> 3] & (1u << (c & 7u))) || (bits[(c ^ 0x20u) >> 3] & (1u << ((c ^ 0x20u) & 7u)))) {
                            set_bit(bits, c); set_bit(bits, (uint8_t)(c ^ 0x20u));
                        }
                    }
                }
                return true;
            case AST_UNICODE_PROP: {
                int pid = node->u.con.value.iVal;
                for (uint32_t ch = 0; ch < 0x80u; ch++) if (unicode_prop_match(pid, ch)) set_bit(bits, (uint8_t)ch);
                for (int b2 = 0xC2; b2 <= 0xF4; b2++) set_bit(bits, (uint8_t)b2);
                return true;
            }
            default: return false;
        }
    }
    switch (node->type1) {
        case AST_GROUP: case AST_NAMED_GROUP: case AST_NONCAP_GROUP: case AST_ATOMIC_GROUP: {
            bool saved = *ci;
            bool ok = node->u.opr.nops >= 1 && compute_start_bits_ci(node->u.opr.op[node->u.opr.nops - 1], bits, ci);
            *ci = saved;
            return ok;
        }
        case AST_FLAGS_GROUP: {
            bool saved = *ci;
            const nodeType *fn = node->u.opr.op[0];
            if (fn && fn->type == typeCon && fn->type1 == AST_INLINE_FLAGS)
                *ci = apply_icase_flag(fn->u.con.value.strVal, *ci);
            bool ok = compute_start_bits_ci(node->u.opr.op[1], bits, ci);
            *ci = saved;
            return ok;
        }
        case AST_CONCATENATION:
            if (node->u.opr.nops != 2) return false;
            if (node->u.opr.op[0] && node->u.opr.op[0]->type == typeCon && node->u.opr.op[0]->type1 == AST_INLINE_FLAGS) {
                *ci = apply_icase_flag(node->u.opr.op[0]->u.con.value.strVal, *ci);
                return compute_start_bits_ci(node->u.opr.op[1], bits, ci);
            }
            return compute_start_bits_ci(node->u.opr.op[0], bits, ci);
        case AST_PLUS: case AST_LAZY_PLUS: case AST_POSSESSIVE_PLUS:
            return node->u.opr.nops >= 1 && compute_start_bits_ci(node->u.opr.op[0], bits, ci);
        case AST_REPRANGE: case AST_LAZY_REPRANGE: case AST_POSSESSIVE_REPRANGE:
            return node->u.opr.nops == 3 && node->u.opr.op[0]->u.con.value.iVal >= 1 &&
                   compute_start_bits_ci(node->u.opr.op[2], bits, ci);
        case AST_OR: {
            if (node->u.opr.nops != 2) return false;
            uint8_t lb[32] = {0}, rb[32] = {0}; bool lci = *ci, rci = *ci;
            if (!compute_start_bits_ci(node->u.opr.op[0], lb, &lci) || !compute_start_bits_ci(node->u.opr.op[1], rb, &rci)) return false;
            for (int i = 0; i < 32; i++) bits[i] |= (uint8_t)(lb[i] | rb[i]);
            return true;
        }
        case AST_POSITIVE_SET: case AST_NEGATIVE_SET: {
            uint8_t tmp[32] = {0}; rng_t g; g.n = 0; g.np = 0;
            if (!collect_set_bits(node->u.opr.op[0], tmp, &g)) return false;
            bool neg = (node->type1 == AST_NEGATIVE_SET);
            if (*ci) {
                for (uint8_t c = 'a'; c <= 'z'; c++) {
                    if ((tmp[c >> 3] & (1u << (c & 7u))) || (tmp[(c ^ 0x20u) >> 3] & (1u << ((c ^ 0x20u) & 7u)))) {
                        set_bit(tmp, c); set_bit(tmp, (uint8_t)(c ^ 0x20u));
                    }
                }
            }
            for (int i = 0; i < 32; i++) bits[i] |= neg ? (uint8_t)~tmp[i] : tmp[i];
            if (neg) { for (int b2 = 0x80; b2 <= 0xFF; b2++) set_bit(bits, (uint8_t)b2); }
            else if (g.n > 0 || g.np > 0 || *ci) { for (int b2 = 0xC2; b2 <= 0xF4; b2++) set_bit(bits, (uint8_t)b2); }
            return true;
        }
        default: return false;
    }
}

static void analyze_prefix(vlc_bytecode_prog_t *p, const nodeType *root) {
    p->literal_prefix_len = 0; p->has_literal_prefix = false; p->is_pure_literal = false;
    p->has_start_bitmap = false; memset(p->start_bitmap, 0, sizeof(p->start_bitmap));
    p->anchored_bol = (root && (root->type1 == AST_ANCHOR_BEGIN || root->type1 == AST_ANCHOR_STR_BEGIN));
    if (!root || p->anchored_bol) return;
    size_t plen = 0; bool stop = false;
    if (extract_prefix_rec(root, p->literal_prefix, VLC_MAX_LITERAL_PREFIX, &plen, &stop) && plen > 0) {
        p->literal_prefix_len = plen; p->has_literal_prefix = true;
        if (!stop && p->capture_count == 0) p->is_pure_literal = true;
    }
    bool start_ci = (p->initial_flags & 1u) != 0;
    if (!p->has_literal_prefix && compute_start_bits_ci(root, p->start_bitmap, &start_ci)) {
        p->has_start_bitmap = true;
    }
}

static int32_t emit_insn(vlc_bytecode_prog_t *p, vlc_op_t op, int32_t target, uint32_t slot, uint32_t class_id, uint8_t ch) {
    if (!p || p->compile_error) return -1;
    if (p->code_len == p->code_cap) {
        size_t new_cap = (p->code_cap == 0) ? 64 : p->code_cap * 2;
        vlc_insn_t *new_code = prog_alloc(p, new_cap * sizeof(vlc_insn_t));
        if (!new_code) return -1;
        if (p->code_len > 0) memcpy(new_code, p->code, p->code_len * sizeof(vlc_insn_t));
        p->code = new_code; p->code_cap = new_cap;
    }
    int32_t idx = (int32_t)p->code_len;
    p->code[p->code_len++] = (vlc_insn_t){ .op = op, .target = target, .slot = slot, .class_id = class_id, .ch = ch, .flags = (uint8_t)((p->case_insensitive ? 1 : 0) | ((p->flags_sm & 1) ? 2 : 0)) };
    return idx;
}

static uint32_t add_char_class_r(vlc_bytecode_prog_t *p, const uint8_t bits[32], bool negated, const rng_t *g) {
    uint32_t nr = g ? g->n : 0, np = g ? g->np : 0; bool ci = p->case_insensitive;
    for (size_t i = 0; i < p->classes_len; i++) {
        if (nr == 0 && np == 0 && p->classes[i].nranges == 0 && p->classes[i].nuprops == 0 &&
            p->classes[i].negated == negated && p->classes[i].has_ci_ranges == ci &&
            memcmp(p->classes[i].bits, bits, sizeof(p->classes[i].bits)) == 0) {
            return (uint32_t)i;
        }
    }
    if (p->classes_len == p->classes_cap) {
        size_t new_cap = (p->classes_cap == 0) ? 16 : p->classes_cap * 2;
        vlc_char_class_t *new_cls = prog_alloc(p, new_cap * sizeof(vlc_char_class_t));
        if (!new_cls) return 0;
        if (p->classes_len > 0) memcpy(new_cls, p->classes, p->classes_len * sizeof(vlc_char_class_t));
        p->classes = new_cls; p->classes_cap = new_cap;
    }
    uint32_t id = (uint32_t)p->classes_len++;
    vlc_char_class_t *c = &p->classes[id];
    memset(c, 0, sizeof(*c)); c->negated = negated; c->has_ci_ranges = ci; memcpy(c->bits, bits, sizeof(c->bits));
    /* only the ASCII part of the bitmap is meaningful */
    c->bits[4] = c->bits[5] = c->bits[6] = c->bits[7] = 0;
    for (int b = 0; b < 256; b++) {
        if (b >= 0x80) c->tab[b] = 2;
        else c->tab[b] = (uint8_t)((((bits[b >> 3] >> (b & 7)) & 1) != 0) != negated);
    }
    for (int b = 0; b < 256; b++) {
        if (b >= 0x80) c->ci_tab[b] = 2;
        else {
            bool in = ((bits[b >> 3] >> (b & 7)) & 1) != 0;
            int l = b | 0x20;
            if (!in && l >= 'a' && l <= 'z') { int o = b ^ 0x20; in = ((bits[o >> 3] >> (o & 7)) & 1) != 0; }
            c->ci_tab[b] = (uint8_t)(in != negated);
        }
    }
    if (nr > 0) {
        uint32_t *rr = prog_alloc(p, (size_t)nr * 2u * sizeof(uint32_t));
        if (!rr) return 0;
        memcpy(rr, g->r, (size_t)nr * 2u * sizeof(uint32_t));
        c->ranges = rr; c->nranges = nr;
    }
    if (np > 0) {
        memcpy(c->uprops, g->p, (size_t)np * sizeof(int)); c->nuprops = np;
        for (int b = 0; b < 0x80; b++) {
            bool in = ((c->bits[b >> 3] >> (b & 7)) & 1) != 0;
            for (uint32_t k = 0; !in && k < np; k++) if (unicode_prop_match(c->uprops[k], (uint32_t)b)) in = true;
            c->tab[b] = (uint8_t)(in != negated);
            int l = b | 0x20, o = b ^ 0x20;
            bool in_ci = in || (l >= 'a' && l <= 'z' && (((c->bits[o >> 3] >> (o & 7)) & 1) != 0));
            for (uint32_t k = 0; !in_ci && l >= 'a' && l <= 'z' && k < np; k++) if (unicode_prop_match(c->uprops[k], (uint32_t)o)) in_ci = true;
            c->ci_tab[b] = (uint8_t)(in_ci != negated);
        }
    }
    return id;
}

static uint32_t add_char_class(vlc_bytecode_prog_t *p, const uint8_t bits[32], bool negated) {
    return add_char_class_r(p, bits, negated, NULL);
}

static void patch_target(vlc_bytecode_prog_t *p, int32_t insn_idx, int32_t new_target) {
    if (!p || p->compile_error || insn_idx < 0 || (size_t)insn_idx >= p->code_len) return;
    p->code[insn_idx].target = new_target;
}

static bool node_nullable(const nodeType *n);
static bool extract_required_char(const nodeType *n, uint8_t *b) {
    if (!n) return false;
    if (get_node_byte(n, b)) return true;
    if (n->type != typeOpr) return false;
    if (n->type1 == AST_CONCATENATION && n->u.opr.nops == 2) {
        if (n->u.opr.op[0] && n->u.opr.op[0]->type == typeCon && n->u.opr.op[0]->type1 == AST_BACKTRACK_VERB)
            return extract_required_char(n->u.opr.op[0], b);
        uint8_t b0 = 0, b1 = 0;
        bool h1 = extract_required_char(n->u.opr.op[1], &b1);
        bool h0 = extract_required_char(n->u.opr.op[0], &b0);
        if (h0 && h1) {
            int p0 = (b0 == '@') ? 3 : ((b0 == ':' || b0 == '/' || b0 == '%' || b0 == '+') ? 2 : ((b0 == '-' || b0 == '_' || b0 == '.') ? 1 : 0));
            int p1 = (b1 == '@') ? 3 : ((b1 == ':' || b1 == '/' || b1 == '%' || b1 == '+') ? 2 : ((b1 == '-' || b1 == '_' || b1 == '.') ? 1 : 0));
            *b = (p0 > p1) ? b0 : b1;
            return true;
        }
        if (h1) { *b = b1; return true; }
        if (h0 && node_nullable(n->u.opr.op[1])) { *b = b0; return true; }
        return false;
    }
    if (n->type1 == AST_GROUP || n->type1 == AST_NAMED_GROUP || n->type1 == AST_NONCAP_GROUP || n->type1 == AST_ATOMIC_GROUP)
        return n->u.opr.nops >= 1 && extract_required_char(n->u.opr.op[n->u.opr.nops - 1], b);
    if (n->type1 == AST_PLUS || n->type1 == AST_LAZY_PLUS || n->type1 == AST_POSSESSIVE_PLUS)
        return n->u.opr.nops >= 1 && extract_required_char(n->u.opr.op[0], b);
    if ((n->type1 == AST_REPRANGE || n->type1 == AST_LAZY_REPRANGE || n->type1 == AST_POSSESSIVE_REPRANGE) && n->u.opr.nops == 3 && n->u.opr.op[0]->u.con.value.iVal >= 1)
        return extract_required_char(n->u.opr.op[2], b);
    return false;
}
static int fixed_cp_length(const nodeType *n) {
    if (!n) return 0;
    if (n->type == typeCon) {
        if (n->type1 == AST_EMPTY || n->type1 == AST_INLINE_FLAGS || n->type1 == AST_KAPPA || n->type1 == AST_BACKTRACK_VERB || (n->type1 >= AST_ANCHOR_BEGIN && n->type1 <= AST_ANCHOR_STR_END_NL)) return 0;
        if (n->type1 == AST_SPECIALCHAR) { unsigned char c = (unsigned char)n->u.con.value.cVal; return (c=='b'||c=='B'||c=='<'||c=='>'||c=='K'||c=='G') ? 0 : ((c=='X'||c=='R') ? -1 : 1); }
        return (n->type1 == AST_BACKREF || n->type1 == AST_RECURSE) ? -1 : 1;
    }
    if (n->type1 == AST_CONCATENATION) { int a = fixed_cp_length(n->u.opr.op[0]), b = fixed_cp_length(n->u.opr.op[1]); return (a<0||b<0) ? -1 : a+b; }
    if (n->type1 == AST_OR) { int a = fixed_cp_length(n->u.opr.op[0]), b = fixed_cp_length(n->u.opr.op[1]); return (a>=0 && a==b) ? a : -1; }
    if (n->type1 == AST_GROUP || n->type1 == AST_NAMED_GROUP || n->type1 == AST_NONCAP_GROUP || n->type1 == AST_ATOMIC_GROUP) return fixed_cp_length(n->u.opr.op[n->u.opr.nops - 1]);
    if (n->type1 == AST_FLAGS_GROUP) return fixed_cp_length(n->u.opr.op[1]);
    if (n->type1 == AST_POSITIVE_SET || n->type1 == AST_NEGATIVE_SET) return 1;
    if (n->type1 == AST_REPRANGE || n->type1 == AST_LAZY_REPRANGE || n->type1 == AST_POSSESSIVE_REPRANGE) {
        int lo = n->u.opr.op[0]->u.con.value.iVal, hi = n->u.opr.op[1]->u.con.value.iVal;
        int sub = (lo == hi) ? fixed_cp_length(n->u.opr.op[2]) : -1;
        return (sub < 0) ? -1 : lo * sub;
    }
    return -1;
}
static bool emit_node(vlc_bytecode_prog_t *p, const nodeType *node);

/* true se il sottoalbero contiene un backreference al gruppo gid */
static bool contains_backref_to(const nodeType *n, int gid, bool named_group) {
    if (!n) return false;
    if (n->type == typeCon) {
        if (n->type1 == AST_BACKREF) return n->groupId == gid;
        /* conservative: any named backreference inside a named group */
        return named_group && n->type1 == AST_NAMED_BACKREF;
    }
    for (int i = 0; i < n->u.opr.nops; i++) {
        if (contains_backref_to(n->u.opr.op[i], gid, named_group)) return true;
    }
    return false;
}

static bool try_emit_atom_repeat(vlc_bytecode_prog_t *p, const nodeType *child, int min_r) {
    if (!child || min_r < 0) return false;
    uint8_t b = 0;
    if (get_node_byte(child, &b)) {
        return emit_insn(p, (min_r == 0 ? VLC_OP_CHAR_STAR : VLC_OP_CHAR_PLUS), -1, (uint32_t)min_r, 0, b) >= 0;
    }
    if (child->type == typeCon && child->type1 == AST_ANY) {
        return emit_insn(p, (min_r == 0 ? VLC_OP_ANY_STAR : VLC_OP_ANY_PLUS), -1, (uint32_t)min_r, 0, 0) >= 0;
    }
    if (child->type == typeCon) {
        if (child->type1 == AST_SPECIALCHAR) {
            uint8_t bits[32] = {0}; bool neg = false;
            if (fill_special_shorthand(bits, (unsigned char)child->u.con.value.cVal, &neg)) {
                return emit_insn(p, (min_r == 0 ? VLC_OP_CLASS_STAR : VLC_OP_CLASS_PLUS), -1, (uint32_t)min_r, add_char_class(p, bits, neg), 0) >= 0;
            }
        }
        switch (child->type1) {
            case AST_POSIX_DIGIT: case AST_POSIX_LOWER: case AST_POSIX_UPPER:
            case AST_POSIX_ALPHA: case AST_POSIX_ALNUM: case AST_POSIX_WORD:
            case AST_POSIX_SPACE: case AST_POSIX_BLANK: case AST_POSIX_XDIGIT:
            case AST_POSIX_ASCII: case AST_POSIX_CNTRL: case AST_POSIX_GRAPH:
            case AST_POSIX_PRINT: case AST_POSIX_PUNCT: {
                uint8_t bits[32] = {0}; fill_posix_bits(bits, child->type1);
                return emit_insn(p, (min_r == 0 ? VLC_OP_CLASS_STAR : VLC_OP_CLASS_PLUS), -1, (uint32_t)min_r, add_char_class(p, bits, false), 0) >= 0;
            }
            default: break;
        }
    } else if (child->type1 == AST_POSITIVE_SET || child->type1 == AST_NEGATIVE_SET) {
        uint8_t bits[32] = {0}; rng_t g; g.n = 0; g.np = 0;
        if (collect_set_bits(child->u.opr.op[0], bits, &g)) {
            return emit_insn(p, (min_r == 0 ? VLC_OP_CLASS_STAR : VLC_OP_CLASS_PLUS), -1, (uint32_t)min_r,
                             add_char_class_r(p, bits, child->type1 == AST_NEGATIVE_SET, &g), 0) >= 0;
        }
    }
    return false;
}

static bool try_emit_atom_bounded(vlc_bytecode_prog_t *p, const nodeType *child, int min_r, int max_r) {
    if (!child || min_r < 0 || max_r < min_r || max_r <= 1 || max_r > 65535) return false;
    uint32_t packed = ((uint32_t)min_r << 16) | (uint32_t)max_r;
    uint8_t b = 0;
    if (get_node_byte(child, &b)) {
        return emit_insn(p, VLC_OP_CHAR_REPEAT, -1, packed, 0, b) >= 0;
    }
    if (child->type == typeCon) {
        if (child->type1 == AST_SPECIALCHAR) {
            uint8_t bits[32] = {0}; bool neg = false;
            if (fill_special_shorthand(bits, (unsigned char)child->u.con.value.cVal, &neg)) {
                return emit_insn(p, VLC_OP_CLASS_REPEAT, -1, packed, add_char_class(p, bits, neg), 0) >= 0;
            }
        }
        switch (child->type1) {
            case AST_POSIX_DIGIT: case AST_POSIX_LOWER: case AST_POSIX_UPPER:
            case AST_POSIX_ALPHA: case AST_POSIX_ALNUM: case AST_POSIX_WORD:
            case AST_POSIX_SPACE: case AST_POSIX_BLANK: case AST_POSIX_XDIGIT:
            case AST_POSIX_ASCII: case AST_POSIX_CNTRL: case AST_POSIX_GRAPH:
            case AST_POSIX_PRINT: case AST_POSIX_PUNCT: {
                uint8_t bits[32] = {0}; fill_posix_bits(bits, child->type1);
                return emit_insn(p, VLC_OP_CLASS_REPEAT, -1, packed, add_char_class(p, bits, false), 0) >= 0;
            }
            default: break;
        }
    } else if (child->type1 == AST_POSITIVE_SET || child->type1 == AST_NEGATIVE_SET) {
        uint8_t bits[32] = {0}; rng_t g; g.n = 0; g.np = 0;
        if (collect_set_bits(child->u.opr.op[0], bits, &g)) {
            return emit_insn(p, VLC_OP_CLASS_REPEAT, -1, packed,
                             add_char_class_r(p, bits, child->type1 == AST_NEGATIVE_SET, &g), 0) >= 0;
        }
    }
    return false;
}

/* true se il nodo puo' corrispondere alla stringa vuota (conservativo: nodi ignoti -> true) */
static bool node_nullable(const nodeType *n) {
    if (!n) return true;
    if (n->type == typeCon) {
        switch (n->type1) {
            case AST_EMPTY: case AST_ANCHOR_BEGIN: case AST_ANCHOR_END:
            case AST_ANCHOR_STR_BEGIN: case AST_ANCHOR_STR_END: case AST_ANCHOR_STR_END_NL:
                return true;
            default:
                /* A leaf that always consumes exactly one character is not nullable. Zero-width
                 * leaves (\b, \K, inline flags, verbs) and variable ones (backreferences,
                 * subroutine calls, \X, \R) can match the empty string. */
                return fixed_cp_length(n) != 1;
        }
    }
    switch (n->type1) {
        case AST_CONCATENATION: return node_nullable(n->u.opr.op[0]) && node_nullable(n->u.opr.op[1]);
        case AST_OR: return node_nullable(n->u.opr.op[0]) || node_nullable(n->u.opr.op[1]);
        case AST_GROUP: case AST_NAMED_GROUP: case AST_NONCAP_GROUP: case AST_ATOMIC_GROUP:
            return node_nullable(n->u.opr.op[n->u.opr.nops - 1]);
        case AST_STAR: case AST_LAZY_STAR: case AST_QUESTION: case AST_LAZY_QUESTION: return true;
        case AST_PLUS: case AST_LAZY_PLUS: return node_nullable(n->u.opr.op[0]);
        case AST_REPRANGE: case AST_LAZY_REPRANGE:
            return n->u.opr.op[0]->u.con.value.iVal == 0 || node_nullable(n->u.opr.op[2]);
        case AST_POSITIVE_SET: case AST_NEGATIVE_SET: return false;
        default: return true;
    }
}

/* Emette il corpo di un ciclo illimitato; se il corpo e' annullabile protegge dai giri a vuoto. */
static bool emit_loop_body(vlc_bytecode_prog_t *p, const nodeType *child, int32_t loop_start) {
    if (!node_nullable(child)) {
        return emit_node(p, child) && emit_insn(p, VLC_OP_JUMP, loop_start, 0, 0, 0) >= 0;
    }
    if (p->mark_count >= VLC_MAX_MARKS) { p->compile_error = true; return false; }
    uint32_t reg = p->mark_count++;
    if (emit_insn(p, VLC_OP_MARK, -1, reg, 0, 0) < 0) return false;
    return emit_node(p, child) && emit_insn(p, VLC_OP_LOOP_BACK, loop_start, reg, 0, 0) >= 0;
}

static bool emit_repeat(vlc_bytecode_prog_t *p, const nodeType *child, int min_r, int max_r, bool greedy) {
    if (max_r == -1 && greedy && min_r >= 0 && try_emit_atom_repeat(p, child, min_r)) return true;
    if (max_r >= min_r && greedy && try_emit_atom_bounded(p, child, min_r, max_r)) return true;
    for (int i = 0; i < min_r; i++) if (!emit_node(p, child)) return false;
    if (max_r == -1) {
        int32_t loop_start = (int32_t)p->code_len;
        int32_t split_idx = emit_insn(p, VLC_OP_SPLIT, -1, 0, 0, 0);
        if (split_idx < 0) return false;
        if (greedy) {
            if (!emit_loop_body(p, child, loop_start)) return false;
            patch_target(p, split_idx, (int32_t)p->code_len);
        } else {
            int32_t jump_exit = emit_insn(p, VLC_OP_JUMP, -1, 0, 0, 0);
            if (jump_exit < 0) return false;
            int32_t child_start = (int32_t)p->code_len;
            if (!emit_loop_body(p, child, loop_start)) return false;
            patch_target(p, split_idx, child_start);
            patch_target(p, jump_exit, (int32_t)p->code_len);
        }
        return true;
    }
    if (max_r > min_r) {
        int extra = max_r - min_r; int32_t exit_jumps[1024]; int jump_count = 0;
        for (int i = 0; i < extra; i++) {
            int32_t split_idx = emit_insn(p, VLC_OP_SPLIT, -1, 0, 0, 0);
            if (split_idx < 0) return false;
            if (greedy) {
                if (!emit_node(p, child)) return false;
                patch_target(p, split_idx, (int32_t)p->code_len);
            } else {
                int32_t j_skip = emit_insn(p, VLC_OP_JUMP, -1, 0, 0, 0);
                if (j_skip < 0) return false;
                if (jump_count < 1024) exit_jumps[jump_count++] = j_skip;
                patch_target(p, split_idx, (int32_t)p->code_len);
                if (!emit_node(p, child)) return false;
            }
        }
        int32_t end_pc = (int32_t)p->code_len;
        for (int i = 0; i < jump_count; i++) patch_target(p, exit_jumps[i], end_pc);
    }
    return true;
}

static bool emit_node(vlc_bytecode_prog_t *p, const nodeType *node) {
    if (!node || p->compile_error || p->needs_ast_fallback) return !p->compile_error && !p->needs_ast_fallback;
    if (node->type == typeCon) {
        uint8_t b = 0;
        if (get_node_byte(node, &b)) return emit_insn(p, VLC_OP_CHAR, -1, 0, 0, b) >= 0;
        {
            uint32_t cp = 0; uint8_t e[4];
            if (get_node_cp(node, &cp)) {
                if (p->case_insensitive) return emit_insn(p, VLC_OP_UTF8_CHAR, -1, unicode_case_fold(cp), 0, 0) >= 0;
                size_t n = utf8_encode(cp, e);
                if (n == 0) { p->compile_error = true; return false; }
                for (size_t k = 0; k < n; k++) if (emit_insn(p, VLC_OP_CHAR, -1, 0, 0, e[k]) < 0) return false;
                return true;
            }
        }
        if (node->type1 == AST_SPECIALCHAR) {
            unsigned char c = (unsigned char)node->u.con.value.cVal;
            if (c == (unsigned char)'b' || c == (unsigned char)'B')
                return emit_insn(p, VLC_OP_WORD_BOUNDARY, -1, 0, 0, c) >= 0;
            uint8_t bits[32] = {0}; bool neg = false;
            if (fill_special_shorthand(bits, c, &neg)) {
                return emit_insn(p, VLC_OP_CLASS, -1, 0, add_char_class(p, bits, neg), 0) >= 0;
            }
        }
        switch (node->type1) {
            case AST_EMPTY: return true;
            case AST_ANY: return emit_insn(p, VLC_OP_ANY, -1, 0, 0, 0) >= 0;
            case AST_ANCHOR_BEGIN: return emit_insn(p, (p->flags_sm & 2) ? VLC_OP_ANCHOR_BOL : VLC_OP_ANCHOR_BOS, -1, 0, 0, 0) >= 0;
            case AST_ANCHOR_STR_BEGIN: return emit_insn(p, VLC_OP_ANCHOR_BOS, -1, 0, 0, 0) >= 0;
            case AST_ANCHOR_END: return emit_insn(p, (p->flags_sm & 2) ? VLC_OP_ANCHOR_EOL : VLC_OP_ANCHOR_EOS_NL, -1, 0, 0, 0) >= 0;
            case AST_ANCHOR_STR_END_NL: return emit_insn(p, VLC_OP_ANCHOR_EOS_NL, -1, 0, 0, 0) >= 0;
            case AST_ANCHOR_STR_END: return emit_insn(p, VLC_OP_ANCHOR_EOS, -1, 0, 0, 0) >= 0;
            case AST_POSIX_DIGIT: case AST_POSIX_LOWER: case AST_POSIX_UPPER:
            case AST_POSIX_ALPHA: case AST_POSIX_ALNUM: case AST_POSIX_WORD:
            case AST_POSIX_SPACE: case AST_POSIX_BLANK: case AST_POSIX_XDIGIT:
            case AST_POSIX_ASCII: case AST_POSIX_CNTRL: case AST_POSIX_GRAPH:
            case AST_POSIX_PRINT: case AST_POSIX_PUNCT: {
                uint8_t bits[32] = {0}; fill_posix_bits(bits, node->type1);
                return emit_insn(p, VLC_OP_CLASS, -1, 0, add_char_class(p, bits, false), 0) >= 0;
            }
            case AST_INLINE_FLAGS: {
                const char *flags = node->u.con.value.strVal;
                p->case_insensitive = apply_icase_flag(flags, p->case_insensitive); p->flags_sm = apply_sm_flags(flags, p->flags_sm);
                return true;
            }
            case AST_KAPPA:
                p->has_kappa = true;
                return emit_insn(p, VLC_OP_SAVE, -1, 0, 0, 0) >= 0;
            case AST_BACKREF:
                return emit_insn(p, VLC_OP_BACKREF, -1, (uint32_t)node->groupId, 0, 0) >= 0;
            case AST_RECURSE:
            case AST_REL_RECURSE:
                return emit_insn(p, VLC_OP_CALL, -1, (uint32_t)node->groupId, 0, 0) >= 0;
            case AST_NAMED_RECURSE: {
                const char *nm = node->u.con.value.strVal;
                for (int i = 0; nm && i < p->named_group_count; i++) {
                    if (strcmp(p->named_groups[i].name, nm) == 0 && p->named_groups[i].count > 0)
                        return emit_insn(p, VLC_OP_CALL, -1, (uint32_t)p->named_groups[i].groupIds[0], 0, 0) >= 0;
                }
                p->compile_error = true; return false;
            }
            case AST_NAMED_BACKREF: {
                const char *nm = node->u.con.value.strVal;
                for (int i = 0; nm && i < p->named_group_count; i++) {
                    if (strcmp(p->named_groups[i].name, nm) == 0 && p->named_groups[i].count > 0) {
                        if (p->named_groups[i].count == 1)
                            return emit_insn(p, VLC_OP_BACKREF, -1, (uint32_t)p->named_groups[i].groupIds[0], 0, 0) >= 0;
                        return emit_insn(p, VLC_OP_NAMED_BACKREF, -1, (uint32_t)i, 0, 0) >= 0;
                    }
                }
                p->compile_error = true; return false;
            }
            case AST_NON_NEWLINE:
                return emit_insn(p, VLC_OP_ANY, -1, 0, 0, 0) >= 0;
            case AST_NEWLINE_SEQ:
                return emit_insn(p, VLC_OP_NEWLINE_SEQ, -1, 0, 0, 0) >= 0;
            case AST_CODE_UNIT:
                return emit_insn(p, VLC_OP_CODE_UNIT, -1, 0, 0, 0) >= 0;
            case AST_UNICODE_ANY:
                return emit_insn(p, VLC_OP_GRAPHEME, -1, 0, 0, 0) >= 0;
            case AST_BACKTRACK_VERB: {
                const char *v = node->u.con.value.strVal;
                uint8_t code = 0;
                if (!v) { p->compile_error = true; return false; }
                if (strcmp(v, "FAIL") == 0 || strcmp(v, "F") == 0) code = 1;
                else if (strcmp(v, "ACCEPT") == 0) code = 2;
                else if (strcmp(v, "PRUNE") == 0) code = 3;
                else if (strcmp(v, "SKIP") == 0) code = 4;
                else if (strcmp(v, "COMMIT") == 0) code = 5;
                else { p->needs_ast_fallback = true; return true; }
                return emit_insn(p, VLC_OP_VERB, -1, 0, 0, code) >= 0;
            }
            case AST_UNICODE_PROP:
                return emit_insn(p, VLC_OP_UPROP, -1, (uint32_t)(int32_t)node->u.con.value.iVal, 0, 0) >= 0;
            case AST_UNICODE_SCRIPT:
            case AST_UNICODE_SCRIPT_NEG: {
                int sid = unicode_script_id(node->u.con.value.strVal);
                if (sid < 0) { p->compile_error = true; return false; }
                if (node->type1 == AST_UNICODE_SCRIPT_NEG) sid = -sid;
                return emit_insn(p, VLC_OP_UPROP, -1, (uint32_t)(int32_t)sid, 0, 0) >= 0;
            }
            case AST_UNICODE_BLOCK:
            case AST_UNICODE_BLOCK_NEG: {
                uint8_t bits[32] = {0}; rng_t g; g.n = 0; g.np = 0;
                if (!collect_set_bits(node, bits, &g)) { p->compile_error = true; return false; }
                return emit_insn(p, VLC_OP_CLASS, -1, 0, add_char_class_r(p, bits, false, &g), 0) >= 0;
            }
            default: { fprintf(stderr, "UNSUPPORTED AST NODE: type=%d type1=%d\n", (int)node->type, node->type1); p->needs_ast_fallback = true; } return true;
        }
    }
    switch (node->type1) {
        case AST_CONCATENATION: return emit_node(p, node->u.opr.op[0]) && emit_node(p, node->u.opr.op[1]);
        case AST_OR: {
            int32_t split_idx = emit_insn(p, VLC_OP_SPLIT, -1, 0, 0, 0);
            if (split_idx < 0 || !emit_node(p, node->u.opr.op[0])) return false;
            int32_t jump_end = emit_insn(p, VLC_OP_JUMP, -1, 0, 0, 0);
            if (jump_end < 0) return false;
            patch_target(p, split_idx, (int32_t)p->code_len);
            if (!emit_node(p, node->u.opr.op[1])) return false;
            patch_target(p, jump_end, (int32_t)p->code_len);
            return true;
        }
        case AST_GROUP: case AST_NAMED_GROUP: {
            const nodeType *child = node->u.opr.op[node->u.opr.nops - 1];
            int gid = node->groupId;
            bool saved_ci = p->case_insensitive; uint8_t saved_sm = p->flags_sm;
            /* A group that refers to itself (e.g. (a|\\1b)+) must not expose its new start
             * to the backreference until it closes: PCRE2 uses the last completed capture.
             * Only these groups pay for the pending-start register. */
            bool self_ref = (gid > 0 && contains_backref_to(child, gid, node->type1 == AST_NAMED_GROUP));
            uint32_t pend = 0;
            if (self_ref) {
                if (p->mark_count >= VLC_MAX_MARKS) { p->compile_error = true; return false; }
                pend = p->mark_count++;
                if (emit_insn(p, VLC_OP_MARK, -1, pend, 0, 0) < 0) return false;
            } else if (gid > 0 && emit_insn(p, VLC_OP_SAVE, -1, (uint32_t)(gid * 2), 0, 0) < 0) return false;
            if (gid > 0 && (uint32_t)gid <= p->capture_count) p->group_entry[gid] = (int32_t)p->code_len;
            if (!emit_node(p, child)) { p->case_insensitive = saved_ci; p->flags_sm = saved_sm; return false; }
            p->case_insensitive = saved_ci; p->flags_sm = saved_sm;
            if (gid > 0 && emit_insn(p, VLC_OP_RETURN, -1, (uint32_t)gid, 0, 0) < 0) return false;
            if (self_ref) return emit_insn(p, VLC_OP_SAVE_END, -1, (uint32_t)(gid * 2 + 1), pend, 0) >= 0;
            if (gid > 0 && emit_insn(p, VLC_OP_SAVE, -1, (uint32_t)(gid * 2 + 1), 0, 0) < 0) return false;
            return true;
        }
        case AST_BRANCH_RESET_GROUP:
        case AST_NONCAP_GROUP: {
            bool saved_ci = p->case_insensitive; uint8_t saved_sm = p->flags_sm;
            bool ok = emit_node(p, node->u.opr.op[node->u.opr.nops - 1]);
            p->case_insensitive = saved_ci; p->flags_sm = saved_sm;
            return ok;
        }
        case AST_POSITIVE_SET: case AST_NEGATIVE_SET: {
            uint8_t bits[32] = {0}; rng_t g; g.n = 0; g.np = 0;
            if (!collect_set_bits(node->u.opr.op[0], bits, &g)) { { fprintf(stderr, "UNSUPPORTED AST NODE: type=%d type1=%d\n", (int)node->type, node->type1); p->needs_ast_fallback = true; } return true; }
            return emit_insn(p, VLC_OP_CLASS, -1, 0, add_char_class_r(p, bits, node->type1 == AST_NEGATIVE_SET, &g), 0) >= 0;
        }
        case AST_STAR: return emit_repeat(p, node->u.opr.op[0], 0, -1, true);
        case AST_LAZY_STAR: return emit_repeat(p, node->u.opr.op[0], 0, -1, false);
        case AST_PLUS: return emit_repeat(p, node->u.opr.op[0], 1, -1, true);
        case AST_LAZY_PLUS: return emit_repeat(p, node->u.opr.op[0], 1, -1, false);
        case AST_QUESTION: return emit_repeat(p, node->u.opr.op[0], 0, 1, true);
        case AST_LAZY_QUESTION: return emit_repeat(p, node->u.opr.op[0], 0, 1, false);
        case AST_REPRANGE: return emit_repeat(p, node->u.opr.op[2], node->u.opr.op[0]->u.con.value.iVal, node->u.opr.op[1]->u.con.value.iVal, true);
        case AST_LAZY_REPRANGE: return emit_repeat(p, node->u.opr.op[2], node->u.opr.op[0]->u.con.value.iVal, node->u.opr.op[1]->u.con.value.iVal, false);
        case AST_REL_BACKREF:
            return emit_insn(p, VLC_OP_BACKREF, -1, (uint32_t)node->groupId, 0, 0) >= 0;
        case AST_POSSESSIVE_STAR: case AST_POSSESSIVE_PLUS:
        case AST_POSSESSIVE_QUESTION: case AST_POSSESSIVE_REPRANGE: {
            if (p->bt_mark_count >= VLC_MAX_BT_MARKS) { p->compile_error = true; return false; }
            uint32_t reg = p->bt_mark_count++;
            if (emit_insn(p, VLC_OP_BT_SAVE, -1, reg, 0, 0) < 0) return false;
            bool ok = (node->type1 == AST_POSSESSIVE_STAR) ? emit_repeat(p, node->u.opr.op[0], 0, -1, true)
                    : (node->type1 == AST_POSSESSIVE_PLUS) ? emit_repeat(p, node->u.opr.op[0], 1, -1, true)
                    : (node->type1 == AST_POSSESSIVE_QUESTION) ? emit_repeat(p, node->u.opr.op[0], 0, 1, true)
                    : emit_repeat(p, node->u.opr.op[2], node->u.opr.op[0]->u.con.value.iVal, node->u.opr.op[1]->u.con.value.iVal, true);
            return ok && emit_insn(p, VLC_OP_BT_CUT, -1, reg, 0, 0) >= 0;
        }
        case AST_ATOMIC_GROUP: {
            if (p->bt_mark_count >= VLC_MAX_BT_MARKS) { p->compile_error = true; return false; }
            uint32_t reg = p->bt_mark_count++; bool saved_ci = p->case_insensitive; uint8_t saved_sm = p->flags_sm;
            if (emit_insn(p, VLC_OP_BT_SAVE, -1, reg, 0, 0) < 0) return false;
            bool ok = emit_node(p, node->u.opr.op[node->u.opr.nops - 1]);
            p->case_insensitive = saved_ci; p->flags_sm = saved_sm;
            return ok && emit_insn(p, VLC_OP_BT_CUT, -1, reg, 0, 0) >= 0;
        }
        case AST_POSITIVE_LOOKAHEAD: case AST_NEGATIVE_LOOKAHEAD:
        case AST_POSITIVE_LOOKBEHIND: case AST_NEGATIVE_LOOKBEHIND: {
            bool is_neg = (node->type1 == AST_NEGATIVE_LOOKAHEAD || node->type1 == AST_NEGATIVE_LOOKBEHIND);
            bool is_b = (node->type1 == AST_POSITIVE_LOOKBEHIND || node->type1 == AST_NEGATIVE_LOOKBEHIND);
            int lb = is_b ? fixed_cp_length(node->u.opr.op[0]) : 0;
            if (lb < 0 || p->bt_mark_count >= VLC_MAX_BT_MARKS) { p->compile_error = true; return false; }
            uint32_t reg = p->bt_mark_count++, packed = ((is_neg ? 1u : 0u) << 16) | reg;
            int32_t st = emit_insn(p, VLC_OP_LOOK_START, -1, packed, 0, 0);
            if (st < 0 || (is_b && lb > 0 && emit_insn(p, VLC_OP_LOOKBEHIND, -1, (uint32_t)lb, 0, 0) < 0)) return false;
            uint8_t saved_sm = p->flags_sm; bool saved_ci = p->case_insensitive, ok = emit_node(p, node->u.opr.op[0]);
            p->case_insensitive = saved_ci; p->flags_sm = saved_sm;
            if (!ok || emit_insn(p, VLC_OP_LOOK_END, -1, packed, 0, 0) < 0) return false;
            patch_target(p, st, (int32_t)p->code_len); return true;
        }
        case AST_CONDITIONAL: {
            const nodeType *cond = node->u.opr.op[0], *yes_b = node->u.opr.op[1];
            const nodeType *no_b = (node->u.opr.nops >= 3) ? node->u.opr.op[2] : NULL;
            if (cond->type == typeCon && cond->type1 == AST_COND_DEFINE) {
                int32_t j = emit_insn(p, VLC_OP_JUMP, -1, 0, 0, 0);
                if (j < 0 || !emit_node(p, yes_b)) return false;
                patch_target(p, j, (int32_t)p->code_len);
                return no_b ? emit_node(p, no_b) : true;
            }
            int32_t cond_insn = -1;
            if (cond->type == typeCon) {
                if (cond->type1 == AST_COND_GROUP_NUM || cond->type1 == AST_COND_GROUP_REL) {
                    cond_insn = emit_insn(p, VLC_OP_COND_CHECK, -1, (uint32_t)cond->groupId, 0, 0);
                } else if (cond->type1 == AST_COND_GROUP_NAME) {
                    const char *nm = cond->u.con.value.strVal; int found = -1;
                    for (int i = 0; nm && i < p->named_group_count; i++) if (strcmp(p->named_groups[i].name, nm) == 0) { found = i; break; }
                    if (found >= 0) cond_insn = emit_insn(p, VLC_OP_COND_CHECK, -1, (uint32_t)found, 0, 1);
                    else if (nm && nm[0] == 'R' && nm[1] >= '1' && nm[1] <= '9') cond_insn = emit_insn(p, VLC_OP_COND_CHECK, -1, (uint32_t)atoi(nm + 1), 0, 3);
                    else { p->compile_error = true; return false; }
                } else if (cond->type1 == AST_COND_RECURSE) {
                    cond_insn = emit_insn(p, VLC_OP_COND_CHECK, -1, 0, 0, 2);
                } else if (cond->type1 == AST_COND_NAMED_RECURSE) {
                    const char *nm = cond->u.con.value.strVal; int gid = -1;
                    for (int i = 0; nm && i < p->named_group_count; i++) if (strcmp(p->named_groups[i].name, nm) == 0 && p->named_groups[i].count > 0) { gid = p->named_groups[i].groupIds[0]; break; }
                    if (gid < 0) { p->compile_error = true; return false; }
                    cond_insn = emit_insn(p, VLC_OP_COND_CHECK, -1, (uint32_t)gid, 0, 3);
                } else { p->compile_error = true; return false; }
                if (cond_insn < 0 || !emit_node(p, yes_b)) return false;
            } else {
                if (p->bt_mark_count >= VLC_MAX_BT_MARKS) { p->compile_error = true; return false; }
                uint32_t reg = p->bt_mark_count++;
                cond_insn = emit_insn(p, VLC_OP_SPLIT, -1, 0, 0, 0);
                if (cond_insn < 0 || emit_insn(p, VLC_OP_BT_SAVE, -1, reg, 0, 0) < 0 || !emit_node(p, cond) || emit_insn(p, VLC_OP_BT_CUT, -1, reg, 0, 0) < 0 || !emit_node(p, yes_b)) return false;
            }
            if (no_b) {
                int32_t jmp_end = emit_insn(p, VLC_OP_JUMP, -1, 0, 0, 0);
                if (jmp_end < 0) return false;
                patch_target(p, cond_insn, (int32_t)p->code_len);
                if (!emit_node(p, no_b)) return false;
                patch_target(p, jmp_end, (int32_t)p->code_len);
            } else {
                patch_target(p, cond_insn, (int32_t)p->code_len);
            }
            return true;
        }
        case AST_FLAGS_GROUP: {
            const nodeType *flags_node = node->u.opr.op[0];
            const nodeType *body = node->u.opr.op[1];
            bool saved = p->case_insensitive; uint8_t saved_sm2 = p->flags_sm;
            if (flags_node && flags_node->type == typeCon &&
                flags_node->type1 == AST_INLINE_FLAGS) {
                const char *flags = flags_node->u.con.value.strVal;
                p->case_insensitive = apply_icase_flag(flags, p->case_insensitive); p->flags_sm = apply_sm_flags(flags, p->flags_sm);
            }
            bool ok = emit_node(p, body);
            p->case_insensitive = saved; p->flags_sm = saved_sm2;
            return ok;
        }
        default: { fprintf(stderr, "UNSUPPORTED AST NODE: type=%d type1=%d\n", (int)node->type, node->type1); p->needs_ast_fallback = true; } return true;
    }
}

static bool ast_has_verb(const nodeType *n) {
    if (!n) return false;
    if (n->type == typeCon) return n->type1 == AST_BACKTRACK_VERB;
    if (n->type == typeOpr) { for (int i = 0; i < n->u.opr.nops; i++) if (ast_has_verb(n->u.opr.op[i])) return true; }
    return false;
}

static bool ast_has_recursion(const nodeType *n) {
    if (!n) return false;
    if (n->type == typeCon) return (n->type1 == AST_RECURSE || n->type1 == AST_REL_RECURSE || n->type1 == AST_NAMED_RECURSE);
    if (n->type == typeOpr) {
        for (int i = 0; i < n->u.opr.nops; i++) if (ast_has_recursion(n->u.opr.op[i])) return true;
    }
    return false;
}

/* ---- Auto-possessification (PCRE2-style) ----
 * A greedy repetition of a single char/class needs no backtrack frames when
 * the next consuming instruction can never match a character of the repeated
 * set: backtracking to a shorter run cannot change the outcome.
 * flags bit 0x04 marks such repetitions atomic (VM and JIT skip the frames).
 * Conservative: only non-caseless repetitions; class analysis on ASCII tabs. */
static bool vlc_is_word_byte(uint8_t c) {
    return c == '_' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
static bool class_pure_ascii(const vlc_char_class_t *c) {
    if (c->negated) return false;
    for (int b = 128; b < 256; b++) if (c->tab[b] != 0) return false;
    return true;
}
static void auto_possessify(vlc_bytecode_prog_t *p) {
    for (size_t pc = 0; pc < p->code_len; pc++) {
        vlc_insn_t *in = &p->code[pc];
        bool is_char  = (in->op == VLC_OP_CHAR_PLUS  || in->op == VLC_OP_CHAR_STAR  || in->op == VLC_OP_CHAR_REPEAT);
        bool is_class = (in->op == VLC_OP_CLASS_PLUS || in->op == VLC_OP_CLASS_STAR || in->op == VLC_OP_CLASS_REPEAT);
        if ((!is_char && !is_class) || (in->flags & 1)) continue;
        const vlc_char_class_t *cc = NULL;
        if (is_class) { if (in->class_id >= p->classes_len) continue; cc = &p->classes[in->class_id]; }
        size_t nx = pc + 1;
        while (nx < p->code_len) {
            vlc_op_t o = p->code[nx].op;
            if (o == VLC_OP_NOP || o == VLC_OP_SAVE || o == VLC_OP_SAVE_END || o == VLC_OP_RETURN) { nx++; continue; }
            break;
        }
        if (nx >= p->code_len) continue;
        const vlc_insn_t *next = &p->code[nx];
        bool atomic = false;
        if (next->op == VLC_OP_MATCH) atomic = true;
        else if (next->op == VLC_OP_CHAR && !(next->flags & 1))
            atomic = is_char ? (next->ch != in->ch) : (cc->tab[next->ch] == 0);
        else if (next->op == VLC_OP_WORD_BOUNDARY && next->ch == 'b') {
            if (is_char) atomic = vlc_is_word_byte(in->ch);
            else if (class_pure_ascii(cc)) {
                atomic = true;
                for (int b = 0; b < 128; b++)
                    if (cc->tab[b] == 1 && !vlc_is_word_byte((uint8_t)b)) { atomic = false; break; }
            }
        } else if (next->op == VLC_OP_CLASS && !(next->flags & 1) && is_class &&
                   next->class_id < p->classes_len && class_pure_ascii(cc)) {
            const vlc_char_class_t *nc = &p->classes[next->class_id];
            atomic = true;
            for (int b = 0; b < 128; b++)
                if (cc->tab[b] == 1 && nc->tab[b] == 1) { atomic = false; break; }
        }
        if (atomic) in->flags |= 0x04;
    }
}

vlc_bytecode_prog_t *vlc_regex_compile_ast(AstArena *arena, const nodeType *ast_root, uint32_t capture_count) {
    return vlc_regex_compile_ast_ex(arena, ast_root, capture_count, NULL, 0);
}

vlc_bytecode_prog_t *vlc_regex_compile_ast_ex(AstArena *arena, const nodeType *ast_root, uint32_t capture_count,
                                              const RegexNamedGroup *named_groups, int named_group_count) {
    return vlc_regex_compile_ast_flags(arena, ast_root, capture_count, named_groups, named_group_count, 0);
}

vlc_bytecode_prog_t *vlc_regex_compile_ast_flags(AstArena *arena, const nodeType *ast_root, uint32_t capture_count,
                                                 const RegexNamedGroup *named_groups, int named_group_count, uint32_t initial_flags) {
    if (!arena || !ast_root) return NULL;
    vlc_bytecode_prog_t *prog = arenaAlloc(arena, sizeof(vlc_bytecode_prog_t));
    if (!prog) return NULL;
    memset(prog, 0, sizeof(*prog)); prog->arena = arena; prog->ast_root = ast_root; prog->capture_count = capture_count; prog->named_groups = named_groups; prog->named_group_count = named_group_count; prog->initial_flags = initial_flags; prog->step_limit = VLCREGEX_DEFAULT_STEP_LIMIT;
    analyze_prefix(prog, ast_root);
    if (prog->initial_flags & 1u) prog->case_insensitive = true;
    if (prog->initial_flags & 2u) prog->flags_sm |= 2u;
    if (prog->initial_flags & 4u) prog->flags_sm |= 1u;
    prog->group_entry = prog_alloc(prog, ((size_t)capture_count + 1u) * sizeof(int32_t));
    if (!prog->group_entry) return NULL;
    for (uint32_t i = 0; i <= capture_count; i++) prog->group_entry[i] = -1;
    if (emit_insn(prog, VLC_OP_SAVE, -1, 0, 0, 0) < 0) return NULL;
    prog->group_entry[0] = (int32_t)prog->code_len;
    bool has_rec = ast_has_recursion(ast_root);
    if (!emit_node(prog, ast_root) || (has_rec && emit_insn(prog, VLC_OP_RETURN, -1, 0, 0, 0) < 0) ||
        emit_insn(prog, VLC_OP_SAVE, -1, 1, 0, 0) < 0 || emit_insn(prog, VLC_OP_MATCH, -1, 0, 0, 0) < 0) return NULL;
    for (size_t i = 0; i < prog->code_len; i++) {
        if (prog->code[i].flags & 1) { prog->has_ci = true; break; }
    }
    if (prog->has_ci) {
        /* Keep an ASCII literal prefix usable under (?i): the candidate scan and
         * the pure-literal fast path fold case (ASCII) exactly like the VM. */
        bool ascii_prefix = prog->has_literal_prefix;
        for (size_t k = 0; k < prog->literal_prefix_len; k++)
            if (prog->literal_prefix[k] >= 0x80) { ascii_prefix = false; break; }
        if (!ascii_prefix) {
            prog->is_pure_literal = false;
            prog->has_literal_prefix = false;
            prog->literal_prefix_len = 0;
        }
        bool start_ci = (prog->initial_flags & 1u) != 0;
        memset(prog->start_bitmap, 0, sizeof(prog->start_bitmap));
        prog->has_start_bitmap = (!prog->anchored_bol && compute_start_bits_ci(ast_root, prog->start_bitmap, &start_ci));
    }
    if (ast_has_verb(ast_root)) { prog->is_pure_literal = false; prog->has_literal_prefix = false; prog->literal_prefix_len = 0; }
    prog->starts_bos = (prog->code_len > 1 && prog->code[1].op == VLC_OP_ANCHOR_BOS);
    {
        size_t off = 0;
        for (size_t i = 1; i < prog->code_len; i++) {
            const vlc_insn_t *in = &prog->code[i];
            if (in->op == VLC_OP_SAVE) continue;
            if (in->op == VLC_OP_CHAR && !(in->flags & 1) && off > 0 && off < 32) {
                prog->fixed_off_char = in->ch; prog->fixed_off_pos = (uint8_t)off; prog->has_fixed_off = true; break;
            }
            if (in->op == VLC_OP_CLASS || in->op == VLC_OP_CHAR) { off++; continue; }
            if (in->op == VLC_OP_CLASS_REPEAT || in->op == VLC_OP_CHAR_REPEAT) {
                uint32_t lo = in->slot >> 16, hi = in->slot & 0xFFFFu;
                if (lo == hi) { off += lo; continue; }
            }
            break;
        }
    }
    {
        bool safe = true; size_t idx = 1;
        while (idx < prog->code_len && prog->code[idx].op == VLC_OP_SAVE) idx++;
        for (size_t i = 0; i < prog->code_len; i++) {
            vlc_op_t op = prog->code[i].op;
            if (op == VLC_OP_BACKREF || op == VLC_OP_NAMED_BACKREF || op == VLC_OP_LOOKBEHIND || op == VLC_OP_CALL) { safe = false; break; }
        }
        size_t idx2 = idx;
        while (idx2 < prog->code_len && (prog->code[idx2].op == VLC_OP_SAVE || (prog->code[idx2].op == VLC_OP_WORD_BOUNDARY && prog->code[idx2].ch == 'b'))) idx2++;
        if (safe && idx2 < prog->code_len && (prog->code[idx2].op == VLC_OP_CLASS_PLUS || prog->code[idx2].op == VLC_OP_CHAR_PLUS) && prog->code[idx2].slot >= 1)
            prog->has_lead_plus_skip = true;
    }
    uint8_t rb = 0; if (!prog->has_ci && !ast_has_verb(ast_root) && extract_required_char(ast_root, &rb)) { prog->required_char = rb; prog->has_required_char = true; }
    /* Fallback: se extract_required_char non ha trovato nulla, cerca un CHAR
     * obbligatorio in codice lineare che segua almeno un quantificatore.
     * Cattura pattern come [class]+@[class]+ dove @ e' obbligatorio.
     * ATTENZIONE: si ferma su lookaround, CALL/RETURN, COND_CHECK, VERB,
     * BT_SAVE/CUT, MARK: dentro queste costruzioni i CHAR sono condizionali
     * (es. (?<!a) richiede che 'a' NON sia nel subject) e usarli come
     * required_char farebbe perdere match validi. */
    if (!prog->has_required_char && !prog->has_fixed_off && !prog->has_ci && !ast_has_verb(ast_root)) {
        bool seen_quant = false;
        for (size_t i = 1; i < prog->code_len; i++) {
            vlc_op_t op = prog->code[i].op;
            if (op == VLC_OP_JUMP || op == VLC_OP_SPLIT ||
                op == VLC_OP_LOOK_START || op == VLC_OP_LOOK_END || op == VLC_OP_LOOKBEHIND ||
                op == VLC_OP_CALL || op == VLC_OP_RETURN || op == VLC_OP_COND_CHECK ||
                op == VLC_OP_VERB || op == VLC_OP_BT_SAVE || op == VLC_OP_BT_CUT || op == VLC_OP_MARK) {
                break;
            }
            if (op == VLC_OP_CHAR_PLUS || op == VLC_OP_CHAR_STAR || op == VLC_OP_CHAR_REPEAT ||
                op == VLC_OP_CLASS_PLUS || op == VLC_OP_CLASS_STAR || op == VLC_OP_CLASS_REPEAT ||
                op == VLC_OP_ANY_PLUS || op == VLC_OP_ANY_STAR) {
                seen_quant = true;
            } else if (op == VLC_OP_CHAR && !(prog->code[i].flags & 1) && seen_quant) {
                prog->required_char = prog->code[i].ch;
                prog->has_required_char = true;
                break;
            }
        }
    }
    if (!prog->has_ci && !ast_has_verb(ast_root) && prog->code_len >= 2) {
        uint8_t tmp[32]; uint8_t n = 0;
        size_t first = prog->code_len;   /* index of the first instruction of the trailing literal run */
        for (size_t i = prog->code_len - 1; i > 0 && n < 32; i--) {
            vlc_op_t op = prog->code[i].op;
            if (op == VLC_OP_MATCH || op == VLC_OP_SAVE || op == VLC_OP_RETURN || op == VLC_OP_NOP) continue;
            if (op == VLC_OP_CHAR && !(prog->code[i].flags & 1)) { tmp[n++] = prog->code[i].ch; first = i; continue; }
            break;
        }
        /* The run is a required suffix only if every path to MATCH goes through all of
         * it: no jump may land inside it or past it (e.g. foo|bar|baz must not require "baz"). */
        bool has_call = false;
        for (size_t i = 0; i < prog->code_len; i++) {
            if (prog->code[i].op == VLC_OP_CALL) has_call = true;
            int32_t t = prog->code[i].target;
            if (n >= 2 && t >= 0 && (size_t)t > first) n = 0;
        }
        if (has_call) n = 0;
        if (n >= 2) {
            prog->literal_suffix_len = n;
            for (uint8_t k = 0; k < n; k++) prog->literal_suffix[k] = tmp[n - 1 - k];
        }
    }
    auto_possessify(prog);
    return prog->compile_error ? NULL : prog;
}

void vlc_bytecode_dump(const vlc_bytecode_prog_t *prog) {
    if (!prog) return;
    fprintf(stderr, "=== VLC BYTECODE (insns=%zu, fallback=%d) ===\n", prog->code_len, prog->needs_ast_fallback ? 1 : 0);
    for (size_t i = 0; i < prog->code_len; i++) {
        const vlc_insn_t *in = &prog->code[i];
        fprintf(stderr, "%04zu: op=%d target=%d slot=%u cls=%u ch=0x%02x\n", i, (int)in->op, in->target, in->slot, in->class_id, in->ch);
    }
}
