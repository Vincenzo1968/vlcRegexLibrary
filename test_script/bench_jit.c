#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vlcregex/vlcregex.h>

static double now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int main(void) {
    FILE *f = fopen("test_script/test_8mb.txt", "rb");
    if (!f) { perror("test_8mb.txt (esegui prima make_test_txt.py)"); return 1; }
    fseek(f, 0, SEEK_END); size_t len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = malloc(len + 1);
    if (fread(buf, 1, len, f) != len) return 1;
    buf[len] = 0; fclose(f);

    const char *pats[] = {
        "[A-Za-z]+", "\\d{4}-\\d{2}-\\d{2}", "[^ ]+", "\\p{Lu}\\p{Ll}+",
        "\\b\\w+\\b", "\\w+ing\\b",
        "[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\\.[a-zA-Z]{2,}",
        "(\\w+)@(\\w+)\\.com", "(?i)error"
    };
    size_t np = sizeof(pats) / sizeof(pats[0]);
    printf("%-48s | %8s | %10s | %10s | %7s | %s\n",
           "Pattern", "Matches", "vlc-JIT", "PCRE2-JIT", "x", "check");
    printf("-------------------------------------------------+----------+------------+------------+---------+------\n");

    for (size_t i = 0; i < np; i++) {
        RegexError err;
        vlcregex_t *re = vlcregex_compile(pats[i], strlen(pats[i]), &err);
        if (!re) { printf("%-48s | COMPILE ERROR\n", pats[i]); continue; }
        int cc = vlcregex_capture_count(re);
        size_t ovs = (size_t)(2 * (cc + 1)); if (ovs > 64) ovs = 64;
        size_t ov[64], vcnt = 0, pos = 0;
        double t0 = now_ms();
        while (pos <= len && vlcregex_exec(re, buf, len, pos, ov, ovs) == VLC_MATCH_OK) {
            vcnt++; pos = ov[1] > ov[0] ? ov[1] : ov[1] + 1;
        }
        double tv = now_ms() - t0;
        vlcregex_free(re);

        int ec = 0; PCRE2_SIZE eo = 0;
        pcre2_code *pre = pcre2_compile((PCRE2_SPTR)pats[i], PCRE2_ZERO_TERMINATED,
                                        PCRE2_UTF | PCRE2_NO_UTF_CHECK, &ec, &eo, NULL);
        pcre2_jit_compile(pre, PCRE2_JIT_COMPLETE);
        pcre2_match_data *md = pcre2_match_data_create_from_pattern(pre, NULL);
        size_t pcnt = 0; pos = 0;
        t0 = now_ms();
        while (pos <= len && pcre2_jit_match(pre, (PCRE2_SPTR)buf, len, pos,
                                             PCRE2_NO_UTF_CHECK, md, NULL) >= 0) {
            PCRE2_SIZE *o = pcre2_get_ovector_pointer(md);
            pcnt++; pos = o[1] > o[0] ? o[1] : o[1] + 1;
        }
        double tp = now_ms() - t0;
        pcre2_match_data_free(md); pcre2_code_free(pre);

        printf("%-48s | %8zu | %10.2f | %10.2f | %6.2f× | %s\n",
               pats[i], vcnt, tv, tp, tp > 0 ? tv / tp : 0.0,
               vcnt == pcnt ? "OK" : "MISMATCH!");
    }
    free(buf);
    return 0;
}
