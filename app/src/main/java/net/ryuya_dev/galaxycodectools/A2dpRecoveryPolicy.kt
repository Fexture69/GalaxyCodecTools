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
        hasScheduled: Boolean, codec: Int, offloadEnabled: Int,
    ): Int? {
        if (!isConnectedOutput(profile, audioSystemDevice, state) || connected || hasScheduled) return null
        // 設定変更では通知された形式を優先し、初回登録の失敗時は別の形式でだけ再試行する。
        if (trigger == Trigger.CONFIG_CHANGE && codec != 0) return codec
        return OFFLOAD_CODEC_FORMAT.takeIf { offloadEnabled == 1 && codec != OFFLOAD_CODEC_FORMAT }
    }
}
