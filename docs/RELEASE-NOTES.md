## Android-x86 8.1-r6 repack for the SiS 330 (32-bit)

An unofficial repack of the official Android-x86 8.1-r6 32-bit image, set up to
boot on a Pentium 4 Prescott with a SiS 330 "Xabre" GPU, 768 MB RAM and a
1280x800 panel.

**It boots; it is not fast.** Android has no driver for this chip, so the image
renders with SwiftShader on the CPU and presents through a VESA framebuffer at
16 bits per pixel.

### Measured, on this build

All of it under emulation. Nothing here has been run on a real SiS 330 or a real
Pentium 4.

| | |
|---|---|
| Android reports boot complete | **500.3 s** of guest uptime on one emulated core (qemu `-cpu coreduo -smp 1`, 768 MB, TCG), and 229.9 s on four emulated cores (`qemu32`, 1024 MB) |
| Boot hook applies its settings | finished at 701.2 s on one core (the `settings` and `cmd` calls themselves cost about 200 s on that core) |
| Picture | `vesafb: mode is 1024x768x16, linelength=2048`, stride 2048, one correct image, no tiling |
| Taskbar as default home | `cmd package set-home-activity` returns 0, `resolve-activity` says `isDefault=true`, Taskbar's process is running |
| Settings read back | animation scales 0/0/0, `activity_manager_constants=max_cached_processes=4`, quick-settings tiles without airplane mode or battery saver, `accelerometer_rotation=0`, `ro.config.low_ram=true` |
| Packages installed | 79, with the Google account layer removed |

**The one-core figure is not a Prescott.** qemu has no Prescott model, so the
test uses `-cpu coreduo -smp 1`: SSE3 without SSSE3 on one core, which is what
decides whether the image runs on that chip. The emulated core reports about
4600 BogoMIPS against roughly 5600 for a real Prescott 2.8 GHz, but a delay loop
is not a benchmark and the real machine's memory and AGP path are nothing like
the host's. Treat 500 s as a guide, not a promise.

### The SystemUI "isn't responding" dialog

On one emulated core, Android shows its "isn't responding" dialog about a minute
after boot. The dropbox entry names the service:

```
Subject: executing service com.android.systemui/.SystemUIService
```

The main-thread stack in `/data/anr/` says why: the thread is `Runnable` inside
`com.android.systemui.Dependency.getDependency`, with `schedstat` showing 0.85 s
of CPU against 27.4 s spent waiting on the run queue. It is not hung and not
blocked on anything; it is starved of the single emulated CPU while the rest of
the system starts.

The image mitigates it and does not fix it: `hide_error_dialogs=1`,
`lockscreen.disabled=1` (the keyguard was the first service to time out), and a
watcher that dismisses the dialog every 20 seconds for the first ten minutes
after boot. In the one-core run it dismissed 30 times in ten minutes, which is
the honest measure of how often the dialog came back. Tapping "wait" (انتظار)
does the same thing by hand. The desktop behind the dialog works the whole time.

On four emulated cores the same build produced no ANR at all: `/data/anr` was
empty and the focused window was Taskbar's home. Whether the real Prescott
behaves like the four-core run or the one-core run is unknown, and this release
does not guess.

### Changes in this build

- Default boot entry: VESA, `nomodeset vga=791` (1024x768x16), `DPI=160`,
  setup wizard disabled. Fallbacks: 800x600, `vga=ask`, a 32-bit entry, and the
  upstream entries.
- Taskbar is asked for as the default home by `/etc/init.sh`, on every boot.
  Launcher3 is still in the image.
- Google account services are not in the image: no Play Services, no Play
  Store, no Google search, no Google setup wizard, no sync adapters. Apps that
  need Play Services will refuse to run. The package installer and WebView are
  kept, so sideloaded APKs still install.
- Low-RAM mode (`ro.config.low_ram=true`) for a 768 MB machine.
- Settings applied at every boot: the three animation scales at 0, auto-rotate
  off, a cached-process cap of 4, quick-settings tiles without airplane mode and
  battery saver, lock screen off. On the live image `/data` is a tmpfs, so
  nothing in the settings database survives a reboot; the hook logs what it set
  and what the values read back as to `/data/local/tmp/sis330-boot.log`.
- A `Radeon` boot entry: if the SiS 330 is ever replaced by an HD 3650 or
  HD 4650, that entry boots it with KMS and Mesa r600, without `nomodeset`.
- Locale `ar-EG`, timezone `Africa/Cairo`, density 160.
- Hybrid ISO: write it raw with `dd` (Rufus DD mode / Etcher). Ventoy is known
  not to boot on some boards of this generation.

### Not tested

Real SiS 330 hardware, a real Pentium 4, video playback speed, sound, Wi-Fi,
suspend, installing to a hard disk on that machine. The author has the machine
and no result has been recorded yet.

### Base image

`android-x86-8.1-r6.iso`, sha256
`f58aed4d1961386ef3974149c9c74af8ddbb4604a7e4f5772a5bf37d780e0eee`.

See `docs/HARDWARE-NOTES.md` for what this chip can and cannot do, and
`docs/GRAPHICS-ROADMAP.md` for what a real driver would take.
