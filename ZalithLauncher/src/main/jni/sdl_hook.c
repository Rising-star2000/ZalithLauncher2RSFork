// Reference AAMC: https://github.com/AngelAuraMC/Amethyst-Android/blob/360d708262ff703d9b52782d20cd348410a33df5/app_pojavlauncher/src/main/jni/native_hooks/sdl_hook.c

#include <stdbool.h>
#include <stdint.h>

#include "environ/environ.h"
#include "utils.h"
#include "logger/logger.h"
#include "gl_shader_compat.h"
#include "sdl_hook.h"

#include <bytehook.h>
#include <dlfcn.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 仅声明 hook 所需的 SDL3 类型和函数
typedef uint32_t SDL_InitFlags;
typedef uint64_t SDL_WindowFlags;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;

#define SDL_WINDOW_OPENGL 0x0000000000000002ULL
#define SDL_WINDOW_HIDDEN 0x0000000000000008ULL
#define SDL_WINDOW_VULKAN 0x0000000010000000ULL

bool SDL_InitSubSystem(SDL_InitFlags flags);
bool SDL_SetHint(const char *name, const char *value);
bool SDL_SetTextInputArea(SDL_Window *window, const SDL_Rect *rect, int cursor);
void SDL_SetError(const char *fmt, ...);
const char *SDL_GetError(void);
SDL_Window *SDL_GetWindowFromEvent(const void *event);
SDL_Window *SDL_GetWindowFromID(uint32_t id);
bool SDL_GL_SetAttribute(int attr, int value);
bool SDL_GL_GetAttribute(int attr, int *value);
bool SDL_GetBooleanProperty(uint32_t props, const char *name, bool default_value);
int64_t SDL_GetNumberProperty(uint32_t props, const char *name, int64_t default_value);
bool SDL_SetWindowSize(SDL_Window *window, int w, int h);
bool SDL_ShowWindow(SDL_Window *window);
void *SDL_LoadObject(const char *path);
void SDL_UnloadObject(void *handle);
void *SDL_LoadFunction(void *handle, const char *name);
SDL_Window *SDL_CreateWindow(const char *title, int w, int h, SDL_WindowFlags flags);
SDL_Window *SDL_CreateWindowWithProperties(uint32_t props);
void SDL_DestroyWindow(SDL_Window *window);
void *SDL_EGL_GetProcAddress(const char *proc);
void *SDL_GL_GetProcAddress(const char *proc);

// SDL 路径下通过 EGL 交换代理统计帧率
void calculateFPS(void);

// 同步 SDL 主窗口指针，供文本输入通道判断渲染路径
void sdlBridgeSetPrimaryWindow(struct SDL_Window *window);

// 由 egl_bridge.c 提供，确保纯 SDL3 启动时与 LWJGL 共用同一个 Vulkan loader 句柄
extern void *maybe_load_vulkan(void);

DECL_DLSYM(SDL_InitSubSystem)
DECL_DLSYM(SDL_SetHint);
DECL_DLSYM(SDL_SetTextInputArea);
DECL_DLSYM(SDL_SetError);
DECL_DLSYM(SDL_GetError);
DECL_DLSYM(SDL_GetWindowFromEvent)
DECL_DLSYM(SDL_GetWindowFromID)
DECL_DLSYM(SDL_GL_SetAttribute)
DECL_DLSYM(SDL_GL_GetAttribute)
DECL_DLSYM(SDL_GetBooleanProperty)
DECL_DLSYM(SDL_GetNumberProperty)
DECL_DLSYM(SDL_SetWindowSize)
DECL_DLSYM(SDL_ShowWindow)
DECL_DLSYM(SDL_LoadObject)
DECL_DLSYM(SDL_UnloadObject)
DECL_DLSYM(SDL_LoadFunction)
DECL_DLSYM(SDL_CreateWindow)
DECL_DLSYM(SDL_CreateWindowWithProperties)
DECL_DLSYM(SDL_DestroyWindow)
DECL_DLSYM(SDL_EGL_GetProcAddress)
DECL_DLSYM(SDL_GL_GetProcAddress)

typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef int EGLint;
typedef int EGLBoolean;
typedef EGLBoolean (*eglChooseConfig_t)(EGLDisplay dpy, const EGLint *attrib_list, EGLConfig *configs,
                                        EGLint config_size, EGLint *num_config);
typedef void *(*eglCreateContext_t)(EGLDisplay dpy, EGLConfig config, void *share, const EGLint *attrib_list);
typedef EGLBoolean (*eglSwapBuffers_t)(EGLDisplay dpy, void *surface);
typedef EGLint (*eglGetError_t)(void);

// EGL/egl.h 与 EGL/eglext.h 中 hook 所需的常量
#define EGL_BUFFER_SIZE       0x3020
#define EGL_ALPHA_SIZE        0x3021
#define EGL_BLUE_SIZE         0x3022
#define EGL_GREEN_SIZE        0x3023
#define EGL_RED_SIZE          0x3024
#define EGL_DEPTH_SIZE        0x3025
#define EGL_STENCIL_SIZE      0x3026
#define EGL_CONFIG_CAVEAT     0x3027
#define EGL_NATIVE_VISUAL_ID  0x302E
#define EGL_SAMPLES           0x3031
#define EGL_SAMPLE_BUFFERS    0x3032
#define EGL_SURFACE_TYPE      0x3033
#define EGL_NONE              0x3038
#define EGL_RENDERABLE_TYPE   0x3040
#define EGL_CONFORMANT        0x3042
#define EGL_WINDOW_BIT        0x0004
#define EGL_OPENGL_BIT        0x0008
#define EGL_OPENGL_ES2_BIT    0x0004
#define EGL_OPENGL_ES3_BIT    0x0040
#define EGL_CONTEXT_CLIENT_VERSION    0x3098
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#define EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR            0x30FD
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR        0x00000001
#define EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT_KHR 0x00000002

#define SDL_GL_CONTEXT_MAJOR_VERSION 17
#define SDL_GL_CONTEXT_MINOR_VERSION 18
#define SDL_GL_CONTEXT_FLAGS 19
#define SDL_GL_CONTEXT_PROFILE_MASK 20
#define SDL_GL_CONTEXT_PROFILE_ES 0x0004
#define SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG 0x0002



// --- SDL 事件窗口解析 ---

// 坐标越界可能清除鼠标焦点；事件解析失败时回退到最近成功解析的窗口
static SDL_Window *sdlLastEventWindow = NULL;

static SDL_Window *custom_SDL_GetWindowFromEvent_Func(const void *event) {
    SDL_Window *window = BYTEHOOK_CALL_PREV(custom_SDL_GetWindowFromEvent_Func, SDL_GetWindowFromEvent_t, event);
    if (window != NULL) {
        sdlLastEventWindow = window;
    } else if (sdlLastEventWindow != NULL) {
        window = sdlLastEventWindow;
    }
    BYTEHOOK_POP_STACK();
    return window;
}

static SDL_Window *custom_SDL_GetWindowFromID_Func(uint32_t id) {
    SDL_Window *window = BYTEHOOK_CALL_PREV(custom_SDL_GetWindowFromID_Func, SDL_GetWindowFromID_t, id);
    if (window != NULL) {
        sdlLastEventWindow = window;
    } else if (sdlLastEventWindow != NULL) {
        window = sdlLastEventWindow;
    }
    BYTEHOOK_POP_STACK();
    return window;
}

// --- 移动 ES 渲染器的 EGL 兼容 ---

