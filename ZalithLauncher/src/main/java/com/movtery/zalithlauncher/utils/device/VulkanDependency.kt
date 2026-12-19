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

import com.movtery.zalithlauncher.game.version.installed.utils.isBiggerVer
import com.movtery.zalithlauncher.game.version.installed.utils.isLowerVer
import org.jackhuang.hmcl.util.versioning.GameVersionNumber

/** 匹配版本号末尾的数字段 */
private val NUMBER_SUFFIX = Regex("^(.*?)(\\d+)$")

/** 版本号的数字尾段自增 */
private fun String.nextNumberVersion(): String? {
    val match = NUMBER_SUFFIX.find(this) ?: return null
    val number = match.groupValues[2].toIntOrNull() ?: return null
    return match.groupValues[1] + (number + 1)
}

/** 版本号的数字尾段自减 */
private fun String.prevNumberVersion(): String? {
    val match = NUMBER_SUFFIX.find(this) ?: return null
    val number = match.groupValues[2].toIntOrNull() ?: return null
    if (number <= 0) return null
    return match.groupValues[1] + (number - 1)
}

/** 快照、pre、rc 版本的编号后缀 */
private val PRERELEASE_SUFFIX = Regex("^(.+)-(?:snapshot|pre|rc)-\\d+$")

/**
 * 将快照、pre、rc 版本归一化为对应的目标正式版本
 */
fun normalizeMcVersion(mcVersion: String): String {
    return PRERELEASE_SUFFIX.find(mcVersion)?.groupValues?.get(1) ?: mcVersion
}

/**
 * Minecraft 版本对 Vulkan 功能/扩展的依赖级别
 */
enum class VulkanDependencyLevel {
    /** 依赖此条目，缺失时无法以 Vulkan 启动 */
    REQUIRED,
    /** 可选使用此条目，缺失时仍可以 Vulkan 启动 */
    OPTIONAL,
    /** 不使用此条目 */
    UNUSED
}

/**
 * Minecraft 版本范围
 */
sealed interface McVersionSpan {
    /** 范围的起始版本 */
    val since: String
    /** 范围的展示文本 */
    val displayText: String
    /** 范围的排他上界（不含），null 表示无上界，用于切分评估版本段 */
    val exclusiveEnd: String?

    operator fun contains(mcVersion: String): Boolean
}

/**
 * 单个 Minecraft 版本，仅匹配该 release 版本号本身（其快照、pre、rc 归一化后匹配）
 */
data class McSingleVersion(val version: String) : McVersionSpan {
    override val since: String
        get() = version
    override val displayText: String
        get() = version
    override val exclusiveEnd: String?
        get() = version.nextNumberVersion()

    override fun contains(mcVersion: String): Boolean {
        return normalizeMcVersion(mcVersion) == version
    }
}

/**
 * Minecraft 版本区间，两端均包含且按版本号精确匹配
 */
data class McVersionRange(
    val from: String,
    val to: String
) : McVersionSpan {
    override val since: String
        get() = from
    override val displayText: String
        get() = "$from-$to"
    override val exclusiveEnd: String?
        get() = to.nextNumberVersion()

    override fun contains(mcVersion: String): Boolean {
        val version = normalizeMcVersion(mcVersion)
        return !version.isLowerVer(from) && !version.isBiggerVer(to)
    }
}

/**
 * Minecraft 版本区间 [from, exclusiveEnd)，包含起始版本，不包含排他上界
 */
data class McVersionUntil(
    val from: String,
    override val exclusiveEnd: String,
    override val displayText: String = "$from-26.3.x"
) : McVersionSpan {
    override val since: String
        get() = from

    override fun contains(mcVersion: String): Boolean {
        val version = normalizeMcVersion(mcVersion)
        return !version.isLowerVer(from) && version.isLowerVer(exclusiveEnd)
    }
}

/**
 * 不封顶的 Minecraft 版本范围，自起始版本起（含）直至最新
 */
data class McVersionOnward(override val since: String) : McVersionSpan {
    override val displayText: String
        get() = "$since+"
    override val exclusiveEnd: String?
        get() = null

    override fun contains(mcVersion: String): Boolean {
        return !normalizeMcVersion(mcVersion).isLowerVer(since)
    }
}

/**
 * 分类诊断 Vulkan 不兼容原因：区分 API 版本过低、驱动缺失扩展、硬件不支持特性与 KHR/EXT 别名差异
 */
