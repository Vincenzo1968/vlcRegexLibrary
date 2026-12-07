#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <vlcregex/vlcregex.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
static int rand_r(unsigned int *seed) {
    *seed = (*seed * 1103515245U + 12345U) & 0x7fffffffU;
    return (int)(*seed);
}
#endif

#include <string.h>

static int run_pcre2(const char *pat, const char *subj, size_t subj_len, size_t *out_ov, size_t ov_pairs) {
    int errcode = 0; PCRE2_SIZE erroff = 0;
    pcre2_code *re = pcre2_compile((PCRE2_SPTR)pat, PCRE2_ZERO_TERMINATED, PCRE2_UTF, &errcode, &erroff, NULL);
    if (!re) return -99;
    pcre2_match_data *md = pcre2_match_data_create(ov_pairs, NULL);
    int rc = pcre2_match(re, (PCRE2_SPTR)subj, subj_len, 0, 0, md, NULL);
    if (rc >= 0) {
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        for (size_t i = 0; i < ov_pairs * 2; i++) out_ov[i] = ov[i];
    }
    pcre2_match_data_free(md); pcre2_code_free(re);
    return rc;
}

static void check_pair(const char *pat, const char *subj) {
    const size_t ov_pairs = 8;
    size_t vlc_ov[16], pcre_ov[16];
    for (size_t i = 0; i < ov_pairs * 2; i++) { vlc_ov[i] = (size_t)-1; pcre_ov[i] = (size_t)-1; }
    int pcre_rc = run_pcre2(pat, subj, strlen(subj), pcre_ov, ov_pairs);
    if (pcre_rc == -99) return;
    RegexAstResult res; RegexError err;
    assert(vlcregex_parse(pat, strlen(pat), &res, &err) == 1);
    vlc_bytecode_prog_t *prog = vlc_regex_compile_ast_ex(&res.arena, res.root, (uint32_t)res.groupCount, res.namedGroups, res.namedGroupCount);
    assert(prog != NULL && !prog->needs_ast_fallback);
    int vlc_rc = vlc_vm_exec(prog, (const uint8_t *)subj, strlen(subj), 0, vlc_ov, ov_pairs * 2);
    if ((pcre_rc >= 0) != (vlc_rc == VLC_MATCH_OK)) {
        fprintf(stderr, "MISMATCH match: pat='%s' subj='%s' pcre_rc=%d vlc_rc=%d\n", pat, subj, pcre_rc, vlc_rc);
        vlc_bytecode_dump(prog); abort();
    }
    if (pcre_rc >= 0) {
        size_t check_slots = ((size_t)res.groupCount + 1u) * 2u;
        if (check_slots > ov_pairs * 2u) check_slots = ov_pairs * 2u;
        for (size_t i = 0; i < check_slots; i++) {
            if (vlc_ov[i] != pcre_ov[i]) {
                fprintf(stderr, "MISMATCH ovector[%zu]: pat='%s' subj='%s' vlc=%zu pcre=%zu\n", i, pat, subj, vlc_ov[i], pcre_ov[i]);
                vlc_bytecode_dump(prog); abort();
            }
        }
    }
    vlcregex_ast_free(&res);
}

static void gen_grammar_regex(char *buf, size_t cap, unsigned *seed) {
    static const char *atoms[] = {
        "a", "b", "c", "[ab]", "[a-c]", ".", "\\d", "\\w",
        "\\p{Lu}", "\\p{Ll}", "\\p{Nd}", "[\\p{Lu}\\p{Nd}]", "(?<=a)", "(?<!a)"
    };
    static const char *quants[] = {"", "?", "*", "+", "*?", "+?", "*+", "++", "?+", "{1,3}", "{1,3}?", "{1,3}+"};
    size_t pos = 0;
    int caps = 0;
    int terms = 1 + (int)(rand_r(seed) % 4);
    for (int t = 0; t < terms && pos + 32 < cap; t++) {
        if (t > 0 && (rand_r(seed) % 5) == 0) buf[pos++] = '|';
        unsigned kind = rand_r(seed) % 8;
        const char *at = atoms[rand_r(seed) % (sizeof(atoms) / sizeof(atoms[0]))];
        const char *qt = quants[rand_r(seed) % (sizeof(quants) / sizeof(quants[0]))];
        if (kind == 0) { caps++; pos += (size_t)snprintf(buf + pos, cap - pos, "(%s)%s", at, qt); }
        else if (kind == 1) pos += (size_t)snprintf(buf + pos, cap - pos, "(?>%s)%s", at, qt);
        else if (kind == 2) pos += (size_t)snprintf(buf + pos, cap - pos, "(?=%s)", at);
        else if (kind == 3) pos += (size_t)snprintf(buf + pos, cap - pos, "(?!%s)", at);
        else if (kind == 4 && caps > 0) pos += (size_t)snprintf(buf + pos, cap - pos, "\\1");
        else pos += (size_t)snprintf(buf + pos, cap - pos, "%s%s", at, qt);
    }
    buf[pos] = '\0';
}

