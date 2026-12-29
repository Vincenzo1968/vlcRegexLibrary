SUBDIRS = ittore entore
AM_CFLAGS = -Wall -Wextra -pedantic
AM_CPPFLAGS = -I$(top_builddir)/include

bin_PROGRAMS = retoit retoen
retoit_SOURCES = retoit.c
retoit_LDADD = $(top_builddir)/src/libvlcregex_core.la
retoen_SOURCES = retoen.c
retoen_LDADD = $(top_builddir)/src/libvlcregex_core.la

noinst_PROGRAMS = bench_vlcregex
bench_vlcregex_SOURCES = bench_vlcregex.c
bench_vlcregex_LDADD = $(top_builddir)/src/libvlcregex.la
