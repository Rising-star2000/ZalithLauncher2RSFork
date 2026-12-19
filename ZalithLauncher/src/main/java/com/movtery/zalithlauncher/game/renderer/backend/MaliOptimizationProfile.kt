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
import com.movtery.zalithlauncher.game.renderer.config.ConfigScalar
import com.movtery.zalithlauncher.game.version.installed.utils.isLowerVer
import com.movtery.zalithlauncher.utils.device.DeviceGpuProfile
import com.movtery.zalithlauncher.utils.device.normalizeMcVersion

/**
 * Optimization and compatibility profiles tailored for ARM Mali / Immortalis GPUs.
 * Compatibility overrides are only applied for settings the user has not explicitly customized.
 */
enum class MaliOptimizationProfile(
    val displayNameRes: Int,
    val summaryRes: Int
) {
    @SerializedName("AUTO")
    AUTO(
        R.string.settings_renderer_mali_profile_auto,
        R.string.settings_renderer_mali_profile_auto_summary
    ),

    @SerializedName("BALANCED")
    BALANCED(
        R.string.settings_renderer_mali_profile_balanced,
        R.string.settings_renderer_mali_profile_balanced_summary
    ),

    @SerializedName("PERFORMANCE")
    PERFORMANCE(
        R.string.settings_renderer_mali_profile_performance,
        R.string.settings_renderer_mali_profile_performance_summary
    ),

    @SerializedName("OFF")
    OFF(
        R.string.settings_renderer_mali_profile_off,
        R.string.settings_renderer_mali_profile_off_summary
    );

    /**
     * Resolves [AUTO] to [BALANCED] on ARM Mali / Immortalis GPUs and [OFF] on other GPUs.
     */
    fun resolveFor(gpuProfile: DeviceGpuProfile?): MaliOptimizationProfile {
        return when (this) {
            AUTO -> if (gpuProfile?.isMaliFamily == true) BALANCED else OFF
            else -> this
        }
    }

    /**
     * True when the resolved profile actively applies Mali tuning.
     */
    fun isActiveFor(gpuProfile: DeviceGpuProfile?): Boolean =
        resolveFor(gpuProfile) != OFF

    companion object {
        /**
         * Mali-safe multidraw fallback order that avoids driver bugs in native Mali multidraw paths.
         */
        const val MALI_SAFE_MULTIDRAW_ORDER =
            "multiarrays,multiindirect,multibasevertex,indirect,basevertex,unroll,native,compute"

        /**
         * Applies MobileGlues defaults for the resolved Mali profile without overriding explicit user choices.
         */
        fun applyMobileGluesDefaults(
            fields: Map<String, ConfigScalar>,
            userExplicitKeys: Set<String>,
            profile: MaliOptimizationProfile,
            gpuProfile: DeviceGpuProfile?,
            mcVersion: String?
        ): Map<String, ConfigScalar> {
            val effective = profile.resolveFor(gpuProfile)
            if (effective == OFF) return fields

            val result = fields.toMutableMap()
            val normalizedVer = mcVersion?.let(::normalizeMcVersion)
            val isModern26_2Plus = normalizedVer == null || !normalizedVer.isLowerVer("26.2")

            fun setIfDefault(key: String, value: ConfigScalar) {
                if (key !in userExplicitKeys) {
                    result[key] = value
                }
            }

            if (isModern26_2Plus) {
                // ANGLE-on-Vulkan bypasses Arm Mali's Android 16 GLES shader compiler failures (e.g., S0015).
                setIfDefault("enableANGLE", ConfigScalar.IntValue(1))
                setIfDefault("angleDepthClearFixMode", ConfigScalar.IntValue(1))
                // Preserve error reporting/validation (Auto = 0).
                setIfDefault("enableNoError", ConfigScalar.IntValue(0))
            }

            setIfDefault("multidrawOrder", ConfigScalar.StringValue(MALI_SAFE_MULTIDRAW_ORDER))
            setIfDefault("enableExtComputeShader", ConfigScalar.IntValue(0))
            setIfDefault("enableExtDirectStateAccess", ConfigScalar.IntValue(0))

            when (effective) {
                BALANCED -> {
                    setIfDefault("maxGlslCacheSize", ConfigScalar.IntValue(64))
                }
                PERFORMANCE -> {
                    setIfDefault("maxGlslCacheSize", ConfigScalar.IntValue(128))
                    setIfDefault("fsr1Setting", ConfigScalar.IntValue(2)) // Quality
                }
                AUTO, OFF -> Unit
            }

            return result
        }

        /**
         * Returns extra JVM GC pacing arguments for smoother frame pacing on Mali devices,
         * unless the user already configured an explicit GC collector.
         */
        fun recommendedJvmArgs(
            profile: MaliOptimizationProfile,
            gpuProfile: DeviceGpuProfile?,
            existingArgs: List<String>
        ): List<String> {
            if (!profile.isActiveFor(gpuProfile)) return emptyList()
            val hasCustomGc = existingArgs.any { arg ->
                arg.startsWith("-XX:+Use") && arg.endsWith("GC")
            }
            if (hasCustomGc) return emptyList()
            return listOf("-XX:+UseG1GC", "-XX:MaxGCPauseMillis=30")
        }
    }
}
