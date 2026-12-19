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

import android.os.Build

enum class GpuVendor(val displayName: String) {
    ARM_MALI("ARM Mali / Immortalis"),
    QUALCOMM_ADRENO("Qualcomm Adreno"),
    POWERVR("Imagination PowerVR"),
    SAMSUNG_XCLIPSE("Samsung Xclipse"),
    INTEL("Intel"),
    NVIDIA("NVIDIA"),
    AMD("AMD"),
    UNKNOWN("Unknown")
}

enum class MaliArchitecture(val displayName: String) {
    BIFROST("Bifrost"),
    VALHALL("Valhall"),
    FIFTH_GEN("5th Gen"),
    UNKNOWN("Unknown")
}

/**
 * Classified GPU and SoC hardware profile used by backend selection and Mali optimization profiles.
 */
data class DeviceGpuProfile(
    val vendor: GpuVendor,
    val vendorName: String,
    val rendererName: String,
    val socName: String,
    val androidApiLevel: Int,
    val maliArchitecture: MaliArchitecture,
    val isMediaTek: Boolean,
    val isMaliG615: Boolean
) {
    val isMaliFamily: Boolean
        get() = vendor == GpuVendor.ARM_MALI

    val isAdreno: Boolean
        get() = vendor == GpuVendor.QUALCOMM_ADRENO

    fun summary(): String = buildString {
        if (rendererName.isNotBlank()) append(rendererName) else append(vendor.displayName)
        if (vendor == GpuVendor.ARM_MALI && maliArchitecture != MaliArchitecture.UNKNOWN) {
            append(" (${maliArchitecture.displayName})")
        }
        if (socName.isNotBlank()) {
            append(" / ")
            append(socName)
        }
    }

    companion object {
        private val FIFTH_GEN_REGEX = Regex("""immortalis-g(720|925)|mali-g(720|725|925|1-ultra)""", RegexOption.IGNORE_CASE)
        private val VALHALL_REGEX = Regex("""immortalis-g715|mali-g(57|68|77|78|310|510|610|615|710|715)""", RegexOption.IGNORE_CASE)
        private val BIFROST_REGEX = Regex("""mali-g(31|51|52|71|72|76)""", RegexOption.IGNORE_CASE)
        private val MALI_G615_REGEX = Regex("""mali-g615\b""", RegexOption.IGNORE_CASE)
        private val MEDIATEK_REGEX = Regex("""\b(mt\d{4}|mediatek|dimensity|helio)\b""", RegexOption.IGNORE_CASE)

        /**
         * Pure deterministic classifier (safe for JVM unit tests without Android APIs).
         */
        fun classify(
            vendorName: String,
            rendererName: String,
            socName: String,
            androidApiLevel: Int
        ): DeviceGpuProfile {
            val v = vendorName.trim()
            val r = rendererName.trim()
            val s = socName.trim()

            val vendor = when {
                v.contains("ARM", ignoreCase = true) ||
                    r.contains("Mali", ignoreCase = true) ||
                    r.contains("Immortalis", ignoreCase = true) -> GpuVendor.ARM_MALI
                v.contains("Qualcomm", ignoreCase = true) ||
                    r.contains("Adreno", ignoreCase = true) -> GpuVendor.QUALCOMM_ADRENO
                v.contains("Imagination", ignoreCase = true) ||
                    r.contains("PowerVR", ignoreCase = true) -> GpuVendor.POWERVR
                v.contains("Samsung", ignoreCase = true) ||
                    r.contains("Xclipse", ignoreCase = true) -> GpuVendor.SAMSUNG_XCLIPSE
                v.contains("Intel", ignoreCase = true) -> GpuVendor.INTEL
                v.contains("NVIDIA", ignoreCase = true) -> GpuVendor.NVIDIA
                v.contains("AMD", ignoreCase = true) -> GpuVendor.AMD
                else -> GpuVendor.UNKNOWN
            }

            val maliArch = if (vendor == GpuVendor.ARM_MALI) {
                when {
                    FIFTH_GEN_REGEX.containsMatchIn(r) -> MaliArchitecture.FIFTH_GEN
                    VALHALL_REGEX.containsMatchIn(r) -> MaliArchitecture.VALHALL
                    BIFROST_REGEX.containsMatchIn(r) -> MaliArchitecture.BIFROST
                    else -> MaliArchitecture.UNKNOWN
                }
            } else {
                MaliArchitecture.UNKNOWN
            }

            val isMediaTek = MEDIATEK_REGEX.containsMatchIn(s)
            val isMaliG615 = vendor == GpuVendor.ARM_MALI && MALI_G615_REGEX.containsMatchIn(r)

            return DeviceGpuProfile(
                vendor = vendor,
                vendorName = v,
                rendererName = r,
                socName = s,
                androidApiLevel = androidApiLevel,
                maliArchitecture = maliArch,
                isMediaTek = isMediaTek,
                isMaliG615 = isMaliG615
            )
        }

        /**
         * Probes the current Android device using [OpenGlesChecker] and Build/SoC info.
         */
        fun detect(glesCapabilities: OpenGlesCapabilities? = OpenGlesChecker.checkCapabilities()): DeviceGpuProfile {
            val soc = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                listOf(Build.SOC_MANUFACTURER, Build.SOC_MODEL)
                    .filter { it.isNotBlank() && !it.equals("unknown", ignoreCase = true) }
                    .joinToString(" ")
                    .ifBlank { Build.HARDWARE.orEmpty() }
            } else {
                Build.HARDWARE.orEmpty()
            }
            return classify(
                vendorName = glesCapabilities?.vendor.orEmpty(),
                rendererName = glesCapabilities?.renderer.orEmpty(),
                socName = soc,
                androidApiLevel = Build.VERSION.SDK_INT
            )
        }
    }
}
