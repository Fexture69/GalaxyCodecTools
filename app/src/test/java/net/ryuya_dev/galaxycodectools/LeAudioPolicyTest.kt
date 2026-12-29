package net.ryuya_dev.galaxycodectools

import net.ryuya_dev.galaxycodectools.LeAudioMode.AUTO
import net.ryuya_dev.galaxycodectools.LeAudioMode.HIGH_QUALITY
import net.ryuya_dev.galaxycodectools.LeAudioMode.LOW_LATENCY
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.BITS_PER_SAMPLE_16
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.BITS_PER_SAMPLE_24
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.CHANNEL_COUNT_1
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.CHANNEL_COUNT_2
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.CODEC_LC3
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.CODEC_OPUS
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.CODEC_OPUS_HI_RES
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.CODEC_VENDOR_SPECIFIC
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.FRAME_10000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.FRAME_20000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.FRAME_7500
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_8000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_16000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_24000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_32000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_44100
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_48000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_88200
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.SAMPLE_RATE_96000
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.selectPreferredOutput
import net.ryuya_dev.galaxycodectools.LeAudioPolicy.selectPreferredOutputs
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

class LeAudioPolicyTest {
    @Test fun microphoneOptOutMasksOnlyInputWithoutRequiringCodecControl() {
        val settings = CodecSettings(disableBluetoothMic = true)
        assertFalse(settings.leAudioActive)
        with(LeAudioPolicy) {
            assertEquals(1, DIRECTION_OUT)
            assertEquals(2, DIRECTION_IN)
            for (directions in 0..7) {
                assertEquals(directions, maskAudioDirections(false, directions))
                assertEquals(directions and 5, maskAudioDirections(settings.disableBluetoothMicActive, directions))
            }
            assertEquals(DIRECTION_OUT, maskAudioDirections(true, DIRECTION_IN or DIRECTION_OUT))
            val state = formatStateSummary("installed", null, null, emptyList(), AUTO, null, false,
                btMicOff = settings.disableBluetoothMicActive)
            assertTrue(";btMicOff=true" in state)
            assertFalse("btMicOff" in formatStateSummary("installed", null, null, emptyList(), AUTO, null, false))
        }
    }

    private val lc3 = LeAudioCodecSpec(CODEC_LC3, 1001, SAMPLE_RATE_48000, BITS_PER_SAMPLE_16,
        CHANNEL_COUNT_2, FRAME_10000, 120)
    private val opus = LeAudioCodecSpec(CODEC_OPUS, 2001, SAMPLE_RATE_48000, BITS_PER_SAMPLE_16,
        frameDuration = FRAME_10000)
    private val hiRes = LeAudioCodecSpec(CODEC_OPUS_HI_RES, 3001, SAMPLE_RATE_96000, BITS_PER_SAMPLE_24,
        frameDuration = FRAME_10000)
    private val vendor = lc3.copy(codecType = CODEC_VENDOR_SPECIFIC, sampleRate = SAMPLE_RATE_96000)
    private val ascsUuid = "0000184E-0000-1000-8000-00805F9B34FB"
    private val bassUuid = "0000184F-0000-1000-8000-00805F9B34FB"
    private val batteryUuid = "0000180f-0000-1000-8000-00805f9b34fb"

    @Test fun manualOutputsResolveOnlyCombinationsWithinTheSameCapability() {
        val combined = lc3.copy(sampleRate = SAMPLE_RATE_8000 or SAMPLE_RATE_16000 or SAMPLE_RATE_24000 or
            SAMPLE_RATE_32000 or SAMPLE_RATE_48000,
            frameDuration = FRAME_7500 or FRAME_10000, octetsPerFrame = 0)
        val choices = LeAudioPolicy.manualOutputs(listOf(combined, hiRes, combined, lc3))
        assertEquals(3, choices.size)
        assertTrue(choices.any { it.matchesCurrent(lc3.copy(frameDuration = FRAME_7500, octetsPerFrame = 90)) })
        assertTrue(choices.all { it.priority == LeAudioPolicy.CODEC_PRIORITY_HIGHEST })
        assertTrue(choices.any { it.matchesCurrent(lc3) })
        assertTrue(choices.any { it.matchesCurrent(hiRes) })
        assertFalse(choices.any { it.sampleRate == SAMPLE_RATE_96000 && it.frameDuration == FRAME_7500 })
        assertFalse(choices.any { it.codecType == CODEC_LC3 && it.bitsPerSample == BITS_PER_SAMPLE_24 })
    }

