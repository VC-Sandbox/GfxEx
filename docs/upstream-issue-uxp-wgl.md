Title: Windows: OpenGL compositor crashes on first WGL initialization (ThreadSafeGetFeatureStatus on the compositor thread)

### Description of the bug

On Windows, starting the OpenGL compositor (`layers.prefer-opengl=true` with `layers.acceleration.force=true`)
crashes the browser about 3 seconds after start, before the first window is painted. It is a null-pointer read
(address 0x00000024) inside a `mozilla::Mutex` lock.

Cause, from the current source (master 90d8cde7):

1. CompositorOGL is created on the compositor thread: `CompositorOGL::CreateContext()` ->
   `GLContextProviderWGL::CreateForCompositorWidget()` -> `sWGLLib.EnsureInitialized()`. In the parent process
   nothing initializes `sWGLLib` on the main thread before this, so the first initialization runs on the
   compositor thread.
2. `WGLLibrary::EnsureInitialized()` (gfx/gl/GLContextProviderWGL.cpp, after the `WGL_NV_DX_interop` checks) calls
   `gfxUtils::IsFeatureBlacklisted(nullptr, nsIGfxInfo::FEATURE_DX_INTEROP2, &blocklistId)`.
3. `gfxUtils::ThreadSafeGetFeatureStatus()` (gfx/thebes/gfxUtils.cpp) assumes that a non-main thread is a DOM
   worker: it takes `dom::workers::GetCurrentThreadWorkerPrivate()`, which is null on the compositor thread, and
   dispatches a `GetFeatureStatusRunnable` ("GFX :: GetFeatureStatus") through it. The dispatch dereferences the
   null WorkerPrivate (its mutex) and the process crashes.

The OpenGL driver doesn't matter: the crash happens before any GL context is created.

### Affected versions/features

- Basilisk 52.9.2026.11.01 (32-bit, BuildID 20261101213439). The same code is in UXP master as of 2026-12-18.
- Windows only (WGL). OpenGL layers compositor (`layers.prefer-opengl`).

### Steps to reproduce

1. New profile. Set `layers.prefer-opengl` = true and `layers.acceleration.force` = true.
2. Start the browser.

Reproduced 2 out of 2 times (crash guard prefs reset between runs) under Wine 10 with Mesa llvmpipe (OpenGL 4.5
compatibility profile), and on a Windows 98 SE + KernelEx setup. Both are unusual environments, but the code path
above does not depend on them. Crash address in Basilisk's xul.dll: xul+0x1167fb2. Call chain:
+0x5ef96b (WGLLibrary::EnsureInitialized) -> +0x71c6a3 (GetFeatureStatusRunnable) -> +0x116862a -> +0x1167fb2.

### Expected result

The OpenGL compositor initializes (or falls back cleanly if the feature query cannot be answered).

### Actual result

Access violation reading 0x00000024 at xul+0x1167fb2. With the crash guard, the next start disables hardware
compositing.

### Possible fixes

- In `gfxUtils::ThreadSafeGetFeatureStatus()`: when not on the main thread and there is no WorkerPrivate, run the
  query synchronously on the main thread, or return an error so callers treat the feature as blocked.
- Or in `WGLLibrary::EnsureInitialized()`: skip the FEATURE_DX_INTEROP2 blocklist query when not on the main thread
  (DX interop is only used together with the D3D11 compositor).
