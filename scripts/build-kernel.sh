#!/usr/bin/env bash
#
# Build a kernel for the SiS 330 image: the image's own kernel tree, the
# image's own defconfig, with the SiS framebuffer driver built in.
#
#   scripts/build-kernel.sh            # writes out-kernel/bzImage
#
# Why a whole kernel and not a module: vesafb is built into this kernel and
# there is no module to blacklist, so a module cannot take the display away from
# it. A boot entry with no vga= and no framebuffer driver never finishes
# starting Android. Native 1280x800x32 therefore needs sisfb in the kernel.
#
# The one thing that must be right before anything else is the version string.
# The image's modules live under
#   /lib/modules/4.19.195-android-x86-22805-g0676905e8791
# and every one of them carries that vermagic. A rebuilt kernel with any other
# version string boots and then cannot load a single module, which looks like a
# broken image rather than a broken build. So CONFIG_LOCALVERSION is pinned to
# the exact string and LOCALVERSION_AUTO is off - a fresh clone with AUTO=y and
# no tags produces a different suffix.
#
# Nothing here touches the ISO. build.sh takes the result through KERNEL_IMAGE.
#
set -euo pipefail

KERNEL_REPO="${KERNEL_REPO:-https://github.com/android-x86-mirror/kernel}"
KERNEL_BRANCH="${KERNEL_BRANCH:-kernel-4.19}"
KERNEL_COMMIT="${KERNEL_COMMIT:-0676905e8791e9a838216e02d4974b2c965e3d4b}"
KERNEL_SRC="${KERNEL_SRC:-kernel-src}"
OUT="${OUT:-out-kernel}"

# The version string the image's modules were built with. Derived from the
# image: uname -r / the directory name under /lib/modules.
KVER="${KVER:-4.19.195-android-x86-22805-g0676905e8791}"
LOCALVERSION="${LOCALVERSION:--android-x86-22805-g0676905e8791}"