    private val voiceOutputs = listOf(SAMPLE_RATE_8000, SAMPLE_RATE_16000, SAMPLE_RATE_24000, SAMPLE_RATE_32000)
        .map { lc3.copy(sampleRate = it, octetsPerFrame = if (it == SAMPLE_RATE_8000) 20 else 0) }

    @Test fun mediaRatesExcludeVoiceOutputsFromManualChoicesAndAllFallbacks() {
        for (rate in listOf(SAMPLE_RATE_44100, SAMPLE_RATE_48000, SAMPLE_RATE_88200, SAMPLE_RATE_96000)) {
            val long = lc3.copy(sampleRate = rate)
            val short = long.copy(frameDuration = FRAME_7500, octetsPerFrame = 90)
            val selectable = voiceOutputs + listOf(short, long)
            val manual = LeAudioPolicy.manualOutputs(selectable)
            assertEquals(listOf(rate to FRAME_7500, rate to FRAME_10000), manual.map { it.sampleRate to it.frameDuration })
            // 現在のレートによる下限がなくても、再試行の最後まで通話用レートを使わない。
            for (mode in listOf(LOW_LATENCY, HIGH_QUALITY)) {
                val targets = selectPreferredOutputs(selectable, null, mode, false)
                assertEquals(listOf(rate, rate), targets.map { it.sampleRate })
            }
        }
    }

    @Test fun voiceOnlyDevicesKeepAllRatesForManualAndAutomaticSelection() {
        val rates = voiceOutputs.map { it.sampleRate }.toSet()
        assertEquals(rates, LeAudioPolicy.manualOutputs(voiceOutputs).map { it.sampleRate }.toSet())
        for (mode in listOf(LOW_LATENCY, HIGH_QUALITY)) {
            assertEquals(rates, selectPreferredOutputs(voiceOutputs, null, mode, false).map { it.sampleRate }.toSet())
            // 無効なコーデックやロック中の Opus はメディア出力として数えない。
            val selectable = voiceOutputs + opus + lc3.copy(codecType = LeAudioPolicy.CODEC_INVALID)
            assertEquals(rates, selectPreferredOutputs(selectable, null, mode, false).map { it.sampleRate }.toSet())
        }
    }

    @Test fun manualOutputRetainsCurrentValuesOnlyInsideTheAdvertisedRange() {
        val range = lc3.copy(channelCount = CHANNEL_COUNT_1 or CHANNEL_COUNT_2,
            octetsPerFrame = 0, minOctetsPerFrame = 100, maxOctetsPerFrame = 155)
        val output = LeAudioPolicy.manualOutputs(listOf(range), lc3).single()
        assertTrue(output.matchesCurrent(lc3))
        assertEquals("LC3 · 48 kHz · 16 bit · 10 ms · 96 kbps", LeAudioPolicy.outputLabel(output))
        assertEquals("Opus Hi-Res · 96 kHz · 24 bit · 10 ms", LeAudioPolicy.outputLabel(hiRes, bitrate = false))
        val outsideRange = lc3.copy(octetsPerFrame = 160)
        assertEquals(155, LeAudioPolicy.manualOutputs(listOf(range), outsideRange).single().octetsPerFrame)
    }

    @Test fun manualOutputComparisonIncludesVendorButIgnoresPriorityAndCapabilityBounds() {
        val output = vendor.copy(vendorLabel = "aptX Lite")
        assertTrue(output.matchesManualOutput(output.copy(priority = 0, maxOctetsPerFrame = 155)))
        assertFalse(output.matchesManualOutput(output.copy(vendorLabel = "aptX Adaptive LE")))
        assertFalse(output.matchesManualOutput(output.copy(octetsPerFrame = 100)))
        assertFalse(output.matchesManualOutput(null))
    }