static bool isMobileGluesEgl(void) {
    const char *egl = getenv("POJAVEXEC_EGL");
    if (egl == NULL) return false;
    const char *base = strrchr(egl, '/');
    return strcmp(base != NULL ? base + 1 : egl, "libmobileglues.so") == 0;
}

static bool isSfpewLayerEnabled(void) {
    const char *val = getenv("SFPEW_LAYER");
    return val != NULL && strcmp(val, "1") == 0;
}

// MobileGlues 2.x 在关闭 SFPEW 时原生支持 Desktop OpenGL (EGL_OPENGL_API)，
// 此时必须保留 Desktop GL 请求，否则 libSDL3 会调用 eglBindAPI(EGL_OPENGL_ES_API)
// 导致 glGetIntegerv 返回 Mali/ANGLE 的 ES 3.2 而被 MC 26.3 拒绝。
static bool isMobileGluesDesktopGl(void) {
    return isMobileGluesEgl() && !isSfpewLayerEnabled();
}

// GLES 兼容仅用于移动 ES 渲染器，桌面 GL、OSMesa 以及未开启 SFPEW 的 MobileGlues 保持原始请求
static bool sdlGlesCompatEnabled(void) {
    if (isMobileGluesDesktopGl()) return false;
    const char *renderer = getenv("POJAV_RENDERER");
    if (renderer == NULL) return isMobileGluesEgl();
    if (strstr(renderer, "desktopgl") != NULL) return false;
    if (strncmp(renderer, "gallium_", 8) == 0) return false; // OSMesa 系
    if (strcmp(renderer, "custom_gallium") == 0 || strcmp(renderer, "vulkan_zink") == 0) return false;
    if (strncmp(renderer, "opengles", 8) == 0) return true; // 内置 GL4ES/NGGL4ES
    return isMobileGluesEgl(); // MobileGlues (SFPEW 路径)
}

// 使用渲染器声明的 ES 主版本，避免桌面 GL 版本直接进入 ES 请求
static int sdlGlesMajorVersion(void) {
    const char *value = getenv("LIBGL_ES");
    int version = value != NULL ? (int) strtol(value, NULL, 0) : 2;
    return version >= 2 && version <= 3 ? version : 2;
}

static void logEglAttribs(const char *prefix, const EGLint *attrib_list) {
    if (attrib_list == NULL) {
        LOG_TO_W("%s: (null)", prefix);
        return;
    }
    char buf[512];
    int pos = 0;
    for (int i = 0; i < 62 && pos < (int) sizeof(buf) - 32; i += 2) {
        EGLint attr = attrib_list[i];
        if (attr == EGL_NONE) break;
        EGLint val = attrib_list[i + 1];
        int written = snprintf(buf + pos, sizeof(buf) - (size_t) pos, "%s0x%04x=0x%x",
                               pos > 0 ? ", " : "", (unsigned int) attr, (unsigned int) val);
        if (written <= 0 || pos + written >= (int) sizeof(buf)) break;
        pos += written;
    }
    LOG_TO_W("%s: {%s}", prefix, buf);
}

// 宿主拒绝原始 config 后，将不兼容的 renderable type 归一化为目标 bit
static EGLBoolean rewriteEglConfigRenderable(const EGLint *attrib_list, EGLint *fixed, int cap,
                                             EGLint targetRenderable, bool relaxStrictAttrs) {
    if (attrib_list == NULL) return 0;
    int n = 0;
    bool hasRenderable = false;
    for (int i = 0; n < cap - 4; i += 2) {
        EGLint attr = attrib_list[i];
        EGLint val = attrib_list[i + 1];
        if (attr == EGL_NONE) break;
        if (relaxStrictAttrs) {
            if (attr == EGL_SAMPLES || attr == EGL_SAMPLE_BUFFERS ||
                attr == EGL_BUFFER_SIZE || attr == EGL_NATIVE_VISUAL_ID ||
                attr == EGL_CONFORMANT || attr == EGL_CONFIG_CAVEAT ||
                attr == EGL_STENCIL_SIZE) {
                continue;
            }
            if (attr == EGL_DEPTH_SIZE && val > 16) {
                val = 16;
            }
        }
        if (attr == EGL_RENDERABLE_TYPE) {
            hasRenderable = true;
            if (targetRenderable != 0) {
                val = targetRenderable;
            }
        }
        fixed[n++] = attr;
        fixed[n++] = val;
    }
    if (!hasRenderable && targetRenderable != 0 && n < cap - 4) {
        fixed[n++] = EGL_RENDERABLE_TYPE;
        fixed[n++] = targetRenderable;
    }
    fixed[n++] = EGL_NONE;
    fixed[n++] = 0;
    return n >= 2;
}

// 生成去除 KHR 版本属性的兼容重试表，并返回请求的主版本号
static int normalizeEglContextAttribs(const EGLint *attrib_list, EGLint *fixed, int cap, bool esSemantics) {
    int version = 0;
    if (attrib_list == NULL) return 0;
    int n = 0;
    for (int i = 0; n < cap - 2; i += 2) {
        EGLint attr = attrib_list[i];
        EGLint val = attrib_list[i + 1];
        if (attr == EGL_NONE) break;
        if (attr == EGL_CONTEXT_MAJOR_VERSION_KHR) { // MAJOR 与 CLIENT_VERSION 同值，统一记录后剔除
            if (version == 0) version = val;
            continue;
        }
        if (attr == EGL_CONTEXT_MINOR_VERSION_KHR) continue;
        if (n >= cap - 2) return 0;
        fixed[n++] = attr;
        fixed[n++] = val;
    }
    // ES 使用 CLIENT_VERSION 补回主版本；桌面 GL 不使用该属性
    if (esSemantics && version > 0) {
        if (n >= cap - 2) return 0;
        fixed[n++] = EGL_CONTEXT_CLIENT_VERSION;
        fixed[n++] = version;
    }
    if (n >= cap - 2) return 0;
    fixed[n++] = EGL_NONE;
    fixed[n++] = 0;
    return version;
}

static bool sForcedEsProfile = false;

static bool shouldReusePrimaryWindow(void) {
    const char *value = getenv("POJAV_SDL_REUSE_WINDOW");
    if (value != NULL) return strcmp(value, "1") == 0;
    return true;
}

// --- SDL 的 EGL 函数解析接管 ---
// 缓存首次解析成功的函数指针，供后续代理调用
static eglChooseConfig_t sOrigEglChooseConfig = NULL;
static eglCreateContext_t sOrigEglCreateContext = NULL;
static eglSwapBuffers_t sOrigEglSwapBuffers = NULL;
static eglGetError_t sOrigEglGetError = NULL;
static bool sLoggedFirstSwap = false;
static unsigned int sSwapFailureLogs = 0;

