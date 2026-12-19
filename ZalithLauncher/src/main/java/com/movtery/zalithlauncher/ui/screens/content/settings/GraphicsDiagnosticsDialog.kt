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

package com.movtery.zalithlauncher.ui.screens.content.settings

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.widget.Toast
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.wrapContentHeight
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.DialogProperties
import com.movtery.zalithlauncher.R
import com.movtery.zalithlauncher.game.plugin.Plugin
import com.movtery.zalithlauncher.game.plugin.driver.DriverPluginManager
import com.movtery.zalithlauncher.game.renderer.Renderers
import com.movtery.zalithlauncher.game.renderer.backend.BackendCompatibilityStatus
import com.movtery.zalithlauncher.game.renderer.backend.BackendEvaluationInput
import com.movtery.zalithlauncher.game.renderer.backend.BackendResolution
import com.movtery.zalithlauncher.game.renderer.backend.DriverCandidate
import com.movtery.zalithlauncher.game.renderer.backend.GraphicsBackendManager
import com.movtery.zalithlauncher.game.renderer.backend.GraphicsDiagnosticsExporter
import com.movtery.zalithlauncher.game.renderer.backend.LaunchDiagnosticsTracker
import com.movtery.zalithlauncher.game.renderer.backend.RendererCandidate
import com.movtery.zalithlauncher.game.renderer.loadRenderer
import com.movtery.zalithlauncher.path.PathManager
import com.movtery.zalithlauncher.setting.RendererSettings
import com.movtery.zalithlauncher.ui.components.AppDialog
import com.movtery.zalithlauncher.ui.components.fadeEdge
import com.movtery.zalithlauncher.ui.components.rememberDialogMaxHeight
import com.movtery.zalithlauncher.ui.components.verticalScrollWithBar
import com.movtery.zalithlauncher.ui.theme.cardColor
import com.movtery.zalithlauncher.ui.theme.onCardColor
import com.movtery.zalithlauncher.utils.device.DeviceGpuProfile
import com.movtery.zalithlauncher.utils.device.OpenGlesCapabilities
import com.movtery.zalithlauncher.utils.device.OpenGlesChecker
import com.movtery.zalithlauncher.utils.device.VulkanCapabilities
import com.movtery.zalithlauncher.utils.device.VulkanChecker
import com.movtery.zalithlauncher.utils.device.supportFor
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File

private const val DIAGNOSTICS_TARGET_MC = "26.3"

private data class GraphicsDiagnosticsSnapshot(
    val gpuProfile: DeviceGpuProfile,
    val glesCaps: OpenGlesCapabilities?,
    val systemVulkanCaps: VulkanCapabilities?,
    val customVulkanCaps: VulkanCapabilities?,
    val resolution: BackendResolution,
    val reportText: String
)