log() { printf '\n=== %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

for t in git make gcc ld bison flex bc python3; do
  command -v "$t" >/dev/null || die "missing tool: $t"
done

# ---------------------------------------------------------------- source
if [ -d "$KERNEL_SRC/.git" ] && git -C "$KERNEL_SRC" cat-file -e "$KERNEL_COMMIT^{commit}" 2>/dev/null; then
  log "kernel source already here"
else
  log "cloning $KERNEL_REPO ($KERNEL_BRANCH)"
  # blobless: the build checks out one tree, so the blob history is not needed,
  # and a full kernel clone is about ten times the size.
  rm -rf "$KERNEL_SRC"
  git clone --filter=blob:none --single-branch --branch "$KERNEL_BRANCH" \
    "$KERNEL_REPO" "$KERNEL_SRC"
fi
cd "$KERNEL_SRC"
git checkout -q "$KERNEL_COMMIT"
SRC_SHA="$(git rev-parse HEAD)"
log "source at $SRC_SHA"
# The git metadata goes before the build. scripts/setlocalversion prints "+"
# for any commit that is not an exact tag, even with LOCALVERSION_AUTO=n, and
# the result was "4.19.195-android-x86-22805-g0676905e8791+" - one character
# that puts the modules in a different directory and makes every one of them
# refuse to load. No .git, nothing to append.
rm -rf .git
[ ! -e .git ] || die "could not remove the git metadata"

# ---------------------------------------------------------------- config
log "configuring: the image's defconfig + sisfb built in, version pinned"
make -s mrproper >/dev/null 2>&1 || true
cp arch/x86/configs/android-x86_defconfig .config
scripts/config --set-str LOCALVERSION "$LOCALVERSION"
scripts/config --disable LOCALVERSION_AUTO
# WITH_FB_SIS=0 builds the same tree and the same defconfig without the SiS
# framebuffer. That is the control: it separates "the rebuilt kernel does not
# boot" from "sisfb does not boot".
WITH_FB_SIS="${WITH_FB_SIS:-1}"
if [ "$WITH_FB_SIS" = "1" ]; then
  scripts/config --enable FB_SIS
  scripts/config --enable FB_SIS_300
  scripts/config --enable FB_SIS_315
fi
make -s olddefconfig >/dev/null

for sym in FB_VESA FB_EFI; do
  grep -qx "CONFIG_$sym=y" .config || die "CONFIG_$sym is not =y after olddefconfig"
done
if [ "$WITH_FB_SIS" = "1" ]; then
  for sym in FB_SIS FB_SIS_300 FB_SIS_315; do
    grep -qx "CONFIG_$sym=y" .config || die "CONFIG_$sym is not =y after olddefconfig"
  done
else
  grep -qx 'CONFIG_FB_SIS=y' .config && die "WITH_FB_SIS=0 but CONFIG_FB_SIS is =y"
fi
grep -qx 'CONFIG_LOCALVERSION_AUTO=n' .config || grep -qx '# CONFIG_LOCALVERSION_AUTO is not set' .config \
  || die "CONFIG_LOCALVERSION_AUTO is still on - the version string would not match the image"
grep -q "^CONFIG_LOCALVERSION=\"$LOCALVERSION\"\$" .config \
  || die "CONFIG_LOCALVERSION did not take the pinned value"
# vesafb stays: it is the only framebuffer known to work on this image, and the
# emulator has no SiS chip for sisfb to bind to, so without it nothing can be
# boot-tested.
grep -qx 'CONFIG_MODVERSIONS=y' .config || die "MODVERSIONS is off - the image's modules would not load"

# ---------------------------------------------------------------- build
# The shipping kernel was built with gcc 4.9. If a build from a newer compiler
# does not boot, CC_OVERRIDE=gcc-10 is the closest thing the runner image has.
CC_OVERRIDE="${CC_OVERRIDE:-}"
if [ -n "$CC_OVERRIDE" ]; then
  command -v "$CC_OVERRIDE" >/dev/null || die "CC_OVERRIDE=$CC_OVERRIDE is not installed"
  log "building bzImage with $CC_OVERRIDE and $(nproc) jobs"
  make -j"$(nproc)" CC="$CC_OVERRIDE" bzImage 2>&1 | tail -40
else
  log "building bzImage with the default compiler and $(nproc) jobs"
  make -j"$(nproc)" bzImage 2>&1 | tail -40
fi
[ -f arch/x86/boot/bzImage ] || die "no arch/x86/boot/bzImage after the build"

# ---------------------------------------------------------------- verify
log "verifying the version string and the driver"
VMLINUX=vmlinux
[ -f "$VMLINUX" ] || die "no vmlinux to check"

# include/config/kernel.release is the string make itself will use, and it is
# what decides /lib/modules/<name>. The image's modules live under exactly
# $KVER, so this is the check that matters - a vermagic grep only proves a
# string is somewhere in the binary.
RELEASE="$(cat include/config/kernel.release 2>/dev/null || true)"
[ -n "$RELEASE" ] || die "no include/config/kernel.release after the build"
log "kernel.release: $RELEASE"
[ "$RELEASE" = "$KVER" ] || die "kernel.release is '$RELEASE', not '$KVER' - the image's modules would not load"
grep -q "$RELEASE" include/generated/utsrelease.h || die "utsrelease.h does not carry $RELEASE"

# The same string has to be inside the image: it is the vermagic a module is
# checked against at load time.
if ! grep -qa "$RELEASE" "$VMLINUX"; then
  log "the release string is not in vmlinux as one piece; what is there:"
  strings -a "$VMLINUX" | grep -m5 'SMP preempt mod_unload' || true
  strings -a "$VMLINUX" | grep -m3 -a 'Linux version' || true
  die "the release string is not in vmlinux - modules would refuse to load"
fi
log "release string is in the kernel image"

if [ "$WITH_FB_SIS" = "1" ]; then
  # sisfb has to be *in* the kernel, not a module: a module cannot take fb0
  # from a built-in vesafb, which is the whole reason for rebuilding.
  nm "$VMLINUX" | grep -qw sisfb_init || die "sisfb_init is not in the kernel"
  strings -a "$VMLINUX" | grep -qi 'sisfb' || die "no sisfb strings in the kernel"
  log "sisfb is built in"
else
  log "control build: no sisfb, as asked"
fi

mkdir -p "../$OUT"
cp arch/x86/boot/bzImage "../$OUT/bzImage"
{
  echo "kernel source: $KERNEL_REPO $KERNEL_BRANCH $SRC_SHA"
  echo "config: arch/x86/configs/android-x86_defconfig + FB_SIS/FB_SIS_300/FB_SIS_315 = $WITH_FB_SIS (1 = the driver is in)"
  echo "version: $KVER"
  echo "kernel.release: $RELEASE"
  echo "bzImage bytes: $(stat -c %s "../$OUT/bzImage")"
  echo "bzImage sha256: $(sha256sum "../$OUT/bzImage" | cut -d' ' -f1)"
  echo "compiler: ${CC_OVERRIDE:-gcc} $(${CC_OVERRIDE:-gcc} --version | head -1)"
  echo "built: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} | tee "../$OUT/kernel-info.txt"

log "done: $OUT/bzImage"
