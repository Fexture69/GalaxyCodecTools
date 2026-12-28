package net.ryuya_dev.galaxycodectools

import android.os.Build

/** The QTI Bluetooth controller on e2s does not imply a Snapdragon application processor. */
internal object E2sProfile {
    fun matches(
        manufacturer: String?,
        model: String?,
        device: String?,
        soc: String?,
        sdk: Int,
        build: String?,
    ) =
        manufacturer.equals("samsung", true) && model == "SM-S926B" && device == "e2s" &&
            soc.equals("s5e9945", true) && sdk == 37 && build == "S926BXXSJEZK1"

    val active by lazy {
        matches(
            Build.MANUFACTURER, Build.MODEL, Build.DEVICE, Build.SOC_MODEL,
            Build.VERSION.SDK_INT, Build.VERSION.INCREMENTAL,
        )
    }

    // Allow only A2DP software settings, even when restoring preferences from a different device.
    // On SM-S926B EZK1, SBC XQ uses pure software encoding (sbcXqSoftwareOnly), so it is safe on e2s.
    fun softwareOnly(s: CodecSettings) = CodecSettings(
        masterEnabled = s.masterEnabled,
        unlockAptxHd = s.unlockAptxHd,
        unlockLhdcv5 = s.unlockLhdcv5,
        lhdcBitrate = s.lhdcBitrate,
        unlockOpus = s.unlockOpus,
        offloadAptxHd = false,
        offloadAac = false,
        offloadLdac = false,
        sbcXqMode = s.sbcXqMode,
        fastSampleRateSwitch = false,
        preset = s.preset,
        custom = s.custom,
        a2dpSinkMode = s.a2dpSinkMode,
        unlockSinkAac = s.unlockSinkAac,
        unlockSinkOpus = s.unlockSinkOpus,
    )

    fun defaults(s: CodecSettings, optedIn: Boolean) = softwareOnly(
        if (optedIn) s else s.copy(
            masterEnabled = false,
            unlockAptxHd = false,
            unlockLhdcv5 = false,
            lhdcBitrate = LhdcBitrate.AUTO,
            unlockOpus = false,
            sbcXqMode = SbcXqMode.OFF,
            a2dpSinkMode = false,
            unlockSinkAac = false,
            unlockSinkOpus = false,
            preset = PriorityPreset.STOCK_ORDER,
        ),
    )
}