static void *proxyEglCreateContext(EGLDisplay dpy, EGLConfig config, void *share, const EGLint *attrib_list) {
    if (sOrigEglCreateContext == NULL) {
        LOG_TO_E("SDL_Hook: eglCreateContext was not resolved");
        return NULL;
    }

    void *ctx = sOrigEglCreateContext(dpy, config, share, attrib_list);
    if (ctx != NULL) return ctx;

    EGLint err = sOrigEglGetError != NULL ? sOrigEglGetError() : -1;
    LOG_TO_W("SDL_Hook: eglCreateContext failed (err=0x%04x, mgDesktop=%d, glesCompat=%d)",
             err, isMobileGluesDesktopGl() ? 1 : 0, sdlGlesCompatEnabled() ? 1 : 0);
    logEglAttribs("SDL_Hook: failed eglCreateContext attribs", attrib_list);

    if (isMobileGluesDesktopGl() && attrib_list != NULL) {
        EGLint coreFixed[64];
        int n = 0;
        bool replacedCompat = false;
        for (int i = 0; n < 62; i += 2) {
            EGLint attr = attrib_list[i];
            if (attr == EGL_NONE) break;
            EGLint val = attrib_list[i + 1];
            if (attr == EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR &&
                (val & EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT_KHR) != 0) {
                val = EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR;
                replacedCompat = true;
            }
            coreFixed[n++] = attr;
            coreFixed[n++] = val;
        }
        coreFixed[n++] = EGL_NONE;
        coreFixed[n++] = 0;
        if (replacedCompat) {
            LOG_TO_W("SDL_Hook: retrying MobileGlues eglCreateContext with Core Profile mask");
            ctx = sOrigEglCreateContext(dpy, config, share, coreFixed);
            if (ctx != NULL) return ctx;
        }
        return NULL;
    }

    if (!sdlGlesCompatEnabled()) return NULL;

    bool esSemantics = sForcedEsProfile;
    EGLint fixed[64];
    int version = normalizeEglContextAttribs(attrib_list, fixed, 64, esSemantics);
    if (version == 0) return ctx;

    LOG_TO_W("SDL_Hook: retrying eglCreateContext without KHR version attrs (CV=%d)", version);
    ctx = sOrigEglCreateContext(dpy, config, share, fixed);
    if (ctx != NULL || !esSemantics || version <= 2) return ctx;

    // 最后仅保留当前渲染器的 ES 主版本，避免 ES3 后端降为 ES2
    int fallbackVersion = sdlGlesMajorVersion();
    LOG_TO_W("SDL_Hook: retrying eglCreateContext with renderer ES version CV=%d after CV=%d failed", fallbackVersion, version);
    EGLint fallback[3] = {EGL_CONTEXT_CLIENT_VERSION, fallbackVersion, EGL_NONE};
    return sOrigEglCreateContext(dpy, config, share, fallback);
}

static EGLBoolean tryEglChooseConfigStage(EGLDisplay dpy, const EGLint *attribs, EGLConfig *configs,
                                           EGLint config_size, EGLint *num_config, const char *stageLabel) {
    EGLint fallbackCount = 0;
    EGLBoolean fallbackResult = sOrigEglChooseConfig(dpy, attribs, configs, config_size, &fallbackCount);
    if (fallbackResult && fallbackCount > 0) {
        if (num_config != NULL) *num_config = fallbackCount;
        LOG_TO_W("SDL_Hook: eglChooseConfig %s succeeded (count=%d)", stageLabel, fallbackCount);
        return 1;
    }
    EGLint err = sOrigEglGetError != NULL ? sOrigEglGetError() : -1;
    LOG_TO_W("SDL_Hook: eglChooseConfig %s failed (result=%d count=%d err=0x%04x)",
             stageLabel, fallbackResult, fallbackCount, err);
    return 0;
}

static EGLBoolean proxyEglChooseConfig(EGLDisplay dpy, const EGLint *attrib_list, EGLConfig *configs,
                                       EGLint config_size, EGLint *num_config) {
    if (sOrigEglChooseConfig == NULL) {
        LOG_TO_E("SDL_Hook: eglChooseConfig was not resolved");
        return 0;
    }

    EGLBoolean result = sOrigEglChooseConfig(dpy, attrib_list, configs, config_size, num_config);
    if (result && num_config != NULL && *num_config > 0) return result;

    EGLint initErr = sOrigEglGetError != NULL ? sOrigEglGetError() : -1;
    LOG_TO_W("SDL_Hook: initial eglChooseConfig failed (result=%d count=%d err=0x%04x, mgDesktop=%d, glesCompat=%d)",
             result, num_config != NULL ? *num_config : -1, initErr,
             isMobileGluesDesktopGl() ? 1 : 0, sdlGlesCompatEnabled() ? 1 : 0);
    logEglAttribs("SDL_Hook: requested eglChooseConfig attribs", attrib_list);

    EGLint fixed[64];
    const bool mgDesktop = isMobileGluesDesktopGl();
    const EGLint preferredBits[2] = {
        mgDesktop ? EGL_OPENGL_BIT : (sdlGlesMajorVersion() >= 3 ? EGL_OPENGL_ES3_BIT : EGL_OPENGL_ES2_BIT),
        mgDesktop ? EGL_OPENGL_ES3_BIT : EGL_OPENGL_ES2_BIT
    };

    // Stage 1: rewrite EGL_RENDERABLE_TYPE only
    for (int i = 0; i < 2; i++) {
        if (rewriteEglConfigRenderable(attrib_list, fixed, 64, preferredBits[i], false) &&
            tryEglChooseConfigStage(dpy, fixed, configs, config_size, num_config,
                                    i == 0 ? "stage1-renderable-primary" : "stage1-renderable-secondary")) {
            return 1;
        }
    }

    // Stage 2: relax strict attributes (samples, stencil, buffer size, native visual, conformant, caveat, depth > 16)
    for (int i = 0; i < 2; i++) {
        if (rewriteEglConfigRenderable(attrib_list, fixed, 64, preferredBits[i], true) &&
            tryEglChooseConfigStage(dpy, fixed, configs, config_size, num_config,
                                    i == 0 ? "stage2-relaxed-primary" : "stage2-relaxed-secondary")) {
            return 1;
        }
    }

    // Stage 3: minimal RGB888 window config last resort
    for (int i = 0; i < 2; i++) {
        EGLint minimal[] = {
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_RENDERABLE_TYPE, preferredBits[i],
            EGL_NONE
        };
        if (tryEglChooseConfigStage(dpy, minimal, configs, config_size, num_config,
                                    i == 0 ? "stage3-minimal-primary" : "stage3-minimal-secondary")) {
            return 1;
        }
    }

    return result;
}

static EGLBoolean proxyEglSwapBuffers(EGLDisplay dpy, void *surface) {
    if (sOrigEglSwapBuffers == NULL) {
        LOG_TO_E("SDL_Hook: eglSwapBuffers was not resolved");
        return 0;
    }
    EGLBoolean ok = sOrigEglSwapBuffers(dpy, surface);
    if (ok) {
        if (!sLoggedFirstSwap) {
            sLoggedFirstSwap = true;
            LOG_TO_I("SDL_Hook: first eglSwapBuffers succeeded (dpy=%p surface=%p)", dpy, surface);
        }
        calculateFPS();
    } else if (sSwapFailureLogs < 10) {
        sSwapFailureLogs++;
        EGLint err = sOrigEglGetError != NULL ? sOrigEglGetError() : -1;
        LOG_TO_E("SDL_Hook: eglSwapBuffers failed (err=0x%04x, dpy=%p surface=%p)", err, dpy, surface);
    }
    return ok;
}

// --- MobileGlues glShaderSource Fragment Output Array 兼容 ---
// Minecraft 26.3 的 OIT 着色器（经 shaderc + SPIRV-Cross 转译后）可能对 fragment out 数组
// 使用非常量下标，被 ANGLE/Mali 的 GLSL ES 3.20 编译器拒绝。
// 仅对解析自 libmobileglues.so（或在 MobileGlues 模式下解析自 libSimpleFPEWrapper.so）的
// glShaderSource 生效，其余渲染器零开销透传。
typedef void (*glShaderSource_t)(uint32_t shader, int count, const char *const *string, const int *length);
typedef void (*glGetShaderiv_t)(uint32_t shader, uint32_t pname, int *params);
typedef void *(*eglGetProcAddress_t)(const char *proc);

#define GL_SHADER_TYPE_ENUM 0x8B4F
#define GL_FRAGMENT_SHADER_ENUM 0x8B30

