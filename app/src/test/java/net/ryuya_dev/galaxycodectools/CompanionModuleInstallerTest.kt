package net.ryuya_dev.galaxycodectools

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CompanionModuleInstallerTest {
    private val stage = CompanionStage(stagedVersionCode = 14, stagedBootCount = 42)

    @Test fun missingBluetoothProcessIsNotASuccessfulRestart() {
        val output = "GCT_BT_NOT_RUNNING\nwarning"
        assertEquals(BluetoothRestartResult(false, notRunning = true, output = output),
            BluetoothRestartResult.from(RootResult(true, output)))
    }

    @Test fun bluetoothRestartPreservesSuccessDenialAndCommandFailure() {
        assertEquals(BluetoothRestartResult(true), BluetoothRestartResult.from(RootResult(true, "")))
        assertEquals(BluetoothRestartResult(false, rootDenied = true, output = "Denied"),
            BluetoothRestartResult.from(RootResult(false, "Denied", rootDenied = true)))
        assertEquals(BluetoothRestartResult(false, output = "Timeout"),
            BluetoothRestartResult.from(RootResult(false, "Timeout")))
    }

    @Test fun sameBootKeepsPendingVersion() {
        assertTrue(stage.isPendingReboot(currentBootCount = 42, bundledVersionCode = 14))
        assertTrue(stage.isPendingReboot(currentBootCount = 42, bundledVersionCode = 13))
    }

    @Test fun fullRebootClearsPendingVersion() {
        assertFalse(stage.isPendingReboot(currentBootCount = 43, bundledVersionCode = 14))
    }

    @Test fun newBundleCanReplaceStagedVersion() {
        assertFalse(stage.isPendingReboot(currentBootCount = 42, bundledVersionCode = 15))
    }

    @Test fun successfulInstallCanWarnAboutMissingMetamodule() {
        val output = "- Install\n! WARNING: No mount metamodule (e.g. Hybrid Mount) detected.\n- Done"
        val result = InstallResult(RootResult(true, output))
        assertTrue(result.success)
        assertTrue(result.noMetamoduleWarning)
        assertFalse(result.rootDenied)
        assertFalse(InstallResult(RootResult(true, "- Done")).noMetamoduleWarning)
    }

    @Test fun rootDenialIsDistinctFromInstallerFailure() {
        assertTrue(InstallResult(RootResult(false, "Denied", rootDenied = true)).rootDenied)
        assertFalse(InstallResult(RootResult(false, "Unsupported HAL")).rootDenied)
    }

    @Test fun outputIsBoundedAndInheritedPipeDoesNotDiscardTheMarker() {
        val stream = "a".repeat(100000).byteInputStream()
        assertTrue(CompanionModuleInstaller.Output(stream).collect().length == 65536)
        assertTrue(stream.available() == 0)
        val pipe = java.io.PipedInputStream()
        java.io.PipedOutputStream(pipe).use { writer ->
            writer.write("GCT_ROOT_GRANTED".toByteArray())
            val output = CompanionModuleInstaller.Output(pipe)
            assertTrue(output.collect(500) == "GCT_ROOT_GRANTED")
            assertTrue(output.timedOut)
        }
    }
}
