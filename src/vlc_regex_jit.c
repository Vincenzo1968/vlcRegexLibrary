#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
#include "vlcregex.h"
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#if defined(VLC_JIT_SUPPORTED)
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#endif

#if defined(VLC_JIT_SUPPORTED)

/* Executable memory: allocate read/write, fill, then switch to read/execute (W^X). */
static uint8_t *jit_mem_alloc(size_t n)
{
#if defined(_WIN32)
	return (uint8_t *)VirtualAlloc(NULL, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
	void *m = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	return (m == MAP_FAILED) ? NULL : (uint8_t *)m;
#endif
}
static int jit_mem_make_exec(uint8_t *m, size_t n)
{
#if defined(_WIN32)
	DWORD old;
	return VirtualProtect(m, n, PAGE_EXECUTE_READ, &old) ? 0 : -1;
#else
	return mprotect(m, n, PROT_READ | PROT_EXEC);
#endif
}
static void jit_mem_free(uint8_t *m, size_t n)
{
#if defined(_WIN32)
	(void)n;
	VirtualFree(m, 0, MEM_RELEASE);
#else
	munmap(m, n);
#endif
}

typedef struct
{
	uint8_t *pc_addr;
	size_t sp;
	size_t range_min;
#define VLC_JIT_MAX_SLOTS 64
	size_t slots[VLC_JIT_MAX_SLOTS];
	uint64_t restore;
	uint32_t call_idx;
	uint32_t call_pool_top;
} vlc_jit_bt_t;

#define VLC_JIT_CALL_POOL_CAP 512

typedef struct
{
	uint8_t *ret_addr;
	uint32_t gid;
	uint32_t prev_idx;
	uint32_t depth;
	uint32_t _pad;
	size_t slots[VLC_JIT_MAX_SLOTS];
} vlc_jit_call_node_t;

typedef int64_t(VLC_JIT_ABI *vlc_jit_entry_t)(const uint8_t *subject, size_t len, size_t sp,
											  size_t *slots, vlc_jit_bt_t *bt_base, vlc_jit_bt_t *bt_end,
											  size_t search_mode, vlc_jit_call_node_t *call_nodes, size_t *verb_out);

typedef struct
{
	uint8_t *buf;
	size_t len;
	size_t cap;
	bool oom;
} jit_buf_t;

static void emit_b(jit_buf_t *b, uint8_t v)
{
	if (b->len < b->cap)
		b->buf[b->len++] = v;
	else
		b->oom = true;
}
static void emit_u32(jit_buf_t *b, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		emit_b(b, (uint8_t)(v >> (i * 8)));
}
static void emit_u64(jit_buf_t *b, uint64_t v)
{
	for (int i = 0; i < 8; i++)
		emit_b(b, (uint8_t)(v >> (i * 8)));
}
static void patch_rel32(jit_buf_t *b, size_t disp_off, size_t target_off)
{
	if (b->oom || disp_off + 4 > b->cap)
	{
		b->oom = true;
		return;
	}
	int32_t rel = (int32_t)((intptr_t)target_off - (intptr_t)(disp_off + 4));
	memcpy(b->buf + disp_off, &rel, 4);
}
static void patch_rel8(jit_buf_t *b, size_t disp_off, size_t target_off)
{
	if (b->oom || disp_off >= b->cap)
	{
		b->oom = true;
		return;
	}
	intptr_t rel = (intptr_t)target_off - (intptr_t)(disp_off + 1);
	if (rel < -128 || rel > 127)
	{
		b->oom = true;
		return;
	}
	b->buf[disp_off] = (uint8_t)(int8_t)rel;
}
#if defined(_WIN32) && defined(__GNUC__)
#define VLC_JIT_HELPER __attribute__((noinline)) VLC_JIT_ABI
#else
#define VLC_JIT_HELPER VLC_JIT_ABI
#endif
static inline size_t jit_any_u8_c(const uint8_t *s, size_t l, size_t p, bool d)
{
	uint8_t b = s[p];
	if (b < 0x80u)
		return (b == 10 && !d) ? 0 : 1;
	size_t n;
	uint32_t c, m;
	if (b >= 0xC2u && b <= 0xDFu)
	{
		n = 2;
		c = b & 31;
		m = 0x80u;
	}
	else if ((b & 0xF0u) == 0xE0u)
	{
		n = 3;
		c = b & 15;
		m = 0x800u;
	}
	else if (b >= 0xF0u && b <= 0xF4u)
	{
		n = 4;
		c = b & 7;
		m = 0x10000u;
	}
	else
		return 0;
	if (l - p < n)
		return 0;
	for (size_t i = 1; i < n; i++)
	{
		uint8_t x = s[p + i];
		if ((x & 0xC0u) != 0x80u)
			return 0;
		c = (c << 6) | (x & 63);
	}
	return (c < m || c > 0x10FFFFu || (c >= 0xD800u && c <= 0xDFFFu)) ? 0 : n;
}
static VLC_JIT_HELPER size_t jit_any_u8(const uint8_t *s, size_t l, size_t p, bool d)
{
	return jit_any_u8_c(s, l, p, d);
}
static void emit_any_u8(jit_buf_t *b, bool d)
{
	uint8_t p[] = {0x51, 0x52, 0x56, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x48, 0x83, 0xEC, 8, 0x4C, 0x89, 0xE7, 0x4C, 0x89, 0xEE, 0x48, 0x89, 0xDA, 0xB9};
	for (size_t i = 0; i < sizeof(p); i++)
		emit_b(b, p[i]);
	emit_u32(b, d ? 1 : 0);
	emit_b(b, 0x48);
	emit_b(b, 0xB8);
	emit_u64(b, (uint64_t)(uintptr_t)jit_any_u8);
	uint8_t q[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 8, 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5E, 0x5A, 0x59};
	for (size_t i = 0; i < sizeof(q); i++)
		emit_b(b, q[i]);
}
static VLC_JIT_HELPER size_t jit_utf8_char_step(const uint8_t *s, size_t len, size_t sp, uint32_t folded_cp)
{
	uint32_t cp;
	size_t n = jit_any_u8_c(s, len, sp, true);
	if (n == 0)
		return 0;
	if (n == 1)
		cp = s[sp];
	else if (n == 2)
		cp = ((uint32_t)(s[sp] & 0x1Fu) << 6) | (s[sp + 1] & 0x3Fu);
	else if (n == 3)
		cp = ((uint32_t)(s[sp] & 0x0Fu) << 12) | ((uint32_t)(s[sp + 1] & 0x3Fu) << 6) | (s[sp + 2] & 0x3Fu);
	else
		cp = ((uint32_t)(s[sp] & 0x07u) << 18) | ((uint32_t)(s[sp + 1] & 0x3Fu) << 12) | ((uint32_t)(s[sp + 2] & 0x3Fu) << 6) | (s[sp + 3] & 0x3Fu);
	return (unicode_case_fold(cp) == folded_cp) ? n : 0;
}

static VLC_JIT_HELPER size_t jit_newline_step(const uint8_t *s, size_t len, size_t sp, uint32_t unused)
{
	(void)unused;
	if (s[sp] == '\r')
		return (sp + 1 < len && s[sp + 1] == '\n') ? 2u : 1u;
	uint32_t cp;
	size_t n = jit_any_u8_c(s, len, sp, true);
	if (n == 0)
		return 0;
	if (n == 1)
		cp = s[sp];
	else if (n == 2)
		cp = ((uint32_t)(s[sp] & 0x1Fu) << 6) | (s[sp + 1] & 0x3Fu);
	else if (n == 3)
		cp = ((uint32_t)(s[sp] & 0x0Fu) << 12) | ((uint32_t)(s[sp + 1] & 0x3Fu) << 6) | (s[sp + 2] & 0x3Fu);
	else
		cp = ((uint32_t)(s[sp] & 0x07u) << 18) | ((uint32_t)(s[sp + 1] & 0x3Fu) << 12) | ((uint32_t)(s[sp + 2] & 0x3Fu) << 6) | (s[sp + 3] & 0x3Fu);
	return (cp == 0x0Au || cp == 0x0Bu || cp == 0x0Cu || cp == 0x85u || cp == 0x2028u || cp == 0x2029u) ? n : 0;
}

static VLC_JIT_HELPER size_t jit_grapheme_step(const uint8_t *s, size_t len, size_t sp, uint32_t unused)
{
	(void)unused;
	size_t cur = sp;
	size_t n = jit_any_u8_c(s, len, cur, true);
	if (n == 0)
		return 0;
	cur += n;
	while (cur < len)
	{
		size_t mn = jit_any_u8_c(s, len, cur, true);
		if (mn == 0)
			break;
		uint32_t mcp;
		if (mn == 1)
			mcp = s[cur];
		else if (mn == 2)
			mcp = ((uint32_t)(s[cur] & 0x1Fu) << 6) | (s[cur + 1] & 0x3Fu);
		else if (mn == 3)
			mcp = ((uint32_t)(s[cur] & 0x0Fu) << 12) | ((uint32_t)(s[cur + 1] & 0x3Fu) << 6) | (s[cur + 2] & 0x3Fu);
		else
			mcp = ((uint32_t)(s[cur] & 0x07u) << 18) | ((uint32_t)(s[cur + 1] & 0x3Fu) << 12) | ((uint32_t)(s[cur + 2] & 0x3Fu) << 6) | (s[cur + 3] & 0x3Fu);
		if (!unicode_prop_match(UPROP_Mark, mcp))
			break;
		cur += mn;
	}
	return cur - sp;
}

typedef size_t(VLC_JIT_ABI *jit_step4_fn)(const uint8_t *, size_t, size_t, uint32_t);
static void emit_call_step4(jit_buf_t *b, jit_step4_fn fn, uint32_t arg4)
{
	uint8_t p[] = {0x51, 0x52, 0x56, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x48, 0x83, 0xEC, 8,
				   0x4C, 0x89, 0xE7, 0x4C, 0x89, 0xEE, 0x48, 0x89, 0xDA, 0xB9};
	for (size_t i = 0; i < sizeof(p); i++)
		emit_b(b, p[i]);
	emit_u32(b, arg4);
	emit_b(b, 0x48);
	emit_b(b, 0xB8);
	emit_u64(b, (uint64_t)(uintptr_t)fn);
	uint8_t q[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 8, 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5E, 0x5A, 0x59};
	for (size_t i = 0; i < sizeof(q); i++)
		emit_b(b, q[i]);
}

static size_t jit_decode_cp(const uint8_t *s, size_t len, size_t p, uint32_t *out_cp)
{
	size_t n = jit_any_u8_c(s, len, p, true);
	if (n == 0)
		return 0;
	if (n == 1)
		*out_cp = s[p];
	else if (n == 2)
		*out_cp = ((uint32_t)(s[p] & 0x1Fu) << 6) | (s[p + 1] & 0x3Fu);
	else if (n == 3)
		*out_cp = ((uint32_t)(s[p] & 0x0Fu) << 12) | ((uint32_t)(s[p + 1] & 0x3Fu) << 6) | (s[p + 2] & 0x3Fu);
	else
		*out_cp = ((uint32_t)(s[p] & 0x07u) << 18) | ((uint32_t)(s[p + 1] & 0x3Fu) << 12) | ((uint32_t)(s[p + 2] & 0x3Fu) << 6) | (s[p + 3] & 0x3Fu);
	return n;
}

static VLC_JIT_HELPER size_t jit_uprop_step(const uint8_t *s, size_t len, size_t sp, uint32_t pid)
{
	uint32_t cp;
	size_t n = jit_decode_cp(s, len, sp, &cp);
	return (n > 0 && unicode_prop_match((int)(int32_t)pid, cp)) ? n : 0;
}

static size_t jit_match_span(const uint8_t *s, size_t len, size_t sp, size_t gs, size_t ge, uint32_t flags)
{
	if (gs == (size_t)-1 || ge == (size_t)-1 || ge < gs)
		return (size_t)-1;
	size_t rlen = ge - gs;
	if (sp + rlen > len)
		return (size_t)-1;
	if (!(flags & 1u))
	{
		if (rlen > 0 && memcmp(s + gs, s + sp, rlen) != 0)
			return (size_t)-1;
		return rlen;
	}
	size_t p1 = gs, p2 = sp;
	while (p1 < ge)
	{
		uint32_t c1, c2;
		size_t n1 = jit_decode_cp(s, ge, p1, &c1);
		size_t n2 = jit_decode_cp(s, len, p2, &c2);
		if (n1 == 0 || n2 == 0 || unicode_case_fold(c1) != unicode_case_fold(c2))
			return (size_t)-1;
		p1 += n1;
		p2 += n2;
	}
	return p2 - sp;
}

static VLC_JIT_HELPER size_t jit_backref_step(const uint8_t *s, size_t len, size_t sp, const size_t *slots, uint32_t gid, uint32_t flags)
{
	return jit_match_span(s, len, sp, slots[gid * 2u], slots[gid * 2u + 1u], flags);
}

static VLC_JIT_HELPER size_t jit_named_backref_step(const uint8_t *s, size_t len, size_t sp, const size_t *slots, const RegexNamedGroup *ng, uint32_t flags)
{
	if (!ng)
		return (size_t)-1;
	for (int k = ng->count - 1; k >= 0; k--)
	{
		size_t g = (size_t)ng->groupIds[k];
		if (g <= 31u && slots[g * 2u] != (size_t)-1 && slots[g * 2u + 1u] != (size_t)-1)
		{
			return jit_match_span(s, len, sp, slots[g * 2u], slots[g * 2u + 1u], flags);
		}
	}
	return (size_t)-1;
}

static void emit_call_backref(jit_buf_t *b, bool is_named, uint64_t arg5, uint32_t flags)
{
	uint8_t p[] = {0x51, 0x52, 0x56, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x48, 0x83, 0xEC, 8,
				   0x4C, 0x89, 0xE7, /* mov rdi, r12 (subject) */
				   0x4C, 0x89, 0xEE, /* mov rsi, r13 (len) */
				   0x48, 0x89, 0xDA, /* mov rdx, rbx (sp) */
				   0x4C, 0x89, 0xF1, /* mov rcx, r14 (slots) */
				   0x49, 0xB8};		 /* mov r8, imm64 */
	for (size_t i = 0; i < sizeof(p); i++)
		emit_b(b, p[i]);
	emit_u64(b, arg5);
	emit_b(b, 0x41);
	emit_b(b, 0xB9);
	emit_u32(b, flags); /* mov r9d, flags */
	emit_b(b, 0x48);
	emit_b(b, 0xB8);
	emit_u64(b, is_named ? (uint64_t)(uintptr_t)jit_named_backref_step : (uint64_t)(uintptr_t)jit_backref_step);
	uint8_t q[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 8, 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5E, 0x5A, 0x59};
	for (size_t i = 0; i < sizeof(q); i++)
		emit_b(b, q[i]);
}

static VLC_JIT_HELPER size_t jit_lookbehind_step(const uint8_t *s, size_t sp, uint32_t steps)
{
	size_t cur = sp;
	while (steps > 0)
	{
		if (cur == 0)
			return (size_t)-1;
		cur--;
		while (cur > 0 && (s[cur] & 0xC0u) == 0x80u)
			cur--;
		steps--;
	}
	return cur;
}

static void emit_call_lookbehind(jit_buf_t *b, uint32_t steps)
{
	uint8_t p[] = {0x51, 0x52, 0x56, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x48, 0x83, 0xEC, 8,
				   0x4C, 0x89, 0xE7, /* mov rdi, r12 */
				   0x48, 0x89, 0xDE, /* mov rsi, rbx */
				   0xBA};			 /* mov edx, steps */
	for (size_t i = 0; i < sizeof(p); i++)
		emit_b(b, p[i]);
	emit_u32(b, steps);
	emit_b(b, 0x48);
	emit_b(b, 0xB8);
	emit_u64(b, (uint64_t)(uintptr_t)jit_lookbehind_step);
	uint8_t q[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 8, 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5E, 0x5A, 0x59};
	for (size_t i = 0; i < sizeof(q); i++)
		emit_b(b, q[i]);
}

static VLC_JIT_HELPER size_t jit_cond_check(const size_t *slots, const vlc_bytecode_prog_t *prog, uint32_t ch, uint32_t slot)
{
	if (ch == 0)
	{
		size_t g = (size_t)slot;
		return (g <= 31u && slots[g * 2u] != (size_t)-1 && slots[g * 2u + 1u] != (size_t)-1) ? 1u : 0u;
	}
	if (ch == 1)
	{
		size_t nidx = (size_t)slot;
		if (prog && prog->named_groups && nidx < (size_t)prog->named_group_count)
		{
			const RegexNamedGroup *ng = &prog->named_groups[nidx];
			for (int k = 0; k < ng->count; k++)
			{
				size_t g = (size_t)ng->groupIds[k];
				if (g <= 31u && slots[g * 2u] != (size_t)-1 && slots[g * 2u + 1u] != (size_t)-1)
					return 1u;
			}
		}
	}
	return 0u;
}

static void emit_call_cond(jit_buf_t *b, const vlc_bytecode_prog_t *prog, uint32_t ch, uint32_t slot)
{
	uint8_t p[] = {0x51, 0x52, 0x56, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x48, 0x83, 0xEC, 8,
				   0x4C, 0x89, 0xF7, /* mov rdi, r14 (slots) */
				   0x48, 0xBE};		 /* mov rsi, prog */
	for (size_t i = 0; i < sizeof(p); i++)
		emit_b(b, p[i]);
	emit_u64(b, (uint64_t)(uintptr_t)prog);
	emit_b(b, 0xBA);
	emit_u32(b, ch); /* mov edx, ch */
	emit_b(b, 0xB9);
	emit_u32(b, slot); /* mov ecx, slot */
	emit_b(b, 0x48);
	emit_b(b, 0xB8);
	emit_u64(b, (uint64_t)(uintptr_t)jit_cond_check);
	uint8_t q[] = {0xFF, 0xD0, 0x48, 0x83, 0xC4, 8, 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5E, 0x5A, 0x59};
	for (size_t i = 0; i < sizeof(q); i++)
		emit_b(b, q[i]);
}

extern VLC_JIT_ABI size_t vlc_class_step_utf8(const vlc_char_class_t *cc, const uint8_t *s, size_t len, size_t sp, bool ci);

static void emit_call_class_utf8(jit_buf_t *b, const vlc_char_class_t *cc, bool ci)
{
	/* Save caller-saved registers: rcx, rdx, rsi, r8, r9, r10, r11 (7 regs = 56 bytes; +8 align = 64 bytes) */
	emit_b(b, 0x51); /* push rcx */
	emit_b(b, 0x52); /* push rdx */
	emit_b(b, 0x56); /* push rsi */
	emit_b(b, 0x41);
	emit_b(b, 0x50); /* push r8 */
	emit_b(b, 0x41);
	emit_b(b, 0x51); /* push r9 */
	emit_b(b, 0x41);
	emit_b(b, 0x52); /* push r10 */
	emit_b(b, 0x41);
	emit_b(b, 0x53); /* push r11 */
	emit_b(b, 0x48);
	emit_b(b, 0x83);
	emit_b(b, 0xEC);
	emit_b(b, 0x08); /* sub rsp, 8 (16-byte stack align) */
	/* SysV AMD64 args: rdi=cc, rsi=subject(r12), rdx=len(r13), rcx=sp(rbx), r8=ci */
	emit_b(b, 0x48);
	emit_b(b, 0xBF);
	emit_u64(b, (uint64_t)(uintptr_t)cc); /* mov rdi, cc */
	emit_b(b, 0x4C);
	emit_b(b, 0x89);
	emit_b(b, 0xE6); /* mov rsi, r12 */
	emit_b(b, 0x4C);
	emit_b(b, 0x89);
	emit_b(b, 0xEA); /* mov rdx, r13 */
	emit_b(b, 0x48);
	emit_b(b, 0x89);
	emit_b(b, 0xD9); /* mov rcx, rbx */
	emit_b(b, 0x41);
	emit_b(b, 0xB8);
	emit_u32(b, ci ? 1u : 0u); /* mov r8d, ci */
	emit_b(b, 0x48);
	emit_b(b, 0xB8);
	emit_u64(b, (uint64_t)(uintptr_t)vlc_class_step_utf8); /* mov rax, fn */
	emit_b(b, 0xFF);
	emit_b(b, 0xD0); /* call rax */
	emit_b(b, 0x48);
	emit_b(b, 0x83);
	emit_b(b, 0xC4);
	emit_b(b, 0x08); /* add rsp, 8 */
	emit_b(b, 0x41);
	emit_b(b, 0x5B); /* pop r11 */
	emit_b(b, 0x41);
	emit_b(b, 0x5A); /* pop r10 */
	emit_b(b, 0x41);
	emit_b(b, 0x59); /* pop r9 */
	emit_b(b, 0x41);
	emit_b(b, 0x58); /* pop r8 */
	emit_b(b, 0x5E); /* pop rsi */
	emit_b(b, 0x5A); /* pop rdx */
	emit_b(b, 0x59); /* pop rcx */
}

static bool jit_supported(const vlc_bytecode_prog_t *prog)
{
	if (!prog || prog->needs_ast_fallback || prog->code_len == 0 || prog->capture_count > 31)
		return false;
	for (size_t i = 0; i < prog->code_len; i++)
	{
		vlc_op_t op = prog->code[i].op;

		switch (op)
		{
		case VLC_OP_CLASS:
		case VLC_OP_CLASS_PLUS:
		case VLC_OP_CLASS_STAR:
		case VLC_OP_CLASS_REPEAT:
			if (prog->code[i].class_id >= prog->classes_len)
				return false;
			break;
		case VLC_OP_NOP:
		case VLC_OP_CHAR:
		case VLC_OP_ANY:
		case VLC_OP_CHAR_PLUS:
		case VLC_OP_ANY_PLUS:
		case VLC_OP_CHAR_STAR:
		case VLC_OP_ANY_STAR:
		case VLC_OP_CHAR_REPEAT:
		case VLC_OP_JUMP:
		case VLC_OP_SPLIT:
		case VLC_OP_SAVE:
		case VLC_OP_ANCHOR_BOS:
		case VLC_OP_ANCHOR_EOS:
		case VLC_OP_ANCHOR_EOS_NL:
		case VLC_OP_ANCHOR_BOL:
		case VLC_OP_ANCHOR_EOL:
		case VLC_OP_WORD_BOUNDARY:
		case VLC_OP_MATCH:
		case VLC_OP_CALL:
		case VLC_OP_RETURN:
		case VLC_OP_CODE_UNIT:
		case VLC_OP_BT_SAVE:
		case VLC_OP_BT_CUT:
		case VLC_OP_UTF8_CHAR:
		case VLC_OP_UPROP:
		case VLC_OP_NEWLINE_SEQ:
		case VLC_OP_GRAPHEME:
		case VLC_OP_BACKREF:
		case VLC_OP_NAMED_BACKREF:
		case VLC_OP_LOOK_START:
		case VLC_OP_LOOK_END:
		case VLC_OP_LOOKBEHIND:
		case VLC_OP_VERB:
			break;
		case VLC_OP_COND_CHECK:
		case VLC_OP_SAVE_END:
		case VLC_OP_MARK:
		case VLC_OP_LOOP_BACK:
			break;

		default:
			return false;
		}
	}
	return true;
}

static const uint8_t jit_word_tab[256] = {
	['0'] = 1, ['1'] = 1, ['2'] = 1, ['3'] = 1, ['4'] = 1, ['5'] = 1, ['6'] = 1, ['7'] = 1, ['8'] = 1, ['9'] = 1, ['A'] = 1, ['B'] = 1, ['C'] = 1, ['D'] = 1, ['E'] = 1, ['F'] = 1, ['G'] = 1, ['H'] = 1, ['I'] = 1, ['J'] = 1, ['K'] = 1, ['L'] = 1, ['M'] = 1, ['N'] = 1, ['O'] = 1, ['P'] = 1, ['Q'] = 1, ['R'] = 1, ['S'] = 1, ['T'] = 1, ['U'] = 1, ['V'] = 1, ['W'] = 1, ['X'] = 1, ['Y'] = 1, ['Z'] = 1, ['_'] = 1, ['a'] = 1, ['b'] = 1, ['c'] = 1, ['d'] = 1, ['e'] = 1, ['f'] = 1, ['g'] = 1, ['h'] = 1, ['i'] = 1, ['j'] = 1, ['k'] = 1, ['l'] = 1, ['m'] = 1, ['n'] = 1, ['o'] = 1, ['p'] = 1, ['q'] = 1, ['r'] = 1, ['s'] = 1, ['t'] = 1, ['u'] = 1, ['v'] = 1, ['w'] = 1, ['x'] = 1, ['y'] = 1, ['z'] = 1};
/* Walks back from `from` over the ASCII members of the leading class (tab[b]==1).
 * A byte >= 0x80 (tab[b]==2) may belong to a multi-byte member, so where the run really
 * starts is unknown: give up (*ok = false) and let the caller start at `pos`. */
static size_t lead_back_scan(const uint8_t *subject, size_t pos, size_t from, const uint8_t *tab, bool *ok)
{
	size_t back = from;
	*ok = true;
	while (back > pos)
	{
		uint8_t t = tab[subject[back - 1]];
		if (t == 1)
			back--;
		else if (t == 2)
		{
			*ok = false;
			return pos;
		}
		else
			break;
	}
	return back;
}

static inline int vlc_ctz32(uint32_t v)
{
#if defined(__GNUC__)
	return __builtin_ctz(v);
#else
	int i = 0;
	while (((v >> i) & 1u) == 0u)
		i++;
	return i;
#endif
}

// Detects whether the ASCII member set of a class table is a union of at
// most two contiguous ranges (e.g. letters, digits, hex digits). Returns
// the number of ranges (0 = not eligible) and fills lo[]/hi[] with the
// inclusive bounds. Any UTF-8 involvement (tab[b] == 2) disables the path.
static int jit_class_ascii_ranges(const uint8_t *tab, uint8_t *lo, uint8_t *hi)
{
	for (int cb = 0; cb < 256; cb++)
	{
		if (tab[cb] == 2)
			return 0;
		if (tab[cb] == 1 && cb >= 128)
			return 0;
	}
	int nr = 0;
	int cb = 0;
	while (cb < 128)
	{
		while (cb < 128 && tab[cb] != 1)
			cb++;
		if (cb >= 128)
			break;
		int start = cb;
		while (cb + 1 < 128 && tab[cb + 1] == 1)
			cb++;
		if (nr == 2)
			return 0;
		lo[nr] = (uint8_t)start;
		hi[nr] = (uint8_t)cb;
		nr++;
		cb++;
	}
	return nr;
}

vlc_jit_prog_t *vlc_jit_compile(const vlc_bytecode_prog_t *prog)
{
	if (!jit_supported(prog))
		return NULL;
	size_t map_sz = 65536;
	uint8_t *mem = jit_mem_alloc(map_sz);
	if (!mem)
		return NULL;
	jit_buf_t b = {.buf = mem, .len = 0, .cap = map_sz, .oom = false};
	/* Save/restore only the capture slots actually in use (2*(groups+1)),
	 * not all 16: this is the dominant backtrack-frame cost for patterns
	 * with few or no captures (e.g. \w+ing\b, \b\w+\b). */
	size_t nslots = 2 * ((size_t)prog->capture_count + 1);
	if (nslots > VLC_JIT_MAX_SLOTS)
		nslots = VLC_JIT_MAX_SLOTS;

	bool has_calls = false;
	bool has_skip_commit = false;
	for (size_t i = 0; i < prog->code_len; i++)
	{
		if (prog->code[i].op == VLC_OP_CALL)
			has_calls = true;
		else if (prog->code[i].op == VLC_OP_VERB && (prog->code[i].ch == 4 || prog->code[i].ch == 5))
			has_skip_commit = true;
	}

	/* Prologue: push rbx,r12,r13,r14,r15; sub rsp, 3656; save r8(bt_base), r9(bt_end) */
	emit_b(&b, 0x53);
	emit_b(&b, 0x41);
	emit_b(&b, 0x54);
	emit_b(&b, 0x41);
	emit_b(&b, 0x55);
	emit_b(&b, 0x41);
	emit_b(&b, 0x56);
	emit_b(&b, 0x41);
	emit_b(&b, 0x57);
	emit_b(&b, 0x48);
	emit_b(&b, 0x81);
	emit_b(&b, 0xEC);
	emit_u32(&b, 3656u);
#if defined(_WIN32)
	/* Touch [rsp] to trigger Windows stack guard page commit (frame < 4096 bytes) */
	emit_b(&b, 0x48);
	emit_b(&b, 0x89);
	emit_b(&b, 0x04);
	emit_b(&b, 0x24);
#endif
	emit_b(&b, 0x4C);
	emit_b(&b, 0x89);
	emit_b(&b, 0x04);
	emit_b(&b, 0x24);
	emit_b(&b, 0x4C);
	emit_b(&b, 0x89);
	emit_b(&b, 0x4C);
	emit_b(&b, 0x24);
	emit_b(&b, 0x08);
	emit_b(&b, 0x48);
	emit_b(&b, 0x8B);
	emit_b(&b, 0x84);
	emit_b(&b, 0x24);
	emit_u32(&b, 3704u);
	emit_b(&b, 0x48);
	emit_b(&b, 0x89);
	emit_b(&b, 0x44);
	emit_b(&b, 0x24);
	emit_b(&b, 0x10);
	if (has_calls)
	{
		emit_b(&b, 0x48);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3712u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x89);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3608u);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x40);
		emit_b(&b, 0x08);
		emit_u32(&b, 0u);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x40);
		emit_b(&b, 0x10);
		emit_u32(&b, 0u);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3616u);
		emit_u32(&b, 0u);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3624u);
		emit_u32(&b, 1u);
	}
	if (has_skip_commit)
	{
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3632u);
		emit_u32(&b, 0xFFFFFFFFu);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3640u);
		emit_u32(&b, 0u);
	}
	emit_b(&b, 0x49);
	emit_b(&b, 0x89);
	emit_b(&b, 0xFC);
	emit_b(&b, 0x49);
	emit_b(&b, 0x89);
	emit_b(&b, 0xF5);
	emit_b(&b, 0x48);
	emit_b(&b, 0x89);
	emit_b(&b, 0xD3);
	emit_b(&b, 0x49);
	emit_b(&b, 0x89);
	emit_b(&b, 0xCE);
	emit_b(&b, 0x4D);
	emit_b(&b, 0x89);
	emit_b(&b, 0xC7);
	if (prog->mark_count > 0)
	{
		uint32_t mc = (prog->mark_count < VLC_MAX_MARKS) ? prog->mark_count : VLC_MAX_MARKS;
		emit_b(&b, 0x48);
		emit_b(&b, 0x8D);
		emit_b(&b, 0xBC);
		emit_b(&b, 0x24);
		emit_u32(&b, 1560u);
		emit_b(&b, 0xB9);
		emit_u32(&b, mc);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0xC0);
		emit_u32(&b, 0xFFFFFFFFu);
		emit_b(&b, 0xF3);
		emit_b(&b, 0x48);
		emit_b(&b, 0xAB);
	}
	emit_b(&b, 0xE9);
	size_t entry_jmp = b.len;
	emit_u32(&b, 0);

	size_t epilogue_off = b.len;
	emit_b(&b, 0x48);
	emit_b(&b, 0x81);
	emit_b(&b, 0xC4);
	emit_u32(&b, 3656u);
	emit_b(&b, 0x41);
	emit_b(&b, 0x5F);
	emit_b(&b, 0x41);
	emit_b(&b, 0x5E);
	emit_b(&b, 0x41);
	emit_b(&b, 0x5D);
	emit_b(&b, 0x41);
	emit_b(&b, 0x5C);
	emit_b(&b, 0x5B);
	emit_b(&b, 0xC3);

	vlc_jit_prog_t *jp = calloc(1, sizeof(vlc_jit_prog_t));
	if (!jp)
	{
		jit_mem_free(mem, map_sz);
		return NULL;
	}
	if (prog->has_start_bitmap)
	{
		jp->use_bm = true;
		for (int c = 0; c < 256; c++)
			jp->bm_tab[c] = (uint8_t)((prog->start_bitmap[c >> 3] >> (c & 7)) & 1u);
	}

	typedef struct
	{
		size_t disp_off;
		size_t target_pc;
	} fixup_t;
	fixup_t *fixups = calloc(prog->code_len * 8 + 32, sizeof(fixup_t));
	if (!fixups)
	{
		free(jp);
		jit_mem_free(mem, map_sz);
		return NULL;
	}
	size_t nfix = 0;
	size_t bt_off = b.len;
	emit_b(&b, 0x4C);
	emit_b(&b, 0x3B);
	emit_b(&b, 0x3C);
	emit_b(&b, 0x24);
	emit_b(&b, 0x0F);
	emit_b(&b, 0x87);
	size_t j_has_bt = b.len;
	emit_u32(&b, 0);
	size_t j_abort = 0;
	if (has_skip_commit)
	{
		emit_b(&b, 0x48);
		emit_b(&b, 0x83);
		emit_b(&b, 0xBC);
		emit_b(&b, 0x24);
		emit_u32(&b, 3640u);
		emit_b(&b, 0x00);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x85);
		j_abort = b.len;
		emit_u32(&b, 0);
	}
	emit_b(&b, 0x48);
	emit_b(&b, 0x83);
	emit_b(&b, 0x7C);
	emit_b(&b, 0x24);
	emit_b(&b, 0x10);
	emit_b(&b, 0x00);
	emit_b(&b, 0x0F);
	emit_b(&b, 0x84);
	size_t j_nosm = b.len;
	emit_u32(&b, 0);
	/* Restart one byte after the START of the failed attempt (slot 0), not after the
	 * position where it died: the attempt may have consumed input (e.g. \w\d on "aa1"). */
	emit_b(&b, 0x49);
	emit_b(&b, 0x8B);
	emit_b(&b, 0x1E); /* mov rbx, [r14] */
	/* A failed attempt may have left captures set (nothing was left to restore them):
	 * start the next attempt with all captures unset, as the VM does per start position. */
	for (size_t s = 1; s < nslots; s++)
	{
		emit_b(&b, 0x49);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x86);
		emit_u32(&b, (uint32_t)(s * 8));
		emit_u32(&b, 0xFFFFFFFFu); /* mov qword [r14+s*8], -1 */
	}
	if (has_calls)
	{
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3616u);
		emit_u32(&b, 0u);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3624u);
		emit_u32(&b, 1u);
	}
	if (prog->mark_count > 0)
	{
		uint32_t mc = (prog->mark_count < VLC_MAX_MARKS) ? prog->mark_count : VLC_MAX_MARKS;
		emit_b(&b, 0x48);
		emit_b(&b, 0x8D);
		emit_b(&b, 0xBC);
		emit_b(&b, 0x24);
		emit_u32(&b, 1560u);
		emit_b(&b, 0xB9);
		emit_u32(&b, mc);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0xC0);
		emit_u32(&b, 0xFFFFFFFFu);
		emit_b(&b, 0xF3);
		emit_b(&b, 0x48);
		emit_b(&b, 0xAB);
	}
	emit_b(&b, 0x48);
	emit_b(&b, 0xFF);
	emit_b(&b, 0xC3);
	if (has_skip_commit)
	{
		emit_b(&b, 0x48);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3632u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x83);
		emit_b(&b, 0xF8);
		emit_b(&b, 0xFF);
		emit_b(&b, 0x74);
		size_t j_nosk = b.len;
		emit_b(&b, 0);
		emit_b(&b, 0x48);
		emit_b(&b, 0x39);
		emit_b(&b, 0xD8);
		emit_b(&b, 0x76);
		size_t j_rsk = b.len;
		emit_b(&b, 0);
		emit_b(&b, 0x48);
		emit_b(&b, 0x89);
		emit_b(&b, 0xC3);
		patch_rel8(&b, j_rsk, b.len);
		emit_b(&b, 0x48);
		emit_b(&b, 0xC7);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3632u);
		emit_u32(&b, 0xFFFFFFFFu);
		patch_rel8(&b, j_nosk, b.len);
	}
	size_t j_eos_sm = 0, j_hit_sm = 0;
	if (prog->has_fixed_off)
	{
		// Fast SSE2 + scalar scan for fixed_off_char at [rbx + fixed_off_pos] inside JIT
		uint8_t foff = prog->fixed_off_pos;
		uint8_t fch = prog->fixed_off_char;
#if defined(__SSE2__)
		uint32_t rep = (uint32_t)fch * 0x01010101u;
		emit_b(&b, 0xB8);
		emit_u32(&b, rep);
		emit_b(&b, 0x66);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x6E);
		emit_b(&b, 0xC0); // movd xmm0, eax
		emit_b(&b, 0x66);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x70);
		emit_b(&b, 0xC0);
		emit_b(&b, 0x00); // pshufd xmm0, xmm0, 0
		size_t sse_lp = b.len;
		emit_b(&b, 0x48);
		emit_b(&b, 0x8D);
		emit_b(&b, 0x43);
		emit_b(&b, (uint8_t)(foff + 16u)); // lea rax, [rbx + foff + 16]
		emit_b(&b, 0x4C);
		emit_b(&b, 0x39);
		emit_b(&b, 0xE8); // cmp rax, r13
		emit_b(&b, 0x0F);
		emit_b(&b, 0x87);
		size_t j_to_sc = b.len;
		emit_u32(&b, 0); // ja scalar_lp
		emit_b(&b, 0xF3);
		emit_b(&b, 0x41);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x6F);
		emit_b(&b, 0x4C);
		emit_b(&b, 0x1C);
		emit_b(&b, foff); // movdqu xmm1, [r12 + rbx + foff]
		emit_b(&b, 0x66);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x74);
		emit_b(&b, 0xC8); // pcmpeqb xmm1, xmm0
		emit_b(&b, 0x66);
		emit_b(&b, 0x0F);
		emit_b(&b, 0xD7);
		emit_b(&b, 0xC1); // pmovmskb eax, xmm1
		emit_b(&b, 0x85);
		emit_b(&b, 0xC0); // test eax, eax
		emit_b(&b, 0x75);
		size_t j_sse_hit = b.len;
		emit_b(&b, 0); // jnz sse_hit
		emit_b(&b, 0x48);
		emit_b(&b, 0x83);
		emit_b(&b, 0xC3);
		emit_b(&b, 0x10); // add rbx, 16
		emit_b(&b, 0xE9);
		emit_u32(&b, (uint32_t)((int32_t)sse_lp - (int32_t)(b.len + 4))); // jmp sse_lp
		patch_rel8(&b, j_sse_hit, b.len);
		emit_b(&b, 0x0F);
		emit_b(&b, 0xBC);
		emit_b(&b, 0xC0); // bsf eax, eax
		emit_b(&b, 0x48);
		emit_b(&b, 0x01);
		emit_b(&b, 0xC3); // add rbx, rax
		emit_b(&b, 0xE9);
		j_hit_sm = b.len;
		emit_u32(&b, 0); // jmp hit_sm
		patch_rel32(&b, j_to_sc, b.len);