enum class VulkanFailureCategory(val displayName: String) {
    NONE("Supported"),
    API_VERSION_TOO_LOW("API version too low"),
    MISSING_DRIVER_EXTENSION("Missing driver extension"),
    UNSUPPORTED_HARDWARE_FEATURE("Unsupported hardware feature"),
    CORE_ALIAS_MISMATCH("Core / alias mismatch"),
    LAUNCHER_INTEGRATION_ERROR("Launcher integration error")
}

/**
 * 单个 Vulkan 依赖的诊断条目
 */
data class VulkanDiagnosticIssue(
    val name: String,
    val level: VulkanDependencyLevel,
    val category: VulkanFailureCategory,
    val detail: String
)

/**
 * 对单个 Vulkan 功能/扩展的包装
 */
data class VulkanDependency(
    val name: String,
    /** 依赖此条目的 Minecraft 版本区间 */
    val requiredIn: List<McVersionSpan> = emptyList(),
    /** 可选使用此条目的 Minecraft 版本区间 */
    val optionalIn: List<McVersionSpan> = emptyList(),
    /** 不使用此条目的 Minecraft 版本区间 */
    val unusedIn: List<McVersionSpan> = emptyList()
) {
    /** 查询指定 Minecraft 版本对此条目的依赖级别 */
    fun levelAt(mcVersion: String): VulkanDependencyLevel {
        return when {
            requiredIn.any { mcVersion in it } -> VulkanDependencyLevel.REQUIRED
            optionalIn.any { mcVersion in it } -> VulkanDependencyLevel.OPTIONAL
            else -> VulkanDependencyLevel.UNUSED
        }
    }
}

class VulkanDependencyBuilder(private val name: String) {
    private val requiredIn = mutableListOf<McVersionSpan>()
    private val optionalIn = mutableListOf<McVersionSpan>()
    private val unusedIn = mutableListOf<McVersionSpan>()

    /** 标注单个版本依赖此条目 */
    fun requiredAt(version: String) {
        requiredIn += McSingleVersion(version)
    }

    /** 标注 [from] 至 [to] 版本（含两端）依赖此条目 */
    fun requiredBetween(from: String, to: String) {
        requiredIn += McVersionRange(from, to)
    }

    /** 标注 [from] 起至 [exclusiveEnd) 之前（不含上界）依赖此条目，覆盖所有 patch 小版本 */
    fun requiredBefore(from: String, exclusiveEnd: String, displayText: String) {
        requiredIn += McVersionUntil(from, exclusiveEnd, displayText)
    }

    /** 标注自 [since] 版本起（含）依赖此条目 */
    fun requiredFrom(since: String) {
        requiredIn += McVersionOnward(since)
    }

    /** 标注单个版本可选使用此条目 */
    fun optionalAt(version: String) {
        optionalIn += McSingleVersion(version)
    }

    /** 标注 [from] 至 [to] 版本（含两端）可选使用此条目 */
    fun optionalBetween(from: String, to: String) {
        optionalIn += McVersionRange(from, to)
    }

    /** 标注自 [since] 版本起（含）可选使用此条目 */
    fun optionalFrom(since: String) {
        optionalIn += McVersionOnward(since)
    }

    /** 标注单个版本不使用此条目 */
    fun unusedAt(version: String) {
        unusedIn += McSingleVersion(version)
    }

    /** 标注 [from] 至 [to] 版本（含两端）不使用此条目 */
    fun unusedBetween(from: String, to: String) {
        unusedIn += McVersionRange(from, to)
    }

    /** 标注自 [since] 版本起（含）不使用此条目 */
    fun unusedFrom(since: String) {
        unusedIn += McVersionOnward(since)
    }

    fun build(): VulkanDependency = VulkanDependency(name, requiredIn, optionalIn, unusedIn)
}

private fun vulkanDependency(name: String, block: VulkanDependencyBuilder.() -> Unit): VulkanDependency {
    return VulkanDependencyBuilder(name).apply(block).build()
}

/**
 * 各 Minecraft 版本运行 Vulkan 后端所依赖的扩展与功能
 */
object VulkanRequirements {
    /** 当前 Vulkan 检测器版本 */
    const val VULKAN_REQUIREMENTS_VERSION = 2
    /** 首个提供 Vulkan 后端的 Minecraft 版本 */
    const val MIN_MC_VERSION = "26.2"
    /** 放宽动态渲染/push descriptor 扩展要求的版本 */
    const val RELAXED_EXTENSIONS_MC_VERSION = "26.4"

