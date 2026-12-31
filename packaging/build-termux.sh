#!/bin/sh
# Cross-build ytdlp-cpp for Termux (aarch64, Android bionic) with the
# Android NDK. The glibc Linux release binaries do not run on Termux,
# and building on the phone itself is painfully slow, so CI builds
# this and install.sh just downloads it.
#
# OpenSSL (the only link-time dependency) is built static for
# android-arm64 and linked in; libcurl and sqlite3 are dlopen'ed at
# runtime from Termux's own packages, hence the RUNPATH into
# $PREFIX/lib. ffmpeg likewise comes from Termux at runtime.
#
# Expects: ANDROID_NDK_HOME (or ANDROID_NDK_LATEST_HOME / _ROOT),
# cmake, curl, perl. Run from the repo root; leaves the binary at
# build-termux/ytdlp-cpp. Set OPENSSL_PREFIX to a cached static
# OpenSSL install to skip rebuilding it.
set -eu

NDK="${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}}"
[ -n "$NDK" ] && [ -d "$NDK" ] || { echo "Android NDK not found" >&2; exit 1; }
echo "NDK: $NDK"

OPENSSL_VERSION="3.5.0"
OPENSSL_PREFIX="${OPENSSL_PREFIX:-$PWD/.openssl-android-arm64}"

if [ ! -f "$OPENSSL_PREFIX/lib/libcrypto.a" ]; then
    echo "Building static OpenSSL $OPENSSL_VERSION for android-arm64..."
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT INT TERM
    curl -fsSL "https://github.com/openssl/openssl/releases/download/openssl-$OPENSSL_VERSION/openssl-$OPENSSL_VERSION.tar.gz" \
        -o "$tmp/openssl.tar.gz"
    tar -xzf "$tmp/openssl.tar.gz" -C "$tmp"
    cd "$tmp/openssl-$OPENSSL_VERSION"
    export ANDROID_NDK_ROOT="$NDK"
    PATH="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH"
    # no-comp: host-detected compression would otherwise leak into
    # the static link line as -lzstd, which does not exist for
    # Android. We only need libcrypto primitives.
    ./Configure android-arm64 -D__ANDROID_API__=24 \
        no-shared no-tests no-apps \
        no-comp no-zlib no-brotli no-zstd \
        --prefix="$OPENSSL_PREFIX" --openssldir="$OPENSSL_PREFIX/ssl"
    # Full build, not build_libs: install_sw after build_libs alone
    # installs neither the headers nor libcrypto.a.
    make -j"$(nproc)"
    make install_sw
    [ -f "$OPENSSL_PREFIX/lib/libcrypto.a" ] \
        && [ -f "$OPENSSL_PREFIX/include/openssl/evp.h" ] \
        || { echo "OpenSSL install incomplete under $OPENSSL_PREFIX" >&2; exit 1; }
    cd - >/dev/null
    rm -rf "$tmp"
    trap - EXIT INT TERM
fi

# The installed pkgconfig/cmake metadata lists
# -l:libjitterentropy.a (detected on the build host) in the
# static link line; that library does not exist for Android
# and libcrypto does not need it for our primitives. Runs
# unconditionally so a cached prefix gets cleaned too.
grep -rl 'jitterentropy' "$OPENSSL_PREFIX/lib/pkgconfig" \
    "$OPENSSL_PREFIX/lib/cmake" 2>/dev/null | while read -r f; do
    sed -i 's/-l:libjitterentropy\.a//g; s/-ljitterentropy//g; s/-lzstd//g' "$f"
done
# Keep FindOpenSSL's pkg-config probe inside our prefix: the build
# host's libcrypto.pc lists host-only static deps
# (-l:libjitterentropy.a, -lzstd) that do not exist for Android.
export PKG_CONFIG_LIBDIR="$OPENSSL_PREFIX/lib/pkgconfig"
export PKG_CONFIG_PATH="$OPENSSL_PREFIX/lib/pkgconfig"

cmake -S . -B build-termux \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-24 \
    -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS=-w \
    -DOPENSSL_ROOT_DIR="$OPENSSL_PREFIX" \
    -DOPENSSL_INCLUDE_DIR="$OPENSSL_PREFIX/include" \
    -DOPENSSL_CRYPTO_LIBRARY="$OPENSSL_PREFIX/lib/libcrypto.a" \
    -DOPENSSL_SSL_LIBRARY="$OPENSSL_PREFIX/lib/libssl.a" \
    -DOPENSSL_USE_STATIC_LIBS=TRUE \
    -DCMAKE_BUILD_RPATH=/data/data/com.termux/files/usr/lib \
    -DCMAKE_INSTALL_RPATH=/data/data/com.termux/files/usr/lib
cmake --build build-termux -j"$(nproc)" --target ytdlp-cpp

file build-termux/ytdlp-cpp
# The binary must need nothing beyond bionic system libraries;
# anything else means a host library leaked into the link.
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf" -d build-termux/ytdlp-cpp \
    | grep -E 'NEEDED|RUNPATH|RPATH' || true