#endif
		size_t lp = b.len;
		emit_b(&b, 0x48);
		emit_b(&b, 0x8D);
		emit_b(&b, 0x43);
		emit_b(&b, foff); // lea rax, [rbx + foff]
		emit_b(&b, 0x4C);
		emit_b(&b, 0x39);
		emit_b(&b, 0xE8); // cmp rax, r13
		emit_b(&b, 0x0F);
		emit_b(&b, 0x83);
		j_eos_sm = b.len;
		emit_u32(&b, 0); // jae ret_nm
		emit_b(&b, 0x41);
		emit_b(&b, 0x80);
		emit_b(&b, 0x3C);
		emit_b(&b, 0x04);
		emit_b(&b, fch); // cmp byte [r12 + rax], fch
		emit_b(&b, 0x0F);
		emit_b(&b, 0x84);
		size_t j_sc_hit = b.len;
		emit_u32(&b, 0); // je hit_sm
		emit_b(&b, 0x48);
		emit_b(&b, 0xFF);
		emit_b(&b, 0xC3); // inc rbx
		emit_b(&b, 0xE9);
		emit_u32(&b, (uint32_t)((int32_t)lp - (int32_t)(b.len + 4))); // jmp lp
		patch_rel32(&b, j_sc_hit, b.len);
	}
	else if (jp->use_bm)
	{
		emit_b(&b, 0x48);
		emit_b(&b, 0xB9);
		emit_u64(&b, (uint64_t)(uintptr_t)jp->bm_tab);
		size_t lp = b.len;
		emit_b(&b, 0x4C);
		emit_b(&b, 0x39);
		emit_b(&b, 0xEB);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x83);
		j_eos_sm = b.len;
		emit_u32(&b, 0);
		emit_b(&b, 0x41);
		emit_b(&b, 0x0F);
		emit_b(&b, 0xB6);
		emit_b(&b, 0x04);
		emit_b(&b, 0x1C);
		emit_b(&b, 0x80);
		emit_b(&b, 0x3C);
		emit_b(&b, 0x01);
		emit_b(&b, 0x00);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x85);
		j_hit_sm = b.len;
		emit_u32(&b, 0);
		emit_b(&b, 0x48);
		emit_b(&b, 0xFF);
		emit_b(&b, 0xC3);
		emit_b(&b, 0xE9);
		emit_u32(&b, (uint32_t)((int32_t)lp - (int32_t)(b.len + 4)));
	}
	else
	{
		size_t lp = b.len;
		emit_b(&b, 0x4C);
		emit_b(&b, 0x39);
		emit_b(&b, 0xEB);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x87);
		j_eos_sm = b.len;
		emit_u32(&b, 0);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x84);
		j_hit_sm = b.len;
		emit_u32(&b, 0);
		emit_b(&b, 0x41);
		emit_b(&b, 0x0F);
		emit_b(&b, 0xB6);
		emit_b(&b, 0x04);
		emit_b(&b, 0x1C);
		emit_b(&b, 0x24);
		emit_b(&b, 0xC0);
		emit_b(&b, 0x3C);
		emit_b(&b, 0x80);
		emit_b(&b, 0x0F);
		emit_b(&b, 0x85);
		size_t j_hit2 = b.len;
		emit_u32(&b, 0);
		emit_b(&b, 0x48);
		emit_b(&b, 0xFF);
		emit_b(&b, 0xC3);
		emit_b(&b, 0xE9);
		emit_u32(&b, (uint32_t)((int32_t)lp - (int32_t)(b.len + 4)));
		patch_rel32(&b, j_hit2, b.len);
	}
	patch_rel32(&b, j_hit_sm, b.len);
	emit_b(&b, 0x49);
	emit_b(&b, 0x89);
	emit_b(&b, 0x1E);
	emit_b(&b, 0xE9);
	fixups[nfix++] = (fixup_t){b.len, 0};
	emit_u32(&b, 0);
	size_t ret_nm = b.len;
	if (has_skip_commit)
		patch_rel32(&b, j_abort, ret_nm);
	patch_rel32(&b, j_nosm, ret_nm);
	patch_rel32(&b, j_eos_sm, ret_nm);
	if (has_skip_commit)
	{
		emit_b(&b, 0x48);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3720u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x85);
		emit_b(&b, 0xC0);
		emit_b(&b, 0x74);
		size_t j_nvo = b.len;
		emit_b(&b, 0);
		emit_b(&b, 0x48);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x8C);
		emit_b(&b, 0x24);
		emit_u32(&b, 3632u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x89);
		emit_b(&b, 0x08);
		emit_b(&b, 0x48);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x8C);
		emit_b(&b, 0x24);
		emit_u32(&b, 3640u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x89);
		emit_b(&b, 0x48);
		emit_b(&b, 0x08);
		patch_rel8(&b, j_nvo, b.len);
	}
	emit_b(&b, 0x48);
	emit_b(&b, 0xC7);
	emit_b(&b, 0xC0);
	emit_u32(&b, (uint32_t)-1);
	emit_b(&b, 0xE9);
	size_t fail_ep_j = b.len;
	emit_u32(&b, 0);
	patch_rel32(&b, fail_ep_j, epilogue_off);
	patch_rel32(&b, j_has_bt, b.len);

	emit_b(&b, 0x49);
	emit_b(&b, 0x81);
	emit_b(&b, 0xEF);
	emit_u32(&b, (uint32_t)sizeof(vlc_jit_bt_t));
	if (prog->mark_count > 0)
	{
		emit_b(&b, 0x49);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x87);
		emit_u32(&b, 536u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x85);
		emit_b(&b, 0xC0);
		emit_b(&b, 0x74);
		size_t j_nomark = b.len;
		emit_b(&b, 0);
		emit_b(&b, 0x49);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x4F);
		emit_b(&b, 0x08);
		emit_b(&b, 0x48);
		emit_b(&b, 0x89);
		emit_b(&b, 0x8C);
		emit_b(&b, 0xC4);
		emit_u32(&b, 1552u);
		emit_b(&b, 0xE9);
		fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
		emit_u32(&b, 0);
		patch_rel8(&b, j_nomark, b.len);
	}
	for (size_t s = 0; s < nslots; s++)
	{
		emit_b(&b, 0x49);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x87);
		emit_u32(&b, (uint32_t)(24 + s * 8));
		emit_b(&b, 0x49);
		emit_b(&b, 0x89);
		emit_b(&b, 0x86);
		emit_u32(&b, (uint32_t)(s * 8));
	}
	if (has_calls)
	{
		emit_b(&b, 0x41);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x87);
		emit_u32(&b, 544u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x89);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3616u);
		emit_b(&b, 0x41);
		emit_b(&b, 0x8B);
		emit_b(&b, 0x87);
		emit_u32(&b, 548u);
		emit_b(&b, 0x48);
		emit_b(&b, 0x89);
		emit_b(&b, 0x84);
		emit_b(&b, 0x24);
		emit_u32(&b, 3624u);
	}
	emit_b(&b, 0x49);
	emit_b(&b, 0x8B);
	emit_b(&b, 0x5F);
	emit_b(&b, 0x08);
	emit_b(&b, 0x49);
	emit_b(&b, 0x8B);
	emit_b(&b, 0x47);
	emit_b(&b, 0x10);
	emit_b(&b, 0x48);
	emit_b(&b, 0x85);
	emit_b(&b, 0xC0);
	emit_b(&b, 0x74);
	size_t j_ord1 = b.len;
	emit_b(&b, 0);
	emit_b(&b, 0x48);
	emit_b(&b, 0xFF);
	emit_b(&b, 0xCB);
	emit_b(&b, 0x48);
	emit_b(&b, 0xFF);
	emit_b(&b, 0xC8);
	emit_b(&b, 0x48);
	emit_b(&b, 0x39);
	emit_b(&b, 0xC3);
	emit_b(&b, 0x76);
	size_t j_ord2 = b.len;
	emit_b(&b, 0);
	emit_b(&b, 0x49);
	emit_b(&b, 0x89);
	emit_b(&b, 0x5F);
	emit_b(&b, 0x08);
	emit_b(&b, 0x49);
	emit_b(&b, 0x8B);
	emit_b(&b, 0x07);
	emit_b(&b, 0x49);
	emit_b(&b, 0x81);
	emit_b(&b, 0xC7);
	emit_u32(&b, (uint32_t)sizeof(vlc_jit_bt_t));
	emit_b(&b, 0xFF);
	emit_b(&b, 0xE0);
	patch_rel8(&b, j_ord1, b.len);
	patch_rel8(&b, j_ord2, b.len);
	emit_b(&b, 0x41);
	emit_b(&b, 0xFF);
	emit_b(&b, 0x27);

	size_t ovf_off = b.len;
	emit_b(&b, 0x48);
	emit_b(&b, 0xC7);
	emit_b(&b, 0xC0);
	emit_u32(&b, (uint32_t)-2);
	emit_b(&b, 0xE9);
	size_t ovf_j = b.len;
	emit_u32(&b, 0);
	patch_rel32(&b, ovf_j, epilogue_off);
	patch_rel32(&b, entry_jmp, b.len);
	size_t *pc_off = calloc(prog->code_len + 1, sizeof(size_t));
	if (!pc_off)
	{
		free(fixups);
		free(jp);
		jit_mem_free(mem, map_sz);
		return NULL;
	}

	for (size_t pc = 0; pc < prog->code_len; pc++)
	{
		pc_off[pc] = b.len;
		const vlc_insn_t *in = &prog->code[pc];
		bool ci = (in->flags & 1) != 0;
		bool dotall = (in->flags & 2) != 0;

		switch (in->op)
		{
		case VLC_OP_NOP:
			break;
		case VLC_OP_CALL:
		{
			uint32_t gid = in->slot;
			if (!prog->group_entry || gid > prog->capture_count || prog->group_entry[gid] < 0 ||
				(size_t)prog->group_entry[gid] >= prog->code_len)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				break;
			}
			size_t entry_pc = (size_t)prog->group_entry[gid];
			emit_b(&b, 0x48);
			emit_b(&b, 0x8B);
			emit_b(&b, 0xB4);
			emit_b(&b, 0x24);
			emit_u32(&b, 3608u);
			emit_b(&b, 0x48);
			emit_b(&b, 0x8B);
			emit_b(&b, 0x8C);
			emit_b(&b, 0x24);
			emit_u32(&b, 3616u);
			emit_b(&b, 0x48);
			emit_b(&b, 0x69);
			emit_b(&b, 0xD1);
			emit_u32(&b, (uint32_t)sizeof(vlc_jit_call_node_t));
			emit_b(&b, 0x48);
			emit_b(&b, 0x01);
			emit_b(&b, 0xF2);
			emit_b(&b, 0x8B);
			emit_b(&b, 0x42);
			emit_b(&b, 0x10);
			emit_b(&b, 0x3D);
			emit_u32(&b, (uint32_t)VLC_MAX_CALL_DEPTH);
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0xFF);
			emit_b(&b, 0xC0);
			emit_b(&b, 0x4C);
			emit_b(&b, 0x8B);
			emit_b(&b, 0x84);
			emit_b(&b, 0x24);
			emit_u32(&b, 3624u);
			emit_b(&b, 0x49);
			emit_b(&b, 0x81);
			emit_b(&b, 0xF8);
			emit_u32(&b, (uint32_t)VLC_JIT_CALL_POOL_CAP);
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-2};
			emit_u32(&b, 0);
			emit_b(&b, 0x49);
			emit_b(&b, 0x69);
			emit_b(&b, 0xF8);
			emit_u32(&b, (uint32_t)sizeof(vlc_jit_call_node_t));
			emit_b(&b, 0x48);
			emit_b(&b, 0x01);
			emit_b(&b, 0xF7);
			emit_b(&b, 0x4C);
			emit_b(&b, 0x8D);
			emit_b(&b, 0x0D);
			fixups[nfix++] = (fixup_t){b.len, pc + 1};
			emit_u32(&b, 0);
			emit_b(&b, 0x4C);
			emit_b(&b, 0x89);
			emit_b(&b, 0x0F);
			emit_b(&b, 0xC7);
			emit_b(&b, 0x47);
			emit_b(&b, 0x08);
			emit_u32(&b, gid);
			emit_b(&b, 0x89);
			emit_b(&b, 0x4F);
			emit_b(&b, 0x0C);
			emit_b(&b, 0x89);
			emit_b(&b, 0x47);
			emit_b(&b, 0x10);
			emit_b(&b, 0x48);
			emit_b(&b, 0x83);
			emit_b(&b, 0xC7);
			emit_b(&b, 0x18);
			emit_b(&b, 0x4C);
			emit_b(&b, 0x89);
			emit_b(&b, 0xF6);
			emit_b(&b, 0xB9);
			emit_u32(&b, (uint32_t)nslots);
			emit_b(&b, 0xF3);
			emit_b(&b, 0x48);
			emit_b(&b, 0xA5);
			emit_b(&b, 0x4C);
			emit_b(&b, 0x89);
			emit_b(&b, 0x84);
			emit_b(&b, 0x24);
			emit_u32(&b, 3616u);
			emit_b(&b, 0x49);
			emit_b(&b, 0xFF);
			emit_b(&b, 0xC0);
			emit_b(&b, 0x4C);
			emit_b(&b, 0x89);
			emit_b(&b, 0x84);
			emit_b(&b, 0x24);
			emit_u32(&b, 3624u);
			emit_b(&b, 0xE9);
			fixups[nfix++] = (fixup_t){b.len, entry_pc};
			emit_u32(&b, 0);
			break;
		}
		case VLC_OP_RETURN:
		{
			if (!has_calls)
				break;
			uint32_t gid = in->slot;
			emit_b(&b, 0x48);
			emit_b(&b, 0x8B);
			emit_b(&b, 0x8C);
			emit_b(&b, 0x24);
			emit_u32(&b, 3616u);
			emit_b(&b, 0x48);
			emit_b(&b, 0x85);
			emit_b(&b, 0xC9);
			emit_b(&b, 0x74);
			size_t j_ft1 = b.len;
			emit_b(&b, 0);
			emit_b(&b, 0x48);
			emit_b(&b, 0x8B);
			emit_b(&b, 0xB4);
			emit_b(&b, 0x24);
			emit_u32(&b, 3608u);
			emit_b(&b, 0x48);
			emit_b(&b, 0x69);
			emit_b(&b, 0xD1);
			emit_u32(&b, (uint32_t)sizeof(vlc_jit_call_node_t));
			emit_b(&b, 0x48);
			emit_b(&b, 0x01);
			emit_b(&b, 0xF2);
			emit_b(&b, 0x81);
			emit_b(&b, 0x7A);
			emit_b(&b, 0x08);
			emit_u32(&b, gid);
			emit_b(&b, 0x75);
			size_t j_ft2 = b.len;
			emit_b(&b, 0);
			emit_b(&b, 0x48);
			emit_b(&b, 0x8D);
			emit_b(&b, 0x72);
			emit_b(&b, 0x18);
			emit_b(&b, 0x4C);
			emit_b(&b, 0x89);
			emit_b(&b, 0xF7);
			emit_b(&b, 0xB9);
			emit_u32(&b, (uint32_t)nslots);
			emit_b(&b, 0xF3);
			emit_b(&b, 0x48);
			emit_b(&b, 0xA5);
			emit_b(&b, 0x8B);
			emit_b(&b, 0x42);
			emit_b(&b, 0x0C);
			emit_b(&b, 0x48);
			emit_b(&b, 0x89);
			emit_b(&b, 0x84);
			emit_b(&b, 0x24);
			emit_u32(&b, 3616u);
			emit_b(&b, 0xFF);
			emit_b(&b, 0x22);
			patch_rel8(&b, j_ft1, b.len);
			patch_rel8(&b, j_ft2, b.len);
			break;
		}
		case VLC_OP_SAVE_END:
		{
			if (in->slot > 0 && in->slot < nslots)
			{
				if (in->class_id < VLC_MAX_MARKS)
				{
					emit_b(&b, 0x48);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x84);
					emit_b(&b, 0x24);
					emit_u32(&b, 1560u + in->class_id * 8u);
					emit_b(&b, 0x48);
					emit_b(&b, 0x83);
					emit_b(&b, 0xF8);
					emit_b(&b, 0xFF);
					emit_b(&b, 0x74);
					emit_b(&b, 0x07);
					emit_b(&b, 0x49);
					emit_b(&b, 0x89);
					emit_b(&b, 0x86);
					emit_u32(&b, (uint32_t)((in->slot - 1u) * 8u));
				}
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x9E);
				emit_u32(&b, (uint32_t)(in->slot * 8u));
			}
			break;
		}
		case VLC_OP_MARK:
		{
			if (in->slot >= VLC_MAX_MARKS)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				break;
			}
			emit_b(&b, 0x4C);
			emit_b(&b, 0x3B);
			emit_b(&b, 0x7C);
			emit_b(&b, 0x24);
			emit_b(&b, 0x08);
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-2};
			emit_u32(&b, 0);
			emit_b(&b, 0x48);
			emit_b(&b, 0x8D);
			emit_b(&b, 0x05);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0x49);
			emit_b(&b, 0x89);
			emit_b(&b, 0x07);
			emit_b(&b, 0x48);
			emit_b(&b, 0x8B);
			emit_b(&b, 0x84);
			emit_b(&b, 0x24);
			emit_u32(&b, 1560u + in->slot * 8u);
			emit_b(&b, 0x49);
			emit_b(&b, 0x89);
			emit_b(&b, 0x47);
			emit_b(&b, 0x08);
			emit_b(&b, 0x49);
			emit_b(&b, 0xC7);
			emit_b(&b, 0x47);
			emit_b(&b, 0x10);
			emit_u32(&b, 0u);
			emit_b(&b, 0x49);
			emit_b(&b, 0xC7);
			emit_b(&b, 0x87);
			emit_u32(&b, 536u);
			emit_u32(&b, in->slot + 1u);
			emit_b(&b, 0x49);
			emit_b(&b, 0x81);
			emit_b(&b, 0xC7);
			emit_u32(&b, (uint32_t)sizeof(vlc_jit_bt_t));
			emit_b(&b, 0x48);
			emit_b(&b, 0x89);
			emit_b(&b, 0x9C);
			emit_b(&b, 0x24);
			emit_u32(&b, 1560u + in->slot * 8u);
			break;
		}
		case VLC_OP_LOOP_BACK:
		{
			if (in->slot < VLC_MAX_MARKS)
			{
				emit_b(&b, 0x48);
				emit_b(&b, 0x3B);
				emit_b(&b, 0x9C);
				emit_b(&b, 0x24);
				emit_u32(&b, 1560u + in->slot * 8u);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x85);
				fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
				emit_u32(&b, 0);
			}
			else
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
				emit_u32(&b, 0);
			}
			break;
		}
		case VLC_OP_COND_CHECK:
		{
			if (in->ch == 2u)
			{
				if (!has_calls)
				{
					emit_b(&b, 0xE9);
					fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
					emit_u32(&b, 0);
				}
				else
				{
					emit_b(&b, 0x48);
					emit_b(&b, 0x83);
					emit_b(&b, 0xBC);
					emit_b(&b, 0x24);
					emit_u32(&b, 3616u);
					emit_b(&b, 0x00);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x84);
					fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
					emit_u32(&b, 0);
				}
			}
			else if (in->ch == 3u)
			{
				if (!has_calls)
				{
					emit_b(&b, 0xE9);
					fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
					emit_u32(&b, 0);
				}
				else
				{
					emit_b(&b, 0x48);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x8C);
					emit_b(&b, 0x24);
					emit_u32(&b, 3616u);
					emit_b(&b, 0x48);
					emit_b(&b, 0x85);
					emit_b(&b, 0xC9);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x84);
					fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
					emit_u32(&b, 0);
					emit_b(&b, 0x48);
					emit_b(&b, 0x8B);
					emit_b(&b, 0xB4);
					emit_b(&b, 0x24);
					emit_u32(&b, 3608u);
					emit_b(&b, 0x48);
					emit_b(&b, 0x69);
					emit_b(&b, 0xD1);
					emit_u32(&b, (uint32_t)sizeof(vlc_jit_call_node_t));
					emit_b(&b, 0x48);
					emit_b(&b, 0x01);
					emit_b(&b, 0xF2);
					emit_b(&b, 0x81);
					emit_b(&b, 0x7A);
					emit_b(&b, 0x08);
					emit_u32(&b, in->slot);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x85);
					fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
					emit_u32(&b, 0);
				}
			}
			else
			{
				emit_call_cond(&b, prog, (uint32_t)in->ch, in->slot);
				emit_b(&b, 0x48);
				emit_b(&b, 0x85);
				emit_b(&b, 0xC0); /* test rax, rax */
				emit_b(&b, 0x0F);
				emit_b(&b, 0x84);
				fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
				emit_u32(&b, 0); /* jz target */
			}
			break;
		}
		case VLC_OP_VERB:
		{
			uint8_t code = in->ch;
			if (code == 1)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0); /* jmp bt */
			}
			else if (code == 2)
			{
				if (nslots > 1)
				{
					/* if (slots[1] == -1) slots[1] = rbx */
					emit_b(&b, 0x49);
					emit_b(&b, 0x83);
					emit_b(&b, 0x7E);
					emit_b(&b, 0x08);
					emit_b(&b, 0xFF);
					emit_b(&b, 0x75);
					emit_b(&b, 0x04);
					emit_b(&b, 0x49);
					emit_b(&b, 0x89);
					emit_b(&b, 0x5E);
					emit_b(&b, 0x08);
				}
				emit_b(&b, 0xB8);
				emit_u32(&b, 1u); /* mov eax, 1 */
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-3};
				emit_u32(&b, 0);
			}
			else if (code == 3)
			{
				emit_b(&b, 0x4C);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x3C);
				emit_b(&b, 0x24); /* mov r15, [rsp] */
			}
			else if (code == 4)
			{
				emit_b(&b, 0x4C);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x3C);
				emit_b(&b, 0x24); /* mov r15, [rsp] */
				emit_b(&b, 0x48);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x84);
				emit_b(&b, 0x24);
				emit_u32(&b, 3632u);
				emit_b(&b, 0x48);
				emit_b(&b, 0x83);
				emit_b(&b, 0xF8);
				emit_b(&b, 0xFF);
				emit_b(&b, 0x74);
				size_t j_set = b.len;
				emit_b(&b, 0);
				emit_b(&b, 0x48);
				emit_b(&b, 0x39);
				emit_b(&b, 0xC3);
				emit_b(&b, 0x76);
				size_t j_keep = b.len;
				emit_b(&b, 0);
				patch_rel8(&b, j_set, b.len);
				emit_b(&b, 0x48);
				emit_b(&b, 0x89);
				emit_b(&b, 0x9C);
				emit_b(&b, 0x24);
				emit_u32(&b, 3632u);
				patch_rel8(&b, j_keep, b.len);
			}
			else if (code == 5)
			{
				emit_b(&b, 0x4C);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x3C);
				emit_b(&b, 0x24); /* mov r15, [rsp] */
				emit_b(&b, 0x48);
				emit_b(&b, 0xC7);
				emit_b(&b, 0x84);
				emit_b(&b, 0x24);
				emit_u32(&b, 3640u);
				emit_u32(&b, 1u);
			}
			break;
		}
		case VLC_OP_LOOK_START:
		{
			uint32_t reg = in->slot & 0xFFFFu;
			bool is_neg = (in->slot >> 16) != 0;
			if (reg >= VLC_MAX_BT_MARKS)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				break;
			}
			/* mov [rsp + 536 + reg*8], rbx */
			emit_b(&b, 0x48);
			emit_b(&b, 0x89);
			emit_b(&b, 0x9C);
			emit_b(&b, 0x24);
			emit_u32(&b, 536u + reg * 8u);
			if (is_neg)
			{
				emit_b(&b, 0x4C);
				emit_b(&b, 0x3B);
				emit_b(&b, 0x7C);
				emit_b(&b, 0x24);
				emit_b(&b, 0x08);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x83);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-2};
				emit_u32(&b, 0); /* jae ovf */
				emit_b(&b, 0x48);
				emit_b(&b, 0x8D);
				emit_b(&b, 0x05);
				fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
				emit_u32(&b, 0);
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x07);
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x5F);
				emit_b(&b, 0x08);
				emit_b(&b, 0x49);
				emit_b(&b, 0xC7);
				emit_b(&b, 0x47);
				emit_b(&b, 0x10);
				emit_u32(&b, 0);
				for (size_t s_i = 0; s_i < nslots; s_i++)
				{
					uint32_t so = (uint32_t)(s_i * 8), doff = (uint32_t)(24 + s_i * 8);
					emit_b(&b, 0x49);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x86);
					emit_u32(&b, so);
					emit_b(&b, 0x49);
					emit_b(&b, 0x89);
					emit_b(&b, 0x87);
					emit_u32(&b, doff);
				}
				if (prog->mark_count > 0)
				{
					emit_b(&b, 0x49);
					emit_b(&b, 0xC7);
					emit_b(&b, 0x87);
					emit_u32(&b, 536u);
					emit_u32(&b, 0u);
				}
				if (has_calls)
				{
					emit_b(&b, 0x48);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x84);
					emit_b(&b, 0x24);
					emit_u32(&b, 3616u);
					emit_b(&b, 0x41);
					emit_b(&b, 0x89);
					emit_b(&b, 0x87);
					emit_u32(&b, 544u);
					emit_b(&b, 0x48);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x84);
					emit_b(&b, 0x24);
					emit_u32(&b, 3624u);
					emit_b(&b, 0x41);
					emit_b(&b, 0x89);
					emit_b(&b, 0x87);
					emit_u32(&b, 548u);
				}
				emit_b(&b, 0x49);
				emit_b(&b, 0x81);
				emit_b(&b, 0xC7);
				emit_u32(&b, (uint32_t)sizeof(vlc_jit_bt_t));
			}
			/* mov [rsp + 1048 + reg*8], r15 */
			emit_b(&b, 0x4C);
			emit_b(&b, 0x89);
			emit_b(&b, 0xBC);
			emit_b(&b, 0x24);
			emit_u32(&b, 1048u + reg * 8u);
			break;
		}
		case VLC_OP_LOOK_END:
		{
			uint32_t reg = in->slot & 0xFFFFu;
			bool is_neg = (in->slot >> 16) != 0;
			if (reg >= VLC_MAX_BT_MARKS)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				break;
			}
			/* mov r15, [rsp + 1048 + reg*8] */
			emit_b(&b, 0x4C);
			emit_b(&b, 0x8B);
			emit_b(&b, 0xBC);
			emit_b(&b, 0x24);
			emit_u32(&b, 1048u + reg * 8u);
			if (is_neg)
			{
				emit_b(&b, 0x49);
				emit_b(&b, 0x81);
				emit_b(&b, 0xEF);
				emit_u32(&b, (uint32_t)sizeof(vlc_jit_bt_t));
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0); /* jmp bt */
			}
			else
			{
				/* mov rbx, [rsp + 536 + reg*8] */
				emit_b(&b, 0x48);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x9C);
				emit_b(&b, 0x24);
				emit_u32(&b, 536u + reg * 8u);
			}
			break;
		}
		case VLC_OP_LOOKBEHIND:
		{
			if (in->slot > 0)
			{
				emit_call_lookbehind(&b, in->slot);
				emit_b(&b, 0x48);
				emit_b(&b, 0x83);
				emit_b(&b, 0xF8);
				emit_b(&b, 0xFF); /* cmp rax, -1 */
				emit_b(&b, 0x0F);
				emit_b(&b, 0x84);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0); /* je bt */
				emit_b(&b, 0x48);
				emit_b(&b, 0x89);
				emit_b(&b, 0xC3); /* mov rbx, rax */
			}
			break;
		}
		case VLC_OP_BACKREF:
		{
			if (in->slot > 31u)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
			}
			else
			{
				emit_call_backref(&b, false, (uint64_t)in->slot, in->flags);
				emit_b(&b, 0x48);
				emit_b(&b, 0x83);
				emit_b(&b, 0xF8);
				emit_b(&b, 0xFF); /* cmp rax, -1 */
				emit_b(&b, 0x0F);
				emit_b(&b, 0x84);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0); /* je bt */
				emit_b(&b, 0x48);
				emit_b(&b, 0x01);
				emit_b(&b, 0xC3); /* add rbx, rax */
			}
			break;
		}
		case VLC_OP_NAMED_BACKREF:
		{
			if ((size_t)in->slot >= (size_t)prog->named_group_count || !prog->named_groups)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
			}
			else
			{
				emit_call_backref(&b, true, (uint64_t)(uintptr_t)&prog->named_groups[in->slot], in->flags);
				emit_b(&b, 0x48);
				emit_b(&b, 0x83);
				emit_b(&b, 0xF8);
				emit_b(&b, 0xFF); /* cmp rax, -1 */
				emit_b(&b, 0x0F);
				emit_b(&b, 0x84);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0); /* je bt */
				emit_b(&b, 0x48);
				emit_b(&b, 0x01);
				emit_b(&b, 0xC3); /* add rbx, rax */
			}
			break;
		}
		case VLC_OP_UTF8_CHAR:
		case VLC_OP_NEWLINE_SEQ:
		case VLC_OP_GRAPHEME:
		{
			jit_step4_fn fn = (in->op == VLC_OP_UTF8_CHAR) ? jit_utf8_char_step : (in->op == VLC_OP_NEWLINE_SEQ) ? jit_newline_step
																												 : jit_grapheme_step;
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0); /* jae bt */
			emit_call_step4(&b, fn, in->slot);
			emit_b(&b, 0x48);
			emit_b(&b, 0x85);
			emit_b(&b, 0xC0); /* test rax, rax */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x84);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0); /* jz bt */
			emit_b(&b, 0x48);
			emit_b(&b, 0x01);
			emit_b(&b, 0xC3); /* add rbx, rax */
			break;
		}
		case VLC_OP_CODE_UNIT:
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB);
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0x48);
			emit_b(&b, 0xFF);
			emit_b(&b, 0xC3);
			break;
		case VLC_OP_BT_SAVE:
			if (in->slot >= VLC_MAX_BT_MARKS)
			{
				emit_b(&b, 0xE9);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
			}
			else
			{
				emit_b(&b, 0x4C);
				emit_b(&b, 0x89);
				emit_b(&b, 0xBC);
				emit_b(&b, 0x24);
				emit_u32(&b, 24u + in->slot * 8u);
			}
			break;
		case VLC_OP_BT_CUT:
			if (in->slot < VLC_MAX_BT_MARKS)
			{
				emit_b(&b, 0x4C);
				emit_b(&b, 0x8B);
				emit_b(&b, 0xBC);
				emit_b(&b, 0x24);
				emit_u32(&b, 24u + in->slot * 8u);
			}
			break; /* RETURN: call_depth always 0 in JIT (CALL unsupported) */
		case VLC_OP_SAVE:
			if (in->slot < VLC_JIT_MAX_SLOTS)
			{
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x9E);
				emit_u32(&b, in->slot * 8u); /* mov [r14+slot*8], rbx */
			}
			break;
		case VLC_OP_CHAR:
		{
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0); /* jae bt */
			emit_b(&b, 0x41);
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x04);
			emit_b(&b, 0x1C); /* movzx eax, byte [r12+rbx] */
			uint8_t l = (uint8_t)(in->ch | 0x20u);
			if (ci && l >= 'a' && l <= 'z')
			{
				emit_b(&b, 0x83);
				emit_b(&b, 0xC8);
				emit_b(&b, 0x20); /* or eax, 0x20 */
				emit_b(&b, 0x3D);
				emit_u32(&b, l); /* cmp eax, l */
			}
			else
			{
				emit_b(&b, 0x3D);
				emit_u32(&b, in->ch); /* cmp eax, ch */
			}
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0); /* jne bt */
			emit_b(&b, 0x48);
			emit_b(&b, 0xFF);
			emit_b(&b, 0xC3); /* inc rbx */
			break;
		}
		case VLC_OP_ANY:
		{
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0x41);
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x04);
			emit_b(&b, 0x1C); /* movzx eax, [r12+rbx] */
			emit_b(&b, 0x3C);
			emit_b(&b, 0x80); /* cmp al, 0x80 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			size_t j_u8 = b.len;
			emit_u32(&b, 0);
			if (!dotall)
			{
				emit_b(&b, 0x3C);
				emit_b(&b, '\n');
				emit_b(&b, 0x0F);
				emit_b(&b, 0x84);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
			}
			emit_b(&b, 0x48);
			emit_b(&b, 0xFF);
			emit_b(&b, 0xC3); /* inc rbx */
			emit_b(&b, 0xEB);
			size_t j_done = b.len;
			emit_b(&b, 0);
			patch_rel32(&b, j_u8, b.len);
			emit_any_u8(&b, dotall);
			emit_b(&b, 0x48);
			emit_b(&b, 0x85);
			emit_b(&b, 0xC0);
			emit_b(&b, 0x0F);
			emit_b(&b, 0x84);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0x48);
			emit_b(&b, 0x01);
			emit_b(&b, 0xC3);
			patch_rel8(&b, j_done, b.len);
			break;
		}
		case VLC_OP_CLASS:
		{
			const vlc_char_class_t *cc = &prog->classes[in->class_id];
			const uint8_t *tab = ci ? cc->ci_tab : cc->tab;
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0x41);
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x04);
			emit_b(&b, 0x1C); /* movzx eax, [r12+rbx] */
			emit_b(&b, 0x48);
			emit_b(&b, 0xB9);
			emit_u64(&b, (uint64_t)(uintptr_t)tab); /* mov rcx, tab */
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x04);
			emit_b(&b, 0x01); /* movzx eax, [rcx+rax] */
			emit_b(&b, 0x3C);
			emit_b(&b, 0x02); /* cmp al, 2 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x84);
			size_t j_u8 = b.len;
			emit_u32(&b, 0); /* je utf8_cold */
			emit_b(&b, 0x3C);
			emit_b(&b, 0x01); /* cmp al, 1 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0); /* jne bt */
			emit_b(&b, 0x48);
			emit_b(&b, 0xFF);
			emit_b(&b, 0xC3); /* inc rbx */
			emit_b(&b, 0xEB);
			size_t j_done = b.len;
			emit_b(&b, 0);
			patch_rel32(&b, j_u8, b.len);
			emit_call_class_utf8(&b, cc, ci);
			emit_b(&b, 0x48);
			emit_b(&b, 0x85);
			emit_b(&b, 0xC0); /* test rax, rax */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x84);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0); /* jz bt */
			emit_b(&b, 0x48);
			emit_b(&b, 0x01);
			emit_b(&b, 0xC3); /* add rbx, rax */
			patch_rel8(&b, j_done, b.len);
			break;
		}
		case VLC_OP_ANCHOR_BOS:
			emit_b(&b, 0x48);
			emit_b(&b, 0x85);
			emit_b(&b, 0xDB); /* test rbx, rbx */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			break;
		case VLC_OP_ANCHOR_EOS:
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			break;
		case VLC_OP_ANCHOR_EOS_NL:
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x74);
			emit_b(&b, 0x18); /* je ok (+24) */
			emit_b(&b, 0x48);
			emit_b(&b, 0x8D);
			emit_b(&b, 0x43);
			emit_b(&b, 0x01); /* lea rax, [rbx+1] */
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xE8); /* cmp rax, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0x41);
			emit_b(&b, 0x80);
			emit_b(&b, 0x3C);
			emit_b(&b, 0x1C);
			emit_b(&b, '\n'); /* cmp byte [r12+rbx], '\n' */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			break;
		case VLC_OP_JUMP:
			emit_b(&b, 0xE9);
			fixups[nfix++] = (fixup_t){b.len, (size_t)in->target};
			emit_u32(&b, 0);
			break;
		case VLC_OP_MATCH:
			emit_b(&b, 0x48);
			emit_b(&b, 0x89);
			emit_b(&b, 0xD8); /* mov rax, rbx */
			emit_b(&b, 0xE9);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-3};
			emit_u32(&b, 0); /* jmp epilogue */
			break;
		case VLC_OP_ANCHOR_BOL:
			emit_b(&b, 0x48);
			emit_b(&b, 0x85);
			emit_b(&b, 0xDB); /* test rbx, rbx */
			emit_b(&b, 0x74);
			emit_b(&b, 0x15); /* jz ok (+21) */
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			emit_b(&b, 0x41);
			emit_b(&b, 0x80);
			emit_b(&b, 0x7C);
			emit_b(&b, 0x1C);
			emit_b(&b, 0xFF);
			emit_b(&b, '\n'); /* cmp [r12+rbx-1], '\n' */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			break;
		case VLC_OP_ANCHOR_EOL:
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x74);
			emit_b(&b, 0x0B); /* je ok (+11) */
			emit_b(&b, 0x41);
			emit_b(&b, 0x80);
			emit_b(&b, 0x3C);
			emit_b(&b, 0x1C);
			emit_b(&b, '\n');
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			break;
		case VLC_OP_SPLIT:
		{
			emit_b(&b, 0x4C);
			emit_b(&b, 0x3B);
			emit_b(&b, 0x7C);
			emit_b(&b, 0x24);
			emit_b(&b, 0x08); /* cmp r15, [rsp+8] */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-2};
			emit_u32(&b, 0); /* jae ovf */
			emit_b(&b, 0x48);
			emit_b(&b, 0x8D);
			emit_b(&b, 0x05);
			fixups[nfix++] = (fixup_t){b.len, (in->target >= 0) ? (size_t)in->target : (pc + 1)};
			emit_u32(&b, 0); /* lea rax, [rip+alt] */
			emit_b(&b, 0x49);
			emit_b(&b, 0x89);
			emit_b(&b, 0x07); /* mov [r15], rax */
			emit_b(&b, 0x49);
			emit_b(&b, 0x89);
			emit_b(&b, 0x5F);
			emit_b(&b, 0x08); /* mov [r15+8], rbx */
			emit_b(&b, 0x49);
			emit_b(&b, 0xC7);
			emit_b(&b, 0x47);
			emit_b(&b, 0x10);
			emit_u32(&b, 0); /* mov qword [r15+16], 0 */
			for (size_t s = 0; s < nslots; s++)
			{
				emit_b(&b, 0x49);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x86);
				emit_u32(&b, (uint32_t)(s * 8));
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x87);
				emit_u32(&b, (uint32_t)(24 + s * 8));
			}
			if (prog->mark_count > 0)
			{
				emit_b(&b, 0x49);
				emit_b(&b, 0xC7);
				emit_b(&b, 0x87);
				emit_u32(&b, 536u);
				emit_u32(&b, 0u);
			}
			if (has_calls)
			{
				emit_b(&b, 0x48);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x84);
				emit_b(&b, 0x24);
				emit_u32(&b, 3616u);
				emit_b(&b, 0x41);
				emit_b(&b, 0x89);
				emit_b(&b, 0x87);
				emit_u32(&b, 544u);
				emit_b(&b, 0x48);
				emit_b(&b, 0x8B);
				emit_b(&b, 0x84);
				emit_b(&b, 0x24);
				emit_u32(&b, 3624u);
				emit_b(&b, 0x41);
				emit_b(&b, 0x89);
				emit_b(&b, 0x87);
				emit_u32(&b, 548u);
			}
			emit_b(&b, 0x49);
			emit_b(&b, 0x81);
			emit_b(&b, 0xC7);
			emit_u32(&b, (uint32_t)sizeof(vlc_jit_bt_t));
			break;
		}
		case VLC_OP_CHAR_PLUS:
		case VLC_OP_CHAR_STAR:
		case VLC_OP_CHAR_REPEAT:
		case VLC_OP_CLASS_PLUS:
		case VLC_OP_CLASS_STAR:
		case VLC_OP_CLASS_REPEAT:
		case VLC_OP_ANY_PLUS:
		case VLC_OP_ANY_STAR:
		{
			bool is_cls = (in->op == VLC_OP_CLASS_PLUS || in->op == VLC_OP_CLASS_STAR || in->op == VLC_OP_CLASS_REPEAT);
			bool is_any = (in->op == VLC_OP_ANY_PLUS || in->op == VLC_OP_ANY_STAR);
			size_t min_r = (in->op == VLC_OP_CHAR_REPEAT || in->op == VLC_OP_CLASS_REPEAT) ? (in->slot >> 16) : in->slot;
			size_t max_r = (in->op == VLC_OP_CHAR_REPEAT || in->op == VLC_OP_CLASS_REPEAT) ? (in->slot & 0xFFFFu) : (size_t)-1;
			const uint8_t *tab = is_cls ? (ci ? prog->classes[in->class_id].ci_tab : prog->classes[in->class_id].tab) : NULL;
			/* Pure-ASCII class: tab[b]>=0x80 is never 2, so the non-ASCII
			 * overflow check can be dropped from the hot greedy loop. */
			bool cls_ascii = true;
			if (is_cls)
			{
				for (int cb = 128; cb < 256; cb++)
					if (tab[cb] == 2)
					{
						cls_ascii = false;
						break;
					}
			}
			// Range-run fast paths for pure-ASCII classes whose members form at
			// most two contiguous ranges: an exact fixed-count loop for bounded
			// repeats, an SSE2 scan for greedy runs. Generic loop stays as fallback.
			bool fixed_cnt = false;
			bool sse_run = false;
			uint8_t rlo[2] = {0x80, 0x80};
			uint8_t rhi[2] = {0x7F, 0x7F};
			if (is_cls && tab)
			{
				uint8_t alo[2];
				uint8_t ahi[2];
				int nr = jit_class_ascii_ranges(tab, alo, ahi);
				if (nr == 1)
				{
					// Empty second range: matches nothing, contributes nothing.
					alo[1] = 0x80;
					ahi[1] = 0x7F;
				}
				if (nr >= 1)
				{
					if (min_r == max_r && max_r >= 1 && max_r <= 8)
						fixed_cnt = true;
					else if (max_r == (size_t)-1 || max_r >= 8)
						sse_run = true;
					rlo[0] = alo[0];
					rhi[0] = ahi[0];
					rlo[1] = alo[1];
					rhi[1] = ahi[1];
				}
			}
			if (fixed_cnt)
			{
				// Exact repeat with min == max: bounds check once for all max_r bytes
				emit_b(&b, 0x48);
				emit_b(&b, 0x8D);
				emit_b(&b, 0x43);
				emit_b(&b, (uint8_t)max_r); // lea rax, [rbx + max_r]
				emit_b(&b, 0x4C);
				emit_b(&b, 0x39);
				emit_b(&b, 0xE8); // cmp rax, r13
				emit_b(&b, 0x0F);
				emit_b(&b, 0x87);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0); // ja bt
				size_t rem = max_r;
				if (rlo[0] == '0' && rhi[0] == '9')
				{
					// SWAR 4-digit check: ((w - 0x30303030) | (0x39393939 - w)) & 0x80808080 == 0
					while (rem >= 4)
					{
						emit_b(&b, 0x41);
						emit_b(&b, 0x8B);
						emit_b(&b, 0x04);
						emit_b(&b, 0x1C); // mov eax, [r12+rbx]
						emit_b(&b, 0x89);
						emit_b(&b, 0xC1); // mov ecx, eax
						emit_b(&b, 0x2D);
						emit_u32(&b, 0x30303030u); // sub eax, 0x30303030
						emit_b(&b, 0xBA);
						emit_u32(&b, 0x39393939u); // mov edx, 0x39393939
						emit_b(&b, 0x29);
						emit_b(&b, 0xCA); // sub edx, ecx
						emit_b(&b, 0x09);
						emit_b(&b, 0xD0); // or eax, edx
						emit_b(&b, 0xA9);
						emit_u32(&b, 0x80808080u); // test eax, 0x80808080
						emit_b(&b, 0x0F);
						emit_b(&b, 0x85);
						fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
						emit_u32(&b, 0); // jnz bt
						emit_b(&b, 0x48);
						emit_b(&b, 0x83);
						emit_b(&b, 0xC3);
						emit_b(&b, 0x04); // add rbx, 4
						rem -= 4;
					}
					while (rem >= 2)
					{
						emit_b(&b, 0x41);
						emit_b(&b, 0x0F);
						emit_b(&b, 0xB7);
						emit_b(&b, 0x04);
						emit_b(&b, 0x1C); // movzx eax, word [r12+rbx]
						emit_b(&b, 0x89);
						emit_b(&b, 0xC1); // mov ecx, eax
						emit_b(&b, 0x2D);
						emit_u32(&b, 0x00003030u); // sub eax, 0x3030
						emit_b(&b, 0xBA);
						emit_u32(&b, 0x00003939u); // mov edx, 0x3939
						emit_b(&b, 0x29);
						emit_b(&b, 0xCA); // sub edx, ecx
						emit_b(&b, 0x09);
						emit_b(&b, 0xD0); // or eax, edx
						emit_b(&b, 0xA9);
						emit_u32(&b, 0x00008080u); // test eax, 0x8080
						emit_b(&b, 0x0F);
						emit_b(&b, 0x85);
						fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
						emit_u32(&b, 0); // jnz bt
						emit_b(&b, 0x48);
						emit_b(&b, 0x83);
						emit_b(&b, 0xC3);
						emit_b(&b, 0x02); // add rbx, 2
						rem -= 2;
					}
				}
				uint8_t span = (uint8_t)(rhi[0] - rlo[0]);
				for (size_t k = 0; k < rem; k++)
				{
					emit_b(&b, 0x41);
					emit_b(&b, 0x0F);
					emit_b(&b, 0xB6);
					emit_b(&b, 0x04);
					emit_b(&b, 0x1C); // movzx eax, byte [r12+rbx]
					if (rlo[0] != 0)
					{
						emit_b(&b, 0x83);
						emit_b(&b, 0xE8);
						emit_b(&b, rlo[0]); // sub eax, lo
					}
					emit_b(&b, 0x3D);
					emit_u32(&b, (uint32_t)span); // cmp eax, span
					emit_b(&b, 0x0F);
					emit_b(&b, 0x87);
					fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
					emit_u32(&b, 0); // ja bt
					emit_b(&b, 0x48);
					emit_b(&b, 0xFF);
					emit_b(&b, 0xC3); // inc rbx
				}
				break;
			}
			emit_b(&b, 0x48);
			emit_b(&b, 0x89);
			emit_b(&b, 0xDA); // mov rdx, rbx (start_sp)
			emit_b(&b, 0x31);
			emit_b(&b, 0xC9); // xor ecx, ecx (cnt = 0)
			size_t j_sse_done = 0;
			if (is_cls)
			{
				emit_b(&b, 0x48);
				emit_b(&b, 0xBE);
				emit_u64(&b, (uint64_t)(uintptr_t)tab); // mov rsi, tab
#if defined(__SSE2__)
				if (sse_run)
				{
					// Inline scalar unroll (4 bytes) before SSE2 vector setup so short words exit fast
					size_t j_sc_exit[4];
					for (int u = 0; u < 4; u++)
					{
						emit_b(&b, 0x4C);
						emit_b(&b, 0x39);
						emit_b(&b, 0xEB); // cmp rbx, r13
						emit_b(&b, 0x0F);
						emit_b(&b, 0x83);
						j_sc_exit[u] = b.len;
						emit_u32(&b, 0); // jae loop_end
						emit_b(&b, 0x41);
						emit_b(&b, 0x0F);
						emit_b(&b, 0xB6);
						emit_b(&b, 0x04);
						emit_b(&b, 0x1C); // movzx eax, [r12+rbx]
						emit_b(&b, 0x80);
						emit_b(&b, 0x3C);
						emit_b(&b, 0x06);
						emit_b(&b, 0x01); // cmp byte [rsi+rax], 1
						emit_b(&b, 0x0F);
						emit_b(&b, 0x85);
						size_t j_sc_nom = b.len;
						emit_u32(&b, 0); // jne loop_end
						emit_b(&b, 0x48);
						emit_b(&b, 0xFF);
						emit_b(&b, 0xC3); // inc rbx
						emit_b(&b, 0x48);
						emit_b(&b, 0xFF);
						emit_b(&b, 0xC1); // inc rcx
						// Reuse j_sc_exit slot as second exit jump list by patching both at end
						fixups[nfix++] = (fixup_t){j_sc_nom, (size_t)-4};
					}
					// Inline SSE2 16-byte scan for runs >= 4 bytes (no C function call)
					// Signed bias 0x80 turns unsigned byte range [lo..hi] into signed [lo^0x80..hi^0x80]
					uint8_t bias = 0x80u;
					uint8_t l1_m1 = (uint8_t)((rlo[0] ^ bias) - 1u);
					uint8_t h1_p1 = (uint8_t)((rhi[0] ^ bias) + 1u);
					uint8_t l2_m1 = (uint8_t)((rlo[1] ^ bias) - 1u);
					uint8_t h2_p1 = (uint8_t)((rhi[1] ^ bias) + 1u);
					// Prepare xmm4 = 0x8080..., xmm0 = l1-1, xmm1 = h1+1, xmm2 = l2-1, xmm3 = h2+1
					emit_b(&b, 0xB8);
					emit_u32(&b, 0x80808080u);
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x6E);
					emit_b(&b, 0xE0); // movd xmm4, eax
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x70);
					emit_b(&b, 0xE4);
					emit_b(&b, 0x00); // pshufd xmm4, xmm4, 0
					uint8_t imm_vals[4] = {l1_m1, h1_p1, l2_m1, h2_p1};
					for (int r = 0; r < 4; r++)
					{
						uint32_t rep = (uint32_t)imm_vals[r] * 0x01010101u;
						emit_b(&b, 0xB8);
						emit_u32(&b, rep);
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0x6E);
						emit_b(&b, (uint8_t)(0xC0 + r * 8)); // movd xmm{r}, eax
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0x70);
						emit_b(&b, (uint8_t)(0xC0 + r * 9));
						emit_b(&b, 0x00); // pshufd xmm{r}, xmm{r}, 0
					}
					size_t sse_lp = b.len;
					// Check if rbx + 16 <= r13 (and rcx + 16 <= max_r if bounded)
					emit_b(&b, 0x48);
					emit_b(&b, 0x8D);
					emit_b(&b, 0x43);
					emit_b(&b, 0x10); // lea rax, [rbx+16]
					emit_b(&b, 0x4C);
					emit_b(&b, 0x39);
					emit_b(&b, 0xE8); // cmp rax, r13
					emit_b(&b, 0x0F);
					emit_b(&b, 0x87);
					size_t j_sse_tail = b.len;
					emit_u32(&b, 0); // ja scalar_tail
					size_t j_sse_max = 0;
					if (max_r != (size_t)-1)
					{
						emit_b(&b, 0x48);
						emit_b(&b, 0x8D);
						emit_b(&b, 0x41);
						emit_b(&b, 0x10); // lea rax, [rcx+16]
						emit_b(&b, 0x48);
						emit_b(&b, 0x3D);
						emit_u32(&b, (uint32_t)max_r); // cmp rax, max_r
						emit_b(&b, 0x0F);
						emit_b(&b, 0x87);
						j_sse_max = b.len;
						emit_u32(&b, 0); // ja scalar_tail
					}
					// movdqu xmm5, [r12+rbx]; pxor xmm5, xmm4
					emit_b(&b, 0xF3);
					emit_b(&b, 0x41);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x6F);
					emit_b(&b, 0x2C);
					emit_b(&b, 0x1C); // movdqu xmm5, [r12+rbx]
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0xEF);
					emit_b(&b, 0xEC); // pxor xmm5, xmm4
					// in_r1 = (xmm5 > l1-1) & (h1+1 > xmm5)
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x6F);
					emit_b(&b, 0xF5); // movdqa xmm6, xmm5
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x64);
					emit_b(&b, 0xF0); // pcmpgtb xmm6, xmm0
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x6F);
					emit_b(&b, 0xF9); // movdqa xmm7, xmm1
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x64);
					emit_b(&b, 0xFD); // pcmpgtb xmm7, xmm5
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0xDB);
					emit_b(&b, 0xF7); // pand xmm6, xmm7
					if (rlo[1] <= rhi[1])
					{
						// in_r2 = (xmm5 > l2-1) & (h2+1 > xmm5); xmm6 |= in_r2
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0x6F);
						emit_b(&b, 0xFD); // movdqa xmm7, xmm5
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0x64);
						emit_b(&b, 0xFA); // pcmpgtb xmm7, xmm2
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0xEB);
						emit_b(&b, 0xF7); // por xmm6, xmm7 (wait: need pand with h2+1 > xmm5!)
					}
					// Fix: compute in_r2 properly in xmm5 & xmm7
					if (rlo[1] <= rhi[1])
					{
						// Undo last por by recomputing cleanly: xmm7 = xmm3 > xmm5; xmm5 = xmm5 > xmm2; xmm5 &= xmm7; xmm6 |= xmm5
						b.len -= 4;
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0x6F);
						emit_b(&b, 0xFB); // movdqa xmm7, xmm3
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0x64);
						emit_b(&b, 0xFD); // pcmpgtb xmm7, xmm5
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0x64);
						emit_b(&b, 0xEA); // pcmpgtb xmm5, xmm2
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0xDB);
						emit_b(&b, 0xEF); // pand xmm5, xmm7
						emit_b(&b, 0x66);
						emit_b(&b, 0x0F);
						emit_b(&b, 0xEB);
						emit_b(&b, 0xF5); // por xmm6, xmm5
					}
					emit_b(&b, 0x66);
					emit_b(&b, 0x0F);
					emit_b(&b, 0xD7);
					emit_b(&b, 0xC6); // pmovmskb eax, xmm6
					emit_b(&b, 0x3D);
					emit_u32(&b, 0xFFFFu); // cmp eax, 0xFFFF
					emit_b(&b, 0x75);
					size_t j_sse_partial = b.len;
					emit_b(&b, 0); // jne partial_hit
					emit_b(&b, 0x48);
					emit_b(&b, 0x83);
					emit_b(&b, 0xC3);
					emit_b(&b, 0x10); // add rbx, 16
					emit_b(&b, 0x48);
					emit_b(&b, 0x83);
					emit_b(&b, 0xC1);
					emit_b(&b, 0x10); // add rcx, 16
					emit_b(&b, 0xE9);
					emit_u32(&b, (uint32_t)((int32_t)sse_lp - (int32_t)(b.len + 4))); // jmp sse_lp
					patch_rel8(&b, j_sse_partial, b.len);
					// eax has 1-bits for valid bytes; invert low 16 bits and bsf to get run length
					emit_b(&b, 0xF7);
					emit_b(&b, 0xD0); // not eax
					emit_b(&b, 0x0F);
					emit_b(&b, 0xBC);
					emit_b(&b, 0xC0); // bsf eax, eax
					emit_b(&b, 0x48);
					emit_b(&b, 0x01);
					emit_b(&b, 0xC3); // add rbx, rax
					emit_b(&b, 0x48);
					emit_b(&b, 0x01);
					emit_b(&b, 0xC1); // add rcx, rax
					emit_b(&b, 0xE9);
					j_sse_done = b.len;
					emit_u32(&b, 0); // jmp loop_end
					patch_rel32(&b, j_sse_tail, b.len);
					if (j_sse_max)
						patch_rel32(&b, j_sse_max, b.len);
					for (int u = 0; u < 4; u++)
						fixups[nfix++] = (fixup_t){j_sc_exit[u], (size_t)-4};
				}