    /** 各版本依赖的 Vulkan 扩展 */
    val EXTENSIONS: List<VulkanDependency> = listOf(
        vulkanDependency("VK_KHR_dynamic_rendering") {
            requiredBefore(MIN_MC_VERSION, RELAXED_EXTENSIONS_MC_VERSION, "26.2-26.3.x")
        },
        vulkanDependency("VK_KHR_push_descriptor") {
            requiredBefore(MIN_MC_VERSION, RELAXED_EXTENSIONS_MC_VERSION, "26.2-26.3.x")
        },
        vulkanDependency("VK_KHR_synchronization2") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("VK_EXT_vertex_attribute_divisor") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("VK_KHR_swapchain") { requiredFrom(MIN_MC_VERSION) }
    )

    /** 各版本依赖的 Vulkan 功能 */
    val FEATURES: List<VulkanDependency> = listOf(
        vulkanDependency("multiDrawIndirect") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("fillModeNonSolid") {
            requiredAt(MIN_MC_VERSION)
            optionalFrom("26.3")
        },
        vulkanDependency("drawIndirectFirstInstance") {
            unusedAt(MIN_MC_VERSION)
            requiredFrom("26.3")
        },
        vulkanDependency("samplerAnisotropy") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("shaderDrawParameters") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("timelineSemaphore") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("hostQueryReset") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("synchronization2") { requiredFrom(MIN_MC_VERSION) },
        vulkanDependency("dynamicRendering") {
            requiredBefore(MIN_MC_VERSION, RELAXED_EXTENSIONS_MC_VERSION, "26.2-26.3.x")
        },
        vulkanDependency("vertexAttributeInstanceRateDivisor") { requiredFrom(MIN_MC_VERSION) }
    )

    /** 依赖需求发生变化的 Minecraft 版本分界点（升序），由各标注范围的起点与终点共同构成 */
    val PROFILE_VERSIONS: List<String> = (EXTENSIONS + FEATURES)
        .flatMap { it.requiredIn + it.optionalIn + it.unusedIn }
        .flatMap { listOfNotNull(it.since, it.exclusiveEnd) }
        .distinct()
        .sortedWith { a, b -> GameVersionNumber.compare(a, b) }
}

/**
 * 设备对单个功能/扩展的支持情况（针对特定 Minecraft 版本）
 */
data class VulkanDependencyStatus(
    val dependency: VulkanDependency,
    val level: VulkanDependencyLevel,
    /** 设备是否支持此条目 */
    val supported: Boolean
)

/**
 * 设备针对特定 Minecraft 版本的 Vulkan 支持情况
 */
data class VulkanSupport(
    val mcVersion: String,
    val extensionStatuses: List<VulkanDependencyStatus>,
    val featureStatuses: List<VulkanDependencyStatus>,
    val apiVersionSupported: Boolean = true,
    val diagnostics: List<VulkanDiagnosticIssue> = emptyList()
) {
    private val allStatuses: List<VulkanDependencyStatus>
        get() = extensionStatuses + featureStatuses

    /** 该版本依赖但设备缺失的功能/扩展 */
    val missingRequired: List<VulkanDependencyStatus>
        get() = allStatuses.filter { it.level == VulkanDependencyLevel.REQUIRED && !it.supported }

    /** 该版本可选使用但设备缺失的功能/扩展 */
    val missingOptional: List<VulkanDependencyStatus>
        get() = allStatuses.filter { it.level == VulkanDependencyLevel.OPTIONAL && !it.supported }

    /** 缺失的必需依赖诊断列表 */
    val requiredDiagnostics: List<VulkanDiagnosticIssue>
        get() = diagnostics.filter { it.level == VulkanDependencyLevel.REQUIRED }

    /** 设备能否以 Vulkan 启动该版本 */
    val isSupported: Boolean
        get() = apiVersionSupported && missingRequired.isEmpty()
}

/**
 * 一类依赖需求相同的 Minecraft 版本范围的 Vulkan 支持情况
 */
data class VulkanProfileSupport(
    val since: String,
    /** 排他上界（不含），null 表示无上界 */
    val until: String?,
    val supported: Boolean
) {
    /** 版本范围的展示文本 */
    val versionRangeText: String
        get() = when (until) {
            null -> "$since+"
            since.nextNumberVersion() -> since
            else -> until.prevNumberVersion()?.let { "$since-$it" } ?: "$since~$until"
        }
}

/**
 * 设备是否支持指定功能/扩展，与 Minecraft 版本无关
 */