@Composable
fun GraphicsDiagnosticsDialog(
    onDismissRequest: () -> Unit
) {
    val context = LocalContext.current
    var snapshot by remember { mutableStateOf<GraphicsDiagnosticsSnapshot?>(null) }
    var isLoading by remember { mutableStateOf(true) }

    LaunchedEffect(Unit) {
        snapshot = withContext(Dispatchers.IO) {
            val gles = OpenGlesChecker.checkCapabilities(forceRefresh = true)
            val gpu = DeviceGpuProfile.detect(gles)
            val sysVk = VulkanChecker.checkCapabilities(
                useCustomDriver = false,
                driver = null,
                cacheDir = null
            )
            val driver = DriverPluginManager.getDriver(RendererSettings.vulkanDriver.getValue())
            val driverCandidate = DriverCandidate(
                id = driver.id,
                name = driver.name,
                lib = driver.lib,
                gpu = driver.gpu,
                isLauncherBuiltin = driver.isLauncher
            )
            val customVk = if (driverCandidate.matchesGpu(gpu)) {
                VulkanChecker.checkCapabilities(
                    useCustomDriver = true,
                    driver = driver,
                    cacheDir = File(PathManager.DIR_CACHE, "vulkan_temp")
                )
            } else null

            val renderers = Renderers.getRenderers().map { r ->
                val loaded = loadRenderer(r, version = null)
                RendererCandidate(
                    uniqueId = r.getUniqueIdentifier(),
                    rendererId = r.getRendererId(),
                    name = r.getRendererName(),
                    library = r.getRendererLibrary(),
                    isPlugin = r is Plugin,
                    mesaBased = r.mesaBased,
                    needsZinkDriverOverride = r.needsZinkDriverOverride,
                    minMCVersion = loaded.getMinMCVersion(),
                    maxMCVersion = loaded.getMaxMCVersion()
                )
            }
            val resolution = GraphicsBackendManager.resolve(
                BackendEvaluationInput(
                    mcVersion = DIAGNOSTICS_TARGET_MC,
                    hasVulkanBackend = true,
                    mode = RendererSettings.backendSelectionMode.getValue(),
                    requestedGraphicsApi = RendererSettings.graphicsApi.getValue(),
                    requestedRendererId = RendererSettings.renderer.getValue(),
                    requestedDriverId = driver.id,
                    requestedPreferSystemDriver = RendererSettings.zinkPreferSystemDriver.getValue(),
                    gpuProfile = gpu,
                    glesCapabilities = gles,
                    systemVulkanCaps = sysVk,
                    customVulkanCaps = customVk,
                    customDriver = driverCandidate,
                    renderers = renderers
                )
            )
            val maliProfile = RendererSettings.maliOptimizationProfile.getValue()
            val report = GraphicsDiagnosticsExporter.buildReport(
                mcVersion = DIAGNOSTICS_TARGET_MC,
                gpuProfile = gpu,
                glesCaps = gles,
                systemVulkanCaps = sysVk,
                customVulkanCaps = customVk,
                resolution = resolution,
                maliProfile = maliProfile
            )
            GraphicsDiagnosticsSnapshot(
                gpuProfile = gpu,
                glesCaps = gles,
                systemVulkanCaps = sysVk,
                customVulkanCaps = customVk,
                resolution = resolution,
                reportText = report
            )
        }
        isLoading = false
    }

    AppDialog(
        onDismissRequest = onDismissRequest,
        properties = DialogProperties(usePlatformDefaultWidth = false)
    ) {
        BoxWithConstraints(
            modifier = Modifier
                .fillMaxWidth(0.72f)
                .heightIn(max = rememberDialogMaxHeight())
                .fillMaxHeight(),
            contentAlignment = Alignment.Center
        ) {
            Surface(
                modifier = Modifier
                    .padding(all = 6.dp)
                    .heightIn(max = (maxHeight - 12.dp).coerceAtMost(rememberDialogMaxHeight()))
                    .wrapContentHeight(),
                shape = MaterialTheme.shapes.extraLarge,
                color = cardColor(false),
                contentColor = onCardColor(),
                shadowElevation = 6.dp
            ) {
                Column(
                    modifier = Modifier.padding(all = 24.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    Text(
                        text = stringResource(R.string.settings_renderer_diagnostics_title),
                        style = MaterialTheme.typography.headlineSmall
                    )

                    val data = snapshot
                    if (isLoading || data == null) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(vertical = 24.dp),
                            horizontalArrangement = Arrangement.Center,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            CircularProgressIndicator()
                        }
                    } else {
                        val scrollState = rememberScrollState()
                        Column(
                            modifier = Modifier
                                .weight(1f, fill = false)
                                .fillMaxWidth()
                                .fadeEdge(scrollState)
                                .verticalScrollWithBar(scrollState),
                            verticalArrangement = Arrangement.spacedBy(8.dp)
                        ) {
                            DiagnosticsSectionTitle("GPU / Device")
                            Text(
                                text = "${data.gpuProfile.summary()} (MediaTek=${data.gpuProfile.isMediaTek}, Mali-G615=${data.gpuProfile.isMaliG615})",
                                style = MaterialTheme.typography.bodySmall
                            )

                            DiagnosticsSectionTitle("OpenGL ES")
                            val gles = data.glesCaps
                            Text(
                                text = if (gles == null) {
                                    "Unavailable"
                                } else {
                                    "${gles.version} | ${gles.renderer}\n" +
                                        "GLSL: ${gles.shadingLanguageVersion}\n" +
                                        "MultiDrawIndirect: ${gles.supportsMultiDrawIndirect}, BufferStorage: ${gles.supportsBufferStorage}, TimerQuery: ${gles.supportsTimerQuery}"
                                },
                                style = MaterialTheme.typography.bodySmall
                            )

                            DiagnosticsSectionTitle("System Vulkan (MC $DIAGNOSTICS_TARGET_MC)")
                            val sysVk = data.systemVulkanCaps
                            if (sysVk == null) {
                                Text("Unavailable", style = MaterialTheme.typography.bodySmall)
                            } else {
                                val support = sysVk.supportFor(DIAGNOSTICS_TARGET_MC)
                                Text(
                                    text = "Vulkan ${sysVk.versionString} — ${sysVk.driverSummary}\n" +
                                        "Supported: ${support.isSupported}",
                                    style = MaterialTheme.typography.bodySmall
                                )
                                support.requiredDiagnostics.forEach { issue ->
                                    Text(
                                        text = "• [${issue.category.displayName}] ${issue.name}: ${issue.detail}",
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.error
                                    )
                                }
                            }

                            DiagnosticsSectionTitle("Backend Evaluation (MC $DIAGNOSTICS_TARGET_MC)")
                            data.resolution.selected?.let { selected ->
                                Text(
                                    text = "Recommended: ${selected.displayName} (${selected.graphicsApi.name})",
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.primary
                                )
                            }
                            data.resolution.evaluations.forEach { eval ->
                                val statusColor = when (eval.status) {
                                    BackendCompatibilityStatus.VERIFIED -> MaterialTheme.colorScheme.primary
                                    BackendCompatibilityStatus.COMPATIBLE_WITH_CAVEATS -> MaterialTheme.colorScheme.tertiary
                                    BackendCompatibilityStatus.INCOMPATIBLE -> MaterialTheme.colorScheme.error
                                    BackendCompatibilityStatus.UNAVAILABLE -> MaterialTheme.colorScheme.onSurfaceVariant
                                }
                                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                                    Text(
                                        text = "[${eval.status.displayName}] ${eval.displayName}",
                                        style = MaterialTheme.typography.labelMedium,
                                        color = statusColor
                                    )
                                    Text(
                                        modifier = Modifier.alpha(0.8f),
                                        text = eval.reason,
                                        style = MaterialTheme.typography.labelSmall
                                    )
                                }
                            }
                        }
                    }

                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End)
                    ) {
                        OutlinedButton(
                            onClick = {
                                LaunchDiagnosticsTracker.clearHistory()
                                Toast.makeText(
                                    context,
                                    R.string.settings_renderer_diagnostics_history_cleared,
                                    Toast.LENGTH_SHORT
                                ).show()
                            }
                        ) {
                            Text(stringResource(R.string.settings_renderer_diagnostics_reset_fallback))
                        }
                        if (data != null) {
                            OutlinedButton(
                                onClick = {
                                    val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                                    cm.setPrimaryClip(ClipData.newPlainText("Zalith Graphics Diagnostics", data.reportText))
                                    Toast.makeText(
                                        context,
                                        R.string.settings_renderer_diagnostics_copied,
                                        Toast.LENGTH_SHORT
                                    ).show()
                                }
                            ) {
                                Text(stringResource(R.string.settings_renderer_diagnostics_copy))
                            }
                        }
                        FilledTonalButton(onClick = onDismissRequest) {
                            Text(stringResource(R.string.generic_confirm))
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun DiagnosticsSectionTitle(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.primary
    )
}
