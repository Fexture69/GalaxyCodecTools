# Galaxy S24+ SM-S926B (`v0.3.39-e2s`) port

This branch ports upstream `OneUI-Mods/GalaxyCodecTools` **`v0.3.39`** (`febd2b6`) for Samsung's `e2s` (Galaxy S24+, Exynos 2400 `s5e9945`) on Android 17 / One UI 9.0, firmware `S926BXXSJEZK1`. Supported software codecs on `e2s` include **LHDC v5** (with upstream `Lhdcv5RuntimePatch` + EZK1 1000 kbps scheduler/saturating clamp/Auto-ABR), **aptX HD**, **Opus**, **SBC XQ** (software dual-channel up to 618 kbps, verified against EZK1 `sbcSetCodecConfig=0x95b66c` and `sbcEncoderInit=0x962a24`), and **A2DP Sink**. It keeps the original application ID (overridable via `-PgalaxyCodecAppId`). A locally signed APK cannot replace an upstream APK signed with a different key.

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

### Packet scheduling & 1000 kbps stability on EZK1 (e2s.7)

At `96 kHz / 24-bit` and `1000 kbps` over a `663`-byte peer A2DP Stream MTU (e.g. OnePlus Buds 4, L2CAP 2-DH5 MTU `679`), each 5 ms LHDC v5 frame is `625` bytes (`frames_per_packet = 1`, `200` packets/s). Stock EZK1 `libbluetooth_jni.so` has four packet-scheduling bottlenecks that cause severe dropouts above 500 kbps:

1. **20 ms bursty encoding (`LHDCV5_PACE`)**: `a2dp_vendor_lhdcv5_encoder_update` initializes the Rust encoder with `interval_ms = 20` (`g_f37c94 = 0`), emitting 4-packet (`2,500` B) bursts every 20 ms and waking `bta_av_data_path` only 50 times/s. Hooking `lhdcv5BT_init_encoder` (`0x983494`) normalizes `20 ms -> 10 ms` and sets `g_f37c94 = 1`, so `a2dp_vendor_lhdcv5_get_encoder_interval_ms`, `media_alarm`, and `GetSourceEncoderIntervalUs` all run smoothly at **10 ms** (2 packets/tick at 1000 kbps, 1 packet/tick at 500/400 kbps, 2× `bta_av_data_path` drain cadence) with identical audio quality and AVDTP configuration.
2. **Fixed 18-packet TX queue cap (`LHDCV5_SCHED`)**: `btif_a2dp_source` hardcodes `g_e9f1c8 = 18` for non-SSC codecs. At 5 ms/packet (`1000 kbps`), 18 packets is only `90 ms` — shorter than typical `140–162 ms` BT/Wi-Fi coexistence stalls. Hooking `btif_a2dp_source_enqueue_callback` (`0x68f17c`) dynamically scales `g_e9f1c8` by `frames_per_packet` (`1 -> 50` = `250 ms`, `2 -> 28` = `280 ms`, `>= 3 -> 18`), restoring the stock limit whenever a non-LHDC codec is active.
3. **Full-queue purge replaced with selective oldest-packet trim**: On overflow, Samsung's stock loop frees every packet in `tx_audio_queue` (`19` packets = `95–190 ms` gap), causing earbuds to inflate their jitter buffer to ~600 ms. The enqueue hook trims only the oldest excess packet(s) (typically `1` packet = `5 ms`) before Samsung's check, preventing full-queue flushes.
4. **L2CAP in-flight pipeline cap (`LHDCV5_L2C`)**: `bta_av_data_path` stops pushing to L2CAP once `L2CA_FlushChannel >= 5` (`25 ms` at `1000 kbps`), stranding packets in `tx_audio_queue` until the next timer tick. A CAS-verified patch raises the two `cmp w8` guards at `0x6431f0` / `0x643254` from `4 / 5` to `7 / 8` (`40 ms` pipeline at `1000 kbps`).
5. **Same-codec OTA reconfigure guard (`lhdc_reconfig`, e2s.9)**: `BtaAvCo::SetCodecUserConfig` calls `A2DP_CodecTypeEquals` (`0x648d70`, `bl 0x951db0`) on `setCodecConfigPreference` requests and skips `BTA_AvReconfig` whenever the codec type is unchanged — preventing in-place `48 -> 96 kHz` (or bit-depth / LL) reconfigurations on LHDC v5. A single-instruction CAS patch redirects `0x648d70` to `A2DP_CodecEquals` (`0x951608`), keeping bitrate-only changes seamless while allowing parameter changes to reconfigure AVDTP cleanly.
6. **Full 3-stage saturating band-energy & total-energy clamp in `lhdc_enc_freq_shift` (`lhdc_sat`, e2s.12)**: Deep RE and bit-exact DSP simulation of EZK1 `sub_3ba348` (`lhdc_enc_freq_shift`) revealed **three** distinct signed-wrap bugs in its band-energy accumulator:
   - `0x3ba470`/`0x3ba474`/`0x3ba47c` accumulate squared MDCT bins with wrapping 32-bit NEON `add v*.4s`, and `0x3ba4ac` (`sxtw x16, w17`) + `0x3ba4b4` (`smull`) + `0x3ba4b8` (`asr`) turn any band sum `>= 2^31` negative.
   - High-frequency band weights (`0x109220..0x109c50`, up to `2,003,249,672` = `14.92x * 2^27` at 48 kHz) push weighted energy `x16 = (w17 * weight[b]) >> shift` past `INT32_MAX` on loud 48 kHz treble (simulated up to `3.64e9` on 20–23 kHz content). Truncating `x16` to `w16` stored a **negative** `band_energy[b]` and *subtracted* from `w8` without setting `V`, silently bypassing the old `b.vs` guard and inverting the spectral tilt in `sub_3bc134`.
   - `w8` (`total_energy`) itself wraps negative once `LHDCV5_OVF` NOPs `0x3ba4c4`, collapsing `avg_energy` to `1`.
   - After `LHDCV5_OVF` has NOPped the only two branches (`0x3bad98` and `0x3badd4`) into the unreachable overflow-panic blocks at `0x3bb038..0x3bb048`, a CAS-verified 14-instruction patch upgrades `0x3ba470`/`0x3ba474`/`0x3ba47c` to `uqadd v*.4s`, upgrades `0x3ba4ac`/`0x3ba4b4`/`0x3ba4b8` to `mov w16, w17; umull; lsr`, and redirects `0x3ba4bc..0x3ba4c4` into `0x3bb038..0x3bb048` (`csel x16, x17, x16, hi; str w16, [x15]; adds w8, w8, w16; csel w8, w17, w8, vs; b 0x3ba4c8`) so every band energy AND `total_energy` saturate cleanly at `[0, INT32_MAX]`.

