#                                               -*- Autoconf -*-
AC_PREREQ([2.69])
AC_INIT([vlcRegexLibrary], 1.0.0, [vincenzolocicero68@gmail.com])
AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_MACRO_DIR([m4])
AM_INIT_AUTOMAKE([foreign -Wall -Werror subdir-objects])
AC_CONFIG_SRCDIR([src/vlc_regex_parser.c])
AC_CONFIG_HEADERS([config.h])
AM_MAINTAINER_MODE

# Checks for programs.
AC_PROG_CC
AM_PROG_AR
LT_INIT
AC_PROG_YACC
AC_PROG_LEX([noyywrap])
PKG_CHECK_MODULES([PCRE2], [libpcre2-8])

# Checks for header files.
AC_CHECK_HEADERS([malloc.h stdlib.h string.h])

# Checks for typedefs, structures, and compiler characteristics.
AC_TYPE_SIZE_T

# Checks for library functions.
AC_FUNC_MALLOC
AC_FUNC_REALLOC

AC_CONFIG_FILES([Makefile vlcregex.pc src/Makefile examples/Makefile examples/ittore/Makefile tests/Makefile])
AC_CONFIG_COMMANDS([vlcregex-include], [
    mkdir -p include
    ln -sfn "$ac_abs_top_srcdir/src" include/vlcregex
])
AC_OUTPUT
