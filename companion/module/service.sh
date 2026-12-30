#!/system/bin/sh
# 起動元のシェルに依存せず、KernelSU・APatch・Magisk の resetprop を使えるようにする。
PATH="/data/adb/ksu/bin:/data/adb/ap/bin:/data/adb/magisk:$PATH"
MODDIR=${0%/*}
stock=/vendor/lib64/libbluetooth_audio_session_aidl.so
target="$MODDIR/system$stock"
patcher="$MODDIR/bin/codec_patcher"
patch_command=audio-hal
log=/data/adb/galaxy_codec_tools_aptx_ad.log
if [ -f "$log" ] && [ "$(wc -c < "$log" | tr -d '[:space:]')" -ge 65536 ]; then
    mv -f "$log" "$log.prev"
fi
exec >> "$log" 2>&1

MOD_VER_CODE=$(sed -n 's/^versionCode=//p' "$MODDIR/module.prop" | tr -dc '0-9')
if [ -n "$MOD_VER_CODE" ]; then
    resetprop debug.galaxycodectools.aptx_ad_hal_ver "$MOD_VER_CODE" || true
fi

has_active_metamodule() {
    [ -d /data/adb/metamodule ] && [ ! -e /data/adb/metamodule/disable ] &&
        [ ! -e /data/adb/metamodule/remove ] && return 0
    # インストール待ちのメタモジュールはまだ有効ではない。
    for prop in /data/adb/modules/*/module.prop; do
        [ -f "$prop" ] || continue
        [ ! -e "${prop%/*}/disable" ] && [ ! -e "${prop%/*}/remove" ] || continue
        grep -Eq '^metamodule=(1|true)[[:space:]]*$' "$prop" && return 0
    done
    return 1
}

PROC_ROOT=${GALAXY_CODEC_PROC:-/proc}
SLEEP_SEC=${GALAXY_CODEC_SLEEP:-1}
library=libbluetooth_audio_session_aidl.so
process_name=audiohalservice.qti
use_ns=0
bind_mounted=0

fail_hal() {
    if [ "${bind_mounted:-0}" = 1 ]; then
        run_in_init_ns umount "$stock" >/dev/null 2>&1 || run_in_init_ns umount -l "$stock" >/dev/null 2>&1 || true
    fi
    echo "$1: $2"
    resetprop debug.galaxycodectools.aptx_ad_hal 0
    resetprop debug.galaxycodectools.sbc_xq_hal 0 || true
    resetprop debug.galaxycodectools.aptx_ad_hal_state "$1" || true
    resetprop debug.galaxycodectools.aptx_ad_hal_proc "${3:-none}" || true
    exit 0
}

. "$MODDIR/audio.sh" || exit 1

verify_hal() (
    # 置換元を確認してから、サービスを起動する init と同じ名前空間で照合する。
    [ -f "$target" ] && "$patcher" "$patch_command" --verify-only "$target" >/dev/null 2>&1 ||
        fail_hal patch_failed "パッチ済み HAL が存在しないか不正です"
    cur_build=$(getprop ro.vendor.build.fingerprint 2>/dev/null || true)
    if [ -n "$cur_build" ] && [ -f "$MODDIR/stock.build" ]; then
        saved_build=$(cat "$MODDIR/stock.build" 2>/dev/null || true)
        [ "$saved_build" = "$cur_build" ] ||
            fail_hal patch_failed "ベンダービルドが変更されています"
    fi
    if [ "$use_ns" != 1 ]; then
        self_ns=$(readlink /proc/self/ns/mnt 2>/dev/null || true)
        init_ns=$(readlink /proc/1/ns/mnt 2>/dev/null || true)
        [ -n "$self_ns" ] && [ "$self_ns" = "$init_ns" ] ||
            fail_hal mount_failed "init 名前空間を確認できません"
    fi
    if ! verify_mount; then
        if ! cmp -s "$stock" "$target" && { [ -d /data/adb/ksu ] || [ -d /data/adb/ap ]; } &&
           ! has_active_metamodule; then
            fail_hal no_metamodule "有効なマウント用メタモジュールがありません"
        fi
        if [ -f "$MODDIR/stock.sha256" ]; then
            expected_sha=$(cat "$MODDIR/stock.sha256" 2>/dev/null || true)
            live_sha=$(run_in_init_ns sha256sum "$stock" 2>/dev/null | awk '{print $1}' || true)
            [ -n "$expected_sha" ] && [ "$live_sha" = "$expected_sha" ] ||
                fail_hal patch_failed "純正 HAL のハッシュが一致しません"
        fi
        [ "$use_ns" = 1 ] && run_in_init_ns mount -o bind "$target" "$stock" && verify_mount ||
            fail_hal mount_failed "init 名前空間での HAL 検証に失敗しました"
        bind_mounted=1
    fi
    resetprop persist.vendor.qcom.bluetooth.aptxadaptiver2_1_support true ||
        fail_hal mount_failed "R2.1 を設定できませんでした"

    verify_processes || fail_hal mount_failed "再起動後の HAL の適用を確認できません" "$proc_state"
    if run_in_init_ns "$patcher" "$patch_command" --verify-sbc "$stock" >/dev/null 2>&1; then
        resetprop debug.galaxycodectools.sbc_xq_hal 1 || true
    else
        resetprop debug.galaxycodectools.sbc_xq_hal 0 || true
    fi
    if [ "$bind_mounted" = 1 ]; then
        case "$proc_state" in verified|restarted_verified) proc_state=bind_$proc_state ;; esac
    fi
    resetprop debug.galaxycodectools.aptx_ad_hal_proc "$proc_state" || true
    resetprop persist.vendor.qcom.bluetooth.aptxadaptiver2_2_support true || true
    resetprop debug.galaxycodectools.aptx_ad_hal 1
    resetprop debug.galaxycodectools.aptx_ad_hal_state active || true
)

verify_apm() (
    . "$MODDIR/apm.sh"
    apm_service
)

verify_qhs() (
    . "$MODDIR/qhs.sh"
    qhs_service
)

if command -v nsenter >/dev/null 2>&1 && nsenter -t 1 -m -- true >/dev/null 2>&1; then
    use_ns=1
fi
verify_hal || true
verify_apm || true
verify_qhs || true
