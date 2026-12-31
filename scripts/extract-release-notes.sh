#!/bin/sh
# Print the CHANGELOG.md section for a release tag, e.g.
#   scripts/extract-release-notes.sh v0.1.5
# The heading must be exactly "## vX.Y.Z" optionally followed by
# " - YYYY-MM-DD". Fails (exit 1, nothing on stdout) when the
# section is missing, duplicated, or has no bullet items, so a
# forgotten or placeholder-only section cannot silently become
# empty release notes. "## " lines inside fenced code blocks do
# not end the section.
set -eu

tag=${1:?usage: extract-release-notes.sh TAG [CHANGELOG.md]}
file=${2:-CHANGELOG.md}

awk -v tag="$tag" '
  /^```/ || /^~~~/ { fence = !fence }
  !fence && /^## / {
    if ($2 == tag) { count++; found = 1; next }
    found = 0
  }
  found {
    lines[++n] = $0
    if ($0 ~ /^- /) bullets++
    if ($0 ~ /[^[:space:]]/) { if (!first) first = n; last = n }
  }
  END {
    if (count == 0) {
      printf "extract-release-notes: no \"## %s\" section in %s\n", \
        tag, FILENAME > "/dev/stderr"
      exit 1
    }
    if (count > 1) {
      printf "extract-release-notes: %d \"## %s\" sections in %s\n", \
        count, tag, FILENAME > "/dev/stderr"
      exit 1
    }
    if (bullets == 0) {
      printf "extract-release-notes: \"## %s\" section has no bullet items\n", \
        tag > "/dev/stderr"
      exit 1
    }
    for (i = first; i <= last; i++) print lines[i]
  }
' "$file"
