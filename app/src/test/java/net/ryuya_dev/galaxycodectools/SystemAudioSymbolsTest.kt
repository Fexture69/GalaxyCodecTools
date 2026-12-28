package net.ryuya_dev.galaxycodectools

import android.bluetooth.BluetoothDevice
import android.os.Handler
import android.os.Looper
import android.os.Message
import android.util.Pair as AndroidPair
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.lang.reflect.Executable
import java.lang.reflect.Modifier

class SystemAudioSymbolsTest {
    private class BtDeviceInfo(
        private val mProfile: Int, private val mDevice: BluetoothDevice? = null,
        private val mState: Int = 2, private val mAudioSystemDevice: Int = 0x80,
    )
    private class InvalidBtDeviceInfo(private val mProfile: Long)
    private class StaticBtDeviceInfo {
        companion object { const val mProfile = 2 }
    }
    private class OtherInfo(private val mProfile: Int)

    private abstract class Inventory {
        private val mConnectedDevices = LinkedHashMap<String, Any>()
        private val mDevicesLock = Any()
        private val mDeviceBroker = Broker()
        private fun makeA2dpDeviceAvailable(info: BtDeviceInfo, codec: Int) = Unit
        private fun makeA2dpDeviceAvailable(info: BtDeviceInfo, source: String, codec: Int) = Unit
        fun makeA2dpDeviceAvailable(info: OtherInfo, codec: Int) = Unit
        fun makeA2dpDeviceAvailable(info: BtDeviceInfo, codec: Long) = Unit
        fun makeA2dpDeviceAvailable(info: BtDeviceInfo, source: String) = Unit
        fun makeA2dpDeviceAvailable(info: BtDeviceInfo, source: Long, codec: Int) = true
        abstract fun makeA2dpDeviceAvailable(info: BtDeviceInfo, reason: Int, codec: Int)
        private fun updateCodec() = Unit
        fun onBluetoothDeviceConfigChange(info: BtDeviceInfo, event: Int, codec: Int) = 500
        fun onBluetoothDeviceConfigChange(info: BtDeviceInfo, event: Int, codec: Int, source: String) = 500
        fun onBluetoothDeviceConfigChange(info: BtDeviceInfo, event: Long) = 500L
        fun onBluetoothDeviceConfigChange(info: InvalidBtDeviceInfo) = 500
        fun onBluetoothDeviceConfigChange(info: StaticBtDeviceInfo) = 500
        fun onBluetoothDeviceConfigChange(info: OtherInfo) = 500
        abstract fun onBluetoothDeviceConfigChange(info: BtDeviceInfo): Int

        companion object {
            @JvmStatic fun onBluetoothDeviceConfigChange(info: BtDeviceInfo, event: Int) = 500
            @JvmStatic fun makeA2dpDeviceAvailable(info: BtDeviceInfo, active: Boolean, codec: Int) = Unit
        }
    }

    private class CodecConfig(private val type: Int) {
        fun getCodecType() = type
    }

    private class Helper(private val mIsBtOffloadEnabled: Int = 1) {
        var mA2dpCodecConfig: CodecConfig? = null
        private fun getCodec(device: BluetoothDevice, profile: Int): AndroidPair<Int, Boolean>? = null
        fun getCodec(device: BluetoothDevice, profile: Long): AndroidPair<Int, Boolean>? = null
        fun getCodec(device: BluetoothDevice, profile: Int, flag: Boolean): AndroidPair<Int, Boolean>? = null
    }

    private class StaticHelper {
        companion object {
            @JvmField val mA2dpCodecConfig = CodecConfig(5)
            @JvmStatic fun getCodec(device: BluetoothDevice, profile: Int): AndroidPair<Int, Boolean>? = null
        }
    }

    private abstract class AbstractHelper {
        abstract fun getCodec(device: BluetoothDevice, profile: Int): AndroidPair<Int, Boolean>
    }

    private class InvalidHelper(private val mA2dpCodecConfig: Any) {
        fun getCodec(device: BluetoothDevice, profile: Int) = 0 to false
        fun getCodec(device: BluetoothDevice, profile: Int?): AndroidPair<Int, Boolean>? = null
        fun getCodec(device: Any, profile: Int): AndroidPair<Int, Boolean>? = null
        fun getCodec(profile: Int, device: BluetoothDevice): AndroidPair<Int, Boolean>? = null
    }

    private class InvalidConfig {
        fun getCodecType() = 5L
        fun getCodecType(index: Int) = 5
    }

    private class InvalidConfigHelper(private val mA2dpCodecConfig: InvalidConfig)

    private object Properties {
        val values = mutableMapOf<String, Boolean>()
        @JvmStatic fun getBoolean(key: String, default: Boolean) = values[key] ?: default
    }

