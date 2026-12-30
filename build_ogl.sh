#!/bin/bash
# only the OpenGL layer (the lines of build.sh, for quick work on it)
cd "$(dirname "$0")"; mkdir -p build; python3 opengl/gen_oglfwd.py opengl/opengl32_exports.txt >/dev/null
i686-w64-mingw32-gcc -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -shared -nostartfiles -Wl,-e,_DllMain@12 -Wl,--kill-at -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--disable-dynamicbase -Wl,--disable-nxcompat -Wl,--enable-reloc-section -static-libgcc -Wno-attributes -o build/gfxogl.dll opengl/gfxogl.c opengl/ogl_thunks.S opengl/gfxogl.def -luser32 -lgdi32 -lkernel32
i686-w64-mingw32-gcc -O2 -march=i586 -Wall -Wno-format -Wno-misleading-indentation -mwindows -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--disable-dynamicbase -Wl,--disable-nxcompat -o build/GFXRUN.EXE opengl/gfxrun.c -lole32 -luuid -lcomdlg32 -lshell32 && i686-w64-mingw32-strip build/GFXRUN.EXE
