/*
 * Zalith Launcher 2
 * Copyright (C) 2025-2026 MovTery <movtery228@qq.com> and contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/gpl-3.0.txt>.
 */

package com.movtery.zalithlauncher.utils.device

import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.GLES20
import android.opengl.GLES30
import androidx.annotation.Keep
import com.movtery.zalithlauncher.utils.logging.Logger

private const val TAG = "OpenGlesCapabilities"

private val GLES_VERSION_REGEX = Regex("""OpenGL ES\s+(\d+)\.(\d+)""")

/**
 * Device OpenGL ES & EGL capabilities returned by the native probe or Android EGL14 fallback.
 */
@Keep
data class OpenGlesCapabilities(
    val vendor: String,
    val renderer: String,
    val version: String,
    val shadingLanguageVersion: String,
    val glesMajor: Int,
    val glesMinor: Int,
    val extensions: List<String>,
    val eglExtensions: List<String>,
    val maxTextureSize: Int,
    val maxUniformBlockSize: Int,
    val maxVertexAttribs: Int
) {
    private val extensionSet: Set<String> by lazy { extensions.toSet() }
    private val eglExtensionSet: Set<String> by lazy { eglExtensions.toSet() }

    val versionString: String
        get() = "$glesMajor.$glesMinor"

    val supportsGles30: Boolean
        get() = glesMajor > 3 || (glesMajor == 3 && glesMinor >= 0)

    val supportsGles32: Boolean
        get() = glesMajor > 3 || (glesMajor == 3 && glesMinor >= 2)

    val supportsMultiDrawIndirect: Boolean
        get() = "GL_EXT_multi_draw_indirect" in extensionSet

    val supportsBaseVertex: Boolean
        get() = "GL_EXT_draw_elements_base_vertex" in extensionSet ||
            "GL_OES_draw_elements_base_vertex" in extensionSet ||
            supportsGles32

    val supportsBufferStorage: Boolean
        get() = "GL_EXT_buffer_storage" in extensionSet

    val supportsFloatColorBuffer: Boolean
        get() = "GL_EXT_color_buffer_float" in extensionSet

    val supportsTextureBuffer: Boolean
        get() = "GL_EXT_texture_buffer" in extensionSet ||
            "GL_OES_texture_buffer" in extensionSet ||
            supportsGles32

    val supportsTimerQuery: Boolean
        get() = "GL_EXT_disjoint_timer_query" in extensionSet

    val supportsEglKhrCreateContext: Boolean
        get() = "EGL_KHR_create_context" in eglExtensionSet

    fun hasExtension(name: String): Boolean = name in extensionSet

    fun hasEglExtension(name: String): Boolean = name in eglExtensionSet
}

@Keep
object OpenGlesChecker {
    private var nativeLoaded: Boolean = false

    init {
        nativeLoaded = try {
            System.loadLibrary("vulkan_check")
            true
        } catch (e: UnsatisfiedLinkError) {
            Logger.warning(TAG, "Failed to load vulkan_check library for GLES probe", e)
            false
        }
    }

    @Volatile
    private var cachedCapabilities: OpenGlesCapabilities? = null

    /**
     * Queries the device OpenGL ES capabilities (cached after the first successful probe).
     */
    fun checkCapabilities(forceRefresh: Boolean = false): OpenGlesCapabilities? {
        if (!forceRefresh) {
            cachedCapabilities?.let { return it }
        }
        val probed = runNativeProbe() ?: runAndroidFallbackProbe()
        if (probed != null) {
            cachedCapabilities = probed
            Logger.info(
                TAG,
                "OpenGL ES probed: ${probed.vendor} | ${probed.renderer} | ${probed.version} " +
                    "(maxTex=${probed.maxTextureSize}, exts=${probed.extensions.size}, " +
                    "multiDrawIndirect=${probed.supportsMultiDrawIndirect}, bufferStorage=${probed.supportsBufferStorage})"
            )
        }
        return probed
    }

    private fun runNativeProbe(): OpenGlesCapabilities? {
        if (!nativeLoaded) return null
        return try {
            nativeCheckOpenGLES()
        } catch (e: UnsatisfiedLinkError) {
            Logger.warning(TAG, "nativeCheckOpenGLES unavailable, using EGL14 fallback", e)
            null
        } catch (e: Exception) {
            Logger.warning(TAG, "nativeCheckOpenGLES failed, using EGL14 fallback", e)
            null
        }
    }

