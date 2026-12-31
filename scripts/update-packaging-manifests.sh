#!/bin/sh
# Bump the Scoop and Chocolatey templates to a published release.
# (winget has scripts/update-winget-manifest.sh; Homebrew/AUR are
# source builds whose tarball hash is filled at publish time --
# see packaging/README.md.)
#
# Usage: scripts/update-packaging-manifests.sh VERSION SHA256
#   VERSION   e.g. 0.1.5 (no leading v)
#   SHA256    sha256 of ytdlp-cpp-vVERSION-windows-x86_64.zip
#             (from the release's SHA256SUMS)
set -eu

version=${1:?usage: update-packaging-manifests.sh VERSION SHA256}
sha=${2:?usage: update-packaging-manifests.sh VERSION SHA256}

case "$version" in
  *[!0-9.]* | .* | *. | *..*)
    echo "invalid version: $version" >&2
    exit 1
    ;;
esac
# Exactly 64 hex chars; normalize to lowercase (Scoop/Chocolatey).
sha=$(printf '%s' "$sha" | tr 'A-F' 'a-f')
case "$sha" in
  *[!0-9a-f]*)
    echo "invalid sha256: $sha" >&2
    exit 1
    ;;
esac
if [ "${#sha}" -ne 64 ]; then
  echo "invalid sha256 length: ${#sha}" >&2
  exit 1
fi

url="https://github.com/kubobeem/ytdlp.cpp/releases/download/v${version}/ytdlp-cpp-v${version}-windows-x86_64.zip"
scoop="packaging/scoop/ytdlp-cpp.json"
nuspec="packaging/chocolatey/ytdlp-cpp.nuspec"
chocops="packaging/chocolatey/tools/chocolateyinstall.ps1"

# Portable in-place edit (GNU/BSD sed -i differ): rewrite via tmp.
edit() {
  tmp="$1.tmp"
  shift
  sed "$@" > "$tmp"
  mv "$tmp" "${tmp%.tmp}"
}

edit "$scoop" \
  -e "s|\"version\": \"[^\"]*\"|\"version\": \"$version\"|" \
  -e "s|\"url\": \"https://github.com/kubobeem/ytdlp.cpp/releases/download/v[0-9][^\"]*\"|\"url\": \"$url\"|" \
  -e "s|\"hash\": \"[0-9a-f]*\"|\"hash\": \"$sha\"|" \
  "$scoop"
edit "$nuspec" \
  -e "s|<version>[^<]*</version>|<version>$version</version>|" \
  "$nuspec"
edit "$chocops" \
  -e "s|url64bit *= '[^']*'|url64bit       = '$url'|" \
  -e "s|checksum64 *= '[^']*'|checksum64     = '$sha'|" \
  "$chocops"

# Fail loudly if any template did not take the values.
grep -q "\"version\": \"$version\"" "$scoop"
grep -q "\"url\": \"$url\"" "$scoop"
grep -q "\"hash\": \"$sha\"" "$scoop"
grep -q "<version>$version</version>" "$nuspec"
grep -q "'$url'" "$chocops"
grep -q "'$sha'" "$chocops"
echo "scoop/chocolatey templates now at $version ($sha)"
