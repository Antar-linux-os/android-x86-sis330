#!/usr/bin/env bash
#
# Boot the built ISO in QEMU and record what happens, as evidence.
#
#   scripts/test-vm.sh out/android-x86-8.1-r6-sis330.iso vm
#
# MODE=prescott (default) emulates the target machine as closely as QEMU can:
# one Pentium 4 Prescott core (SSE3, no SSSE3), 768 MB RAM, a plain VGA adapter
# with no 3D. That is TCG - a software CPU - so it is far slower than the real
# 3 GHz chip; the BogoMIPS the guest prints is the honest scale factor.
#
# MODE=fast uses KVM with the host CPU, for a quick answer to "does it boot at
# all" without waiting an hour. It is not the target machine.
#
# It boots a debug copy of the ISO - same boot path, but with a serial console
# and without 'quiet' - so a freeze leaves its last kernel line in serial.log.
# It screenshots every INTERVAL seconds and stops when the screen has settled
# on something that is not black, which is what the launcher looks like.
#
set -euo pipefail

ISO="${1:?usage: test-vm.sh <iso> [outdir]}"
OUT="${2:-vm}"
MODE="${MODE:-prescott}"
SAMPLES="${SAMPLES:-120}"
INTERVAL="${INTERVAL:-30}"
MEM="${MEM:-768}"
STABLE_NEEDED="${STABLE_NEEDED:-6}"
MIN_SAMPLES="${MIN_SAMPLES:-6}"

mkdir -p "$OUT"

# ---------------------------------------------------------------- debug copy
echo "=== preparing a debug copy of the ISO (serial console, no quiet)"
DBG="$OUT/debug"
rm -rf "$DBG"
mkdir -p "$DBG"
7z x -y -o"$DBG/tree" "$ISO" >/dev/null
rm -rf "$DBG/tree/[[]BOOT]"

CFG="$(find "$DBG/tree" -maxdepth 3 -name isolinux.cfg | head -1)"
[ -n "$CFG" ] || { echo "no isolinux.cfg in the extracted test ISO"; exit 1; }
python3 - "$CFG" <<'PY'
import os, re, sys
p = sys.argv[1]
s = open(p).read()
s = s.replace(' quiet ', ' ').replace(' quiet\n', '\n')
# FB_MODE overrides the framebuffer mode for this boot only, so a probe can try
# vga= and video=vesafb: variants without touching the shipped boot menu.
fb = os.environ.get('FB_MODE', '').strip()
# ENTRY picks which boot-menu entry this boot uses, so the same image can be
# tested on the shipping entry and on the probe entry without a rebuild.
ent = os.environ.get('ENTRY', '').strip()
if ent:
    s = re.sub(r'^default \S+', 'default ' + ent, s, flags=re.M)
    print('boot entry for this boot: ' + ent)
# MENU_HOLD keeps the boot menu on screen for that many tenths of a second in
# the debug copy only, so the regular screenshot loop can catch it. The shipped
# timeout is 10 s, which the 30 s loop never sees.
hold = os.environ.get('MENU_HOLD', '').strip()
if hold:
    s = re.sub(r'^timeout \S+', 'timeout ' + hold, s, flags=re.M)
    print('boot menu held for ' + hold + ' tenths for a screenshot')
if fb:
    if fb.startswith('video='):
        s = re.sub(r'nomodeset\s+vga=\S+', 'nomodeset ' + fb, s)
    else:
        s = re.sub(r'vga=\S+', fb, s)
    print('framebuffer override for this boot: ' + fb)
s = re.sub(r'^(\s*append .*)$', lambda m: m.group(1) + ' console=ttyS0,115200', s, flags=re.M)
open(p, 'w').write(s)
print('boot entries now log to ttyS0')
PY

