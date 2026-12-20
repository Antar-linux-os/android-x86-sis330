## Android-x86 8.1-r6 repack for the SiS 330 (32-bit)

An unofficial repack of the official Android-x86 8.1-r6 32-bit image, set up to
boot on a Pentium 4 Prescott with a SiS 330 "Xabre" GPU and 768 MB RAM.

**It boots; it is not fast.** Android has no driver for this chip, so the image
renders with SwiftShader on the CPU and presents through a VESA framebuffer.

### Changes

- Default boot entry: VESA, `nomodeset vga=792` (1024x768x32), `DPI=160`,
  setup wizard disabled. Fallbacks: 800x600, `vga=ask`, and the upstream entries.
- Default locale `ar-EG`, timezone `Africa/Cairo`, density 160.
- `/system/etc/sis330-build-info.txt` inside the image describing it.
- Hybrid ISO: write it raw with `dd` (Rufus DD mode / Etcher). Ventoy is known
  not to boot on some boards of this generation.

### Tested

- Booted in QEMU with `-cpu Prescott -m 768` and a plain VGA adapter: reaches
  the Arabic launcher. Screenshots are attached to this release.

### Not tested

- Real SiS 330 hardware, real Pentium 4, video playback speed, sound, Wi-Fi,
  suspend, installing to a hard disk on that machine.

### Base image

`android-x86-8.1-r6.iso`, sha256
`f58aed4d1961386ef3974149c9c74af8ddbb4604a7e4f5772a5bf37d780e0eee`.

See `docs/HARDWARE-NOTES.md` for why this is the only path that exists.
