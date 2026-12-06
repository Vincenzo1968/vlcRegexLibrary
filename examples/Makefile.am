SUBDIRS = ittore
AM_CFLAGS = -Wall -Wextra -pedantic -O3
AM_CPPFLAGS = -I$(top_builddir)/include

bin_PROGRAMS = retoit
retoit_SOURCES = retoit.c
retoit_LDADD = $(top_builddir)/src/libvlcregex.la

noinst_PROGRAMS = bench_vlcregex
bench_vlcregex_SOURCES = bench_vlcregex.c
bench_vlcregex_LDADD = $(top_builddir)/src/libvlcregex.la
