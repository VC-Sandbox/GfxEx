# Contributing to GfxEx

**You are welcome here, above all with other hardware.** GfxEx has been tested on one single graphics card. Every report from another card, another driver, another processor or another Windows version tells something
nobody knows yet, also when the answer is "it does not work". You do not have to be a programmer for that.

- [Report how it runs on your hardware](#1-report-how-it-runs-on-your-hardware) (no programming)
- [Which hardware would help most](#2-which-hardware-would-help-most)
- [Add support for a card or a program](#3-add-support-for-a-card-or-a-program) (programming)
- [Working with an LLM](#4-working-with-an-llm) (Claude, ChatGPT or another one, if you like)
- [Rules](#5-rules)

> **Before you test:** old drivers have errors that can freeze the whole computer. Use a computer without important data on it, or save everything first.

## 1 Report how it runs on your hardware

1. **Try it** with the program it is made for ([README, Install](README.md#install)). If you have no such program, step 2 alone is already useful.
2. **Run `GLCAPS.EXE`.** It only looks: it writes what your OpenGL and Direct3D drivers offer into `GLCAPS.TXT`. You find it, ready to run, in [tools/bin](tools/bin/).
3. **Open an [issue](https://github.com/VC-Sandbox/GfxEx/issues/new/choose)** with "Report from a graphics card" and fill in what you know:
   - graphics card with its memory, driver version, Windows version, processor;
   - program and version, and the version of GfxEx;
   - what you did, what you saw, and what you expected. A photo of the screen is fine;
   - does the same happen **without** GfxEx? That is the most useful single test;
   - the log (`GFXEX_OGL.LOG` or `GFXEX_D3D9.LOG`, beside the DLL) and `GLCAPS.TXT`.

**Look into the log before you publish it.** It contains the path of the program, which may contain your name.

"Works" is a report too. Please say then for how long you used it and with what.

## 2 Which hardware would help most

| Hardware | What is expected today | What is needed |
|---|---|---|
| **ATI Radeon 8500, 9000, 9100, 9200, 9250**, also with 64 or 128 MB | should work like the tested Mobility Radeon 9000 | reports: does it, and do the driver errors appear with your driver version? |
| **NVIDIA GeForce 3, GeForce 4 Ti** | Direct3D: everything passed on unchanged. OpenGL: pages may work, video in wrong colours (one of three planes is drawn) | video with `NV_register_combiners`; ps_1_1 / ps_1_3 has less room than the ps_1_4 the Direct3D translations use |
| **Cards without pixel shaders** (Radeon 7000 / 7500, GeForce 2, GeForce 4 MX, Intel, Matrox, S3, SiS) | as above | first of all `GLCAPS.TXT`: how many texture units, which texture environment modes? Video would need several passes |
| **Newer cards with GLSL but below OpenGL 3.2** (Radeon 9500 and up, GeForce FX, 6, 7) | the OpenGL 3.2 part switches itself off | try `GFXEX_GL32=2`, which forces it; perhaps their shaders could then be used directly |
| **Other systems**: Windows ME, 2000, XP | Direct3D layer: should work. OpenGL layer for Chromium: needs a host that loads it, which only KernelEx-NG does today | reports; ideas for a host |
| **Processors without SSE2**, slow ones, AMD ones | the DLLs are built for i586 | does it start, how fast is it? |

## 3 Add support for a card or a program

Read [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md) first; it explains the whole technique and says which file does what. For a bigger change please open an issue before you start, so that nobody does the same work twice.

### Building

On Linux (or WSL, or MSYS2) with MinGW-w64 for i686 and Python 3. On Debian or Ubuntu:

```
sudo apt install gcc-mingw-w64-i686 python3 git
git clone https://github.com/VC-Sandbox/GfxEx && cd GfxEx
./build.sh
```

Everything lands in `build/`: both layers, the setup programs and all test programs.

### Where a new card touches the code

| What | Where |
|---|---|
| Which OpenGL extensions are used | `procs()` in `opengl/ogl_gl32.c`. `x_usefs` says whether ATI_fragment_shader is there |
| **Video colours** | `yuvshader()` in the same file, and the place in `draw()` that calls it. A version for another card gets the same input: three textures, the colour matrix `x_yuv` and perhaps a mask |
| Going round driver errors | places with `win9x()`. **They were found with ATI's driver, but most of them are used with every driver on Windows 98.** With another maker's driver some may be needless or harmful; that has to be tested one by one |
| Which cards the Direct3D layer translates for | `ps14_class()` in `d3d9/gfxd3d9.c` |
| The Direct3D shader translations | `d3d9/gecko_ps14.h`, checked by `d3d9/tools/ps14test.c` |

Ask the driver what it can do (extension, caps); do not go by the name of the card.

### Finding out whether a driver has an error

The programs of [section 8 of the description](docs/HOW-IT-WORKS.md#8-errors-of-atis-windows-98-driver) show each known error without GfxEx: `GLRESIZE.EXE`, `GLBACK.EXE`, `GLMANYW.EXE` and so on, ready to run in [tools/bin](tools/bin/). Usually the first argument is the file for the result, the
comment at the top of the source says the rest. If a driver does something strange, the best contribution is a small program like these that shows it alone.

### Before a pull request

1. Run the layer's own tests ([section 11](docs/HOW-IT-WORKS.md#11-building-and-testing)); they also run under Wine. Add a check for what you changed.
2. Test on the real card, with the real program. Wine and virtual machines do not have the errors of old drivers.
3. Say in the pull request: card, driver, Windows, what you tested, for how long, what you did **not** test, and the speed before and after.
4. One subject per pull request.

## 4 Working with an LLM

You may use an LLM (a large language model such as Claude, ChatGPT, Gemini or a local one) to understand the code, to write it, or to read logs. GfxEx itself was written that way: by an LLM with a person at the real computer. You do not have to use one, and
nobody needs to excuse either choice.

**What it is good at here:** explaining this code, reading a log, writing a small test program, translating a shader by hand, comparing two runs.

**What it cannot do by itself:** see your screen or know what your driver really does. A chat window knows only what you tell it and which pictures you give it. And any LLM will sound just as sure when it is guessing, so the real card decides.

**You can give it eyes and hands.** GfxEx was made with a small helper program on the old computer, reachable only in the home network. Through it the LLM, running on a modern computer beside it, copied files over, started programs, pressed keys, took
screenshots and read logs by itself, for hundreds of tests. If you want to do more than a report, something like that is worth the effort; writing such a helper is a good first task for the LLM. Keep it off the internet, on a computer
without anything private on it, and agree with the LLM on what it may do without asking.

**You are still needed even then:** a screenshot needs a running Windows. When the computer hangs, shows a blue screen or stays black, only you can say what is on the screen and switch it off and on. A screenshot also does not always show what the
monitor shows, and flicker, sound or "it feels slow" are yours to notice.

### How to start

A tool that can read the whole repository and run the build (a coding agent such as Claude Code, Codex or similar) works much better than a chat window with pasted pieces. A first request could be:

```
This is GfxEx: https://github.com/VC-Sandbox/GfxEx
Read README.md, CONTRIBUTING.md and docs/HOW-IT-WORKS.md completely before you suggest anything.

My hardware: <card, memory, driver version, Windows version, processor>
Attached: GLCAPS.TXT and GFXEX_OGL.LOG from this computer.

What I see: <what happens>. What I expect: <what should happen>.
Without GfxEx: <does the same happen?>

First tell me which parts of the layer are in use on this card and what in the log is unusual.
Do not change code yet. List the possible causes, and for each one a small test
that I can run on the real computer and that would prove or rule it out.
```

### What has worked in this project

- **Prove the cause before changing code.** Ask for a small test program that shows the error alone. Several first explanations in this project sounded right and were wrong; such programs showed it.
- **Change one thing at a time,** and always run the unchanged version as well, on the same day and after a restart of Windows. Old drivers behave differently after hours of use.
- **Ask how it knows.** "Is that from the log, from the code, or a guess?" is a good question.
- **Give it raw results**: whole logs, numbers, photos, also from runs that failed.
- **Look at pictures yourself now and then.** A test that compares two black screenshots says "no difference".
- **Be careful with success.** A freeze that comes after ten minutes is not fixed when five minutes went well.
- **Have it write down** what was measured, on what hardware, and what is still open.

### What you are responsible for

- You send the contribution, so you should be able to say what it does and that you ran it. Please do not send code nobody has run on real hardware without saying so.
- Say that an LLM helped, for example with a line in the commit message (`Co-Authored-By:`). That is information, not a flaw.
- Do not let it paste code from other projects, from Microsoft, or from decompiled drivers or programs.
- Take names, paths, addresses and passwords out of everything you give it.
- Read what it wants to run on your computer before it does.

## 5 Rules

- **No program, driver or Windows file is changed.** GfxEx is a DLL that a program is given, nothing else.
- **No foreign code**: nothing from Microsoft, from graphics card makers or from decompiled programs; no shaders copied out of programs. Describing how something behaves is fine.
- **Nothing changes for others**: a workaround is only active where it is needed, and every program and card that does not need the layer gets everything passed on unchanged.
- **It must run on Windows 98**: only functions Windows 98 has, no SSE in the layers, subsystem 4.0 (see `build.sh`).
- **Say what is measured and what is assumed**, in code, commits and documents.
- **Licence:** GfxEx is under the GNU LGPL, version 2.1 only. What you contribute comes under the same licence. New source files start with
  `Copyright (C) 2026 the GfxEx contributors. SPDX-License-Identifier: LGPL-2.1-only`.
- Be friendly. People here have old computers and little time.
