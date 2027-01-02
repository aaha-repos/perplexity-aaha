#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Produce an unsigned Search bundle in a new directory without installing it.
set -euo pipefail
umask 077
export LC_ALL=C
if [[ $# != 1 || $1 != /* || -e $1 || -L $1 ]]; then
    echo "Usage: $0 /absolute/path/to/new-output-directory" >&2
    exit 2
fi
out=$1
id=io.github.aaha_repos.PerplexityPreview
cd -- "$(dirname -- "$0")/../.."
version=$(sed -n 's/^project(perplexity-aaha-qt-preview VERSION \([0-9.]*\) LANGUAGES CXX)$/\1/p' qt/CMakeLists.txt)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && $(uname -m) == x86_64 ]]
grep -Fq "release version=\"$version\"" "packaging/flatpak/$id.metainfo.xml"
appstreamcli validate --no-net "packaging/flatpak/$id.metainfo.xml"
desktop-file-validate "packaging/flatpak/$id.desktop"

# Keep the complete input inside the manifest tree for --sandbox. Do not pass
# the repository, local application data or the optional CLI helpers to the SDK.
work=$(mktemp -d /var/tmp/aaha-search.XXXXXXXX)
trap 'rm -r -- "$work" </dev/null' EXIT
src=$work/source
mkdir -p "$src/qt"/{src,tests,resources} "$work/results"
sources=(qt/{CMakeLists.txt,LICENSE,NOTICE,CC-BY-4.0.txt,GPL-3.0-only.txt,LGPL-3.0-only.txt}
         qt/src/{main.cpp,icons.cpp,{policy,shell,ui}.{cpp,h}} qt/tests/policy.cpp
         qt/resources/"$id".{desktop,svg} packaging/flatpak/{"$id".{yml,desktop,metainfo.xml},NOTICE.flatpak})
for file in "${sources[@]}"; do
    [[ -f $file && ! -L $file ]] || { echo "Unexpected source: $file" >&2; exit 1; }
    install -m644 "$file" "$src/${file#packaging/flatpak/}"
done
sha256sum "${sources[@]}" packaging/flatpak/build.sh > "$work/results/inputs.sha256"

flatpak-builder --sandbox --disable-download --disable-rofiles-fuse --jobs=4 \
    --state-dir="$work/state" --repo="$work/repo" "$work/app" "$src/$id.yml"
bundle="$id-$version-x86_64.flatpak"
flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    "$work/repo" "$work/results/$bundle" "$id" master
ostree init --repo="$work/imported" --mode=archive-z2
flatpak build-import-bundle "$work/imported" "$work/results/$bundle"
ref="app/$id/x86_64/master"
commit=$(ostree rev-parse --repo="$work/repo" "$ref")
test "$commit" = "$(ostree rev-parse --repo="$work/imported" "$ref")"
ostree fsck --repo="$work/imported"
ostree cat --repo="$work/imported" "$ref" /metadata > "$work/results/metadata.ini"
ostree ls --repo="$work/imported" -R "$ref" /files > "$work/results/payload.txt"
cd "$work/results"
grep -Fxq 'shared=network;' metadata.ini
grep -Fxq 'sockets=wayland;' metadata.ini
grep -Fxq 'devices=dri;' metadata.ini
grep -Fxq 'filesystems=!xdg-config/kdeglobals;' metadata.ini
if grep -Eq '^org\.freedesktop\.Flatpak=|^QTWEBENGINE_' metadata.ini ||
   grep -Eq '/files/libexec/|\.py$' payload.txt; then
    echo "Unexpected sandbox or helper change" >&2
    exit 1
fi
{
    echo "Unsigned Search-only Flatpak $version"
    echo "app=$commit"
    echo "platform=$(flatpak info --show-commit org.kde.Platform//6.12)"
    echo "sdk=$(flatpak info --show-commit org.kde.Sdk//6.12)"
    flatpak --version
    flatpak-builder --version
} > provenance.txt
sha256sum "$bundle" inputs.sha256 metadata.ini payload.txt provenance.txt > SHA256SUMS
sha256sum -c SHA256SUMS
mkdir -p -- "$out"
cp "$bundle" inputs.sha256 metadata.ini payload.txt provenance.txt SHA256SUMS "$out/"