static void gen_grammar_subject(char *buf, size_t cap, unsigned *seed) {
    static const char alphabet[] = "abc12_\n ";
    size_t len = (size_t)(rand_r(seed) % 24);
    if (len >= cap) len = cap - 1;
    for (size_t i = 0; i < len; i++) buf[i] = alphabet[rand_r(seed) % (sizeof(alphabet) - 1)];
    buf[len] = '\0';
}

int main(void) {
    /* Test high-level wrapper API vlcregex_compile / vlcregex_exec / vlcregex_free */
    {
        RegexError werr;
        const char *wpat = "([a-z]+)-(\\d+)";
        const char *wsub = "id: item-42!";
        size_t wov[6] = {(size_t)-1, (size_t)-1, (size_t)-1, (size_t)-1, (size_t)-1, (size_t)-1};
        vlcregex_t *wre = vlcregex_compile(wpat, strlen(wpat), &werr);
        assert(wre != NULL);
        assert(vlcregex_capture_count(wre) == 2);
        assert(vlcregex_exec(wre, wsub, strlen(wsub), 0, wov, 6) == VLC_MATCH_OK);
        assert(wov[0] == (size_t)4 && wov[1] == (size_t)11);
        assert(wov[2] == (size_t)4 && wov[3] == (size_t)8);
        assert(wov[4] == (size_t)9 && wov[5] == (size_t)11);
        vlcregex_free(wre);
    }

    check_pair("a(b+)c", "xxabbbc yy");
    check_pair("a(b*?)c", "abbbc");
    check_pair("[a-c]+", "123abcXYZ");
    check_pair("^hello", "hello world");
    /* UTF-8: literals, '.', classes and repetitions work on whole characters */
    check_pair("caff\xC3\xA8", "un caff\xC3\xA8 caldo");
    check_pair("\xC3\xA8+x", "\xC3\xA8\xC3\xA8x");
    check_pair("a.c", "a\xE6\x97\xA5" "c");
    check_pair("a.{2}c", "a\xE6\x97\xA5\xE6\x9C\xAC" "c");
    check_pair(".+\xE8\xAA\x9E", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E");
    check_pair("[\xC3\xA0-\xC3\xB9]+", "caff\xC3\xA8 pi\xC3\xB9");
    check_pair("[^a]+", "\xE6\x97\xA5\xE6\x9C\xAC" "a");
    check_pair("\\W+", "\xE6\x97\xA5 x");
    check_pair("\\w+", "\xE6\x97\xA5x");
    check_pair("[\\x{100}-\\x{10FFFF}]+", "a\xC4\x80\xF0\x9F\x98\x80" "b");
    check_pair("\\xe8+", "\xC3\xA8\xC3\xA8");
    check_pair("(.)(.)", "\xE6\x97\xA5\xE6\x9C\xAC");
    /* ancore: ^ \A \z $ \Z non sono multilinea */
    check_pair("^b", "a\nb");
    check_pair("\\Ab", "a\nb");
    check_pair("b$", "b\na");
    check_pair("a$", "a\n");
    check_pair("a\\Z", "a\n");
    check_pair("a\\z", "a\n");
    check_pair("$", "abc\n");
    /* cicli con corpo annullabile */
    check_pair("(a*)*", "aaa");
    /* loops whose body is zero-width or variable-length (backreference, \\b, \\K, ...) */
    check_pair("(b?\?)1\\1*", "1");
    check_pair("(b?\?)1\\1+", "1");
    check_pair("(b?\?)[\\d]\\1{0,}", " 1");
    check_pair("(?:\\b)*x", "x");
    check_pair("(?:\\B)*x", "x");
    check_pair("(?:\\K)*x", "x");
    check_pair("(?:(?=a))*x", "aax");
    check_pair("(a|)(?:\\1|b)*c", "abc");
    check_pair("(?:\\X)*x", "abx");
    /* inline flags (?s) (?m) and case-insensitive negated classes */
    check_pair("(?s).++", "ab\nc");
    check_pair("(?s:a.b)", "a\nb");
    check_pair("a.b", "a\nb");
    check_pair("(?m)^b", "a\nb");
    check_pair("(?m)a$", "a\nb");
    check_pair("(?m)$[^\\s]*+", "ab\nc");
    check_pair("(?m)^$", "a\n");
    check_pair("(?i)[^a]", "Ab");
    check_pair("(?i)[^a]+", "AbB");
    check_pair("(?i)[ab]{0,2}?[^a]", "AAb");
    /* backreference to its own (still open) group: uses the last completed capture */
    check_pair("(a|\\1b)+", "aabab");
    check_pair("(a|\\1b)+", "ab");
    check_pair("(a|b\\1)+", "abab");
    check_pair("(?<n>a|\\k<n>b)+", "aabab");
    check_pair("((a)|\\1b)+", "abab");
    check_pair("(b|\\1a)*c", "babac");
    check_pair("(A|B|\\1++\\t{0,2}?){2,}", "AB");
    check_pair("(0*+\\D{1,3}[^a]{2}|[\\d_]{0,2}?[a-c]++|\\1++\\t{0,2}?){2,}", "b");
    check_pair("(a*)+b", "aab");
    check_pair("(a|b*)*c", "abbc");
    check_pair("(|a)+", "aa");
    check_pair("(a*?)*x", "aax");
    check_pair("(?:a*)*x", "zaax");
    check_pair("(a?)*?b", "aab");
    check_pair("[A-Za-z\\xC0-\\xD6\\xD9-\\xF6\\xF9-\\xFF]+", "123 Caffè_99");
    /* possessivi e gruppi atomici */
    check_pair("a++a", "aaaa");
    check_pair("a*+a", "aaaa");
    check_pair("a?+a", "a");
    check_pair("a{1,3}+a", "aaa");
    check_pair("(?>a+)a", "aaaa");
    check_pair("(?>ab|a)b", "ab");
    check_pair("(?>a|ab)b", "ab");
    /* lookahead e lookbehind */
    check_pair("foo(?=bar)", "foobar");
    check_pair("foo(?=bar)", "foobaz");
    check_pair("foo(?!bar)", "foobaz");
    check_pair("foo(?!bar)", "foobar");
    check_pair("(?<=foo)bar", "foobar");
    check_pair("(?<!foo)bar", "bazbar");
    check_pair("(?<!foo)bar", "foobar");
    check_pair("(?<=\xC3\xA8)x", "caff\xC3\xA8x");
    check_pair("(?<!\xC3\xA8)x", "caff\xC3\xA8x");
    /* backreference */
    check_pair("([a-z]+)-\\1", "abc-abc");
    check_pair("([a-z]+)-\\1", "abc-abd");
    check_pair("(a)(b)\\g{-1}\\g{-2}", "abba");
    check_pair("(?i)([a-z]+)-\\1", "AbC-aBc");
    check_pair("(?<id>\\d+)-\\k<id>", "42-42");
    check_pair("(?<id>\\d+)-\\k<id>", "42-43");
    check_pair("(?P<tag>[a-z]+):(?P=tag)", "foo:foo");
    check_pair("(?<w>\\w+)-\\g{w}", "abc-abc");
    check_pair("(?J)(?:(?<m>a)|(?<m>b))-\\k<m>", "b-b");
    check_pair("(?i)(?<w>\xC3\xA8+)-\\k<w>", "\xC3\x88\xC3\xA8-\xC3\xA8\xC3\x88");
    /* Unicode properties e (?i) non-ASCII */
    check_pair("\\p{Lu}+", "ABCdef");
    check_pair("\\p{Ll}+", "abcDEF");
    check_pair("\\p{Nd}+", "12345abc");
    check_pair("\\P{Nd}+", "abc123");
    check_pair("[\\p{Lu}\\p{Nd}]+", "A1B2c3");
    check_pair("\\p{Latin}+", "Caffè123");
    check_pair("\\P{Latin}+", "123Caffè");
    check_pair("\\p{Greek}+", "\xCE\xB1\xCE\xB2\xCE\xB3" "abc");
    check_pair("\\p{InBasic_Latin}+", "Hello\xC3\xA8");
    check_pair("\\P{InBasic_Latin}+", "Hello\xC3\xA8");
    check_pair("[\\p{Latin}\\p{InCyrillic}]+", "abc\xD0\x94!");
    /* subroutine ricorsive: (?R), (?1), (?-1), (?&name) */
    check_pair("\\((?:[^()]++|(?R))*\\)", "((a + b) * (c - (d / e)))");
    check_pair("\\((?:[^()]++|(?R))*\\)", "((a + b)");
    check_pair("^(a(?1)?b)$", "aaabbb");
    check_pair("^(a(?1)?b)$", "aaabb");
    check_pair("^(a(?-1)?b)$", "aabb");
    check_pair("(?<expr>\\((?:[^()]++|(?&expr))*\\))", "x = (1 + (2 * (3 + 4))) + y");
    check_pair("^(?<p>a(?&p)a|a)$", "aaaaa");
    check_pair("^(?<p>a(?&p)a|a)$", "aaaa");
    /* \K match-start reset */
    check_pair("foo\\Kbar", "foobar");
    check_pair("a+\\Kb+|a+c", "aaac");
    check_pair("(\\w+)=\\K(\\d+)", "id=42");
    /* espressioni condizionali (?(cond)yes|no) */
    check_pair("^(a)?b(?(1)c|d)$", "abc");
    check_pair("^(a)?b(?(1)c|d)$", "bd");
    check_pair("^(a)?b(?(1)c|d)$", "abd");
    check_pair("^(?<opt>x)?y(?(<opt>)1|2)$", "xy1");
    check_pair("^(?<opt>x)?y(?(<opt>)1|2)$", "y2");
    check_pair("^(?(?=\\d)\\d+|[a-z]+)$", "12345");
    check_pair("^(?(?=\\d)\\d+|[a-z]+)$", "hello");
    check_pair("(?(DEFINE)(?<num>\\d+))^(?&num)-(?&num)$", "12-34");
    /* \N, \R, \X, \C, (?|...), e verbi di backtracking */
    check_pair("a\\Nb", "axb");
    check_pair("a\\Nb", "a\nb");
    check_pair("a\\Rb", "a\r\nb");
    check_pair("a\\Rb", "a\nb");
    check_pair("\\X", "e\xCC\x81");
    check_pair("\\C\\C", "\xC3\xA8");
    check_pair("(?|(a)|(b))\\1", "bb");
    check_pair("a(*FAIL)|b", "ab");
    check_pair("a+(*SKIP)b|a+c", "aaac");
    check_pair("a+(*COMMIT)b|c", "aaac");
    check_pair("a(*ACCEPT)b", "a");
    check_pair("(?i)\xC3\xA8+", "\xC3\x88\xC3\xA8");
    check_pair("(?i)[\xC3\xA0-\xC3\xA9]+", "\xC3\x80\xC3\x88\xC3\xA9");
    /* Patch 1: (?i) letterale ed equivalenze Unicode (K / Kelvin U+212A, long s U+017F) */
    check_pair("(?i)error", "no match here, ERROR found");
    check_pair("(?i)error", "prefix Error suffix");
    check_pair("(?i)kelvin", "temperature in Kelvin and kelvin");
    check_pair("(?i)kelvin", "Kelvin \xE2\x84\xAA" "elvin");
    check_pair("(?i)\xE2\x84\xAA" "elvin", "kelvin");
    check_pair("(?i)\xE2\x84\xAA" "elvin", "KELVIN");
    check_pair("(?i)\xE2\x84\xAA" "elvin", "\xE2\x84\xAA" "elvin");
    check_pair("(?i)\xC5\xBF" "tore", "store STORE \xC5\xBF" "tore");
    check_pair("(?i:foo)bar", "FOObar");
    check_pair("(?i:foo)bar", "FOOBAR");
    check_pair("(?i)foo(?-i)bar", "FOObar");
    check_pair("(?i)foo(?-i)bar", "FOOBAR");
    /* quick-reject O(N) su .*x */
    check_pair(".*x", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    unsigned seed = 20261203u; char pat[256], subj[64];
    for (int i = 0; i < 2000; i++) {
        gen_grammar_regex(pat, sizeof(pat), &seed);
        gen_grammar_subject(subj, sizeof(subj), &seed);
        check_pair(pat, subj);
    }
    printf("Differential PCRE2 + grammar fuzzing (real parser AST) passed.\n");
    return 0;
}
