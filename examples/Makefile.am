SUBDIRS = ittore
AM_CFLAGS = -Wall -Wextra -pedantic -O3
AM_CPPFLAGS = -I$(top_srcdir)/src

bin_PROGRAMS = retoit
retoit_SOURCES = retoit.c
retoit_LDADD = $(top_builddir)/src/libvlcregex.la
