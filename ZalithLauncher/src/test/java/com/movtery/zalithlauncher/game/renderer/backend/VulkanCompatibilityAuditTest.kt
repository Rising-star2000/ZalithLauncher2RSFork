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

import com.movtery.zalithlauncher.utils.device.DeviceGpuProfile
import com.movtery.zalithlauncher.utils.device.GpuVendor
import com.movtery.zalithlauncher.utils.device.MaliArchitecture
import com.movtery.zalithlauncher.utils.device.VulkanCapabilities
import com.movtery.zalithlauncher.utils.device.VulkanFailureCategory
import com.movtery.zalithlauncher.utils.device.supportFor
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class VulkanCompatibilityAuditTest {

    private val baseFeatures = mapOf(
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

    @Test
    fun classifiesInfinixGt30ProMaliG615Profile() {
        val profile = DeviceGpuProfile.classify(
            vendorName = "ARM",
            rendererName = "Mali-G615 MC6",
            socName = "Mediatek MT6897 Dimensity 8350 Ultimate",
            androidApiLevel = 36
        )
        assertEquals(GpuVendor.ARM_MALI, profile.vendor)
        assertEquals(MaliArchitecture.VALHALL, profile.maliArchitecture)
        assertTrue(profile.isMediaTek)
        assertTrue(profile.isMaliG615)
        assertTrue(profile.isMaliFamily)
    }

    @Test
    fun maliG615StockDriverMissingPushDescriptorIsDiagnosedAsDriverExtension() {
        val caps = VulkanCapabilities(
            apiVersionMajor = 1,
            apiVersionMinor = 3,
            apiVersionPatch = 279,
            extensions = listOf(
                "VK_KHR_dynamic_rendering",
                "VK_KHR_synchronization2",
                "VK_EXT_vertex_attribute_divisor",
                "VK_KHR_swapchain"
            ),
            features = baseFeatures,
            usedCustomDriver = false,
            deviceName = "Mali-G615 MC6",
            driverName = "Arm Mali proprietary"
        )

        val support26_3 = caps.supportFor("26.3")
        assertFalse(support26_3.isSupported)
        val pushIssue = support26_3.requiredDiagnostics.single { it.name == "VK_KHR_push_descriptor" }
        assertEquals(VulkanFailureCategory.MISSING_DRIVER_EXTENSION, pushIssue.category)

        // 26.3.1 patch version must still enforce 26.3 requirements
        assertFalse(caps.supportFor("26.3.1").isSupported)

        // 26.4 drops VK_KHR_push_descriptor and VK_KHR_dynamic_rendering requirement
        assertTrue(caps.supportFor("26.4-snapshot-1").isSupported)
    }

    @Test
    fun maliG57CoreAliasMismatchIsDistinguishedFromMissingHardware() {
        val caps = VulkanCapabilities(
            apiVersionMajor = 1,
            apiVersionMinor = 3,
            apiVersionPatch = 219,
            extensions = listOf(
                "VK_KHR_synchronization2",
                "VK_KHR_vertex_attribute_divisor", // KHR alias instead of EXT
                "VK_KHR_swapchain"
            ),
            features = baseFeatures + mapOf("dynamicRendering" to true),
            usedCustomDriver = false,
            deviceName = "Mali-G57 MC2"
        )

        val support = caps.supportFor("26.3")
        assertFalse(support.isSupported)
        val byName = support.diagnostics.associateBy { it.name }
        assertEquals(VulkanFailureCategory.CORE_ALIAS_MISMATCH, byName["VK_EXT_vertex_attribute_divisor"]?.category)
        assertEquals(VulkanFailureCategory.CORE_ALIAS_MISMATCH, byName["VK_KHR_dynamic_rendering"]?.category)
        assertEquals(VulkanFailureCategory.MISSING_DRIVER_EXTENSION, byName["VK_KHR_push_descriptor"]?.category)
    }

    @Test
    fun unsupportedHardwareFeatureIsClassifiedSeparately() {
        val caps = VulkanCapabilities(
            apiVersionMajor = 1,
            apiVersionMinor = 3,
            apiVersionPatch = 250,
            extensions = fullExtensions,
            features = baseFeatures + mapOf("multiDrawIndirect" to false),
            usedCustomDriver = false
        )

        val support = caps.supportFor("26.3")
        assertFalse(support.isSupported)
        val issue = support.requiredDiagnostics.single { it.name == "multiDrawIndirect" }
        assertEquals(VulkanFailureCategory.UNSUPPORTED_HARDWARE_FEATURE, issue.category)
    }

    @Test
    fun vulkan11DeviceFailsWithApiVersionTooLow() {
        val caps = VulkanCapabilities(
            apiVersionMajor = 1,
            apiVersionMinor = 1,
            apiVersionPatch = 128,
            extensions = emptyList(),
            features = emptyMap(),
            usedCustomDriver = false
        )

        val support = caps.supportFor("26.2")
        assertFalse(support.isSupported)
        assertTrue(support.diagnostics.any { it.category == VulkanFailureCategory.API_VERSION_TOO_LOW })
    }
}