    @Test fun manualOutputPairsInputByCodecAndDurationAndCanBeCleared() {
        val selectable = listOf(lc3.copy(bitsPerSample = BITS_PER_SAMPLE_16 or BITS_PER_SAMPLE_24,
            frameDuration = FRAME_7500 or FRAME_10000, channelCount = CHANNEL_COUNT_1 or CHANNEL_COUNT_2,
            octetsPerFrame = 0))
        val output = LeAudioPolicy.manualOutputs(selectable).single {
            it.bitsPerSample == BITS_PER_SAMPLE_24 && it.frameDuration == FRAME_7500
        }
        assertEquals(CHANNEL_COUNT_1, output.channelCount)
        assertEquals(90, output.octetsPerFrame)
        val microphone = lc3.copy(sampleRate = SAMPLE_RATE_16000, frameDuration = FRAME_7500,
            octetsPerFrame = 0, priority = -1)
        val input = LeAudioPolicy.selectMatchingInput(listOf(hiRes, lc3, microphone), opus, output)
        assertEquals(microphone.copy(priority = 0, octetsPerFrame = 30), input)
        val clear = LeAudioPolicy.clearPreferenceSpec(output)
        assertEquals(LeAudioCodecSpec(CODEC_LC3, priority = LeAudioPolicy.CODEC_PRIORITY_DISABLED), clear)
    }

    @Test fun highQualityReplacesAllSubgroupsWithoutChangingStockArray() {
        val stock = intArrayOf(0, 1, -1, 2)
        assertSame(stock, LeAudioPolicy.enforceBroadcastHighQuality(false, stock))
        val updated = LeAudioPolicy.enforceBroadcastHighQuality(true, stock)
        assertArrayEquals(intArrayOf(1, 1, 1, 1), updated)
        assertArrayEquals(intArrayOf(0, 1, -1, 2), stock)
        assertSame(updated, LeAudioPolicy.enforceBroadcastHighQuality(true, updated))
        assertTrue(LeAudioPolicy.enforceBroadcastHighQuality(true, intArrayOf()).isEmpty())
    }

    @Test fun vendorNamesRequireBothIdentifiersAndExtendDiagnostics() {
        assertEquals("aptX Adaptive LE", LeAudioPolicy.vendorCodecLabel(0x000a, 1))
        assertEquals("aptX Lite", LeAudioPolicy.vendorCodecLabel(0x000a, 2))
        assertNull(LeAudioPolicy.vendorCodecLabel(0x000a, 3))
        assertNull(LeAudioPolicy.vendorCodecLabel(0x000b, 1))
        val named = vendor.copy(vendorLabel = LeAudioPolicy.vendorCodecLabel(0x000a, 1))
        val state = LeAudioPolicy.formatStateSummary("installed", 1, named, listOf(vendor), AUTO, null, false,
            auracast = true, codecExt = false)
        assertTrue("out=aptX Adaptive LE/" in state)
        assertTrue("sel=Vendor/" in state)
        assertTrue(";auracast=true;codecExt=false" in state)
    }

    @Test fun onlyAscsConfirmsUnicastAudioAndBothUuidsIgnoreCase() {
        for (uuids in listOf(emptyList(), listOf(batteryUuid, "184e"))) {
            assertFalse(LeAudioPolicy.hasLeAudioUuid(uuids))
            assertFalse(LeAudioPolicy.hasLeAudioOrBassUuid(uuids))
        }
        for (uuid in listOf(ascsUuid, ascsUuid.lowercase())) {
            assertFalse(LeAudioPolicy.hasBassUuid(listOf(batteryUuid, uuid)))
            assertTrue(LeAudioPolicy.hasLeAudioUuid(listOf(batteryUuid, uuid)))
            assertTrue(LeAudioPolicy.hasLeAudioOrBassUuid(listOf(uuid)))
        }
        for (uuid in listOf(bassUuid, bassUuid.lowercase())) {
            assertTrue(LeAudioPolicy.hasBassUuid(listOf(batteryUuid, uuid)))
            assertFalse(LeAudioPolicy.hasLeAudioUuid(listOf(uuid)))
            assertTrue(LeAudioPolicy.hasLeAudioOrBassUuid(listOf(batteryUuid, uuid)))
        }
    }

    @Test fun classicAudioUuidsMatchOnlyTheAdvertisedProfileIgnoringCase() = with(LeAudioPolicy) {
        val sink = "0000110B-0000-1000-8000-00805F9B34FB"
        val hfp = "0000111E-0000-1000-8000-00805F9B34FB"
        assertTrue(hasA2dpSinkUuid(listOf(ascsUuid, sink)))
        assertFalse(hasHfpUuid(listOf(ascsUuid, sink)))
        assertTrue(hasHfpUuid(listOf(ascsUuid, hfp)))
        assertFalse(hasA2dpSinkUuid(listOf(ascsUuid, hfp)))
        for (uuids in listOf(emptyList(), listOf(ascsUuid, bassUuid, "110b", "111e"))) {
            assertFalse(hasA2dpSinkUuid(uuids))
            assertFalse(hasHfpUuid(uuids))
        }
    }

