#!/bin/sh
# build.sh: the measurement tools (MinGW-w64 i686 cross compiler). Output in build/.
set -e
CC=${CC:-i686-w64-mingw32-gcc}
mkdir -p build
$CC -O2 -march=i586 -Wall -Wno-format -Wno-cast-function-type -o build/GLCAPS.EXE tools/glcaps.c -lopengl32 -lgdi32 -luser32
$CC -O2 -march=i586 -Wall -Wno-format -o build/D3D9CAPS.EXE tools/d3d9caps.c -luser32
$CC -O3 -march=pentium-m -mfpmath=sse -Wall -Wno-format -Wno-cast-function-type -o build/GLBENCH.EXE tools/glbench.c -lopengl32 -lgdi32 -luser32
echo "build/GLCAPS.EXE build/D3D9CAPS.EXE build/GLBENCH.EXE"