fun VulkanCapabilities.supports(dependency: VulkanDependency): Boolean {
    val isExtension = VulkanRequirements.EXTENSIONS.any { it.name == dependency.name }
    return if (isExtension) {
        dependency.name in extensions
    } else {
        features[dependency.name] == true
    }
}

/**
 * 评估设备对指定 Minecraft 版本的 Vulkan 支持情况，并对每个缺失条目分类诊断
 */
fun VulkanCapabilities.supportFor(mcVersion: String): VulkanSupport {
    fun statusOf(dependency: VulkanDependency): VulkanDependencyStatus {
        return VulkanDependencyStatus(dependency, dependency.levelAt(mcVersion), supports(dependency))
    }

    val extStatuses = VulkanRequirements.EXTENSIONS.map(::statusOf)
    val featStatuses = VulkanRequirements.FEATURES.map(::statusOf)
    val diagnostics = buildList {
        if (!isVersionSupported) {
            add(
                VulkanDiagnosticIssue(
                    name = "Vulkan API >= 1.2",
                    level = VulkanDependencyLevel.REQUIRED,
                    category = VulkanFailureCategory.API_VERSION_TOO_LOW,
                    detail = "Driver reports Vulkan $versionString; Minecraft $mcVersion Vulkan backend requires at least Vulkan 1.2."
                )
            )
        }
        extStatuses.filter { !it.supported && it.level != VulkanDependencyLevel.UNUSED }.forEach { status ->
            val extName = status.dependency.name
            val (category, detail) = when {
                extName == "VK_EXT_vertex_attribute_divisor" && "VK_KHR_vertex_attribute_divisor" in extensions ->
                    VulkanFailureCategory.CORE_ALIAS_MISMATCH to
                        "Driver exposes VK_KHR_vertex_attribute_divisor (Vulkan 1.4 alias) instead of VK_EXT_vertex_attribute_divisor."
                extName == "VK_KHR_dynamic_rendering" && isVulkan13OrHigher && features["dynamicRendering"] == true ->
                    VulkanFailureCategory.CORE_ALIAS_MISMATCH to
                        "Driver supports core Vulkan 1.3 dynamicRendering feature, but omits extension string VK_KHR_dynamic_rendering."
                extName == "VK_KHR_synchronization2" && isVulkan13OrHigher && features["synchronization2"] == true ->
                    VulkanFailureCategory.CORE_ALIAS_MISMATCH to
                        "Driver supports core Vulkan 1.3 synchronization2 feature, but omits extension string VK_KHR_synchronization2."
                else ->
                    VulkanFailureCategory.MISSING_DRIVER_EXTENSION to
                        "Driver (Vulkan $versionString) does not advertise required extension $extName."
            }
            add(VulkanDiagnosticIssue(extName, status.level, category, detail))
        }
        featStatuses.filter { !it.supported && it.level != VulkanDependencyLevel.UNUSED }.forEach { status ->
            val featName = status.dependency.name
            add(
                VulkanDiagnosticIssue(
                    name = featName,
                    level = status.level,
                    category = VulkanFailureCategory.UNSUPPORTED_HARDWARE_FEATURE,
                    detail = "Physical device reports $featName = false (not supported by this GPU/driver)."
                )
            )
        }
    }

    return VulkanSupport(
        mcVersion = mcVersion,
        extensionStatuses = extStatuses,
        featureStatuses = featStatuses,
        apiVersionSupported = isVersionSupported,
        diagnostics = diagnostics
    )
}

/**
 * 评估设备对各 Minecraft 版本范围的 Vulkan 支持情况，相邻且支持情况一致的区间会被合并；
 * Vulkan 1.2 以下不满足运行基线，所有版本范围均视为不支持
 */
fun VulkanCapabilities.profileSupport(): List<VulkanProfileSupport> {
    val versions = VulkanRequirements.PROFILE_VERSIONS
    if (!isVersionSupported) {
        return listOf(VulkanProfileSupport(since = versions.first(), until = null, supported = false))
    }
    return versions.mapIndexed { index, since ->
        VulkanProfileSupport(
            since = since,
            until = versions.getOrNull(index + 1),
            supported = supportFor(since).isSupported
        )
    }.fold(mutableListOf()) { merged, profile ->
        val last = merged.lastOrNull()
        if (last != null && last.supported == profile.supported) {
            merged[merged.lastIndex] = last.copy(until = profile.until)
        } else {
            merged.add(profile)
        }
        merged
    }
}