    @Test fun samsungPolicyPreservesStockApprovalAndExplicitOptOut() {
        assertTrue(LeAudioPolicy.shouldAllowBySsPolicy(false, true, emptyList(), 0))
        assertFalse(LeAudioPolicy.shouldAllowBySsPolicy(false, false, listOf(ascsUuid), -1))
        for (uuid in listOf(ascsUuid, bassUuid)) {
            assertFalse(LeAudioPolicy.shouldAllowBySsPolicy(true, false, listOf(uuid), 0))
            for (policy in listOf(-1, 100, null)) {
                assertTrue(LeAudioPolicy.shouldAllowBySsPolicy(true, false, listOf(uuid), policy))
            }
        }
        assertFalse(LeAudioPolicy.shouldAllowBySsPolicy(true, false, listOf(batteryUuid), -1))
        assertFalse(LeAudioPolicy.shouldAllowBySsPolicy(true, false, emptyList(), 100))
    }

    @Test fun offloadKeepsOriginalEntriesAndAppendsOnlyMissingOpusTypes() {
        val original = listOf(lc3, vendor, lc3.copy(octetsPerFrame = 80))
        fun augment(list: List<LeAudioCodecSpec>, enabled: Boolean = true, unlock: Boolean = true) =
            LeAudioPolicy.augmentOffloadCodecList(list, enabled, unlock)
        assertSame(original, augment(original, enabled = false))
        assertSame(original, augment(original, unlock = false))
        val full = augment(original)
        assertEquals(original + opus + hiRes, full)
        assertSame(full, augment(full))
        val existing = opus.copy(priority = -1, octetsPerFrame = 30)
        assertEquals(original + existing + hiRes, augment(original + existing))
        assertEquals(listOf(hiRes, opus), augment(listOf(hiRes)))
        assertEquals(listOf(opus, hiRes), augment(emptyList()))
    }

    @Test fun autoEmptyAndFilteredCandidatesDoNotRequestAChange() {
        assertNull(selectPreferredOutput(listOf(hiRes), lc3, AUTO, true))
        for (mode in listOf(HIGH_QUALITY, LOW_LATENCY)) {
            assertNull(selectPreferredOutput(emptyList(), null, mode, true))
            assertNull(selectPreferredOutput(listOf(opus, hiRes), null, mode, false))
            assertNull(selectPreferredOutput(listOf(LeAudioCodecSpec(LeAudioPolicy.CODEC_INVALID)), null, mode, true))
        }
    }

    private fun assertPreferred(mode: LeAudioMode, winner: LeAudioCodecSpec, other: LeAudioCodecSpec, unlock: Boolean = true) {
        val expected = winner.copy(priority = 1_000_000,
            octetsPerFrame = winner.octetsPerFrame.takeIf { it > 0 } ?: winner.maxOctetsPerFrame)
        assertEquals(expected, selectPreferredOutput(listOf(other, winner), null, mode, unlock))
        assertEquals(expected, selectPreferredOutput(listOf(winner, other), null, mode, unlock))
    }

    @Test fun qualityRanksTypeThenRateDepthOctetsAndTenMillisecondFrames() {
        assertPreferred(HIGH_QUALITY, hiRes, opus)
        assertPreferred(HIGH_QUALITY, opus, vendor)
        assertPreferred(HIGH_QUALITY, vendor, lc3)
        assertPreferred(HIGH_QUALITY, vendor, hiRes, unlock = false)
        assertPreferred(HIGH_QUALITY, lc3, opus, unlock = false)
        assertPreferred(HIGH_QUALITY, lc3.copy(sampleRate = SAMPLE_RATE_96000), lc3.copy(bitsPerSample = BITS_PER_SAMPLE_24))
        assertPreferred(HIGH_QUALITY, lc3.copy(bitsPerSample = BITS_PER_SAMPLE_24), lc3.copy(octetsPerFrame = 200))
        val range = lc3.copy(frameDuration = FRAME_7500, octetsPerFrame = 0, minOctetsPerFrame = 80, maxOctetsPerFrame = 155)
        assertPreferred(HIGH_QUALITY, range, lc3)
        assertPreferred(HIGH_QUALITY, lc3, range.copy(octetsPerFrame = 100))
        assertPreferred(HIGH_QUALITY, lc3, lc3.copy(frameDuration = FRAME_7500))
    }

