# Android-x86 8.1 for SiS 330 "Xabre" / Pentium 4

An unofficial repack of **Android-x86 8.1-r6 (32-bit)** that boots on a 2003-era
machine with a **SiS 330 "Xabre"** GPU: Pentium 4 Prescott, 768 MB RAM,
1280x800 panel, legacy BIOS.

Nothing here is an Android port and nothing here makes the GPU work. Android has
no driver for this chip, none can be written from public information, and the
one thing the chip is actually good at (Xv video overlay) only exists inside the
X server, which Android does not use. So this image does the only thing that is
left: it renders in software and presents the frames through a VESA framebuffer.

It exists because nobody had published this, and a documented result - even a
slow one - is worth having for anyone with the same chipset.

If you are here because you want to know what it would take to make the GPU
work, rather than to work around it, that is
[docs/GRAPHICS-ROADMAP.md](docs/GRAPHICS-ROADMAP.md). It is a map of a project
nobody has finished, not a promise that it can be.

## What was tested, and what was not

| | |
|---|---|
| Builds from the official ISO, reproducibly, on GitHub Actions | yes |
| Kernel boots, Android userspace starts, VESA framebuffer works | yes (QEMU) |
| Correct picture at 1024x768, not tiled | yes, with a 16-bit framebuffer - see "Why 16-bit" |
| Taskbar comes up as the home screen | see the release notes for the build you downloaded; the boot hook asks for it and logs the result |
| Boot time on one core | see the release notes - every number is measured, and every number carries the coreduo caveat below |
| Boots on real SiS 330 hardware | **no - untested.** The author has the machine but no result has been recorded yet |
| Video playback on real hardware | **no - untested.** See "Video" below for what to expect |
| Sound, suspend, Wi-Fi, install to disk on that machine | **no - untested** |

### The "System UI isn't responding" dialog, and what was done about it

Earlier builds of this image showed Android's standard "isn't responding" dialog
about a minute after boot, and it took focus, so nothing else on the desktop
accepted a click until it was dismissed. The dropbox entry named the service:

```
Subject: executing service com.android.systemui/.keyguard.KeyguardService
```

That is a service-start timeout, not a crash: SystemUI stayed alive and the
desktop behind the dialog worked. Force-disabling that one service did not help
(it only moved the timeout to `com.android.systemui/.SystemUIService`), so that
is not what this build does. This build turns the lock screen off instead
(`settings put secure lockscreen.disabled 1`), which means the keyguard service
is never started, which means there is nothing to time out.

In the boot test for this build there was no ANR at all: `/data/anr` was empty,
`mCurrentFocus` was Taskbar's own home window rather than a dialog window, and
the dismissal watcher logged zero dismissals across a 21-minute run, where the
previous build logged three in 26 minutes. That is one run under emulation. It is
not proof about the real machine.

The older mitigation is still in the image as a safety net: `hide_error_dialogs=1`,
and the boot hook dismisses any "isn't responding" dialog every 20 seconds for
the first ten minutes after boot. If one does appear, the timeout is still
recorded in `logcat`, in `/data/anr/` and in the dropbox.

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
  At 1024x768x16 that is 1.5 MB per frame.
- **The kernel in 8.1-r6 has no `sisfb`.** This was checked directly against the
  release: the kernel image (4.19.195-android-x86) has `vesafb` built in and no
  SiS framebuffer driver at all. `uvesafb` exists as a module but needs `v86d`
  in userland, which the image does not carry. Details and the exact check are
  in [docs/HARDWARE-NOTES.md](docs/HARDWARE-NOTES.md).
- **Xv cannot be reused.** Xv is an X server extension; Android's display stack
  never talks to it. There is no path from "Linux plays video well on this chip"
  to "Android plays video well on this chip".
- **768 MB is low-RAM territory**, so the image sets `ro.config.low_ram=true`.
  That is AOSP's own mode for devices of this size: the activity manager trims
  and kills background apps much sooner. It changes framework behaviour, which
  is why it is listed here rather than buried in a property file.

## What the repack changes

Against the official `android-x86-8.1-r6.iso` (32-bit, sha256
`f58aed4d1961386ef3974149c9c74af8ddbb4604a7e4f5772a5bf37d780e0eee`):

- **Boot menu**: the default entry boots VESA - `nomodeset vga=791`
  (1024x768x16) with `DPI=160` and the first-boot setup wizard disabled.
  Fallback entries for 800x600 and for `vga=ask` (list the modes the card
  actually offers) are kept, and the upstream entries are still there.
- **Taskbar is asked for as the default home.** `/etc/init.sh` calls
  `cmd package set-home-activity` for Taskbar at boot, on every boot. Launcher3
  is still in the image, so if that call takes effect the "choose home app"
  dialog never appears; if it does not, the dialog appears and Taskbar has to be
  picked. The release notes say which of the two happened in the tested build.
  A choice made by hand is remembered on an installed system; on the live image
  `/data` is a tmpfs, so it is not remembered across boots.