#endif
			}
			size_t loop_top = b.len;
			size_t j_max = 0;
			if (max_r != (size_t)-1)
			{
				emit_b(&b, 0x48);
				emit_b(&b, 0x81);
				emit_b(&b, 0xF9);
				emit_u32(&b, (uint32_t)max_r); /* cmp rcx, max_r */
				emit_b(&b, 0x0F);
				emit_b(&b, 0x83);
				j_max = b.len;
				emit_u32(&b, 0); /* jae loop_end */
			}
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			size_t j_eos = b.len;
			emit_u32(&b, 0);
			emit_b(&b, 0x41);
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x04);
			emit_b(&b, 0x1C); /* movzx eax, [r12+rbx] */
			if (is_any)
			{
				bool endc = (pc + 2 < prog->code_len && prog->code[pc + 1].op == VLC_OP_SAVE && prog->code[pc + 1].slot == 1 && prog->code[pc + 2].op == VLC_OP_MATCH), inl = ((in->flags & 4) || endc);
				emit_b(&b, 0x3C);
				emit_b(&b, 0x80);
				size_t ju = 0, jn = 0;
				if (inl)
				{
					emit_b(&b, 0x0F);
					emit_b(&b, 0x83);
					ju = b.len;
					emit_u32(&b, 0);
				}
				else
				{
					emit_b(&b, 0x0F);
					emit_b(&b, 0x83);
					fixups[nfix++] = (fixup_t){b.len, (size_t)-2};
					emit_u32(&b, 0);
				}
				if (!dotall)
				{
					emit_b(&b, 0x3C);
					emit_b(&b, 10);
					emit_b(&b, 0x0F);
					emit_b(&b, 0x84);
					jn = b.len;
					emit_u32(&b, 0);
				}
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC3);
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC1);
				emit_b(&b, 0xE9);
				emit_u32(&b, (uint32_t)((int32_t)loop_top - (int32_t)(b.len + 4)));
				if (inl)
				{
					patch_rel32(&b, ju, b.len);
					emit_any_u8(&b, dotall);
					emit_b(&b, 0x48);
					emit_b(&b, 0x85);
					emit_b(&b, 0xC0);
					emit_b(&b, 0x74);
					size_t j2 = b.len;
					emit_b(&b, 0);
					emit_b(&b, 0x48);
					emit_b(&b, 0x01);
					emit_b(&b, 0xC3);
					emit_b(&b, 0x48);
					emit_b(&b, 0xFF);
					emit_b(&b, 0xC1);
					emit_b(&b, 0xE9);
					emit_u32(&b, (uint32_t)((int32_t)loop_top - (int32_t)(b.len + 4)));
					patch_rel8(&b, j2, b.len);
				}
				if (!dotall)
					patch_rel32(&b, jn, b.len);
			}
			else if (is_cls)
			{
				bool at_end_chk = (pc + 2 < prog->code_len && prog->code[pc + 1].op == VLC_OP_SAVE && prog->code[pc + 1].slot == 1 && prog->code[pc + 2].op == VLC_OP_MATCH);
				bool can_u8_inline = ((in->flags & 0x04) || at_end_chk || max_r == min_r);
				emit_b(&b, 0x0F);
				emit_b(&b, 0xB6);
				emit_b(&b, 0x04);
				emit_b(&b, 0x06); /* movzx eax, [rsi+rax] */
				size_t j_u8_lp = 0;
				if (!cls_ascii)
				{
					emit_b(&b, 0x3C);
					emit_b(&b, 0x02);
					if (can_u8_inline)
					{
						emit_b(&b, 0x0F);
						emit_b(&b, 0x84);
						j_u8_lp = b.len;
						emit_u32(&b, 0); /* je utf8_cold */
					}
					else
					{
						emit_b(&b, 0x0F);
						emit_b(&b, 0x84);
						fixups[nfix++] = (fixup_t){b.len, (size_t)-2};
						emit_u32(&b, 0); /* je ovf */
					}
				}
				emit_b(&b, 0x3C);
				emit_b(&b, 0x01);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x85);
				size_t j_nom = b.len;
				emit_u32(&b, 0);
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC3); /* inc rbx */
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC1); /* inc rcx */
				emit_b(&b, 0xE9);
				emit_u32(&b, (uint32_t)((int32_t)loop_top - (int32_t)(b.len + 4)));
				if (!cls_ascii && can_u8_inline)
				{
					patch_rel32(&b, j_u8_lp, b.len);
					emit_call_class_utf8(&b, &prog->classes[in->class_id], ci);
					emit_b(&b, 0x48);
					emit_b(&b, 0x85);
					emit_b(&b, 0xC0); /* test rax, rax */
					emit_b(&b, 0x74);
					size_t j_u8_nom = b.len;
					emit_b(&b, 0);
					emit_b(&b, 0x48);
					emit_b(&b, 0x01);
					emit_b(&b, 0xC3); /* add rbx, rax */
					emit_b(&b, 0x48);
					emit_b(&b, 0xFF);
					emit_b(&b, 0xC1); /* inc rcx */
					emit_b(&b, 0xE9);
					emit_u32(&b, (uint32_t)((int32_t)loop_top - (int32_t)(b.len + 4)));
					patch_rel8(&b, j_u8_nom, b.len);
				}
				patch_rel32(&b, j_nom, b.len);
			}
			else
			{
				uint8_t l = (uint8_t)(in->ch | 0x20u);
				if (ci && l >= 'a' && l <= 'z')
				{
					emit_b(&b, 0x83);
					emit_b(&b, 0xC8);
					emit_b(&b, 0x20);
					emit_b(&b, 0x3C);
					emit_b(&b, l);
				}
				else
				{
					emit_b(&b, 0x3C);
					emit_b(&b, in->ch);
				}
				emit_b(&b, 0x75);
				size_t j_nom = b.len;
				emit_b(&b, 0);
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC3);
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC1);
				emit_b(&b, 0xEB);
				emit_b(&b, (uint8_t)(loop_top - (b.len + 1)));
				patch_rel8(&b, j_nom, b.len);
			}
			patch_rel32(&b, j_eos, b.len);
			if (j_sse_done)
				patch_rel32(&b, j_sse_done, b.len);
			for (size_t fi = 0; fi < nfix; fi++)
			{
				if (fixups[fi].target_pc == (size_t)-4)
				{
					patch_rel32(&b, fixups[fi].disp_off, b.len);
					fixups[fi].target_pc = (size_t)-5;
				}
			}
			if (max_r != (size_t)-1)
			{
				patch_rel32(&b, j_max, b.len);
			}
			if (min_r > 0)
			{
				emit_b(&b, 0x48);
				emit_b(&b, 0x81);
				emit_b(&b, 0xF9);
				emit_u32(&b, (uint32_t)min_r); /* cmp rcx, min_r */
				emit_b(&b, 0x0F);
				emit_b(&b, 0x82);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0); /* jb bt */
			}
			/* Push range backtrack frame if rbx > rdx + min_r (and not immediately followed by SAVE 1 + MATCH) */
			bool at_end = (pc + 2 < prog->code_len && prog->code[pc + 1].op == VLC_OP_SAVE && prog->code[pc + 1].slot == 1 && prog->code[pc + 2].op == VLC_OP_MATCH);
			if (!(in->flags & 0x04) && !at_end && (max_r == (size_t)-1 || max_r > min_r))
			{
				emit_b(&b, 0x48);
				emit_b(&b, 0x8D);
				emit_b(&b, 0x82);
				emit_u32(&b, (uint32_t)min_r); /* lea rax, [rdx + min_r] (min_pos) */
				emit_b(&b, 0x48);
				emit_b(&b, 0x39);
				emit_b(&b, 0xC3); /* cmp rbx, rax */
				emit_b(&b, 0x0F);
				emit_b(&b, 0x86);
				size_t j_skip_bt = b.len;
				emit_u32(&b, 0); /* jbe rel32 */
				emit_b(&b, 0x4C);
				emit_b(&b, 0x3B);
				emit_b(&b, 0x7C);
				emit_b(&b, 0x24);
				emit_b(&b, 0x08);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x83);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-2};
				emit_u32(&b, 0);
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC0); /* inc rax (min_pos + 1) */
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x47);
				emit_b(&b, 0x10); /* mov [r15+16], rax */
				emit_b(&b, 0x48);
				emit_b(&b, 0x8D);
				emit_b(&b, 0x05);
				fixups[nfix++] = (fixup_t){b.len, pc + 1};
				emit_u32(&b, 0);
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x07);
				emit_b(&b, 0x49);
				emit_b(&b, 0x89);
				emit_b(&b, 0x5F);
				emit_b(&b, 0x08);
				for (size_t s = 0; s < nslots; s++)
				{
					emit_b(&b, 0x49);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x86);
					emit_u32(&b, (uint32_t)(s * 8));
					emit_b(&b, 0x49);
					emit_b(&b, 0x89);
					emit_b(&b, 0x87);
					emit_u32(&b, (uint32_t)(24 + s * 8));
				}
				if (prog->mark_count > 0)
				{
					emit_b(&b, 0x49);
					emit_b(&b, 0xC7);
					emit_b(&b, 0x87);
					emit_u32(&b, 536u);
					emit_u32(&b, 0u);
				}
				if (has_calls)
				{
					emit_b(&b, 0x48);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x84);
					emit_b(&b, 0x24);
					emit_u32(&b, 3616u);
					emit_b(&b, 0x41);
					emit_b(&b, 0x89);
					emit_b(&b, 0x87);
					emit_u32(&b, 544u);
					emit_b(&b, 0x48);
					emit_b(&b, 0x8B);
					emit_b(&b, 0x84);
					emit_b(&b, 0x24);
					emit_u32(&b, 3624u);
					emit_b(&b, 0x41);
					emit_b(&b, 0x89);
					emit_b(&b, 0x87);
					emit_u32(&b, 548u);
				}
				emit_b(&b, 0x49);
				emit_b(&b, 0x81);
				emit_b(&b, 0xC7);
				emit_u32(&b, (uint32_t)sizeof(vlc_jit_bt_t));
				patch_rel32(&b, j_skip_bt, b.len);
			}
			break;
		}
		case VLC_OP_WORD_BOUNDARY:
		{
			emit_b(&b, 0x48);
			emit_b(&b, 0xB9);
			emit_u64(&b, (uint64_t)(uintptr_t)jit_word_tab); /* mov rcx, jit_word_tab */
			emit_b(&b, 0x31);
			emit_b(&b, 0xD2); /* xor edx, edx (prev=0) */
			emit_b(&b, 0x48);
			emit_b(&b, 0x85);
			emit_b(&b, 0xDB); /* test rbx, rbx */
			emit_b(&b, 0x74);
			emit_b(&b, 0x0A); /* jz +10 */
			emit_b(&b, 0x41);
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x44);
			emit_b(&b, 0x1C);
			emit_b(&b, 0xFF); /* movzx eax,[r12+rbx-1] */
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x14);
			emit_b(&b, 0x01); /* movzx edx,[rcx+rax] */
			emit_b(&b, 0x31);
			emit_b(&b, 0xF6); /* xor esi, esi (curr=0) */
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x73);
			emit_b(&b, 0x09); /* jae +9 */
			emit_b(&b, 0x41);
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x04);
			emit_b(&b, 0x1C); /* movzx eax,[r12+rbx] */
			emit_b(&b, 0x0F);
			emit_b(&b, 0xB6);
			emit_b(&b, 0x34);
			emit_b(&b, 0x01); /* movzx esi,[rcx+rax] */
			emit_b(&b, 0x31);
			emit_b(&b, 0xF2); /* xor edx, esi */
			emit_b(&b, 0x80);
			emit_b(&b, 0xFA);
			emit_b(&b, (in->ch == 'b') ? 1 : 0); /* cmp dl, (ch=='b'?1:0) */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x85);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			break;
		}
		case VLC_OP_UPROP:
		{
			int pid = (int)(int32_t)in->slot;
			emit_b(&b, 0x4C);
			emit_b(&b, 0x39);
			emit_b(&b, 0xEB); /* cmp rbx, r13 */
			emit_b(&b, 0x0F);
			emit_b(&b, 0x83);
			fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
			emit_u32(&b, 0);
			if (pid == UPROP_Uppercase_Letter || pid == UPROP_Lowercase_Letter)
			{
				uint8_t lo = (pid == UPROP_Uppercase_Letter) ? 'A' : 'a';
				uint8_t hi = (pid == UPROP_Uppercase_Letter) ? 'Z' : 'z';
				emit_b(&b, 0x41);
				emit_b(&b, 0x0F);
				emit_b(&b, 0xB6);
				emit_b(&b, 0x04);
				emit_b(&b, 0x1C);
				emit_b(&b, 0x3C);
				emit_b(&b, 0x80);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x83);
				size_t j_u8 = b.len;
				emit_u32(&b, 0);
				emit_b(&b, 0x3C);
				emit_b(&b, lo);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x82);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				emit_b(&b, 0x3C);
				emit_b(&b, hi);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x87);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				emit_b(&b, 0x48);
				emit_b(&b, 0xFF);
				emit_b(&b, 0xC3);
				emit_b(&b, 0xEB);
				size_t j_done = b.len;
				emit_b(&b, 0);
				patch_rel32(&b, j_u8, b.len);
				emit_call_step4(&b, jit_uprop_step, in->slot);
				emit_b(&b, 0x48);
				emit_b(&b, 0x85);
				emit_b(&b, 0xC0);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x84);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				emit_b(&b, 0x48);
				emit_b(&b, 0x01);
				emit_b(&b, 0xC3);
				patch_rel8(&b, j_done, b.len);
			}
			else
			{
				emit_call_step4(&b, jit_uprop_step, in->slot);
				emit_b(&b, 0x48);
				emit_b(&b, 0x85);
				emit_b(&b, 0xC0);
				emit_b(&b, 0x0F);
				emit_b(&b, 0x84);
				fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
				emit_u32(&b, 0);
				emit_b(&b, 0x48);
				emit_b(&b, 0x01);
				emit_b(&b, 0xC3);
			}
			break;
		}
		default:
			b.oom = true;
			break;
		}
	}
	pc_off[prog->code_len] = b.len;
	emit_b(&b, 0xE9);
	fixups[nfix++] = (fixup_t){b.len, (size_t)-1};
	emit_u32(&b, 0);

	if (!b.oom)
	{
		for (size_t i = 0; i < nfix; i++)
		{
			size_t t = fixups[i].target_pc;
			if (t == (size_t)-5)
				continue;
			size_t dst = (t == (size_t)-1) ? bt_off : (t == (size_t)-2) ? ovf_off
												  : (t == (size_t)-3)	? epilogue_off
																		: pc_off[t];
			patch_rel32(&b, fixups[i].disp_off, dst);
		}
	}
	free(pc_off);
	free(fixups);
	if (b.oom || jit_mem_make_exec(mem, map_sz) != 0)
	{
		free(jp);
		jit_mem_free(mem, map_sz);
		return NULL;
	}
	jp->code = mem;
	jp->map_size = map_sz;
	jp->fn = (void *)mem;
	return jp;
}
static _Thread_local vlc_jit_bt_t tl_jit_bt_stack[256];
static _Thread_local vlc_jit_call_node_t tl_jit_call_nodes[VLC_JIT_CALL_POOL_CAP];