    private class InstanceProperties {
        fun getBoolean(key: String, default: Boolean) = default
    }

    private object InvalidProperties {
        @JvmStatic fun getBoolean(key: String, default: Boolean): Boolean? = default
        @JvmStatic fun getBoolean(key: String) = false
    }

    private class Broker {
        private val mBtHelper = Helper()
        private fun hasScheduledA2dpConnection(device: BluetoothDevice, profile: Int) = false
        private fun hasScheduledA2dpConnection(device: BluetoothDevice, profile: Long) = true
        private fun sendIMsg(msg: Int) = Unit
        private fun sendLMsg(msg: Int, obj: Any?) = sendIILMsg(msg, 0, 0, 0, obj, 0)
        private fun sendLMsgNoDelay(msg: Int, obj: Any?) = sendLMsg(msg, obj)
        private fun sendMsgNoDelay(msg: Int) = sendIMsg(msg)
        private fun sendIILMsg(msg: Int, mode: Int, arg1: Int, arg2: Int, obj: Any?, delay: Int) = Unit
        fun sendIILMsg(msg: Int, mode: Int, arg1: Int, arg2: Int, obj: String?, delay: Int) = Unit
        fun sendIILMsg(msg: Int, mode: Int, arg1: Int, arg2: Int, obj: Any?, delay: Long) = Unit
        private fun messageMutesMusic(msg: Int) = true
        fun messageMutesMusic(msg: Long) = false
        private fun checkMessagesMuteMusic(msg: Int) = Unit
        fun checkMessagesMuteMusic(msg: Int, force: Boolean) = Unit

        companion object {
            private const val MSG_CHECK_MUTE_MUSIC = 47
            private const val MSG_L_BLUETOOTH_DEVICE_CONFIG_CHANGE = 53
            private const val MSG_L_SET_WIRED_DEVICE_CONNECTION_STATE = 58
            private const val MSG_L_SET_BT_ACTIVE_DEVICE = 61
            private const val MSG_L_SET_MODE_OWNER = 65
            private const val MSG_RESTORE_DEVICES = 71
            private const val MSG_L_SET_BT_DUAL_MODE = 2800
        }

        class BrokerHandler(looper: Looper) : Handler(looper) {
            override fun handleMessage(msg: Message) = Unit
            private fun dispatch() = Unit
        }

        abstract class VendorHandler(looper: Looper) : Handler(looper) {
            fun forward() = Unit
            abstract fun pending()
        }

        class Unrelated {
            fun handleMessage(message: Message) = Unit
        }
    }

    private class InlinedBroker {
        fun messageMutesMusic(msg: Int): Boolean? = true
        fun checkMessagesMuteMusic(msg: Int?) = Unit
    }

    private abstract class InvalidBroker {
        private val MSG_L_BLUETOOTH_DEVICE_CONFIG_CHANGE = 53
        abstract fun messageMutesMusic(msg: Int): Boolean
        fun checkMessagesMuteMusic(msg: Int) = true
    }

    private class StaticBroker {
        companion object {
            private const val MSG_L_BLUETOOTH_DEVICE_CONFIG_CHANGE = 53L
            @JvmStatic fun messageMutesMusic(msg: Int) = true
            @JvmStatic fun checkMessagesMuteMusic(msg: Int) = Unit
        }
    }

    private fun symbolsFor(
        broker: Class<*>, helper: Class<*> = Helper::class.java,
        config: Class<*> = CodecConfig::class.java, properties: Class<*> = Properties::class.java,
    ) =
        SystemAudioSymbols(object : ClassLoader(javaClass.classLoader) {
            override fun loadClass(name: String): Class<*> = when (name) {
                "com.android.server.audio.AudioDeviceInventory" -> Inventory::class.java
                "com.android.server.audio.AudioDeviceBroker" -> broker
                "com.android.server.audio.BtHelper" -> helper
                "android.bluetooth.BluetoothCodecConfig" -> config
                "android.os.SystemProperties" -> properties
                "com.android.server.audio.AudioDeviceBroker\$BrokerHandler" -> Broker.BrokerHandler::class.java
                else -> super.loadClass(name)
            }
        })

    private val symbols = symbolsFor(Broker::class.java)

    @Test fun bindsOnlyTheConcreteDeviceAndIntMethodReturningAndroidPair() {
        val target = Helper::class.java.getDeclaredMethod("getCodec", BluetoothDevice::class.java, Integer.TYPE)
        assertEquals(target, symbols.btHelperGetCodec())
        assertTrue(target in symbols.deoptimizeTargets())
        for (helper in listOf(StaticHelper::class.java, AbstractHelper::class.java, InvalidHelper::class.java)) {
            assertNull(symbolsFor(Broker::class.java, helper).btHelperGetCodec())
        }
    }

