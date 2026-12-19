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

import com.movtery.zalithlauncher.game.plugin.driver.DriverGpu
import com.movtery.zalithlauncher.game.version.installed.GraphicsApi
import com.movtery.zalithlauncher.utils.device.DeviceGpuProfile
import com.movtery.zalithlauncher.utils.device.OpenGlesCapabilities
import com.movtery.zalithlauncher.utils.device.VulkanCapabilities
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GraphicsBackendManagerTest {

    private val maliG615 = DeviceGpuProfile.classify(
        vendorName = "ARM",
        rendererName = "Mali-G615 MC6",
        socName = "Mediatek Dimensity 8350 Ultimate",
        androidApiLevel = 36
    )

    private val adreno750 = DeviceGpuProfile.classify(
        vendorName = "Qualcomm",
        rendererName = "Adreno (TM) 750",
        socName = "Snapdragon 8 Gen 3",
        androidApiLevel = 35
    )

    private val gles32 = OpenGlesCapabilities(
        vendor = "ARM",
        renderer = "Mali-G615 MC6",
        version = "OpenGL ES 3.2 v1.r49p1",
        shadingLanguageVersion = "OpenGL ES GLSL ES 3.20",
        glesMajor = 3,
        glesMinor = 2,
        extensions = listOf("GL_EXT_multi_draw_indirect", "GL_EXT_buffer_storage", "GL_EXT_texture_buffer"),
        eglExtensions = listOf("EGL_KHR_create_context"),
        maxTextureSize = 16384,
        maxUniformBlockSize = 65536,
        maxVertexAttribs = 16
    )

    private val gles20 = gles32.copy(
        version = "OpenGL ES 2.0",
        glesMajor = 2,
        glesMinor = 0,
        extensions = emptyList()
    )

    private val fullFeatures = mapOf(
        "multiDrawIndirect" to true,
        "fillModeNonSolid" to true,
        "drawIndirectFirstInstance" to true,
        "samplerAnisotropy" to true,
        "shaderDrawParameters" to true,
        "timelineSemaphore" to true,
        "hostQueryReset" to true,
        "synchronization2" to true,
        "dynamicRendering" to true,
        "vertexAttributeInstanceRateDivisor" to true
    )

    private val fullExtensions = listOf(
        "VK_KHR_dynamic_rendering",
        "VK_KHR_push_descriptor",
        "VK_KHR_synchronization2",
        "VK_EXT_vertex_attribute_divisor",
        "VK_KHR_swapchain"
    )

    private val maliStockVk = VulkanCapabilities(
        apiVersionMajor = 1,
        apiVersionMinor = 3,
        apiVersionPatch = 279,
        extensions = fullExtensions - "VK_KHR_push_descriptor",
        features = fullFeatures,
        usedCustomDriver = false,
        deviceName = "Mali-G615 MC6"
    )

    private val fullCustomVk = VulkanCapabilities(
        apiVersionMajor = 1,
        apiVersionMinor = 3,
        apiVersionPatch = 290,
        extensions = fullExtensions,
        features = fullFeatures,
        usedCustomDriver = true,
        deviceName = "Mali-G615 MC6 (PanVK)"
    )

    private val mobileGlues = RendererCandidate(
        uniqueId = "mg-uuid",
        rendererId = "opengles3_mobileglues",
        name = "MobileGlues",
        library = "libmobileglues.so",
        isPlugin = false,
        mesaBased = false,
        needsZinkDriverOverride = false,
        minMCVersion = null,
        maxMCVersion = null
    )

    private val mobileGlPlugin = RendererCandidate(
        uniqueId = "mobilegl-plugin-uuid",
        rendererId = "mobilegl_plugin",
        name = "MobileGL",
        library = "libMobileGL.so",
        isPlugin = true,
        mesaBased = false,
        needsZinkDriverOverride = false,
        minMCVersion = "1.17",
        maxMCVersion = null
    )

    private val krypton = RendererCandidate(
        uniqueId = "krypton-uuid",
        rendererId = "opengles3",
        name = "Krypton Wrapper",
        library = "libng_gl4es.so",
        isPlugin = false,
        mesaBased = false,
        needsZinkDriverOverride = false,
        minMCVersion = null,
        maxMCVersion = "26.3-snapshot-3"
    )

    private val kopperZink = RendererCandidate(
        uniqueId = "zink-uuid",
        rendererId = "opengles3_desktopgl_zink_kopper",
        name = "Kopper Zink",
        library = "libglxshim.so",
        isPlugin = false,
        mesaBased = true,
        needsZinkDriverOverride = true,
        minMCVersion = null,
        maxMCVersion = "26.3-snapshot-3"
    )

    private val defaultRenderers = listOf(krypton, kopperZink, mobileGlues)

    @Test
    fun autoModeOnMaliG615StockDriverFallsBackToMobileGluesOpenGLFor26_3() {
        val resolution = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.3",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.DEFAULT_OPENGL,
                requestedRendererId = krypton.uniqueId,
                requestedDriverId = "default turnip",
                requestedPreferSystemDriver = false,
                gpuProfile = maliG615,
                glesCapabilities = gles32,
                systemVulkanCaps = maliStockVk,
                customVulkanCaps = null,
                customDriver = DriverCandidate("turnip", "Turnip", "libvulkan_freedreno.so", DriverGpu.ADRENO, true),
                renderers = defaultRenderers
            )
        )

        assertNotNull(resolution.selected)
        assertEquals(GraphicsBackendKind.MOBILEGLUES_OPENGL, resolution.selected?.kind)
        assertEquals(GraphicsApi.OPENGL, resolution.selected?.graphicsApi)
        assertTrue(resolution.usedFallback)
        assertNull(resolution.fatalErrorMessage)
    }

    @Test
    fun autoModeSelectsVerifiedPanVkCustomDriverOnMaliG615() {
        val resolution = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.3",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.DEFAULT,
                requestedRendererId = mobileGlues.uniqueId,
                requestedDriverId = "panvk-mali",
                requestedPreferSystemDriver = false,
                gpuProfile = maliG615,
                glesCapabilities = gles32,
                systemVulkanCaps = maliStockVk,
                customVulkanCaps = fullCustomVk,
                customDriver = DriverCandidate("panvk-mali", "PanVK v11", "libvulkan_panfrost.so", DriverGpu.MALI, false),
                renderers = defaultRenderers
            )
        )

        assertEquals(GraphicsBackendKind.CUSTOM_VULKAN_DRIVER, resolution.selected?.kind)
        assertEquals(GraphicsApi.VULKAN, resolution.selected?.graphicsApi)
        assertFalse(resolution.selected!!.preferSystemDriver)
    }

    @Test
    fun irisModForcesOpenGLOverVerifiedVulkanOn26_3() {
        val fullSysVk = fullCustomVk.copy(usedCustomDriver = false)
        val resolution = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.3",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.VULKAN,
                requestedRendererId = mobileGlues.uniqueId,
                requestedDriverId = "turnip",
                requestedPreferSystemDriver = true,
                gpuProfile = adreno750,
                glesCapabilities = gles32,
                systemVulkanCaps = fullSysVk,
                customVulkanCaps = null,
                customDriver = null,
                renderers = defaultRenderers,
                detectedMods = DetectedGraphicsMods(hasFabricApi = true, hasSodium = true, hasIris = true)
            )
        )

        assertEquals(GraphicsBackendKind.MOBILEGLUES_OPENGL, resolution.selected?.kind)
        assertEquals(GraphicsApi.OPENGL, resolution.selected?.graphicsApi)
        assertTrue(resolution.modNotes.any { it.contains("Iris", ignoreCase = true) })
    }

    @Test
    fun mobileGlPluginAndMobileGluesAreEvaluatedIndependentlyWithFallback() {
        val withBoth = defaultRenderers + mobileGlPlugin
        val firstRun = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.3",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.OPENGL,
                requestedRendererId = mobileGlues.uniqueId,
                requestedDriverId = "default",
                requestedPreferSystemDriver = true,
                gpuProfile = maliG615,
                glesCapabilities = gles32,
                systemVulkanCaps = maliStockVk,
                customVulkanCaps = null,
                customDriver = null,
                renderers = withBoth
            )
        )
        assertEquals(GraphicsBackendKind.MOBILEGL_PLUGIN, firstRun.selected?.kind)

        // Simulate MobileGL plugin failing with black screen -> falls back to MobileGlues
        val mobileGlKey = GraphicsBackendManager.backendKey(GraphicsBackendKind.MOBILEGL_PLUGIN, mobileGlPlugin.uniqueId)
        val secondRun = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.3",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.OPENGL,
                requestedRendererId = mobileGlues.uniqueId,
                requestedDriverId = "default",
                requestedPreferSystemDriver = true,
                gpuProfile = maliG615,
                glesCapabilities = gles32,
                systemVulkanCaps = maliStockVk,
                customVulkanCaps = null,
                customDriver = null,
                renderers = withBoth,
                failedBackendKeys = setOf(mobileGlKey)
            )
        )
        assertEquals(GraphicsBackendKind.MOBILEGLUES_OPENGL, secondRun.selected?.kind)
        assertTrue(secondRun.usedFallback)
        assertTrue(secondRun.fallbackReason!!.contains("black screen", ignoreCase = true))
    }

    @Test
    fun nativeVulkanIsSelectedOnMc26_4WhenDriverSupportsCoreFeatures() {
        val resolution = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.4-snapshot-1",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.DEFAULT,
                requestedRendererId = mobileGlues.uniqueId,
                requestedDriverId = "default",
                requestedPreferSystemDriver = true,
                gpuProfile = maliG615,
                glesCapabilities = gles32,
                systemVulkanCaps = maliStockVk,
                customVulkanCaps = null,
                customDriver = null,
                renderers = defaultRenderers
            )
        )
        assertEquals(GraphicsBackendKind.NATIVE_VULKAN_SYSTEM, resolution.selected?.kind)
        assertEquals(GraphicsApi.VULKAN, resolution.selected?.graphicsApi)
    }

    @Test
    fun allBackendsUnavailableProducesClearFatalError() {
        val resolution = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.3",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.DEFAULT,
                requestedRendererId = krypton.uniqueId,
                requestedDriverId = "default",
                requestedPreferSystemDriver = true,
                gpuProfile = maliG615,
                glesCapabilities = gles20,
                systemVulkanCaps = maliStockVk,
                customVulkanCaps = null,
                customDriver = null,
                renderers = defaultRenderers
            )
        )
        assertNull(resolution.selected)
        assertNotNull(resolution.fatalErrorMessage)
        assertTrue(resolution.fatalErrorMessage!!.contains("No compatible graphics backend"))
    }

    @Test
    fun legacyGl4esPluginsAreIncompatibleForMc26_3() {
        val holyGl4es = RendererCandidate(
            uniqueId = "plugin-holy-gl4es",
            rendererId = "opengles2_holy",
            name = "Holy-GL4ES(Legacy/旧版)",
            library = "libgl4es_114.so",
            isPlugin = true,
            mesaBased = false,
            needsZinkDriverOverride = false,
            minMCVersion = null,
            maxMCVersion = null
        )
        val gl4esPlus = RendererCandidate(
            uniqueId = "plugin-gl4es-plus",
            rendererId = "custom_gl4es_plus",
            name = "GL4ES Plus",
            library = "libgl4es_plus.so",
            isPlugin = true,
            mesaBased = false,
            needsZinkDriverOverride = false,
            minMCVersion = null,
            maxMCVersion = null
        )
        val resolution = GraphicsBackendManager.resolve(
            BackendEvaluationInput(
                mcVersion = "26.3",
                hasVulkanBackend = true,
                mode = BackendSelectionMode.AUTO,
                requestedGraphicsApi = GraphicsApi.DEFAULT,
                requestedRendererId = holyGl4es.uniqueId,
                requestedDriverId = "default",
                requestedPreferSystemDriver = true,
                gpuProfile = maliG615,
                glesCapabilities = gles32,
                systemVulkanCaps = maliStockVk,
                customVulkanCaps = null,
                customDriver = null,
                renderers = defaultRenderers + listOf(holyGl4es, gl4esPlus)
            )
        )
        assertEquals(GraphicsBackendKind.MOBILEGLUES_OPENGL, resolution.selected?.kind)
        assertEquals(
            BackendCompatibilityStatus.INCOMPATIBLE,
            resolution.evaluations.first { it.rendererId == holyGl4es.uniqueId }.status
        )
        assertEquals(
            BackendCompatibilityStatus.INCOMPATIBLE,
            resolution.evaluations.first { it.rendererId == gl4esPlus.uniqueId }.status
        )
    }
}
