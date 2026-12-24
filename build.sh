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

# ---------------------------------------------------------------------------
# The base image. Switching Android version is a change to this table and
# nothing else: ANDROID_VERSION=9.0 ./build.sh
#
# Everything the repack does after this block is version-independent: it finds
# isolinux.cfg and the EFI config wherever they are, reads /build.prop out of
# the system image, and adds missing properties rather than assuming they exist.
# What is NOT yet proven for 9.0 is that its system image has build.prop at the
# root and the same boot layout; run it once and look at the log before trusting
# a 9.0 image.
ANDROID_VERSION="${ANDROID_VERSION:-8.1}"
case "$ANDROID_VERSION" in
  8.1)
    BASE_ISO="android-x86-8.1-r6.iso"
    BASE_HASHER="sha256sum"
    BASE_HASH="f58aed4d1961386ef3974149c9c74af8ddbb4604a7e4f5772a5bf37d780e0eee"
    ISO_NAME="android-x86-8.1-r6-sis330.iso"
    BASE_URLS=(
      "https://downloads.sourceforge.net/project/android-x86/Release%208.1/android-x86-8.1-r6.iso"
      "https://archive.org/download/android-x86-8.1-r6/android-x86-8.1-r6.iso"
    )
    ;;
  9.0)
    # 761 MB, kernel 4.19.110. The project publishes sha1 for this release, not
    # sha256, so the check uses sha1 here.
    BASE_ISO="android-x86-9.0-r2.iso"
    BASE_HASHER="sha1sum"
    BASE_HASH="d72bbd11c1bedbe99f50da54731c6a83b41becb0"
    ISO_NAME="android-x86-9.0-r2-sis330.iso"
    BASE_URLS=(
      "https://downloads.sourceforge.net/project/android-x86/Release%209.0/android-x86-9.0-r2.iso"
      "https://archive.org/download/android-x86-9.0-r2/android-x86-9.0-r2.iso"
    )
    ;;
  *)
    printf 'ERROR: unknown ANDROID_VERSION=%s (known: 8.1, 9.0)\n' "$ANDROID_VERSION" >&2
    exit 1
    ;;
esac

# The SiS variant with SwiftShader as its only EGL driver is a separate image,
# never a change to the normal one. Mesa is what gives Radeon and Intel machines
# their GL, and removing it from a shipping image to suit one card would break
# exactly the entry that exists for those cards. This variant is only ever built
# on purpose, and its name says which it is.
if [ "${SIS330_NO_MESA:-0}" = "1" ]; then
  ISO_NAME="${ISO_NAME%.iso}-swgl.iso"
fi

OUT_DIR="${OUT_DIR:-out}"
WORK="${WORK:-work}"
VOLID="ANDROIDX86_SIS330"
GROW_MB="${GROW_MB:-200}"
# A kernel built by scripts/build-kernel.sh. Empty means the official ISO's own
# kernel, which is what every published build has used so far.
KERNEL_IMAGE="${KERNEL_IMAGE:-}"

