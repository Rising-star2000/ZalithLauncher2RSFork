//
// Native OpenGL ES capability probe for backend selection and diagnostics.
//

#include <jni.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <android/log.h>

#define GLES_CHECK_TAG "OpenGlesChecker"

#ifndef EGL_OPENGL_ES3_BIT_KHR
#define EGL_OPENGL_ES3_BIT_KHR 0x0040
#endif

static void parse_gles_version(const char *version_str, int *out_major, int *out_minor) {
    *out_major = 0;
    *out_minor = 0;
    if (!version_str) return;
    const char *p = strstr(version_str, "OpenGL ES ");
    if (p) {
        p += 10;
    } else {
        p = version_str;
    }
    int major = 0, minor = 0;
    if (sscanf(p, "%d.%d", &major, &minor) >= 1) {
        *out_major = major;
        *out_minor = minor;
    }
}

static void add_space_separated_tokens(JNIEnv *env, jobject list, jmethodID listAdd, const char *str) {
    if (!str || !*str) return;
    const char *p = str;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n') p++;
        size_t len = (size_t) (p - start);
        char *tok = (char *) malloc(len + 1);
        if (!tok) return;
        memcpy(tok, start, len);
        tok[len] = '\0';
        jstring jTok = (*env)->NewStringUTF(env, tok);
        free(tok);
        (*env)->CallBooleanMethod(env, list, listAdd, jTok);
        (*env)->DeleteLocalRef(env, jTok);
    }
}