    @Test fun qualityComparesExpandedOctetsBeforeStoppingAtCurrent() {
        val fixed = lc3.copy(octetsPerFrame = 100, maxOctetsPerFrame = 200)
        val unspecified = lc3.copy(octetsPerFrame = 0)
        for (values in listOf(listOf(fixed, unspecified, lc3), listOf(unspecified, lc3, fixed))) {
            fun targets(current: LeAudioCodecSpec?) = selectPreferredOutputs(values, current, HIGH_QUALITY, false)
                .map { it.octetsPerFrame }
            assertEquals(listOf(155, 120, 100), targets(null))
            assertEquals(listOf(155), targets(lc3))
            assertEquals(emptyList<Int>(), targets(lc3.copy(octetsPerFrame = 155)))
        }
    }

    @Test fun latencyPrioritizesShortFramesThen48kThenMoreOctets() {
        val short = hiRes.copy(frameDuration = FRAME_7500)
        assertPreferred(LOW_LATENCY, short, lc3)
        assertPreferred(LOW_LATENCY, lc3, short, unlock = false)
        assertPreferred(LOW_LATENCY, hiRes, lc3.copy(frameDuration = FRAME_20000))
        assertPreferred(LOW_LATENCY, lc3, vendor.copy(octetsPerFrame = 180))
        assertPreferred(LOW_LATENCY, opus.copy(maxOctetsPerFrame = 130), lc3)
        assertPreferred(LOW_LATENCY, lc3, opus.copy(octetsPerFrame = 99))
    }

    @Test fun lowLatencyFallbackKeepsTheCurrent48kSampleRate() {
        val short = lc3.copy(frameDuration = FRAME_7500, octetsPerFrame = 0)
        val selectable = listOf(SAMPLE_RATE_16000, SAMPLE_RATE_24000, SAMPLE_RATE_32000, SAMPLE_RATE_48000)
            .map { short.copy(sampleRate = it) } + lc3.copy(octetsPerFrame = 0)
        val expected = listOf(90, 75).map {
            short.copy(priority = LeAudioPolicy.CODEC_PRIORITY_HIGHEST, octetsPerFrame = it)
        }
        assertEquals(expected, selectPreferredOutputs(selectable, lc3, LOW_LATENCY, false))
    }

    @Test fun combinedCapabilitiesResolveToASingleRateDepthAndDuration() {
        val combined = lc3.copy(sampleRate = SAMPLE_RATE_48000 or SAMPLE_RATE_96000,
            bitsPerSample = BITS_PER_SAMPLE_16 or BITS_PER_SAMPLE_24,
            channelCount = CHANNEL_COUNT_1 or CHANNEL_COUNT_2,
            frameDuration = FRAME_7500 or FRAME_10000 or FRAME_20000)
        val expected = lc3.copy(priority = 1_000_000, bitsPerSample = BITS_PER_SAMPLE_24, channelCount = CHANNEL_COUNT_1)
        assertEquals(expected.copy(sampleRate = SAMPLE_RATE_96000),
            selectPreferredOutput(listOf(combined), null, HIGH_QUALITY, false))
        assertEquals(expected.copy(frameDuration = FRAME_7500),
            selectPreferredOutput(listOf(combined), null, LOW_LATENCY, false))
        assertNull(selectPreferredOutput(listOf(combined), expected.copy(frameDuration = FRAME_7500), LOW_LATENCY, false))
    }

    @Test fun equivalentOutputDoesNotTriggerReconfiguration() {
        val candidate = lc3.copy(priority = -1, octetsPerFrame = 0, maxOctetsPerFrame = 120)
        for (mode in listOf(HIGH_QUALITY, LOW_LATENCY)) {
            assertNull(selectPreferredOutput(listOf(candidate), lc3, mode, false))
            for (other in listOf(opus, lc3.copy(sampleRate = SAMPLE_RATE_32000), lc3.copy(bitsPerSample = BITS_PER_SAMPLE_24),
                lc3.copy(frameDuration = FRAME_7500), lc3.copy(octetsPerFrame = 119), lc3.copy(channelCount = CHANNEL_COUNT_1))) {
                val target = selectPreferredOutput(listOf(candidate), other, mode, false)
                assertEquals(120, target?.octetsPerFrame)
                assertEquals(1_000_000, target?.priority)
            }
        }
    }

