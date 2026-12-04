# Test interni e differenziale contro PCRE2
check_PROGRAMS = \
	test_libvlcregex \
	test_diff_pcre2

TESTS = $(check_PROGRAMS)

AM_CPPFLAGS = -I$(top_srcdir)/src

# --- test_libvlcregex ---
test_libvlcregex_SOURCES  = test_libvlcregex.c
test_libvlcregex_CPPFLAGS = $(AM_CPPFLAGS)
test_libvlcregex_LDADD    = $(top_builddir)/src/libvlcregex.la

# --- test_diff_pcre2 ---
test_diff_pcre2_SOURCES  = test_diff_pcre2.c
test_diff_pcre2_CPPFLAGS = $(AM_CPPFLAGS) $(PCRE2_CFLAGS)
test_diff_pcre2_LDADD    = $(top_builddir)/src/libvlcregex.la $(PCRE2_LIBS)

# Target opzionale per esecuzione sotto Valgrind
check-valgrind: $(check_PROGRAMS)
	@for t in $(check_PROGRAMS); do \
		echo "Running Valgrind on $$t..."; \
		libtool --mode=execute valgrind --leak-check=full --show-leak-kinds=all \
			--error-exitcode=1 ./$$t || exit 1; \
	done
