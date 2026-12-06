AM_CFLAGS = -Wall -Wextra -pedantic -O3
AM_YACC = bison
AM_YFLAGS = -vd -o parser.c
AM_LFLAGS = -f -L -Ca

lib_LTLIBRARIES = libvlcregex.la
libvlcregex_la_SOURCES = \
	arena.c arena.h \
	fwdrefs.c fwdrefs.h \
	symtab.c symtab.h \
	unicode_tables.c unicode_tables.h \
	ast.c ast.h \
	parser.y lexer.l \
	vlc_regex_parser.c vlc_regex_parser.h \
	vlc_regex_compile.c vlc_regex_compile.h \
	vlc_regex_vm.c vlc_regex_vm.h \
	vlc_regex_jit.c vlc_regex_jit.h \
	vlcregex.h

libvlcregex_la_LDFLAGS = -version-info 2:0:0 -no-undefined

vlcregex_includedir = $(includedir)/vlcregex
vlcregex_include_HEADERS = \
	vlcregex.h \
	vlc_regex_jit.h \
	vlc_regex_parser.h \
	vlc_regex_compile.h \
	vlc_regex_vm.h \
	ast.h unicode_tables.h fwdrefs.h symtab.h arena.h

BUILT_SOURCES = parser.c parser.h lexer.c lexer.h
CLEANFILES = parser.c parser.h parser.output lexer.c lexer.h

lexer.c lexer.h: lexer.l
	flex -f -L -Ca lexer.l

parser.c parser.h: parser.y
	bison -vd -o parser.c parser.y