static glShaderSource_t sOrigMgGlShaderSource = NULL;
static glGetShaderiv_t sOrigMgGlGetShaderiv = NULL;
static eglGetProcAddress_t sOrigMgEglGetProcAddress = NULL;
static bool sLoggedProxyActive = false;
static unsigned int sFragOutPatchedCount = 0;
static unsigned int sFragOutUnrewrittenLogs = 0;

static bool isMobileGluesSymbol(void *addr) {
    if (addr == NULL) return false;
    Dl_info info;
    if (dladdr(addr, &info) == 0 || info.dli_fname == NULL) return false;
    if (strstr(info.dli_fname, "libmobileglues") != NULL) return true;
    if (isMobileGluesEgl() && strstr(info.dli_fname, "libSimpleFPEWrapper") != NULL) return true;
    return false;
}

static void resolveMgGlGetShaderiv(void *shaderSourceAddr) {
    if (sOrigMgGlGetShaderiv != NULL || shaderSourceAddr == NULL) return;
    Dl_info info;
    if (dladdr(shaderSourceAddr, &info) == 0 || info.dli_fname == NULL) return;
    void *lib = dlopen(info.dli_fname, RTLD_NOLOAD);
    if (lib == NULL) return;
    void *sym = dlsym(lib, "glGetShaderiv");
    if (sym != NULL) {
        sOrigMgGlGetShaderiv = (glGetShaderiv_t) sym;
        LOG_TO_I("SDL_Hook: resolved glGetShaderiv %p from %s", sym, info.dli_fname);
    } else {
        LOG_TO_W("SDL_Hook: glGetShaderiv not found in %s; falling back to gl_Position check", info.dli_fname);
    }
}

static void proxy_glShaderSource(uint32_t shader, int count, const char *const *string, const int *length) {
    if (sOrigMgGlShaderSource == NULL) return;

    int shaderType = 0;
    if (sOrigMgGlGetShaderiv != NULL) {
        sOrigMgGlGetShaderiv(shader, GL_SHADER_TYPE_ENUM, &shaderType);
    }

    if (!sLoggedProxyActive) {
        sLoggedProxyActive = true;
        LOG_TO_I("SDL_Hook: proxy_glShaderSource active (first shader=%u, type=0x%x)", shader, (unsigned int) shaderType);
    }

    if (shaderType != 0 && shaderType != GL_FRAGMENT_SHADER_ENUM) {
        sOrigMgGlShaderSource(shader, count, string, length);
        return;
    }

    if (count <= 0 || string == NULL || !gl_shader_compat_chunks_may_need_frag_out_fix(count, string, length)) {
        sOrigMgGlShaderSource(shader, count, string, length);
        return;
    }

    size_t concatLen = 0;
    char *concat = gl_shader_compat_concat_chunks(count, string, length, &concatLen);
    if (concat == NULL) {
        sOrigMgGlShaderSource(shader, count, string, length);
        return;
    }

    if (shaderType == 0 && strstr(concat, "gl_Position") != NULL) {
        free(concat);
        sOrigMgGlShaderSource(shader, count, string, length);
        return;
    }

    size_t patchedLen = 0;
    GlShaderCompatStats stats;
    char *patched = gl_shader_compat_rewrite_frag_out_arrays(concat, concatLen, &patchedLen, &stats);
    if (patched != NULL) {
        sFragOutPatchedCount++;
        if (sFragOutPatchedCount <= 5) {
            LOG_TO_I("SDL_Hook: rewrote fragment output array indexing (shader=%u, arrays=%d, first=%s[%d], rewrites=%d, total=%u)",
                     shader, stats.fragOutArrayCount, stats.firstArrayName, stats.firstArraySize,
                     stats.rewriteCount, sFragOutPatchedCount);
        }
        if (stats.unrewrittenDynamicRefs > 0 && sFragOutUnrewrittenLogs < 5) {
            sFragOutUnrewrittenLogs++;
            LOG_TO_W("SDL_Hook: fragment shader %u still has %d unrewritten dynamic ref(s): %s",
                     shader, stats.unrewrittenDynamicRefs, stats.firstUnrewrittenSnippet);
        }
        const char *patchedConst = patched;
        int patchedIntLen = (int) patchedLen;
        sOrigMgGlShaderSource(shader, 1, &patchedConst, &patchedIntLen);
        free(patched);
        free(concat);
        return;
    }

    if (stats.fragOutArrayCount > 0 && sFragOutUnrewrittenLogs < 5) {
        sFragOutUnrewrittenLogs++;
        LOG_TO_W("SDL_Hook: fragment shader %u declares %d out array(s) (first=%s[%d]) with 0 rewrites (unrewrittenDynamic=%d)",
                 shader, stats.fragOutArrayCount, stats.firstArrayName, stats.firstArraySize,
                 stats.unrewrittenDynamicRefs);
        if (stats.unrewrittenDynamicRefs > 0) {
            LOG_TO_W("SDL_Hook: unrewritten snippet (shader=%u): %s", shader, stats.firstUnrewrittenSnippet);
        }
    }

    free(concat);
    sOrigMgGlShaderSource(shader, count, string, length);
}

static void *maybeWrapGlShaderSource(const char *name, void *resolved) {
    if (name != NULL && strcmp(name, "glShaderSource") == 0 &&
        resolved != NULL && resolved != (void *) proxy_glShaderSource &&
        isMobileGluesSymbol(resolved)) {
        if (sOrigMgGlShaderSource == NULL) {
            sOrigMgGlShaderSource = (glShaderSource_t) resolved;
            LOG_TO_I("SDL_Hook: wrapping MobileGlues glShaderSource %p for MC 26.3 OIT compat", resolved);
            resolveMgGlGetShaderiv(resolved);
        }
        return (void *) proxy_glShaderSource;
    }
    return resolved;
}

static void *proxy_mgEglGetProcAddress(const char *proc) {
    if (sOrigMgEglGetProcAddress == NULL) return NULL;
    void *r = sOrigMgEglGetProcAddress(proc);
    return maybeWrapGlShaderSource(proc, r);
}

// bytehook 与 dlsym 两条解析路径共用 EGL / MobileGlues glShaderSource 代理
static void *injectEglProxy(const char *name, void *resolved) {
    if (name == NULL) return resolved;
    if (strcmp(name, "eglGetError") == 0) {
        if (resolved != NULL && sOrigEglGetError == NULL) sOrigEglGetError = (eglGetError_t) resolved;
        return resolved;
    } else if (strcmp(name, "eglChooseConfig") == 0) {
        if (resolved != NULL && sOrigEglChooseConfig == NULL) sOrigEglChooseConfig = (eglChooseConfig_t) resolved;
        if (sOrigEglChooseConfig != NULL && resolved != (void *) proxyEglChooseConfig) resolved = (void *) proxyEglChooseConfig;
    } else if (strcmp(name, "eglCreateContext") == 0) {
        if (resolved != NULL && sOrigEglCreateContext == NULL) sOrigEglCreateContext = (eglCreateContext_t) resolved;
        if (sOrigEglCreateContext != NULL && resolved != (void *) proxyEglCreateContext) resolved = (void *) proxyEglCreateContext;
    } else if (strcmp(name, "eglSwapBuffers") == 0) {
        if (resolved != NULL && sOrigEglSwapBuffers == NULL) sOrigEglSwapBuffers = (eglSwapBuffers_t) resolved;
        if (sOrigEglSwapBuffers != NULL && resolved != (void *) proxyEglSwapBuffers) resolved = (void *) proxyEglSwapBuffers;
    } else if (strcmp(name, "eglGetProcAddress") == 0) {
        if (resolved != NULL && resolved != (void *) proxy_mgEglGetProcAddress && isMobileGluesSymbol(resolved)) {
            if (sOrigMgEglGetProcAddress == NULL) {
                sOrigMgEglGetProcAddress = (eglGetProcAddress_t) resolved;
            }
            resolved = (void *) proxy_mgEglGetProcAddress;
        }
    } else if (strcmp(name, "glShaderSource") == 0) {
        resolved = maybeWrapGlShaderSource(name, resolved);
    }
    return resolved;
}

