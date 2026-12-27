package net.ryuya_dev.galaxycodectools

internal enum class BuiltinMicScope { NONE, VOIP_ONLY, ALL_RECORDING }

internal object CallAudioPolicy {
    const val MODE_NORMAL = 0
    const val MODE_RINGTONE = 1
    const val MODE_IN_CALL = 2
    const val MODE_IN_COMMUNICATION = 3
    const val MODE_CALL_SCREENING = 4
    const val MODE_CALL_REDIRECT = 5
    const val MODE_COMMUNICATION_REDIRECT = 6
    const val UID_SYSTEM = 1000
    const val UID_PHONE = 1001
    const val UID_BLUETOOTH = 1002
    private val systemCallUids = setOf(UID_SYSTEM, UID_PHONE, UID_BLUETOOTH)
    private val callModes = setOf(MODE_RINGTONE, MODE_IN_CALL, MODE_CALL_SCREENING, MODE_CALL_REDIRECT,
        MODE_COMMUNICATION_REDIRECT)
    const val AUDIO_SOURCE_VOICE_COMMUNICATION = 7
    val VOIP_CAPTURE_PRESETS = listOf(AUDIO_SOURCE_VOICE_COMMUNICATION)
    // AudioDeviceInventory.CAPTURE_PRESETS に合わせ、DEFAULT（0）は除外する。
    val ALL_CAPTURE_PRESETS = listOf(1, 5, 6, AUDIO_SOURCE_VOICE_COMMUNICATION, 9, 10)
    const val DEVICE_ROLE_PREFERRED = 1
    const val DEVICE_TYPE_BUILTIN_MIC = 15
    const val DEVICE_TYPE_EARPIECE = 1
    const val DEVICE_TYPE_SPEAKER = 2
    const val DEVICE_TYPE_WIRED_HEADSET = 3
    const val DEVICE_TYPE_BLUETOOTH_SCO = 7
    const val DEVICE_TYPE_BLUETOOTH_A2DP = 8
    const val DEVICE_TYPE_USB_DEVICE = 11
    const val DEVICE_TYPE_USB_ACCESSORY = 12
    const val DEVICE_TYPE_USB_HEADSET = 22
    const val DEVICE_TYPE_BLE_HEADSET = 26

    // 接続機器の検索には公開デバイス種別とは別の内部値を使う。
    const val INTERNAL_OUT_BLUETOOTH_A2DP = 0x80
    const val INTERNAL_OUT_BLUETOOTH_A2DP_HEADPHONES = 0x100
    const val INTERNAL_OUT_BLUETOOTH_A2DP_SPEAKER = 0x200
    const val INTERNAL_OUT_BLE_HEADSET = 0x20000000
    const val INTERNAL_OUT_BLE_SPEAKER = 0x20000001
    const val INTERNAL_OUT_BLE_HEADSET_SAMSUNG = 0x20000004
    val a2dpOutputs = setOf(INTERNAL_OUT_BLUETOOTH_A2DP, INTERNAL_OUT_BLUETOOTH_A2DP_HEADPHONES,
        INTERNAL_OUT_BLUETOOTH_A2DP_SPEAKER)
    val bleOutputs = setOf(INTERNAL_OUT_BLE_HEADSET, INTERNAL_OUT_BLE_SPEAKER, INTERNAL_OUT_BLE_HEADSET_SAMSUNG)
    val bluetoothOutputs = a2dpOutputs + bleOutputs
    val wiredOrUsbOutputs = setOf(0x4, 0x8, 0x2000, 0x4000, 0x4000000)
    private const val INPUT_BIT = Int.MIN_VALUE
    val wiredOrUsbInputs = setOf(
        INPUT_BIT or 0x10, INPUT_BIT or 0x800, INPUT_BIT or 0x1000, INPUT_BIT or 0x2000000,
    )
    private val wiredOrUsbRoutes = setOf(DEVICE_TYPE_WIRED_HEADSET, DEVICE_TYPE_USB_HEADSET,
        DEVICE_TYPE_USB_DEVICE, DEVICE_TYPE_USB_ACCESSORY)
    private val nonBluetoothRoutes = wiredOrUsbRoutes + setOf(DEVICE_TYPE_SPEAKER, DEVICE_TYPE_EARPIECE)

    fun isAppUid(uid: Int): Boolean = uid >= 0 && uid !in systemCallUids

    fun isAppCommunication(
        enabled: Boolean, audioMode: Int, modeOwnerUid: Int, telecomVoipCall: Boolean = false,
    ): Boolean = enabled && audioMode == MODE_IN_COMMUNICATION && (modeOwnerUid != UID_SYSTEM || telecomVoipCall)

    fun shouldBlockVoipSco(enabled: Boolean, audioMode: Int, telecomVoipCall: Boolean = false): Boolean =
        shouldBlockBluetoothSco(enabled, false, audioMode, telecomVoipCall = telecomVoipCall)

