#!/bin/sh
# RK3588 (systemd + DRM Weston) 横竖屏切换脚本，由 xiaorui_ui 设置页“切换横屏/切换竖屏”调用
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

weston_ini="${XR_WESTON_INI:-/data/xiaorui-ui/weston-drm.ini}"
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

# 通过 systemd-run 脱离 xiaorui-ui.service 的 cgroup 异步重启服务
if command -v systemd-run >/dev/null 2>&1; then
    systemd-run --no-block --collect /bin/sh -c 'systemctl restart xiaorui-ui' >/dev/null 2>&1 || true
else
    setsid /bin/sh -c 'systemctl restart xiaorui-ui' >/dev/null 2>&1 </dev/null &
fi