- **No Google account services.** Play Services, the Play Store, the Google
  search app, Google Partner Setup, the Google setup wizard and the Google
  sync adapters are not in the image. Apps that need Play Services will refuse
  to run; APKs that do not need it sideload normally, and the package installer
  is still there. Nothing else was removed: the package installer, WebView (the
  image's only WebView provider), the AOSP location and proxy providers and the
  platform's ExtServices are all untouched.
- **Settings that a live image cannot keep.** On the live image `/data` is a
  tmpfs, so the settings database starts empty on every boot. `/etc/init.sh`
  therefore applies, once Android is up, on every boot: the three animation
  scales at 0, auto-rotate off, a cached-process cap, and a quick-settings tile
  list without airplane mode and battery saver. It writes what it did, and what
  the settings read back as, to `/data/local/tmp/sis330-boot.log`. The tile
  change is organisation, not speed: it removes tiles that do nothing on a
  desktop with no radio.
- **A "Radeon" boot entry.** If the SiS 330 is ever replaced by an AMD card of
  that generation (HD 3650 = RV635, HD 4650 = RV730), that entry boots without
  `nomodeset` and without `vga=`, so the kernel's radeon driver takes the
  display over and Mesa r600 renders. The image already carries `radeon.ko`, the
  RV635/RV730 firmware, `gralloc.drm` and `hwcomposer.drm`. With the SiS still
  in the machine that entry gives a black screen; it is not a fallback.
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

## Why 16-bit and not 32-bit

This was measured on the built image, not assumed. With `vga=792` the kernel
reports:

```
vesafb: mode is 1024x768x24, linelength=3072
fb0/virtual_size: 1024,768
fb0/stride: 3072
fb0/bits_per_pixel: 24
```

24 bits per pixel means a row of 1024 pixels is 3072 bytes. Android's gralloc
writes 32-bit pixels, 4096 bytes per row. So every row it writes begins 1024
bytes further along than the row before it; 4096/1024 = 4, the displacement
wraps every fourth row, and the screen shows the picture four times across,
squeezed into a quarter width each. That is exactly what the first boot tests
looked like, and it is a geometry bug, not a slow CPU.

`vga=791` asks for 16-bit RGB565 instead:

```
vesafb: mode is 1024x768x16, linelength=2048
fb0/stride: 2048
fb0/bits_per_pixel: 16
```

Stride matches what the framebuffer reports, and the picture is correct. It also
halves the bytes copied to the screen every frame, which is worth having on one
core.

If your card's VBE really does offer 32-bit at 1024x768, the `32-bit` menu
entry will give you a correct picture too and slightly better colour. If it
gives you four squeezed copies of the screen, that mode is not what it claims -
go back to the default entry.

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
   animation. On one Pentium 4 core expect **minutes** to the taskbar, not
   seconds; the first boot is slower than later ones because the system apps are
   being compiled.
3. Taskbar comes up at 1024x768. On a 1280x800 panel that means the LCD scales
   the picture; the driver does not.
4. Because `/data` lives in RAM on the live image, every boot is a first boot:
   the settings in the boot hook are applied again, and the compiled app cache
   is gone again. Installing to the hard disk is what makes it faster; the
   `Install` entry does that and the settings hook keeps working there.

If something looks wrong, `/data/local/tmp/sis330-boot.log` records what the
boot hook set and what the settings read back as.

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

## Android version

The base image is a table at the top of `build.sh`. Switching is one variable:

```sh
ANDROID_VERSION=9.0 sudo ./build.sh
```

8.1-r6 is the default and the only one tested. 9.0-r2 is wired in - its own ISO,
URL and checksum (the project publishes sha1 for that release) - but its system
layout is unverified: nothing has been built or booted from it yet, so treat a
9.0 image as untested until a build log and a boot test say otherwise.

## Build it yourself

```sh
sudo apt-get install -y p7zip-full squashfs-tools xorriso e2fsprogs mtools isolinux syslinux-utils
sudo ./build.sh          # downloads the official ISO if it is not in the directory
```

The script unpacks the official ISO, grows and edits `system.img`, patches the
boot hook into `/etc/init.sh`, removes the Google account layer,
repacks `system.sfs`, installs the boot menu, and writes a hybrid ISO to `out/`.
The GitHub Actions workflow does the same thing and then boots the result in
QEMU, takes screenshots from the QEMU monitor and asks the guest, over the serial
console, which activity is resumed and what the settings read back as. A build
that does not boot is visible instead of assumed.

## Files

| path | what |
|---|---|
| `build.sh` | the whole repack |
| `files/isolinux.cfg` | the BIOS boot menu |
| `files/sis330-build-info.txt` | note copied into `/system/etc` |
| `scripts/test-vm.sh` | QEMU boot test: screenshots, serial console, interrogation |
| `docs/HARDWARE-NOTES.md` | what the SiS 330 can and cannot do, with sources |
| `docs/GRAPHICS-ROADMAP.md` | what a real graphics driver for this chip would take: every layer, every missing piece, the order to build them in, and the honest cost |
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

اللي اتغيّر:

- الإقلاع الافتراضي على 1024×768 بـ16 بت (الـ32 بت كان بيطلّع الصورة مكررة
  أربع مرات لأن الـstride مش مطابق).
- Taskbar هي الشاشة الرئيسية، وLauncher3 مش موجودة، فمفيش شاشة "اختار تطبيق
  الصفحة الرئيسية" عند الإقلاع.
- خدمات جوجل مش موجودة خالص: مفيش Play Store ولا Play Services ولا بحث جوجل.
  التطبيقات اللي محتاجة خدمات جوجل مش هتشتغل، واللي مش محتاجاها بتتسطّب عادي.
- إعدادات الشاشة (إيقاف الحركة، إلغاء الدوران، شريط الإعدادات من غير وضع
  الطيران وتوفير البطارية) بتتظبط تلقائياً كل مرة لأن /data في النسخة الحية
  بيتمسح مع كل إقلاع.
- مدخل إقلاع اسمه Radeon لو الكارت اتغيّر لكارت AMD من الجيل ده.

اللي لسه متجرّبش: الجهاز الحقيقي نفسه، والفيديو، والصوت. مفيش أي ادعاء إنها
سريعة.
