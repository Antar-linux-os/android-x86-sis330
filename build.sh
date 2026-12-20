#!/usr/bin/env bash
#
# Build the SiS 330 / Pentium 4 repack of Android-x86 8.1-r6 (32-bit).
#
# It does not build Android. It takes the official ISO, unpacks it, changes a
# short list of things (see README), and repacks a bootable hybrid ISO.
#
# No root needed: the ext4 system image is edited with debugfs, not mounted.
#
# Needs: 7z, squashfs-tools, xorriso, e2fsprogs, python3, curl.
#
set -euo pipefail

BASE_ISO="${BASE_ISO:-android-x86-8.1-r6.iso}"
BASE_SHA256="f58aed4d1961386ef3974149c9c74af8ddbb4604a7e4f5772a5bf37d780e0eee"
# SourceForge first (it is several times faster than archive.org); archive.org
# as the fallback because it is the copy the checksum in this file was taken from.
BASE_URLS=(
  "https://downloads.sourceforge.net/project/android-x86/Release%208.1/android-x86-8.1-r6.iso"
  "https://archive.org/download/android-x86-8.1-r6/android-x86-8.1-r6.iso"
)

OUT_DIR="${OUT_DIR:-out}"
WORK="${WORK:-work}"
ISO_NAME="android-x86-8.1-r6-sis330.iso"
VOLID="ANDROIDX86_SIS330"
GROW_MB="${GROW_MB:-200}"

