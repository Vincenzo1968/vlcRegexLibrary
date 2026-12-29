#                                               -*- Autoconf -*-
AC_PREREQ([2.69])
AC_INIT([vlcRegexLibrary], [1.0.6], [vincenzolocicero68@gmail.com])

m4_define([vlcregex_ver_major], [m4_bpatsubst(AC_PACKAGE_VERSION, [^\([0-9]+\)\..*], [\1])])
m4_define([vlcregex_ver_minor], [m4_bpatsubst(AC_PACKAGE_VERSION, [^[0-9]+\.\([0-9]+\)\..*], [\1])])
m4_define([vlcregex_ver_patch], [m4_bpatsubst(AC_PACKAGE_VERSION, [^[0-9]+\.[0-9]+\.\([0-9]+\).*], [\1])])

VLCREGEX_VERSION_MAJOR=vlcregex_ver_major
VLCREGEX_VERSION_MINOR=vlcregex_ver_minor
VLCREGEX_VERSION_PATCH=vlcregex_ver_patch

AC_SUBST([VLCREGEX_VERSION_MAJOR])
AC_SUBST([VLCREGEX_VERSION_MINOR])
AC_SUBST([VLCREGEX_VERSION_PATCH])
AC_CONFIG_AUX_DIR([build-aux])
AC_CONFIG_MACRO_DIR([m4])
AM_INIT_AUTOMAKE([foreign -Wall -Werror subdir-objects])
AC_CONFIG_SRCDIR([src/vlc_regex_parser.c])
AC_CONFIG_HEADERS([config.h])
AM_MAINTAINER_MODE

: ${CFLAGS="-O3"}
# Checks for programs.
: ${CFLAGS="-O3"}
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

AC_ARG_ENABLE([benchmarks],
  [AS_HELP_STRING([--enable-benchmarks], [build and install benchmark binaries (default=no)])],
  [enable_benchmarks=$enableval],
  [enable_benchmarks=no])
AM_CONDITIONAL([ENABLE_BENCHMARKS], [test "x$enable_benchmarks" = "xyes"])

AC_CONFIG_FILES([Makefile vlcregex.pc src/Makefile src/vlcregex.h examples/Makefile examples/ittore/Makefile
	examples/entore/Makefile tests/Makefile test_script/Makefile])
AC_CONFIG_COMMANDS([vlcregex-include], [
    mkdir -p include/vlcregex
    for h in "$ac_abs_top_srcdir"/src/*.h; do
        ln -sfn "$h" "include/vlcregex/$(basename "$h")"
    done
    ln -sfn "$ac_abs_top_builddir/src/vlcregex.h" include/vlcregex/vlcregex.h
])
AC_OUTPUT