    @Test fun offloadResolutionReadsCurrentCodecAndPropertiesEvenBeforeTheOffloadNotification() {
        val binding = requireNotNull(symbols.btHelperOffloadCodec())
        val helper = Helper(mIsBtOffloadEnabled = 0)
        val supported = "ro.bluetooth.a2dp_offload.supported"
        val disabled = "persist.bluetooth.a2dp_offload.disabled"
        try {
            helper.mA2dpCodecConfig = CodecConfig(5)
            assertNull(binding.resolveOffloadFormat(helper))
            Properties.values[supported] = true
            assertEquals(0x200000, binding.resolveOffloadFormat(helper))
            Properties.values[disabled] = true
            assertNull(binding.resolveOffloadFormat(helper))
            Properties.values[disabled] = false
            assertEquals(0x200000, binding.resolveOffloadFormat(helper))
            helper.mA2dpCodecConfig = CodecConfig(0)
            assertNull(binding.resolveOffloadFormat(helper))
            helper.mA2dpCodecConfig = null
            assertNull(binding.resolveOffloadFormat(helper))
            assertNull(binding.resolveOffloadFormat(null))
            assertNull(binding.resolveOffloadFormat(Any()))
        } finally {
            Properties.values.clear()
        }
    }

    @Test fun incompatibleCodecAndPropertyMembersDisableOnlyTheInitialFormatOverride() {
        val broker = Broker::class.java
        for (helper in listOf(StaticHelper::class.java, InvalidHelper::class.java, OtherInfo::class.java)) {
            assertNull(symbolsFor(broker, helper).btHelperOffloadCodec())
        }
        assertNull(symbolsFor(broker, InvalidConfigHelper::class.java, InvalidConfig::class.java).btHelperOffloadCodec())
        for (properties in listOf(InstanceProperties::class.java, InvalidProperties::class.java, Any::class.java)) {
            val candidate = symbolsFor(broker, properties = properties)
            assertNull(candidate.btHelperOffloadCodec())
            assertEquals(symbols.btHelperGetCodec(), candidate.btHelperGetCodec())
            assertEquals(2, candidate.a2dpRecovery()?.availableMethods?.size)
        }
    }

    @Test fun micRouteChangesPreferVendorFieldsAndReplaceOnlyMissingConstants() {
        assertEquals(71, symbols.restoreDevicesMessage)
        assertEquals(setOf(71, 58, 61, 10, 65, 17, 22, 49, 63, 2800), symbols.micRouteMessages())
        val inlined = symbolsFor(InlinedBroker::class.java)
        assertEquals(1, inlined.restoreDevicesMessage)
        assertEquals(setOf(1, 2, 7, 10, 16, 17, 22, 49, 63, 2765), inlined.micRouteMessages())
    }

    @Test fun deoptimizesEveryConcreteBrokerHandlerAndInventoryMemberOnce() {
        val expected = mutableSetOf<Executable>()
        for (type in listOf(Broker::class.java, Broker.BrokerHandler::class.java,
            Broker.VendorHandler::class.java, Inventory::class.java, Helper::class.java)) {
            expected.addAll(type.declaredConstructors)
            type.declaredMethods.filterTo(expected) {
                !Modifier.isAbstract(it.modifiers) && !Modifier.isNative(it.modifiers)
            }
        }
        val targets = symbols.deoptimizeTargets()
        assertEquals(expected, targets.toSet())
        assertEquals(expected.size, targets.size)
        assertFalse(targets.any { Modifier.isAbstract(it.modifiers) })
        assertFalse(targets.any { it.declaringClass == Broker.Unrelated::class.java })
    }

    @Test fun bindsOnlyInstanceAvailabilityOverloadsAndDeoptimizesBoth() {
        val recovery = requireNotNull(symbols.a2dpRecovery())
        val info = BtDeviceInfo::class.java
        val name = "makeA2dpDeviceAvailable"
        val expected = listOf(
            Inventory::class.java.getDeclaredMethod(name, info, Integer.TYPE),
            Inventory::class.java.getDeclaredMethod(name, info, String::class.java, Integer.TYPE),
        )
        assertEquals(expected, recovery.availableMethods)
        assertTrue(symbols.deoptimizeTargets().containsAll(expected))
    }

    @Test fun missingRecoveryMembersLeaveConfigChangeBindingsAvailable() {
        for (candidate in listOf(symbolsFor(InvalidBroker::class.java),
            symbolsFor(Broker::class.java, OtherInfo::class.java))) {
            assertNull(candidate.a2dpRecovery())
            assertEquals(2, candidate.configChanges().size)
        }
    }

