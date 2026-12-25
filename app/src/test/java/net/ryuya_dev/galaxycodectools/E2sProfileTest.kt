package net.ryuya_dev.galaxycodectools

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class E2sProfileTest {
    @Test fun requiresTheTestedProductAndBuild() {
        fun matches(model: String = "SM-S926B", device: String = "e2s", soc: String = "s5e9945",
                    sdk: Int = 37, build: String = "S926BXXSJEZK1") =
            E2sProfile.matches("samsung", model, device, soc, sdk, build)
        assertTrue(matches())
        assertFalse(matches(model = "SM-S921B"))
        assertFalse(matches(device = "e1s"))
        assertFalse(matches(soc = "SM8650"))
        assertFalse(matches(sdk = 36))
        assertFalse(matches(build = "S926BXXUIEZJB"))
        assertFalse(isSnapdragonEnvironment("Samsung", "hamilton", "s5e9945"))
        assertTrue(isSnapdragonEnvironment("Qualcomm", "", "pineapple"))
    }

    @Test fun existingPreferencesCannotOptIn() {
        val restored = CodecSettings(unlockOpus = true, a2dpSinkMode = true, unlockSinkOpus = true)
        val initial = E2sProfile.defaults(restored, optedIn = false)
        assertFalse(initial.masterEnabled)
        assertFalse(initial.unlockAptxHd || initial.unlockOpus || initial.unlockLhdcv5)
        assertFalse(initial.a2dpSinkMode || initial.unlockSinkOpus || initial.unlockSinkAac)
        assertFalse(initial.fastSampleRateSwitch || initial.offloadAptxHd)
    }

    @Test fun retainsOnlySoftwareCodecsAndReceiver() {
        val requested = CodecSettings(
            unlockAptxAdaptive = true, unlockAptxLl = true, unlockOpus = true,
            offloadAac = true, offloadLdac = true, a2dpSinkMode = true, unlockSinkOpus = true,
            lowLatencyMode = true, ultraLowLatencyMode = true, leAudioEnabled = true,
            hfpLc3Swb = true, hfpAptxVoice = true, leAudioCodecExtension = true,
            keepHighQualityInVoip = true, disableBluetoothMic = true,
            preset = PriorityPreset.CUSTOM, custom = mapOf(3 to 5500)
        )
        val effective = E2sProfile.defaults(requested, optedIn = true)
        assertEquals(CodecSettings(
            unlockOpus = true, offloadAptxHd = false, fastSampleRateSwitch = false,
            a2dpSinkMode = true, unlockSinkOpus = true, preset = PriorityPreset.CUSTOM,
            custom = mapOf(3 to 5500)
        ), effective)
        assertEquals(effective, E2sProfile.softwareOnly(effective))
        assertTrue(CodecPolicy.shouldUnlockSinkOpus(effective))
        assertFalse(CodecPolicy.shouldUnlockSinkOpus(effective.copy(masterEnabled = false)))
    }

    @Test fun preservesLhdcBitrateAndPreventsLoops() {
        val requested = CodecSettings(unlockLhdcv5 = true, lhdcBitrate = LhdcBitrate.HIGH_1000)
        assertEquals(LhdcBitrate.HIGH_1000, E2sProfile.softwareOnly(requested).lhdcBitrate)
        assertEquals(LhdcBitrate.HIGH_1000, E2sProfile.defaults(requested, optedIn = true).lhdcBitrate)
        assertEquals(LhdcBitrate.AUTO, E2sProfile.defaults(requested, optedIn = false).lhdcBitrate)

        assertEquals(0x8006L, CodecPolicy.lhdcV5QualitySpecific1(LhdcBitrate.MID_500))
        assertEquals(0x8007L, CodecPolicy.lhdcV5QualitySpecific1(LhdcBitrate.HIGH_900))
        assertEquals(0x8008L, CodecPolicy.lhdcV5QualitySpecific1(LhdcBitrate.HIGH_1000))
        assertEquals(0x8009L, CodecPolicy.lhdcV5QualitySpecific1(LhdcBitrate.AUTO))
        assertEquals(9, CodecPolicy.lhdcV5QualityIndex(33033L)) // 0x8109 (ABR with 400k peer cap)
        assertEquals(8, CodecPolicy.lhdcV5QualityIndex(32776L)) // 0x8008 (HIGH1_1000)
        assertEquals(null, CodecPolicy.lhdcV5QualityIndex(0L))

        val attempts = LhdcBitrateAttempts<String>()
        // Requesting 1000 kbps from ABR (0x8009) sends 0x8008 once, then stops even if peer clamps to 0x8105.
        assertEquals(0x8008L, attempts.request("buds", 0x8009L, LhdcBitrate.HIGH_1000))
        assertEquals(null, attempts.request("buds", 0x8105L, LhdcBitrate.HIGH_1000))
        // Changing target to 900 kbps sends 0x8007 once.
        assertEquals(0x8007L, attempts.request("buds", 0x8105L, LhdcBitrate.HIGH_900))
        // Already at target 900 kbps (0x8007) does nothing.
        attempts.reset("buds")
        assertEquals(null, attempts.request("buds", 0x8007L, LhdcBitrate.HIGH_900))

        // Settings serialization round-trip.
        val booleans = mutableMapOf<String, Boolean>()
        val strings = mutableMapOf<String, String>()
        val ints = mutableMapOf<String, Int>()
        requested.writeSettings(booleans::put, strings::put, ints::put)
        val restored = readCodecSettings(
            { k, d -> booleans[k] ?: d }, strings["preset"], { k, d -> ints[k] ?: d },
            strings["leAudioMode"], strings[LHDC_BITRATE_KEY],
        )
        assertEquals(LhdcBitrate.HIGH_1000, restored.lhdcBitrate)
    }
}
