#!/system/bin/sh
# 通常のモジュール更新領域と分け、次の起動まで bind 元を保持する。
PATH="/data/adb/ksu/bin:/data/adb/ap/bin:/data/adb/magisk:$PATH"
umask 077
MODDIR=${0%/*}
LIVE_DIR=${GALAXY_CODEC_LIVE_DIR:-/data/adb/galaxy_codec_tools_live}
if [ -z "${GALAXY_CODEC_LIVE_DIR:-}" ] && ! mkdir -p "$LIVE_DIR" 2>/dev/null; then
    LIVE_DIR=/data/local/tmp/galaxy_codec_tools_live
fi
[ ! -L "$LIVE_DIR" ] && mkdir -p "$LIVE_DIR" || exit 1
. "$MODDIR/audio.sh" || exit 1
. "$MODDIR/apm.sh" || exit 1
. "$MODDIR/qhs.sh" || exit 1
SLEEP_SEC=${GALAXY_CODEC_SLEEP:-1}
use_ns=0
if nsenter -t 1 -m -- true >/dev/null 2>&1; then
    use_ns=1
elif ! apm_same_ns; then
    echo "init のマウント名前空間を確認できません" >&2
    exit 1
fi

prop_set() {
    if command -v resetprop >/dev/null 2>&1; then
        resetprop "$1" "$2"
    elif [ -x /system/bin/setprop ]; then
        /system/bin/setprop "$1" "$2"
    else
        setprop "$1" "$2"
    fi
}

# 実行中のプロセスが参照する inode は書き換えず、検証済みの新しいファイルだけを公開する。
prepare_file() {
    prepared="$LIVE_DIR/.prepared"
    [ ! -L "$prepared" ] && [ ! -L "$3" ] && [ ! -d "$3" ] &&
        run_in_init_ns "$patcher" "$1" "$2" "$prepared" &&
        chmod 0644 "$prepared" && chcon "$4" "$prepared" &&
        "$patcher" "$1" --verify-only "$prepared"
}

live_audio=1
apply_audio() {
    target="$LIVE_DIR/$library"
    bind_mounted=0
    audio_error=mount_failed
    if file_mount "$stock" "$target"; then
        detach_file "$stock" "$target" || return 1
    fi
    audio_error=patch_failed
    prepare_file "$patch_command" "$stock" "$target" "$1" && mv -f "$prepared" "$target" || return 1
    audio_error=mount_failed
    if ! run_in_init_ns cmp -s "$stock" "$target"; then
        run_in_init_ns mount -o bind "$target" "$stock" || return 1
        bind_mounted=1
    fi
    verify_mount || return 1
    if [ "$patch_command" = audio-hal ]; then
        prop_set persist.vendor.qcom.bluetooth.aptxadaptiver2_1_support true || return 1
        # R2.2 の設定に対応しない端末でも、起動時と同様に R2.1 を有効にする。
        prop_set persist.vendor.qcom.bluetooth.aptxadaptiver2_2_support true || true
    fi
    # 再起動対象の診断ログを標準出力の結果マーカーと分ける。
    verify_processes >&2 && verify_mount || return 1
    case "$proc_state" in verified|restarted_verified) ;; *) return 1 ;; esac
    prop_set "debug.galaxycodectools.${audio_key}_proc" "live_$proc_state" &&
        prop_set "debug.galaxycodectools.${audio_key}_state" active &&
        prop_set "debug.galaxycodectools.$audio_key" 1
}

audio_failed() {
    if [ "$bind_mounted" = 1 ]; then
        detach_file "$stock" "$target" || echo "$library の bind を解除できません" >&2
    fi
    prop_set "debug.galaxycodectools.$audio_key" 0
    prop_set "debug.galaxycodectools.${audio_key}_state" "$audio_error"
    prop_set "debug.galaxycodectools.${audio_key}_proc" none
}

# 数字の PID に限定し、init やプロセスグループ宛てのシグナルを防ぐ。
restart_running() {
    for service_pid in $(pidof "$1" 2>/dev/null); do
        case "$service_pid" in ''|*[!0-9]*|0*|1) continue ;; esac
        if ! kill "$service_pid" 2>/dev/null; then
            # 列挙後に自発的に終了した場合は、残りのプロセスの処理を続ける。
            if kill -0 "$service_pid" 2>/dev/null; then return 1; fi
            continue
        fi
        if [ "${2:-}" = bt ]; then
            # 実装ごとに複数の PID が返る場合も、終了を要求した組をすべて保持する。
            killed_bt_pids="$killed_bt_pids $1:$service_pid"
        fi
    done
}

bt_wait_state() {
    command -v cmd >/dev/null 2>&1 || return 1
    if command -v timeout >/dev/null 2>&1; then
        timeout "$1" cmd bluetooth_manager "wait-for-state:$2" >/dev/null 2>&1
    else
        cmd bluetooth_manager "wait-for-state:$2" >/dev/null 2>&1
    fi
}

bt_cycled=0
bt_pause() {
    bt_enabled=0
    # One UI ではオフでも BLE スキャン用のプロセスが残るため、設定値を優先する。
    bt_setting=$(settings get global bluetooth_on 2>/dev/null | tr -d '\r\n')
    case "$bt_setting" in
        1) ;;
        0) return 0 ;;
        *) [ -n "$(pidof com.android.bluetooth 2>/dev/null)" ] || return 0 ;;
    esac
    bt_enabled=1
    bt_cycled=1
    cmd bluetooth_manager disable >/dev/null 2>&1 || svc bluetooth disable >/dev/null 2>&1 || true
    if ! bt_wait_state 6 STATE_OFF; then
        remaining=5
        while [ "$remaining" -gt 0 ]; do
            [ "$(settings get global bluetooth_on 2>/dev/null | tr -d '\r\n')" = 0 ] && break
            [ -n "$(pidof com.android.bluetooth 2>/dev/null)" ] || break
            [ "$SLEEP_SEC" = 0 ] || sleep "$SLEEP_SEC"
            remaining=$((remaining - 1))
        done
    fi
}

bt_hal_ready() {
    new_bt_pid=
    for service in $qhs_bt_services; do
        for current_pid in $(pidof "$service" 2>/dev/null); do
            case "$current_pid" in ''|*[!0-9]*|0*|1) continue ;; esac
            case " $killed_bt_pids " in
                *" $service:$current_pid "*)
                    if kill -0 "$current_pid" 2>/dev/null; then return 1; fi ;;
                *) new_bt_pid=$current_pid ;;
            esac
        done
    done
    [ -n "$new_bt_pid" ]
}

bt_resume() {
    killed_bt_pids=
    restart_status=0
    for service in $qhs_bt_services; do
        restart_running "$service" bt || restart_status=1
    done
    # 終了途中の旧 HAL を健全性確認の初回サンプルに含めない。
    if [ -n "$killed_bt_pids" ]; then
        remaining=5
        while [ "$remaining" -gt 0 ] && ! bt_hal_ready; do
            [ "$SLEEP_SEC" = 0 ] || sleep "$SLEEP_SEC"
            remaining=$((remaining - 1))
        done
    fi
    if [ "$bt_enabled" = 1 ]; then
        cmd bluetooth_manager enable >/dev/null 2>&1 || svc bluetooth enable >/dev/null 2>&1 || true
        bt_wait_state 8 STATE_ON || true
    fi
    return "$restart_status"
}

# 結果マーカーだけを標準出力に残し、失敗した処理と対象を標準エラーに記録する。
qhs_error() {
    echo "QHS $1 failed${2:+ ($2)}" >&2
}

publish_qhs() {
    prop_set debug.galaxycodectools.qhs_nvm_file "${qhs_name:-none}" &&
        prop_set debug.galaxycodectools.qhs_nvm_state "$1" &&
        prop_set debug.galaxycodectools.qhs_nvm "$2" || { qhs_error publish_qhs "$1"; return 1; }
}

clear_qhs() {
    [ -d /data/adb ] || return 0
    rm -f "$qhs_flag" "$qhs_pending" &&
        qhs_clear_overlay "$qhs_current" && qhs_clear_overlay "$qhs_update" ||
        { qhs_error clear_qhs; return 1; }
}

stage_qhs() (
    umask 022
    MODDIR=$1
    qhs_overlay="$MODDIR/system/vendor/firmware"
    qhs_target="$qhs_overlay/$qhs_name"
    qhs_stage >&2 && cmp -s "$qhs_target" "$2"
)

persist_qhs() {
    qhs_save "$LIVE_DIR/qhs_nvm.name" "$qhs_name" || { qhs_error persist_qhs "$LIVE_DIR"; return 1; }
    [ -d /data/adb ] || return 0
    for module in "$qhs_update" "$qhs_current"; do
        [ -d "$module" ] || continue
        # 初回起動前は更新印と module.prop だけの現行側を飛ばす。起動済みの旧版があれば両側に保存する。
        if [ -d "$qhs_update" ] && [ "$module" = "$qhs_current" ] &&
           [ -e "$qhs_current/update" ] && [ ! -f "$qhs_current/qhs.sh" ]; then
            continue
        fi
        stage_qhs "$module" "$1" || { qhs_error persist_qhs "$module"; return 1; }
    done
    qhs_save "$qhs_cache" "$qhs_name" && rm -f "$qhs_pending" && qhs_save "$qhs_flag" 1 ||
        { qhs_error persist_qhs; return 1; }
}

resolve_qhs() {
    qhs_resolve && { [ -z "$1" ] || [ "$1" = "$qhs_name" ]; } || {
        echo GCT_QHS_UNRESOLVED
        return 1
    }
    # NVM 名を作業領域のスクリプトや管理ファイルと衝突させない。
    case "$qhs_name" in
        *.sh|module.prop|bin|qhs_nvm.name|qhs_nvm.name.tmp) echo GCT_QHS_UNRESOLVED; return 1 ;;
    esac
    qhs_source && run_in_init_ns "$patcher" bt-nvm --check-compatible "$qhs_stock" || {
        echo GCT_QHS_INCOMPATIBLE
        return 1
    }
    qhs_target="$LIVE_DIR/$qhs_name"
}

rollback_qhs() {
    if [ -n "${2:-}" ]; then qhs_error "$2" "$qhs_stock"; fi
    # 共有のディレクトリを外さず、今回追加した単独 bind だけを戻す。
    restored=1
    if [ "$qhs_bind" = 1 ]; then
        detach_file "$qhs_stock" || { qhs_error detach_file "$qhs_stock"; restored=0; }
    fi
    clear_qhs || restored=0
    bt_resume || { qhs_error bt_resume; restored=0; }
    publish_qhs "$1" 0 || restored=0
    if [ "$restored" = 1 ] && [ "$1" = bt_failed ]; then
        echo GCT_QHS_BT_FAILED
    fi
    return 1
}

live_qhs_on() {
    resolve_qhs "$1" || return 1
    # 同一の bind があれば、その参照元を上書きせず、永続設定だけを同期する。
    if qhs_verify_mount >/dev/null 2>&1; then
        persist_qhs "$qhs_target" && publish_qhs active 1
        return
    fi
    prepare_file bt-nvm "$qhs_stock" "$qhs_target" u:object_r:vendor_firmware_file:s0 ||
        { qhs_error prepare_file "$qhs_stock"; return 1; }
    persist_qhs "$prepared" || { clear_qhs; return 1; }
    if run_in_init_ns cmp -s "$qhs_stock" "$prepared"; then
        mv -f "$prepared" "$qhs_target" || { qhs_error mv "$qhs_target"; return 1; }
        publish_qhs active 1
        return
    fi

    bt_pause
    # 先にファイルを差し替えると、mountinfo の参照元に削除済みの印が付いてしまう。
    if file_mount "$qhs_stock" "$qhs_target"; then
        detach_file "$qhs_stock" "$qhs_target" || { rollback_qhs mount_failed detach_file; return 1; }
    fi
    mv -f "$prepared" "$qhs_target" || { rollback_qhs mount_failed mv; return 1; }
    run_in_init_ns mount -o bind "$qhs_target" "$qhs_stock" ||
        { rollback_qhs mount_failed "bind mount"; return 1; }
    qhs_bind=1
    qhs_verify_mount || { rollback_qhs mount_failed "mount verification"; return 1; }
    # 有効だった HAL が再起動後に一度も現れない場合も、健全とは判定しない。
    if ! bt_resume || ! qhs_bt_healthy ||
       { [ "$bt_enabled" = 1 ] && [ -n "$killed_bt_pids" ] && [ -z "$previous_pid" ]; }; then
        rollback_qhs bt_failed
        return 1
    fi
    publish_qhs active 1
}

live_qhs_off() {
    # 次回起動用のファイルを消す前に、init が現在参照しているファイルを判定する。
    if ! resolve_qhs "" >/dev/null; then
        clear_qhs || return 1
        # 未適用なら、Bluetooth がオフで NVM 名が不明でも予約の解除だけで完了する。
        if [ "$(getprop debug.galaxycodectools.qhs_nvm 2>/dev/null | tr -d '\r\n')" != 1 ]; then
            qhs_name=none
            publish_qhs disabled 0 && echo GCT_LIVE_APPLIED
            return
        fi
        echo GCT_QHS_UNRESOLVED
        return 1
    fi
    mounted=0
    patched=0
    file_mount "$qhs_stock" && mounted=1
    run_in_init_ns "$patcher" bt-nvm --is-patched "$qhs_stock" >/dev/null 2>&1 && patched=1
    clear_qhs || return 1
    if [ "$mounted" = 1 ]; then
        bt_pause
        if ! detach_file "$qhs_stock"; then
            qhs_error detach_file "$qhs_stock"
            bt_resume || qhs_error bt_resume
            return 1
        fi
        bt_resume || { qhs_error bt_resume; return 1; }
        run_in_init_ns "$patcher" bt-nvm --check-compatible "$qhs_stock" ||
            { qhs_error "compatibility check" "$qhs_stock"; return 1; }
        if run_in_init_ns "$patcher" bt-nvm --is-patched "$qhs_stock" >/dev/null 2>&1; then
            echo GCT_NEEDS_REBOOT
            return 0
        fi
    elif [ "$patched" = 1 ]; then
        echo GCT_NEEDS_REBOOT
        return 0
    fi
    publish_qhs disabled 0 && echo GCT_LIVE_APPLIED
}

apply_all() {
    applied=0
    refresh_bt=0
    library=libbluetooth_audio_session_aidl.so
    stock=/vendor/lib64/libbluetooth_audio_session_aidl.so
    process_name=audiohalservice.qti
    patch_command=audio-hal
    audio_key=aptx_ad_hal
    sbc=0
    if apply_audio u:object_r:vendor_file:s0; then
        applied=1
        if [ "$bind_mounted" = 1 ] || [ "$proc_state" = restarted_verified ]; then refresh_bt=1; fi
        "$patcher" audio-hal --verify-sbc "$target" >/dev/null 2>&1 && sbc=1
    else
        audio_failed
    fi
    prop_set debug.galaxycodectools.sbc_xq_hal "$sbc" || true

    library=libaudiopolicymanagerdefault.so
    stock=${GALAXY_CODEC_APM_STOCK:-/system/lib64/libaudiopolicymanagerdefault.so}
    process_name=audioserver
    patch_command=audio-policy
    audio_key=apm_fast_switch
    if apply_audio "$apm_context"; then applied=1; else audio_failed; fi
    [ "$applied" = 1 ] || return 1
    version=$(sed -n 's/^versionCode=//p' "$MODDIR/module.prop")
    case "$version" in ''|*[!0-9]*) return 1 ;; esac
    prop_set debug.galaxycodectools.aptx_ad_hal_ver "$version" || return 1

    # QHS の失敗だけで検証済みの HAL / APM を再起動待ちにしない。
    if qhs_enabled; then
        if live_qhs_on ""; then
            echo GCT_QHS_ACTIVE
        else
            echo "QHS の即時適用に失敗しました" >&2
        fi
    fi
    if [ "$refresh_bt" = 1 ] && [ "$bt_cycled" = 0 ]; then
        restart_running com.android.bluetooth || return 1
    fi
    echo GCT_LIVE_APPLIED
}

case "${1:-}" in
    apply) apply_all ;;
    qhs-on) live_qhs_on "${2:-}" && echo GCT_LIVE_APPLIED ;;
    qhs-off) live_qhs_off ;;
    *) echo "使い方：live_apply.sh apply | qhs-on [対象名] | qhs-off" >&2; exit 2 ;;
esac
