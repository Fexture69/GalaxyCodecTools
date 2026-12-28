package net.ryuya_dev.galaxycodectools

import android.bluetooth.BluetoothProfile

/** A2DP 出力の初回登録で形式を補い、登録に失敗した場合は再試行の可否を判定する。 */
internal object A2dpRecoveryPolicy {
    const val A2DP_PROFILE = BluetoothProfile.A2DP
    const val CODEC_TYPE_APTX_ADAPTIVE = 5
    const val OFFLOAD_CODEC_FORMAT = 0x200000
    enum class Trigger { CONFIG_CHANGE, AVAILABILITY }

    fun resolveInitialA2dpOffloadFormat(
        profile: Int, stockFormat: Int, codecType: Int?, offloadSupported: Boolean, offloadDisabled: Boolean,
    ): Int? = OFFLOAD_CODEC_FORMAT.takeIf {
        profile == A2DP_PROFILE && stockFormat == 0 && codecType == CODEC_TYPE_APTX_ADAPTIVE &&
            offloadSupported && !offloadDisabled
    }

    fun isConnectedOutput(profile: Int, audioSystemDevice: Int, state: Int): Boolean =
        profile == A2DP_PROFILE && audioSystemDevice == CallAudioPolicy.INTERNAL_OUT_BLUETOOTH_A2DP &&
            state == BluetoothProfile.STATE_CONNECTED

    fun resolveCodec(
        trigger: Trigger, profile: Int, audioSystemDevice: Int, state: Int, connected: Boolean,
        hasScheduled: Boolean, codec: Int, offloadEnabled: Int, initialOffloadFormat: Int? = null,
    ): Int? {
        if (!isConnectedOutput(profile, audioSystemDevice, state) || connected || hasScheduled) return null
        // 再起動後はオフロードの有効化通知より先に aptX Adaptive を確認できることがある。
        val initialOffload = initialOffloadFormat == OFFLOAD_CODEC_FORMAT
        return when (trigger) {
            Trigger.AVAILABILITY -> OFFLOAD_CODEC_FORMAT.takeIf {
                codec != OFFLOAD_CODEC_FORMAT && (offloadEnabled == 1 || initialOffload)
            }
            Trigger.CONFIG_CHANGE -> when {
                initialOffload -> OFFLOAD_CODEC_FORMAT
                codec != 0 -> codec
                offloadEnabled == 1 -> OFFLOAD_CODEC_FORMAT
                else -> null
            }
        }
    }
}
