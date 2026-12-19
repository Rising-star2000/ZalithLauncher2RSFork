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

import com.google.gson.annotations.SerializedName
import com.movtery.zalithlauncher.R
import com.movtery.zalithlauncher.game.plugin.driver.DriverGpu
import com.movtery.zalithlauncher.game.version.installed.GraphicsApi
import com.movtery.zalithlauncher.game.version.installed.utils.isBiggerVer
import com.movtery.zalithlauncher.game.version.installed.utils.isLowerVer
import com.movtery.zalithlauncher.utils.device.DeviceGpuProfile
import com.movtery.zalithlauncher.utils.device.GpuVendor
import com.movtery.zalithlauncher.utils.device.OpenGlesCapabilities
import com.movtery.zalithlauncher.utils.device.VulkanCapabilities
import com.movtery.zalithlauncher.utils.device.normalizeMcVersion
import com.movtery.zalithlauncher.utils.device.supportFor

enum class GraphicsBackendKind(val displayName: String) {
    NATIVE_VULKAN_SYSTEM("Native Vulkan (System Driver)"),
    CUSTOM_VULKAN_DRIVER("Custom Vulkan Driver"),
    MOBILEGL_PLUGIN("MobileGL (Plugin)"),
    MOBILEGLUES_OPENGL("MobileGlues (OpenGL -> ANGLE/GLES)"),
    KOPPER_ZINK("Kopper Zink (Mesa)"),
    LEGACY_GLES("Legacy GLES Renderer")
}

enum class BackendSelectionMode(
    val displayNameRes: Int,
    val summaryRes: Int
) {
    @SerializedName("AUTO")
    AUTO(
        R.string.settings_renderer_backend_mode_auto,
        R.string.settings_renderer_backend_mode_auto_summary
    ),

    @SerializedName("MANUAL")
    MANUAL(
        R.string.settings_renderer_backend_mode_manual,
        R.string.settings_renderer_backend_mode_manual_summary
    )
}

enum class BackendCompatibilityStatus(val displayName: String) {
    VERIFIED("Verified Compatible"),
    COMPATIBLE_WITH_CAVEATS("Compatible (With Caveats)"),
    INCOMPATIBLE("Incompatible"),
    UNAVAILABLE("Unavailable");

    val isUsable: Boolean
        get() = this == VERIFIED || this == COMPATIBLE_WITH_CAVEATS
}

data class RendererCandidate(
    val uniqueId: String,
    val rendererId: String,
    val name: String,
    val library: String,
    val isPlugin: Boolean,
    val mesaBased: Boolean,
    val needsZinkDriverOverride: Boolean,
    val minMCVersion: String?,
    val maxMCVersion: String?
) {
    val isMobileGlues: Boolean
        get() = rendererId == "opengles3_mobileglues" ||
            library.contains("mobileglues", ignoreCase = true)

    /**
     * MobileGL (plugin) is tracked completely independently from MobileGlues.
     */
    val isMobileGlPlugin: Boolean
        get() = isPlugin && !isMobileGlues && (
            rendererId.contains("mobilegl", ignoreCase = true) ||
                name.contains("mobilegl", ignoreCase = true) ||
                library.contains("mobilegl", ignoreCase = true)
            )

    val isKopperZink: Boolean
        get() = needsZinkDriverOverride || rendererId == "opengles3_desktopgl_zink_kopper"
}

data class DriverCandidate(
    val id: String,
    val name: String,
    val lib: String,
    val gpu: DriverGpu,
    val isLauncherBuiltin: Boolean
) {
    fun matchesGpu(gpuProfile: DeviceGpuProfile?): Boolean {
        if (gpu == DriverGpu.ANY) return true
        val vendor = gpuProfile?.vendor ?: return false
        return when (gpu) {
            DriverGpu.MALI -> vendor == GpuVendor.ARM_MALI
            DriverGpu.ADRENO -> vendor == GpuVendor.QUALCOMM_ADRENO
            DriverGpu.ANY -> true
        }
    }
}