In addition, `A2dpHooks` now resets `LhdcBitrateAttempts` on `STATE_CONNECTING` / `STATE_CONNECTED`, skips latching on pre-connected codec events, schedules a cancellable 300 ms post-connect check, and automatically promotes the sample rate to **96 kHz** when `1000 kbps` (`HIGH1`) is selected and the peer advertises `96 kHz` (since LHDC v5 clamps `1000 kbps` to `900 kbps` at `44.1/48 kHz`).

> **Audio-quality tip for 44.1/48 kHz sources (Spotify / YouTube / standard FLAC):** Selecting **900 kbps** at `44.1 / 48 kHz` allocates **1.8× more bits per audible sample** than `1000 kbps` at `96 kHz` and avoids `44.1 -> 96 kHz` AudioFlinger resampling. Also consider disabling Samsung **Dolby Atmos** (`Dolby_FX`) and **SoundAlive / UHQ Upscaler** if you want bit-clean, uncolored playback on `AudioOut_8D`.

In Diagnostics, expect:
- `LHDCV5_E2S_EARLY reconfig=1 sat=1 err=none/none`
- `LHDCV5_SCHED init=1 enq=1 l2c=1 reconfig=1 sat=1 err=none`
- `LHDCV5_PACE sr=96000 bps=24 ... ms=20->10` (after connecting on LHDC v5)
- `lhdc_sched=1;lhdc_sched_ms=10;lhdc_sched_qcap=50;lhdc_sched_trims=0;lhdc_l2c=1;lhdc_reconfig=1;lhdc_sat=1` (at `900–1000 kbps`, or `qcap=28` at `400–500 kbps`)

### Auto on EZK1 (e2s.12)

Use **Auto** to enable full-range queue-based bitrate control on the matching Bluetooth build. The module reads the negotiated peer `maxRate` (`0xf37c8c`), active `sampleRate` (`0xf37c7c`), `minimum` (`0xf37c90`), and TX queue `depth` (`0xf37c54`) before encoding each batch, without changing sample rate, bit depth, or codec preferences.

- Supports the full LHDC v5 bitrate ladder across both the **44.1 kHz** (`240 / 320 / 400 / 480 / 900` kbps, indices `3..7`) and **48 / 96 / 192 kHz** (`256 / 320 / 400 / 500 / 900 / 1000` kbps, indices `3..8`) tables (`0x12e0b4..0x12e168`), capped at `min(maxRate, sampleRate >= 96000 ? 8 : 7)`.
- On a clean link, steps up from the Rust encoder's `400 kbps` ABR start (`5 -> 6 -> 7 -> 8`, 10 s quiet per high-bitrate step, 20 s quiet from congestion recovery below `400 kbps`) all the way to the peer's maximum (`900 kbps` at 44.1/48 kHz, `1000 kbps` at 96/192 kHz).
- Queue-depth congestion thresholds scale with packet duration so brief `25–50 ms` BT/Wi-Fi coexistence jitter at `900–1000 kbps` (`5 ms/pkt`, 50-packet queue) is absorbed without dropping bitrate, while sustained backlog steps down gracefully (`1000 -> 900 -> 500 -> 400`) instead of collapsing straight to `240/256 kbps`.
- Manual settings bypass this controller. A different firmware build, unexpected native instructions or a missing encoder block prevent the hook from installing.

In Diagnostics, `lhdc_auto=1` means the hook installed. `lhdc_auto_changes` counts confirmed changes in the encoder's bitrate. To evaluate playback, compare successive transmit queue dropout counters and the delay reported by the earbuds during an uninterrupted stream. A policy test simulates a short stall. It cannot establish the cause of a radio stall or confirm audible playback.

## Scope and compatibility

The Exynos path enables aptX HD, LHDC v5 and Opus software options, priority preferences and opt-in A2DP reception. Start receiver testing separately with SBC, then try AAC or Opus one at a time. The receiver needs a second source device.

The profile skips hardware offload changes, Qualcomm Companion operations, ADSP telemetry, aptX Adaptive, aptX LL, call routing, LE Audio extensions and system server hooks. Snapdragon devices retain the upstream path.

The native gate requires Bluetooth JNI build ID `e3ea020fc78ad1fdd87ca24a21ff07c1`, the expected A2DP and receiver functions and no scanner conflicts. The offline scan of the factory module found mask `0x3f`, gate mask `0xf`, conflicts `0` and sink indices 13/14/15. An independently updated Bluetooth APEX can differ even on the same firmware. Check the loaded build ID in Diagnostics before extending support.
