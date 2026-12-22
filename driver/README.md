# A 2D HAL for the SiS 330 under Android-x86 8.1

Status: P1 started 2026-12-22. Nothing here is in a published image and nothing
will be until an image exists in which the driver can fail without changing what
the machine does today.

## What this is and is not

Is: a gralloc0 module that allocates Android graphics buffers in the card's VRAM,
and an HWC1 module that composites opaque layers with the card's 2D engine
instead of the CPU.

Is not: 3D, video decode, or page flips. Apps still draw with SwiftShader; the
win is composition and presentation, which is what makes the desktop feel like a
desktop rather than a slideshow. Video stays CPU-bound because this chip has no
decoder Android can reach.

## The three pieces

1. **`/dev/sis330`, a small kernel module.** Already written and built for this
   image's kernel (`tools/sis2d/sis330mm.c`, `files/test/sis330mm.ko`). It maps
   the card's register window at mmap offset 0 and its VRAM at offset
   0x10000000, and `read()` returns `mmio_phys vram_phys vram_len`.

2. **`gralloc.sis330.so`.** Allocates buffers out of VRAM, past the visible
   framebuffer, and returns handles that carry the VRAM offset rather than a
   file descriptor. `lock()` maps the block for the calling process through
   `/dev/sis330`. If the device node, the card or the VRAM is not there - or the
   process is not allowed to open it - it allocates from system memory exactly
   like `gralloc.default` and every code path falls back to the CPU.

3. **`hwcomposer.sis330.so`.** An HWC1 module bridged into the image's existing
   HWC2 world through `HWC2On1Adapter`. For each frame it fills or copies opaque
   layers into the visible framebuffer with the engine and hands every blended
   layer to client composition, because the engine has one colour depth per
   operation and no alpha blending that anyone has proven on this chip.

## Why the buffers have to be in VRAM

The engine can only read and write VRAM. A buffer in system memory would have to
be copied into VRAM by the CPU before the engine could touch it, which is exactly
the copy this is meant to remove. So allocation has to happen in VRAM and the
consumer has to be able to map it.

Android apps cannot open `/dev/mem` and cannot open `/dev/fb0`; both are root or
graphics-group. That is why the small kernel module exists: `/dev/sis330` is
owned by root with group `graphics` and mode 0660, set at boot the way the other
device nodes are, and its mmap takes an offset so a VRAM block can be mapped by
whoever is allowed to open it.

**It is not world-readable, on purpose.** A world-readable node would let any app
map the card's memory and read whatever is on screen. The consequence is that
ordinary apps cannot allocate in VRAM, so app buffers stay in system memory and
only SurfaceFlinger's own buffers - the composition target, and any scratch the
HAL keeps - live in VRAM. That is still where the win is: the 1.5 MB per-frame
copy into the framebuffer disappears, because the composition target is already
there and the engine fills and copies it in place.

If the engine turns out to accept a system-memory source (`SRCSYSTEM` in the
register map, which neither open driver ever sets and nothing has tested), then
engine copies straight from app buffers become possible and the last copy goes
away too. That is a thing to test on the machine, not something to assume.

## Staying safe

The rule for every path in this code: if anything is not exactly as expected -
no card, no `/dev/sis330`, an unknown pixel format, a buffer that is not in VRAM,
an engine command that does not complete - fall back to what the image does
today. A machine with the driver installed and failing must boot and draw exactly
as it does now. That is also why the module is selected by name and not by
`ro.hardware`: nothing global changes until the driver has proven itself.

## Licences, and the rule that follows from them

- The register map and command words come from `xf86-video-sis`
  (`src/sis310_accel.h`, `src/sis310_accel.c`), which is **BSD-3-Clause**,
  Copyright (C) 2001-2005 Thomas Winischhofer. The notice and its three
  conditions travel with any file that derives from it, and the author's name is
  not used to endorse the result.
- Nothing here is taken from the kernel's `drivers/video/fbdev/sis`, which is
  GPL-2-or-later only. The same engine sequence exists in the BSD X driver
  (`SiSSolid`, `SiSSetupDSTXYRect`, `SiSSetupDSTBaseDoCMD`, `SiSIdle`), and that
  is where it is taken from.
- The AOSP interface headers vendored under `include/` are Apache-2.0.

## Order of work

- **P1a** gralloc: allocation, registerBuffer/lock/unlock, the fb post path, and
  the fallback. Test: loads, allocates, does not crash, and with the card absent
  the image behaves exactly as before.
- **P1b** HWC1 through HWC2On1Adapter: opaque fill and copy with the engine,
  everything else client-composited.
- **P1c** prove it on the machine with the card in it. QEMU has no SiS chip, so
  no test here can prove the engine path; the most a QEMU run can say is that the
  module loads, allocates and does not break the software path.
