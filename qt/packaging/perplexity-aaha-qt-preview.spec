# SPDX-License-Identifier: Apache-2.0
%global appid io.github.aaha_repos.PerplexityPreview

Name:           perplexity-aaha-qt-preview
Version:        0.4.1
# Only the disposable DNF test builds the lower-release fixture.
Release:        %{?upgrade_fixture:0.}2%{?dist}
Summary:        Independent Qt preview for Perplexity web search and Engineering
License:        Apache-2.0 AND CC-BY-4.0
URL:            https://github.com/aaha-repos/perplexity-aaha
Source0:        %{name}-%{version}.tar.gz
ExclusiveArch:  x86_64

BuildRequires:  cmake
BuildRequires:  desktop-file-utils
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  python3
BuildRequires:  qt6-qtbase-devel >= 6.12.1
BuildRequires:  qt6-qtwebengine-devel >= 6.140.1
Requires:       qt6-qtbase-gui >= 6.12.1
Requires:       qt6-qtwebengine >= 6.140.1
Requires:       qt6-qtsvg
Requires:       hicolor-icon-theme
Requires:       python3
Requires:       /usr/bin/curl
# Web search works independently. Engineering requires rootless Podman.
Recommends:     podman

%description
Private preview of an independent Qt WebEngine shell for the hosted
Perplexity website. Uses its own desktop identity and browser profile.
The optional Engineering interface uses the separately obtained vendor
CLI in rootless Podman. No vendor binary is included.

%prep
%autosetup

%build
%cmake -G Ninja -DBUILD_TESTING=ON
%cmake_build

%install
%cmake_install

%check
%ctest --no-tests=error
desktop-file-validate %{buildroot}%{_datadir}/applications/%{appid}.desktop
for module in broker history workspace_files; do
    cmp "engineering/$module.py" "%{buildroot}%{_libexecdir}/%{name}/$module.py"
done

%files
%license LICENSE NOTICE CC-BY-4.0.txt GPL-3.0-only.txt LGPL-3.0-only.txt
%{_bindir}/%{name}
%dir %{_libexecdir}/%{name}
%attr(0644,root,root) %{_libexecdir}/%{name}/broker.py
%attr(0644,root,root) %{_libexecdir}/%{name}/history.py
%attr(0644,root,root) %{_libexecdir}/%{name}/workspace_files.py
%{_datadir}/applications/%{appid}.desktop
%{_datadir}/icons/hicolor/scalable/apps/%{appid}.svg

%changelog
* Tue Dec 29 2026 AAHA - 0.4.1-2
- Share the source with the sandboxed Search build and add COPR SRPM generation

* Sat Dec 26 2026 AAHA - 0.4.1-1
- Recover numbered links from answers and check saved task identity

* Sat Dec 26 2026 AAHA - 0.4.0-1
- Add the Qt interface, icons and transcript viewer

* Sat Dec 26 2026 AAHA - 0.3.0-1
- Package the Engineering history and workspace file helpers

* Sat Dec 26 2026 AAHA - 0.2.0-1
- Add the optional Engineering broker and its offline tests

* Sat Dec 26 2026 AAHA - 0.1.0-1
- Separate private Qt preview for Fedora 45
