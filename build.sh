#!/bin/sh
# Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only
# build.sh: the measurement tools (MinGW-w64 i686 cross compiler). Output in build/.
set -e
CC=${CC:-i686-w64-mingw32-gcc}
mkdir -p build
$CC -O2 -march=i586 -Wall -Wno-format -Wno-cast-function-type -o build/GLCAPS.EXE tools/glcaps.c -lopengl32 -lgdi32 -luser32
$CC -O2 -march=i586 -Wall -Wno-format -o build/D3D9CAPS.EXE tools/d3d9caps.c -luser32
$CC -O3 -march=pentium-m -mfpmath=sse -Wall -Wno-format -Wno-cast-function-type -o build/GLBENCH.EXE tools/glbench.c -lopengl32 -lgdi32 -luser32
# Direct3D 9 layer (d3d9/): forwarders generated from MinGW's d3d9.h
H=$(echo '#include <d3d9.h>' | $CC -x c -E -M - | tr ' \\' '\n\n' | grep -m1 '/d3d9.h$')
python3 d3d9/gen_fwd.py "$H" > d3d9/d3d9_fwd.h
# ps_1_4 translations assembled here (checked against D3DX's own output in d3d9/tools/ps14_d3dx_ref.txt, when present)
REF=d3d9/tools/ps14_d3dx_ref.txt; [ -f $REF ] || REF=
python3 d3d9/gen_ps14.py d3d9/gecko_ps14.h $REF > d3d9/gecko_ps14_bin.tmp && mv d3d9/gecko_ps14_bin.tmp d3d9/gecko_ps14_bin.h
$CC -O2 -march=i586 -Wall -Wno-format -Wno-cast-function-type -shared -nostartfiles -Wl,-e,_DllMain@12 \
    -Wl,--kill-at -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--disable-dynamicbase -Wl,--disable-nxcompat \
    -Wl,--enable-reloc-section -static-libgcc -o build/gfxd3d9.dll d3d9/gfxd3d9.c d3d9/gfxd3d9.def -luuid -luser32 -ladvapi32 -lkernel32
for t in glmaxlvl glpfspeed glstress; do
    $CC -O2 -march=i586 -Wall -Wno-format -Wl,--subsystem,windows:4.0 -o build/$(echo $t | tr a-z A-Z).EXE tools/$t.c -lopengl32 -lgdi32 -luser32
done
# OpenGL layer (opengl/): stage 1 = observe (forward everything, log what a program asks for)
python3 opengl/gen_oglfwd.py opengl/opengl32_exports.txt
$CC -O2 -march=i586 -Wall -Wno-format -shared -nostartfiles -Wl,-e,_DllMain@12 \
    -Wl,--kill-at -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--disable-dynamicbase -Wl,--disable-nxcompat \
    -Wl,--enable-reloc-section -static-libgcc -Wno-attributes -o build/gfxogl.dll opengl/gfxogl.c opengl/ogl_thunks.S opengl/gfxogl.def -luser32 -lgdi32 -lkernel32
i686-w64-mingw32-windres -I d3d9 d3d9/gfxsetup.rc -O coff -o build/gfxsetup_res.o   # requireAdministrator on Vista+
$CC -O2 -march=i586 -Wall -Wno-format -mwindows -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -o build/GFXSETUP.EXE d3d9/gfxsetup.c build/gfxsetup_res.o -lcomdlg32 -luser32 -ladvapi32
$CC -O2 -march=i586 -Wall -Wno-format -mwindows -o build/ASMDUMP.EXE d3d9/tools/asmdump.c
$CC -O2 -march=i586 -Wall -o build/SHDIS.EXE d3d9/tools/shdis.c
$CC -O2 -march=i586 -Wall -Wno-format -o build/PS14TEST.EXE d3d9/tools/ps14test.c -luser32
$CC -O2 -march=i586 -Wall -Wno-format -o build/YUVTEST.EXE d3d9/tools/yuvtest.c -luser32
$CC -O2 -march=i586 -Wall -Wno-format -o build/MASKTEST.EXE d3d9/tools/masktest.c -luser32
$CC -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -o build/TILETEST.EXE d3d9/tools/tiletest.c -luser32
$CC -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -o build/EDGETEST.EXE d3d9/tools/edgetest.c -luser32
for t in npottest npot2test npotpair npotmat; do
    $CC -O2 -march=i586 -Wall -Wno-format -o build/$(echo $t | tr a-z A-Z).EXE d3d9/tools/$t.c -luser32 -ld3d9
done
$CC -O2 -march=i586 -Wall -Wno-format -Wno-cast-function-type -mwindows -o build/FBOTEST.EXE tools/fbotest.c -lgdi32 -luser32
$CC -O2 -march=i586 -Wall -Wno-format -Wno-cast-function-type -Wno-misleading-indentation -mwindows -o build/DIRTEST.EXE tools/dirtest.c -lgdi32 -luser32
$CC -O2 -march=i586 -Wall -Wno-format -Wno-cast-function-type -mwindows -o build/GLSLTEST.EXE tools/glsltest.c -lgdi32 -luser32
$CC -O2 -march=i586 -Wall -Wno-format -mwindows -o build/GLKILL.EXE tools/glkill.c -lopengl32 -lgdi32
$CC -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -mwindows -o build/GLCOVER.EXE tools/glcover.c -lopengl32 -lgdi32
$CC -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -mwindows -o build/GLMANYW.EXE tools/glmanyw.c -lopengl32 -lgdi32
$CC -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -mwindows -o build/GLREAD.EXE tools/glread.c -lopengl32 -lgdi32
for t in clrtest areatest; do
    $CC -O2 -march=i586 -Wall -Wno-format -Wno-cast-function-type -Wno-misleading-indentation -mwindows -o build/$(echo $t | tr a-z A-Z).EXE tools/$t.c -lgdi32 -luser32
done
for t in glresize glback glback2 rszt glfill glrdfmt; do       # they show errors of a driver and can stop the computer: save everything first
    $CC -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -mwindows -o build/$(echo $t | tr a-z A-Z).EXE tools/$t.c -lopengl32 -lgdi32 -luser32
done
echo "build/GLCAPS.EXE build/D3D9CAPS.EXE build/GLBENCH.EXE build/gfxd3d9.dll build/SHDIS.EXE"
