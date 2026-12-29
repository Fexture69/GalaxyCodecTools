#!/system/bin/sh
# 起動時とライブ適用時で、マウントとプロセスの照合手順を共有する。
run_in_init_ns() {
    if [ "$use_ns" = 1 ]; then
        nsenter -t 1 -m -- "$@"
    else
        "$@"
    fi
}

verify_mount() {
    run_in_init_ns cmp -s "$stock" "$target" &&
        run_in_init_ns "$patcher" "$patch_command" --verify-only "$stock" >/dev/null 2>&1
}

# maps は候補の列挙にだけ使い、実際に読み込まれたファイルをリンク越しに検証する。
check_mapping() {
    mapping=unreadable
    # 大きなプロセスでは無関係な全マッピングに対する readlink の起動を避ける。
    ranges=$(awk -v lib="$library" 'index($0, lib) && $1 ~ /^[0-9a-f]+-[0-9a-f]+$/ {printf "%s ", $1}' \
        "$PROC_ROOT/$1/maps" 2>/dev/null)
    for entry in "$PROC_ROOT/$1/map_files/"*; do
        if [ -n "$ranges" ]; then
            case " $ranges" in
                *" ${entry##*/} "*) ;;
                *) continue ;;
            esac
        fi
        link=$(readlink "$entry" 2>/dev/null) || continue
        case "${link##*/}" in "$library"|"$library (deleted)") ;; *) continue ;; esac
        # SELinux でリンク先を開けない場合は不一致と区別し、再起動しない。
        [ -r "$entry" ] && true 2>/dev/null < "$entry" || continue
        result=0
        cmp -s "$entry" "$target" || result=$?
        [ "$result" -le 1 ] || continue
        if [ "$result" = 1 ]; then
            # 同名の別ライブラリや、照合中にアクセスできなくなった APM は再起動の根拠にしない。
            if [ "$process_name" = audioserver ]; then
                "$patcher" "$patch_command" --check-compatible "$entry" >/dev/null 2>&1 || continue
            fi
            mapping=unpatched
            return
        fi
        "$patcher" "$patch_command" --verify-only "$entry" >/dev/null 2>&1 || continue
        mapping=verified
        return
    done
}

# 別名の実装は実行ファイルの場所も確認し、同じライブラリを使うアプリを除外する。
live_audio_target() {
    case " $(pidof "$process_name" 2>/dev/null) " in *" $1 "*) return 0 ;; esac
    exe=$(readlink "$PROC_ROOT/$1/exe" 2>/dev/null) || return 1
    case "${exe##*/}" in zygote*|system_server|app_process*) return 1 ;; esac
    case "$patch_command:$exe" in
        audio-hal:/vendor/bin/*|audio-hal:/odm/bin/*|audio-policy:/system/bin/audioserver) return 0 ;;
        *) return 1 ;;
    esac
}

scan_processes() {
    pids=
    unpatched=
    unreadable=
    replacement=
    mapped=$(grep -lF "$library" "$PROC_ROOT"/[0-9]*/maps 2>/dev/null | sed 's|/maps$||; s|.*/||')
    for pid in $(pidof "$process_name" 2>/dev/null) $mapped; do
        case "$pid" in ''|*[!0-9]*|0*|1) continue ;; esac
        case " $pids " in *" $pid "*) continue ;; esac
        [ -d "$PROC_ROOT/$pid" ] || continue
        if [ "${live_audio:-0}" = 1 ]; then live_audio_target "$pid" || continue; fi
        pids="$pids $pid"
        check_mapping "$pid"
        case "$mapping" in
            unpatched) unpatched="$unpatched $pid" ;;
            unreadable) unreadable=1 ;;
            verified)
                case " $initial " in *" $pid "*) ;; *) replacement=1 ;; esac
                ;;
        esac
    done
}

verify_processes() {
    initial=
    scan_processes
    if [ -n "$unpatched" ]; then
        initial=$pids
        for pid in $unpatched; do
            # 列挙中に終了・再起動したプロセスへ誤ってシグナルを送らない。
            check_mapping "$pid"
            [ "$mapping" = unpatched ] || continue
            name=$(cat "$PROC_ROOT/$pid/comm" 2>/dev/null)
            if [ "${live_audio:-0}" = 1 ]; then live_audio_target "$pid" || continue; fi
            echo "$library のマッピングが一致しません（pid=$pid comm=$name）"
            kill "$pid" || true
        done
        # 再起動要求は各 PID に一度だけ。既存の別プロセスを後継と取り違えない。
        attempt=0
        while [ "$attempt" -lt 8 ]; do
            attempt=$((attempt + 1))
            [ "$SLEEP_SEC" = 0 ] || sleep "$SLEEP_SEC"
            scan_processes
            [ -n "$replacement" ] && [ -z "$unpatched$unreadable" ] && break
        done
        if [ -n "$unpatched" ]; then
            echo "proc_unpatched: pids=$unpatched"
            proc_state=unpatched_in_proc
            return 1
        fi
        if [ -z "$replacement$unreadable" ] && [ -n "$pids" ]; then
            proc_state=none
            return 1
        fi
        proc_state=restarted_verified
    else
        proc_state=verified
    fi
    if [ -z "$pids" ]; then
        proc_state=not_running
    elif [ -n "$unreadable" ]; then
        proc_state=unreadable
    fi
    return 0
}