log() { printf '\n=== %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

for t in 7z unsquashfs mksquashfs xorriso e2fsck resize2fs debugfs sha256sum sha1sum python3 curl; do
  command -v "$t" >/dev/null || die "missing tool: $t"
done

# ---------------------------------------------------------------- base image
if [ -f "$BASE_ISO" ] && echo "$BASE_HASH  $BASE_ISO" | "$BASE_HASHER" -c - >/dev/null 2>&1; then
  log "base ISO already here and correct"
else
  ok=0
  for url in "${BASE_URLS[@]}"; do
    log "downloading the official ISO from $url"
    if curl -L --retry 2 --connect-timeout 20 -o "$BASE_ISO.part" "$url"; then
      if echo "$BASE_HASH  $BASE_ISO.part" | "$BASE_HASHER" -c - >/dev/null 2>&1; then
        mv "$BASE_ISO.part" "$BASE_ISO"; ok=1; break
      fi
      log "that copy did not match the checksum"
    fi
    rm -f "$BASE_ISO.part"
  done
  [ "$ok" = 1 ] || die "could not download a base ISO that matches $BASE_HASH"
fi
log "verifying the base ISO ($BASE_HASHER)"
echo "$BASE_HASH  $BASE_ISO" | "$BASE_HASHER" -c - || die "base ISO checksum mismatch"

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

# ---------------------------------------------------------------- kernel
# Optional: replace the ISO's /kernel with a kernel built from the image's own
# tree (scripts/build-kernel.sh). /kernel is a plain bzImage that isolinux and
# GRUB load, so the swap is the file and nothing else; the initrd is not
# version-specific - it mounts system.sfs - and the modules in /lib/modules stay
# the ones the image shipped, which is why the version string is pinned there.
if [ -n "$KERNEL_IMAGE" ]; then
  [ -f "$KERNEL_IMAGE" ] || die "KERNEL_IMAGE=$KERNEL_IMAGE does not exist"
  # 0x202 in a bzImage header is "HdrS". Refuse anything else by name rather
  # than ship an ISO that cannot boot.
  [ "$(dd if="$KERNEL_IMAGE" bs=1 skip=514 count=4 status=none)" = "HdrS" ] \
    || die "KERNEL_IMAGE=$KERNEL_IMAGE is not a bzImage (no HdrS at 0x202)"
  log "replacing /kernel with $KERNEL_IMAGE ($(stat -c %s "$KERNEL_IMAGE") bytes)"
  cp "$KERNEL_IMAGE" "$WORK/iso/kernel"
  KERNEL_NOTE="rebuilt from the image's own tree, sisfb built in, sha256 $(sha256sum "$KERNEL_IMAGE" | cut -d' ' -f1)"
else
  KERNEL_NOTE="the official ISO's own kernel (vesafb only, no sisfb)"
fi
log "kernel: $KERNEL_NOTE"

log "unpacking system.sfs"
unsquashfs -d "$WORK/sfs" "$WORK/iso/system.sfs" >/dev/null
IMG="$WORK/sfs/system.img"
[ -f "$IMG" ] || die "system.img not found inside system.sfs"

# ---------------------------------------------------------------- grow image
log "growing system.img by ${GROW_MB} MB"
# Diagnostic only: remove mesa's GLES driver so SwiftShader is the only EGL
# driver in the image. With mesa present, libEGL loads it, mesa asks gralloc for
# a DRM fd this machine cannot have, eglInitialize fails and SurfaceFlinger
# aborts - which tells us nothing about whether the module itself is sound.
# Removing mesa answers exactly that question and nothing else, and this option
# is not for anything that ships.
if [ "${SIS330_NO_MESA:-0}" = "1" ]; then
  removed=0
  for p in /system/vendor/lib/egl/libGLES_mesa.so /vendor/lib/egl/libGLES_mesa.so; do
    if debugfs -R "stat $p" "$IMG" 2>/dev/null | grep -q 'Inode:'; then
      debugfs -w -R "rm $p" "$IMG" >/dev/null 2>&1 || true
      if debugfs -R "stat $p" "$IMG" 2>/dev/null | grep -q 'Inode:'; then
        die "SIS330_NO_MESA: could not remove $p"
      fi
      log "removed $p (SwiftShader is now the only EGL driver)"
      removed=1
    fi
  done
  [ "$removed" = "1" ] || die "SIS330_NO_MESA=1 but no libGLES_mesa.so was found in the image"
fi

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

# Low-RAM mode. 768 MB with software rendering is the case AOSP's low-RAM
# device mode exists for: the activity manager trims and kills background apps
# much sooner, which is what keeps a single-core machine answering. It changes
# framework behaviour, so it is listed in the README as a deliberate choice.
add_prop ro.config.low_ram true
# Driver test image only. libhardware asks ro.hardware.<class> first, before it
# ever looks at ro.hardware, so this selects gralloc.sis330.so for gralloc and
# for nothing else. ro.hardware itself is never touched: audio, sensors and the
# rest keep resolving exactly as they do today.
if [ "${WITH_DRIVER:-0}" = "1" ]; then
  # The module ships in the test image but is NOT selected. Selecting it with
  # ro.hardware.gralloc=sis330 makes SurfaceFlinger load it, and in this image
  # that ends the boot: libEGL loads mesa, mesa asks gralloc for a DRM fd
  # through perform(0x40000002), gets none because there is no /dev/dri, fails
  # eglInitialize, and SurfaceFlinger aborts in RenderEngine::chooseEglConfig
  # with "no suitable EGLConfig found, giving up". Naming ro.hardware.egl
  # swiftshader instead did not bring it back either. Both were measured, not
  # assumed; the runs are in the driver workflow history.
  #
  # So the image stays exactly as stock for graphics and the module is only
  # present, which is what makes it safe to hand over. Re-enable selection with
  # SIS330_SELECT=1 once the EGL question is settled - and not before.
  if [ "${SIS330_SELECT:-0}" = "1" ]; then
    add_prop ro.hardware.gralloc sis330
    # Named alongside it: libEGL otherwise picks mesa, whose EGL wants a DRM fd
    # this machine does not have. Naming swiftshader did not on its own bring
    # the boot back, so this is the state under diagnosis, not a fix.
    add_prop ro.hardware.egl swiftshader
  fi
fi

# ---------------------------------------------------------------- boot hook
# Android-x86 runs '/etc/init.sh bootcomplete' once Android is up. That is the
# only place settings can be applied on the live image: /data is a tmpfs, so the
# settings database starts empty on every boot and anything set by hand is gone
# at the next one.
log "patching /etc/init.sh with the boot hook"
debugfs -R "cat /etc/init.sh" "$IMG" > "$WORK/init.sh" 2>/dev/null
[ -s "$WORK/init.sh" ] || die "could not read /etc/init.sh from the image"
python3 - "$WORK/init.sh" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()

hook = '''
# --- SiS 330 repack -------------------------------------------------------
# Called from do_bootcomplete(), i.e. once Android is up. Everything written
# here lands in /data, which on the live image is a tmpfs, so it has to be done
# again on every boot. The log file is the evidence that it ran and what the
# settings actually read back as.
function sis330_boot_complete()
{
	log=/data/local/tmp/sis330-boot.log
	mkdir -p /data/local/tmp
	{
		echo "--- sis330 settings, uptime $(cat /proc/uptime)"
		settings put global window_animation_scale 0
		settings put global transition_animation_scale 0
		settings put global animator_duration_scale 0
		settings put global activity_manager_constants max_cached_processes=4
		settings put secure sysui_qs_tiles "wifi,cell,bt,dnd,flashlight,rotation"
		settings put system accelerometer_rotation 0
		settings put system user_rotation 0
		cmd package set-home-activity com.farmerbb.taskbar.androidx86/com.farmerbb.taskbar.activity.HomeActivity
		echo "set-home-activity rc=$?"
		cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.HOME
		# The home activity is started before boot completes, so on a live image
		# the resolver is already on screen by the time the default is set, and
		# setting it does not dismiss what is already shown. Asking for HOME
		# again now resolves to Taskbar and takes the screen.
		am start -a android.intent.action.MAIN -c android.intent.category.HOME
		echo "am start rc=$?"
		input keyevent 3
		# A single-core machine this slow can leave SystemUI looking unresponsive
		# for a moment after boot. The dialog takes focus and eats input, so the
		# desktop is unreachable until somebody taps "wait". Suppress the dialog
		# (the event is still recorded in logcat and in the dropbox) and, for the
		# boot where the setting is read too late to matter, dismiss one if it
		# appears. The watcher is best effort: if init reaps it, nothing is lost.
		settings put global hide_error_dialogs 1
		# The one service Android times out on at boot is SystemUI's keyguard.
		# This machine has no lock screen and never will, so it is turned off
		# rather than left to time out and raise the dialog again and again.
		settings put secure lockscreen.disabled 1
		# Disabling the keyguard service was tried and did not remove the
		# timeout, it only moved it to SystemUIService, so it is not done here.
		(
			for i in $(seq 1 30); do
				sleep 20
				if dumpsys window 2>/dev/null | grep -q "Application Not Responding"; then
					echo "dismissed an ANR dialog at uptime $(cat /proc/uptime)" >> $log
					input keyevent 4
				fi
			done
		) >/dev/null 2>&1 &
		echo "--- readback"
		settings get global window_animation_scale
		settings get global transition_animation_scale
		settings get global animator_duration_scale
		settings get global activity_manager_constants
		settings get secure sysui_qs_tiles
		settings get system accelerometer_rotation
		echo "--- done, uptime $(cat /proc/uptime)"
	} >> $log 2>&1
}

# --- probe image only -----------------------------------------------------
# Runs the 2D probe that ships in test images, and returns immediately in a
# published one because the binary is not there. It stages the module and the
# binary in /data/local/tmp, runs the probe, and then puts the report where a
# person can photograph it.
#
# The probe entry carries nomodeset and vga=791 like the shipping entry, and
# that is deliberate: a boot with neither gets no framebuffer at all, Android
# never finishes starting and the boot-complete hook never runs. Measured: such
# a boot has the guest ask for a reboot at about 346 s.
function sis330_probe()
{
	[ -x /etc/sis2d-probe ] || return 0
	log=/data/local/tmp/sis330-probe.log
	mkdir -p /data/local/tmp
	cp /etc/sis330mm.ko /data/local/tmp/sis330mm.ko 2>/dev/null
	cp /etc/sis2d-probe /data/local/tmp/sis2d 2>/dev/null
	chmod 755 /data/local/tmp/sis2d
	{
		echo "=== sis330 probe, uptime $(cat /proc/uptime)"
		# sisfb is deliberately not loaded. The probe reaches the card through
		# /dev/mem and fb0 and only falls back to /dev/sis330, so it does not
		# need sisfb - and sisfb would take the framebuffer the probe draws its
		# report on.
		#
		# The mmap helper is the fallback path: two windows, BAR1 at 0 and VRAM
		# at 0x10000000, without claiming the memory region. Non-fatal.
		insmod /data/local/tmp/sis330mm.ko
		echo "sis330mm rc=$?"
		# The probe draws on /dev/fb0. Measured: that node is not always there,
		# so make it rather than let the probe give up on a missing file.
		if [ ! -e /dev/fb0 ]; then
			mknod /dev/fb0 c 29 0 && chmod 666 /dev/fb0
			echo "made /dev/fb0 rc=$?"
		fi
		ls -l /dev/fb0
		if [ ! -e /dev/sis330 ]; then
			minor=$(cat /sys/class/misc/sis330/dev 2>/dev/null | cut -d: -f2)
			[ -n "$minor" ] && mknod /dev/sis330 c 10 $minor && chmod 666 /dev/sis330
		fi
		ls -l /dev/sis330
		echo "--- dmesg"
		dmesg | tail -25
		echo "--- sis2d"
		/data/local/tmp/sis2d
		echo "sis2d rc=$?"
		echo "=== end, uptime $(cat /proc/uptime)"
	} >> $log 2>&1
	# The probe draws its own report straight to the framebuffer and prints
	# "photo this screen" once it has, so nothing has to be shown afterwards.
	# Android is stopped only after that, to keep the frame from being repainted.
	# If the probe drew nothing - no card found, which is every run in the
	# emulator - the same binary draws the log instead, and the browser is only
	# the last resort.
	if grep -q 'photo this screen' $log; then
		# Measured: stopping SurfaceFlinger leaves the last frame on the display
		# instead of clearing it. Stopping it before the probe was tried and broke
		# the boot, so it happens here and only here.
		stop surfaceflinger
		echo "report: drawn by the probe, Android stopped so the frame stays" >> $log
	else
		# No card, so the probe drew nothing. The same binary can draw a text
		# file: no card, no /dev/mem, no console and no app involved. Redrawing
		# every second for half a minute beats anything repainting underneath.
		echo "report: no card, drawing the log instead" >> $log
		/data/local/tmp/sis2d --draw $log --secs 30 >> $log 2>&1
		draw_rc=$?
		echo "report: draw rc=$draw_rc" >> $log
		if [ "$draw_rc" = "0" ]; then
			stop surfaceflinger
			echo "report: Android stopped so the drawn frame stays" >> $log
		else
			echo "report: the draw failed too, the browser view shows the same text" >> $log
			# There is no python in this image, so the page is built with the
			# shell. The log is plain text with no markup characters in it.
			#
			# Where it goes matters: a page under /data/local/tmp cannot be read
			# by an app (that directory is shell-only), and measured, the viewer
			# opened a blank page for exactly that reason. External storage is
			# readable by apps, so the page goes there when it exists.
			page=/storage/emulated/0/sis330-report.html
			[ -d /storage/emulated/0 ] || page=/data/local/tmp/sis330-report.html
			{
				echo '<html><body style=background:#000;color:#0f0>'
				echo '<pre style=font-size:22px>'
				cat $log
				echo '</pre></body></html>'
			} > $page 2>>$log
			chmod 644 $page 2>>$log
			echo "report: page at $page" >> $log
			# The viewer asks for storage permission the first time it opens a
			# file, and a dialog over the report is no better than a blank page.
			pm grant com.android.htmlviewer android.permission.READ_EXTERNAL_STORAGE >> $log 2>&1
			echo "report: grant rc=$?" >> $log
			am start -a android.intent.action.VIEW -d file://$page -t text/html >> $log 2>&1
			echo "report: browser view rc=$?" >> $log
		fi
	fi
}

'''

anchor = '\nPATH=/sbin:/system/bin:/system/xbin\n'
call = '\tpost_bootcomplete\n}'
if 'sis330_boot_complete' in s:
    print('init.sh already patched')
elif anchor not in s:
    print('init.sh: PATH anchor not found - NOT patched')
    sys.exit(1)
elif call not in s:
    print('init.sh: post_bootcomplete anchor not found - NOT patched')
    sys.exit(1)
else:
    s = s.replace(anchor, hook + anchor, 1)
    s = s.replace(call, '\tsis330_boot_complete\n\tsis330_probe\n\tpost_bootcomplete\n}', 1)
    open(p, 'w').write(s)
    print('init.sh patched')
PY
grep -q 'sis330_boot_complete' "$WORK/init.sh" || die "the init.sh hook did not get written"

# ---------------------------------------------------------------- trim
# The Google account layer goes because the owner of this build asked for it -
# he sideloads APKs. Nothing else is touched, and in particular these stay:
# Launcher3 (kept on purpose: the owner reversed on removing it, so the boot
# hook asks for Taskbar as default home instead - see /etc/init.sh),
# GooglePackageInstaller (the package installer, needed to sideload),
# WebViewGoogle (the only WebView provider in the image), FusedLocation and
# ProxyHandler (com.android.location.fused and com.android.proxyhandler, both
# AOSP), and the Google builds of ExtServices/ExtShared, which are platform
# components rather than account services.
log "removing the Google account layer"
python3 - "$IMG" "$WORK/remove.cmds" <<'PY'
import subprocess, sys
img, cmdfile = sys.argv[1], sys.argv[2]
targets = [
    "/priv-app/GmsCore",
    "/priv-app/GoogleServicesFramework",
    "/priv-app/GoogleLoginService",
    "/priv-app/GoogleOneTimeInitializer",
    "/priv-app/GoogleBackupTransport",
    "/priv-app/GoogleFeedback",
    "/priv-app/GooglePartnerSetup",
    "/priv-app/Phonesky",
    "/priv-app/SetupWizard",
    "/priv-app/Velvet",
    "/app/GoogleCalendarSyncAdapter",
    "/app/GoogleContactsSyncAdapter",
    "/app/GooglePrintRecommendationService",
]

def listing(path):
    out = subprocess.run(["debugfs", "-R", "ls -l %s" % path, img],
                         capture_output=True, text=True).stdout
    entries = []
    for line in out.splitlines():
        f = line.split()
        if len(f) < 6 or not f[0].isdigit():
            continue
        entries.append((f[-1], f[1].startswith("4")))
    return entries

cmds = []

def walk(path):
    for name, isdir in listing(path):
        if name in (".", ".."):
            continue
        p = path + "/" + name
        if isdir:
            walk(p)
            cmds.append("rmdir %s" % p)
        else:
            cmds.append("rm %s" % p)

present = []
for t in targets:
    if listing(t):
        present.append(t)
    else:
        print("not in the image, nothing to remove: %s" % t)
for t in present:
    walk(t)
    cmds.append("rmdir %s" % t)

with open(cmdfile, "w") as f:
    f.write("\n".join(cmds) + "\n")
print("removing %d directories with %d debugfs commands" % (len(present), len(cmds)))
PY
[ -s "$WORK/remove.cmds" ] || die "no removal commands were generated"
debugfs -w -f "$WORK/remove.cmds" "$IMG" > "$WORK/remove.log" 2>&1 \
  || die "debugfs failed while removing apps, see work/remove.log"
for d in GmsCore GoogleServicesFramework Phonesky SetupWizard Velvet; do
  debugfs -R "ls /priv-app" "$IMG" 2>/dev/null | tr ' ' '\n' | grep -qx "$d" \
    && die "$d is still in /priv-app"
done
# Launcher3 must still be there: it is the second HOME activity on purpose.
debugfs -R "ls /priv-app" "$IMG" 2>/dev/null | tr ' ' '\n' | grep -qx Launcher3 \
  || die "Launcher3 is missing from /priv-app"
for d in GoogleCalendarSyncAdapter GoogleContactsSyncAdapter GooglePrintRecommendationService; do
  debugfs -R "ls /app" "$IMG" 2>/dev/null | tr ' ' '\n' | grep -qx "$d" \
    && die "$d is still in /app"
done

{
  echo 'rm /build.prop'
  echo "write $WORK/build.prop /build.prop"
  echo 'sif /build.prop mode 0100600'
  echo 'sif /build.prop uid 0'
  echo 'sif /build.prop gid 0'
  echo 'rm /etc/init.sh'
  echo "write $WORK/init.sh /etc/init.sh"
  echo 'sif /etc/init.sh mode 0100644'
  echo 'sif /etc/init.sh uid 0'
  echo 'sif /etc/init.sh gid 0'
  # Test-only: the module and the probe that goes with it. Never in a published
  # image, because WITH_TEST_MODULE is only set by the test workflow input.
  if [ "${WITH_TEST_MODULE:-0}" = "1" ] && [ -f files/test/sis330mm.ko ]; then
    echo "write $PWD/files/test/sis330mm.ko /etc/sis330mm.ko"
    echo 'sif /etc/sis330mm.ko mode 0100644'
    echo 'sif /etc/sis330mm.ko uid 0'
    echo 'sif /etc/sis330mm.ko gid 0'
  fi
  # Driver test image only (WITH_DRIVER=1): our gralloc next to the stock ones,
  # and the hw_get_module test. Never in a published image.
  if [ "${WITH_DRIVER:-0}" = "1" ] && [ -f "${DRIVER_OUT:-driver/out}/gralloc.sis330.so" ]; then
    echo "write $PWD/${DRIVER_OUT:-driver/out}/gralloc.sis330.so /lib/hw/gralloc.sis330.so"
    echo 'sif /lib/hw/gralloc.sis330.so mode 0100644'
    echo 'sif /lib/hw/gralloc.sis330.so uid 0'
    echo 'sif /lib/hw/gralloc.sis330.so gid 0'
  fi
  if [ "${WITH_DRIVER:-0}" = "1" ] && [ -f "${DRIVER_OUT:-driver/out}/sis330-hwtest" ]; then
    # /etc, not /bin: measured, a debugfs write to /bin/... lands nowhere in
    # this image (the guest says "No such file or directory" while /lib/hw
    # works), and debugfs does not call that an error, so the build cannot see
    # it. /etc is a directory this script already writes to.
    echo "write $PWD/${DRIVER_OUT:-driver/out}/sis330-hwtest /etc/sis330-hwtest"
    echo 'sif /etc/sis330-hwtest mode 0100755'
    echo 'sif /etc/sis330-hwtest uid 0'
    echo 'sif /etc/sis330-hwtest gid 0'
  fi
  if [ "${WITH_TEST_MODULE:-0}" = "1" ] && [ -f files/test/sis2d-probe ]; then
    echo "write $PWD/files/test/sis2d-probe /etc/sis2d-probe"
    echo 'sif /etc/sis2d-probe mode 0100755'
    echo 'sif /etc/sis2d-probe uid 0'
    echo 'sif /etc/sis2d-probe gid 0'
  fi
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
# A file that a debugfs write failed on is invisible to the checks above, so the
# driver test image checks its own files by inode.
if [ "${WITH_DRIVER:-0}" = "1" ]; then
  debugfs -R "stat /lib/hw/gralloc.sis330.so" "$IMG" 2>/dev/null | grep -q 'Inode:' \
    || die "gralloc.sis330.so did not land in /lib/hw"
  debugfs -R "stat /etc/sis330-hwtest" "$IMG" 2>/dev/null | grep -q 'Inode:' \
    || die "sis330-hwtest did not land in /etc"
fi
debugfs -R "cat /etc/init.sh" "$IMG" 2>/dev/null | grep -q 'sis330_boot_complete' \
  || die "the init.sh hook did not land in the image"
debugfs -R "cat /build.prop" "$IMG" 2>/dev/null | grep -q '^ro.config.low_ram=true$' \
  || die "the low_ram property did not land"
if [ "${WITH_DRIVER:-0}" = "1" ] && [ "${SIS330_SELECT:-0}" = "1" ]; then
  debugfs -R "cat /build.prop" "$IMG" 2>/dev/null | grep -q '^ro.hardware.gralloc=sis330$' \
    || die "ro.hardware.gralloc did not land in build.prop"
fi
if [ "${WITH_DRIVER:-0}" = "1" ] && [ "${SIS330_SELECT:-0}" != "1" ]; then
  debugfs -R "cat /build.prop" "$IMG" 2>/dev/null | grep -q '^ro.hardware.gralloc=' \
    && die "the driver image must not select the module while the EGL question is open"
fi
e2fsck -f -y "$IMG" >/dev/null 2>&1 || true

# ---------------------------------------------------------------- system.sfs
log "repacking system.sfs"
mksquashfs "$WORK/sfs" "$WORK/iso/system.sfs" \
  -comp gzip -b 131072 -noappend -no-progress -processors 2 >/dev/null
unsquashfs -l "$WORK/iso/system.sfs" >/dev/null || die "repacked system.sfs is unreadable"

# ---------------------------------------------------------------- boot config
log "installing the boot menu"
cp -v files/isolinux.cfg "$ISOLINUX_CFG"
# A probe image boots the probe entry by itself, so the person testing it does
# not have to choose anything. A published image keeps the normal default.
if [ "${WITH_TEST_MODULE:-0}" = "1" ]; then
  sed -i 's/^default sis330$/default probe/' "$ISOLINUX_CFG"
  grep -n '^default ' "$ISOLINUX_CFG"
fi
# The native entry only makes sense in a kernel with sisfb built in. It is added
# by the build rather than kept in files/isolinux.cfg, because on the official
# kernel it is a boot that never finishes starting Android.
if [ -n "$KERNEL_IMAGE" ]; then
  python3 - "$ISOLINUX_CFG" <<'MENU'
import sys
p = sys.argv[1]
s = open(p).read()
entry = """label sis330_sisfb
 menu label Live: ^1280x800 native - sisfb, hardware 2D (rebuilt kernel)
 kernel /kernel
 append initrd=/initrd.img root=/dev/ram0 vmalloc=192M DPI=160 SETUPWIZARD=0 quiet SRC= DATA= video=sisfb:mode:1280x800x32

"""
anchor = "label install\n"
if "label sis330_sisfb" in s:
    print("boot menu: native entry already there")
elif anchor not in s:
    print("boot menu: anchor for the native entry not found - NOT added")
else:
    open(p, "w").write(s.replace(anchor, entry + anchor, 1))
    print("boot menu: native sisfb entry added")
MENU
  grep -q '^label sis330_sisfb' "$ISOLINUX_CFG" || die "the native sisfb entry did not land in the boot menu"
fi

# EFI: put the VESA entry first so it is what GRUB boots by default.
EFI_CFG="$(find "$WORK/iso" -maxdepth 4 -name android.cfg | head -1)"
if [ -n "$EFI_CFG" ]; then
  log "installing the EFI boot menu in $EFI_CFG"
  python3 - "$EFI_CFG" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
old = 'add_entry "$live" quiet\n'
new = ('add_entry "$live - VESA 1024x768 16-bit, software rendering" nomodeset vga=791 DPI=160 '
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
  echo "base ISO: $BASE_ISO ($BASE_HASHER $BASE_HASH)"
  echo "kernel: $KERNEL_NOTE"
} | tee build-info.txt