VLC_HIDDEN
int vlc_jit_exec_ex(const vlc_jit_prog_t *jit, const vlc_bytecode_prog_t *prog,
					const uint8_t *subject, size_t subject_len, size_t init_sp,
					bool search_mode, size_t *ovector, size_t ovector_size,
					size_t *out_skip_to, bool *out_commit_abort);

VLC_HIDDEN
int vlc_jit_exec_ex(const vlc_jit_prog_t *jit, const vlc_bytecode_prog_t *prog,
					const uint8_t *subject, size_t subject_len, size_t init_sp,
					bool search_mode, size_t *ovector, size_t ovector_size,
					size_t *out_skip_to, bool *out_commit_abort)
{
	if (!jit || !jit->fn)
		return -2;
	size_t slots[VLC_JIT_MAX_SLOTS];
	vlc_jit_bt_t *bt_stack = tl_jit_bt_stack;
	vlc_jit_entry_t fn;
	memcpy(&fn, &jit->fn, sizeof(fn));
	size_t pos = init_sp;
	size_t used_slots = prog ? (2 * ((size_t)prog->capture_count + 1)) : VLC_JIT_MAX_SLOTS;
	if (used_slots > VLC_JIT_MAX_SLOTS)
		used_slots = VLC_JIT_MAX_SLOTS;
	size_t nslots = (ovector_size < used_slots) ? ovector_size : used_slots;
	size_t req_pos = (size_t)-1;
	const uint8_t *lead_tab = NULL;
	if (prog && prog->has_lead_plus_skip)
	{
		size_t idx = 1;
		while (idx < prog->code_len && (prog->code[idx].op == VLC_OP_SAVE || prog->code[idx].op == VLC_OP_WORD_BOUNDARY))
			idx++;
		const vlc_insn_t *lin = &prog->code[idx];
		if (lin->op == VLC_OP_CLASS_PLUS && lin->class_id < prog->classes_len)
			lead_tab = (lin->flags & 1) ? prog->classes[lin->class_id].ci_tab : prog->classes[lin->class_id].tab;
	}

	while (pos <= subject_len)
	{
		bool used_back = false;
		if (search_mode && prog && prog->has_fixed_off)
		{
			size_t foff = prog->fixed_off_pos;
			if (pos + foff >= subject_len)
				return VLC_MATCH_NOMATCH;
			const uint8_t *hit = memchr(subject + pos + foff, (int)prog->fixed_off_char, subject_len - (pos + foff));
			if (!hit)
				return VLC_MATCH_NOMATCH;
			pos = (size_t)(hit - subject) - foff;
		}
		else if (search_mode && prog && prog->literal_suffix_len >= 2)
		{
			size_t slen = prog->literal_suffix_len;
			uint8_t last_c = prog->literal_suffix[slen - 1];
			if (req_pos == (size_t)-1 || req_pos < pos + slen - 1)
			{
				size_t scan = pos + slen - 1;
				while (true)
				{
					if (scan >= subject_len)
						return VLC_MATCH_NOMATCH;
					const uint8_t *hit = memchr(subject + scan, (int)last_c, subject_len - scan);
					if (!hit)
						return VLC_MATCH_NOMATCH;
					size_t hpos = (size_t)(hit - subject);
					if (hpos >= pos + slen - 1 && memcmp(subject + hpos - (slen - 1), prog->literal_suffix, slen) == 0)
					{
						req_pos = hpos - (slen - 1);
						break;
					}
					scan = hpos + 1;
				}
				if (lead_tab && req_pos > pos)
				{
					bool ok;
					size_t back = lead_back_scan(subject, pos, req_pos, lead_tab, &ok);
					if (ok && back > pos + 1 && subject[back - 1] == '@' && lead_tab[subject[back - 2]] == 1)
					{
						back--;
						back = lead_back_scan(subject, pos, back, lead_tab, &ok);
						used_back = ok;
					}
					pos = back;
				}
			}
		}
		else if (search_mode && prog && prog->has_required_char)
		{
			if (req_pos == (size_t)-1 || req_pos < pos)
			{
				if (pos >= subject_len)
					return VLC_MATCH_NOMATCH;
				const uint8_t *hit = memchr(subject + pos, (int)prog->required_char, subject_len - pos);
				if (!hit)
					return VLC_MATCH_NOMATCH;
				req_pos = (size_t)(hit - subject);
				if (lead_tab && (prog->capture_count == 0 || prog->required_char == '@') && req_pos > pos)
				{
					bool ok;
					pos = lead_back_scan(subject, pos, req_pos, lead_tab, &ok);
					used_back = ok;
				}
			}
			if (jit->use_bm && pos < req_pos)
			{
				const uint8_t *bm = jit->bm_tab;
				while (pos < req_pos && !bm[subject[pos]])
					pos++;
			}
		}
		else if (search_mode && jit->use_bm && pos < subject_len)
		{
			const uint8_t *bm = jit->bm_tab;
			while (pos < subject_len && !bm[subject[pos]])
				pos++;
			if (pos >= subject_len)
				return VLC_MATCH_NOMATCH;
		}
		else if (search_mode && lead_tab && pos < subject_len)
		{
			/* has_lead_plus_skip: il primo op consumante e' CLASS_PLUS(min_r>=1),
			 * quindi pos deve stare su un char della classe. I char con
			 * lead_tab==0 sono definitivamente fuori: skip senza chiamare il JIT.
			 * Risparmia una chiamata sprecata per ogni separatore (spazio, \n, ...)
			 * su pattern come \b\w+\b, \w+ing\b, [A-Za-z]+, [^ ]+, email.
			 * lead_tab==2 (UTF-8 potenzialmente dentro) NON viene skippato. */
			while (pos < subject_len && lead_tab[subject[pos]] == 0)
				pos++;
			if (pos >= subject_len)
				return VLC_MATCH_NOMATCH;
		}
		if (pos < subject_len && (subject[pos] & 0xC0u) == 0x80u)
		{
			pos++;
			continue;
		}
		if (used_slots == 2)
		{
			slots[0] = pos;
			slots[1] = (size_t)-1;
		}
		else
		{
			memset(slots, 0xFF, used_slots * sizeof(size_t));
			slots[0] = pos;
		}
		/* With a leading X+ the C loop below skips the whole run after a failed attempt (every later
		 * start inside the run reaches the same continuation positions); the in-JIT search would
		 * retry each start of the run, which is quadratic in the run length. */
		size_t jit_sm = (search_mode && !lead_tab && (!prog || (!prog->has_fixed_off && !prog->has_required_char))) ? 1 : 0;
		size_t verb_out[2] = {(size_t)-1, 0};
		int64_t rc = fn(subject, subject_len, pos, slots, bt_stack, bt_stack + 256, jit_sm, tl_jit_call_nodes, verb_out);
		if (rc == -2)
			return -2;
		if (rc >= 0)
		{
			if (nslots == 2)
			{
				ovector[0] = slots[0];
				ovector[1] = slots[1];
			}
			else if (nslots > 0)
			{
				memcpy(ovector, slots, nslots * sizeof(size_t));
			}
			for (size_t k = nslots; k < ovector_size; k++)
				ovector[k] = (size_t)-1;
			return VLC_MATCH_OK;
		}
		if (verb_out[1] != 0)
		{
			if (out_commit_abort)
				*out_commit_abort = true;
			return VLC_MATCH_NOMATCH;
		}
		if (verb_out[0] != (size_t)-1 && out_skip_to && (*out_skip_to == (size_t)-1 || verb_out[0] > *out_skip_to))
		{
			*out_skip_to = verb_out[0];
		}
		if (!search_mode || jit_sm)
			return VLC_MATCH_NOMATCH;
		if (verb_out[0] != (size_t)-1 && verb_out[0] > pos)
		{
			pos = verb_out[0];
			continue;
		}
		if (used_back)
		{
			pos = req_pos + 1;
			continue;
		}
		if (lead_tab && pos < subject_len)
		{
			size_t adv = pos;
			while (adv < subject_len && lead_tab[subject[adv]] == 1)
				adv++;
			if (adv > pos + 1)
			{
				pos = adv;
				continue;
			}
		}
		pos++;
	}
	return VLC_MATCH_NOMATCH;
}

