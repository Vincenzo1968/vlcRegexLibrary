AM_CFLAGS = -Wall -Wextra -pedantic $(PCRE2_CFLAGS)
AM_CPPFLAGS = -I$(top_builddir)/include

if ENABLE_BENCHMARKS
bin_PROGRAMS = bench_jit bench_8mb
else
noinst_PROGRAMS = bench_jit bench_8mb
endif

bench_jit_SOURCES = bench_jit.c
bench_jit_LDADD = $(top_builddir)/src/libvlcregex.la $(PCRE2_LIBS)

bench_8mb_SOURCES = bench_8mb.c
bench_8mb_LDADD = $(top_builddir)/src/libvlcregex.la $(PCRE2_LIBS)

EXTRA_DIST = benchmark.sh make_test_txt.py quick_valgrind.sh roundtrip.sh test_valgrind.sh test_wine.sh wine_check.c

CLEANFILES = test_8mb.txt
