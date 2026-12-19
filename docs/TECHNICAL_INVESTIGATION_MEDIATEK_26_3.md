# Technical Investigation Report: Minecraft 26.3 / 26.30+ Black Screen on MediaTek Mali-G615 (Android 16)

**Target Device:** Infinix GT 30 Pro · MediaTek Dimensity 8350 Ultimate · ARM Mali-G615 MC6 (Valhall) · ARM64 Android 16  
**Repository Base:** `ZalithLauncher2` v2.9.3 (commit `455008b`)

## 1. Root Cause Summary

Older Minecraft versions (`<= 1.21.x`, `26.1`) render via **LWJGL 3.3.3 + GLFW**. Starting in **26.2**, Mojang introduced a dual Vulkan/OpenGL RenderPearl pipeline (`world_version >= 4883`). Starting in **26.3 / 26.30 / 26.4**, Minecraft switched to **LWJGL 3.4.1 + SDL3**.

The black screen on Mali-G615 / Android 16 is caused by **both Vulkan and OpenGL initialization/compatibility issues**:

1. **SDL3 OpenGL ES Minor Version Leak (`sdl_hook.c`)**:
   - `forceEglProfileEs()` forced `SDL_GL_CONTEXT_PROFILE_ES` and `major=3`, but did **not** clamp `SDL_GL_CONTEXT_MINOR_VERSION` when `major == 3`. Desktop OpenGL `3.3` / `4.6` requests leaked into invalid **OpenGL ES 3.3 / 3.6** requests (max valid ES version on Mali-G615 is **3.2**).
   - `forceEglProfileEs()` also ran even when `SDL_WINDOW_VULKAN` was requested, and `SDL_CreateWindow` used a 32-bit flags typedef instead of SDL3's 64-bit `SDL_WindowFlags`.
   - `SDL_EGL_GetProcAddress` was missing from `sdlDlsymProxy()`, and `SDL_SetHint_p` lacked a null guard on the MobileGlues sRGB hint.
2. **SDL3 Primary Window Reuse (`sdl_hook.c`)**:
   - RenderPearl creates a hidden utility/probe window before creating the main visible game window. Reusing `sPrimaryWindow` without syncing window size (`SDL_SetWindowSize`), visibility (`SDL_ShowWindow`), or checking API mismatch (`Vulkan` vs `GL`) could keep rendering stuck on a hidden/1×1 surface.
   - Pure SDL3 launches did not populate `VULKAN_PTR` before `SDL_LoadObject("libvulkan.so")`.
3. **SimpleFPEWrapper (SFPEW) Active on Modern MC (`SimpleFPEWrapper.kt`)**:
   - `MobileGluesRenderer` defaults `sfpewLayer = true`. SFPEW (`libSimpleFPEWrapper.so`) is a legacy Fixed-Function Pipeline emulator for Minecraft `< 1.17`. On MC 26.3+, it intercepted SDL3/RenderPearl EGL and shader calls.
4. **Mali-G615 Stock Vulkan Driver Missing Required Extensions (`VulkanDependency.kt`, `vulkan_checker.c`)**:
   - Arm's proprietary Mali-G615 Vulkan driver supports Vulkan 1.3+, `dynamicRendering`, and `synchronization2`, but **does not advertise `VK_KHR_push_descriptor`** (required by MC 26.2–26.3.x).
   - Previously, `McVersionRange("26.2", "26.3")` missed `26.3.1` patch versions, `vulkan_checker.c` did not query core 1.2/1.3 feature structs or driver identity, and failed Vulkan checks did not enforce `preferredGraphicsBackend:"opengl"` in `options.txt`.
5. **Mali Native GLES Shader Compilation Failure (`MobileGluesRenderer.kt`)**:
   - MobileGlues defaults to `enableANGLE = 0` (native Mali GLES), where Arm's Android 16 shader compiler rejects translated RenderPearl shaders (`S0015` / `Fragment shader is not compiled`). Enabling the bundled **ANGLE-on-Vulkan** backend with `angleDepthClearFixMode = true`, Mali-safe `multidrawOrder`, and persistent shader cache bypasses the failing GLES shader compiler while leveraging hardware Vulkan 1.3 cleanly.
6. **Unvalidated Renderer Selection & No Fallback (`GameLaunchFlow.kt`, `Renderers.kt`)**:
   - `Krypton Wrapper` (`NGGL4ESRenderer`) and `Kopper Zink` cap at `26.3-snapshot-3`. There was no automated capability check, no independent tracking of `MobileGL` plugins vs `MobileGlues`, and no black-screen/crash fallback.

## 2. Implemented Architecture

- **Native Fixes**: `sdl_hook.c`, `vulkan_checker.c`, `gles_checker.c`, `driver_helper.c`, `Android.mk`
- **Capability Layer**: `VulkanCapabilities.kt`, `VulkanDependency.kt`, `OpenGlesCapabilities.kt`, `GpuCapabilities.kt`
- **Backend Manager & Profiles**: `GraphicsBackendManager.kt`, `MaliOptimizationProfile.kt`, `LaunchDiagnosticsTracker.kt`, `GraphicsDiagnosticsExporter.kt`
- **Pipeline & UI**: `SimpleFPEWrapper.kt`, `MobileGluesRenderer.kt`, `ConfigurableRenderer.kt`, `GameLaunchFlow.kt`, `GameLauncher.kt`, `GameHandler.kt`, `RendererSettingsScreen.kt`, `GraphicsDiagnosticsDialog.kt`, `VulkanChecker.kt`
