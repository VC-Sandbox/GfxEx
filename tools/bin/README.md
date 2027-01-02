# Ready-made test programs

The programs from `tools/` and `d3d9/tools/`, already built, for people without a compiler. 32-bit, for Windows 98 and later; nothing is installed, no registry entries. To get one file: click on it, then "Download raw file". To get all: "Code",
"Download ZIP" on the front page.

**Start with `GLCAPS.EXE`.** It only looks and writes what your OpenGL and Direct3D drivers offer into `GLCAPS.TXT`, beside itself. Please add that file to a [report](../../CONTRIBUTING.md).

> The programs marked **(!)** provoke errors of a driver or load the card heavily. They can freeze the computer. Save everything first.

Run the others from an MS-DOS prompt. `out.txt` is the file for the result; full details are in the comment at the top of each source file.

| Program | What it finds out | Start it with |
|---|---|---|
| `GLCAPS.EXE` | what the OpenGL and Direct3D drivers offer | - |
| `D3D9CAPS.EXE` | what Direct3D 9 offers, and whether a device can be made | `out.txt` |
| `GLPFSPEED.EXE` | which pixel formats the card really draws itself | `out.txt` |
| `GLBENCH.EXE` | drawing video: card against processor | `640 360 854 480 30 10` |
| `GLREAD.EXE` | is what is read back what was just drawn? | `out.txt` |
| `GLMAXLVL.EXE` | do texture detail limits make the driver draw with the processor? | `out.txt` |
| `GLCOVER.EXE` | what a window on top costs | `out.txt` |
| `GLBACK.EXE`, `GLBACK2.EXE` | do copied textures come back whole? | `out.txt` |
| `RSZT.EXE` | does the driver notice a new window size? | `out.txt` |
| `GLMANYW.EXE` **(!)** | how many windows can the driver handle? | `out.txt` |
| `GLKILL.EXE` **(!)** | does video memory come back when a program is ended hard? | `out.txt` |
| `GLRESIZE.EXE` **(!)** | does the driver hang when a window changes size while pictures are copied? | `out.txt 16` |
| `GLRDFMT.EXE` | how long does a picture take from the window into a texture, in each way? | `out.txt` |
| `GLFILL.EXE` **(!)** | more textures than the card can hold: does the driver keep up? | `out.txt 35 60` |
| `GLSTRESS.EXE` **(!)** | long load, like a 3D game | `600 out.txt` |
| `NPOTTEST.EXE`, `NPOT2TEST.EXE`, `NPOTPAIR.EXE`, `NPOTMAT.EXE` | Direct3D 9: textures whose sizes are no power of two (pixel shader 1.4) | `out.txt` |

**Tests of the layers themselves,** for work on the code: `FBOTEST.EXE`, `DIRTEST.EXE`, `GLSLTEST.EXE`, `CLRTEST.EXE`, `AREATEST.EXE`. How to start them:
[HOW-IT-WORKS, section 11](../../docs/HOW-IT-WORKS.md#11-building-and-testing). `PS14TEST.EXE`, `YUVTEST.EXE`, `MASKTEST.EXE`, `TILETEST.EXE`, `EDGETEST.EXE` and `SHDIS.EXE` also need shaders taken out of your own copy of Mypal 78 with
`d3d9/tools/extract_shaders.py`; those are not in this repository.

The sources are the truth: `./build.sh` makes the same programs. Whoever changes a source, please renew the program here (`i686-w64-mingw32-strip` makes it small).
