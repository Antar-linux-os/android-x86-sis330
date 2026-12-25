# A 2D HAL for the SiS 330 under Android-x86 8.1

Status: P1 started 2026-12-22. Nothing here is in a published image and nothing
will be until an image exists in which the driver can fail without changing what
the machine does today.

**Where it stands, measured, 2026-12-23:** the module builds, loads through
`hw_get_module`, allocates, and does not break anything when it is merely
present - the test image ships it in `/lib/hw/` and still selects the stock
module. Selecting it is what does not work yet: with
`ro.hardware.gralloc=sis330`, SurfaceFlinger loads this module, and the boot dies
in EGL before a single frame is drawn. The chain, from the guest's own log:

```
D libEGL  : loaded /vendor/lib/egl/libGLES_mesa.so
W EGL-MAIN: fail to get drm fd
W libEGL  : eglInitialize(...) failed (EGL_NOT_INITIALIZED)
W SurfaceFlinger: no suitable EGLConfig found, trying a simpler query
F SurfaceFlinger: no suitable EGLConfig found, giving up
```

This image's EGL driver is mesa, and mesa asks the gralloc module for a DRM file
descriptor through android-x86's private `perform()` op `0x40000002`. A gralloc
that does not answer it takes the compositor down with it. This module answers it
now (by asking the stock module, so the answer is the image's own), and that was
not enough: there is no `/dev/dri` in QEMU at all, `eglInitialize` still fails,
and naming `ro.hardware.egl=swiftshader` did not bring the boot back either. Two
further things were ruled out on the way, both real bugs that are fixed: the
framebuffer node is `/dev/graphics/fb0` and not `/dev/fb0`, and a framebuffer
whose depth does not match the buffer must be converted or refused, never copied
across.

So the open question is EGL, not the engine: until SurfaceFlinger can start with
this module selected, nothing here can be measured, and the module stays
unselected on purpose. The 16 bpp framebuffer also means the engine cannot do the
per-frame copy even once the boot is fixed - see "What this is and is not".

**Measured comparison, 2026-12-24 (both images, same harness, same boot):**

| | stock image | this module selected |
|---|---|---|
| `sys.boot_completed` | 1 | never |
| `"no suitable EGLConfig"` in logcat | 0 | 34 |
| screenshots | 38 KB (real desktop) | 366-492 bytes (black) |
| `/dev/dri` | absent | absent |
| `dmesg \| grep -c drm` | 0 | 0 |

Two more facts from that run: `ro.hardware.egl=swiftshader` changes nothing,
because this image's libEGL ignores it and loads
`/vendor/lib/egl/libGLES_mesa.so` regardless; and this module's own answer to
`perform(0x40000002)` came back as `drm fd -1 (no stock module to ask)` - the
stock module at `/vendor/lib/hw/gralloc.default.so` is not reachable by `dlopen`
from a HAL in the default linker namespace, so the delegation written for it
never actually ran. That is a real defect and it is not the reason the boot
fails: there is no `/dev/dri` on this machine at all, so the only fd any module
could hand over is -1.

**Then the same image with mesa removed** (`-swgl`, the variant build): SurfaceFlinger
starts, Android reports boot complete, and the desktop draws. That SurfaceFlinger
is the process that loaded this module is an observation, not an inference - the
kernel's own audit log says so, 29 entries in `dmesg` on one boot, beginning:

```
type=1400 audit(...:226): avc: denied { read } for pid=1130 comm="surfaceflinger"
  name="gralloc.sis330.so" ... permissive=1
type=1400 audit(...:227): avc: denied { open } for pid=1130 comm="surfaceflinger"
  path="/system/lib/hw/gralloc.sis330.so" ...
```

and the guest test run on the same configuration is green end to end: module
resolves, `gpu0` opens, alloc/lock/write/unlock/free, `fb0` opens advertising
RGBA_8888 over a 16 bpp node, an 8x8 HW_FB buffer allocates, `post()` returns 0
and the framebuffer's checksum changes.

**Conclusion:** on an image whose EGL is mesa and whose machine has no DRM node,
a gralloc that is not the stock one cannot carry the compositor. This is not
something the module can fix from the inside; it needs either a real DRM node or
an EGL stack that does not go through mesa. The module therefore ships present
but not selected, and the engine work waits for a machine where EGL can
initialize - which is the same machine the probe photo is meant to identify.
The `-swgl` variant is the only configuration measured to boot with the module
selected, and it is built only on purpose (`SIS330_NO_MESA=1`), never as the
normal image.

## What this is and is not

Is: a gralloc0 module that allocates Android graphics buffers in the card's VRAM
and presents frames through the card's 2D engine instead of copying them with the
CPU.

Is not: hardware composition. **Composition stays on SwiftShader.** This image
has no composer service: no composer binary in `/system/bin`, no composer `.ini`
in `/system/etc/init`, and no HWC or composer module in `/system/lib/hw` - the
only things there are gralloc.sis330.so and the audio, camera, gps, lights, power
and keystore modules. `dumpsys SurfaceFlinger` in the guest answers "Can't find
service: SurfaceFlinger". So there is nothing that would load an HWC1 module, and
`HWC2On1Adapter` would have no service to run it in. Building that service needs
an AOSP tree and `hidl-gen`, which this work does not have.

So the claim is the smaller, true one: the composition SurfaceFlinger produces is
still made on the CPU by SwiftShader, but the copy of that composition into the
framebuffer - roughly 1.5 MB per frame at 1024x768x16, on the CPU, every frame -
is done by the engine instead, because the composition target is allocated in
VRAM and the engine blits it in place. That removes a per-frame CPU copy and the
cache damage it does. It does not make the desktop composited by hardware, and
the README should not be read as claiming it does.

Is not: 3D, video decode, or page flips. Video stays CPU-bound because this chip
has no decoder Android can reach.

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

3. **The presentation path inside the same module.** SurfaceFlinger asks gralloc
   for the framebuffer device (`GRALLOC_HARDWARE_FB0`) and posts to it, so the
   module that allocates the composition target also presents it. `post()` asks
   the engine to copy from the buffer's VRAM offset to the visible framebuffer
   when both ends are in VRAM, and does what the image does today otherwise.

   There is no third module. An HWC1 module would have no host in this image: no
   composer service exists to load it (see above). Writing one now would be code
   nothing calls.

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
- **P1b** presentation through the engine: HW_FB buffers allocated in VRAM and
  the per-frame copy into the framebuffer done by the engine in `post()`.
  Composition itself stays with SwiftShader - see "What this is and is not".
- **P1c** prove it on the machine with the card in it. QEMU has no SiS chip, so
  no test here can prove the engine path; the most a QEMU run can say is that the
  module loads, allocates and does not break the software path.
