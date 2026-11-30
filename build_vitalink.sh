#!/usr/bin/env bash
# Builds the Vita Link fork variants (same flags as upstream gen_builds.sh).
set -euo pipefail
out=${1:-../vitalink-fork-out}
mkdir -p "$out"; out=$(cd "$out" && pwd)
v() { local name=$1; shift
	make clean DEBUG=1 DIAGNOSTIC=1 >/dev/null
	make vitastream.elf vitastream.skprx VIDEO_KERNEL_POOL=1 "$@"
	cp vitastream.skprx "$out/$name.skprx"; cp vitastream.elf "$out/$name.elf"; }
v vitastream_vitalink
v vitastream_vitalink_diagnostic DIAGNOSTIC=1
v vitastream_vitalink_bulk VITALINK_INPUT_BULK=1
v vitastream_vitalink_bulk_diagnostic VITALINK_INPUT_BULK=1 DIAGNOSTIC=1
cp vitastream.cfg "$out/vitastream.cfg"
make clean DEBUG=1 DIAGNOSTIC=1 >/dev/null
(cd "$out" && sha256sum *.skprx > SHA256SUMS)
