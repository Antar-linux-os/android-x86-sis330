# A graphics driver for the SiS 330 "Xabre": what it would take

This document is a map, not a plan with a date on it. It exists because somebody
will ask again, and because the honest answer ("nobody can write this in a
week") is useless unless it comes with the list of what is missing and where the
pieces would go.

It is written against one specific target: an **Android-x86 8.1 (32-bit)** image
on a **Pentium 4 Prescott** with a **SiS 330 "Xabre"** (PCI `1039:0330`, RV635-era
naming does not apply here, this is SiS's own core), 768 MB of RAM, an AGP slot
and a 1280x800 panel.

Nothing below claims that this will be done. Several sections say, with reasons,
why it probably will not.

---

## 1. What exists today, by name

### 1.1 The X driver: `xf86-video-sis`

Maintained fork: <https://github.com/X11Libre/xf86-video-sis> (the X.org original
was dropped from Debian in 2013 and is not in Debian 13). The source is a single
flat `src/` directory. The files that matter for the Xabre:

| file | what it is |
|---|---|
| `src/sis_driver.c` | chip detection and everything else. `PCI_CHIP_SIS330` maps to the string `"SIS330(Xabre)"`; detection sets `ChipType = SIS_330` and `ChipFlags |= SiSCF_XabreCore | SiSCF_MMIOPalette`. The whole 315/330 family is handled under `VGAEngine == SIS_315_VGA`. |
| `src/sis310_accel.c` | the 2D acceleration for the 315/330 engine, written against EXA: `SiSPrepareSolid`/`SiSSolid`, `SiSPrepareCopy`/`SiSCopy`, `SiSCheckComposite`/`SiSComposite`, `SiSUploadToScratch`. The engine is driven by writing command packets: `SiSWriteBlitPacket()` pushes twenty `CARD32`s through `SiSWritePacketPart()` into MMIO and then waits on the write pointer. |
| `src/sis_video.c` | the Xv overlay, and the single most useful thing this chip does. Its header says it plainly: "Xv driver for SiS 300, 315 and 330 series", with per-chip overlay register ranges (SiS315 and later have the full register range and one overlay used for both outputs). |
| `src/sis_dri.c` | a DRI1 hook, with separate branches for `SIS_300_VGA` and `SIS_315_VGA`. This is the path that would hand 3D to a Mesa driver. There is no such Mesa driver, so in practice this code is dead weight (see 1.4). |
| `src/init301.c`, `src/310vtbl.h`, `src/oem310.h` | the mode-setting tables for the 315/330 family, shared with the kernel's sisfb. |

So: for 2D fills, 2D copies and Xv overlay, the register-level knowledge for the
Xabre **exists in public source**. That is the single most encouraging fact in
this document, and it is worth being precise about what it covers: solid fills,
screen-to-screen copies, and the video overlay. Not blending, not 3D, not the
command stream that a GL driver would need.

### 1.2 `sisfb`, the kernel framebuffer driver

Source: `drivers/video/fbdev/sis/` in the Linux kernel (`sis_main.c`,
`sis_accel.c`, `init.c`, `init301.c`, and the same `300vtbl.h`/`310vtbl.h`/
`oem310.h` tables). Documentation:
<https://docs.kernel.org/fb/sisfb.html>, which lists support for "SiS 330 series:
SiS 330 ("Xabre"), (M)760".

What it does: mode setting through the same VBIOS tables, a framebuffer, and 2D
acceleration through the same engine the X driver uses. What it does not do: it
is an fbdev driver, not DRM/KMS. It exposes `/dev/fb0`, no `/dev/dri/card0`, no
GEM, no atomic modesetting, no fences. It also cannot coexist with `vesafb`.

**It is not in the image this document is about.** The kernel is
`4.19.195-android-x86`; its module tree has `uvesafb.ko` but no `sisfb` and no
`fb_sis`, and the driver is not built into the kernel either (checked by name
against the release). So the Android image has `vesafb` and nothing else.

### 1.3 The legacy SiS DRM driver

The kernel once carried `drivers/gpu/drm/sis/` (DRI1 era: a memory manager and
command submission for the SiS 300/315 family). It is present in v6.1, gone by
v6.6, and it was **never a KMS driver**: no CRTCs, no connectors, no atomic
modesetting, so Android's DRM-based paths could not have used it even when it
existed. It is also not built into this image's 4.19 kernel.

### 1.4 Mesa

Mesa had a SiS DRI driver: `src/mesa/drivers/dri/sis/` exists at tag `mesa-7.11`
and is gone by `mesa-8.0`. Its `sis_context.h` declares exactly three chips:

```
#define PCI_CHIP_SIS300   0x0300
#define PCI_CHIP_SIS630   0x6300
#define PCI_CHIP_SIS540   0x5300
```

That is the SiS 300 series. The Xabre core (`0x0325`/`0x0330`) is not there, and
no current Mesa tree has any SiS driver at all
(<https://gitlab.freedesktop.org/mesa/mesa/-/tree/main/src/gallium/drivers>
contains r300, r600, radeonsi, i915, iris, nouveau, llvmpipe and so on, and no
SiS). So: **no public source tree has ever contained a 3D driver for the Xabre
core.** The 3D that existed on Linux for SiS was for the older 300-series core,
and it was deleted in 2011-2012.

### 1.5 What the Android image actually uses

`vesafb` at 1024x768x16, `gralloc.default` (the AOSP fallback gralloc, which
allocates plain memory and `memcpy()`s the frame into `/dev/fb0`), SwiftShader
for GLES, and SurfaceFlinger composing on the CPU. That is the whole stack. It
works, and it is the reason the machine is slow rather than broken.

The image also carries, unused on this hardware: `radeon.ko`, `amdgpu.ko`,
`i915.ko`, `nouveau.ko`, `virtio_gpu`, `vmwgfx`, `Mesa r600/radeonsi/r300/i915`,
`gralloc.drm.so` and `hwcomposer.drm.so`. Those are the parts a Radeon card
would use. They are also the parts that show what a working accelerated Android
path looks like on this exact image, which is useful when reading the rest of
this document.

---

## 2. What Android needs, layer by layer

Android 8.1 on x86 wants four things, bottom up. Each one is a separate project
with its own interface and its own source of truth.

### 2.1 A DRM/KMS kernel driver

**Interface:** the DRM subsystem's KMS API. A driver registers a `struct
drm_driver`, then CRTCs, encoders, connectors and planes, and implements atomic
commits (`atomic_check`/`atomic_update`), plus GEM object allocation and, for
scanout, framebuffer objects.

**Where the definition lives:** `drivers/gpu/drm/` in the kernel, and
`Documentation/gpu/drm-kms.rst` and `Documentation/gpu/drm-internals.rst`. The
simplest complete examples to read are `drivers/gpu/drm/tiny/` (`bochs`,
`cirrus`, `simpledrm`).

**What it would have to do for this chip:** take the mode-setting tables that
`sisfb` and `xf86-video-sis` already contain (`init301.c` and friends), express
them as CRTC/encoder/connector operations, allocate VRAM through GEM (the chip
has a fixed local memory window; AGP aperture and VRAM are separate apertures,
which is the awkward part), and provide the 2D engine as either a plane or, more
simply, as accelerated framebuffer fill/copy.

**Status:** does not exist for this chip in any form, public or private, for any
kernel. This is the piece with the most prior art to copy from (the mode tables
are already in the kernel tree, in `fbdev/sis`) and the least research risk.

### 2.2 gralloc

**Interface:** the HAL module `gralloc_module_t` / `alloc_device_t` in
`hardware/libhardware/include/hardware/gralloc.h`, and the newer
`gralloc1_device_t` in `gralloc1.h`
(<https://android.googlesource.com/platform/hardware/libhardware/+/master/include/hardware/gralloc.h>).
Android 8.1 supports both; the image's `gralloc.default` is the gralloc0 shape.

**What it would have to do:** allocate a buffer that the display engine can scan
out (contiguous physical memory, or a VRAM offset), hand its handle to
SurfaceFlinger, and support `lock`/`unlock` so the CPU can touch it. With a DRM
driver in place, this is mostly a matter of importing GEM handles and creating
DRM framebuffers: the pattern is in Android-x86's own `gralloc.drm.so`.

**Status:** the module exists in the image but has nothing to talk to, because
there is no `/dev/dri/card0` on this hardware.

### 2.3 hwcomposer

**Interface:** HWC2, `hwc2_device_t` and its function table, in
`hardware/libhardware/include/hardware/hwcomposer2.h`, served over the HIDL
interface `android.hardware.graphics.composer@2.1`
(<https://android.googlesource.com/platform/hardware/interfaces/+/master/graphics/composer/2.1/>).
The HIDL service loads a module named `hwcomposer.<ro.hardware>.so`.

**What it would have to do:** accept a list of layers per frame, decide which of
them the display hardware can show directly (overlay planes) and which must be
composed by the GPU, then program the hardware and return release fences.
`drm_hwcomposer` (the implementation the image carries as `hwcomposer.drm.so`)
does this by mapping layers onto KMS planes and falling back to GPU composition
for the rest.

**Status:** same as gralloc. Present, unusable, waiting for a KMS device. Note
that the Xabre has one overlay (used for video), so even with a perfect HWC most
frames would be GPU-composed. The win would be the video path and page flips,
not a general compositing win.

### 2.4 A GLES driver: a Gallium driver for the Xabre 3D core

**Interface:** Gallium3D. A driver implements `struct pipe_screen` and
`struct pipe_context` (`src/gallium/include/pipe/p_context.h`), a winsys that
allocates and submits buffers through the kernel driver, and a compiler from
Gallium's TGSI/NIR to the chip's instruction set.

**Where to look:** `src/gallium/drivers/r300` is the closest analogue by era and
capability (an undocumented-at-the-time DX8/DX9-class part, reverse engineered);
`src/gallium/drivers/r600` is the analogue for the "we have some documentation"
case. On Android-x86 the result is built into `gallium_dri.so` and reached
through `libGLES_mesa.so` plus `gralloc`.

**What it would have to do for this chip:** program a 3D pipeline whose register
map, packet format, shader ISA and state model are **not documented anywhere
public**. This is not a port. It is a reverse-engineering project with no
starting documentation.

**Status:** nothing exists. See section 4.

---

## 3. The order, and why that order

1. **Kernel DRM/KMS driver, with the 2D engine.** Nothing above it can be built
   or even smoke-tested without a `/dev/dri/card0` that can allocate memory and
   flip a framebuffer. It is also the only layer whose inputs already exist in
   public source (the mode tables and the 2D packet format), so it is the layer
   where progress is measurable. And it pays for itself immediately: native
   1280x800 without VESA guesswork, real page flips instead of a full-frame
   `memcpy` per frame, and hardware fills and copies instead of the CPU doing
   them.
2. **gralloc on top of it.** Small, well-defined, and testable on its own (a
   test allocation, a test scanout). Everything above consumes gralloc handles,
   so it has to be right before HWC is worth writing.
3. **hwcomposer.** Needs gralloc handles and KMS planes. It can degrade to
   client composition, so it is safe to land early and improve, and it is what
   makes the video overlay usable from Android.
4. **Gallium, last and only if the 3D core gets understood.** It needs the
   kernel driver for memory and submission, gralloc for render targets, and a
   complete reverse-engineering effort for the core itself. Attempting it first
   would produce a driver that cannot be tested.

Put differently: 1 through 3 are engineering with known interfaces. 4 is
research with an unknown outcome. Do not let 4 block 1 through 3.

---

## 4. What is genuinely unknown

- **The 3D register set and command stream.** SiS published no programming
  manual for the Xabre. The X driver touches only 2D and Xv. The Windows driver
  is the only complete description of the 3D engine that exists, and it is a
  binary.
- **The shader ISA.** A DX8.1-class part has vertex and pixel shader hardware
  with its own instruction encoding. Nothing public describes it.
- **Whether the 2D and 3D engines share a command ring.** The X driver writes
  2D packets through `SiSWritePacketPart()` and waits on a write pointer; whether
  3D commands are the same ring with different opcodes, or a second engine, is
  not documented. This is the first thing anyone attempting the work would have
  to establish, because it decides whether the 2D driver can be extended or
  whether a second submission path is needed.
- **AGP behaviour.** This is an AGP part on a 2003-era board. GART, the AGP
  aperture and the chip's own VRAM aperture interact, and the existing drivers
  handle this in chip-specific ways that are only partly documented in comments.
- **Test hardware.** There is one machine. If a change hangs the display, the
  only console is the serial port, and a second card to fall back to may not be
  available in the same board.
- **What "supported" would even mean.** Even a complete driver would run this
  chip at a fraction of what SwiftShader does on a modern CPU, but on a 2.8 GHz
  single-core Prescott the comparison is different: the chip's fixed-function
  pipeline would very likely beat a CPU rasteriser on the same core. That is an
  argument for the work, not evidence that it would succeed.

If anyone does attempt the 3D core, the only known starting technique is to
trace the Windows XP driver's command stream against the hardware (a second
machine with a logic analyser, or an instrumented driver), then reproduce it.
That is how several other drivers of that era began. It is slow, it needs
hardware nobody has spare, and the legal position of tracing a vendor binary
depends on the licence and the jurisdiction, which is a question for a lawyer
before it is a question for a programmer.

---

## 5. The cost, and why nobody has done it

An estimate, with its reasoning shown, because a number without reasoning is
worse than no number:

- **KMS plus 2D (layer 1):** the largest piece of ordinary engineering here.
  Mode tables already exist; the driver skeleton is well-trodden. Order of
  months for someone who has written a DRM driver before, and considerably
  longer for someone learning on the job.
- **gralloc and hwcomposer (layers 2 and 3):** weeks each, given a working KMS
  driver, mostly adapting the DRM-backed implementations that already exist.
- **Gallium driver (layer 4):** unbounded until the command stream is
  understood. Comparable efforts (r300, nouveau) took years with more than one
  developer, some documentation, and thousands of testers. This has one machine
  and no documentation.

**Why nobody has done it:** the chip was a low-volume, short-lived budget part
from a vendor that left the graphics business (SiS spun its graphics division
out as XGI in 2003, and XGI was absorbed in 2010). There is no user base to
justify the work, no vendor to fund it, no documentation to shorten it, and the
one thing the chip was good at (cheap 2D and video overlay on Windows XP) is
exactly the thing Android cannot use, because Android has no X server and no
Xv.

That is the honest reason. It is not that nobody thought of it.

---

## 6. What is actually worth doing, if anything is

In order of value per unit of work, for this specific machine:

1. **Build `sisfb` as a module for the image's kernel.** It would give native
   1280x800 and hardware 2D fills and copies under Android, without a DRM
   driver. It cannot coexist with `vesafb`, so it is an either/or boot choice,
   and it does not give page flips or overlays to Android, but it is a
   contained, testable piece of work against a kernel tree that already has the
   driver in it.
2. **A KMS driver with only a primary plane and the 2D engine.** Gets the DRM
   interface, real page flips, and makes `gralloc.drm` and `hwcomposer.drm`
   meaningful. Does not need the 3D core at all.
3. **Nothing.** Which is what has happened for twenty years, and which is a
   defensible answer given the cost above.

What is **not** worth doing: attempting the Gallium driver first, or promising a
date for any of it.

---

## 6b. The kernel rebuild for a native mode (P2, not started)

Measured here, not assumed: `vesafb` is built into this kernel and there is no
module to blacklist, so a module cannot take the display away from it; and a
boot entry with no `vga=` and no framebuffer driver never finishes starting
Android (the guest asks for a reboot at about 346 s, so the boot-complete hook
never runs). A native 1280x800x32 display therefore needs a kernel with the SiS
framebuffer built in, not another module.

Config, on the kernel tree at branch `kernel-4.19`, commit `0676905e8791`:

    CONFIG_FB_SIS=y
    CONFIG_FB_SIS_300=y
    CONFIG_FB_SIS_315=y

`CONFIG_FB_VESA=y` and `CONFIG_FB_EFI=y` stay as they are. Turning vesafb off
would remove the only framebuffer known to work, and an image like that cannot be
booted in the emulator at all, because QEMU has no SiS chip for sisfb to bind.

Menu: the existing `vga=791` entry is untouched, and one new entry carries no
`vga=` and no `nomodeset`, ending in `video=sisfb:mode:1280x800x32`. With no
`vga=` vesafb never registers and the built-in sisfb takes `fb0`.

Two syntaxes for two builds, and they are not interchangeable. A **built-in**
sisfb takes its mode from the kernel's `video=` string, because `sisfb_init`
calls `fb_get_options` and then `sisfb_setup`, which begins with
`sisfb_setdefaultparms` and wipes anything passed as `sisfb.mode=`. A **module**
build takes it as `insmod sisfb mode=1280x800x32`.

Checks on that entry before any probe run, one command each:

    cat /sys/class/graphics/fb0/name            # expect sisfb
    cat /sys/class/graphics/fb0/virtual_size    # expect 1280,800
    cat /sys/class/graphics/fb0/bits_per_pixel  # expect 32
    cat /sys/class/graphics/fb0/stride          # expect 5120
    dmesg | grep -i sisfb

What a failure means: "Unable to reserve framebuffer memory" means a `vga=` leaked
into that entry; "Invalid mode" means try `mode=1280x800x24`, then
`mode=1024x768x32`; `fb0` at 800x600x8 means the parameter did not arrive as
`video=sisfb:mode:...`.

The probe report prints the framebuffer geometry and bits per pixel, so running
the probe on that same entry makes one photograph prove both the mode and the
engine numbers.

Estimated cost in the pipeline: a shallow clone plus a defconfig build is roughly
20 minutes on a two-core runner, so one round trip is about 35-45 minutes
including a boot test; 3-5 round trips is the realistic range. No money, mostly
waiting.

The 32 bpp argument for the composition work is a reason to try, not something
measured: the probe measures fills and copies and never touches ARGB layer
compositing.

---

## 7. Sources checked for this document

- `xf86-video-sis` (XLibre fork): file list, `sis_driver.c` chip table
  (`PCI_CHIP_SIS330` / `SiSCF_XabreCore`), `sis310_accel.c` EXA entry points and
  `SiSWriteBlitPacket`, `sis_video.c` header, `sis_dri.c` engine branches.
- Linux `drivers/video/fbdev/sis/`: file list; <https://docs.kernel.org/fb/sisfb.html>
  for the supported-chip list.
- `drivers/gpu/drm/sis/`: present at v6.1, absent at v6.6, absent from main.
- Mesa: `src/mesa/drivers/dri/sis/` at `mesa-7.11`, gone at `mesa-8.0`;
  `sis_context.h` PCI ids; current `src/gallium/drivers` has no SiS driver.
- The image itself: kernel module tree for `4.19.195-android-x86` (no `sisfb`, no
  `drm/sis`), the `drm` module list that is present, `gralloc.drm.so`,
  `hwcomposer.drm.so`, and `gallium_dri.so`'s driver list.
- AOSP interfaces: `hardware/libhardware/include/hardware/gralloc.h`,
  `gralloc1.h`, `hwcomposer2.h`, and `hardware/interfaces/graphics/composer/2.1/`.

Where a statement above is an estimate rather than a checked fact, it says so.