int vlc_jit_exec(const vlc_jit_prog_t *jit, const vlc_bytecode_prog_t *prog,
				 const uint8_t *subject, size_t subject_len, size_t init_sp,
				 bool search_mode, size_t *ovector, size_t ovector_size)
{
	return vlc_jit_exec_ex(jit, prog, subject, subject_len, init_sp, search_mode, ovector, ovector_size, NULL, NULL);
}

void vlc_jit_free(vlc_jit_prog_t *jit)
{
	if (!jit)
		return;
	if (jit->code)
		jit_mem_free(jit->code, jit->map_size);
	free(jit);
}
#else
vlc_jit_prog_t *vlc_jit_compile(const vlc_bytecode_prog_t *prog)
{
	(void)prog;
	return NULL;
}
int vlc_jit_exec_ex(const vlc_jit_prog_t *j, const vlc_bytecode_prog_t *p, const uint8_t *s, size_t l, size_t sp, bool sm, size_t *ov, size_t ovs, size_t *st, bool *ca)
{
	(void)j;
	(void)p;
	(void)s;
	(void)l;
	(void)sp;
	(void)sm;
	(void)ov;
	(void)ovs;
	(void)st;
	(void)ca;
	return -2;
}
int vlc_jit_exec(const vlc_jit_prog_t *j, const vlc_bytecode_prog_t *p, const uint8_t *s, size_t l, size_t sp, bool sm, size_t *ov, size_t ovs)
{
	(void)j;
	(void)p;
	(void)s;
	(void)l;
	(void)sp;
	(void)sm;
	(void)ov;
	(void)ovs;
	return -2;
}
void vlc_jit_free(vlc_jit_prog_t *jit)
{
	free(jit);
}
#endif