// SDL_LoadFunction 解析出的 EGL 函数统一经过兼容代理
static void *custom_SDL_LoadFunction_Func(void *handle, const char *name) {
    void *r = BYTEHOOK_CALL_PREV(custom_SDL_LoadFunction_Func, SDL_LoadFunction_t, handle, name);
    BYTEHOOK_POP_STACK();
    return injectEglProxy(name, r);
}

// SDL_EGL_GetProcAddress 可能绕过 SDL_LoadFunction，因此单独注入代理
static void *custom_SDL_EGLGetProcAddress_Func(const char *proc) {
    void *r = BYTEHOOK_CALL_PREV(custom_SDL_EGLGetProcAddress_Func, SDL_EGL_GetProcAddress_t, proc);
    BYTEHOOK_POP_STACK();
    if (proc == NULL || r == NULL) return r;
    return injectEglProxy(proc, r);
}

// SDL_GL_GetProcAddress 解析出的 GL 函数同样注入 MobileGlues glShaderSource 兼容代理
static void *custom_SDL_GLGetProcAddress_Func(const char *proc) {
    void *r = BYTEHOOK_CALL_PREV(custom_SDL_GLGetProcAddress_Func, SDL_GL_GetProcAddress_t, proc);
    BYTEHOOK_POP_STACK();
    if (proc == NULL || r == NULL) return r;
    return injectEglProxy(proc, r);
}

// --- Vulkan 加载器一致性 ---
// RenderPearl 要求 SDL 与 LWJGL 共用 Vulkan loader。
// 私有命名空间中的 loader 无法由 SDL 按路径取得，因此改用 VULKAN_PTR 句柄；
// 纯 SDL3 启动时若 VULKAN_PTR 尚未初始化，先通过 maybe_load_vulkan() 完成加载。
static void *resolveSharedVulkanHandle(const char *path) {
    if (path == NULL || strstr(path, "libvulkan") == NULL) return NULL;
    const char *vkptr = getenv("VULKAN_PTR");
    if (vkptr != NULL && vkptr[0] != '\0') {
        void *handle = (void *) (uintptr_t) strtoull(vkptr, NULL, 16);
        if (handle != NULL) return handle;
    }
    void *loaded = maybe_load_vulkan();
    if (loaded != NULL) {
        LOG_TO_I("SDL_Hook: initialized shared Vulkan loader handle %p via maybe_load_vulkan", loaded);
    }
    return loaded;
}

static void *custom_SDL_LoadObject_Func(const char *path) {
    void *sharedVk = resolveSharedVulkanHandle(path);
    if (sharedVk != NULL) return sharedVk;
    void *r = BYTEHOOK_CALL_PREV(custom_SDL_LoadObject_Func, SDL_LoadObject_t, path);
    BYTEHOOK_POP_STACK();
    return r;
}

static void custom_SDL_UnloadObject_Func(void *handle) {
    const char *vkptr = getenv("VULKAN_PTR");
    if (vkptr != NULL && vkptr[0] != '\0') {
        void *vulkan_handle = (void *) (uintptr_t) strtoull(vkptr, NULL, 16);
        if (handle == vulkan_handle) return;
    }
    BYTEHOOK_CALL_PREV(custom_SDL_UnloadObject_Func, SDL_UnloadObject_t, handle);
    BYTEHOOK_POP_STACK();
}

// 首个真实 SDL 窗口，后续创建请求复用该窗口
static SDL_Window *sPrimaryWindow = NULL;
// 每次复用增加一个逻辑引用
static unsigned int sPrimaryWindowRefs = 0;
// 记录主窗口最初请求的图形 API（Vulkan vs OpenGL），防止误混用
static bool sPrimaryWindowIsVulkan = false;

static bool isPropsVulkan(uint32_t props) {
    void *sdlLib = dlopen("libSDL3.so", RTLD_NOLOAD);
    if (sdlLib == NULL) return false;
    SET_DLSYM_PTR(sdlLib, SDL_GetBooleanProperty);
    SET_DLSYM_PTR(sdlLib, SDL_GetNumberProperty);
    if (SDL_GetBooleanProperty_p != NULL &&
        SDL_GetBooleanProperty_p(props, "SDL.window.create.vulkan", false)) {
        return true;
    }
    if (SDL_GetNumberProperty_p != NULL) {
        int64_t flags = SDL_GetNumberProperty_p(props, "SDL.window.create.flags", 0);
        if (((uint64_t) flags & SDL_WINDOW_VULKAN) != 0) return true;
    }
    return false;
}

static bool isPropsHidden(uint32_t props) {
    void *sdlLib = dlopen("libSDL3.so", RTLD_NOLOAD);
    if (sdlLib == NULL) return false;
    SET_DLSYM_PTR(sdlLib, SDL_GetBooleanProperty);
    SET_DLSYM_PTR(sdlLib, SDL_GetNumberProperty);
    if (SDL_GetBooleanProperty_p != NULL &&
        SDL_GetBooleanProperty_p(props, "SDL.window.create.hidden", false)) {
        return true;
    }
    if (SDL_GetNumberProperty_p != NULL) {
        int64_t flags = SDL_GetNumberProperty_p(props, "SDL.window.create.flags", 0);
        if (((uint64_t) flags & SDL_WINDOW_HIDDEN) != 0) return true;
    }
    return false;
}

static void getPropsSize(uint32_t props, int *outW, int *outH) {
    *outW = 0;
    *outH = 0;
    void *sdlLib = dlopen("libSDL3.so", RTLD_NOLOAD);
    if (sdlLib == NULL) return;
    SET_DLSYM_PTR(sdlLib, SDL_GetNumberProperty);
    if (SDL_GetNumberProperty_p == NULL) return;
    *outW = (int) SDL_GetNumberProperty_p(props, "SDL.window.create.width", 0);
    *outH = (int) SDL_GetNumberProperty_p(props, "SDL.window.create.height", 0);
}

// 释放一个逻辑引用；返回 true 表示可以销毁真实窗口
static bool releasePrimaryWindow(SDL_Window *window) {
    if (window == sPrimaryWindow) {
        if (sPrimaryWindowRefs > 0) {
            sPrimaryWindowRefs--;
            LOG_TO_I("SDL_Hook: releasing logical window %p, refs=%u", window, sPrimaryWindowRefs);
            if (sPrimaryWindowRefs > 0) {
                if (window == sdlLastEventWindow) sdlLastEventWindow = NULL;
                return false;
            }
            sPrimaryWindow = NULL;
            sPrimaryWindowIsVulkan = false;
            sdlBridgeSetPrimaryWindow(NULL);
        }
        if (window == sdlLastEventWindow) sdlLastEventWindow = NULL;
    } else if (window == sdlLastEventWindow) {
        sdlLastEventWindow = NULL;
    }
    return true;
}

static void custom_SDL_DestroyWindow_Func(SDL_Window *window) {
    if (releasePrimaryWindow(window)) {
        BYTEHOOK_CALL_PREV(custom_SDL_DestroyWindow_Func, SDL_DestroyWindow_t, window);
    }
    BYTEHOOK_POP_STACK();
}