log() { printf '\n=== %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

for t in 7z unsquashfs mksquashfs xorriso e2fsck resize2fs debugfs sha256sum python3 curl; do
  command -v "$t" >/dev/null || die "missing tool: $t"
done

# ---------------------------------------------------------------- base image
if [ -f "$BASE_ISO" ] && echo "$BASE_SHA256  $BASE_ISO" | sha256sum -c - >/dev/null 2>&1; then
  log "base ISO already here and correct"
else
  ok=0
  for url in "${BASE_URLS[@]}"; do
    log "downloading the official ISO from $url"
    if curl -L --retry 2 --connect-timeout 20 -o "$BASE_ISO.part" "$url"; then
      if echo "$BASE_SHA256  $BASE_ISO.part" | sha256sum -c - >/dev/null 2>&1; then
        mv "$BASE_ISO.part" "$BASE_ISO"; ok=1; break
      fi
      log "that copy did not match the checksum"
    fi
    rm -f "$BASE_ISO.part"
  done
  [ "$ok" = 1 ] || die "could not download a base ISO that matches $BASE_SHA256"
fi
log "verifying the base ISO"
echo "$BASE_SHA256  $BASE_ISO" | sha256sum -c - || die "base ISO checksum mismatch"

rm -rf "$WORK" "$OUT_DIR"
mkdir -p "$WORK" "$OUT_DIR"

# ---------------------------------------------------------------- unpack
log "unpacking the ISO"
7z x -y -o"$WORK/iso" "$BASE_ISO" >/dev/null
# p7zip puts the El Torito boot images in a directory literally named [BOOT];
# quote it or the shell reads it as a character class.
rm -rf "$WORK/iso/[[]BOOT]"

log "what the ISO extraction produced"
ls -la "$WORK/iso" || true
ls -la "$WORK/iso/isolinux" 2>/dev/null || echo "no $WORK/iso/isolinux directory"
ls -la "$WORK/iso/efi/boot" 2>/dev/null || echo "no $WORK/iso/efi/boot directory"

ISOLINUX_CFG="$(find "$WORK/iso" -maxdepth 3 -name isolinux.cfg | head -1)"
[ -n "$ISOLINUX_CFG" ] || die "no isolinux.cfg anywhere in the extracted ISO - the extraction is not what this script expects"
log "boot menu file found at $ISOLINUX_CFG"

log "unpacking system.sfs"
unsquashfs -d "$WORK/sfs" "$WORK/iso/system.sfs" >/dev/null
IMG="$WORK/sfs/system.img"
[ -f "$IMG" ] || die "system.img not found inside system.sfs"

# ---------------------------------------------------------------- grow image
log "growing system.img by ${GROW_MB} MB"
e2fsck -f -y "$IMG" >/dev/null 2>&1 || true
resize2fs "$IMG" "$(($(stat -c %s "$IMG") / 1048576 + GROW_MB))M" >/dev/null
e2fsck -f -y "$IMG" >/dev/null 2>&1 || true

# ---------------------------------------------------------------- edit image
log "editing /system"
debugfs -R "cat /build.prop" "$IMG" > "$WORK/build.prop" 2>/dev/null
[ -s "$WORK/build.prop" ] || die "could not read build.prop from the image"

sed -i \
  -e 's/^ro\.product\.locale=.*/ro.product.locale=ar-EG/' \
  -e 's/^ro\.setupwizard\.mode=.*/ro.setupwizard.mode=DISABLED/' \
  "$WORK/build.prop"
add_prop() {
  grep -q "^$1=" "$WORK/build.prop" || echo "$1=$2" >> "$WORK/build.prop"
}
add_prop ro.product.locale ar-EG
add_prop ro.product.locale.language ar
add_prop ro.product.locale.region EG
add_prop persist.sys.timezone Africa/Cairo
add_prop ro.sf.lcd_density 160

{
  echo 'rm /build.prop'
  echo "write $WORK/build.prop /build.prop"
  echo 'sif /build.prop mode 0100600'
  echo 'sif /build.prop uid 0'
  echo 'sif /build.prop gid 0'
  echo "write $PWD/files/sis330-build-info.txt /etc/sis330-build-info.txt"
  echo 'sif /etc/sis330-build-info.txt mode 0100644'
  echo 'sif /etc/sis330-build-info.txt uid 0'
  echo 'sif /etc/sis330-build-info.txt gid 0'

  # Extra APKs (optional): files/apk/<name>/<name>.apk
  if compgen -G "files/apk/*/*.apk" >/dev/null; then
    for apk in files/apk/*/*.apk; do
      pkg="$(basename "$(dirname "$apk")")"
      echo "mkdir /app/$pkg"
      echo "write $PWD/$apk /app/$pkg/$pkg.apk"
      echo "sif /app/$pkg mode 040755"
      echo "sif /app/$pkg uid 0"
      echo "sif /app/$pkg gid 0"
      echo "sif /app/$pkg/$pkg.apk mode 0100644"
      echo "sif /app/$pkg/$pkg.apk uid 0"
      echo "sif /app/$pkg/$pkg.apk gid 0"
    done
  fi
} > "$WORK/debugfs.cmds"

debugfs -w -f "$WORK/debugfs.cmds" "$IMG" > "$WORK/debugfs.log" 2>&1 || die "debugfs failed, see work/debugfs.log"
grep -qi 'error' "$WORK/debugfs.log" && die "debugfs reported a problem, see work/debugfs.log"

# the edits have to be in the image, not just in the log
debugfs -R "cat /build.prop" "$IMG" 2>/dev/null | grep -q '^ro.product.locale=ar-EG$' \
  || die "build.prop edit did not land"
debugfs -R "cat /etc/sis330-build-info.txt" "$IMG" 2>/dev/null | grep -q 'SiS 330' \
  || die "build-info file did not land"
e2fsck -f -y "$IMG" >/dev/null 2>&1 || true

# ---------------------------------------------------------------- trimming
# Apps with no hardware to talk to on this machine, or no job here at all.
# Everything else - Settings, SystemUI, the Play Store, Chrome, the keyboard,
# the gallery, the terminal - stays. See README "What was removed".
log "removing apps that have nothing to do on this machine"
REMOVE="
app/BasicDreams
app/BuiltInPrintService
app/Camera2
app/EasterEgg
app/Email
app/GooglePrintRecommendationService
app/LiveWallpapersPicker
app/PrintSpooler
app/RSSReader
priv-app/TSCalibration2
app/WallpaperBackup
app/Development
app/BasicSmsReceiver
priv-app/AnalyticsService
priv-app/BlockedNumberProvider
priv-app/CallLogBackup
priv-app/CarrierConfig
priv-app/CarrierDefaultApp
priv-app/CellBroadcastReceiver
priv-app/Dialer
priv-app/EmergencyInfo
priv-app/GoogleBackupTransport
priv-app/GoogleFeedback
priv-app/GoogleOneTimeInitializer
priv-app/GooglePartnerSetup
priv-app/MmsService
priv-app/StatementService
priv-app/TeleService
priv-app/Velvet
"
REMOVED_MB=0
for rel in $REMOVE; do
  [ -e "$WORK/sfs/$rel" ] || continue
  kb=$(du -sk "$WORK/sfs/$rel" | cut -f1)
  REMOVED_MB=$(( REMOVED_MB + kb / 1024 ))
  rm -rf "$WORK/sfs/$rel"
done
echo "removed apps, about ${REMOVED_MB} MB of system.img"

# The stock phone launcher goes too, so Android has exactly one home app and
# opens on Taskbar's taskbar and start menu instead of a phone-style grid.
log "making Taskbar the home app"
rm -rf "$WORK/sfs/priv-app/Launcher3"

# ---------------------------------------------------------------- desktop defaults
# These are Android settings, not image files: they live in the settings database,
# which is created at first boot. So the image carries a small script that the
# system runs once boot completes.
log "adding the desktop defaults to /etc/init.sh"
python3 - "$WORK/sfs/etc/init.sh" <<'PY2'
import sys
p = sys.argv[1]
s = open(p).read()
block = """
	# --- SiS 330 / Pentium 4 desktop defaults -------------------------------
	# Animations off: on one 3 GHz core with software rendering, window
	# animations cost more than they are worth. These are organisation and
	# feel, not speed: the animation scale does not make the machine faster,
	# it removes the waiting that makes it feel slow.
	settings put global window_animation_scale 0
	settings put global transition_animation_scale 0
	settings put global animator_duration_scale 0
	# No accelerometer on this machine: rotation is locked to landscape.
	settings put system accelerometer_rotation 0
	settings put system user_rotation 0
	# Quick Settings without airplane mode and without the battery tile
	# (battery saver is inside it). There is no modem and no battery in a
	# desktop, so both were only ever in the way.
	settings put secure sysui_qs_tiles "wifi,bt,dnd,flashlight,rotation,location"
	# Taskbar is the only home app in this image; name it anyway so a data
	# partition that already chose something else is corrected on boot.
	pm set-home-activity com.farmerbb.taskbar/com.farmerbb.taskbar.activity.HomeActivity
	# ----------------------------------------------------------------------
"""
marker = "function do_bootcomplete()\n{\n"
if marker not in s:
    raise SystemExit('init.sh: do_bootcomplete not found')
s = s.replace(marker, marker + block, 1)
open(p, 'w').write(s)
print('desktop defaults added to do_bootcomplete')
PY2

# ---------------------------------------------------------------- system.sfs
log "repacking system.sfs"
mksquashfs "$WORK/sfs" "$WORK/iso/system.sfs" \
  -comp gzip -b 131072 -noappend -no-progress -processors 2 >/dev/null
unsquashfs -l "$WORK/iso/system.sfs" >/dev/null || die "repacked system.sfs is unreadable"

# ---------------------------------------------------------------- boot config
log "installing the boot menu"
cp -v files/isolinux.cfg "$ISOLINUX_CFG"

# EFI: put the VESA entry first so it is what GRUB boots by default.
EFI_CFG="$(find "$WORK/iso" -maxdepth 4 -name android.cfg | head -1)"
if [ -n "$EFI_CFG" ]; then
  log "installing the EFI boot menu in $EFI_CFG"
  python3 - "$EFI_CFG" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = 'add_entry "$live" quiet\n'
new = ('add_entry "$live - VESA, software rendering" nomodeset vga=792 DPI=160 '
       'SETUPWIZARD=0 quiet\n' + old)
if old not in s:
    print('EFI config: expected entry line not found, leaving it alone')
else:
    open(p, 'w').write(s.replace(old, new, 1))
    print('EFI config: VESA entry added first')
PY
else
  log "no EFI boot config in the image - skipping the EFI menu"
fi

# ---------------------------------------------------------------- repack ISO
# isohdpfx.bin moved around between distro releases (isolinux, syslinux-common,
# syslinux-utils); look for it instead of guessing, and do not let a failed
# lookup kill the script through set -e.
if [ -z "${ISOHDPFX:-}" ]; then
  ISOHDPFX="$(find /usr/lib /usr/share -name isohdpfx.bin 2>/dev/null | head -1 || true)"
fi
[ -n "${ISOHDPFX:-}" ] || die "isohdpfx.bin not found - install syslinux-common (or isolinux)"
log "isohdpfx.bin: $ISOHDPFX"

log "building the ISO"
xorriso -as mkisofs \
  -o "$OUT_DIR/$ISO_NAME" \
  -V "$VOLID" \
  -A "Android-x86 8.1-r6 repack for SiS 330 / Pentium 4" \
  -J -joliet-long -R -l -D \
  -b isolinux/isolinux.bin -c isolinux/boot.cat \
  -no-emul-boot -boot-load-size 4 -boot-info-table \
  -isohybrid-mbr "$ISOHDPFX" \
  -eltorito-alt-boot -e boot/grub/efi.img -no-emul-boot \
  -isohybrid-gpt-basdat \
  "$WORK/iso" 2>&1 | tail -5

cd "$OUT_DIR"
sha256sum "$ISO_NAME" > "$ISO_NAME.sha256"
{
  echo "file: $ISO_NAME"
  echo "bytes: $(stat -c %s "$ISO_NAME")"
  echo "sha256: $(cut -d' ' -f1 "$ISO_NAME.sha256")"
  echo "base ISO: $BASE_ISO ($BASE_SHA256)"
} | tee build-info.txt
