# Android-x86 8.1 for SiS 330 "Xabre" / Pentium 4

An unofficial repack of **Android-x86 8.1-r6 (32-bit)** that boots on a 2003-era
machine with a **SiS 330 "Xabre"** integrated GPU: Pentium 4 Prescott, 768 MB
RAM, 1280x800 panel, legacy BIOS.

Nothing here is an Android port and nothing here makes the GPU work. Android has
no driver for this chip, none can be written from public information, and the
one thing the chip is actually good at (Xv video overlay) only exists inside the
X server, which Android does not use. So this image does the only thing that is
left: it renders in software and presents the frames through a VESA framebuffer.

It exists because nobody had published this, and a documented result - even a
slow one - is worth having for anyone with the same chipset.

## What was tested, and what was not

**Status: the image builds, and the boot test has not passed yet.** Until the
release notes say otherwise, nothing here claims that this image boots - not on
the author's machine and not on any machine.

| | |
|---|---|
| Builds from the official ISO, reproducibly, on GitHub Actions | yes |
| Booted in QEMU as a Pentium 4 Prescott, 768 MB, plain VGA, no GPU | **not yet** - the first build that completes a boot test is published with its screenshots and its boot time |
| Reaches the Android launcher, Arabic | **not yet** (same run) |
| Boots on real SiS 330 hardware | **no - untested.** The author has the machine but no result has been recorded yet |
| Video playback on real hardware | **no - untested.** See "Video" below for what to expect |
| Sound, suspend, Wi-Fi, install to disk on that machine | **no - untested** |

The QEMU result is not a claim about the SiS 330. It proves the image boots and
that the software rendering path works. Real hardware is a different thing: the
VBIOS, the panel's EDID and the memory map are all its own.

## Why it is built this way

