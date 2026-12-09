#!/usr/bin/env bash
# Builds the v2.3-vl3 release plugin: the default Vita Link build only.
# No Mirror (VITALINK_MIRROR), no diagnostic or debug logging. Needs VitaSDK on PATH.
#
#   ./release_build.sh [output-dir]      (default: builds/release)
#
# Writes vitastream_vitalink.skprx, its .elf (for symbol checks), vitastream.cfg
# and SHA256SUMS. Build twice and compare SHA256SUMS to check reproducibility.
set -euo pipefail

cd "$(dirname "$0")"
out=${1:-builds/release}
mkdir -p "$out"
out=$(cd "$out" && pwd)

# Remove objects from any earlier variant so no stray Mirror/debug object is linked in.
make clean DEBUG=1 DIAGNOSTIC=1 VITALINK_MIRROR=1 >/dev/null
make vitastream.elf vitastream.skprx VIDEO_KERNEL_POOL=1

cp vitastream.skprx "$out/vitastream_vitalink.skprx"
cp vitastream.elf "$out/vitastream_vitalink.elf"
cp vitastream.cfg "$out/vitastream.cfg"
make clean DEBUG=1 DIAGNOSTIC=1 VITALINK_MIRROR=1 >/dev/null

# The .elf is only for local symbol checks and is not released, so it is not in SHA256SUMS.
(cd "$out" && sha256sum vitastream_vitalink.skprx vitastream.cfg > SHA256SUMS && cat SHA256SUMS)
