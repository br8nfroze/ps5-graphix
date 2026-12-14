#!/usr/bin/env bash
set -e

ROOT="$HOME/llvm18/root"
export LD_LIBRARY_PATH="$ROOT/usr/lib/x86_64-linux-gnu:$ROOT/usr/lib/llvm-18/lib:${LD_LIBRARY_PATH:-}"
export PATH="$ROOT/usr/lib/llvm-18/bin:$ROOT/usr/bin:$PATH"
export PS5_PAYLOAD_SDK="$HOME/ps5sdk/ps5-payload-sdk"
export LLVM_CONFIG="$HOME/llvm18/my-llvm-config"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SRC="$APP_DIR/src/main.c"
TMP_ELF="/tmp/graphix_eboot.elf"
OUT="$APP_DIR/eboot.bin"
MAKE_FSELF="$PS5_PAYLOAD_SDK/samples/install_app/make_fself.py"

AUTHID="0x3800000000000022"
AUTHINFO="00 00 00 00 00 00 00 00 00 00 00 00 00 1C 00 40 00 FF 00 00 00 00 00 80 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 80 00 40 00 40 00 00 00 00 00 00 00 80 00 00 00 00 00 00 00 08 00 40 FF FF 00 00 00 F0 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00"
SDK_VER="0x07590001"

echo "1. Compiling $SRC -> $TMP_ELF..."
"$PS5_PAYLOAD_SDK/bin/prospero-clang" \
  -Wall -Wextra -O2 -pthread \
  -o "$TMP_ELF" "$SRC" \
  -lSceSystemService -lSceUserService -lpthread

echo "2. Patching ELF e_type to ET_SCE_EXEC_ASLR (0xFE10) for PS5 FSELF..."
python3 -c "import struct; p='$TMP_ELF'; b=bytearray(open(p,'rb').read()); struct.pack_into('<H', b, 16, 0xFE10); open(p,'wb').write(b)"

echo "3. Wrapping ELF into PS5 Fake SELF (fself) -> $OUT..."
python3 "$MAKE_FSELF" \
  --ptype fake \
  --paid "$AUTHID" \
  --auth-info "$AUTHINFO" \
  --app-version "$SDK_VER" \
  --fw-version "$SDK_VER" \
  "$TMP_ELF" "$OUT"

chmod 755 "$OUT"
rm -f "$TMP_ELF"

echo "=== FSELF BUILD SUCCESS ==="
ls -lh "$OUT"
python3 -c "d=open('$OUT','rb').read(4); print('Magic bytes:', d.hex(), '(Expected PS5 SELF magic: 4f153d1d)')"
