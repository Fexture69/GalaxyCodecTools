package net.ryuya_dev.galaxycodectools

internal fun sbcOffloadPriority(summary: String): Int? =
    summary.split(',').singleOrNull { it.trim().startsWith("0=") }
        ?.substringAfter('=')?.trim()?.toIntOrNull()

internal fun hasSbcXqDynamicOffloadGate(nativeStatus: String): Boolean =
    ";sbc_xq_offload_gate_ready=1;" in ";$nativeStatus;"

internal fun needsBluetoothToggleForSbcXq(settings: CodecSettings, report: Snapshot): Boolean {
    if (report.updatedAt <= 0L) return false
    val priority = sbcOffloadPriority(report.offloadingSummary) ?: return false
    // 旧版で起動時に外した SBC を ADSP に戻す場合だけ、動的切り替えでも再初期化が必要。
    if (hasSbcXqDynamicOffloadGate(report.nativeStatus)) return priority < 0 && !settings.sbcXqSoftwareOnly
    return settings.sbcXqSoftwareOnly != (priority < 0)
}

internal enum class BluetoothSyncState {
    READY, VERSION_MISMATCH, HOOKS_INCOMPLETE, SBC_XQ_ROUTE_MISMATCH, NOT_LOADED;

    fun shouldWarn(crashGuard: Boolean) = !crashGuard && this != READY && this != NOT_LOADED

    companion object {
        fun from(report: Snapshot, appVersionCode: Int, settings: CodecSettings? = null): BluetoothSyncState = when {
            report.updatedAt <= 0L -> NOT_LOADED
            !report.hookReady -> HOOKS_INCOMPLETE
            // バージョンを送信しない旧版の報告は 0 として届く。
            report.moduleVersionCode != appVersionCode -> VERSION_MISMATCH
            settings != null && needsBluetoothToggleForSbcXq(settings, report) -> SBC_XQ_ROUTE_MISMATCH
            else -> READY
        }
    }
}