    @Test fun onlyAnActualZeroFromTheOutermostChangeCanRequestRecovery() {
        val guard = ConfigChangeGuard()
        var hits = 0
        fun change(proceed: () -> Any?) = guard.intercept(proceed) { original ->
            if (original == 0) hits++
            original
        }
        assertEquals(0, change { error("純正処理の失敗") })
        assertEquals(500, change { change { 0 }; 500 })
        assertEquals(0, hits)
        assertEquals(0, change { change { 0 } })
        assertEquals(1, hits)
    }

    @Test fun bindsOnlyConcreteIntOverloadsWithAnIntegerProfile() {
        val bindings = symbols.configChanges()
        assertEquals(listOf(3, 4), bindings.map { it.first.parameterCount })
        for ((_, field) in bindings) {
            assertEquals(2, field.getInt(BtDeviceInfo(2)))
            assertEquals(22, field.getInt(BtDeviceInfo(22)))
        }
    }

    @Test fun onlyOutermostChangeShortensDelayAcrossDelegatedOverloads() {
        val guard = ConfigChangeGuard()
        val delays = mutableListOf<Int>()
        fun change(proceed: () -> Any?) = guard.intercept(proceed) { original ->
            delays.add(original)
            1
        }
        assertEquals(1, change {
            assertEquals(500, change { 500 })
            300
        })
        assertEquals(listOf(300), delays)
    }

    @Test fun failedOuterChangeSkipsAdjustmentAndReleasesGuardForNextChange() {
        val guard = ConfigChangeGuard()
        var hits = 0
        fun change(proceed: () -> Any?) = guard.intercept(proceed) {
            hits++
            1
        }
        assertEquals(-1, change {
            change { 500 }
            -1
        })
        assertEquals(0, change { error("失敗") })
        assertEquals(0, hits)
        assertEquals(1, change { 500 })
        assertEquals(1, hits)
    }

    @Test fun failedAdjustmentPreservesOriginalDelayWithoutRetry() {
        val guard = ConfigChangeGuard()
        var calls = 0
        assertEquals(500, guard.intercept({ calls++; 500 }) { error("短縮失敗") })
        assertEquals(1, calls)
        assertEquals(1, guard.intercept({ 500 }) { 1 })
    }

    @Test fun matchesExactSendSignatureAndUsesVendorMessageId() {
        val int = Integer.TYPE
        assertEquals(Broker::class.java.getDeclaredMethod("sendIILMsg", int, int, int, int, Any::class.java, int),
            symbols.sendMessage())
        assertEquals(47, symbols.checkMuteMusic())
        assertEquals(Broker.BrokerHandler::class.java.getDeclaredMethod("handleMessage", Message::class.java),
            symbols.brokerHandler())
    }

    @Test fun matchesPrivateMuteMethodsAndUsesVendorConfigChangeId() {
        assertEquals(Broker::class.java.getDeclaredMethod("messageMutesMusic", Integer.TYPE),
            symbols.messageMutesMusic())
        assertEquals(Broker::class.java.getDeclaredMethod("checkMessagesMuteMusic", Integer.TYPE),
            symbols.checkMessagesMuteMusic())
        assertEquals(53, symbols.configChangeMessage())
    }

    @Test fun ignoresIncompatibleMuteMethodsAndFallsBackForMissingOrInvalidFields() {
        for (broker in listOf(InlinedBroker::class.java, InvalidBroker::class.java, StaticBroker::class.java)) {
            val candidate = symbolsFor(broker)
            assertNull(candidate.messageMutesMusic())
            assertNull(candidate.checkMessagesMuteMusic())
            assertEquals(11, candidate.configChangeMessage())
        }
    }

    @Test fun missingFrameworkSymbolsAreSafe() {
        val missing = SystemAudioSymbols(object : ClassLoader(null) {
            override fun loadClass(name: String): Class<*> = throw NoClassDefFoundError(name)
        })
        assertEquals(35, missing.checkMuteMusic())
        assertEquals(11, missing.configChangeMessage())
        assertNull(missing.messageMutesMusic())
        assertNull(missing.checkMessagesMuteMusic())
        assertNull(missing.startBluetoothSco())
        assertNull(missing.defaultCommunicationDevice())
        assertNull(missing.updateCommunicationRoute())
        assertTrue(missing.configChanges().isEmpty())
        assertNull(missing.btHelperGetCodec())
        assertNull(missing.btHelperOffloadCodec())
        assertNull(missing.a2dpRecovery())
        assertEquals(null, missing.sendMessage())
        assertEquals(null, missing.brokerHandler())
        assertTrue(missing.deoptimizeTargets().isEmpty())
    }
}
