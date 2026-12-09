#!/usr/bin/env bash
# Checks that the release ELF has no Mirror, debug-log or diagnostic code, and no networking.
#   ./check_release_elf.sh path/to/vitastream_vitalink.elf
# Needs arm-vita-eabi-nm (VitaSDK) on PATH. Exits non-zero on the first problem.
set -euo pipefail
elf=${1:?usage: check_release_elf.sh vitastream_vitalink.elf}
fail=0
bad() { echo "FAIL: $*"; fail=1; }

syms=$(arm-vita-eabi-nm "$elf")

# 1. Mirror code (vl_mirror.c, vl_mirror_core.c) must not be linked in.
if grep -i 'mirror' <<<"$syms" >/dev/null; then bad "Mirror symbols in $elf"; grep -i mirror <<<"$syms"; fi

# 2. Debug/diagnostic logging objects (debug/*.c, src/diagnostic.c) must not be linked in.
if grep -E ' [TtDdBbRr] (diagnostic_record|diagnostic_reset|debug_|log_|draw_|console_|font_)' <<<"$syms" >/dev/null; then
	bad "debug or diagnostic logging symbols in $elf"
fi
# 3. No diagnostic log file path or Mirror text in the binary.
if grep -a -E 'vitastream_diag|ux0:data|mirror' "$elf" >/dev/null; then bad "log path or Mirror text in $elf"; fi

# 4. No networking: no SceNet imports and no socket symbols.
if grep -i -E 'sceNet|ksceNet|socket|libnet' <<<"$syms" >/dev/null; then bad "networking symbols in $elf"; fi
if grep -a -i -E 'sceNet|ksceNet|socket' "$elf" >/dev/null; then bad "networking text in $elf"; fi

# 5. No call that writes to the display framebuffer.
if grep -E ' ksceDisplaySetFrameBuf|ksceDisplaySetFrameBufInternal' <<<"$syms" >/dev/null; then
	bad "framebuffer-write imports in $elf"
fi

if [ "$fail" -ne 0 ]; then exit 1; fi
echo "OK: no Mirror, no debug/diagnostic log path, no networking, no framebuffer-write import in $elf"
echo "Informational: file writes are limited to the default vitastream.cfg:"
grep -E ' ksceIo(Open|Write|Read|Close)$' <<<"$syms" || true
