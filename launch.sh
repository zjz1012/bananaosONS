#!/bin/sh
# Ports 启动时会关掉下屏背光。这个应用两块屏都要用，所以先把背光打开。
cd "$(dirname "$0")" || exit 1
rm -f /run/banana/panel-off
for b in /sys/class/backlight/*/bl_power; do
	[ -w "$b" ] && echo 0 > "$b"
done
if [ ! -x ./bananaosONS ]; then
	echo "缺少 bananaosONS 程序" >&2
	exit 1
fi
exec ./bananaosONS "$@"
