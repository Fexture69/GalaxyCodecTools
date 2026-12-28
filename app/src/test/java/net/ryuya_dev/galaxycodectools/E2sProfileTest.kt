package net.ryuya_dev.galaxycodectools

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class E2sProfileTest {
    @Test
    fun matchesOnlyTheVerifiedEzk1Build() {
        assertTrue(E2sProfile.matches("samsung", "SM-S926B", "e2s", "s5e9945", 37, "S926BXXSJEZK1"))
        assertFalse(E2sProfile.matches("samsung", "SM-S926B", "e2s", "s5e9945", 36, "S926BXXSJEZK1"))
        assertFalse(E2sProfile.matches("samsung", "SM-S926B", "e2s", "s5e9945", 37, "S926BXXU1AAAA"))
        assertFalse(E2sProfile.matches("samsung", "SM-S926U", "e2q", "SM8650", 37, "S926BXXSJEZK1"))
    }

    @Test
    fun softwareOnlyKeepsExynosSoftwareCodecsAndBlocksSnapdragonOffload() {
        val full = CodecSettings(
            masterEnabled = true,
            unlockAptxAdaptive = true,
            unlockAptxLl = true,
            unlockAptxHd = true,
            unlockLhdcv5 = true,
            lhdcBitrate = LhdcBitrate.HIGH_1000,
            unlockOpus = true,
            offloadAptxHd = true,
            offloadAac = true,
            offloadLdac = true,
            sbcXqMode = SbcXqMode.AUTO,
            preset = PriorityPreset.UNIVERSAL_HQ,
            custom = mapOf(6 to 4501),
            a2dpSinkMode = true,
            unlockSinkOpus = true,
            unlockSinkAac = true,
            lowLatencyMode = true,
            ultraLowLatencyMode = true,
            fastSampleRateSwitch = true,
            leAudioEnabled = true,
            hfpLc3Swb = true,
            hfpAptxVoice = true,
            keepHighQualityInVoip = true,
            disableBluetoothMic = true,
        )
        val filtered = E2sProfile.softwareOnly(full)
        assertTrue(filtered.masterEnabled)
        assertTrue(filtered.unlockAptxHd)
        assertTrue(filtered.unlockLhdcv5)
        assertEquals(LhdcBitrate.HIGH_1000, filtered.lhdcBitrate)
        assertTrue(filtered.unlockOpus)
        assertEquals(SbcXqMode.AUTO, filtered.sbcXqMode)
        assertTrue(filtered.sbcXqSoftwareOnly)
        assertFalse(filtered.sbcXqHardwareOffload)
        assertTrue(filtered.a2dpSinkMode)
        assertTrue(filtered.unlockSinkAac)
        assertTrue(filtered.unlockSinkOpus)
        assertEquals(PriorityPreset.UNIVERSAL_HQ, filtered.preset)

        // All Snapdragon-only ADSP / offload / system_server flags are forced off
        assertFalse(filtered.unlockAptxAdaptive)
        assertFalse(filtered.unlockAptxLl)
        assertFalse(filtered.offloadAptxHd)
        assertFalse(filtered.offloadAac)
        assertFalse(filtered.offloadLdac)
        assertFalse(filtered.lowLatencyMode)
        assertFalse(filtered.ultraLowLatencyMode)
        assertFalse(filtered.fastSampleRateSwitch)
        assertFalse(filtered.leAudioEnabled)
        assertFalse(filtered.hfpLc3Swb)
        assertFalse(filtered.hfpAptxVoice)
        assertFalse(filtered.keepHighQualityInVoip)
        assertFalse(filtered.disableBluetoothMic)
    }

    @Test
    fun defaultsStartDisabledUntilOptedIn() {
        val raw = CodecSettings(
            masterEnabled = true,
            unlockAptxHd = true,
            unlockLhdcv5 = true,
            lhdcBitrate = LhdcBitrate.HIGH_900,
            sbcXqMode = SbcXqMode.XQ_551,
        )
        val initial = E2sProfile.defaults(raw, optedIn = false)
        assertFalse(initial.masterEnabled)
        assertFalse(initial.unlockAptxHd)
        assertFalse(initial.unlockLhdcv5)
        assertEquals(LhdcBitrate.AUTO, initial.lhdcBitrate)
        assertEquals(SbcXqMode.OFF, initial.sbcXqMode)

        val opted = E2sProfile.defaults(raw, optedIn = true)
        assertTrue(opted.masterEnabled)
        assertTrue(opted.unlockLhdcv5)
        assertEquals(LhdcBitrate.HIGH_900, opted.lhdcBitrate)
        assertEquals(SbcXqMode.XQ_551, opted.sbcXqMode)
    }

    @Test
    fun lhdc1000Promotes48kHzTo96kHzWhenPeerSupports96kHz() {
        assertEquals(8, CodecPolicy.lhdcV5TargetSampleRate(LhdcBitrate.HIGH_1000, 2, 1 or 2 or 8))
        assertEquals(8, CodecPolicy.lhdcV5TargetSampleRate(LhdcBitrate.HIGH_1000, 1, 1 or 8))
        assertEquals(2, CodecPolicy.lhdcV5TargetSampleRate(LhdcBitrate.HIGH_1000, 2, 1 or 2))
        assertEquals(2, CodecPolicy.lhdcV5TargetSampleRate(LhdcBitrate.HIGH_900, 2, 1 or 2 or 8))
        assertEquals(8, CodecPolicy.lhdcV5TargetSampleRate(LhdcBitrate.HIGH_1000, 8, 1 or 2 or 8))

        assertFalse(CodecPolicy.shouldApplyLhdcBitrate(toggled = false, connectionState = 1))
        assertTrue(CodecPolicy.shouldApplyLhdcBitrate(toggled = false, connectionState = 2))
        assertTrue(CodecPolicy.shouldApplyLhdcBitrate(toggled = true, connectionState = 1))

        val attempts = LhdcBitrateAttempts<String>()
        val first = attempts.request("buds", 0x8009L, LhdcBitrate.HIGH_1000, 2, 8)
        assertEquals(0x8008L, first)
        assertNull(attempts.request("buds", 0x8008L, LhdcBitrate.HIGH_1000, 8, 8))
    }
}
