package net.ryuya_dev.galaxycodectools

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CompanionInstallStateTest {
    private val bundled = BuildConfig.COMPANION_VERSION_CODE
    private val active = mapOf(SnapdragonGuard.COMPANION to "1")
    private val older = active + (SnapdragonGuard.COMPANION_VERSION to (bundled - 1).toString())

    @Test fun qhsNeedsLiveOrStagedCompanionWithNvmSupport() {
        assertTrue(InstallResult(RootResult(true, "! Hybrid Mount などのマウント用メタモジュールが見つかりません。"))
            .noMetamoduleWarning)
        val old = active + (SnapdragonGuard.COMPANION_VERSION to "29")
        assertFalse(canStageQhs(old, null))
        assertFalse(canStageQhs(emptyMap(), CompanionStage(29, 10)))
        assertTrue(canStageQhs(old, CompanionStage(30, 10)))
        assertTrue(canStageQhs(mapOf(SnapdragonGuard.COMPANION_VERSION to "30"), null))
    }

    @Test fun liveInstallKeepsMetamoduleWarningInSnackbarWithoutStagingAReboot() {
        val stage = CompanionStage(bundled, 10, true)
        assertTrue(stage.isPendingReboot(10, bundled))
        for ((mode, label) in listOf(
            "GCT_PERSISTED" to R.string.companion_live_applied,
            "GCT_LIVE_ONLY_ROOT" to R.string.companion_live_only,
            "GCT_INSTALL_FAILED" to R.string.companion_live_unsaved,
        )) {
            val live = InstallResult(RootResult(true, "$mode\nNo mount metamodule\nGCT_LIVE_APPLIED"))
            assertTrue(live.success && live.liveApplied)
            assertEquals(listOf(label, R.string.companion_metamodule_warning), live.liveMessageLabels())
            assertEquals(null, live.pendingModule(bundled, 10))
        }
        val fallback = InstallResult(RootResult(true, "No mount metamodule\nGCT_PERSISTED"))
        assertEquals(stage, fallback.pendingModule(bundled, 10))
        assertTrue(fallback.liveMessageLabels().isEmpty())
        assertEquals(null, InstallResult(RootResult(false, "GCT_INSTALL_FAILED")).pendingModule(bundled, 10))
    }

    @Test fun liveInstallShowsBothRollbackAndMetamoduleWarningOnlyWhenReported() {
        val normal = InstallResult(RootResult(true, "GCT_PERSISTED\nGCT_LIVE_APPLIED"))
        assertEquals(listOf(R.string.companion_live_applied), normal.liveMessageLabels())
        val result = InstallResult(RootResult(true,
            "GCT_PERSISTED\nGCT_QHS_BT_FAILED\nGCT_LIVE_APPLIED\n! Hybrid Mount などのマウント用メタモジュールが見つかりません。"))
        assertEquals(listOf(R.string.companion_live_applied, R.string.qhs_live_rollback,
            R.string.companion_metamodule_warning), result.liveMessageLabels())
        assertEquals(null, result.pendingModule(bundled, 10))
    }

    @Test fun onlyExplicitRebootMarkerStagesQhs() {
        val live = QhsToggleResult.from(RootResult(true, "GCT_LIVE_APPLIED"))
        val failed = QhsToggleResult.from(RootResult(false, "GCT_QHS_BT_FAILED"))
        for (result in listOf(live, failed)) {
            assertEquals(Int.MIN_VALUE, result.bootCountForChange(10))
            val stage = CompanionStage(0, -1, qhsEnabled = result.success, qhsBootCount = result.bootCountForChange(10))
            assertFalse(stage.isPendingReboot(10, bundled))
        }
        val pending = QhsToggleResult.from(RootResult(true, "GCT_NEEDS_REBOOT"))
        val stage = CompanionStage(0, -1, qhsEnabled = false, qhsBootCount = pending.bootCountForChange(10))
        assertEquals(false, stage.forBoot(10, bundled)?.qhsEnabled)
        assertFalse(stage.isPendingReboot(11, bundled))
    }

    @Test fun qhsRebootBannerIsIndependentOfModuleUpdate() {
        for (requested in listOf(false, true)) {
            val stage = CompanionStage(bundled, 9, true, requested, 10)
            val pending = requireNotNull(stage.forBoot(10, bundled))
            assertFalse(pending.modulePending)
            assertFalse(pending.noMetamoduleWarning)
            assertEquals(requested, pending.qhsEnabled)
            // QHS だけの再起動待ちは、稼働中のモジュールの対応可否を変えない。
            assertFalse(canStageQhs(active + (SnapdragonGuard.COMPANION_VERSION to "29"), pending))
            assertTrue(canStageQhs(active + (SnapdragonGuard.COMPANION_VERSION to "30"), pending))
            assertTrue(stage.isPendingReboot(10, bundled))
            assertFalse(stage.isPendingReboot(11, bundled))
            val both = requireNotNull(stage.copy(stagedBootCount = 10).forBoot(10, bundled))
            assertTrue(both.modulePending && both.noMetamoduleWarning)
            assertEquals(requested, both.qhsEnabled)
            assertEquals(null, stage.forBoot(9, bundled)?.qhsEnabled)
        }
    }

    @Test fun rollbackClearsOptInUnlessUserHasExplicitlyStagedAnotherChange() {
        for (state in listOf(QhsNvmState.AUTO_ROLLBACK, QhsNvmState.BT_FAILED)) {
            assertFalse(qhsPreference(true, null, state))
            assertTrue(qhsPreference(true, true, state))
        }
        assertFalse(qhsPreference(false, null, QhsNvmState.DISABLED))
        assertTrue(qhsPreference(true, null, QhsNvmState.PATCH_FAILED))
        assertFalse(qhsPreference(true, false, QhsNvmState.ACTIVE))
    }

    @Test fun pendingRebootTakesPrecedenceOverLiveHal() {
        for (props in listOf(emptyMap(), older, active, mapOf(SnapdragonGuard.COMPANION_STATE to "mount_failed"))) {
            val state = companionInstallState(props, pendingReboot = true)
            assertEquals(CompanionInstallState.PENDING, state)
            assertEquals(R.string.companion_reinstall, state.actionLabel)
            assertTrue(state.requiresConfirmation)
        }
    }

    @Test fun inactiveHalOffersImmediateInstallEvenAfterMountFailure() {
        for (failure in listOf("", "no_metamodule", "mount_failed", "patch_failed")) {
            val props = mapOf(SnapdragonGuard.COMPANION_STATE to failure)
            val state = companionInstallState(props, pendingReboot = false)
            assertEquals(CompanionInstallState.INACTIVE, state)
            assertEquals(R.string.companion_install, state.actionLabel)
            assertFalse(state.requiresConfirmation)
        }
    }

    @Test fun olderAndUnversionedActiveHalOfferImmediateUpdate() {
        for (props in listOf(older, active)) {
            val state = companionInstallState(props, pendingReboot = false)
            assertEquals(CompanionInstallState.OUTDATED, state)
            assertEquals(R.string.companion_update, state.actionLabel)
            assertFalse(state.requiresConfirmation)
        }
    }

    @Test fun apmOnlyCompanionOffersUpdateOrReinstallAccordingToVersion() {
        val apm = mapOf(SnapdragonGuard.APM_FAST_SWITCH to "1", SnapdragonGuard.COMPANION_STATE to "patch_failed")
        val version = SnapdragonGuard.COMPANION_VERSION
        assertEquals(CompanionInstallState.OUTDATED, companionInstallState(apm + (version to "${bundled - 1}"), false))
        assertEquals(CompanionInstallState.CURRENT, companionInstallState(apm + (version to bundled.toString()), false))
        assertEquals(CompanionInstallState.PENDING, companionInstallState(apm, true))
    }

    @Test fun sameOrNewerVersionRequiresExplicitReinstall() {
        for (version in listOf(bundled, bundled + 1)) {
            val props = active + (SnapdragonGuard.COMPANION_VERSION to version.toString())
            val state = companionInstallState(props, pendingReboot = false)
            assertEquals(CompanionInstallState.CURRENT, state)
            assertEquals(R.string.companion_reinstall, state.actionLabel)
            assertTrue(state.requiresConfirmation)
        }
    }
}
