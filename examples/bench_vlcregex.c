#define PCRE2_CODE_UNIT_WIDTH 8
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vlc_regex_parser.h>

#ifdef HAVE_PCRE2
#include <pcre2.h>
#endif

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int main(int argc, char *argv[])
{
    int iterations = 10000;
    if (argc > 1 && atoi(argv[1]) > 0)
        iterations = atoi(argv[1]);

    const char *patterns[] = {
        "^[a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\\.[a-zA-Z]{2,}$",
        "^(?<year>\\d{4})-(?:0[1-9]|1[0-2])-(?:0[1-9]|[12]\\d|3[01])$",
        "(?i)(?<id>\\d+)-(a)\\2\\k<id>",
        "\\p{L}+[\\p{Zs}\\p{Nd}]*\\P{Cc}",
        "(?|(a)(b)|(c))(?2)",
        "\\((?:[^()]++|(?R))*\\)",
        "(?<=foo)(?>\\d+|bar)(?!baz)",
        "(?J)(?<m>a)(?<m>b)\\k<m>"
    };
    const size_t num_patterns = sizeof(patterns) / sizeof(patterns[0]);
    size_t lengths[8];
    for (size_t i = 0; i < num_patterns; i++)
        lengths[i] = strlen(patterns[i]);

    /* Warmup */
    for (size_t i = 0; i < num_patterns; i++) {
        RegexAstResult res;
        RegexError err;
        if (vlcregex_parse(patterns[i], lengths[i], &res, &err))
            vlcregex_ast_free(&res);
    }

    /* 1. Benchmark libvlcregex */
    double t0 = now_ms();
    size_t parsed_ok = 0;
    for (int it = 0; it < iterations; it++) {
        for (size_t i = 0; i < num_patterns; i++) {
            RegexAstResult res;
            RegexError err;
            if (vlcregex_parse(patterns[i], lengths[i], &res, &err)) {
                parsed_ok++;
                vlcregex_ast_free(&res);
            }
        }
    }
    double t_vlc = now_ms() - t0;
    double total_ops = (double)iterations * (double)num_patterns;

    printf("====================================================================================\n");
    printf(" REGEX PARSE / COMPILE BENCHMARK (%d iterations x %zu patterns = %.0f ops)\n",
           iterations, num_patterns, total_ops);
    printf("====================================================================================\n");
    printf("%-28s | %12s | %14s | %16s\n", "Engine", "Total Time", "Avg / Regex", "Throughput");
    printf("-----------------------------+--------------+----------------+------------------\n");
    printf("%-28s | %9.2f ms | %11.1f ns | %11.0f op/s\n",
           "libvlcregex (AST build+free)", t_vlc,
           (t_vlc * 1e6) / total_ops, total_ops / (t_vlc / 1000.0));

#ifdef HAVE_PCRE2
    /* 2. Benchmark PCRE2 compile */
    t0 = now_ms();
    for (int it = 0; it < iterations; it++) {
        for (size_t i = 0; i < num_patterns; i++) {
            int errcode;
            PCRE2_SIZE erroffset;
            pcre2_code *re = pcre2_compile((PCRE2_SPTR)patterns[i], lengths[i],
                                           PCRE2_UTF | PCRE2_UCP, &errcode, &erroffset, NULL);
            if (re)
                pcre2_code_free(re);
        }
    }
    double t_pcre2 = now_ms() - t0;
    printf("%-28s | %9.2f ms | %11.1f ns | %11.0f op/s\n",
           "PCRE2 (pcre2_compile)", t_pcre2,
           (t_pcre2 * 1e6) / total_ops, total_ops / (t_pcre2 / 1000.0));

    /* 3. Benchmark PCRE2 compile + JIT */
    t0 = now_ms();
    for (int it = 0; it < iterations; it++) {
        for (size_t i = 0; i < num_patterns; i++) {
            int errcode;
            PCRE2_SIZE erroffset;
            pcre2_code *re = pcre2_compile((PCRE2_SPTR)patterns[i], lengths[i],
                                           PCRE2_UTF | PCRE2_UCP, &errcode, &erroffset, NULL);
            if (re) {
                pcre2_jit_compile(re, PCRE2_JIT_COMPLETE);
                pcre2_code_free(re);
            }
        }
    }
    double t_jit = now_ms() - t0;
    printf("%-28s | %9.2f ms | %11.1f ns | %11.0f op/s\n",
           "PCRE2 + JIT compile", t_jit,
           (t_jit * 1e6) / total_ops, total_ops / (t_jit / 1000.0));
#else
    printf("%-28s | %12s | %14s | %16s\n",
           "PCRE2 (not installed)", "N/A", "N/A", "N/A");
#endif
    printf("====================================================================================\n");
    printf("Verified parsed patterns: %zu / %.0f\n", parsed_ok, total_ops);
    return 0;
}
