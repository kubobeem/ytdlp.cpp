#!/bin/sh
# Update packaging/winget/*.yaml to a published release.
#
# Usage: scripts/update-winget-manifest.sh VERSION SHA256 [MANIFEST_DIR]
#   VERSION   e.g. 0.1.3 (no leading v)
#   SHA256    sha256 of ytdlp-cpp-vVERSION-windows-x86_64.zip
#             (from the release's SHA256SUMS)
#
# The release workflow runs this after publishing and commits the
# result to main, so the manifests never lag a release. Submitting
# the updated files to microsoft/winget-pkgs remains a manual PR
# (or `wingetcreate update kubobeem.ytdlp.cpp`).
set -eu

version=${1:?usage: update-winget-manifest.sh VERSION SHA256 [DIR]}
sha=${2:?usage: update-winget-manifest.sh VERSION SHA256 [DIR]}
dir=${3:-packaging/winget}

case "$version" in
  *[!0-9.]* | .* | *. | *..*)
    echo "invalid version: $version" >&2
    exit 1
    ;;
esac
# Exactly 64 hex chars; normalize to uppercase (winget convention).
sha=$(printf '%s' "$sha" | tr 'a-f' 'A-F')
case "$sha" in
  *[!0-9A-F]*)
    echo "invalid sha256: $sha" >&2
    exit 1
    ;;
esac
if [ "${#sha}" -ne 64 ]; then
  echo "invalid sha256 length: ${#sha}" >&2
  exit 1
fi

url="https://github.com/kubobeem/ytdlp.cpp/releases/download/v${version}/ytdlp-cpp-v${version}-windows-x86_64.zip"

for f in "$dir"/*.yaml; do
  [ -f "$f" ] || continue
  # Portable in-place edit (GNU/BSD sed -i differ): rewrite via tmp.
  tmp="$f.tmp"
  sed \
    -e "s|^PackageVersion:.*|PackageVersion: $version|" \
    -e "s|^\( *\)InstallerUrl:.*|\1InstallerUrl: $url|" \
    -e "s|^\( *\)InstallerSha256:.*|\1InstallerSha256: $sha|" \
    "$f" > "$tmp"
  mv "$tmp" "$f"
  echo "updated $f -> $version"
done

# Fail loudly if any manifest did not take the values (e.g. the
# YAML shape changed and a sed above no-oped). PackageVersion is
# checked per file: one grep over "$dir"/*.yaml succeeds if ANY
# file matches, so a single manifest left at the old version
# would slip through and winget would reject the set for
# mismatched PackageVersion across the three files.
count=0
for f in "$dir"/*.yaml; do
  [ -f "$f" ] || continue
  count=$((count + 1))
  if ! grep -q "^PackageVersion: $version\$" "$f"; then
    echo "PackageVersion not updated in $f" >&2
    exit 1
  fi
done
if [ "$count" -eq 0 ]; then
  echo "no manifests found in $dir" >&2
  exit 1
fi
grep -q "InstallerUrl: $url" "$dir"/*.yaml
grep -q "InstallerSha256: $sha" "$dir"/*.yaml
echo "winget manifests now at $version ($sha)"
