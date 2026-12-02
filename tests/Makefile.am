AM_CFLAGS = -Wall -Wextra -pedantic -O2
AM_CPPFLAGS = -I$(top_srcdir)/src

check_PROGRAMS = test_libvlcregex
test_libvlcregex_SOURCES = test_libvlcregex.c
test_libvlcregex_LDADD = $(top_builddir)/src/libvlcregex.la

TESTS = test_libvlcregex
