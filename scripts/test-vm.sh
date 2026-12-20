#!/usr/bin/env bash
#
# Boot the built ISO in QEMU configured to look like the target machine:
# a single-core Pentium 4 Prescott (SSE3, no SSSE3), 768 MB RAM, a plain
# VGA adapter with no 3D. Screenshots are taken from the QEMU monitor so the
# result can be looked at rather than assumed.
#
# usage: scripts/test-vm.sh out/<iso> [outdir]
#
set -euo pipefail

ISO="${1:?usage: test-vm.sh <iso> [outdir]}"
OUT="${2:-vm}"
SAMPLES="${SAMPLES:-40}"
INTERVAL="${INTERVAL:-30}"

mkdir -p "$OUT"
rm -f /tmp/mon.sock

qemu-system-i386 \
	-m 768 -cpu Prescott -smp 1 \
	-cdrom "$ISO" -boot d -vga std \
	-display none -no-reboot \
	-monitor unix:/tmp/mon.sock,server,nowait \
	-serial file:"$OUT/serial.log" \
	>"$OUT/qemu.log" 2>&1 &
QPID=$!
trap 'kill "$QPID" 2>/dev/null || true' EXIT

mon() { printf '%s\n' "$1" | socat - UNIX-CONNECT:/tmp/mon.sock >/dev/null 2>&1 || true; }

for _ in $(seq 1 20); do [ -S /tmp/mon.sock ] && break; sleep 1; done

prev=""
stable=0
for i in $(seq 1 "$SAMPLES"); do
	sleep "$INTERVAL"
	shot=$(printf '%s/shot-%02d.ppm' "$OUT" "$i")
	mon "screendump $shot"
	if [ -f "$shot" ]; then
		sum=$(md5sum "$shot" | cut -d' ' -f1)
		if [ "$sum" = "$prev" ]; then stable=$((stable + 1)); else stable=0; fi
		prev="$sum"
		echo "sample $i: $sum stable=$stable"
		if [ "$stable" -ge 4 ] && [ "$i" -ge 14 ]; then
			echo "screen has been unchanged for 4 samples; stopping"
			break
		fi
	fi
done

mon "quit"
sleep 2
kill "$QPID" 2>/dev/null || true

# PNG copies for the artifact and the write-up
if command -v convert >/dev/null; then
	for f in "$OUT"/*.ppm; do [ -e "$f" ] && convert "$f" "${f%.ppm}.png"; done
fi

echo "--- last screenshot:"
ls -1 "$OUT"/*.png 2>/dev/null | tail -1 || ls -1 "$OUT"/*.ppm 2>/dev/null | tail -1