    @Test fun onlyLowLatencyRejectsResolvedRatesBelowTheCurrentRate() {
        val current = lc3.copy(sampleRate = SAMPLE_RATE_96000)
        val combined = lc3.copy(sampleRate = SAMPLE_RATE_48000 or SAMPLE_RATE_96000)
        assertNull(selectPreferredOutput(listOf(lc3, combined), current, LOW_LATENCY, false))
        assertEquals(SAMPLE_RATE_48000, selectPreferredOutput(listOf(lc3), current, HIGH_QUALITY, false)?.sampleRate)
        assertEquals(SAMPLE_RATE_48000,
            selectPreferredOutput(listOf(lc3), current.copy(sampleRate = 0), LOW_LATENCY, false)?.sampleRate)
    }

    @Test fun unknownLc3OctetsExpandInModeOrderAndRemoveDuplicates() {
        val long = lc3.copy(octetsPerFrame = 0)
        val short = long.copy(frameDuration = FRAME_7500)
        val selectable = listOf(short, long, long.copy(priority = -1), short)
        val quality = selectPreferredOutputs(selectable, null, HIGH_QUALITY, false)
        assertEquals(listOf(155, 120, 100, 90, 75), quality.map { it.octetsPerFrame })
        assertTrue(quality.all { it.priority == LeAudioPolicy.CODEC_PRIORITY_HIGHEST })
        val latency = selectPreferredOutputs(selectable, null, LOW_LATENCY, false)
        assertEquals(listOf(90, 75, 120, 100), latency.map { it.octetsPerFrame })
        assertEquals(quality.first(), selectPreferredOutput(selectable, null, HIGH_QUALITY, false))
        assertTrue(selectPreferredOutputs(selectable, null, AUTO, true).isEmpty())
    }

    @Test fun fallbackStopsBeforeTheCurrentConfigurationEvenAcrossFrameLengths() {
        val long = lc3.copy(octetsPerFrame = 0)
        val selectable = listOf(long, long.copy(frameDuration = FRAME_7500))
        fun octets(current: Int) = selectPreferredOutputs(selectable, lc3.copy(octetsPerFrame = current),
            HIGH_QUALITY, false).map { it.octetsPerFrame }
        assertEquals(listOf(155), octets(120))
        assertEquals(listOf(155, 120), octets(100))
        assertTrue(octets(155).isEmpty())
        assertNull(selectPreferredOutput(selectable, lc3.copy(octetsPerFrame = 155), HIGH_QUALITY, false))
    }

    @Test fun reportedOctetsTakePrecedenceAndUnknownLc3FormatsAreSkipped() {
        val ranged = lc3.copy(octetsPerFrame = 0, minOctetsPerFrame = 60, maxOctetsPerFrame = 110)
        fun octets(vararg specs: LeAudioCodecSpec) =
            selectPreferredOutputs(specs.toList(), null, HIGH_QUALITY, true).map { it.octetsPerFrame }
        assertEquals(listOf(110), octets(ranged))
        assertEquals(listOf(95), octets(ranged.copy(octetsPerFrame = 95)))
        assertEquals(listOf(110), octets(ranged, lc3.copy(octetsPerFrame = 110)))
        assertTrue(octets(lc3.copy(octetsPerFrame = 0, frameDuration = FRAME_20000)).isEmpty())
        assertEquals(listOf(0), octets(opus))
    }

    @Test fun standardLc3OctetsApplyToBothDirectionsWithoutUsingVendorSizeForInput() {
        val sizes = listOf(
            Triple(SAMPLE_RATE_16000, 40, 30), Triple(SAMPLE_RATE_24000, 60, 45),
            Triple(SAMPLE_RATE_32000, 80, 60), Triple(SAMPLE_RATE_48000, 120, 90),
        )
        for ((rate, long, short) in sizes) {
            for ((frame, expected) in listOf(FRAME_10000 to long, FRAME_7500 to short)) {
                val spec = lc3.copy(sampleRate = rate, frameDuration = frame, octetsPerFrame = 0)
                val output = selectPreferredOutput(listOf(spec), null, LOW_LATENCY, false)!!
                assertEquals(expected, output.octetsPerFrame)
                assertEquals(expected, LeAudioPolicy.selectMatchingInput(listOf(spec), null, output).octetsPerFrame)
            }
        }
    }

