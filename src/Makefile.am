AM_CFLAGS = -Wall -Wextra -pedantic
AM_YACC = bison
AM_YFLAGS = -vd -o parser.c
AM_LFLAGS = -f -L -Ca

noinst_LTLIBRARIES = libvlcregex_core.la
libvlcregex_core_la_SOURCES = \
	arena.c arena.h \
	fwdrefs.c fwdrefs.h \
	symtab.c symtab.h \
	unicode_tables.c unicode_tables.h \
	ast.c ast.h \
	parser.y lexer.l \
	vlc_regex_parser.c vlc_regex_parser.h \
	vlc_regex_compile.c vlc_regex_compile.h \
	vlc_regex_vm.c vlc_regex_vm.h \
	vlc_regex_jit.c vlc_regex_jit.h

lib_LTLIBRARIES = libvlcregex.la
libvlcregex_la_SOURCES =
libvlcregex_la_LIBADD = libvlcregex_core.la
libvlcregex_la_LDFLAGS = -version-info 2:0:0 -no-undefined -export-symbols-regex '^vlcregex_'

vlcregex_includedir = $(includedir)/vlcregex
vlcregex_include_HEADERS = vlcregex.h

BUILT_SOURCES = parser.c parser.h lexer.c lexer.h
CLEANFILES = parser.c parser.h parser.output lexer.c lexer.h

lexer.c lexer.h: $(srcdir)/lexer.l
	flex -f -L -Ca $(srcdir)/lexer.l

parser.c parser.h: $(srcdir)/parser.y
	bison -vd -o parser.c $(srcdir)/parser.y
