#!/bin/sh
# Start the test reader. Pass a novel directory, or it uses the bundled sample.
cd "$(dirname "$0")" || exit 1
if [ ! -x ./bananaosONS ]; then
	echo "还没有设备上的程序。在掌机或交叉编译环境里执行 make device" >&2
	exit 1
fi
ROOT="${1:-}"
if [ -z "$ROOT" ] || [ ! -f "$ROOT/script/main.scr" ]; then
	if [ -f /data/roms/ons/script/main.scr ]; then
		ROOT=/data/roms/ons
	else
		ROOT=./sample
	fi
fi
exec ./bananaosONS "$ROOT"
