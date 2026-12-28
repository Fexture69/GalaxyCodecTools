package net.ryuya_dev.galaxycodectools

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AdaptiveRetryControllerTest {
    @Test fun relaxesOnlyRatesRestrictedByCompatibility() {
        for (rate in listOf(0, 1, 2, 8)) {
            assertFalse(shouldRelaxSampleRateForRetry(rate, 0))
            assertEquals(rate == 1, shouldRelaxSampleRateForRetry(rate, 1))
            assertEquals(rate != 0, shouldRelaxSampleRateForRetry(rate, 2))
        }
    }

    @Test fun requiresSelectablePeerCodec() {
        assertTrue(peerSupportsCodecIndex(listOf(0, 1, 3), 3))
        assertFalse(peerSupportsCodecIndex(listOf(0, 1, 3), 5))
        assertFalse(peerSupportsCodecIndex(emptyList(), 0))
    }

    private var now = 0L
    private val controller = AdaptiveRetryController(clockMs = { now })

    @Test fun readsOnlyCompleteAdaptiveCounters() {
        val status = "state=installed;avdt_rej_hits=42;avdt_rsp_hits=71;aptx_ad_compat_level=1;" +
            "aptx_ad_rej_retry_hits=3;aptx_ad_avdt_rej_hits=4000000000;"
        assertEquals(AdaptiveCounters(4_000_000_000L, 1, 5_000_000_000L),
            adaptiveCounters(status + "aptx_ad_avdt_rsp_hits=5000000000;"))
        assertEquals(AdaptiveCounters(2, 0, 3),
            adaptiveCounters("aptx_ad_avdt_rej_hits=2;aptx_ad_compat_level=0;aptx_ad_avdt_rsp_hits=3"))
        assertNull(adaptiveCounters(status))
        assertNull(adaptiveCounters(status + "other_aptx_ad_avdt_rsp_hits=10"))
        assertNull(adaptiveCounters(status + "aptx_ad_avdt_rsp_hits=invalid"))
        assertNull(adaptiveCounters("state=installed;aptx_ad_avdt_rsp_hits=1"))
    }

    @Test fun optimisticSelectionKeepsRequestUntilFallbackOrResponse() {
        assertFalse(controller.hasPending)
        controller.recordRequest(5, 4, 0, 8)
        now = 8
        assertFalse(controller.shouldRetry(5, 4, 0, 8))
        assertTrue(controller.hasPending)
        now = 460
        // 一時拒否だけでは Java から再送しない。互換レベルが上がってから再送する。
        assertFalse(controller.shouldRetry(2, 7, 0, 8))
        assertTrue(controller.shouldRetry(2, 8, 1, 8))
        assertFalse(controller.shouldRetry(5, 8, 1, 8))
        assertEquals(1, controller.attempt)
        assertTrue(controller.hasPending)
        assertFalse(controller.shouldRetry(5, 8, 1, 9))
        assertFalse(controller.hasPending)
        assertEquals(0, controller.attempt)
        assertFalse(controller.shouldRetry(2, 9, 2, 9))
    }

    @Test fun retriesUseTheLatestResponseBaseline() {
        controller.recordRequest(5, 0, 0, 3)
        assertTrue(controller.shouldRetry(2, 1, 1, 4))
        assertFalse(controller.shouldRetry(5, 1, 1, 4))
        assertTrue(controller.hasPending)
        assertTrue(controller.shouldRetry(2, 2, 2, 4))
        assertFalse(controller.shouldRetry(5, 2, 2))
        assertEquals(2, controller.attempt)
        assertFalse(controller.shouldRetry(2, 3, 3, 4))
    }

    @Test fun responseCounterRollbackCancelsEvenBeforeFallback() {
        for (current in listOf(5, 2, null)) {
            controller.recordRequest(5, 1, 0, 7)
            assertFalse(controller.shouldRetry(current, 2, 1, 6))
            assertFalse(controller.hasPending)
            assertFalse(controller.shouldRetry(2, 2, 1, 7))
        }
    }

    @Test fun requiresBothCountersAndConfirmedFallback() {
        assertFalse(controller.shouldRetry(1, 1, 1))
        controller.recordRequest(5, 4, 0)
        assertFalse(controller.shouldRetry(1, 4, 1))
        assertFalse(controller.shouldRetry(1, 5, 0))
        assertFalse(controller.shouldRetry(null, 5, 1))
        assertTrue(controller.shouldRetry(1, 5, 1))
        assertEquals(1, controller.attempt)
        assertFalse(controller.shouldRetry(1, 5, 1))
    }

    @Test fun allowsTwoStageFallbackThenAppliesCooldown() {
        controller.recordRequest(5, 0, 0)
        assertTrue(controller.shouldRetry(4, 1, 1))
        assertEquals(1, controller.attempt)
        // 同一操作内で Level 1 → Level 2 まで連続到達できること。
        now = 500
        assertTrue(controller.shouldRetry(4, 2, 2))
        assertEquals(2, controller.attempt)
        // 上限到達後は 10 秒クールダウンに入り、同じ接続での新規要求でも再送を抑止する。
        now = 10_499
        controller.recordRequest(5, 2, 2)
        assertFalse(controller.shouldRetry(4, 3, 3))
        now = 10_500
        controller.recordRequest(5, 2, 2)
        assertTrue(controller.shouldRetry(4, 3, 3))
        assertEquals(1, controller.attempt)
    }

    @Test fun retryDoesNotRegisterItselfOrEscapeTheLimit() {
        val retry = AdaptiveRetryController(cooldownMs = 100, clockMs = { now })
        retry.recordRequest(5, 0, 0)
        assertTrue(retry.shouldRetry(0, 1, 1))
        retry.resend {
            assertTrue(retry.inRetry)
            retry.recordRequest(5, 0, 0)
        }
        assertFalse(retry.inRetry)
        now = 100
        assertFalse(retry.shouldRetry(0, 1, 1))
        assertTrue(retry.shouldRetry(0, 2, 2))
        now = 200
        assertFalse(retry.shouldRetry(0, 3, 3))
        assertEquals(2, retry.attempt)
        runCatching { retry.resend { error("再送失敗") } }
        assertFalse(retry.inRetry)
    }

    @Test fun successOrNewCodecCancelsTheRequest() {
        controller.recordRequest(5, 0, 0)
        assertTrue(controller.shouldRetry(4, 1, 1))
        assertFalse(controller.shouldRetry(5, 1, 1, 1))
        assertFalse(controller.hasPending)
        assertEquals(0, controller.attempt)
        assertFalse(controller.shouldRetry(4, 2, 2))
        controller.recordRequest(5, 1, 1)
        assertTrue(controller.shouldRetry(4, 2, 2))
        controller.recordRequest(3, 2, 2)
        assertFalse(controller.hasPending)
        assertEquals(0, controller.attempt)
        assertFalse(controller.shouldRetry(3, 3, 3))
    }

    @Test fun expiresAfterThreeSecondsAndCancelsOnPeerChange() {
        controller.recordRequest(5, 0, 0)
        now = 2_999
        assertFalse(controller.shouldRetry(5, 0, 0))
        now = 3_001
        assertFalse(controller.shouldRetry(0, 1, 1))
        controller.recordRequest(5, 1, 1)
        assertFalse(controller.shouldRetry(0, 1, 0))
        assertFalse(controller.shouldRetry(0, 2, 2))
        controller.recordRequest(5, 2, 0)
        now += 3_000
        assertTrue(controller.shouldRetry(0, 3, 1))
    }
}
