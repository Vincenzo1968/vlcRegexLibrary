Name:           vlcregex
Version:        1.0.6
Release:        1%{?dist}
Summary:        Fast UTF-8 regular expression engine with bytecode VM and x86_64 JIT

License:        GPL-3.0-or-later
URL:            https://github.com/Vincenzo1968/vlcRegexLibrary
Source0:        %{url}/archive/refs/tags/v%{version}/vlcRegexLibrary-%{version}.tar.gz

BuildRequires:  autoconf
BuildRequires:  automake
BuildRequires:  bison
BuildRequires:  flex
BuildRequires:  gcc
BuildRequires:  libtool
BuildRequires:  make
BuildRequires:  pcre2-devel
BuildRequires:  pkgconfig

Requires:       libvlcregex%{?_isa} = %{version}-%{release}

%description
vlcRegexLibrary is a standalone C regular expression engine featuring a full
PCRE-compatible parser, a bytecode virtual machine, and an x86_64 JIT compiler.
This package provides the retoit and ittore command-line utilities.

%package -n libvlcregex
Summary:        Shared runtime library for vlcRegexLibrary

%description -n libvlcregex
Shared runtime library (libvlcregex) providing fast UTF-8 regular expression
compilation and matching via bytecode VM and x86_64 JIT.

%package -n libvlcregex-devel
Summary:        Development files for libvlcregex
Requires:       libvlcregex%{?_isa} = %{version}-%{release}

%description -n libvlcregex-devel
Header files and pkg-config metadata for developing applications with
libvlcregex.

%prep
%autosetup -n vlcRegexLibrary-%{version}

%build
autoreconf -fi
%configure --disable-static
%make_build

%check
%make_build check

%install
%make_install
find %{buildroot} -name "*.la" -delete

%files
%license LICENSE
%doc README.md docs/API.md
%{_bindir}/retoit
%{_bindir}/ittore
%{_bindir}/retoen
%{_bindir}/entore

%files -n libvlcregex
%license LICENSE
%{_libdir}/libvlcregex.so.2*

%files -n libvlcregex-devel
%{_includedir}/vlcregex
%{_libdir}/libvlcregex.so
%{_libdir}/pkgconfig/vlcregex.pc

%changelog
* Tue Dec 29 2026 Vincenzo Lo Cicero <vincenzolocicero68@gmail.com> - 1.0.6-1
- Add retoen and entore English CLI tools
- Add Arch Linux PKGBUILD packaging support
* Mon Dec 28 2026 Vincenzo Lo Cicero <vincenzolocicero68@gmail.com> - 1.0.5-1
- Add compile-time ISO-date SWAR+SSE2 fast-path
- Inline SSE2 and SWAR range runs in x86_64 JIT
* Mon Dec 14 2026 Vincenzo Lo Cicero <vincenzolocicero68@gmail.com> - 1.0.4-1
- Optimize case-insensitive literals and fixed-offset ASCII patterns with SSE2
- Integrate benchmark tools into Autotools build

* Thu Dec 10 2026 Vincenzo Lo Cicero <vincenzolocicero68@gmail.com> - 1.0.3-1
- Make installed vlcregex.h completely self-contained

* Thu Dec 10 2026 Vincenzo Lo Cicero <vincenzolocicero68@gmail.com> - 1.0.2-1
- Format C/H source files to Allman style with tabs

* Thu Dec 10 2026 Vincenzo Lo Cicero <vincenzolocicero68@gmail.com> - 1.0.1-1
- Initial RPM package release (1.0.1)