    private fun runAndroidFallbackProbe(): OpenGlesCapabilities? {
        return runCatching {
            val eglDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
            if (eglDisplay == EGL14.EGL_NO_DISPLAY) return null
            if (!EGL14.eglInitialize(eglDisplay, null, 0, null, 0)) return null
            try {
                val eglExts = EGL14.eglQueryString(eglDisplay, EGL14.EGL_EXTENSIONS)
                    ?.split(Regex("\\s+"))
                    ?.filter { it.isNotBlank() }
                    ?: emptyList()

                val eglAttributesES3 = intArrayOf(
                    EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                    EGL14.EGL_RENDERABLE_TYPE, 0x0040, // EGL_OPENGL_ES3_BIT_KHR
                    EGL14.EGL_RED_SIZE, 8,
                    EGL14.EGL_GREEN_SIZE, 8,
                    EGL14.EGL_BLUE_SIZE, 8,
                    EGL14.EGL_ALPHA_SIZE, 8,
                    EGL14.EGL_NONE
                )
                val eglAttributesES2 = intArrayOf(
                    EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                    EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                    EGL14.EGL_NONE
                )
                val configs = arrayOfNulls<EGLConfig>(1)
                val numConfigs = IntArray(1)
                var tryEs3 = EGL14.eglChooseConfig(
                    eglDisplay, eglAttributesES3, 0, configs, 0, 1, numConfigs, 0
                ) && numConfigs[0] > 0
                if (!tryEs3) {
                    if (!EGL14.eglChooseConfig(
                            eglDisplay, eglAttributesES2, 0, configs, 0, 1, numConfigs, 0
                        ) || numConfigs[0] == 0
                    ) {
                        return null
                    }
                }
                val config = configs[0] ?: return null
                var context = if (tryEs3) {
                    EGL14.eglCreateContext(
                        eglDisplay, config, EGL14.EGL_NO_CONTEXT,
                        intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE), 0
                    )
                } else EGL14.EGL_NO_CONTEXT
                if (context == EGL14.EGL_NO_CONTEXT) {
                    tryEs3 = false
                    context = EGL14.eglCreateContext(
                        eglDisplay, config, EGL14.EGL_NO_CONTEXT,
                        intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE), 0
                    )
                }
                if (context == EGL14.EGL_NO_CONTEXT) return null

                val pbuffer = EGL14.eglCreatePbufferSurface(
                    eglDisplay, config,
                    intArrayOf(EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE), 0
                )
                val activeSurface = if (pbuffer != EGL14.EGL_NO_SURFACE) pbuffer else EGL14.EGL_NO_SURFACE
                try {
                    if (!EGL14.eglMakeCurrent(eglDisplay, activeSurface, activeSurface, context)) {
                        if (activeSurface != EGL14.EGL_NO_SURFACE &&
                            !EGL14.eglMakeCurrent(eglDisplay, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, context)
                        ) {
                            return null
                        }
                    }

                    val vendor = GLES20.glGetString(GLES20.GL_VENDOR).orEmpty()
                    val renderer = GLES20.glGetString(GLES20.GL_RENDERER).orEmpty()
                    val version = GLES20.glGetString(GLES20.GL_VERSION).orEmpty()
                    val glslVersion = GLES20.glGetString(GLES20.GL_SHADING_LANGUAGE_VERSION).orEmpty()

                    val versionMatch = GLES_VERSION_REGEX.find(version)
                    val major = versionMatch?.groupValues?.getOrNull(1)?.toIntOrNull() ?: if (tryEs3) 3 else 2
                    val minor = versionMatch?.groupValues?.getOrNull(2)?.toIntOrNull() ?: 0

                    val intBuf = IntArray(1)
                    GLES20.glGetIntegerv(GLES20.GL_MAX_TEXTURE_SIZE, intBuf, 0)
                    val maxTextureSize = intBuf[0]
                    GLES20.glGetIntegerv(GLES20.GL_MAX_VERTEX_ATTRIBS, intBuf, 0)
                    val maxVertexAttribs = intBuf[0]
                    val maxUniformBlockSize = if (major >= 3) {
                        GLES30.glGetIntegerv(GLES30.GL_MAX_UNIFORM_BLOCK_SIZE, intBuf, 0)
                        intBuf[0]
                    } else 0

                    val extensions = if (major >= 3) {
                        GLES30.glGetIntegerv(GLES30.GL_NUM_EXTENSIONS, intBuf, 0)
                        buildList(intBuf[0].coerceAtLeast(0)) {
                            for (i in 0 until intBuf[0]) {
                                GLES30.glGetStringi(GLES30.GL_EXTENSIONS, i)?.takeIf { it.isNotBlank() }?.let(::add)
                            }
                        }
                    } else {
                        GLES20.glGetString(GLES20.GL_EXTENSIONS)
                            ?.split(Regex("\\s+"))
                            ?.filter { it.isNotBlank() }
                            ?: emptyList()
                    }

                    OpenGlesCapabilities(
                        vendor = vendor,
                        renderer = renderer,
                        version = version,
                        shadingLanguageVersion = glslVersion,
                        glesMajor = major,
                        glesMinor = minor,
                        extensions = extensions,
                        eglExtensions = eglExts,
                        maxTextureSize = maxTextureSize,
                        maxUniformBlockSize = maxUniformBlockSize,
                        maxVertexAttribs = maxVertexAttribs
                    )
                } finally {
                    EGL14.eglMakeCurrent(eglDisplay, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
                    if (pbuffer != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(eglDisplay, pbuffer)
                    EGL14.eglDestroyContext(eglDisplay, context)
                }
            } finally {
                EGL14.eglTerminate(eglDisplay)
            }
        }.onFailure { e ->
            Logger.error(TAG, "Android EGL14 GLES probe failed", e)
        }.getOrNull()
    }

    @Keep
    @JvmStatic
    private external fun nativeCheckOpenGLES(): OpenGlesCapabilities?
}
