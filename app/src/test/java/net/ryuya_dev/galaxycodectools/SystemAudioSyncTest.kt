package net.ryuya_dev.galaxycodectools

import java.util.concurrent.FutureTask
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SystemAudioSyncTest {
    private val tasks = mutableListOf<Pair<Long, FutureTask<Unit>>>()
    private var acceptTasks = true
    private var settingsAvailable = true
    private var settingsReads = 0
    private var reportSucceeds = true
    private var reports = 0
    private var onReport: () -> Unit = {}

    private val queue = SystemAudioSyncQueue(
        schedule = { delay, action ->
            if (!acceptTasks) null
            else FutureTask<Unit> { action() }.also { tasks.add(delay to it) }
        },
        refreshSettings = {
            settingsReads++
            settingsAvailable
        },
        sendReport = {
            reports++
            onReport()
            reportSucceeds
        },
    )

    // 実時間を待たず、同じ遅延の予約が重複していないことも確認する。
    private fun runTask(delayMs: Long) {
        val entry = tasks.single { it.first == delayMs }
        tasks.remove(entry)
        entry.second.run()
        entry.second.get()
    }

    private fun start(blocked: Boolean = false) {
        queue.start(blocked)
        runTask(25_000L)
    }

    @Test fun idleAfterInitialSettingsReadSchedulesNoReports() {
        start()
        assertEquals(1, settingsReads)
        assertTrue(tasks.isEmpty())
        assertEquals(0, reports)
    }

    @Test fun burstSchedulesOneReportAndSuccessWaitsForAnotherEvent() {
        start()
        repeat(100) { queue.scheduleAsyncSync(forceReport = false) }
        assertEquals(1, tasks.size)
        assertEquals(0, reports)
        runTask(5_000L)
        assertEquals(1, reports)
        assertTrue(tasks.isEmpty())

        queue.scheduleAsyncSync(forceReport = false)
        runTask(5_000L)
        assertEquals(2, reports)
        assertTrue(tasks.isEmpty())
    }

    @Test fun eventsDuringSendScheduleExactlyOneFollowUp() {
        start()
        onReport = { repeat(3) { queue.scheduleAsyncSync(forceReport = false) } }
        queue.scheduleAsyncSync(forceReport = false)
        runTask(5_000L)
        assertEquals(1, tasks.size)
        onReport = {}
        runTask(5_000L)
        assertEquals(2, reports)
        assertTrue(tasks.isEmpty())
    }

    @Test fun failedReportsBackOffToOneMinuteAndSuccessResetsTheDelay() {
        start()
        reportSucceeds = false
        queue.scheduleAsyncSync(forceReport = false)
        runTask(5_000L)
        for (delay in listOf(5_000L, 10_000L, 20_000L, 40_000L, 60_000L, 60_000L)) {
            assertEquals(delay, tasks.single().first)
            runTask(delay)
        }
        reportSucceeds = true
        // 再試行待ちのイベントも既存の予約にまとめる。
        queue.scheduleAsyncSync(forceReport = false)
        assertEquals(60_000L, tasks.single().first)
        runTask(60_000L)
        assertEquals(8, reports)
        assertTrue(tasks.isEmpty())

        reportSucceeds = false
        queue.scheduleAsyncSync(forceReport = false)
        runTask(5_000L)
        assertEquals(5_000L, tasks.single().first)
    }

    @Test fun pendingEventsSurviveStartupRetriesAndScheduleOnceWhenReady() {
        settingsAvailable = false
        queue.start(blocked = false)
        repeat(3) { queue.scheduleAsyncSync(forceReport = false) }
        assertEquals(25_000L, tasks.single().first)
        runTask(25_000L)
        assertEquals(30_000L, tasks.single().first)
        settingsAvailable = true
        runTask(30_000L)
        assertEquals(5_000L, tasks.single().first)
        runTask(5_000L)
        assertEquals(1, reports)
        assertTrue(tasks.isEmpty())
    }

    @Test fun settingsChangesRefreshImmediatelyAndConsumePendingReport() {
        start()
        queue.scheduleAsyncSync(forceReport = false)
        repeat(3) { queue.scheduleAsyncSync(forceReport = true) }
        runTask(0L)
        assertEquals(2, settingsReads)
        runTask(5_000L)
        assertEquals(0, reports)
        assertTrue(tasks.isEmpty())
    }

    @Test fun successfulSettingsReportAlsoResetsRetryDelay() {
        start()
        reportSucceeds = false
        queue.scheduleAsyncSync(forceReport = false)
        runTask(5_000L)
        runTask(5_000L)
        queue.scheduleAsyncSync(forceReport = true)
        runTask(0L)
        runTask(10_000L)
        assertEquals(2, reports)
        assertTrue(tasks.isEmpty())

        queue.scheduleAsyncSync(forceReport = false)
        runTask(5_000L)
        assertEquals(5_000L, tasks.single().first)
    }

    @Test fun rejectedScheduleAllowsTheNextEventToTryAgain() {
        start()
        acceptTasks = false
        queue.scheduleAsyncSync(forceReport = false)
        assertTrue(tasks.isEmpty())
        acceptTasks = true
        queue.scheduleAsyncSync(forceReport = false)
        runTask(5_000L)
        assertEquals(1, reports)
        assertTrue(tasks.isEmpty())
    }

    @Test fun blockedStartupNeverEnablesReports() {
        queue.scheduleAsyncSync(forceReport = false)
        start(blocked = true)
        queue.scheduleAsyncSync(forceReport = false)
        assertEquals(1, settingsReads)
        assertTrue(tasks.isEmpty())
    }

    @Test fun retirementIgnoresOutstandingTasksAndNewEvents() {
        start()
        queue.scheduleAsyncSync(forceReport = false)
        queue.retire()
        runTask(5_000L)
        queue.scheduleAsyncSync(forceReport = false)
        queue.scheduleAsyncSync(forceReport = true)
        assertEquals(0, reports)
        assertTrue(tasks.isEmpty())
    }
}
