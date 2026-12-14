SUBDIRS = src examples tests test_script
ACLOCAL_AMFLAGS = -I m4
EXTRA_DIST = LICENSE README.md vlcregex.pc.in docs/API.md packaging

pkgconfigdir = $(libdir)/pkgconfig
pkgconfig_DATA = vlcregex.pc

distclean-local:
	@rm -rf include
