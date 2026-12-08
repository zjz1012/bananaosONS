#!/bin/sh
# Ports 入口。把整个 bananaosONS 目录和这个脚本一起放进 /data/roms/ports/。
HERE="$(CDPATH= cd "$(dirname "$0")" && pwd)"
exec "$HERE/bananaosONS/launch.sh" "$@"
