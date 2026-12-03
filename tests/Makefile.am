# Test differenziale contro PCRE2
check_PROGRAMS = test_diff_pcre2
TESTS = test_diff_pcre2

test_diff_pcre2_SOURCES = test_diff_pcre2.c 
test_diff_pcre2_CPPFLAGS = -I$(top_srcdir)/src $(PCRE2_CFLAGS)
test_diff_pcre2_LDADD = $(top_builddir)/src/libvlcregex.la $(PCRE2_LIBS)

# Target opzionale per esecuzione sotto Valgrind
check-valgrind: $(check_PROGRAMS)
	@for t in $(check_PROGRAMS); do \
		echo "Running Valgrind on $$t..."; \
		libtool --mode=execute valgrind --leak-check=full --show-leak-kinds=all \
			--error-exitcode=1 ./$$t || exit 1; \
	done
