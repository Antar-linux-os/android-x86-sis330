# A rebuilt kernel for this image: what it costs, and where it stands

**Status: parked (2026-12-21).** Nothing here has been published, and nothing
should be until both blockers below are cleared. It is written down so the work
does not have to be discovered twice.

The reason it is parked is not that it failed. It is that the 2D engine work
does not need it: the engine does fills and copies at 16 bpp on the framebuffer
the image already boots, so a driver can start there. A rebuilt kernel buys a
native 1280x800x32 picture and ARGB compositing later, not the ability to begin.

## What is proven

- `scripts/build-kernel.sh` builds the image's own kernel tree
  (`android-x86-mirror/kernel`, branch `kernel-4.19`, commit `0676905e8791`)
  with the image's own `android-x86_defconfig` plus `CONFIG_FB_SIS`,
  `FB_SIS_300` and `FB_SIS_315` built in.
- The version string comes out exactly `4.19.195-android-x86-22805-g0676905e8791`,
  which is the string the image's modules live under. Three things are needed for
  that and each was measured, not assumed: `CONFIG_LOCALVERSION` pinned to the
  string, `CONFIG_LOCALVERSION_AUTO=n`, and the git metadata removed before the
  build. Without the last one `scripts/setlocalversion` appends `+` to any commit
  that is not an exact tag, and one character is enough to move `/lib/modules`.
- `build.sh` takes the result through `KERNEL_IMAGE`: it checks the bzImage
  header at 0x202, swaps `/kernel`, adds a boot entry with no `vga=` and no
  `nomodeset` ending in `video=sisfb:mode:1280x800x32`, and records the kernel in
  `build-info.txt`. Verified on a built ISO: `/kernel` has the same sha256 as the
  bzImage the kernel job produced.
- The rebuilt kernel boots. On the image's debug entry it reaches a shell,
  Android's init starts, binder transactions flow, and `/sys/class/graphics/fb0`
  reports VESA VGA 1024x768x16.

## Blocker 1: the normal entry reboots, and now the reason is on record

On the shipping entry (`nomodeset vga=791`) the guest resets shortly after the
initrd prints `Detecting Android-x86... found at /dev/sr0`, and qemu exits with
status 0 at +31 s because `-no-reboot` turns a guest reset into an exit.

With the console kept alive (`KEEP_PRINTK=1`) the reason is four lines long:

```
init: Couldn't open /sys/fs/selinux/null: No such file or directory
init: panic: rebooting to bootloader
init: Reboot start, reason: reboot, rebootTarget: bootloader
reboot: Restarting system with command 'bootloader'
```

Android's init panics because it cannot reach selinuxfs. This is not a missing
feature: the rebuilt kernel contains `selinuxfs`, `SELinux` and the policy hooks
(all present in the decompressed image). So the mount of selinuxfs is what fails,
not the driver behind it, and that is where the next attempt should start - the
kernel command line, the order of mounts in Android's first-stage init, or a
config option the shipping kernel set that this build does not.

The one thing this is *not*: the debug entry boots the same kernel to Android, so
the kernel itself is sound.

The console is silent after that line for a reason that is easy to mistake for
evidence: the initrd runs `echo 0 0 0 0 > /proc/sys/kernel/printk` whenever
`DEBUG` is unset, so from that moment no kernel message reaches the console at
all, including a panic. `scripts/test-vm.sh` therefore has `KEEP_PRINTK=1`, which
blanks that one command out in the debug copy (same length, so the cpio inside
the initrd does not move).

## Blocker 2: every module in the image is rejected

```
atkbd: disagrees about version of symbol module_layout
hid_apple: disagrees about version of symbol module_layout
e1000: disagrees about version of symbol module_layout
pcspkr, psmouse, i2c_piix4, intel_powerclamp, parport: same
```

The version string matches exactly; the CRC of `module_layout` does not. That CRC
is computed from `struct module_layout` at build time, so a config difference or a
different compiler changes it - and then every module under `/lib/modules`
refuses to load.

This is not fatal to the boot: Android came up without any of them. It is fatal
to sound, to networking and to anything else on this machine that needs a module.

The shipping kernel was built with gcc 4.9 in 2021; the CI builds with gcc 11.4.
`CC_OVERRIDE=gcc-10` exists for that comparison and has not been run.

## What finishing it would cost

**Option A - rebuild the modules too.** Build `modules` from the same tree and
config and ship them in `/lib/modules/<version>/` inside the system image. This
is guaranteed to work because kernel and modules come from one build. The cost is
build time (a defconfig build produces roughly two to three thousand modules) plus
replacing the module tree in `system.img` during the repack. `build.sh` edits that
image with `debugfs`, which is slow for thousands of files; the sane version is to
build the tree on the runner, `mksquashfs` it, and swap the whole directory.

**Option B - match the shipping config.** The shipping kernel has
`CONFIG_IKCONFIG` off, so its config cannot be read out of the image. The symbol
to CRC map can be harvested from any module in the image
(`tools/sis2d/kernel/harvest_versions.py` already does this), compared against the
rebuilt kernel, and the config adjusted until they agree. It might be one knob
(`struct module_layout` depends on `CONFIG_MODULES_TREE_LOOKUP`) or it might be
many. Unknown number of rounds.

**Option C - do not rebuild the kernel.** What the driver work actually needs
first is the engine, at 16 bpp, on the framebuffer that already boots. This is the
option taken for now.

## What a rebuilt kernel would and would not give

Would: native 1280x800x32 instead of 1024x768x16 scaled by the panel, a stride
that matches 32-bit gralloc, and the possibility of ARGB layer composition in the
engine instead of client-side.

Would not: 3D, video decode, page flips or overlays. Those need a DRM/KMS driver,
which is a different and much larger project (see `GRAPHICS-ROADMAP.md`).

And it has still never run on the actual chip: QEMU has no SiS 330, so `sisfb`
cannot bind there. The only machine that can prove the native entry is the one
with the card in it.
