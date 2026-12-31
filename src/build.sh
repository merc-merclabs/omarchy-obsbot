#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$DIR/.." && pwd)"
SDK_BASE_URL="https://raw.githubusercontent.com/aaronsb/obsbot-camera-control/v1.4.0/sdk/v2.1.0_8"

# Pinned SHA-256 checksums for OBSBOT SDK v2.1.0_8 (from aaronsb/obsbot-camera-control v1.4.0).
SHA_DEV_HPP="cd5436039ff5c5dace75570dd7872ea6f40b8a2c6861a2cb3740695b77e794cc"
SHA_DEVS_HPP="76c6e77034b0c43c9f1e8573de9051e411818b65151a19690306fdd4e6fdfc5f"
SHA_COMM_HPP="3645c1fbf33d09098992087ab6bf5d21ff6ceb754b780768208c2e9e0bab3705"
SHA_LIBDEV_UPSTREAM="3eef907f5eec5cc4ee3d3df3a89cd736458bf48f815612b6bed879ea62b08c55"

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
  local tmp

  if [[ -f "$dest" ]] && verify_sha256 "$dest" "$expected_sha" 2>/dev/null; then
    return 0
  fi

  mkdir -p "$(dirname "$dest")"
  tmp="$(mktemp "${dest}.tmp.XXXXXX")"
  trap 'rm -f "$tmp"' RETURN

  echo "Fetching $rel_url..."
  curl --proto '=https' --tlsv1.2 --connect-timeout 15 --max-time 60 -fsSL "$SDK_BASE_URL/$rel_url" -o "$tmp"
  verify_sha256 "$tmp" "$expected_sha"
  chmod 0644 "$tmp"
  mv -f "$tmp" "$dest"
  trap - RETURN
}

if ! command -v patchelf >/dev/null 2>&1; then
  echo "Error: patchelf is required to strip the upstream RUNPATH from libdev.so.1.0.0." >&2
  echo "Please ensure patchelf is available in PATH before building." >&2
  exit 1
fi

fetch_verified "include/dev/dev.hpp" "$DIR/include/dev/dev.hpp" "$SHA_DEV_HPP"
fetch_verified "include/dev/devs.hpp" "$DIR/include/dev/devs.hpp" "$SHA_DEVS_HPP"
fetch_verified "include/util/comm.hpp" "$DIR/include/util/comm.hpp" "$SHA_COMM_HPP"

mkdir -p "$ROOT/bin"
LIBDEV_LOCAL="$ROOT/bin/libdev.so.1.0.0"

# Stage libdev.so.1.0.0 as a regular file beside obsbot-ctl (no symlinks inside
# the plugin directory, so `omarchy plugin validate` passes and uninstalling
# `obsbot-camera-control` never breaks the plugin). Always verify SHA-256
# against the pinned upstream SDK binary before stripping its RUNPATH.
need_stage_libdev=0
if [[ ! -f "$LIBDEV_LOCAL" ]]; then
  need_stage_libdev=1
elif [[ -n "$(patchelf --print-rpath "$LIBDEV_LOCAL" 2>/dev/null || true)" ]]; then
  need_stage_libdev=1
fi

if [[ "$need_stage_libdev" -eq 1 ]]; then
  TMP_LIB="$(mktemp "$ROOT/bin/libdev.so.1.0.0.tmp.XXXXXX")"
  trap 'rm -f "$TMP_LIB"' EXIT
  if [[ -f "/usr/lib/libdev.so.1.0.0" ]] && verify_sha256 "/usr/lib/libdev.so.1.0.0" "$SHA_LIBDEV_UPSTREAM" 2>/dev/null; then
    echo "Staging verified /usr/lib/libdev.so.1.0.0..."
    cp -fL "/usr/lib/libdev.so.1.0.0" "$TMP_LIB"
  else
    fetch_verified "lib/libdev.so.1.0.0" "$TMP_LIB" "$SHA_LIBDEV_UPSTREAM"
  fi
  # Strip upstream libdev.so's trailing-colon RUNPATH (which includes CWD in ld.so).
  patchelf --remove-rpath "$TMP_LIB"
  chmod 0755 "$TMP_LIB"
  mv -f "$TMP_LIB" "$LIBDEV_LOCAL"
  trap - EXIT
fi

TMP_BIN="$ROOT/bin/obsbot-ctl.tmp.$$"
trap 'rm -f "$TMP_BIN"' EXIT

g++ -std=c++17 -O2 -Wall -Wextra \
  -fPIE -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
  -I"$DIR/include" \
  "$DIR/obsbot-ctl.cpp" \
  "$LIBDEV_LOCAL" \
  -pie -Wl,-z,relro,-z,now -Wl,-z,noexecstack \
  -Wl,-rpath,'$ORIGIN' \
  -lpthread \
  -o "$TMP_BIN"

mv -f "$TMP_BIN" "$ROOT/bin/obsbot-ctl"
trap - EXIT

echo "Built $ROOT/bin/obsbot-ctl (linked against self-contained $LIBDEV_LOCAL)"
