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

import com.movtery.zalithlauncher.game.renderer.config.ConfigScalar
import com.movtery.zalithlauncher.game.renderer.shouldAutoBypassSfpewForVersion
import com.movtery.zalithlauncher.utils.device.DeviceGpuProfile
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MaliProfileAndSfpewTest {

    private val maliG615 = DeviceGpuProfile.classify("ARM", "Mali-G615 MC6", "Mediatek MT6897", 36)
    private val adreno = DeviceGpuProfile.classify("Qualcomm", "Adreno 750", "Snapdragon 8 Gen 3", 35)

    @Test
    fun sfpewAutoBypassMatchesVersionBoundary() {
        assertFalse(shouldAutoBypassSfpewForVersion("1.12.2"))
        assertFalse(shouldAutoBypassSfpewForVersion("1.16.5"))
        assertTrue(shouldAutoBypassSfpewForVersion("1.17"))
        assertTrue(shouldAutoBypassSfpewForVersion("1.21.4"))
        assertTrue(shouldAutoBypassSfpewForVersion("26.1"))
        assertTrue(shouldAutoBypassSfpewForVersion("26.2"))
        assertTrue(shouldAutoBypassSfpewForVersion("26.3"))
        assertTrue(shouldAutoBypassSfpewForVersion("26.30"))
        assertTrue(shouldAutoBypassSfpewForVersion("26.4-snapshot-1"))
    }

    @Test
    fun autoProfileResolvesToBalancedOnMaliAndOffOnAdreno() {
        assertEquals(MaliOptimizationProfile.BALANCED, MaliOptimizationProfile.AUTO.resolveFor(maliG615))
        assertEquals(MaliOptimizationProfile.OFF, MaliOptimizationProfile.AUTO.resolveFor(adreno))
    }

    @Test
    fun balancedProfileAppliesMaliSafeAngleDefaultsWithoutOverridingUserChoices() {
        val base = mapOf<String, ConfigScalar>(
            "enableANGLE" to ConfigScalar.IntValue(0),
            "angleDepthClearFixMode" to ConfigScalar.IntValue(0),
            "maxGlslCacheSize" to ConfigScalar.IntValue(32),
            "multidrawOrder" to ConfigScalar.StringValue("native,unroll")
        )
        val merged = MaliOptimizationProfile.applyMobileGluesDefaults(
            fields = base,
            userExplicitKeys = setOf("maxGlslCacheSize"),
            profile = MaliOptimizationProfile.AUTO,
            gpuProfile = maliG615,
            mcVersion = "26.3"
        )

        assertEquals(ConfigScalar.IntValue(1), merged["enableANGLE"])
        assertEquals(ConfigScalar.IntValue(1), merged["angleDepthClearFixMode"])
        assertEquals(ConfigScalar.StringValue(MaliOptimizationProfile.MALI_SAFE_MULTIDRAW_ORDER), merged["multidrawOrder"])
        // Explicit user override must be preserved
        assertEquals(ConfigScalar.IntValue(32), merged["maxGlslCacheSize"])
    }

    @Test
    fun performanceProfileIncreasesCacheAndEnablesFsr1Quality() {
        val merged = MaliOptimizationProfile.applyMobileGluesDefaults(
            fields = emptyMap(),
            userExplicitKeys = emptySet(),
            profile = MaliOptimizationProfile.PERFORMANCE,
            gpuProfile = maliG615,
            mcVersion = "26.3"
        )
        assertEquals(ConfigScalar.IntValue(128), merged["maxGlslCacheSize"])
        assertEquals(ConfigScalar.IntValue(2), merged["fsr1Setting"])
    }

    @Test
    fun jvmArgsSkipWhenUserDefinesCustomGc() {
        val defaultArgs = MaliOptimizationProfile.recommendedJvmArgs(
            MaliOptimizationProfile.AUTO, maliG615, emptyList()
        )
        assertTrue(defaultArgs.contains("-XX:+UseG1GC"))

        val customArgs = MaliOptimizationProfile.recommendedJvmArgs(
            MaliOptimizationProfile.AUTO, maliG615, listOf("-XX:+UseZGC")
        )
        assertTrue(customArgs.isEmpty())
    }
}
