#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vlcregex/vlcregex.h>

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
    printf("%-28s | %12s | %14s | %16s\n", "Operation", "Total Time", "Avg / Regex", "Throughput");
    printf("-----------------------------+--------------+----------------+------------------\n");
    printf("%-28s | %9.2f ms | %11.1f ns | %11.0f op/s\n",
           "libvlcregex (AST build+free)", t_vlc,
           (t_vlc * 1e6) / total_ops, total_ops / (t_vlc / 1000.0));

    printf("====================================================================================\n");
    printf("Verified parsed patterns: %zu / %.0f\n", parsed_ok, total_ops);
    return 0;
}