data class DetectedGraphicsMods(
    val hasFabricApi: Boolean = false,
    val hasSodium: Boolean = false,
    val hasIris: Boolean = false
)

data class BackendEvaluation(
    val kind: GraphicsBackendKind,
    val displayName: String,
    val rendererId: String?,
    val driverId: String?,
    val graphicsApi: GraphicsApi,
    val status: BackendCompatibilityStatus,
    val reason: String,
    val failureDetails: List<String> = emptyList(),
    val preferSystemDriver: Boolean = true,
    val priority: Int = 0
)

data class BackendResolution(
    val selected: BackendEvaluation?,
    val evaluations: List<BackendEvaluation>,
    val usedFallback: Boolean,
    val fallbackReason: String?,
    val modNotes: List<String>,
    val fatalErrorMessage: String?
)

data class BackendEvaluationInput(
    val mcVersion: String,
    val hasVulkanBackend: Boolean,
    val mode: BackendSelectionMode,
    val requestedGraphicsApi: GraphicsApi,
    val requestedRendererId: String,
    val requestedDriverId: String,
    val requestedPreferSystemDriver: Boolean,
    val gpuProfile: DeviceGpuProfile?,
    val glesCapabilities: OpenGlesCapabilities?,
    val systemVulkanCaps: VulkanCapabilities?,
    val customVulkanCaps: VulkanCapabilities?,
    val customDriver: DriverCandidate?,
    val renderers: List<RendererCandidate>,
    val detectedMods: DetectedGraphicsMods = DetectedGraphicsMods(),
    val failedBackendKeys: Set<String> = emptySet()
)

/**
 * Pure, deterministic graphics backend compatibility evaluator and selector.
 * Distinguishes Vulkan system driver, custom Vulkan drivers (e.g. PanVK/Turnip),
 * MobileGL plugins, MobileGlues, Kopper Zink, and legacy GLES renderers independently.
 */
object GraphicsBackendManager {
    fun backendKey(kind: GraphicsBackendKind, rendererId: String?): String =
        "${kind.name}:${rendererId.orEmpty()}"

    fun resolve(input: BackendEvaluationInput): BackendResolution {
        val normalizedVer = normalizeMcVersion(input.mcVersion)
        val modNotes = buildModNotes(normalizedVer, input.detectedMods, input.gpuProfile)
        val evaluations = evaluateAll(input, normalizedVer)

        return when (input.mode) {
            BackendSelectionMode.AUTO -> resolveAuto(input, evaluations, modNotes)
            BackendSelectionMode.MANUAL -> resolveManual(input, evaluations, modNotes)
        }
    }

    fun evaluateAll(
        input: BackendEvaluationInput,
        normalizedVer: String = normalizeMcVersion(input.mcVersion)
    ): List<BackendEvaluation> {
        val results = mutableListOf<BackendEvaluation>()
        val isModern26_2Plus = input.hasVulkanBackend || !normalizedVer.isLowerVer("26.2")
        val is26_3Plus = !normalizedVer.isLowerVer("26.3")

        val preferredGlRenderer = findMobileGlues(input.renderers)
            ?: findMobileGlPlugin(input.renderers)
            ?: input.renderers.firstOrNull { isRendererVersionCompatible(it, normalizedVer) }

        // 1. Native System Vulkan Backend
        results += evaluateSystemVulkan(input, normalizedVer, isModern26_2Plus, preferredGlRenderer)

        // 2. Custom Vulkan Driver Plugin (e.g., PanVK on Mali, Turnip on Adreno)
        results += evaluateCustomVulkan(input, normalizedVer, isModern26_2Plus, preferredGlRenderer)

        // 3. MobileGL Plugin (independent from MobileGlues)
        input.renderers.filter { it.isMobileGlPlugin }.forEach { plugin ->
            results += evaluateMobileGlPlugin(plugin, input, normalizedVer, is26_3Plus)
        }

        // 4. MobileGlues (built-in OpenGL -> ANGLE/GLES translator)
        findMobileGlues(input.renderers)?.let { mg ->
            results += evaluateMobileGlues(mg, input, normalizedVer, is26_3Plus)
        }

        // 5. Kopper Zink (Mesa)
        input.renderers.filter { it.isKopperZink }.forEach { zink ->
            results += evaluateKopperZink(zink, input, normalizedVer)
        }

        // 6. Legacy GLES Renderers (Krypton Wrapper, GL4ES, Panfrost, VirGL, other plugins)
        input.renderers
            .filter { !it.isMobileGlues && !it.isMobileGlPlugin && !it.isKopperZink }
            .forEach { legacy ->
                results += evaluateLegacyRenderer(legacy, input, normalizedVer)
            }

        return results.sortedByDescending { it.priority }
    }