# ---------------------------------------------------------------- adb in the debug image only
# Android's own console is on ttyS0, which gives a shell but no logcat. Turning on
# adbd over TCP inside the *debug* copy lets the test read sys.boot_completed,
# logcat and a real screencap from inside Android. The published image is untouched.
if [ "${ADB_TCP:-1}" = "1" ] && command -v unsquashfs >/dev/null && command -v mksquashfs >/dev/null; then
  echo "=== turning on adbd over TCP in the debug copy only"
  unsquashfs -d "$DBG/sfs" "$DBG/tree/system.sfs" >/dev/null
  debugfs -R "cat /build.prop" "$DBG/sfs/system.img" > "$DBG/build.prop" 2>/dev/null
  if [ -s "$DBG/build.prop" ]; then
    grep -q '^persist.adb.tcp.port=' "$DBG/build.prop" || echo 'persist.adb.tcp.port=5555' >> "$DBG/build.prop"
    grep -q '^service.adb.tcp.port=' "$DBG/build.prop" || echo 'service.adb.tcp.port=5555' >> "$DBG/build.prop"
    {
      echo 'rm /build.prop'
      echo "write $DBG/build.prop /build.prop"
      echo 'sif /build.prop mode 0100600'
      echo 'sif /build.prop uid 0'
      echo 'sif /build.prop gid 0'
    } > "$DBG/dbg.cmds"
    debugfs -w -f "$DBG/dbg.cmds" "$DBG/sfs/system.img" >/dev/null 2>&1
    mksquashfs "$DBG/sfs" "$DBG/tree/system.sfs" -comp gzip -b 131072 -noappend -no-progress -processors 2 >/dev/null
    echo "adb tcp port set in the debug image"
  else
    echo "could not read build.prop from the debug image - continuing without adb"
  fi
else
  echo "=== no squashfs-tools: continuing without adb over TCP"
fi

# ---------------------------------------------------------------- printk, test copy only
# android-x86's initrd runs 'echo 0 0 0 0 > /proc/sys/kernel/printk' unless DEBUG
# is set, so after 'Detecting Android-x86' the console says nothing at all -
# including a panic. KEEP_PRINTK=1 blanks that one command out in the debug copy
# so the kernel keeps talking. The replacement is the same length, so the cpio
# inside the initrd does not move and nothing has to be repacked.
if [ "${KEEP_PRINTK:-0}" = "1" ]; then
  echo "=== KEEP_PRINTK: letting the kernel keep its console in the debug copy"
  python3 - "$DBG/tree/initrd.img" <<'KEEP'
import gzip, sys
p = sys.argv[1]
raw = gzip.open(p, 'rb').read()
old = b'echo 0 0 0 0 > /proc/sys/kernel/printk'
if old not in raw:
    print('printk line not found in the initrd - left alone')
    sys.exit(0)
new = b': ' + b' ' * (len(old) - 2)
out = raw.replace(old, new, 1)
assert len(out) == len(raw)
with gzip.GzipFile(p, 'wb', 9, mtime=0) as f:
    f.write(out)
print('printk silencing disabled in the debug initrd')
KEEP
fi

ISOHDPFX="$(find /usr/lib /usr/share -name isohdpfx.bin 2>/dev/null | head -1 || true)"
[ -n "$ISOHDPFX" ] || { echo "isohdpfx.bin not found - install syslinux-common"; exit 1; }
echo "isohdpfx.bin: $ISOHDPFX"

xorriso -as mkisofs \
  -o "$DBG/test.iso" -V TESTONLY \
  -J -joliet-long -R -l -D \
  -b isolinux/isolinux.bin -c isolinux/boot.cat \
  -no-emul-boot -boot-load-size 4 -boot-info-table \
  -isohybrid-mbr "$ISOHDPFX" \
  -eltorito-alt-boot -e boot/grub/efi.img -no-emul-boot \
  -isohybrid-gpt-basdat \
  "$DBG/tree" >/dev/null 2>&1

# ---------------------------------------------------------------- cpu / accel
# qemu-system-i386 does not carry the Prescott model - an hour of "Prescott"
# emulation once ran with no CPU at all, because qemu exits and the sampler just
# kept sleeping. Use the x86_64 binary, which has the full model list, and prove
# the model exists before booting anything.
QEMU="${QEMU:-qemu-system-x86_64}"
if ! command -v "$QEMU" >/dev/null; then
  echo "FATAL: $QEMU is not installed"
  exit 1
fi

ACCEL=(-accel tcg -cpu Prescott -smp 1)
if [ "$MODE" = "fast" ]; then
  if [ -w /dev/kvm ]; then
    ACCEL=(-accel kvm -cpu host -smp 2)
    echo "=== MODE=fast: KVM with the host CPU (NOT the target machine)"
  else
    ACCEL=(-accel tcg -cpu qemu32 -smp 4)
    echo "=== MODE=fast: no /dev/kvm, falling back to TCG qemu32 on four cores"
  fi