// 准备 SDL 的启动器 JNI 集成，供 bytehook 与 dlsym 代理共用
static bool sdlInitSubSystemPrepare(SDL_InitFlags flags) {
    // SDL 初始化子系统前，先通知启动器完成 JNI 准备
    TRY_ATTACH_ENV(dvm_env, pojav_environ->dalvikJavaVMPtr, "SDL_InitSubSystem failed!",
            SET_DLSYM_PTR(dlopen("libSDL3.so", RTLD_NOLOAD), SDL_SetError);
            if (SDL_SetError_p) SDL_SetError_p("Failed to load SDL launcher integration android-side. This is not an SDL bug, please contact the launcher developer.");
            return false;
            );

    // 避免 SDL_InitFlags 转为 jint 时溢出
    jint safeFlags;
    if (flags > INT32_MAX) {
        safeFlags = -1;
    } else safeFlags = (jint)flags;

    notifyLauncher(dvm_env, NOTIF_TYPE_SDL, (int[]){ACTION_INIT_LAUNCHER_INTEGRATION, safeFlags}, 2);

    // 启动器需要返回键隐藏 IME，覆盖 SDL 默认行为
    SET_DLSYM_PTR(dlopen("libSDL3.so", RTLD_NOLOAD), SDL_SetHint);
    if (SDL_SetHint_p) SDL_SetHint_p("SDL_RETURN_KEY_HIDES_IME", "true");
    // FIXME: MobileGlues 的 EGL 参数处理与 sRGB framebuffer 不兼容
    if (SDL_SetHint_p && isMobileGluesEgl()) {
        SDL_SetHint_p("SDL_OPENGL_FORCE_SRGB_FRAMEBUFFER", "0");
    }
    // MC 会禁用平台软键盘；SDL 初始化时重新启用，供移动端 IME 使用
    if (SDL_SetHint_p) SDL_SetHint_p("SDL_ENABLE_SCREEN_KEYBOARD", "1");
    return true;
}

static bool custom_SDL_InitSubSystem_Func(SDL_InitFlags flags) {
    if (!sdlInitSubSystemPrepare(flags)) return false;

    // JNI 准备完成后调用原始 SDL 初始化
    bool r = BYTEHOOK_CALL_PREV(custom_SDL_InitSubSystem_Func, SDL_InitSubSystem_t, flags);
    if (!r){
        SET_DLSYM_PTR(dlopen("libSDL3.so", RTLD_NOLOAD), SDL_GetError);
        LOG_TO_E("SDL_Hook: SDL_InitSubsystem Error: %s", SDL_GetError_p());
    }
    BYTEHOOK_POP_STACK();
    return r;
}

