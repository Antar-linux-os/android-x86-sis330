#!/usr/bin/env bash
#
# Boot the built ISO in QEMU configured to look like the target machine:
# a single-core Pentium 4 Prescott (SSE3, no SSSE3), 768 MB RAM, a plain VGA
# adapter with no 3D.
#
# It boots a debug copy of the ISO - same boot path, but with a serial console
# and without 'quiet' - so that a freeze leaves its last kernel line behind in
# serial.log, and takes a screenshot every INTERVAL seconds so the moment the
# launcher appears can be timed instead of guessed.
#
# usage: scripts/test-vm.sh out/<iso> [outdir]
#
set -euo pipefail

ISO="${1:?usage: test-vm.sh <iso> [outdir]}"
OUT="${2:-vm}"
SAMPLES="${SAMPLES:-80}"
INTERVAL="${INTERVAL:-15}"

mkdir -p "$OUT"

# ---------------------------------------------------------------- debug copy
echo "=== preparing a debug copy of the ISO (serial console, no quiet)"
DBG="$OUT/debug"
rm -rf "$DBG"
mkdir -p "$DBG"
7z x -y -o"$DBG/tree" "$ISO" >/dev/null
rm -rf "$DBG/tree/[BOOT]"

python3 - "$DBG/tree/isolinux/isolinux.cfg" <<'PY'
import re, sys
p = sys.argv[1]
s = open(p).read()
s = s.replace(' quiet ', ' ').replace(' quiet\n', '\n')
s = re.sub(r'^(\s*append .*)$',
           lambda m: m.group(1) + ' console=ttyS0,115200',
           s, flags=re.M)
open(p, 'w').write(s)
print('boot entries now log to ttyS0')
PY

ISOHDPFX="$(ls /usr/lib/ISOLINUX/isohdpfx.bin /usr/lib/syslinux/mbr/isohdpfx.bin /usr/lib/syslinux/modules/bios/isohdpfx.bin 2>/dev/null | head -1)"
[ -n "$ISOHDPFX" ] || { echo "isohdpfx.bin not found"; exit 1; }

xorriso -as mkisofs \
	-o "$DBG/test.iso" -V TESTONLY \
	-J -joliet-long -R -l -D \
	-b isolinux/isolinux.bin -c isolinux/boot.cat \
	-no-emul-boot -boot-load-size 4 -boot-info-table \
	-isohybrid-mbr "$ISOHDPFX" \
	-eltorito-alt-boot -e boot/grub/efi.img -no-emul-boot \
	-isohybrid-gpt-basdat \
	"$DBG/tree" >/dev/null 2>&1

# ---------------------------------------------------------------- boot
echo "=== booting $DBG/test.iso"
rm -f /tmp/mon.sock
START=$(date +%s)

qemu-system-i386 \
	-m 768 -cpu Prescott -smp 1 \
	-cdrom "$DBG/test.iso" -boot d -vga std \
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
	shot=$(printf '%s/shot-%03d.ppm' "$OUT" "$i")
	mon "screendump $shot"
	if [ -f "$shot" ]; then
		now=$(( $(date +%s) - START ))
		sum=$(md5sum "$shot" | cut -d' ' -f1)
		if [ "$sum" = "$prev" ]; then stable=$((stable + 1)); else stable=0; fi
		prev="$sum"
		echo "t=+${now}s sample $i $sum stable=$stable"
		if [ "$stable" -ge 8 ] && [ "$i" -ge 12 ]; then
			echo "screen unchanged for 8 samples; stopping at +${now}s"
			break
		fi
	fi
done

mon "quit"
sleep 2
kill "$QPID" 2>/dev/null || true
echo "=== total test time: $(( $(date +%s) - START ))s"

# ---------------------------------------------------------------- evidence
if command -v convert >/dev/null; then
	for f in "$OUT"/*.ppm; do [ -e "$f" ] && convert "$f" "${f%.ppm}.png"; done
fi

echo "=== emulated CPU as the guest sees it"
grep -i -m3 -E 'bogomips|Calibrating delay|smpboot: CPU0' "$OUT/serial.log" || echo "(no BogoMIPS line in serial.log)"

echo "=== last kernel lines"
tail -15 "$OUT/serial.log" 2>/dev/null || echo "(serial.log is empty - the kernel never reached the console)"