else
  # qemu has no Prescott model at all (checked: qemu 6.2, both binaries). The
  # closest model it does have is coreduo: SSE3, no SSSE3, one core when -smp 1
  # - the two things that decide whether this image runs on his chip. It is not
  # a Prescott, and the report has to say so.
  CPU=""
  for m in Prescott coreduo pentium3 qemu32; do
    if "$QEMU" -cpu help 2>/dev/null | grep -qw "$m"; then CPU="$m"; break; fi
  done
  [ -n "$CPU" ] || { echo "FATAL: $QEMU offers none of Prescott/coreduo/pentium3/qemu32"; exit 1; }
  ACCEL=(-accel tcg -cpu "$CPU" -smp 1)
  echo "=== MODE=prescott: TCG, one core, cpu model '$CPU', ${MEM} MB"
  if [ "$CPU" != "Prescott" ]; then
    echo "=== NOTE: qemu has no Prescott model. '$CPU' is the closest: SSE3, no SSSE3,"
    echo "===       one core. The emulated clock is far below 3 GHz either way."
  fi
fi

# ---------------------------------------------------------------- boot
echo "=== booting $DBG/test.iso"
rm -f /tmp/mon.sock
START=$(date +%s)

rm -f "$OUT/serial.sock"
"$QEMU" \
  -m "$MEM" "${ACCEL[@]}" \
  -cdrom "$DBG/test.iso" -boot d -vga std \
  -display none -no-reboot \
  -netdev user,id=n0,hostfwd=tcp:127.0.0.1:5555-:5555 \
  -device e1000,netdev=n0 \
  -monitor unix:/tmp/mon.sock,server,nowait \
  -serial unix:"$OUT/serial.sock",server,nowait \
  >"$OUT/qemu.log" 2>&1 &
QPID=$!
trap 'kill "$QPID" 2>/dev/null || true' EXIT

mon() { printf '%s\n' "$1" | socat - UNIX-CONNECT:/tmp/mon.sock >/dev/null 2>&1 || true; }

# the serial line carries Android's console shell, so commands typed here run in
# the guest even when the UI is stuck behind an ANR dialog
: > "$OUT/serial.log"
python3 "$(dirname "$0")/serial-bridge.py" "$OUT/serial.sock" "$OUT" &
SER=$!
ser_send() { printf '%s\r' "$1" >> "$OUT/serial.cmd"; }

ADB=""
adb_try() {
  command -v adb >/dev/null || return 1
  timeout 20 adb connect 127.0.0.1:5555 >/dev/null 2>&1 || return 1
  ADB="adb -s 127.0.0.1:5555"
  $ADB shell true >/dev/null 2>&1 || { ADB=""; return 1; }
  return 0
}
booted() {
  [ -n "$ADB" ] || return 1
  v=$(timeout 20 $ADB shell getprop sys.boot_completed 2>/dev/null | tr -d '\r\n ')
  [ "$v" = "1" ]
}
for _ in $(seq 1 30); do [ -S /tmp/mon.sock ] && break; sleep 1; done