    @Test fun inputPrefersTheOutputRateEvenWhen48kHasHigherPriority() {
        val rates = listOf(SAMPLE_RATE_16000 to 40, SAMPLE_RATE_24000 to 60, SAMPLE_RATE_32000 to 80)
        val inputs = listOf(lc3) + rates.map { (rate, _) ->
            lc3.copy(sampleRate = rate, priority = 0, octetsPerFrame = 0)
        }
        for ((rate, octets) in rates) {
            val output = lc3.copy(sampleRate = rate, octetsPerFrame = octets)
            val input = LeAudioPolicy.selectMatchingInput(inputs, lc3, output)
            assertEquals(output.copy(priority = 0), input)
        }
    }

    @Test fun inputResolvesCombinedRatesToTheOutputOrTheHighestAvailableRate() {
        val mask = SAMPLE_RATE_16000 or SAMPLE_RATE_24000 or SAMPLE_RATE_32000 or SAMPLE_RATE_48000
        val combined = lc3.copy(sampleRate = mask, octetsPerFrame = 0)
        for (rate in listOf(SAMPLE_RATE_16000, SAMPLE_RATE_24000, SAMPLE_RATE_32000)) {
            val output = lc3.copy(sampleRate = rate)
            assertEquals(rate, LeAudioPolicy.selectMatchingInput(listOf(lc3, combined), null, output).sampleRate)
            assertEquals(rate, LeAudioPolicy.selectMatchingInput(emptyList(), combined, output).sampleRate)
        }
        val other = lc3.copy(sampleRate = SAMPLE_RATE_96000)
        assertEquals(SAMPLE_RATE_48000, LeAudioPolicy.selectMatchingInput(listOf(combined), null, other).sampleRate)
    }

    @Test fun inputPrefersMatchingFrameBeforeRateAndNormalizesMasksAndPriority() {
        val fast = lc3.copy(priority = 9000, frameDuration = FRAME_7500, octetsPerFrame = 0)
        val matching = lc3.copy(priority = -1, sampleRate = SAMPLE_RATE_16000 or SAMPLE_RATE_32000,
            bitsPerSample = BITS_PER_SAMPLE_16 or BITS_PER_SAMPLE_24, channelCount = CHANNEL_COUNT_1 or CHANNEL_COUNT_2,
            frameDuration = FRAME_7500 or FRAME_10000, octetsPerFrame = 0)
        val expected = lc3.copy(priority = 0, sampleRate = SAMPLE_RATE_32000, bitsPerSample = BITS_PER_SAMPLE_24,
            channelCount = CHANNEL_COUNT_1, octetsPerFrame = 80)
        assertEquals(expected, LeAudioPolicy.selectMatchingInput(listOf(fast, matching), fast, lc3))
        assertEquals(expected.copy(frameDuration = FRAME_7500, octetsPerFrame = 60),
            LeAudioPolicy.selectMatchingInput(emptyList(), matching, fast))
        val ranged = matching.copy(maxOctetsPerFrame = 72)
        assertEquals(72, LeAudioPolicy.selectMatchingInput(listOf(ranged), null, lc3).octetsPerFrame)
        assertEquals(68, LeAudioPolicy.selectMatchingInput(listOf(ranged.copy(octetsPerFrame = 68)), null, lc3).octetsPerFrame)
        assertEquals(0, LeAudioPolicy.selectMatchingInput(emptyList(), opus.copy(priority = -1), opus).priority)
    }

    @Test fun clearUsesOneValidCodecTypeAndDisabledPriorityForBothDirections() {
        val output = LeAudioPolicy.clearPreferenceSpec(opus)
        val input = LeAudioPolicy.clearPreferenceSpec(null, output.codecType)
        assertEquals(LeAudioCodecSpec(CODEC_OPUS, -1), output)
        assertEquals(output, input)
        assertEquals(LeAudioCodecSpec(CODEC_LC3, -1), LeAudioPolicy.clearPreferenceSpec(null))
        assertEquals(output, LeAudioPolicy.clearPreferenceSpec(lc3.copy(codecType = LeAudioPolicy.CODEC_INVALID), CODEC_OPUS))
    }