// 移动渲染器使用 ES
// 窗口创建前统一 profile、版本和 context flags；Vulkan 窗口绝不修改 GL 属性
static void forceEglProfileEs(bool isVulkanWindow) {
    if (isVulkanWindow) {
        sForcedEsProfile = false;
        LOG_TO_I("SDL_Hook: Vulkan window requested, skipping GLES attribute override");
        return;
    }
    if (!sdlGlesCompatEnabled()) {
        sForcedEsProfile = false;
        return;
    }
    void *sdlLib = dlopen("libSDL3.so", RTLD_NOLOAD);
    SET_DLSYM_PTR(sdlLib, SDL_GL_SetAttribute);
    SET_DLSYM_PTR(sdlLib, SDL_GL_GetAttribute);
    if (SDL_GL_SetAttribute_p == NULL) return;

    int majorVersion = sdlGlesMajorVersion();
    SDL_GL_SetAttribute_p(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute_p(SDL_GL_CONTEXT_MAJOR_VERSION, majorVersion);

    if (majorVersion == 2) {
        SDL_GL_SetAttribute_p(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    }

    // GLES 不使用桌面 core profile 的 forward-compatible 标志，其余请求保持不变
    if (SDL_GL_GetAttribute_p != NULL) {
        int flags = 0;
        if (SDL_GL_GetAttribute_p(SDL_GL_CONTEXT_FLAGS, &flags) &&
            (flags & SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG) != 0) {
            SDL_GL_SetAttribute_p(SDL_GL_CONTEXT_FLAGS, flags & ~SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
        }
    }
    sForcedEsProfile = true;
}

// --- Android 单窗口约束下的主窗口复用 ---

// RenderPearl 的隐藏工具窗口持有 GL 上下文，不能直接销毁；
// 后续创建请求复用首个真实窗口，并用逻辑引用计数延迟销毁。
// 复用时同步尺寸与可见状态，避免窗口停留于隐藏或 1x1 导致黑屏。
static SDL_Window *reusePrimaryWindow(int w, int h, bool hidden, bool isVulkan) {
    if (isVulkan != sPrimaryWindowIsVulkan) {
        LOG_TO_W("SDL_Hook: reusing primary window %p with mismatched API (existing=%s, requested=%s)",
                 sPrimaryWindow,
                 sPrimaryWindowIsVulkan ? "Vulkan" : "GL",
                 isVulkan ? "Vulkan" : "GL");
    }
    ++sPrimaryWindowRefs;
    void *sdlLib = dlopen("libSDL3.so", RTLD_NOLOAD);
    if (sdlLib != NULL) {
        if (w > 0 && h > 0) {
            SET_DLSYM_PTR(sdlLib, SDL_SetWindowSize);
            if (SDL_SetWindowSize_p != NULL) {
                SDL_SetWindowSize_p(sPrimaryWindow, w, h);
            }
        }
        if (!hidden) {
            SET_DLSYM_PTR(sdlLib, SDL_ShowWindow);
            if (SDL_ShowWindow_p != NULL) {
                SDL_ShowWindow_p(sPrimaryWindow);
            }
        }
    }
    LOG_TO_I("SDL_Hook: reusing primary window %p, refs=%u, size=%dx%d, hidden=%d, vulkan=%d",
             sPrimaryWindow, sPrimaryWindowRefs, w, h, hidden ? 1 : 0, isVulkan ? 1 : 0);
    return sPrimaryWindow;
}

static SDL_Window *custom_SDL_CreateWindow_Func(const char *title, int w, int h, SDL_WindowFlags flags) {
    bool isVulkan = (flags & SDL_WINDOW_VULKAN) != 0;
    bool isHidden = (flags & SDL_WINDOW_HIDDEN) != 0;
    forceEglProfileEs(isVulkan);
    const bool reuse = shouldReusePrimaryWindow();
    LOG_TO_I("SDL_Hook: CreateWindow(%dx%d, flags=0x%llx, vulkan=%d, hidden=%d), reuse=%s",
             w, h, (unsigned long long) flags, isVulkan ? 1 : 0, isHidden ? 1 : 0,
             reuse ? "enabled" : "disabled");
    if (reuse && sPrimaryWindow != NULL) {
        SDL_Window *reused = reusePrimaryWindow(w, h, isHidden, isVulkan);
        BYTEHOOK_POP_STACK();
        return reused;
    }
    SDL_Window *wnd = BYTEHOOK_CALL_PREV(custom_SDL_CreateWindow_Func, SDL_CreateWindow_t, title, w, h, flags);
    if (reuse && wnd != NULL) {
        sPrimaryWindow = wnd;
        sPrimaryWindowRefs = 1;
        sPrimaryWindowIsVulkan = isVulkan;
        sdlBridgeSetPrimaryWindow(wnd);
    }
    BYTEHOOK_POP_STACK();
    return wnd;
}

static SDL_Window *custom_SDL_CreateWindowWithProperties_Func(uint32_t props) {
    bool isVulkan = isPropsVulkan(props);
    bool isHidden = isPropsHidden(props);
    int w = 0, h = 0;
    getPropsSize(props, &w, &h);
    forceEglProfileEs(isVulkan);
    const bool reuse = shouldReusePrimaryWindow();
    LOG_TO_I("SDL_Hook: CreateWindowWithProperties(%dx%d, vulkan=%d, hidden=%d), reuse=%s",
             w, h, isVulkan ? 1 : 0, isHidden ? 1 : 0,
             reuse ? "enabled" : "disabled");
    if (reuse && sPrimaryWindow != NULL) {
        SDL_Window *reused = reusePrimaryWindow(w, h, isHidden, isVulkan);
        BYTEHOOK_POP_STACK();
        return reused;
    }
    SDL_Window *wnd = BYTEHOOK_CALL_PREV(custom_SDL_CreateWindowWithProperties_Func, SDL_CreateWindowWithProperties_t, props);
    if (reuse && wnd != NULL) {
        sPrimaryWindow = wnd;
        sPrimaryWindowRefs = 1;
        sPrimaryWindowIsVulkan = isVulkan;
        sdlBridgeSetPrimaryWindow(wnd);
    }
    BYTEHOOK_POP_STACK();
    return wnd;
}

// ---------- dlsym 层代理 ----------
// LWJGL 经 dlopen+dlsym 取得的函数不经过 GOT，bytehook 的 hook_all 无法覆盖。
// 这些代理直接调用缓存的真实函数，并复用窗口、引用计数和启动器集成状态。
// 参考 FCL-Team/FoldCraftLauncher（https://github.com/FCL-Team/FoldCraftLauncher/blob/e398181caaccf186247057dfa1ba0cf4e5cbc83e/FCL/src/main/jni/native_hooks/sdl_hook.c）

typedef bool (*sdlInitSubSystem_t)(SDL_InitFlags);
typedef SDL_Window *(*sdlCreateWindow_t)(const char *, int, int, SDL_WindowFlags);
typedef SDL_Window *(*sdlCreateWindowWithProperties_t)(uint32_t);
typedef void (*sdlDestroyWindow_t)(SDL_Window *);
typedef SDL_Window *(*sdlGetWindowFromEvent_t)(const void *);
typedef SDL_Window *(*sdlGetWindowFromID_t)(uint32_t);
typedef void *(*sdlLoadObject_t)(const char *);
typedef void *(*sdlLoadFunction_t)(void *, const char *);
typedef void *(*sdlEglGetProcAddress_t)(const char *);
typedef void *(*sdlGlGetProcAddress_t)(const char *);
typedef void (*sdlUnloadObject_t)(void *);

static sdlInitSubSystem_t realSdlInitSubSystem = NULL;
static sdlCreateWindow_t realSdlCreateWindow = NULL;
static sdlCreateWindowWithProperties_t realSdlCreateWindowWithProperties = NULL;
static sdlDestroyWindow_t realSdlDestroyWindow = NULL;
static sdlGetWindowFromEvent_t realSdlGetWindowFromEvent = NULL;
static sdlGetWindowFromID_t realSdlGetWindowFromID = NULL;
static sdlLoadObject_t realSdlLoadObject = NULL;
static sdlLoadFunction_t realSdlLoadFunction = NULL;
static sdlEglGetProcAddress_t realSdlEglGetProcAddress = NULL;
static sdlGlGetProcAddress_t realSdlGlGetProcAddress = NULL;
static sdlUnloadObject_t realSdlUnloadObject = NULL;

static bool proxy_SDL_InitSubSystem(SDL_InitFlags flags) {
    if (!sdlInitSubSystemPrepare(flags)) return false;
    bool r = realSdlInitSubSystem(flags);
    if (!r) {
        SET_DLSYM_PTR(dlopen("libSDL3.so", RTLD_NOLOAD), SDL_GetError);
        LOG_TO_E("SDL_Hook: SDL_InitSubsystem Error: %s", SDL_GetError_p());
    }
    return r;
}

static SDL_Window *proxy_SDL_CreateWindow(const char *title, int w, int h, SDL_WindowFlags flags) {
    bool isVulkan = (flags & SDL_WINDOW_VULKAN) != 0;
    bool isHidden = (flags & SDL_WINDOW_HIDDEN) != 0;
    forceEglProfileEs(isVulkan);
    if (shouldReusePrimaryWindow() && sPrimaryWindow != NULL) {
        return reusePrimaryWindow(w, h, isHidden, isVulkan);
    }
    SDL_Window *window = realSdlCreateWindow(title, w, h, flags);
    if (window != NULL && shouldReusePrimaryWindow()) {
        sPrimaryWindow = window;
        sPrimaryWindowRefs = 1;
        sPrimaryWindowIsVulkan = isVulkan;
        sdlBridgeSetPrimaryWindow(window);
    }
    return window;
}

static SDL_Window *proxy_SDL_CreateWindowWithProperties(uint32_t props) {
    bool isVulkan = isPropsVulkan(props);
    bool isHidden = isPropsHidden(props);
    int w = 0, h = 0;
    getPropsSize(props, &w, &h);
    forceEglProfileEs(isVulkan);
    if (shouldReusePrimaryWindow() && sPrimaryWindow != NULL) {
        return reusePrimaryWindow(w, h, isHidden, isVulkan);
    }
    SDL_Window *window = realSdlCreateWindowWithProperties(props);
    if (window != NULL && shouldReusePrimaryWindow()) {
        sPrimaryWindow = window;
        sPrimaryWindowRefs = 1;
        sPrimaryWindowIsVulkan = isVulkan;
        sdlBridgeSetPrimaryWindow(window);
    }
    return window;
}

static void proxy_SDL_DestroyWindow(SDL_Window *window) {
    if (releasePrimaryWindow(window)) realSdlDestroyWindow(window);
}

static SDL_Window *proxy_SDL_GetWindowFromEvent(const void *event) {
    SDL_Window *window = realSdlGetWindowFromEvent(event);
    if (window != NULL) {
        sdlLastEventWindow = window;
    } else if (sdlLastEventWindow != NULL) {
        window = sdlLastEventWindow;
    }
    return window;
}

static SDL_Window *proxy_SDL_GetWindowFromID(uint32_t id) {
    SDL_Window *window = realSdlGetWindowFromID(id);
    if (window != NULL) {
        sdlLastEventWindow = window;
    } else if (sdlLastEventWindow != NULL) {
        window = sdlLastEventWindow;
    }
    return window;
}

static void *proxy_SDL_LoadObject(const char *path) {
    void *sharedVk = resolveSharedVulkanHandle(path);
    if (sharedVk != NULL) return sharedVk;
    return realSdlLoadObject(path);
}

static void *proxy_SDL_LoadFunction(void *handle, const char *name) {
    return injectEglProxy(name, realSdlLoadFunction(handle, name));
}

static void *proxy_SDL_EGL_GetProcAddress(const char *proc) {
    return injectEglProxy(proc, realSdlEglGetProcAddress(proc));
}

static void *proxy_SDL_GL_GetProcAddress(const char *proc) {
    return injectEglProxy(proc, realSdlGlGetProcAddress(proc));
}

static void proxy_SDL_UnloadObject(void *handle) {
    const char *vkptr = getenv("VULKAN_PTR");
    if (vkptr != NULL && vkptr[0] != '\0') {
        void *vulkanHandle = (void *) (uintptr_t) strtoull(vkptr, NULL, 16);
        if (handle == vulkanHandle) return;
    }
    realSdlUnloadObject(handle);
}

void create_sdl_hooks(bytehook_stub_t (*bytehook_hook_all_p)(const char *callee_path_name, const char *sym_name, void *new_func,
                                                             bytehook_hooked_t hooked, void *hooked_arg)) {
    // NULL 使 hook_all 在所有依赖中查找 SDL 符号
    bytehook_stub_t stub_SDL_InitSubSystem = bytehook_hook_all_p(NULL, "SDL_InitSubSystem", &custom_SDL_InitSubSystem_Func, NULL, NULL);
    bytehook_stub_t stub_SDL_GetWindowFromEvent = bytehook_hook_all_p(NULL, "SDL_GetWindowFromEvent", &custom_SDL_GetWindowFromEvent_Func, NULL, NULL);
    bytehook_stub_t stub_SDL_GetWindowFromID = bytehook_hook_all_p(NULL, "SDL_GetWindowFromID", &custom_SDL_GetWindowFromID_Func, NULL, NULL);
    // 两种 SDL3 窗口创建入口都先应用 ES 配置
    bytehook_stub_t stub_SDL_CreateWindow = bytehook_hook_all_p(NULL, "SDL_CreateWindow", &custom_SDL_CreateWindow_Func, NULL, NULL);
    bytehook_stub_t stub_SDL_CreateWindowWithProperties = bytehook_hook_all_p(NULL, "SDL_CreateWindowWithProperties", &custom_SDL_CreateWindowWithProperties_Func, NULL, NULL);
    // SDL_LoadFunction 的 EGL 解析结果注入兼容代理
    bytehook_stub_t stub_SDL_LoadFunction = bytehook_hook_all_p(NULL, "SDL_LoadFunction", &custom_SDL_LoadFunction_Func, NULL, NULL);
    // 覆盖可能绕过 SDL_LoadFunction 的 EGL / GL 解析入口
    bytehook_stub_t stub_SDL_EGLGetProcAddress = bytehook_hook_all_p(NULL, "SDL_EGL_GetProcAddress", &custom_SDL_EGLGetProcAddress_Func, NULL, NULL);
    bytehook_stub_t stub_SDL_GLGetProcAddress = bytehook_hook_all_p(NULL, "SDL_GL_GetProcAddress", &custom_SDL_GLGetProcAddress_Func, NULL, NULL);
    // Vulkan 加载器一致性：SDL 侧改用启动器重定向的加载器句柄
    bytehook_stub_t stub_SDL_LoadObject = bytehook_hook_all_p(NULL, "SDL_LoadObject", &custom_SDL_LoadObject_Func, NULL, NULL);
    bytehook_stub_t stub_SDL_UnloadObject = bytehook_hook_all_p(NULL, "SDL_UnloadObject", &custom_SDL_UnloadObject_Func, NULL, NULL);
    // 跟踪主窗口销毁并配合逻辑引用计数
    bytehook_stub_t stub_SDL_DestroyWindow = bytehook_hook_all_p(NULL, "SDL_DestroyWindow", &custom_SDL_DestroyWindow_Func, NULL, NULL);
    LOG_TO_I("SDL_Hook: Successfully initialized SDL hooks, stubs: InitSubSystem=%p GetWindowFromEvent=%p GetWindowFromID=%p LoadFunction=%p EGLGetProcAddress=%p GLGetProcAddress=%p CreateWindow=%p CreateWindowWithProps=%p LoadObject=%p UnloadObject=%p DestroyWindow=%p", stub_SDL_InitSubSystem, stub_SDL_GetWindowFromEvent, stub_SDL_GetWindowFromID, stub_SDL_LoadFunction, stub_SDL_EGLGetProcAddress, stub_SDL_GLGetProcAddress, stub_SDL_CreateWindow, stub_SDL_CreateWindowWithProperties, stub_SDL_LoadObject, stub_SDL_UnloadObject, stub_SDL_DestroyWindow);
}

// 将 dlsym 解析出的 SDL / MobileGlues 符号替换为代理；NULL 表示不拦截
void *sdlDlsymProxy(const char *symbol, void *real) {
    if (strcmp(symbol, "SDL_InitSubSystem") == 0) {
        if (realSdlInitSubSystem == NULL) realSdlInitSubSystem = (sdlInitSubSystem_t) real;
        return (void *) proxy_SDL_InitSubSystem;
    }
    if (strcmp(symbol, "SDL_CreateWindow") == 0) {
        if (realSdlCreateWindow == NULL) realSdlCreateWindow = (sdlCreateWindow_t) real;
        return (void *) proxy_SDL_CreateWindow;
    }
    if (strcmp(symbol, "SDL_CreateWindowWithProperties") == 0) {
        if (realSdlCreateWindowWithProperties == NULL) realSdlCreateWindowWithProperties = (sdlCreateWindowWithProperties_t) real;
        return (void *) proxy_SDL_CreateWindowWithProperties;
    }
    if (strcmp(symbol, "SDL_DestroyWindow") == 0) {
        if (realSdlDestroyWindow == NULL) realSdlDestroyWindow = (sdlDestroyWindow_t) real;
        return (void *) proxy_SDL_DestroyWindow;
    }
    if (strcmp(symbol, "SDL_GetWindowFromEvent") == 0) {
        if (realSdlGetWindowFromEvent == NULL) realSdlGetWindowFromEvent = (sdlGetWindowFromEvent_t) real;
        return (void *) proxy_SDL_GetWindowFromEvent;
    }
    if (strcmp(symbol, "SDL_GetWindowFromID") == 0) {
        if (realSdlGetWindowFromID == NULL) realSdlGetWindowFromID = (sdlGetWindowFromID_t) real;
        return (void *) proxy_SDL_GetWindowFromID;
    }
    if (strcmp(symbol, "SDL_LoadObject") == 0) {
        if (realSdlLoadObject == NULL) realSdlLoadObject = (sdlLoadObject_t) real;
        return (void *) proxy_SDL_LoadObject;
    }
    if (strcmp(symbol, "SDL_LoadFunction") == 0) {
        if (realSdlLoadFunction == NULL) realSdlLoadFunction = (sdlLoadFunction_t) real;
        return (void *) proxy_SDL_LoadFunction;
    }
    if (strcmp(symbol, "SDL_EGL_GetProcAddress") == 0) {
        if (realSdlEglGetProcAddress == NULL) realSdlEglGetProcAddress = (sdlEglGetProcAddress_t) real;
        return (void *) proxy_SDL_EGL_GetProcAddress;
    }
    if (strcmp(symbol, "SDL_GL_GetProcAddress") == 0) {
        if (realSdlGlGetProcAddress == NULL) realSdlGlGetProcAddress = (sdlGlGetProcAddress_t) real;
        return (void *) proxy_SDL_GL_GetProcAddress;
    }
    if (strcmp(symbol, "SDL_UnloadObject") == 0) {
        if (realSdlUnloadObject == NULL) realSdlUnloadObject = (sdlUnloadObject_t) real;
        return (void *) proxy_SDL_UnloadObject;
    }
    if (strcmp(symbol, "eglGetProcAddress") == 0) {
        if (real != NULL && real != (void *) proxy_mgEglGetProcAddress && isMobileGluesSymbol(real)) {
            if (sOrigMgEglGetProcAddress == NULL) {
                sOrigMgEglGetProcAddress = (eglGetProcAddress_t) real;
            }
            return (void *) proxy_mgEglGetProcAddress;
        }
        return NULL;
    }
    if (strcmp(symbol, "glShaderSource") == 0) {
        void *wrapped = maybeWrapGlShaderSource(symbol, real);
        return wrapped != real ? wrapped : NULL;
    }
    return NULL;
}
