#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$DIR/.." && pwd)"
SDK_BASE_URL="https://raw.githubusercontent.com/aaronsb/obsbot-camera-control/v1.4.0/sdk/v2.1.0_8"

# Pinned SHA-256 checksums and exact byte sizes for OBSBOT SDK v2.1.0_8
# (from aaronsb/obsbot-camera-control v1.4.0).
SHA_DEV_HPP="cd5436039ff5c5dace75570dd7872ea6f40b8a2c6861a2cb3740695b77e794cc"
SIZE_DEV_HPP=199814
SHA_DEVS_HPP="76c6e77034b0c43c9f1e8573de9051e411818b65151a19690306fdd4e6fdfc5f"
SIZE_DEVS_HPP=10130
SHA_COMM_HPP="3645c1fbf33d09098992087ab6bf5d21ff6ceb754b780768208c2e9e0bab3705"
SIZE_COMM_HPP=3200
SHA_LIBDEV_UPSTREAM="3eef907f5eec5cc4ee3d3df3a89cd736458bf48f815612b6bed879ea62b08c55"
SIZE_LIBDEV_UPSTREAM=26281856

BUILD_TMP_DIR=""
FETCH_TMP=""
cleanup() {
  if [[ -n "$BUILD_TMP_DIR" ]]; then
    rm -rf "$BUILD_TMP_DIR"
  fi
  if [[ -n "$FETCH_TMP" ]]; then
    rm -f "$FETCH_TMP"
  fi
}
trap cleanup EXIT

verify_sha256() {
  local file="$1"
  local expected="$2"
  local actual
  actual="$(sha256sum "$file" | awk '{print $1}')"
  if [[ "$actual" != "$expected" ]]; then
    echo "SHA-256 mismatch for $file:" >&2
    echo "  expected: $expected" >&2
    echo "  actual:   $actual" >&2
    return 1
  fi
}

fetch_verified() {
  local rel_url="$1"
  local dest="$2"
  local expected_sha="$3"
  local max_bytes="$4"

  if [[ -f "$dest" && ! -L "$dest" ]] && verify_sha256 "$dest" "$expected_sha" 2>/dev/null; then
    return 0
  fi

  mkdir -p "$(dirname "$dest")"
  FETCH_TMP="$(mktemp "${dest}.tmp.XXXXXX")"

  echo "Fetching $rel_url..."
  # Enforce exact pinned byte cap during transfer (--max-filesize checks both
  # Content-Length and streamed bytes in curl >= 8.4.0).
  curl --proto '=https' --tlsv1.2 --connect-timeout 15 --max-time 60 --max-redirs 5 --max-filesize "$max_bytes" -fsSL "$SDK_BASE_URL/$rel_url" -o "$FETCH_TMP"
  verify_sha256 "$FETCH_TMP" "$expected_sha"
  chmod 0644 "$FETCH_TMP"
  mv -f "$FETCH_TMP" "$dest"
  FETCH_TMP=""
}

if ! command -v patchelf >/dev/null 2>&1; then
  echo "Error: patchelf is required to strip the upstream RUNPATH from libdev.so.1.0.0." >&2
  echo "Please ensure patchelf is available in PATH before building." >&2
  exit 1
fi

fetch_verified "include/dev/dev.hpp" "$DIR/include/dev/dev.hpp" "$SHA_DEV_HPP" "$SIZE_DEV_HPP"
fetch_verified "include/dev/devs.hpp" "$DIR/include/dev/devs.hpp" "$SHA_DEVS_HPP" "$SIZE_DEVS_HPP"
fetch_verified "include/util/comm.hpp" "$DIR/include/util/comm.hpp" "$SHA_COMM_HPP" "$SIZE_COMM_HPP"

mkdir -p "$ROOT/bin"
LIBDEV_LOCAL="$ROOT/bin/libdev.so.1.0.0"
BUILD_TMP_DIR="$(mktemp -d "$ROOT/bin/.build.tmp.XXXXXX")"

# Always stage libdev.so.1.0.0 freshly inside a private build directory from
# the SHA-256-verified upstream SDK binary (never reuse an existing unverified
# bin/libdev.so.1.0.0 across rebuilds). Link against the freshly verified copy
# and atomically install both outputs into bin/.
TMP_LIB="$BUILD_TMP_DIR/libdev.so.1.0.0"
if [[ -f "/usr/lib/libdev.so.1.0.0" ]] && verify_sha256 "/usr/lib/libdev.so.1.0.0" "$SHA_LIBDEV_UPSTREAM" 2>/dev/null; then
  echo "Staging verified /usr/lib/libdev.so.1.0.0..."
  cp -fL "/usr/lib/libdev.so.1.0.0" "$TMP_LIB"
  verify_sha256 "$TMP_LIB" "$SHA_LIBDEV_UPSTREAM"
else
  fetch_verified "lib/libdev.so.1.0.0" "$TMP_LIB" "$SHA_LIBDEV_UPSTREAM" "$SIZE_LIBDEV_UPSTREAM"
fi

# Strip upstream libdev.so's trailing-colon RUNPATH (which includes CWD in ld.so)
# and fail closed if any RPATH/RUNPATH remains.
patchelf --remove-rpath "$TMP_LIB"
if [[ -n "$(patchelf --print-rpath "$TMP_LIB")" ]]; then
  echo "Error: failed to strip RUNPATH from $TMP_LIB" >&2
  exit 1
fi
chmod 0755 "$TMP_LIB"

TMP_BIN="$BUILD_TMP_DIR/obsbot-ctl"

g++ -std=c++17 -O2 -Wall -Wextra \
  -fPIE -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
  -I"$DIR/include" \
  "$DIR/obsbot-ctl.cpp" \
  "$TMP_LIB" \
  -pie -Wl,-z,relro,-z,now -Wl,-z,noexecstack \
  -Wl,-rpath,'$ORIGIN' \
  -lpthread \
  -o "$TMP_BIN"

mv -f "$TMP_LIB" "$LIBDEV_LOCAL"
mv -f "$TMP_BIN" "$ROOT/bin/obsbot-ctl"

echo "Built $ROOT/bin/obsbot-ctl (linked against self-contained $LIBDEV_LOCAL)"
