Name:           ytdlp-cpp
Version:        0.1.4
Release:        1%{?dist}
Summary:        C++17 port of yt-dlp (standalone CLI)

License:        Unlicense
URL:            https://github.com/kubobeem/ytdlp.cpp
Source0:        %{url}/archive/refs/tags/v%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  openssl-devel

# libcurl is dlopened; ffmpeg/curl are external tools.
Recommends:     ffmpeg
Recommends:     curl
Recommends:     libcurl

%description
Extractors, downloaders and utilities from yt-dlp, brought over
as a native command-line program with no Python runtime
dependency. Merging and subtitle/thumbnail embedding use ffmpeg
when present; HTTP fetching dlopens libcurl and falls back to
the curl command.

%prep
%autosetup -n ytdlp.cpp-%{version}

%build
%cmake
%cmake_build

%install
%cmake_install

%check
%ctest

%files
%{_bindir}/ytdlp-cpp
%{_datadir}/doc/ytdlp-cpp/

%changelog
* Thu Dec 31 2026 kubobeem <TODO@example.invalid> - 0.1.4-1
- Initial RPM packaging (template under packaging/rpm).
