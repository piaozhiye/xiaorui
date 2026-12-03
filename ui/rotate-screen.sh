#!/bin/sh
set -eu

target="${1:-}"
case "$target" in
    landscape) transform="rotate-90" ;;
    portrait)  transform="normal" ;;
    *)
        echo "usage: $0 {landscape|portrait}" >&2
        exit 2
        ;;
esac

weston_ini="${XR_WESTON_INI:-/etc/xdg/weston/weston.ini}"
weston_init="${XR_WESTON_INIT:-/etc/init.d/S49weston}"
ui_init="${XR_UI_INIT:-/etc/init.d/S99xiaorui-ui}"
ui_run="${XR_UI_RUN:-/data/xiaorui-ui/run.sh}"
runtime_dir="${XDG_RUNTIME_DIR:-/run}"
wayland_display="${WAYLAND_DISPLAY:-wayland-0}"

if [ ! -f "$weston_ini" ]; then
    echo "missing weston.ini: $weston_ini" >&2
    exit 1
fi

tmp="${weston_ini}.tmp.$$"
awk -v tf="$transform" '
BEGIN { in_output = 0; replaced = 0 }
/^\[/ {
    if (in_output && !replaced) {
        print "transform=" tf
        replaced = 1
    }
    in_output = ($0 ~ /^\[output\]/)
    print
    next
}
in_output && /^transform=/ {
    print "transform=" tf
    replaced = 1
    next
}
{ print }
END {
    if (in_output && !replaced) {
        print "transform=" tf
    }
}
' "$weston_ini" > "$tmp"
chmod 644 "$tmp"
mv -f "$tmp" "$weston_ini"
sync

# Detach the Weston + UI restart so the UI process can exit cleanly.
setsid sh -c '
    pkill -x xiaorui_ui 2>/dev/null || true
    sleep 0.3
    "'"$weston_init"'" restart >/dev/null 2>&1 || true
    i=0
    while [ "$i" -lt 30 ]; do
        [ -S "'"$runtime_dir/$wayland_display"'" ] && break
        sleep 0.2
        i=$((i + 1))
    done
    sleep 0.5
    if [ -x "'"$ui_init"'" ]; then
        exec "'"$ui_init"'" restart
    fi
    exec "'"$ui_run"'" --settings
' >/tmp/xiaorui_ui_relaunch.log 2>&1 </dev/null &