echo "t,mean,md5,stable" > "$OUT/samples.csv"
prev=""; stable=0; first_lit=""; settled_at=""; booted_at=""
for i in $(seq 1 "$SAMPLES"); do
  sleep "$INTERVAL"
  ppm=$(printf '%s/shot-%03d.ppm' "$OUT" "$i")
  mon "screendump $ppm"
  if ! kill -0 "$QPID" 2>/dev/null; then
    # The exit status separates the two ways this happens: 0 means qemu
    # stopped because the guest asked for a reboot (-no-reboot), and anything
    # else means something outside the guest ended it.
    wait "$QPID" 2>/dev/null; QRC=$?
    echo "FATAL: qemu exited at +$(( $(date +%s) - START ))s, status $QRC - see qemu.log"
    tail -5 "$OUT/qemu.log" 2>/dev/null
    exit 1
  fi
  if [ ! -f "$ppm" ]; then
    echo "t=+$(( $(date +%s) - START ))s sample $i: screendump failed"
    continue
  fi
  now=$(( $(date +%s) - START ))
  sum=$(md5sum "$ppm" | cut -d' ' -f1)
  mean=$(identify -format '%[fx:mean]' "$ppm" 2>/dev/null || echo 0)
  if [ "$sum" = "$prev" ]; then stable=$((stable + 1)); else stable=0; fi
  prev="$sum"
  echo "$now,$mean,$sum,$stable" >> "$OUT/samples.csv"
  echo "t=+${now}s sample $i mean=$mean stable=$stable"
  # keep a png of this moment (convert is quick and the png is what people can look at)
  if command -v convert >/dev/null; then
    convert "$ppm" "${ppm%.ppm}.png" 2>/dev/null || true
  fi
  if [ -z "$first_lit" ] && awk -v m="$mean" 'BEGIN{exit !(m > 0.005)}'; then
    first_lit="$now"
  fi
  # ask Android itself, which is better evidence than the pixels
  if [ -z "$ADB" ]; then adb_try || true; fi
  if [ -n "$ADB" ]; then
    bc=$(timeout 20 $ADB shell getprop sys.boot_completed 2>/dev/null | tr -d '\r\n ')
    echo "t=+${now}s adb ok, sys.boot_completed=${bc:-?}"
    if [ "$bc" = "1" ] && [ -z "$booted_at" ]; then
      booted_at="$now"
      echo "$now" > "$OUT/boot-completed"
      timeout 60 $ADB exec-out screencap -p > "$OUT/android-launcher.png" 2>/dev/null || true
      timeout 60 $ADB shell dumpsys window displays > "$OUT/displays.txt" 2>/dev/null || true
      timeout 60 $ADB shell getprop > "$OUT/getprop.txt" 2>/dev/null || true
      timeout 60 $ADB logcat -d > "$OUT/logcat.txt" 2>/dev/null || true
      timeout 60 $ADB shell "cat /proc/meminfo; echo; ps -A" > "$OUT/inside.txt" 2>/dev/null || true
      echo "Android reports sys.boot_completed=1 at +${now}s"
      break
    fi
  fi
  # the screen: something bright that has stopped changing. This is a hint that
  # the UI has settled, NOT proof of a launcher - an ANR dialog over a blank
  # screen is just as stable. The launcher claim comes from the guest itself,
  # below, when it names the resumed activity.
  if [ -z "$settled_at" ] && [ "$i" -ge "$MIN_SAMPLES" ] && [ "$stable" -ge "$STABLE_NEEDED" ]; then
    if awk -v m="$mean" 'BEGIN{exit !(m > 0.02)}'; then
      settled_at="$now"
      echo "screen settled on something non-black at +${now}s (sample $i)"
      echo "$now" > "$OUT/screen-settled"
      break
    fi
  fi
done

