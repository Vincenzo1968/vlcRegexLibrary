/*
 * JIT vs VM self-check, meant to run on a Windows build of the library
 * (MinGW cross-compiled, executed with wine) but valid on any platform.
 *
 * Every (pattern, subject, start offset) is executed twice on the same compiled
 * program: once on the bytecode VM and once on the JIT code. Return code and
 * ovector must be identical. Exit status 0 = all equal.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vlcregex/vlcregex.h>

static const char *PATS[] = {
    "a", "abc", "a+b", "a*b", "a?b", "a{2,3}", "a{2,}?b", "[a-c]+d", "[^a-c]+", "\\d+", "\\w+", "\\s+", "\\W+",
    "\\b\\w+\\b", "\\bfoo\\b", "\\Bo+", "^abc", "abc$", "^$", "(?m)^\\w+$", "(?s)a.b", ".+", "(?i)error", "(?i)[a-c]+",
    "foo|bar|baz", "(foo|bar)+x", "(a|ab)(c|bcd)(d*)", "(\\w+)@(\\w+)\\.com", "(\\w+)\\s\\1", "(?<n>a+)b\\k<n>",
    "(?=a)\\w", "(?!a)\\w", "(?<=a)b", "(?<!a)b", "x(?=y)", "(?>a+)b", "a++b", "a*+a", "(?:a|b)*c",
    "[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\\.[a-zA-Z]{2,}", "\\d{4}-\\d{2}-\\d{2}", "\\p{Lu}\\p{Ll}+", "\\p{L}+", "\\pN+",
    "[\\x{e0}-\\x{ff}]+", "[^\\x{e9}]+z", "\\X", "\\R", "\\N+", "(a)?(?(1)b|c)", "(*FAIL)|a", "a(*SKIP)b|c", "(a*)*b",
    "(a|b)*?c", "(?|(a)|(b))c", "\\w+ing\\b", "[^ ]+", "(\\d+)-(\\d+)", "a.c", "colou?r", "\\x{4e2d}+", "\\Ga", "a\\Kb"
};
static const char *SUBJ[] = {
    "", "a", "abc", "aabbc", "xyz foo bar baz", "foobarx", "mario@example.com a@b.com", "ab12 cd34 2026-12-05",
    "Hello World Zurich", "caf\xc3\xa9 \xc3\xa0\xc3\xa8\xc3\xac z", "\xe4\xb8\xad\xe6\x96\x87 \xe4\xb8\xad", "the quick brown fox jumping",
    "line1\nline2\r\nline3", "aaa bbb aaa", "xyxy abab", "a b  c", "\xff\xfe a", "ERROR error ErRoR", "abcabcabcd", "aaaa"
};

int main(void) {
    long npat = (long)(sizeof(PATS) / sizeof(*PATS)), nsub = (long)(sizeof(SUBJ) / sizeof(*SUBJ));
    long compiled = 0, jitted = 0, cmp = 0, bad = 0, skipped = 0;
    for (long i = 0; i < npat; i++) {
        RegexAstResult r; RegexError e;
        memset(&e, 0, sizeof e);
        if (!vlcregex_parse(PATS[i], strlen(PATS[i]), &r, &e)) { skipped++; continue; }
        vlc_bytecode_prog_t *prog = vlc_regex_compile_ast_ex(&r.arena, r.root, r.groupCount, r.namedGroups, r.namedGroupCount);
        if (!prog) { skipped++; vlcregex_ast_free(&r); continue; }
        compiled++;
        prog->jit = NULL;
        vlc_jit_prog_t *jit = vlc_jit_compile(prog);
        if (jit) jitted++;
        size_t pairs = (size_t)r.groupCount + 1;
        if (pairs > 8) pairs = 8;
        for (long j = 0; j < nsub; j++) {
            size_t sl = strlen(SUBJ[j]);
            for (size_t off = 0; off <= sl && off < 6; off++) {
                size_t ov_vm[16], ov_jit[16];
                for (int k = 0; k < 16; k++) ov_vm[k] = ov_jit[k] = (size_t)-1;
                prog->jit = NULL;
                int rv = vlc_vm_exec(prog, (const uint8_t *)SUBJ[j], sl, off, ov_vm, pairs * 2);
                prog->jit = jit;
                int rj = vlc_vm_exec(prog, (const uint8_t *)SUBJ[j], sl, off, ov_jit, pairs * 2);
                prog->jit = NULL;
                if (rv == VLC_MATCH_ERROR || rj == VLC_MATCH_ERROR || rv == VLC_MATCH_STEP_LIMIT || rj == VLC_MATCH_STEP_LIMIT) { if (rv != rj) { bad++; printf("DIFF(error) pat=[%s] subj#%ld off=%zu vm=%d jit=%d\n", PATS[i], j, off, rv, rj); } continue; }
                cmp++;
                int same = (rv == rj);
                if (same && rv == VLC_MATCH_OK) for (size_t k = 0; k < pairs * 2; k++) if (ov_vm[k] != ov_jit[k]) same = 0;
                if (!same) {
                    bad++;
                    printf("DIFF pat=[%s] subj#%ld off=%zu vm=%d jit=%d", PATS[i], j, off, rv, rj);
                    if (rv == VLC_MATCH_OK) printf(" vm=(%lld,%lld)", (long long)ov_vm[0], (long long)ov_vm[1]);
                    if (rj == VLC_MATCH_OK) printf(" jit=(%lld,%lld)", (long long)ov_jit[0], (long long)ov_jit[1]);
                    printf("\n");
                }
            }
        }
        if (jit) vlc_jit_free(jit);
        vlcregex_ast_free(&r);
    }
    /* high-level API with a large subject: count matches of a few patterns */
    {
        const char *hp[] = { "\\w+", "[a-z]+@[a-z]+\\.com", "\\d+", "(?i)error" };
        size_t n = 400000; char *big = malloc(n + 1);
        const char *chunk = "mario@example.com Hello 2026-12-05 error x\xc3\xa9 ";
        size_t cl = strlen(chunk);
        for (size_t k = 0; k < n; k++) big[k] = chunk[k % cl];
        big[n] = 0;
        for (int h = 0; h < 4; h++) {
            RegexError e; vlcregex_t *re = vlcregex_compile(hp[h], strlen(hp[h]), &e);
            if (!re) { printf("compile failed: %s\n", hp[h]); bad++; continue; }
            long c = 0; size_t pos = 0; size_t ov[2];
            while (pos <= n && vlcregex_exec(re, big, n, pos, ov, 2) == VLC_MATCH_OK) { c++; pos = ov[1] > ov[0] ? ov[1] : ov[1] + 1; }
            printf("big text  %-22s %ld matches\n", hp[h], c);
            vlcregex_free(re);
        }
        free(big);
    }
    printf("patterns compiled %ld (skipped %ld), JIT-compiled %ld, comparisons %ld, differences %ld\n", compiled, skipped, jitted, cmp, bad);
    if (jitted * 10 < compiled * 6) { printf("FAIL: too few patterns were JIT-compiled (%ld of %ld)\n", jitted, compiled); return 2; }
    return bad ? 1 : 0;
}
