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

import androidx.annotation.Keep
import com.google.gson.reflect.TypeToken
import com.movtery.zalithlauncher.setting.launcherMMKV
import com.movtery.zalithlauncher.utils.GSON
import com.movtery.zalithlauncher.utils.logging.Logger

private const val TAG = "LaunchDiagnosticsTracker"
private const val KEY_BACKEND_LAUNCH_HISTORY = "backendLaunchHistory"
private const val KEY_TRACKER_SCHEMA_VERSION = "backendLaunchHistorySchemaVersion"
private const val TRACKER_SCHEMA_VERSION = 3

@Keep
data class BackendLaunchRecord(
    val backendKey: String,
    val backendName: String,
    val hadGraphicOutput: Boolean,
    val exitCode: Int?,
    val timestampMs: Long
) {
    val isSuspectedFailure: Boolean
        get() = !hadGraphicOutput || (exitCode != null && exitCode != 0)
}

/**
 * Tracks per-version backend launch outcomes so the backend manager can automatically
 * fall back to the next compatible backend if a previous launch crashed or showed a black screen.
 */
object LaunchDiagnosticsTracker {
    private fun ensureSchemaUpToDate() {
        val mmkv = launcherMMKV()
        val storedVersion = mmkv.getInt(KEY_TRACKER_SCHEMA_VERSION, 0)
        if (storedVersion != TRACKER_SCHEMA_VERSION) {
            mmkv.remove(KEY_BACKEND_LAUNCH_HISTORY)
                .putInt(KEY_TRACKER_SCHEMA_VERSION, TRACKER_SCHEMA_VERSION)
                .apply()
            Logger.info(
                TAG,
                "Cleared stale backend launch history (schema $storedVersion -> $TRACKER_SCHEMA_VERSION)"
            )
        }
    }

    private fun loadAll(): MutableMap<String, MutableList<BackendLaunchRecord>> {
        ensureSchemaUpToDate()
        val json = launcherMMKV().getString(KEY_BACKEND_LAUNCH_HISTORY, null) ?: return mutableMapOf()
        return runCatching {
            val type = object : TypeToken<MutableMap<String, MutableList<BackendLaunchRecord>>>() {}.type
            GSON.fromJson<MutableMap<String, MutableList<BackendLaunchRecord>>>(json, type) ?: mutableMapOf()
        }.onFailure { e ->
            Logger.warning(TAG, "Failed to read backend launch history", e)
        }.getOrDefault(mutableMapOf())
    }

    private fun saveAll(map: Map<String, List<BackendLaunchRecord>>) {
        runCatching {
            launcherMMKV().putString(KEY_BACKEND_LAUNCH_HISTORY, GSON.toJson(map)).apply()
        }.onFailure { e ->
            Logger.warning(TAG, "Failed to save backend launch history", e)
        }
    }

    fun getFailedBackendKeys(versionName: String): Set<String> {
        val records = loadAll()[versionName].orEmpty()
        return records
            .groupBy { it.backendKey }
            .filterValues { list -> list.lastOrNull()?.isSuspectedFailure == true }
            .keys
    }

    fun getHistoryFor(versionName: String): List<BackendLaunchRecord> =
        loadAll()[versionName].orEmpty()

    fun recordLaunchStart(versionName: String, backendKey: String, backendName: String) {
        val all = loadAll()
        val list = all.getOrPut(versionName) { mutableListOf() }
        list.removeAll { it.backendKey == backendKey }
        list.add(
            BackendLaunchRecord(
                backendKey = backendKey,
                backendName = backendName,
                hadGraphicOutput = false,
                exitCode = null,
                timestampMs = System.currentTimeMillis()
            )
        )
        saveAll(all)
    }

    fun recordGraphicOutput(versionName: String, backendKey: String) {
        val all = loadAll()
        val list = all[versionName] ?: return
        val idx = list.indexOfLast { it.backendKey == backendKey }
        if (idx >= 0) {
            list[idx] = list[idx].copy(hadGraphicOutput = true)
            saveAll(all)
        }
    }

    fun recordLaunchExit(versionName: String, backendKey: String, exitCode: Int) {
        val all = loadAll()
        val list = all[versionName] ?: return
        val idx = list.indexOfLast { it.backendKey == backendKey }
        if (idx >= 0) {
            val current = list[idx]
            list[idx] = current.copy(exitCode = exitCode)
            saveAll(all)
            Logger.info(
                TAG,
                "Recorded exit for $versionName [$backendKey]: exitCode=$exitCode, hadGraphicOutput=${current.hadGraphicOutput}"
            )
        }
    }

    fun clearHistory(versionName: String? = null) {
        if (versionName == null) {
            launcherMMKV().remove(KEY_BACKEND_LAUNCH_HISTORY).apply()
        } else {
            val all = loadAll()
            all.remove(versionName)
            saveAll(all)
        }
    }
}
