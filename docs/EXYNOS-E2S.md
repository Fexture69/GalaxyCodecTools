# Galaxy S24+ SM-S926B test build

This branch adds experimental software A2DP controls for Samsung's e2s on Android 17, firmware S926BXXSJEZK1. It keeps the original application ID. A locally signed APK cannot replace an upstream APK signed with a different key.

## First playback test

1. Use Vector with libxposed API 102 and native module support. Enable Galaxy Codec Tools for Bluetooth (`com.android.bluetooth`). Settings (`com.android.settings`) provides the Developer options list. The Exynos profile does not need System Framework or Companion.
2. Open the app. Confirm the Exynos 2400 badge. All new codec and receiver switches start off. Turn on **Enable module** and one codec. For OnePlus Buds 4 start with **LHDC v5**. Keep receiver mode off when sending audio to earbuds.
3. Turn Bluetooth off and back on, then reconnect the earbuds and play audio. In Diagnostics, check the native state and any missing Java hooks. The expected native status includes `state=installed`, `is_supported=1`, `create_codec=1` and `update_hal=0`. The last value is intentional.
4. Compare the current playback codec with the selectable list. If needed, select LHDC in Developer options while playing. Confirm audio is audible, then disconnect and reconnect to test persistence. A selectable entry alone does not confirm negotiation.
5. To return to stock behavior, disable the module and cycle Bluetooth. If the Bluetooth process is unstable, disable the module in Vector before restarting the phone.

## LHDCv5 runtime fixes (Android 17 / S926BXXSJEZK1)

Three stock bugs in Samsung's Android 17 `/apex/com.android.bt/lib64/libbluetooth_jni.so` (Build ID `e3ea020fc78ad1fdd87ca24a21ff07c1`) block or corrupt LHDC v5 playback on e2s. When LHDC v5 is enabled on the matching e2s stack, the native hook applies three dynamically scanned patches (all page-protected under temporary RWX with CAS verification, icache flush, RX restore and rollback on error):

1. **Rust signed-overflow panic (`LHDCV5_OVF`)**: The firmware ships the LHDCv5 encoder as Rust (`packages/modules/Bluetooth/system/audio/codecs/lhdcv5/src/enc/process.rs` and `kiss_fft.rs`) with signed 32-bit overflow checks left enabled. On real audio, `lhdc_enc_freq_shift` (RVA `0x3ba4c4`) branches to `panic_const_add_overflow` and aborts `com.android.bluetooth` with `attempt to add with overflow`. The scanner locates the four Rust panic thunks (`add`, `sub`, `mul`, `neg`) and replaces the 179 signed 32-bit DSP overflow-check `B.cond` branches in `audio/codecs/lhdcv5/` (`cirbuf.rs` and unrelated crates excluded) with `NOP` (`0xd503201f`).
2. **Samsung SEH AIDL software HAL switch (`LHDCV5_HAL`)**: `seh_aidl/a2dp/a2dp_encoding_aidl.cc` (`setup_codec`) lacks `case 7` (LHDCv5) in `a2dp_get_selected_hal_codec_config`, logging `Unknown codec_type=7` and returning `false` before switching from Hardware Offload to Software HAL (causing `wrong session : A2DP_SOFTWARE_ENCODING_DATAPATH` and silence). The patch redirects the `Unknown codec_type={}` default block (RVA `0x8503f8`) for `codec_type == 7` to the `"Switching BluetoothAudio HAL to Software"` path so `SehPcmConfiguration` (`48000 Hz / 24-bit / STEREO`) is configured cleanly.
3. **Dual-Audio bit-8 packet theft (`LHDCV5_ENQ`)**: AOSP's `a2dp_vendor_lhdcv5_send_frames` stores the 8-bit LHDCv5 sequence number in bits 8..15 of `BT_HDR::layer_specific` (`(seq << 8) | (frames << 2)`), while Samsung's `btif_a2dp_source_enqueue_callback` tests bit 8 (`tbnz w8, #8`, RVA `0x68f1d0`) as a Dual-Audio second-device flag, stealing every odd-numbered LHDCv5 packet into the unused second TX queue (50% packet loss and severe stutter). The patch replaces that `tbnz` with `NOP` while LHDC v5 is unlocked. *Caveat:* Samsung Dual Audio's 2nd-speaker queue is disabled while LHDC v5 is enabled (turn off LHDC v5 and cycle Bluetooth to restore Dual Audio).

In Diagnostics (`nativeEvents`), expect:
- `LHDCV5_OVF ok=1 found=179 patched=179 err=none`
- `LHDCV5_HAL ok=1 rva=0x8503f8 err=none`
- `LHDCV5_ENQ ok=1 rva=0x68f1d0 err=none`

An unexpected Build ID or a scanner conflict leaves the code untouched.

### LHDCv5 bitrate selector

Samsung's Android 17 stack initializes `ABR` (`0x8009`) at `400 kbps` and does not step it up (`a2dp_vendor_lhdcv5_set_transmit_queue_length` only records the queue length). The app includes an **LHDC v5 bitrate** selector (`Auto / 500 / 900 / 1000` kbps) under the LHDC v5 toggle. Selecting `500`, `900`, or `1000` applies immediately via `A2dpNativeInterface.setCodecConfigPreference` and reapplies automatically on reconnect (one-shot per connection via `LhdcBitrateAttempts` so peers that cap bitrate at `400 kbps` do not loop). Earbuds such as OnePlus Buds 4 must have Hi-Res mode enabled to unlock `900–1000 kbps` and `96 kHz`.

## Scope and compatibility

The Exynos path enables aptX HD, LHDC v5 and Opus software options, priority preferences and opt-in A2DP reception. Start receiver testing separately with SBC, then try AAC or Opus one at a time. The receiver needs a second source device.

The profile skips hardware offload changes, Qualcomm Companion operations, ADSP telemetry, aptX Adaptive, aptX LL, call routing, LE Audio extensions and system server hooks. Snapdragon devices retain the upstream path.

The native gate requires Bluetooth JNI build ID `e3ea020fc78ad1fdd87ca24a21ff07c1`, the expected A2DP and receiver functions and no scanner conflicts. The offline scan of the factory module found mask `0x3f`, gate mask `0xf`, conflicts `0` and sink indices 13/14/15. An independently updated Bluetooth APEX can differ even on the same firmware. Check the loaded build ID in Diagnostics before extending support.