    fun shouldBlockBluetoothSco(
        keepHighQualityInVoip: Boolean, disableBluetoothMic: Boolean, audioMode: Int,
        modeOwnerUid: Int = -1, callerUid: Int = -1,
        pendingAppCommunication: Boolean = false, telecomVoipCall: Boolean = false,
    ): Boolean {
        val enabled = keepHighQualityInVoip || disableBluetoothMic
        if (callerUid in systemCallUids) {
            return callerUid == UID_SYSTEM && modeOwnerUid == UID_SYSTEM &&
                isAppCommunication(enabled, audioMode, modeOwnerUid, telecomVoipCall)
        }
        if (callerUid < -1) return false
        // 通常録音のマイク設定は従来どおり適用し、通話開始前の追加判定には呼び出し元を必須とする。
        if (audioMode == MODE_NORMAL) return disableBluetoothMic ||
            (keepHighQualityInVoip && pendingAppCommunication && callerUid >= 0)
        return isAppCommunication(enabled, audioMode, modeOwnerUid, telecomVoipCall)
    }

    fun shouldUseA2dpDefaultCommunicationDevice(
        enabled: Boolean, audioMode: Int, modeOwnerUid: Int, stockDevicePresent: Boolean,
        hasWiredOrUsbOutput: Boolean = false, telecomVoipCall: Boolean = false,
    ): Boolean = isAppCommunication(enabled, audioMode, modeOwnerUid, telecomVoipCall) &&
        !stockDevicePresent && !hasWiredOrUsbOutput

    fun shouldRedirectScoCommunicationDevice(
        enabled: Boolean, audioMode: Int, modeOwnerUid: Int, stockDeviceType: Int?, scoRequested: Boolean,
        telecomVoipCall: Boolean = false,
    ): Boolean = isAppCommunication(enabled, audioMode, modeOwnerUid, telecomVoipCall) &&
        (stockDeviceType == DEVICE_TYPE_BLUETOOTH_SCO || (stockDeviceType == null && scoRequested))

    fun shouldRedirectScoClientRoute(
        enabled: Boolean, audioMode: Int, modeOwnerUid: Int, callerUid: Int, requestedDeviceType: Int?,
        pendingAppCommunication: Boolean = false, telecomVoipCall: Boolean = false,
    ): Boolean {
        if (!enabled || callerUid < 0 || requestedDeviceType != DEVICE_TYPE_BLUETOOTH_SCO) return false
        if (callerUid in systemCallUids) {
            return callerUid == UID_SYSTEM && telecomVoipCall && audioMode == MODE_IN_COMMUNICATION
        }
        return isAppCommunication(enabled, audioMode, modeOwnerUid, telecomVoipCall) ||
            (audioMode == MODE_NORMAL && pendingAppCommunication)
    }

    fun shouldExposeBluetoothForActiveA2dpCommunication(
        enabled: Boolean, audioMode: Int, modeOwnerUid: Int, activeDeviceType: Int?, reportedDeviceType: Int?,
        telecomVoipCall: Boolean = false,
    ): Boolean = isAppCommunication(enabled, audioMode, modeOwnerUid, telecomVoipCall) &&
        activeDeviceType == DEVICE_TYPE_BLUETOOTH_A2DP && reportedDeviceType != DEVICE_TYPE_BLUETOOTH_SCO &&
        reportedDeviceType != DEVICE_TYPE_BLE_HEADSET

    fun shouldForceBuiltinMicForVoip(
        enabled: Boolean, audioMode: Int, modeOwnerUid: Int, preferredCommDeviceType: Int?, hasConnectedBtOutput: Boolean,
        telecomVoipCall: Boolean = false,
    ): Boolean = isAppCommunication(enabled, audioMode, modeOwnerUid, telecomVoipCall) &&
        hasConnectedBtOutput && preferredCommDeviceType !in nonBluetoothRoutes

    fun builtinMicScope(
        keepHighQualityInVoip: Boolean, disableBluetoothMic: Boolean, audioMode: Int, modeOwnerUid: Int,
        preferredCommDeviceType: Int?, hasConnectedBtOutput: Boolean, hasWiredOrUsbMic: Boolean,
        telecomVoipCall: Boolean = false,
    ): BuiltinMicScope = when {
        audioMode in callModes -> BuiltinMicScope.NONE
        audioMode == MODE_IN_COMMUNICATION && modeOwnerUid == UID_SYSTEM && !telecomVoipCall -> BuiltinMicScope.NONE
        hasWiredOrUsbMic || preferredCommDeviceType in wiredOrUsbRoutes -> BuiltinMicScope.NONE
        disableBluetoothMic && hasConnectedBtOutput -> BuiltinMicScope.ALL_RECORDING
        shouldForceBuiltinMicForVoip(keepHighQualityInVoip, audioMode, modeOwnerUid, preferredCommDeviceType,
            hasConnectedBtOutput, telecomVoipCall) -> BuiltinMicScope.VOIP_ONLY
        else -> BuiltinMicScope.NONE
    }
}
