AM_CFLAGS = -Wall -Wextra -pedantic
AM_CPPFLAGS = -I$(top_srcdir)/src -I$(top_builddir)/src
AM_YACC = bison
AM_YFLAGS = -vd -o parser.c
AM_LFLAGS = -f -L -Ca

bin_PROGRAMS = ittore
ittore_SOURCES = ast.c ast.h parser.y lexer.l main.c
ittore_LDADD = $(top_builddir)/src/libvlcregex_core.la

BUILT_SOURCES = parser.c parser.h lexer.c lexer.h
CLEANFILES = parser.c parser.h parser.output lexer.c lexer.h

lexer.c lexer.h: $(srcdir)/lexer.l
	flex -f -L -Ca $(srcdir)/lexer.l

parser.c parser.h: $(srcdir)/parser.y
	bison -vd -o parser.c $(srcdir)/parser.y
