#!/usr/bin/env bash
set -e

ROOT="$HOME/llvm18/root"
export LD_LIBRARY_PATH="$ROOT/usr/lib/x86_64-linux-gnu:$ROOT/usr/lib/llvm-18/lib:${LD_LIBRARY_PATH:-}"
export PATH="$ROOT/usr/lib/llvm-18/bin:/usr/bin:/bin"

OO="$HOME/openorbis/OpenOrbis/PS4Toolchain"
export OO_PS4_TOOLCHAIN="$OO"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SRC="$APP_DIR/src/main_oo.c"
OBJ="/tmp/graphix_oo.o"
ELF="/tmp/graphix_oo.elf"
OELF="/tmp/graphix_oo.oelf"
OUT="$APP_DIR/eboot.bin"

echo "1. Compiling $SRC with OpenOrbis target x86_64-pc-freebsd12-elf..."
clang \
  --target=x86_64-pc-freebsd12-elf \
  -fPIC -funwind-tables -O2 -Wall -Wextra \
  -c -isysroot "$OO" -isystem "$OO/include" \
  -o "$OBJ" "$SRC"

echo "2. Linking PIE ELF with OpenOrbis link.x & crt1.o..."
ld.lld "$OBJ" \
  -o "$ELF" \
  -m elf_x86_64 -pie \
  --script "$OO/link.x" \
  --eh-frame-hdr \
  -L"$OO/lib" \
  -lc -lkernel -lSceSystemService -lSceUserService \
  "$OO/lib/crt1.o"

echo "3. Creating signed FSELF eboot.bin with OpenOrbis create-fself..."
"$OO/bin/linux/create-fself" \
  -in="$ELF" \
  -out="$OELF" \
  --eboot "$OUT" \
  --paid 0x3800000000000011

echo "4. Bundling OpenOrbis sce_module/libc.prx & libSceFios2.prx..."
mkdir -p "$APP_DIR/sce_module"
cp -f "$OO/samples/hello_world/sce_module/libc.prx" "$APP_DIR/sce_module/libc.prx"
cp -f "$OO/samples/hello_world/sce_module/libSceFios2.prx" "$APP_DIR/sce_module/libSceFios2.prx"

rm -f "$OBJ" "$ELF" "$OELF"

echo "=== OPENORBIS EBOOT BUILD SUCCESS ==="
ls -lh "$OUT" "$APP_DIR/sce_module/libc.prx" "$APP_DIR/sce_module/libSceFios2.prx"
python3 -c "d=open('$OUT','rb').read(4); print('SELF magic:', d.hex())"
"$OO/bin/linux/readoelf" -h "$OUT" 2>/dev/null | head -n 30 || true
