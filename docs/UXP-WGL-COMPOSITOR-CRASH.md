# UXP: the OpenGL compositor on Windows crashes at its first WGL initialisation

Found while preparing the OpenGL layer's browser gate (GfxEx, then GL-Ex) (2026-12-19). This is a bug in UXP (Basilisk 52.9.2026.11.01; the same
code is in UXP master 90d8cde7 of 2026-12-18), independent of the OpenGL driver: it reproduces with a full
OpenGL 4.5 driver (Mesa llvmpipe under Wine) and on a Windows 98 SE PC.

## Symptom

With `layers.prefer-opengl=true` and `layers.acceleration.force=true`, Basilisk crashes about 3 s after start:
access violation reading 0x00000024 in xul.dll+1167fb2 (a mozilla::Mutex lock on a null object). 2 of 2 runs with
the crash guard reset; the crash guard then disables hardware compositing.

## Cause (UXP source)

1. CompositorOGL is created on the compositor thread. `CompositorOGL::CreateContext` ->
   `GLContextProviderWGL::CreateForCompositorWidget` -> `sWGLLib.EnsureInitialized()`. Nothing in the parent process
   initialises WGL on the main thread first, so this is the first initialisation.
2. `WGLLibrary::EnsureInitialized` (gfx/gl/GLContextProviderWGL.cpp, after the WGL_NV_DX_interop checks) calls
   `gfxUtils::IsFeatureBlacklisted(nullptr, nsIGfxInfo::FEATURE_DX_INTEROP2, ...)`.
3. `gfxUtils::ThreadSafeGetFeatureStatus` (gfx/thebes/gfxUtils.cpp): off the main thread it assumes a DOM worker,
   takes `dom::workers::GetCurrentThreadWorkerPrivate()` (null on the compositor thread) and dispatches a
   `GetFeatureStatusRunnable` ("GFX :: GetFeatureStatus") through it -> null WorkerPrivate -> crash.

Call chain in Basilisk's xul.dll: +5ef96b (EnsureInitialized, next to the "WGL_NV_DX_interop" strings) ->
+71c6a3 (GetFeatureStatusRunnable, "GFX :: GetFeatureStatus") -> +116862a -> +1167fb2 (Mutex lock, this = 0).

## Suggested fix (upstream)

Either of:
- in `ThreadSafeGetFeatureStatus`, when not on the main thread and there is no WorkerPrivate, run the query
  synchronously on the main thread (or return an error, so callers treat the feature as blocked); or
- in `WGLLibrary::EnsureInitialized`, skip the FEATURE_DX_INTEROP2 blocklist query off the main thread (DX interop is
  only used with the D3D11 compositor).

Not patched here: GfxEx and KernelEx-NG never change a browser's code.