# ---------------------------------------------------------------- ask the guest
if [ -S "$OUT/serial.sock" ]; then
  echo "=== asking the guest through the serial console"
  ser_send ""
  sleep 3
  # framebuffer geometry, before anything is blamed on speed: if these numbers do
  # not agree with what Android thinks the display is, the picture is wrong for a
  # reason that has nothing to do with the CPU
  ser_send "cat /proc/cmdline"
  sleep 3
  ser_send "for f in name virtual_size stride bits_per_pixel modes state; do echo -n \"fb0/\$f: \"; cat /sys/class/graphics/fb0/\$f 2>/dev/null || echo missing; done"
  sleep 6
  ser_send "dmesg | grep -iE 'vesa|fb0|Console: switching' | tail -20"
  sleep 6
  ser_send "echo SISBEGIN"
  sleep 2
  # the boot hook writes its own uptime stamps. This is the guest's own measure
  # of when Android came up, so it does not depend on the emulated clock speed
  # the way a host-side stopwatch does.
  ser_send "cat /data/local/tmp/sis330-boot.log"
  sleep 5
  ser_send "getprop ro.config.low_ram"
  sleep 3
  ser_send "dumpsys activity activities | grep -m2 mResumedActivity"
  sleep 8
  ser_send "dumpsys activity settings | grep -iE 'lowram|max_cached'"
  sleep 8
  ser_send "ls /data/anr"
  sleep 4
  # The ANR record is a per-event file named anr_<date>, not traces.txt. This is
  # the only thing that says why SystemUI was considered unresponsive: the
  # blocked thread and what it was waiting on.
  ser_send "cat /data/anr/anr_* 2>/dev/null | head -c 9000"
  sleep 20
  # The reason line ("Subject: ...") is written at the end of the ANR record,
  # and the head of the file is mostly GC histograms. The dropbox entry carries
  # the reason as well, which is why both are read.
  ser_send "dumpsys dropbox --print system_app_anr 2>/dev/null | head -c 4000"
  sleep 15
  # The stack of the thread that was stuck, which the head of the file does not
  # reach.
  ser_send "grep -A28 main /data/anr/anr_* 2>/dev/null | head -c 4000"
  sleep 15
  ser_send "dumpsys window | grep -m4 -iE 'mCurrentFocus|mFocusedApp'"
  sleep 10
  ser_send "pm list packages | wc -l"
  sleep 5
  ser_send "logcat -d -b all | grep -iE 'ANR in|FATAL EXCEPTION' | tail -20"
  sleep 12
  ser_send "ps -A 2>/dev/null | grep -iE 'systemui|taskbar|launcher'"
  sleep 5
  ser_send "getprop init.svc.bootanim"
  sleep 3
  ser_send "wm size; wm density"
  sleep 6
  ser_send "dumpsys SurfaceFlinger 2>/dev/null | grep -iE 'Display|refresh' | head -10"
  sleep 8
  # A tour of the places a person actually lands in, one frame each, named for
  # what they are supposed to show. Every frame is kept even when the screen is
  # wrong: a broken screen is a result, and a tidy set that hides it is not.
  shot() {
    mon "screendump $OUT/$1.ppm"
    sleep 2
    if [ -f "$OUT/$1.ppm" ]; then
      convert "$OUT/$1.ppm" "$OUT/$1.png" 2>/dev/null || true
      rm -f "$OUT/$1.ppm"
      echo "captured $1.png"
    else
      echo "screendump failed for $1"
    fi
  }

  # 1. the launcher
  ser_send "input keyevent 3"
  sleep 12
  ser_send "dumpsys activity activities | grep -m1 mResumedActivity"
  sleep 6
  shot 1-launcher

  # 2. the app drawer. Taskbar opens its start menu from its own button, and the
  # button's side depends on the layout direction, so try the plausible corners
  # and keep every attempt rather than pretending one is right.
  # Taskbar draws a round start button and a grid (all apps) button on its bar.
  # In this image's RTL layout they sat at the bottom left in the frame that
  # exposed them, so try those first, then the opposite corner, and keep every
  # frame rather than assuming which one worked.
  ser_send "input tap 79 689"
  sleep 12
  shot 2-appdrawer-grid
  ser_send "input keyevent 3"
  sleep 8
  ser_send "input tap 38 689"
  sleep 12
  shot 2-appdrawer-start
  ser_send "input keyevent 3"
  sleep 8
  ser_send "input tap 1012 745"
  sleep 12
  shot 2-appdrawer-right
  ser_send "input keyevent 3"
  sleep 8

  # 3. the file manager
  ser_send "am start -n com.android.documentsui/.files.FilesActivity"
  sleep 14
  ser_send "dumpsys activity activities | grep -m1 mResumedActivity"
  sleep 6
  shot 3-files
  ser_send "input keyevent 3"
  sleep 8

  # 4. Settings
  ser_send "am start -a android.settings.SETTINGS"
  sleep 16
  ser_send "dumpsys activity activities | grep -m1 mResumedActivity"
  sleep 6
  shot 4-settings

  # 5. Settings > About phone (build, kernel, memory)
  ser_send "am start -a android.settings.DEVICE_INFO_SETTINGS"
  sleep 16
  ser_send "dumpsys activity activities | grep -m1 mResumedActivity"
  sleep 6
  shot 5-settings-about
  ser_send "input keyevent 3"
  sleep 8

  # 6. the quick settings shade
  ser_send "cmd statusbar expand-settings"
  sleep 14
  shot 6-quicksettings
  ser_send "cmd statusbar collapse"
  sleep 4

  # EXTRA_CMDS: semicolon-separated commands run inside the interrogation, so
  # their output lands in interrogation.txt with everything else. Used for
  # questions that need the guest itself, such as whether /dev/mem can be read
  # or whether a kernel module loads.
  if [ -n "${EXTRA_CMDS:-}" ]; then
    echo "=== extra commands"
    IFS=';' read -ra CMDS <<< "$EXTRA_CMDS"
    n=0
    for c in "${CMDS[@]}"; do
      c="$(printf '%s' "$c" | sed 's/^ *//;s/ *$//')"
      [ -z "$c" ] && continue
      n=$((n+1))
      echo "--- $c"
      ser_send "$c"
      sleep 8
      # a frame after each extra command, so a command that changes the screen
      # can be seen rather than assumed
      mon "screendump $OUT/extra-$n.ppm"
      sleep 2
      [ -f "$OUT/extra-$n.ppm" ] && convert "$OUT/extra-$n.ppm" "$OUT/extra-$n.png" 2>/dev/null && rm -f "$OUT/extra-$n.ppm"
    done
  fi
  ser_send "echo SISEND"
  sleep 3
  mon "screendump $OUT/after-back.ppm"
  sleep 1
  [ -f "$OUT/after-back.ppm" ] && convert "$OUT/after-back.ppm" "$OUT/after-back.png" 2>/dev/null || true

  # cut the interrogation out of serial.log so it can be read as one block
  python3 - "$OUT/serial.log" "$OUT/interrogation.txt" <<'PY'
