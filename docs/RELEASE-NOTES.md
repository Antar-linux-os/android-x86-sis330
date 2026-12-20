## Android-x86 8.1-r6 repack for the SiS 330 (32-bit)

An unofficial repack of the official Android-x86 8.1-r6 32-bit image, set up to
boot on a Pentium 4 Prescott with a SiS 330 "Xabre" GPU and 768 MB RAM.

**It boots; it is not fast.** Android has no driver for this chip, so the image
renders with SwiftShader on the CPU and presents through a VESA framebuffer at
16 bits per pixel.

### Changes in this build

- Default boot entry: VESA, `nomodeset vga=791` (1024x768x16), `DPI=160`,
  setup wizard disabled. Fallbacks: 800x600, `vga=ask`, the 32-bit entry, and
  the upstream entries.
- **Taskbar is asked for as the default home** by `/etc/init.sh`, on every boot.
  Launcher3 is still in the image; the boot hook logs whether the request took
  effect (see "Tested" below).
- **Google account services are not in the image**: no Play Services, no Play
  Store, no Google search, no Google setup wizard, no sync adapters. Apps that
  need Play Services will refuse to run. Sideloaded APKs that do not need it
  install normally; the package installer and WebView are kept.
- **Low-RAM mode** (`ro.config.low_ram=true`) for a 768 MB machine.
- **Settings applied at every boot** by `/etc/init.sh`: all three animation
  scales at 0, auto-rotate off, a cached-process cap of 4, and a quick-settings
  tile list without airplane mode and battery saver. On the live image `/data`
  is a tmpfs, so nothing in the settings database survives a reboot; the hook
  logs what it set, and what the values read back as, to
  `/data/local/tmp/sis330-boot.log`.
- **A `Radeon` boot entry**: if the SiS 330 is ever replaced by an HD 3650 or
  HD 4650, that entry boots it with KMS and Mesa r600, without `nomodeset`.
- Default locale `ar-EG`, timezone `Africa/Cairo`, density 160.
- `/system/etc/sis330-build-info.txt` inside the image describing it.
- Hybrid ISO: write it raw with `dd` (Rufus DD mode / Etcher). Ventoy is known
  not to boot on some boards of this generation.

### Tested

See the table at the top of the repository README, and `timing.txt` and
`interrogation.txt` in this release's assets, which are the raw evidence: the
guest's own uptime when Android reported boot complete, the resumed activity,
the settings read-back, and the screenshots from the QEMU monitor.

The one-core boot test runs `-cpu coreduo -smp 1`, because qemu has no Prescott
model: SSE3 without SSSE3 on one core, which is what decides whether the image
runs on that chip. **Everything in this release was measured under emulation.
Nothing here has been run on a real SiS 330 or a real Pentium 4.** The emulated
core reports about 4600 BogoMIPS against roughly 5600 for a real Prescott 2.8
GHz, but a delay-loop calibration is not a benchmark, and the memory subsystem
and the AGP path on the real machine are nothing like the host's, so the number
below is a guide and not a promise.

### The SystemUI "isn't responding" dialog

Earlier builds showed Android's "isn't responding" dialog about a minute after
boot, and it took focus so the desktop was not clickable until it was dismissed.
The dropbox named the service: `Subject: executing service
com.android.systemui/.keyguard.KeyguardService`, a service-start timeout, not a
crash.

This build turns the lock screen off (`lockscreen.disabled=1`), so the keyguard
service is never started and there is nothing to time out. In the boot test for
this build there was no ANR at all: `/data/anr` was empty and `mCurrentFocus` was
Taskbar's home window, not a dialog. One run, under emulation; not a claim about
real hardware. `hide_error_dialogs=1` and a dismissal watcher remain in the image
as a safety net, and any timeout that does happen is still recorded in `logcat`,
`/data/anr/` and the dropbox.

### Not tested

Real SiS 330 hardware, real Pentium 4, video playback speed, sound, Wi-Fi,
suspend, installing to a hard disk on that machine. Nothing in this release is
a measurement of the real machine; the author has the machine and no result has
been recorded yet.

### Base image

`android-x86-8.1-r6.iso`, sha256
`f58aed4d1961386ef3974149c9c74af8ddbb4604a7e4f5772a5bf37d780e0eee`.

See `docs/HARDWARE-NOTES.md` for why this is the only path that exists.
