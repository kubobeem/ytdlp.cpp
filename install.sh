#!/bin/sh
# ytdlp.cpp installer
#
#   curl -fsSL https://raw.githubusercontent.com/kubobeem/ytdlp.cpp/main/install.sh | sh
#
# Linux (x86_64 / arm64): downloads the latest release tarball,
# verifies it against the release SHA256SUMS, and installs the
# binary into ~/.local/bin (override with INSTALL_DIR).
#
# Termux: the release binaries are glibc builds and do not run on
# Android's bionic libc, so this builds from source instead and
# installs into $PREFIX/bin.
set -eu

REPO="kubobeem/ytdlp.cpp"
BIN="ytdlp-cpp"

say() { printf '%s\n' "$*"; }
die() { printf 'install.sh: %s\n' "$*" >&2; exit 1; }

download() { # url dest
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL "$1" -o "$2"
    elif command -v wget >/dev/null 2>&1; then
        wget -q "$1" -O "$2"
    else
        die "need curl or wget to download"
    fi
}

fetch_stdout() { # url
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL "$1"
    elif command -v wget >/dev/null 2>&1; then
        wget -q "$1" -O -
    else
        die "need curl or wget to download"
    fi
}

sha256_of() { # file
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$1" | cut -d' ' -f1
    else
        die "need sha256sum or shasum to verify the download"
    fi
}

is_termux() {
    case "${PREFIX:-}" in
        *com.termux*) return 0 ;;
    esac
    [ "$(uname -o 2>/dev/null || true)" = "Android" ]
}

install_termux() {
    say "Termux detected: building from source (release binaries are glibc builds)."
    pkg install -y clang cmake openssl libcurl ffmpeg git
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT INT TERM
    git clone --depth 1 "https://github.com/$REPO.git" "$tmp/src"
    # -w: the ported extractor files emit a wall of harmless
    # unused-parameter/function warnings; keep install output readable.
    cmake -S "$tmp/src" -B "$tmp/build" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_FLAGS=-w
    cmake --build "$tmp/build" -j"$(nproc 2>/dev/null || echo 4)" --target "$BIN"
    dest="${INSTALL_DIR:-$PREFIX/bin}"
    mkdir -p "$dest"
    cp "$tmp/build/$BIN" "$dest/$BIN"
    chmod +x "$dest/$BIN"
    say "Installed: $dest/$BIN"
    "$dest/$BIN" --version
}

install_linux() {
    case "$(uname -m)" in
        x86_64|amd64)  arch="linux-x86_64" ;;
        aarch64|arm64) arch="linux-arm64" ;;
        *) die "unsupported architecture: $(uname -m) (build from source instead, see README)" ;;
    esac

    # Resolve the latest release tag from the redirect, no API token
    # or JSON parser needed.
    latest="$(fetch_stdout "https://github.com/$REPO/releases/latest" \
        | sed -n 's|.*releases/tag/\(v[0-9][^"<>]*\).*|\1|p' | head -n 1)"
    [ -n "$latest" ] || die "could not determine the latest release"
    asset="$BIN-$latest-$arch.tar.gz"
    base="https://github.com/$REPO/releases/download/$latest"
    say "Latest release: $latest ($arch)"

    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT INT TERM
    download "$base/$asset" "$tmp/$asset" \
        || die "download failed: $base/$asset (this architecture may not be in $latest yet)"
    download "$base/SHA256SUMS" "$tmp/SHA256SUMS" \
        || die "download failed: $base/SHA256SUMS"

    expected="$(awk -v f="$asset" '$2 == f {print $1}' "$tmp/SHA256SUMS")"
    [ -n "$expected" ] || die "$asset is not listed in SHA256SUMS"
    actual="$(sha256_of "$tmp/$asset")"
    [ "$actual" = "$expected" ] \
        || die "sha256 mismatch for $asset (expected $expected, got $actual)"
    say "sha256 verified."

    tar -xzf "$tmp/$asset" -C "$tmp"
    [ -f "$tmp/$BIN" ] || die "$asset did not contain $BIN"
    dest="${INSTALL_DIR:-$HOME/.local/bin}"
    mkdir -p "$dest"
    cp "$tmp/$BIN" "$dest/$BIN"
    chmod +x "$dest/$BIN"
    say "Installed: $dest/$BIN"
    "$dest/$BIN" --version

    case ":$PATH:" in
        *":$dest:"*) ;;
        *) say "Note: $dest is not on your PATH. Add it with:"
           say "  export PATH=\"$dest:\$PATH\"" ;;
    esac
    if ! command -v ffmpeg >/dev/null 2>&1; then
        say "Note: ffmpeg not found. Merging separate audio/video formats needs it."
    fi
}

if is_termux; then
    install_termux
else
    [ "$(uname -s)" = "Linux" ] \
        || die "unsupported OS: $(uname -s) (on Windows use install.ps1, see README)"
    install_linux
fi