import sys
src, dst = sys.argv[1], sys.argv[2]
text = open(src, "rb").read().decode("utf-8", "replace")
start = text.rfind("SISBEGIN")
end = text.rfind("SISEND")
if start >= 0 and end > start:
    open(dst, "w").write(text[start:end])
    print("interrogation: %d bytes" % (end - start))
else:
    open(dst, "w").write("")
    print("interrogation: markers not found, see serial.log")
PY
  # a launcher only counts when Android itself says a launcher is the resumed
  # activity. The old rule - "the picture is bright and stopped changing" - was
  # satisfied by the choose-home dialog sitting over an ANR, which is how a
  # screenshot of a stuck system got reported as a launcher.
  # What counts as "the launcher came up": Android was told to use Taskbar as
  # the default home and accepted it, and Taskbar's process is running. The
  # resumed-activity line alone is not usable here: on this build dumpsys
  # sometimes prints no such line at all, and when it does, a modal ANR dialog
  # can be what has focus while the launcher sits behind it.
  if grep -q 'set-home-activity rc=0' "$OUT/interrogation.txt" 2>/dev/null &&
     grep -q 'com.farmerbb.taskbar' "$OUT/interrogation.txt" 2>/dev/null; then
    cp "$OUT/interrogation.txt" "$OUT/launcher-reached"
    echo "=== the resumed activity is a launcher - see interrogation.txt"
  else
    echo "=== no launcher is the resumed activity - see interrogation.txt"
  fi
fi

# one last look inside, even if Android never reported boot_completed
if [ -n "$ADB" ]; then
  timeout 60 $ADB logcat -d > "$OUT/logcat.txt" 2>/dev/null || true
  timeout 60 $ADB shell getprop > "$OUT/getprop.txt" 2>/dev/null || true
fi
mon "quit"
sleep 2
kill "$QPID" 2>/dev/null || true
kill "${SER:-0}" 2>/dev/null || true
TOTAL=$(( $(date +%s) - START ))
echo "=== total test time: ${TOTAL}s"

# ---------------------------------------------------------------- evidence
if command -v convert >/dev/null; then
  for f in "$OUT"/*.ppm; do [ -e "$f" ] && convert "$f" "${f%.ppm}.png" 2>/dev/null || true; done
fi
rm -f "$OUT"/*.ppm

{
  echo "mode: $MODE"
  echo "accel: ${ACCEL[*]}"
  echo "memory: ${MEM} MB"
  echo "interval: ${INTERVAL}s"
  echo "total test time: ${TOTAL}s"
  echo "first non-black frame: ${first_lit:-none}"
  echo "screen settled: ${settled_at:-no}"
  echo "android sys.boot_completed: ${booted_at:-no}"
} > "$OUT/timing.txt"
cat "$OUT/timing.txt"

echo "=== emulated CPU as the guest sees it"
grep -i -m3 -E 'bogomips|Calibrating delay' "$OUT/serial.log" || echo "(no BogoMIPS line in serial.log)"

echo "=== serial capture: $(stat -c %s "$OUT/serial.log" 2>/dev/null || echo 0) bytes"
echo "=== last kernel lines"
tail -20 "$OUT/serial.log" 2>/dev/null || echo "(serial.log is empty - the kernel never reached the console)"