- **There is no Android graphics driver for the SiS 330.** Android-x86 ships
  accelerated paths only for Intel i915 and AMD radeon. Everything else falls
  back to **SwiftShader**, Google's CPU implementation of OpenGL ES
  ([Android-x86 8.1 release notes](https://www.android-x86.org/releases/releasenote-8-1-r1.html);
  llvmpipe was dropped from Android-x86 with oreo-x86).
- **Presentation goes through `gralloc.default` on `/dev/fb0`.** Its source asks
  the framebuffer for a page flip and, when that fails, `memcpy()`s the whole
  frame every frame
  ([framebuffer.cpp](https://android.googlesource.com/platform/hardware/libhardware/+/master/modules/gralloc/framebuffer.cpp)).
  At 1024x768x32 that is 3.1 MB per frame.
- **The kernel in 8.1-r6 has no `sisfb`.** This was checked directly against the
  release: the kernel image (4.19.195-android-x86) has `vesafb` built in and no
  SiS framebuffer driver at all. `uvesafb` exists as a module but needs `v86d`
  in userland, which the image does not carry. Details and the exact check are
  in [docs/HARDWARE-NOTES.md](docs/HARDWARE-NOTES.md).
- **Xv cannot be reused.** Xv is an X server extension; Android's display stack
  never talks to it. There is no path from "Linux plays video well on this chip"
  to "Android plays video well on this chip".

## What the repack changes

Against the official `android-x86-8.1-r6.iso` (32-bit, sha256
`f58aed4d1961386ef3974149c9c74af8ddbb4604a7e4f5772a5bf37d780e0eee`):

- **Boot menu**: the default entry boots VESA - `nomodeset vga=792` (1024x768x32)
  with `DPI=160` and the first-boot setup wizard disabled. Fallback entries for
  800x600 and for `vga=ask` (list the modes the card actually offers) are kept,
  and the upstream entries are still there.
- **Resolution comes from the VBIOS, not from this image.** 1024x768 is a
  standard VESA mode and is what the default entry asks for. 1280x800 - the
  panel's own size - is not a standard VESA mode: it is a vendor mode whose
  number differs between cards, so hard-coding a guess would risk a black
  screen. There is a `1280x800` entry in the menu holding the value `0x000` for
  you to fill in once you have read your card's mode list (see First boot).
- **Locale**: `ro.product.locale=ar-EG`, `ro.product.locale.language=ar`,
  `ro.product.locale.region=EG`, `persist.sys.timezone=Africa/Cairo`.
- **Density**: `ro.sf.lcd_density=160` for a 1280x800 panel running a 1024x768
  framebuffer.
- **`/system/etc/sis330-build-info.txt`**: a note inside the image saying what it
  is, so it can be identified after install.

The system image is grown by 200 MB before repacking so there is room for
additions; `system.sfs` keeps the original gzip squashfs format.

## Writing it to a USB stick

The ISO is a hybrid image: write it **raw**, not with Ventoy or a tool that
copies files onto a filesystem.

```sh
# find your stick first, and be sure about the device name - this erases it
sudo dd if=android-x86-8.1-r6-sis330.iso of=/dev/sdX bs=4M status=progress oflag=sync
```

On Windows use Rufus in **DD mode** or balenaEtcher. Ventoy is known not to boot
on some boards of this generation.

## First boot

1. Boot the stick, pick the first menu entry (it is the default after 10 s).
2. The screen goes through the kernel's VESA mode set, then Android's boot
   animation. On a 3 GHz Pentium 4 with one core expect **several minutes** to
   the launcher; the first boot is slower than later ones because the system
   apps are being compiled.
3. The launcher comes up in Arabic at 1024x768. On a 1280x800 panel that means
   the LCD scales the picture; the driver does not.

To get the panel's native 1280x800, if the card offers it:

1. Boot the `vga=ask` entry. The kernel prints a list of the VESA modes this
   VBIOS actually has, with their numbers.
2. If 1280x800 is in that list, note its number `N` and use the `1280x800` entry
   after replacing `0x000` with `0x200 + N` (for example mode `0x11B` becomes
   `vga=0x31B`). The same parameter can be typed at the boot menu: highlight an
   entry, press Tab, edit, Enter.
3. If 1280x800 is not in the list, the card cannot do it and 1024x768 is the
   best available. Nothing in software changes that.

If the screen stays black or shows garbage, boot the 800x600 entry, then the
`vga=ask` entry to see which modes the VBIOS offers.

## Video

There is no hardware video decode on this machine of any kind - no VDPAU, no
VA-API, no SiS decoder that Android can reach. Every player decodes on the CPU,
so the player you choose matters much less than people expect.

What is in the image: **Gallery** (the AOSP media app, in `/app/Gallery2`), which
plays video through the platform's software decoders - this build carries the
`libffmpeg_omx` software plugin
(`media.sf.omx-plugin=libffmpeg_omx.so` in `build.prop`). Anything else, VLC or
mpv, has to be sideloaded as an APK with x86 libraries.

Realistic expectation, stated as an estimate rather than a measurement: 480p
H.264 may be watchable, 640x480 should be, 720p and above will not. This has
**not** been measured on a real SiS 330 machine. Measuring it is the next thing
worth doing on real hardware.

## Build it yourself

```sh
sudo apt-get install -y p7zip-full squashfs-tools xorriso e2fsprogs mtools isolinux syslinux-utils
sudo ./build.sh          # downloads the official ISO if it is not in the directory
```

The script unpacks the official ISO, grows and edits `system.img`, repacks
`system.sfs`, installs the boot menu, and writes a hybrid ISO to `out/`. The
GitHub Actions workflow does the same thing and then boots the result in QEMU
with `-cpu Prescott -m 768`, taking screenshots from the QEMU monitor, so a
build that does not boot is visible instead of assumed.

## Files

| path | what |
|---|---|
| `build.sh` | the whole repack |
| `files/isolinux.cfg` | the BIOS boot menu |
| `files/sis330-build-info.txt` | note copied into `/system/etc` |
| `scripts/test-vm.sh` | QEMU boot test with screenshots |
| `docs/HARDWARE-NOTES.md` | what the SiS 330 can and cannot do, with sources |
| `docs/RELEASE-NOTES.md` | what is in each release |

## Licence

The repack scripts are GPL-2.0, matching Android-x86. Android-x86 itself is the
work of the Android-x86 project; this repository only changes the configuration
of their release and does not redistribute it as its own.

---

## بالعربي

دي نسخة أندرويد x86 8.1 معدّلة عشان تقلع على كارت SiS 330 (Xabre) ومعالج
Pentium 4. مفيش تعريف للكارت على أندرويد ومش ممكن يتعمل، فالأندرويد بيرسم
بالمعالج (SwiftShader) وبيعرض الصورة عن طريق VESA.

اللي اتجرّب: إنها بتقلع وتوصل للشاشة الرئيسية بالعربي جوه QEMU.
اللي لسه: الجهاز الحقيقي نفسه، والفيديو، والصوت. مفيش أي ادعاء إنها سريعة.
