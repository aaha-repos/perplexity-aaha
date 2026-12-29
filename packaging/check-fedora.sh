#!/usr/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Exercise the actual COPR input on a reviewed checkout, without publisher credentials.
set -euo pipefail
umask 077
export LC_ALL=C
cd -- "$(dirname -- "$0")/.."
[[ $(id -u) != 0 && $(rpm -E '%{fedora} %{_arch}') == '45 x86_64' ]]
w=$(mktemp -d)
trap 'rm -r -- "$w"' EXIT
mkdir -p "$w"/{srpm,build,source,installed,home}
export HOME="$w/home" XDG_CACHE_HOME="$w/home/cache" XDG_CONFIG_HOME="$w/home/config"
export XDG_DATA_HOME="$w/home/data" XDG_STATE_HOME="$w/home/state" QT_QPA_PLATFORM=offscreen
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS

n=perplexity-aaha-qt-preview
id=io.github.aaha_repos.PerplexityPreview
make -f .copr/Makefile srpm outdir="$w/srpm" spec="qt/packaging/$n.spec"
rpms=("$w"/srpm/*.src.rpm)
[[ ${#rpms[@]} == 1 ]]
srpm=${rpms[0]}
rpm -K --nosignature "$srpm"
rpm2cpio "$srpm" > "$w/source.cpio"
(
    cd "$w/source"
    cpio -idm --quiet < ../source.cpio
    tar xzf "$n"-*.tar.gz
)
cmp "$w/source/$n.spec" "qt/packaging/$n.spec"
diff -qr --no-dereference qt "$w/source/$(rpm -qp --qf '%{NAME}-%{VERSION}' "$srpm")"
rpmbuild --define "_topdir $w/build" --define '_smp_ncpus_max 4' --rebuild "$srpm"
pkg="$w/build/RPMS/x86_64/$(rpm -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}' "$srpm").x86_64.rpm"
rpm -K --nosignature "$pkg"
test -z "$(rpm -qp --scripts --triggers "$pkg")"
rpm2cpio "$pkg" > "$w/rpm.cpio"
(cd "$w/installed" && cpio -idm --quiet < ../rpm.cpio)
for module in broker history workspace_files; do
    cmp "qt/engineering/$module.py" "$w/installed/usr/libexec/$n/$module.py"
done
desktop-file-validate "$w/installed/usr/share/applications/$id.desktop"

# The Flatpak builder runs separately with its own KDE runtime. Check the
# alternative build and its CLI exclusion independently in Fedora userspace.
cmake -S qt -B "$w/search" -G Ninja -DPREVIEW_SEARCH_ONLY=ON -DBUILD_TESTING=ON
cmake --build "$w/search" --parallel 4
ctest --test-dir "$w/search" --output-on-failure --no-tests=error
cmake --install "$w/search" --prefix "$w/web"
test -x "$w/web/bin/$n"
test ! -e "$w/web/libexec/$n"
desktop-file-validate "packaging/flatpak/$id.desktop"
appstreamcli validate --no-net "packaging/flatpak/$id.metainfo.xml"
sha256sum "$srpm" "$pkg"
