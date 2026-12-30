package net.ryuya_dev.galaxycodectools

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class BluetoothSyncStateTest {
    private val appVersionCode = 42
    private val ready = Snapshot(pid = 10, updatedAt = 1L, hookReady = true, moduleVersionCode = appVersionCode)
    private val xq = CodecSettings(sbcXqMode = SbcXqMode.AUTO, sbcXqOffloadSupported = true)

    @Test fun dynamicGateRequiresAnExactReadyFieldAndIgnoresHitCounts() {
        val field = "sbc_xq_offload_gate_ready=1"
        for (status in listOf(field, "state=installed;$field", "$field;sbc_xq_offload_gate_count=3")) {
            assertTrue(hasSbcXqDynamicOffloadGate(status))
        }
        for (status in listOf("", "sbc_xq_offload_gate_ready=0", "old_$field", "${field}0",
                "sbc_xq_offload_gate_count=3;sbc_xq_offload_gate_hits=1")) {
            assertFalse(hasSbcXqDynamicOffloadGate(status))
            assertTrue(needsBluetoothToggleForSbcXq(xq, ready.copy(nativeStatus = status, offloadingSummary = "0=8501")))
        }
        val status = "state=installed;$field;sbc_xq_offload_gate_hits=1"
        assertEquals(nativeStateSignature(status), nativeStateSignature(status + "0"))
        assertNotEquals(nativeStateSignature(status), nativeStateSignature(status.replace("ready=1", "ready=0")))
    }

    @Test fun dynamicGateOnlyNeedsRestartToRestoreAnOffloadEntryRemovedAtStartup() {
        val report = ready.copy(nativeStatus = "state=installed;sbc_xq_offload_gate_ready=1;")
        for (mode in SbcXqMode.entries) for (master in listOf(false, true)) {
            val settings = xq.copy(masterEnabled = master, sbcXqMode = mode)
            for (priority in listOf(8501, 0, -1, -2)) {
                val initialized = report.copy(offloadingSummary = "1=2001,0=$priority,10=-1")
                val restart = priority < 0 && (!master || mode == SbcXqMode.OFF)
                assertEquals(restart, needsBluetoothToggleForSbcXq(settings, initialized))
                assertEquals(if (restart) BluetoothSyncState.SBC_XQ_ROUTE_MISMATCH else BluetoothSyncState.READY,
                    BluetoothSyncState.from(initialized, appVersionCode, settings))
            }
        }
    }

    @Test fun sbcRestartIsNeededOnlyWhenTheInitializedRouteDiffers() {
        val hardware = ready.copy(offloadingSummary = "0=1001,2=3001,8=8001,-")
        val software = ready.copy(offloadingSummary = "10=1001,-,0=-1,2=3001")
        for (mode in SbcXqMode.entries) for (master in listOf(false, true)) {
            val settings = xq.copy(masterEnabled = master, sbcXqMode = mode)
            val active = master && mode != SbcXqMode.OFF
            assertEquals(active, needsBluetoothToggleForSbcXq(settings, hardware))
            assertEquals(!active, needsBluetoothToggleForSbcXq(settings, software))
        }
        assertTrue(needsBluetoothToggleForSbcXq(xq, ready.copy(offloadingSummary = "10=-1,0=0")))
        assertFalse(needsBluetoothToggleForSbcXq(xq, ready.copy(offloadingSummary = "2=3001, 0=-2")))
        assertEquals(BluetoothSyncState.READY, BluetoothSyncState.from(software, appVersionCode, xq))
        assertEquals(BluetoothSyncState.SBC_XQ_ROUTE_MISMATCH,
            BluetoothSyncState.from(software, appVersionCode, CodecSettings()))
    }

    @Test fun sbcRestartRequiresAValidReportAndAnUnambiguousSbcPriority() {
        for (time in listOf(0L, -1L)) {
            assertFalse(needsBluetoothToggleForSbcXq(xq, ready.copy(updatedAt = time, offloadingSummary = "0=1001")))
        }
        for (summary in listOf("", "-", "10=1001,-,2=3001", "0=", "0=bad", "0=2147483648", "0=1,0=-1")) {
            val report = ready.copy(offloadingSummary = summary)
            assertFalse(summary, needsBluetoothToggleForSbcXq(xq, report))
            assertFalse(summary, needsBluetoothToggleForSbcXq(CodecSettings(), report))
        }
    }

    @Test fun sbcRouteWarningRespectsExistingWarningPriority() {
        val mismatch = ready.copy(offloadingSummary = "0=1001")
        fun state(report: Snapshot) = BluetoothSyncState.from(report, appVersionCode, xq)
        assertEquals(BluetoothSyncState.SBC_XQ_ROUTE_MISMATCH, state(mismatch))
        assertTrue(state(mismatch).shouldWarn(crashGuard = false))
        assertFalse(state(mismatch).shouldWarn(crashGuard = true))
        assertEquals(BluetoothSyncState.NOT_LOADED, state(mismatch.copy(updatedAt = 0L)))
        assertEquals(BluetoothSyncState.HOOKS_INCOMPLETE, state(mismatch.copy(hookReady = false)))
        assertEquals(BluetoothSyncState.VERSION_MISMATCH, state(mismatch.copy(moduleVersionCode = 0)))
    }

    @Test fun missingReportTakesPriorityOverHooksAndVersion() {
        for (time in listOf(0L, -1L)) {
            val missing = Snapshot(pid = 0, updatedAt = time)
            assertEquals(BluetoothSyncState.NOT_LOADED, BluetoothSyncState.from(missing, appVersionCode))
            assertEquals(BluetoothSyncState.NOT_LOADED,
                BluetoothSyncState.from(ready.copy(updatedAt = time), appVersionCode))
        }
    }

    @Test fun incompleteHooksTakePriorityOverVersionMismatch() {
        for (version in listOf(0, appVersionCode - 1, appVersionCode)) {
            val incomplete = ready.copy(hookReady = false, moduleVersionCode = version)
            assertEquals(BluetoothSyncState.HOOKS_INCOMPLETE, BluetoothSyncState.from(incomplete, appVersionCode))
        }
    }

    @Test fun onlyMatchingVersionWithReadyHooksIsReady() {
        for (version in listOf(0, appVersionCode - 1, appVersionCode + 1)) {
            val mismatch = ready.copy(moduleVersionCode = version)
            assertEquals(BluetoothSyncState.VERSION_MISMATCH, BluetoothSyncState.from(mismatch, appVersionCode))
        }
        assertEquals(BluetoothSyncState.READY, BluetoothSyncState.from(ready, appVersionCode))
    }

    @Test fun warningsRequireAConfirmedProblemAndNoCrashGuard() {
        assertFalse(BluetoothSyncState.NOT_LOADED.shouldWarn(crashGuard = false))
        assertFalse(BluetoothSyncState.READY.shouldWarn(crashGuard = false))
        assertTrue(BluetoothSyncState.HOOKS_INCOMPLETE.shouldWarn(crashGuard = false))
        assertTrue(BluetoothSyncState.VERSION_MISMATCH.shouldWarn(crashGuard = false))
        for (state in BluetoothSyncState.entries) assertFalse(state.shouldWarn(crashGuard = true))
    }
}
