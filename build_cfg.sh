#!/bin/sh
# Build GP3RT-Configurador.exe (32-bit Windows, runs on 64-bit too) with clang + lld-link, no SDK,
# and build/cfgserver (Linux, for tests). The configurator page is built in.
set -e
cd "$(dirname "$0")"
OUT=build/win
mkdir -p $OUT/obj $OUT/lib build
python3 -I - <<'P'
d = open('GP3RT-Configurador.html', 'rb').read()
out = ['static const unsigned char g_cfg_html[] = {']
for i in range(0, len(d), 32): out.append(','.join(str(b) for b in d[i:i+32]) + ',')
out.append('0};'); out.append('static const unsigned long g_cfg_html_len = %d;' % len(d))
open('build/cfg_html.h', 'w').write('\n'.join(out) + '\n')
P
R=$(clang -print-resource-dir)
CFLAGS="--target=i686-pc-windows-msvc -O2 -ffreestanding -nostdinc -isystem $R/include -isystem src/win/crt -Isrc -Isrc/win -Ibuild -D_WIN32 -DGP3_WIN -fno-stack-protector -Wall -Wno-unused-parameter -fms-extensions"
clang $CFLAGS -c src/cfgserver.c -o $OUT/obj/cfgserver.obj
clang $CFLAGS -c src/win/win_crt.c -o $OUT/obj/cfg_crt.obj
llvm-rc-18 /l 0x416 /fo $OUT/obj/cfg.res src/win/cfg.rc
for d in src/win/defs/kernel32.def src/win/defs/user32.def src/win/defs/msvcrt.def src/win/defs_cfg/*.def; do llvm-dlltool-18 -m i386 -k -d $d -l $OUT/lib/cfg_$(basename $d .def).lib; done
lld-link-18 /nologo /machine:x86 /subsystem:windows /safeseh:no /nodefaultlib /entry:start /out:$OUT/GP3RT-Configurador.exe \
    $OUT/obj/cfgserver.obj $OUT/obj/cfg_crt.obj $OUT/obj/cfg.res $OUT/lib/cfg_*.lib
echo "built $OUT/GP3RT-Configurador.exe"
cc -O2 -Wall -Ibuild -o build/cfgserver src/cfgserver.c
echo "built build/cfgserver"