    private fun evaluateSystemVulkan(
        input: BackendEvaluationInput,
        normalizedVer: String,
        isModern26_2Plus: Boolean,
        fallbackRenderer: RendererCandidate?
    ): BackendEvaluation {
        if (!isModern26_2Plus) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM,
                displayName = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM.displayName,
                rendererId = fallbackRenderer?.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.UNAVAILABLE,
                reason = "Minecraft $normalizedVer does not include a native Vulkan backend (requires 26.2+).",
                priority = 0
            )
        }
        val caps = input.systemVulkanCaps ?: return BackendEvaluation(
            kind = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM,
            displayName = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM.displayName,
            rendererId = fallbackRenderer?.uniqueId,
            driverId = null,
            graphicsApi = GraphicsApi.VULKAN,
            status = BackendCompatibilityStatus.UNAVAILABLE,
            reason = "System Vulkan driver capability report is unavailable or failed to initialize.",
            priority = 0
        )

        val support = caps.supportFor(normalizedVer)
        if (!support.isSupported) {
            val details = support.requiredDiagnostics.map { "[${it.category.displayName}] ${it.name}: ${it.detail}" }
            val driverLabel = caps.driverSummary
            return BackendEvaluation(
                kind = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM,
                displayName = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM.displayName,
                rendererId = fallbackRenderer?.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "$driverLabel (Vulkan ${caps.versionString}) lacks required capabilities for Minecraft $normalizedVer.",
                failureDetails = details,
                priority = 0
            )
        }

        if (input.detectedMods.hasIris && normalizedVer.isLowerVer("26.4")) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM,
                displayName = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM.displayName,
                rendererId = fallbackRenderer?.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.COMPATIBLE_WITH_CAVEATS,
                reason = "Iris shaders are not supported on the Vulkan backend in Minecraft $normalizedVer; OpenGL is preferred.",
                priority = 55
            )
        }

        return BackendEvaluation(
            kind = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM,
            displayName = GraphicsBackendKind.NATIVE_VULKAN_SYSTEM.displayName,
            rendererId = fallbackRenderer?.uniqueId,
            driverId = null,
            graphicsApi = GraphicsApi.VULKAN,
            status = BackendCompatibilityStatus.VERIFIED,
            reason = "${caps.driverSummary} (Vulkan ${caps.versionString}) passed all checks for Minecraft $normalizedVer.",
            priority = 100
        )
    }

    private fun evaluateCustomVulkan(
        input: BackendEvaluationInput,
        normalizedVer: String,
        isModern26_2Plus: Boolean,
        fallbackRenderer: RendererCandidate?
    ): BackendEvaluation {
        val driver = input.customDriver
        if (!isModern26_2Plus) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER,
                displayName = driver?.let { "Custom Vulkan (${it.name})" } ?: GraphicsBackendKind.CUSTOM_VULKAN_DRIVER.displayName,
                rendererId = fallbackRenderer?.uniqueId,
                driverId = driver?.id,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.UNAVAILABLE,
                reason = "Minecraft $normalizedVer does not include a native Vulkan backend (requires 26.2+).",
                preferSystemDriver = false,
                priority = 0
            )
        }
        if (driver == null) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER,
                displayName = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER.displayName,
                rendererId = fallbackRenderer?.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.UNAVAILABLE,
                reason = "No custom Vulkan driver plugin selected.",
                preferSystemDriver = false,
                priority = 0
            )
        }
        if (!driver.matchesGpu(input.gpuProfile)) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER,
                displayName = "Custom Vulkan (${driver.name})",
                rendererId = fallbackRenderer?.uniqueId,
                driverId = driver.id,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "Driver '${driver.name}' targets GPU family '${driver.gpu.id}', which does not match ${input.gpuProfile?.summary() ?: "this device"}.",
                preferSystemDriver = false,
                priority = 0
            )
        }
        val caps = input.customVulkanCaps
        if (caps == null || !caps.usedCustomDriver) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER,
                displayName = "Custom Vulkan (${driver.name})",
                rendererId = fallbackRenderer?.uniqueId,
                driverId = driver.id,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.UNAVAILABLE,
                reason = "Custom driver '${driver.name}' failed to load or fell back to the system Vulkan loader.",
                preferSystemDriver = false,
                priority = 0
            )
        }
        val support = caps.supportFor(normalizedVer)
        if (!support.isSupported) {
            val details = support.requiredDiagnostics.map { "[${it.category.displayName}] ${it.name}: ${it.detail}" }
            return BackendEvaluation(
                kind = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER,
                displayName = "Custom Vulkan (${driver.name})",
                rendererId = fallbackRenderer?.uniqueId,
                driverId = driver.id,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "Custom driver '${driver.name}' (Vulkan ${caps.versionString}) lacks required capabilities for Minecraft $normalizedVer.",
                failureDetails = details,
                preferSystemDriver = false,
                priority = 0
            )
        }
        if (input.detectedMods.hasIris && normalizedVer.isLowerVer("26.4")) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER,
                displayName = "Custom Vulkan (${driver.name})",
                rendererId = fallbackRenderer?.uniqueId,
                driverId = driver.id,
                graphicsApi = GraphicsApi.VULKAN,
                status = BackendCompatibilityStatus.COMPATIBLE_WITH_CAVEATS,
                reason = "Iris shaders are not supported on the Vulkan backend in Minecraft $normalizedVer; OpenGL is preferred.",
                preferSystemDriver = false,
                priority = 50
            )
        }
        return BackendEvaluation(
            kind = GraphicsBackendKind.CUSTOM_VULKAN_DRIVER,
            displayName = "Custom Vulkan (${driver.name})",
            rendererId = fallbackRenderer?.uniqueId,
            driverId = driver.id,
            graphicsApi = GraphicsApi.VULKAN,
            status = BackendCompatibilityStatus.VERIFIED,
            reason = "Custom driver '${driver.name}' (Vulkan ${caps.versionString}) passed all checks for Minecraft $normalizedVer.",
            preferSystemDriver = false,
            priority = 90
        )
    }

    private fun evaluateMobileGlPlugin(
        plugin: RendererCandidate,
        input: BackendEvaluationInput,
        normalizedVer: String,
        is26_3Plus: Boolean
    ): BackendEvaluation {
        if (!isRendererVersionCompatible(plugin, normalizedVer)) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.MOBILEGL_PLUGIN,
                displayName = plugin.name,
                rendererId = plugin.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.OPENGL,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "Plugin '${plugin.name}' declares incompatible version range (${plugin.minMCVersion ?: "*"}..${plugin.maxMCVersion ?: "*"}) for Minecraft $normalizedVer.",
                priority = 0
            )
        }
        val gles = input.glesCapabilities
        if (gles != null && !gles.supportsGles30) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.MOBILEGL_PLUGIN,
                displayName = plugin.name,
                rendererId = plugin.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.OPENGL,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "Requires OpenGL ES 3.0+, but device reports OpenGL ES ${gles.versionString}.",
                priority = 0
            )
        }
        val glesCaveat = gles != null && !gles.supportsGles32
        val priority = if (input.detectedMods.hasIris) 95 else if (is26_3Plus) 82 else 75
        return BackendEvaluation(
            kind = GraphicsBackendKind.MOBILEGL_PLUGIN,
            displayName = plugin.name,
            rendererId = plugin.uniqueId,
            driverId = null,
            graphicsApi = GraphicsApi.OPENGL,
            status = if (glesCaveat) BackendCompatibilityStatus.COMPATIBLE_WITH_CAVEATS else BackendCompatibilityStatus.VERIFIED,
            reason = if (glesCaveat) {
                "MobileGL plugin is installed, though device reports OpenGL ES ${gles?.versionString} (< 3.2)."
            } else {
                "MobileGL plugin is installed and ready (independent from MobileGlues)."
            },
            priority = priority
        )
    }

    private fun evaluateMobileGlues(
        mg: RendererCandidate,
        input: BackendEvaluationInput,
        normalizedVer: String,
        is26_3Plus: Boolean
    ): BackendEvaluation {
        val gles = input.glesCapabilities
        if (gles != null && !gles.supportsGles30) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.MOBILEGLUES_OPENGL,
                displayName = "MobileGlues (OpenGL)",
                rendererId = mg.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.OPENGL,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "MobileGlues requires OpenGL ES 3.0+, but device reports OpenGL ES ${gles.versionString}.",
                priority = 0
            )
        }
        val isMali = input.gpuProfile?.isMaliFamily == true
        val priority = when {
            input.detectedMods.hasIris -> 92
            is26_3Plus -> 80
            else -> 72
        }
        val glesNote = gles?.let { "OpenGL ES ${it.versionString}" } ?: "OpenGL ES 3.x"
        val reason = when {
            isMali && is26_3Plus ->
                "Verified OpenGL fallback for Mali ($glesNote): uses Desktop OpenGL 4.0 over ANGLE-on-Vulkan and bypasses SFPEW."
            is26_3Plus ->
                "Verified OpenGL backend for Minecraft $normalizedVer ($glesNote) using Desktop OpenGL 4.0 with SFPEW bypassed."
            else ->
                "Compatible OpenGL backend ($glesNote) for Minecraft $normalizedVer."
        }
        return BackendEvaluation(
            kind = GraphicsBackendKind.MOBILEGLUES_OPENGL,
            displayName = "MobileGlues (OpenGL)",
            rendererId = mg.uniqueId,
            driverId = null,
            graphicsApi = GraphicsApi.OPENGL,
            status = if (gles != null && !gles.supportsGles32) {
                BackendCompatibilityStatus.COMPATIBLE_WITH_CAVEATS
            } else {
                BackendCompatibilityStatus.VERIFIED
            },
            reason = reason,
            priority = priority
        )
    }

    private fun evaluateKopperZink(
        zink: RendererCandidate,
        input: BackendEvaluationInput,
        normalizedVer: String
    ): BackendEvaluation {
        if (!isRendererVersionCompatible(zink, normalizedVer)) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.KOPPER_ZINK,
                displayName = zink.name,
                rendererId = zink.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.OPENGL,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "Kopper Zink does not support Minecraft $normalizedVer (max: ${zink.maxMCVersion ?: "26.2"}).",
                priority = 0
            )
        }
        val vkCaps = input.customVulkanCaps?.takeIf { it.usedCustomDriver } ?: input.systemVulkanCaps
        if (vkCaps == null || !vkCaps.isVersionSupported) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.KOPPER_ZINK,
                displayName = zink.name,
                rendererId = zink.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.OPENGL,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "Kopper Zink requires a Vulkan 1.2+ driver.",
                priority = 0
            )
        }
        val isMaliSystemDriver = input.gpuProfile?.isMaliFamily == true && !vkCaps.usedCustomDriver
        return BackendEvaluation(
            kind = GraphicsBackendKind.KOPPER_ZINK,
            displayName = zink.name,
            rendererId = zink.uniqueId,
            driverId = null,
            graphicsApi = GraphicsApi.OPENGL,
            status = if (isMaliSystemDriver) {
                BackendCompatibilityStatus.COMPATIBLE_WITH_CAVEATS
            } else {
                BackendCompatibilityStatus.VERIFIED
            },
            reason = if (isMaliSystemDriver) {
                "Mesa Zink over stock Mali Vulkan driver may suffer rendering glitches or device loss."
            } else {
                "Compatible via Vulkan ${vkCaps.versionString} (${vkCaps.driverSummary})."
            },
            priority = if (isMaliSystemDriver) 35 else 60
        )
    }

    private fun isLegacyGl2OnlyRenderer(renderer: RendererCandidate): Boolean {
        if (renderer.rendererId.startsWith("opengles2", ignoreCase = true)) return true
        val nameLower = renderer.name.lowercase()
        val libLower = renderer.library.lowercase()
        return nameLower.contains("gl4es") || nameLower.contains("holy") ||
            libLower.contains("gl4es") || libLower.contains("holy")
    }

    private fun evaluateLegacyRenderer(
        renderer: RendererCandidate,
        input: BackendEvaluationInput,
        normalizedVer: String
    ): BackendEvaluation {
        if (!normalizedVer.isLowerVer("26.2") && isLegacyGl2OnlyRenderer(renderer)) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.LEGACY_GLES,
                displayName = renderer.name,
                rendererId = renderer.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.OPENGL,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "Minecraft $normalizedVer requires OpenGL 3.3 Core Profile; ${renderer.name} only provides OpenGL 2.x / GLES 2.0.",
                priority = 0
            )
        }
        if (!isRendererVersionCompatible(renderer, normalizedVer)) {
            return BackendEvaluation(
                kind = GraphicsBackendKind.LEGACY_GLES,
                displayName = renderer.name,
                rendererId = renderer.uniqueId,
                driverId = null,
                graphicsApi = GraphicsApi.OPENGL,
                status = BackendCompatibilityStatus.INCOMPATIBLE,
                reason = "${renderer.name} does not support Minecraft $normalizedVer (supported max: ${renderer.maxMCVersion ?: "unknown"}).",
                priority = 0
            )
        }
        val isUserPreferred = renderer.uniqueId == input.requestedRendererId
        return BackendEvaluation(
            kind = GraphicsBackendKind.LEGACY_GLES,
            displayName = renderer.name,
            rendererId = renderer.uniqueId,
            driverId = null,
            graphicsApi = GraphicsApi.OPENGL,
            status = BackendCompatibilityStatus.COMPATIBLE_WITH_CAVEATS,
            reason = "Compatible legacy OpenGL ES renderer for Minecraft $normalizedVer.",
            priority = if (isUserPreferred && normalizedVer.isLowerVer("26.2")) 85 else 40
        )
    }

    private fun resolveAuto(
        input: BackendEvaluationInput,
        evaluations: List<BackendEvaluation>,
        modNotes: List<String>
    ): BackendResolution {
        val usable = evaluations.filter { it.status.isUsable }
        if (usable.isEmpty()) {
            val reasons = evaluations.take(5).joinToString("\n") { "• ${it.displayName}: ${it.reason}" }
            return BackendResolution(
                selected = null,
                evaluations = evaluations,
                usedFallback = false,
                fallbackReason = null,
                modNotes = modNotes,
                fatalErrorMessage = "No compatible graphics backend is available for Minecraft ${input.mcVersion}:\n$reasons"
            )
        }

        val nonFailed = usable.filter { backendKey(it.kind, it.rendererId) !in input.failedBackendKeys }
        val selected = nonFailed.firstOrNull() ?: usable.first()
        val higherSkipped = usable.firstOrNull()
        val skippedDueToFailure = nonFailed.isNotEmpty() &&
            higherSkipped != null &&
            backendKey(higherSkipped.kind, higherSkipped.rendererId) in input.failedBackendKeys

        val vulkanIncompatible = input.hasVulkanBackend &&
            evaluations.firstOrNull { it.kind == GraphicsBackendKind.NATIVE_VULKAN_SYSTEM }?.status == BackendCompatibilityStatus.INCOMPATIBLE

        val fallbackReason = when {
            skippedDueToFailure ->
                "Switched from ${higherSkipped.displayName} to ${selected.displayName} after previous launch failed or rendered a black screen."
            vulkanIncompatible && selected.graphicsApi == GraphicsApi.OPENGL ->
                "Native Vulkan failed compatibility checks; automatically fell back to ${selected.displayName}."
            else -> null
        }

        return BackendResolution(
            selected = selected,
            evaluations = evaluations,
            usedFallback = fallbackReason != null,
            fallbackReason = fallbackReason,
            modNotes = modNotes,
            fatalErrorMessage = null
        )
    }

    private fun resolveManual(
        input: BackendEvaluationInput,
        evaluations: List<BackendEvaluation>,
        modNotes: List<String>
    ): BackendResolution {
        val chosen = when {
            input.requestedGraphicsApi == GraphicsApi.VULKAN && !input.requestedPreferSystemDriver ->
                evaluations.firstOrNull { it.kind == GraphicsBackendKind.CUSTOM_VULKAN_DRIVER }
            input.requestedGraphicsApi == GraphicsApi.VULKAN ->
                evaluations.firstOrNull { it.kind == GraphicsBackendKind.NATIVE_VULKAN_SYSTEM }
            else ->
                evaluations.firstOrNull { it.rendererId == input.requestedRendererId && it.graphicsApi != GraphicsApi.VULKAN }
                    ?: evaluations.firstOrNull { it.kind == GraphicsBackendKind.MOBILEGLUES_OPENGL }
        }

        val isIncompatible = chosen == null || !chosen.status.isUsable
        val fallback = if (isIncompatible) {
            evaluations.firstOrNull { it.status.isUsable }
        } else null

        val warning = if (isIncompatible) {
            val chosenName = chosen?.displayName ?: input.requestedRendererId
            val reason = chosen?.reason ?: "Selected backend is unavailable."
            val suggestion = fallback?.let { " Recommended alternative: ${it.displayName}." }.orEmpty()
            "Manually selected backend '$chosenName' is incompatible: $reason$suggestion"
        } else null

        return BackendResolution(
            selected = chosen,
            evaluations = evaluations,
            usedFallback = false,
            fallbackReason = warning,
            modNotes = modNotes,
            fatalErrorMessage = if (chosen == null && fallback == null) warning else null
        )
    }

    private fun buildModNotes(
        normalizedVer: String,
        mods: DetectedGraphicsMods,
        gpuProfile: DeviceGpuProfile?
    ): List<String> = buildList {
        if (mods.hasIris && !normalizedVer.isLowerVer("26.2") && normalizedVer.isLowerVer("26.4")) {
            add("Iris shader mod detected on Minecraft $normalizedVer: requires OpenGL backend (Vulkan shader packs are not yet supported).")
        }
        if (mods.hasSodium && gpuProfile?.isMaliFamily == true && !normalizedVer.isLowerVer("26.2")) {
            add("Sodium detected on Mali GPU: ANGLE-on-Vulkan backend is recommended to avoid native GLES shader compilation errors.")
        }
        if (mods.hasFabricApi && gpuProfile?.isMaliFamily == true && !normalizedVer.isLowerVer("26.3")) {
            add("Fabric API detected on Minecraft $normalizedVer (Mali GPU): ensure Desktop OpenGL 4.0 and SFPEW bypass are active.")
        }
    }

    private fun findMobileGlues(renderers: List<RendererCandidate>): RendererCandidate? =
        renderers.firstOrNull { it.isMobileGlues }

    private fun findMobileGlPlugin(renderers: List<RendererCandidate>): RendererCandidate? =
        renderers.firstOrNull { it.isMobileGlPlugin }

    private fun isRendererVersionCompatible(renderer: RendererCandidate, normalizedVer: String): Boolean {
        val belowMin = renderer.minMCVersion?.let { normalizedVer.isLowerVer(it) } ?: false
        val aboveMax = renderer.maxMCVersion?.let { normalizedVer.isBiggerVer(it) } ?: false
        return !belowMin && !aboveMax
    }
}