JNIEXPORT jobject JNICALL
Java_com_movtery_zalithlauncher_utils_device_OpenGlesChecker_nativeCheckOpenGLES(
        JNIEnv *env,
        jclass clazz
) {
    (void) clazz;

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY) {
        __android_log_print(ANDROID_LOG_ERROR, GLES_CHECK_TAG, "eglGetDisplay failed");
        return NULL;
    }

    EGLint eglMajor = 0, eglMinor = 0;
    if (eglInitialize(display, &eglMajor, &eglMinor) != EGL_TRUE) {
        __android_log_print(ANDROID_LOG_ERROR, GLES_CHECK_TAG, "eglInitialize failed: 0x%04x", eglGetError());
        return NULL;
    }

    EGLint configAttribsES3[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_NONE
    };
    EGLint configAttribsES2[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_NONE
    };

    EGLConfig config = NULL;
    EGLint numConfigs = 0;
    int tryEs3 = 1;
    if (eglChooseConfig(display, configAttribsES3, &config, 1, &numConfigs) != EGL_TRUE || numConfigs == 0) {
        tryEs3 = 0;
        if (eglChooseConfig(display, configAttribsES2, &config, 1, &numConfigs) != EGL_TRUE || numConfigs == 0) {
            __android_log_print(ANDROID_LOG_ERROR, GLES_CHECK_TAG, "eglChooseConfig failed: 0x%04x", eglGetError());
            eglTerminate(display);
            return NULL;
        }
    }

    EGLContext context = EGL_NO_CONTEXT;
    if (tryEs3) {
        EGLint ctxAttribs3[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttribs3);
    }
    if (context == EGL_NO_CONTEXT) {
        EGLint ctxAttribs2[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttribs2);
    }
    if (context == EGL_NO_CONTEXT) {
        __android_log_print(ANDROID_LOG_ERROR, GLES_CHECK_TAG, "eglCreateContext failed: 0x%04x", eglGetError());
        eglTerminate(display);
        return NULL;
    }

    EGLint pbufferAttribs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    EGLSurface surface = eglCreatePbufferSurface(display, config, pbufferAttribs);
    EGLBoolean madeCurrent = EGL_FALSE;
    if (surface != EGL_NO_SURFACE) {
        madeCurrent = eglMakeCurrent(display, surface, surface, context);
    }
    if (!madeCurrent) {
        madeCurrent = eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context);
    }
    if (!madeCurrent) {
        __android_log_print(ANDROID_LOG_ERROR, GLES_CHECK_TAG, "eglMakeCurrent failed: 0x%04x", eglGetError());
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        eglDestroyContext(display, context);
        eglTerminate(display);
        return NULL;
    }

    const char *vendor = (const char *) glGetString(GL_VENDOR);
    const char *renderer = (const char *) glGetString(GL_RENDERER);
    const char *version = (const char *) glGetString(GL_VERSION);
    const char *glslVersion = (const char *) glGetString(GL_SHADING_LANGUAGE_VERSION);
    const char *eglExts = eglQueryString(display, EGL_EXTENSIONS);

    int glesMajor = 0, glesMinor = 0;
    parse_gles_version(version, &glesMajor, &glesMinor);

    GLint maxTextureSize = 0;
    GLint maxUniformBlockSize = 0;
    GLint maxVertexAttribs = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &maxVertexAttribs);
    if (glesMajor >= 3) {
        glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &maxUniformBlockSize);
    }

    jclass listClass = (*env)->FindClass(env, "java/util/ArrayList");
    jmethodID listInit = (*env)->GetMethodID(env, listClass, "<init>", "()V");
    jmethodID listAdd = (*env)->GetMethodID(env, listClass, "add", "(Ljava/lang/Object;)Z");

    jobject glExtList = (*env)->NewObject(env, listClass, listInit);
    typedef const GLubyte *(GL_APIENTRY *PFNGLGETSTRINGIPROC)(GLenum, GLuint);
    PFNGLGETSTRINGIPROC getStringi =
            glesMajor >= 3 ? (PFNGLGETSTRINGIPROC) eglGetProcAddress("glGetStringi") : NULL;
    if (getStringi != NULL) {
        GLint numExts = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &numExts);
        for (GLint i = 0; i < numExts; i++) {
            const char *ext = (const char *) getStringi(GL_EXTENSIONS, (GLuint) i);
            if (ext && *ext) {
                jstring jExt = (*env)->NewStringUTF(env, ext);
                (*env)->CallBooleanMethod(env, glExtList, listAdd, jExt);
                (*env)->DeleteLocalRef(env, jExt);
            }
        }
    } else {
        const char *glExts = (const char *) glGetString(GL_EXTENSIONS);
        add_space_separated_tokens(env, glExtList, listAdd, glExts);
    }

    jobject eglExtList = (*env)->NewObject(env, listClass, listInit);
    add_space_separated_tokens(env, eglExtList, listAdd, eglExts);

    jstring jVendor = (*env)->NewStringUTF(env, vendor ? vendor : "");
    jstring jRenderer = (*env)->NewStringUTF(env, renderer ? renderer : "");
    jstring jVersion = (*env)->NewStringUTF(env, version ? version : "");
    jstring jGlslVersion = (*env)->NewStringUTF(env, glslVersion ? glslVersion : "");

    jclass capClass = (*env)->FindClass(env, "com/movtery/zalithlauncher/utils/device/OpenGlesCapabilities");
    jmethodID capInit = (*env)->GetMethodID(
            env,
            capClass,
            "<init>",
            "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IILjava/util/List;Ljava/util/List;III)V"
    );

    jobject result = (*env)->NewObject(
            env,
            capClass,
            capInit,
            jVendor,
            jRenderer,
            jVersion,
            jGlslVersion,
            (jint) glesMajor,
            (jint) glesMinor,
            glExtList,
            eglExtList,
            (jint) maxTextureSize,
            (jint) maxUniformBlockSize,
            (jint) maxVertexAttribs
    );

    (*env)->DeleteLocalRef(env, jVendor);
    (*env)->DeleteLocalRef(env, jRenderer);
    (*env)->DeleteLocalRef(env, jVersion);
    (*env)->DeleteLocalRef(env, jGlslVersion);
    (*env)->DeleteLocalRef(env, glExtList);
    (*env)->DeleteLocalRef(env, eglExtList);
    (*env)->DeleteLocalRef(env, listClass);
    (*env)->DeleteLocalRef(env, capClass);

    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
    eglDestroyContext(display, context);
    eglTerminate(display);

    __android_log_print(ANDROID_LOG_INFO, GLES_CHECK_TAG,
                        "OpenGL ES probe complete: %s | %s | %s",
                        vendor ? vendor : "unknown",
                        renderer ? renderer : "unknown",
                        version ? version : "unknown");

    return result;
}
