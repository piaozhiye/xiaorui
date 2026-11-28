#!/bin/sh
# Stage Music Assistant service files on one explicitly selected RK3562.
# This does not pull an image, start/stop a container, or restart audio services.
set -eu

usage() {
    echo "usage: $0 <adb-serial>" >&2
    exit 2
}
[ "$#" -eq 1 ] || usage
SERIAL=$1
command -v adb >/dev/null 2>&1 || { echo "adb is required" >&2; exit 2; }
adb -s "$SERIAL" get-state 2>/dev/null | grep -qx device || {
    echo "device unavailable: $SERIAL" >&2
    exit 2
}

# Docker image and MA state must live on the large userdata partition, never rootfs.
if ! adb -s "$SERIAL" shell "grep -q ' /userdata ' /proc/mounts"; then
    echo "/userdata is not mounted; refusing to install the MA service" >&2
    exit 3
fi

DIR=$(CDPATH= cd -- "$(dirname -- "$0")/../ports/rk3562" && pwd)
REMOTE=/data/xiaorui
HOOK=/etc/init.d/S99xiaorui-ma-server

if adb -s "$SERIAL" shell "test -e '$HOOK'" \
    && ! adb -s "$SERIAL" shell "grep -q 'Start MA after Docker and the local Snapserver' '$HOOK'"; then
    echo "unexpected existing init hook: $HOOK; refusing to overwrite" >&2
    exit 4
fi

echo "== staging MA service files on $SERIAL (inert; no image pull or service start) =="
adb -s "$SERIAL" shell "mkdir -p '$REMOTE/.install' /etc/init.d"
adb -s "$SERIAL" push "$DIR/ma-server-service.sh" "$REMOTE/.install/ma-server-service.sh.new" >/dev/null
adb -s "$SERIAL" shell "chmod 755 '$REMOTE/.install/ma-server-service.sh.new' && mv '$REMOTE/.install/ma-server-service.sh.new' '$REMOTE/ma-server-service.sh'"

if adb -s "$SERIAL" shell "test -e '$HOOK'"; then
    echo "managed init hook already installed: $HOOK"
else
    adb -s "$SERIAL" push "$DIR/init-S99xiaorui-ma-server" "/etc/init.d/.S99xiaorui-ma-server.new" >/dev/null
    adb -s "$SERIAL" shell "chmod 755 '/etc/init.d/.S99xiaorui-ma-server.new' && mv '/etc/init.d/.S99xiaorui-ma-server.new' '$HOOK'"
fi

# Preserve the operator's existing image, data-directory, and Docker settings.
if adb -s "$SERIAL" shell "test -e '$REMOTE/ma-server.env'"; then
    echo "preserving existing config: $REMOTE/ma-server.env"
else
    adb -s "$SERIAL" push "$DIR/ma-server.env.example" "$REMOTE/.install/ma-server.env.example.new" >/dev/null
    adb -s "$SERIAL" shell "chmod 600 '$REMOTE/.install/ma-server.env.example.new' && mv '$REMOTE/.install/ma-server.env.example.new' '$REMOTE/ma-server.env'"
fi

adb -s "$SERIAL" shell "test -x '$REMOTE/ma-server-service.sh'" || {
    echo "installed service script is not executable" >&2
    exit 5
}
adb -s "$SERIAL" shell "test -x '$HOOK'" || {
    echo "installed init hook is not executable" >&2
    exit 5
}
adb -s "$SERIAL" shell "test -r '$REMOTE/ma-server.env'" || {
    echo "MA config is missing or unreadable" >&2
    exit 5
}
echo "staged without starting MA. When Docker is ready: $REMOTE/ma-server-service.sh status"
