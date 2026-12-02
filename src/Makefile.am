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
	regex_parser.c regex_parser.h

libvlcregex_la_LDFLAGS = -version-info 1:0:0

include_HEADERS = regex_parser.h ast.h unicode_tables.h
noinst_HEADERS = arena.h fwdrefs.h symtab.h

BUILT_SOURCES = parser.c parser.h lexer.c lexer.h
CLEANFILES = parser.c parser.h parser.output lexer.c lexer.h

lexer.c lexer.h: lexer.l
	flex -f -L -Ca lexer.l

parser.c parser.h: parser.y
	bison -vd -o parser.c parser.y
