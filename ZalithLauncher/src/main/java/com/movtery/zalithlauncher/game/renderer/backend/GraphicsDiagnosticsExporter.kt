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

package com.movtery.zalithlauncher.game.renderer.backend

import android.os.Build
import com.movtery.zalithlauncher.BuildConfig
import com.movtery.zalithlauncher.path.PathManager
import com.movtery.zalithlauncher.utils.device.DeviceGpuProfile
import com.movtery.zalithlauncher.utils.device.OpenGlesCapabilities
import com.movtery.zalithlauncher.utils.device.VulkanCapabilities
import com.movtery.zalithlauncher.utils.device.supportFor
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Formats and exports full graphics compatibility diagnostics for issue reports and hardware testing.
 */
object GraphicsDiagnosticsExporter {
    private val SHADER_OR_GL_ERROR_PATTERN = Regex(
        """(shader|compile|link|S0015|glGetError|eglCreateContext|eglSwapBuffers|SDL_Hook|RenderPearl|vulkan|vkCreate|DEVICE_LOST|SIGSEGV|no graphics adapters)""",
        RegexOption.IGNORE_CASE
    )

    fun buildReport(
        mcVersion: String,
        gpuProfile: DeviceGpuProfile?,
        glesCaps: OpenGlesCapabilities?,
        systemVulkanCaps: VulkanCapabilities?,
        customVulkanCaps: VulkanCapabilities?,
        resolution: BackendResolution?,
        maliProfile: MaliOptimizationProfile,
        latestLogFile: File? = null
    ): String = buildString {
        appendLine("=== Zalith Launcher 2 — Graphics Compatibility Report ===")
        appendLine("Timestamp: ${SimpleDateFormat("yyyy-MM-dd HH:mm:ss Z", Locale.US).format(Date())}")
        appendLine("Launcher: ${BuildConfig.VERSION_NAME} (${BuildConfig.VERSION_CODE})")
        appendLine("Target MC Version: $mcVersion")
        appendLine("Device: ${Build.MANUFACTURER} ${Build.MODEL} (Android ${Build.VERSION.RELEASE}, API ${Build.VERSION.SDK_INT})")
        appendLine("ABIs: ${Build.SUPPORTED_ABIS.joinToString()}")
        appendLine("GPU Profile: ${gpuProfile?.summary() ?: "Unknown"}")
        appendLine("Mali Profile: ${maliProfile.name} (effective: ${maliProfile.resolveFor(gpuProfile).name})")
        appendLine()

        appendLine("--- OpenGL ES Capabilities ---")
        if (glesCaps == null) {
            appendLine("Unavailable")
        } else {
            appendLine("Vendor: ${glesCaps.vendor}")
            appendLine("Renderer: ${glesCaps.renderer}")
            appendLine("Version: ${glesCaps.version}")
            appendLine("GLSL: ${glesCaps.shadingLanguageVersion}")
            appendLine("Max Texture Size: ${glesCaps.maxTextureSize}, Max UBO: ${glesCaps.maxUniformBlockSize}, Max Attribs: ${glesCaps.maxVertexAttribs}")
            appendLine("GL_EXT_multi_draw_indirect: ${glesCaps.supportsMultiDrawIndirect}")
            appendLine("GL_EXT_buffer_storage: ${glesCaps.supportsBufferStorage}")
            appendLine("BaseVertex: ${glesCaps.supportsBaseVertex}, TextureBuffer: ${glesCaps.supportsTextureBuffer}, TimerQuery: ${glesCaps.supportsTimerQuery}")
            appendLine("EGL_KHR_create_context: ${glesCaps.supportsEglKhrCreateContext}")
            appendLine("GL Extensions (${glesCaps.extensions.size}): ${glesCaps.extensions.joinToString()}")
        }
        appendLine()

        appendVulkanSection("System Vulkan Capabilities", systemVulkanCaps, mcVersion)
        if (customVulkanCaps != null) {
            appendVulkanSection("Custom Vulkan Capabilities", customVulkanCaps, mcVersion)
        }

        if (resolution != null) {
            appendLine("--- Backend Resolution ---")
            appendLine("Selected: ${resolution.selected?.displayName ?: "NONE"} (API=${resolution.selected?.graphicsApi?.name ?: "NONE"})")
            appendLine("Used Fallback: ${resolution.usedFallback}")
            resolution.fallbackReason?.let { appendLine("Fallback/Warning: $it") }
            resolution.fatalErrorMessage?.let { appendLine("Fatal Error: $it") }
            if (resolution.modNotes.isNotEmpty()) {
                appendLine("Mod Notes:")
                resolution.modNotes.forEach { appendLine("  - $it") }
            }
            appendLine("Evaluated Backends:")
            resolution.evaluations.forEach { eval ->
                appendLine("  [${eval.status.name}] ${eval.displayName}: ${eval.reason}")
                eval.failureDetails.forEach { d -> appendLine("      * $d") }
            }
            appendLine()
        }

        val mgConfig = File(PathManager.DIR_FILES_PRIVATE, "mobileglues/config.json")
        if (mgConfig.isFile) {
            appendLine("--- MobileGlues config.json ---")
            appendLine(runCatching { mgConfig.readText() }.getOrElse { "(unreadable: ${it.message})" })
            appendLine()
        }

        if (latestLogFile != null && latestLogFile.isFile) {
            appendLine("--- Recent Graphics/Shader Log Lines (${latestLogFile.name}) ---")
            runCatching {
                val matched = latestLogFile.useLines { lines ->
                    lines.filter { SHADER_OR_GL_ERROR_PATTERN.containsMatchIn(it) }
                        .toList()
                        .takeLast(80)
                }
                if (matched.isEmpty()) {
                    appendLine("(none)")
                } else {
                    matched.forEach { appendLine(it) }
                }
            }.onFailure {
                appendLine("(failed to read log: ${it.message})")
            }
        }
    }

    private fun StringBuilder.appendVulkanSection(
        title: String,
        caps: VulkanCapabilities?,
        mcVersion: String
    ) {
        appendLine("--- $title ---")
        if (caps == null) {
            appendLine("Unavailable")
            appendLine()
            return
        }
        appendLine("API Version: ${caps.versionString}")
        appendLine("Device: ${caps.deviceName.ifBlank { "unknown" }} (vendor=0x${caps.vendorId.toUInt().toString(16)}, device=0x${caps.deviceId.toUInt().toString(16)})")
        appendLine("Driver: ${caps.driverSummary} (custom=${caps.usedCustomDriver})")
        val support = caps.supportFor(mcVersion)
        appendLine("Minecraft $mcVersion Supported: ${support.isSupported}")
        if (support.diagnostics.isNotEmpty()) {
            appendLine("Diagnostics:")
            support.diagnostics.forEach { issue ->
                appendLine("  [${issue.level.name}][${issue.category.displayName}] ${issue.name}: ${issue.detail}")
            }
        }
        appendLine("Key Features: ${caps.features.entries.sortedBy { it.key }.joinToString { "${it.key}=${it.value}" }}")
        appendLine("Extensions (${caps.extensions.size}): ${caps.extensions.joinToString()}")
        appendLine()
    }

    fun exportToFile(report: String, mcVersion: String): File? {
        return runCatching {
            val dir = File(PathManager.DIR_CACHE, "diagnostics").apply { mkdirs() }
            val safeVer = mcVersion.replace(Regex("[^a-zA-Z0-9._-]"), "_")
            val file = File(dir, "graphics_report_${safeVer}_${System.currentTimeMillis()}.txt")
            file.writeText(report)
            file
        }.getOrNull()
    }
}
