#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <vlcregex/vlcregex.h>
#include <stdlib.h>

int main(void)
{
    RegexAstResult res;
    RegexError err;

    /* 1. Binary pattern with embedded NUL byte */
    assert(vlcregex_parse("a\0b", 3, &res, &err) == 1);
    assert(res.root != NULL);
    vlcregex_ast_free(&res);

    /* 2. (?J) + multiple namedGroups + resolved groupId on \k<m> */
    assert(vlcregex_parse("(?J)(?<m>a)(?<m>b)\\k<m>", 23, &res, &err) == 1);
    assert(res.groupCount == 2);
    assert(res.namedGroupCount == 1);
    assert(strcmp(res.namedGroups[0].name, "m") == 0);
    assert(res.namedGroups[0].count == 2);
    assert(res.namedGroups[0].groupIds[0] == 1 && res.namedGroups[0].groupIds[1] == 2);
    vlcregex_ast_free(&res);

    /* 3. Normalized codepoint on \x{1F600} and \o{101} */
    assert(vlcregex_parse("\\x{1F600}", 9, &res, &err) == 1);
    assert(res.root->hasCodepoint == 1 && res.root->codepoint == 0x1F600U);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("\\o{101}", 7, &res, &err) == 1);
    assert(res.root->hasCodepoint == 1 && res.root->codepoint == 0101U);
    vlcregex_ast_free(&res);

    /* 4. Silent error reporting in RegexError */
    assert(vlcregex_parse("(?(2)x)(a)", 10, &res, &err) == 0);
    assert(err.hasError == 1 && err.message[0] != '\0');

    /* 5. A "{" that does not form a quantifier is a literal character */
    assert(vlcregex_parse("a{x}", 4, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("${var}{{name}}", 14, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("a{2}{3}", 7, &res, &err) == 0);

    /* 6. \K is an assertion-like atom: valid anywhere, not quantifiable */
    assert(vlcregex_parse("a\\K", 3, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\Kb", 3, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\K\\K", 4, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("a\\K+", 4, &res, &err) == 0);

    /* 7. Lookarounds can be quantified */
    assert(vlcregex_parse("(?=a)+", 6, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("(?<!a){2,3}", 11, &res, &err) == 1);
    vlcregex_ast_free(&res);

    /* 8. \10 and higher without enough groups: an octal escape */
    assert(vlcregex_parse("\\101", 4, &res, &err) == 1);
    assert(res.root->type1 == AST_OCTAL);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\1012", 5, &res, &err) == 0);

    /* 9. Patch 5: special PCRE2 Unicode properties */
    assert(vlcregex_parse("\\p{Any}", 7, &res, &err) == 1);
    assert(res.root->type1 == AST_UNICODE_PROP && res.root->u.con.value.iVal == UPROP_Any);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\P{Any}", 7, &res, &err) == 1);
    assert(res.root->type1 == AST_UNICODE_PROP && res.root->u.con.value.iVal == -UPROP_Any);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\p{Xan}\\p{Xps}\\p{Xsp}\\p{Xuc}\\p{Xwd}\\p{Lc}", 41, &res, &err) == 1);
    vlcregex_ast_free(&res);

    /* 10. Patch 6: \Q...\E unclosed and trailing backslash inside \Q */
    assert(vlcregex_parse("\\Qab\\", 5, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\Qa\nb\\E", 7, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\Q\\\\E", 5, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\Qab\\E\\", 7, &res, &err) == 0);
    assert(err.hasError == 1);

    /* 11. Patch 7: empty pattern, \C, 65535 limit, \K in lookaround, assertions, \10(a)...(j) */
    assert(vlcregex_parse("", 0, &res, &err) == 1);
    assert(res.root != NULL && res.root->type1 == AST_EMPTY);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("\\C", 2, &res, &err) == 1);
    assert(res.root->type1 == AST_CODE_UNIT);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\C+", 3, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("[\\C]", 4, &res, &err) == 0);

    assert(vlcregex_parse("a{65535}", 8, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("a{65536}", 8, &res, &err) == 0);
    assert(vlcregex_parse("a{1,65536}", 10, &res, &err) == 0);

    assert(vlcregex_parse("(?=\\K)", 6, &res, &err) == 0);
    assert(vlcregex_parse("(?(?=\\K)a|b)", 12, &res, &err) == 0);
    assert(vlcregex_parse("(?=a)\\K", 7, &res, &err) == 1);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("\\b+", 3, &res, &err) == 0);
    assert(vlcregex_parse("\\B*", 3, &res, &err) == 0);
    assert(vlcregex_parse("(?:\\b)+", 7, &res, &err) == 1);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("\\10(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)", 33, &res, &err) == 1);
    vlcregex_ast_free(&res);

    /* 12. High-level opts, find_all, and replace APIs */
    {
        size_t ov[8];
        vlcregex_t *re_ci = vlcregex_compile_opts("^hello.world$", 13, VLCREGEX_CASELESS | VLCREGEX_MULTILINE | VLCREGEX_DOTALL, &err);
        assert(re_ci != NULL);
        assert(vlcregex_exec(re_ci, "abc\nHELLO\nWORLD\ndef", 19, 0, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 4 && ov[1] == 15);
        assert(vlcregex_exec_opts(re_ci, "abc\nHELLO\nWORLD\ndef", 19, 0, VLCREGEX_ANCHORED, ov, 8) == VLC_MATCH_NOMATCH);
        vlcregex_free(re_ci);

        vlcregex_t *re_emp = vlcregex_compile("a*", 2, &err);
        assert(re_emp != NULL);
        assert(vlcregex_exec_opts(re_emp, "baa", 3, 0, VLCREGEX_NOTEMPTY, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 1 && ov[1] == 3);
        vlcregex_free(re_emp);

        vlcregex_t *re_w = vlcregex_compile("(?<k>[a-z]+)=(\\d+)", 18, &err);
        assert(re_w != NULL);
        assert(vlcregex_find_all(re_w, "a=1, b=22, c=333", 16, 0, 0, NULL, NULL) == 3);
        size_t out_len = 0;
        char *rep = vlcregex_replace(re_w, "a=1, b=22", 9, "$<k>:$2($$)", 11, 0, true, &out_len);
        assert(rep != NULL && out_len == 15 && strcmp(rep, "a:1($), b:22($)") == 0);
        free(rep);
        vlcregex_free(re_w);

        /* empty matches: like pcre2test/Perl, every empty match is reported, none is skipped */
        vlcregex_t *re_d = vlcregex_compile("\\d*", 3, &err);
        assert(re_d != NULL);
        assert(vlcregex_find_all(re_d, "ab12", 4, 0, 0, NULL, NULL) == 4);   /* (0,0) (1,1) (2,4) (4,4) */
        rep = vlcregex_replace(re_d, "ab12", 4, "-", 1, 0, true, &out_len);
        assert(rep != NULL && strcmp(rep, "-a-b--") == 0);
        free(rep);
        vlcregex_free(re_d);

        /* NOTEMPTY backtracks into other alternatives instead of failing */
        vlcregex_t *re_alt = vlcregex_compile("(|a)", 4, &err);
        assert(re_alt != NULL);
        assert(vlcregex_exec_opts(re_alt, "a", 1, 0, VLCREGEX_NOTEMPTY, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 1);
        assert(vlcregex_find_all(re_alt, "a", 1, 0, 0, NULL, NULL) == 3);    /* (0,0) (0,1) (1,1) */
        vlcregex_free(re_alt);

        /* ANCHORED never skips ahead, even with a literal prefix or a start bitmap */
        vlcregex_t *re_b = vlcregex_compile("b", 1, &err);
        assert(re_b != NULL);
        assert(vlcregex_exec_opts(re_b, "ab", 2, 0, VLCREGEX_ANCHORED, ov, 8) == VLC_MATCH_NOMATCH);
        assert(vlcregex_exec_opts(re_b, "ab", 2, 1, VLCREGEX_ANCHORED, ov, 8) == VLC_MATCH_OK);
        vlcregex_free(re_b);
        vlcregex_t *re_bc = vlcregex_compile("[bc]x", 5, &err);
        assert(re_bc != NULL);
        assert(vlcregex_exec_opts(re_bc, "abx", 3, 0, VLCREGEX_ANCHORED, ov, 8) == VLC_MATCH_NOMATCH);
        vlcregex_free(re_bc);
    }
    {
        /* Regression: JIT search loop and literal-suffix fast path */
        RegexError err; size_t ov[8];
        struct { const char *pat; const char *subj; int ok; size_t s, e; } cases[] = {
            { "foo|bar|baz", "foo",       1, 0, 3 },   /* last branch is not a required suffix */
            { "foo|bar|baz", "barxfoo",   1, 0, 3 },
            { "foo|bar",     "foo",       1, 0, 3 },
            { "a(?:b|c)de",  "xacde",     1, 1, 5 },
            { "\\w\\d",       "aa1",       1, 1, 3 },   /* restart at start+1, not where the attempt died */
            { "[ab][cd]",    "aacd",      1, 1, 3 },
            { "\\D$",         "xa",        1, 1, 2 },
            { "b|\\D$",       "xa",        1, 1, 2 },
            { "a\\d",         "aa1",       1, 1, 3 },
            { "\\w\\d",       "aaa",       0, 0, 0 },
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            vlcregex_t *r = vlcregex_compile(cases[i].pat, strlen(cases[i].pat), &err);
            assert(r != NULL);
            int rc = vlcregex_exec(r, cases[i].subj, strlen(cases[i].subj), 0, ov, 8);
            assert((rc == VLC_MATCH_OK) == (cases[i].ok != 0));
            if (cases[i].ok) assert(ov[0] == cases[i].s && ov[1] == cases[i].e);
            vlcregex_free(r);
        }
        /* leading class with non-ASCII members (UTF-8 JIT classes) */
        {
            struct { const char *pat; const char *subj; size_t s, e; } u[] = {
                { "[^\xc3\xa9]+z",       "\xe4\xb8\xad" "z", 0, 4 },
                { "[a-z\xc3\xa0-\xc3\xbc]+@", "\xc3\xa0@",      0, 3 },
                { "[a-z\xc3\xa0-\xc3\xbc]+@", "x\xc3\xa0@",     0, 4 },
                { "\\w+ing\\b",       "\xc3\xa8 xing",        3, 7 },
                { "(\\w+)@(\\w+)\\.com", "\xc3\xa8 a@b.com",    3, 10 },
            };
            for (size_t i = 0; i < 5; i++) {
                vlcregex_t *ur = vlcregex_compile(u[i].pat, strlen(u[i].pat), &err);
                assert(ur != NULL);
                assert(vlcregex_exec(ur, u[i].subj, strlen(u[i].subj), 0, ov, 8) == VLC_MATCH_OK);
                assert(ov[0] == u[i].s && ov[1] == u[i].e);
                vlcregex_free(ur);
            }
        }
        /* captures of a failed attempt must not leak into the next start position */
        vlcregex_t *r = vlcregex_compile("a(?:d|(b)c)", 11, &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "abxad", 5, 0, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 3 && ov[1] == 5 && ov[2] == (size_t)-1 && ov[3] == (size_t)-1);
        vlcregex_free(r);
        r = vlcregex_compile("(?<n>b?\\z[ab]*?)|([^a]?(?:\\z)){1,3}a+?", 41, &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "c", 1, 0, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 1 && ov[1] == 1 && ov[4] == (size_t)-1);
        vlcregex_free(r);
    }
    /* Step limit tests */
    {
        RegexError err;
        size_t ov[4];
        const char *evil = "^(a+)+\\1b";
        const char *subj = "aaaaaaaaaaaaaaaaaaaaaaaaaxb";
        vlcregex_t *r = vlcregex_compile(evil, strlen(evil), &err);
        assert(r != NULL);
        assert(vlcregex_get_step_limit(r) == VLCREGEX_DEFAULT_STEP_LIMIT);

        /* Low limit must abort exponential backtracking with VLC_MATCH_STEP_LIMIT */
        vlcregex_set_step_limit(r, 200);
        assert(vlcregex_get_step_limit(r) == 200);
        assert(vlcregex_exec(r, subj, strlen(subj), 0, ov, 4) == VLC_MATCH_STEP_LIMIT);
        assert(vlcregex_find_all(r, subj, strlen(subj), 0, VLCREGEX_NONE, NULL, NULL) == VLC_MATCH_STEP_LIMIT);
        size_t rep_len = 0;
        assert(vlcregex_replace(r, subj, strlen(subj), "x", 1, VLCREGEX_NONE, true, &rep_len) == NULL);

        /* Raising the limit allows a shorter failing input to complete normally */
        vlcregex_set_step_limit(r, 100000);
        assert(vlcregex_exec(r, "aaaaaxb", 7, 0, ov, 4) == VLC_MATCH_NOMATCH);

        /* Disabling the limit (0) allows execution without step cap */
        vlcregex_set_step_limit(r, 0);
        assert(vlcregex_get_step_limit(r) == 0);
        assert(vlcregex_exec(r, "aaaaaxb", 7, 0, ov, 4) == VLC_MATCH_NOMATCH);
        vlcregex_free(r);
    }
    /* Extended JIT coverage tests (Unicode property classes, >7 captures, atomic groups, .+, \C) */
    {
        RegexError err;
        size_t ov[32];

        /* 1. Unicode properties inside character classes */
        vlcregex_t *r = vlcregex_compile("[\\p{Lu}\\p{Ll}]+", 15, &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "123 \xc3\x80lfa 456", 13, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 4 && ov[1] == 9);
        vlcregex_free(r);

        /* 2. More than 7 capture groups (10 groups) */
        const char *p10 = "(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)";
        r = vlcregex_compile(p10, strlen(p10), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "abcdefghij", 10, 0, ov, 24) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 10 && ov[20] == 9 && ov[21] == 10);
        vlcregex_free(r);

        /* 3. Atomic group & possessive quantifier */
        r = vlcregex_compile("(?>a+)ab", 8, &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "aaab", 4, 0, ov, 4) == VLC_MATCH_NOMATCH);
        vlcregex_free(r);

        r = vlcregex_compile("(?>a+|b+)c", 10, &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "aaac", 4, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 4);
        vlcregex_free(r);

        /* 4. Any-plus / any-star and single byte \C */
        r = vlcregex_compile("a.+b", 4, &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "a\xc3\xa9" "b", 4, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 4);
        vlcregex_free(r);

        r = vlcregex_compile("a\\Cb", 4, &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "axb", 3, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 3);
        vlcregex_free(r);
    }
    /* JIT x86_64 backreferences, lookarounds, \p{..}, \R, \X tests */
    {
        RegexError err;
        size_t ov[16];

        /* Backreferences (numbered, named, and case-insensitive) */
        const char *p_bref = "<([a-z]+)>[^<]*</\\1>";
        vlcregex_t *r = vlcregex_compile(p_bref, strlen(p_bref), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "<b>hello</b>", 12, 0, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 12);
        assert(vlcregex_exec(r, "<b>hello</i>", 12, 0, ov, 8) == VLC_MATCH_NOMATCH);
        vlcregex_free(r);

        const char *p_nbref = "(?i)(?<w>\xc3\xa0+)\\s+\\k<w>";
        r = vlcregex_compile(p_nbref, strlen(p_nbref), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "\xc3\x80\xc3\xa0  \xc3\xa0\xc3\x80", 10, 0, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 10);
        vlcregex_free(r);

        /* Positive and negative lookahead / lookbehind */
        const char *p_look1 = "(?<=USD )\\d+\\b(?!\\.99)";
        r = vlcregex_compile(p_look1, strlen(p_look1), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "USD 42.99 USD 150.00", 20, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 14 && ov[1] == 17);
        vlcregex_free(r);

        const char *p_look2 = "(?<!un)known(?=\\b)";
        r = vlcregex_compile(p_look2, strlen(p_look2), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "unknown known", 13, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 8 && ov[1] == 13);
        vlcregex_free(r);

        /* Standalone Unicode properties, \R and \X */
        const char *p_uni = "\\p{Lu}\\p{Ll}+\\R\\X";
        r = vlcregex_compile(p_uni, strlen(p_uni), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "\xc3\x89l\xc3\xa8ve\r\ne\xcc\x81!", 13, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 12);
        vlcregex_free(r);
    }
    /* JIT x86_64 conditionals, control verbs, and nullable quantified groups */
    {
        RegexError err;
        size_t ov[16];

        /* 1. Conditional expressions: numbered and named */
        const char *p_cond1 = "^(a)?(?(1)b|c)$";
        vlcregex_t *r = vlcregex_compile(p_cond1, strlen(p_cond1), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "ab", 2, 0, ov, 8) == VLC_MATCH_OK);
        assert(vlcregex_exec(r, "c", 1, 0, ov, 8) == VLC_MATCH_OK);
        assert(vlcregex_exec(r, "ac", 2, 0, ov, 8) == VLC_MATCH_NOMATCH);
        vlcregex_free(r);

        const char *p_cond2 = "^(?<flag>x)?(?(flag)1|2)$";
        r = vlcregex_compile(p_cond2, strlen(p_cond2), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "x1", 2, 0, ov, 8) == VLC_MATCH_OK);
        assert(vlcregex_exec(r, "2", 1, 0, ov, 8) == VLC_MATCH_OK);
        vlcregex_free(r);

        /* 2. Control verbs: (*ACCEPT), (*FAIL), (*PRUNE), (*SKIP), (*COMMIT) */
        const char *p_acc = "a(*ACCEPT)b|c";
        r = vlcregex_compile(p_acc, strlen(p_acc), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "a", 1, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 1);
        vlcregex_free(r);

        const char *p_prune = "a+(*PRUNE)b|c";
        r = vlcregex_compile(p_prune, strlen(p_prune), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "aaac", 4, 0, ov, 4) == VLC_MATCH_OK);
        assert(ov[0] == 3 && ov[1] == 4);
        vlcregex_free(r);

        /* 3. Nullable quantified group (VLC_OP_MARK / VLC_OP_LOOP_BACK / VLC_OP_SAVE_END) */
        const char *p_null = "^(a*)+b$";
        r = vlcregex_compile(p_null, strlen(p_null), &err);
        assert(r != NULL);
        assert(vlcregex_exec(r, "aaab", 4, 0, ov, 8) == VLC_MATCH_OK);
        assert(ov[0] == 0 && ov[1] == 4);
        vlcregex_free(r);
    }
    printf("test_libvlcregex OK\n");
    return 0;
}
