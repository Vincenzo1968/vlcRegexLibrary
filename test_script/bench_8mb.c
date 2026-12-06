#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vlcregex/vlcregex.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static int count_cb(const size_t *ov, size_t ovs, void *ud) {
    (void)ov; (void)ovs; (*(size_t *)ud)++; return 0;
}

int main(void) {
    FILE *f = fopen("test_script/test_8mb.txt", "rb");
    if (!f) { perror("test_8mb.txt"); return 1; }
    fseek(f, 0, SEEK_END);
    size_t len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc(len + 1);
    if (fread(buf, 1, len, f) != len) return 1;
    buf[len] = '\0';
    fclose(f);

    const char *pats[] = {
        "[A-Za-z]+",
        "\\d{4}-\\d{2}-\\d{2}",
        "[^ ]+",
        "\\p{Lu}\\p{Ll}+",
        "\\b\\w+\\b",
        "\\w+ing\\b",
        "[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\\.[a-zA-Z]{2,}",
        "(\\w+)@(\\w+)\\.com",
        "(?i)error"
    };
    size_t np = sizeof(pats) / sizeof(pats[0]);
    printf("%-48s | %8s | %8s | %8s | %8s\n", "Pattern", "Matches", "vlc(ms)", "PCRE2", "PCRE2-JIT");
    printf("-------------------------------------------------+----------+----------+----------+----------\n");

    for (size_t i = 0; i < np; i++) {
        RegexError err;
        vlcregex_t *vre = vlcregex_compile(pats[i], strlen(pats[i]), &err);
        size_t vcnt = 0;
        double t0 = now_ms();
        vlcregex_find_all(vre, buf, len, 0, 0, count_cb, &vcnt);
        double tvlc = now_ms() - t0;
        vlcregex_free(vre);

        int ec = 0; PCRE2_SIZE eo = 0;
        pcre2_code *pre = pcre2_compile((PCRE2_SPTR)pats[i], PCRE2_ZERO_TERMINATED, PCRE2_UTF | PCRE2_NO_UTF_CHECK, &ec, &eo, NULL);
        pcre2_match_data *md = pcre2_match_data_create_from_pattern(pre, NULL);
        size_t pcnt = 0, pos = 0;
        t0 = now_ms();
        while (pos <= len && pcre2_match(pre, (PCRE2_SPTR)buf, len, pos, PCRE2_NO_UTF_CHECK, md, NULL) >= 0) {
            PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
            pcnt++; pos = (ov[1] > ov[0]) ? ov[1] : ov[1] + 1;
        }
        double tpcre = now_ms() - t0;

        pcre2_jit_compile(pre, PCRE2_JIT_COMPLETE);
        size_t jcnt = 0; pos = 0;
        t0 = now_ms();
        while (pos <= len && pcre2_jit_match(pre, (PCRE2_SPTR)buf, len, pos, PCRE2_NO_UTF_CHECK, md, NULL) >= 0) {
            PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
            jcnt++; pos = (ov[1] > ov[0]) ? ov[1] : ov[1] + 1;
        }
        double tjit = now_ms() - t0;
        pcre2_match_data_free(md); pcre2_code_free(pre);

        printf("%-48s | %8zu | %8.2f | %8.2f | %8.2f %s\n",
               pats[i], vcnt, tvlc, tpcre, tjit, (vcnt == pcnt) ? "" : "MISMATCH!");
    }
    free(buf);
    return 0;
}