    @Test fun inputAlwaysMatchesOutputEvenWhenOnlyAnotherMicrophoneCodecIsAvailable() {
        val low = opus.copy(priority = 9000, sampleRate = LeAudioPolicy.SAMPLE_RATE_16000)
        val high = opus.copy(priority = 3000)
        assertEquals(high, LeAudioPolicy.selectMatchingInput(listOf(hiRes, opus, low, high), low, opus))
        assertEquals(low, LeAudioPolicy.selectMatchingInput(listOf(lc3), low, opus))
        assertEquals(LeAudioCodecSpec(CODEC_OPUS), LeAudioPolicy.selectMatchingInput(listOf(lc3), hiRes, opus))
        for (target in listOf(lc3, opus, hiRes, vendor)) {
            assertEquals(target.codecType, LeAudioPolicy.selectMatchingInput(emptyList(), null, target).codecType)
        }
    }

    @Test fun bitrateIsPerChannelAndRequiresActualOctetsAndKnownDuration() {
        assertEquals(96, LeAudioPolicy.estimateBitrateKbps(lc3))
        assertEquals(128, LeAudioPolicy.estimateBitrateKbps(lc3.copy(frameDuration = FRAME_7500)))
        assertEquals(48, LeAudioPolicy.estimateBitrateKbps(lc3.copy(frameDuration = FRAME_20000)))
        assertNull(LeAudioPolicy.estimateBitrateKbps(lc3.copy(frameDuration = 0)))
        assertNull(LeAudioPolicy.estimateBitrateKbps(opus.copy(maxOctetsPerFrame = 120)))
        assertNull(LeAudioPolicy.estimateBitrateKbps(lc3.copy(octetsPerFrame = -1)))
    }

    @Test fun detailedFormatIncludesRawMasksAndOctetBoundsWithoutChangingTheSummary() {
        val spec = lc3.copy(channelCount = 3, minOctetsPerFrame = 80, maxOctetsPerFrame = 155)
        val detail = LeAudioPolicy.formatCodecDetailed(spec)
        assertTrue(detail.startsWith(LeAudioPolicy.formatCodecShort(spec)))
        assertTrue("ch=3" in detail && "octets=120" in detail && "min-max=80-155" in detail)
        assertTrue("priority=1001" in detail && "frame=2" in detail)
        assertTrue("octets=0" in LeAudioPolicy.formatCodecDetailed(lc3.copy(octetsPerFrame = 0)))
        assertEquals("-", LeAudioPolicy.formatCodecDetailed(null))
    }

    @Test fun summaryOnlyAppendsReportedPolicyAndProbeStates() {
        fun summary(bypass: Boolean?, probe: String?) = LeAudioPolicy.formatStateSummary(
            "installed", null, null, emptyList(), AUTO, null, true, offloadTypes = listOf(CODEC_LC3),
            policyBypass = bypass, probeState = probe,
        )
        val base = summary(null, null)
        assertTrue(base.endsWith(";offload=LC3"))
        assertEquals(base, summary(null, ""))
        assertEquals("$base;policy=stock", summary(false, null))
        assertEquals("$base;probe=no_le_uuid", summary(null, "no_le_uuid"))
        assertEquals("$base;policy=unlocked;probe=discovering", summary(true, "discovering"))
    }

    @Test fun summarySeparatesCurrentOutputFromSelectableAndUnknownStates() {
        assertEquals("LC3/48k/16b/10ms/120B(96kbps)", LeAudioPolicy.formatCodecShort(lc3))
        assertEquals("Opus Hi-Res/96k/24b/10ms", LeAudioPolicy.formatCodecShort(hiRes))
        val summary = LeAudioPolicy.formatStateSummary("installed", 1, lc3, listOf(opus, hiRes), HIGH_QUALITY, false, true)
        assertTrue(summary.startsWith("installed;group=1;out=LC3/48k/16b/10ms/120B(96kbps);sel=Opus/48k"))
        assertTrue("Opus Hi-Res/96k/24b/10ms;mode=HIGH_QUALITY;ingame=false;active=true" in summary)
        val empty = LeAudioPolicy.formatStateSummary("partial", null, null, emptyList(), AUTO, null, false)
        assertEquals("partial;group=-;out=-;sel=-;mode=AUTO;ingame=?;active=false;in=-", empty)
        val initialized = LeAudioPolicy.formatStateSummary("installed", 1, lc3, listOf(lc3), AUTO, true, true,
            offloadTypes = listOf(CODEC_LC3, CODEC_LC3, CODEC_OPUS, CODEC_OPUS_HI_RES))
        assertTrue("sel=LC3/48k/16b/10ms/120B(96kbps);mode=AUTO" in initialized)
        assertTrue(initialized.endsWith(";offload=LC3,Opus,Opus Hi-Res"))
    }
}
