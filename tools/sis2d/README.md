# sis2d — 2D engine probe for the SiS 330 "Xabre" under Android-x86 8.1

A freestanding 32-bit program that drives the chip's 2D engine from Android
userspace and reports whether it works and how fast it is, plus a `--draw` mode
that puts a text file on the framebuffer for a photograph.

It is a **probe**, not a driver. Nothing here accelerates Android yet; it answers
"can this chip's 2D engine be commanded from Android at all, and is it faster
than the CPU for the same rectangle".

## Build

No libc, no Android headers, no NDK. Any gcc that can emit i386 works:

```sh
gcc -m32 -nostdlib -static -Os -fno-stack-protector -fno-builtin -o sis2d sis2d.c
```

Add `-DFAKE` for a build that simulates a 1024x768x16 device (used to verify the
report layout and the renderer off-hardware; it also dumps `/tmp/probe.ppm`).
`font8.h` is the kernel's 8x8 console font (`lib/fonts/font_8x8.c`), used by the
big-text renderer.

The optional module in `sis330mm.c` (`Makefile.sis330mm`) is a fallback for when
`/dev/mem` is not usable: it exposes BAR1 at mmap offset 0 and BAR0 at offset
0x10000000, and `read()` returns `"mmio_phys vram_phys vram_len"`. It must be
built against the image's kernel (see the kernel notes below).

## Usage

```
sis2d                                        run the probe, print the report
sis2d --draw /data/local/tmp/sis330-probe.log [--secs N]
                                             draw that file on the framebuffer
```

The probe writes its report to `/dev/tty2`, to stdout, and to
`/data/local/tmp/sis330-probe.log`, then draws the same report in large text
straight onto `/dev/fb0` so it can be photographed. `--draw` needs no card, no
`/dev/mem` and no console: it opens `/dev/fb0`, mmaps it, reads the file and draws
it. If the file is missing it draws one line saying so, with the path.

## What the probe does

1. Finds PCI `1039:0330` through `/sys/bus/pci/devices/*/{vendor,device}` and
   reads BAR0/BAR1 from the `resource` file.
2. Maps BAR1 (64 KB of registers) and BAR0 (VRAM) — first through `/dev/mem`,
   falling back to `/dev/sis330` (the optional module).
3. Reads geometry from `/dev/fb0` (`FBIOGET_VSCREENINFO` / `FBIOGET_FSCREENINFO`).
4. Runs a 640x480 solid fill and a 640x240 screen-to-screen copy through the
   engine, verifies the pixels it wrote (three attempts each, so a race with
   SurfaceFlinger cannot fake a failure), and times each against a CPU fill of
   the same rectangle in the same framebuffer (32-bit stores where aligned),
   median of 15 runs.

Output is deliberately short and labelled, because the deliverable is a photo:
PCI id, VRAM size, fb geometry, fb name, MMIO state, engine and CPU microseconds,
the ratio, and ok/WRONG per test.

## How the engine programming was derived

Everything comes from two open sources, both of which program this exact engine
on real hardware; nothing was guessed.

### Registers — `xf86-video-sis` (XLibre fork, GPL)

Repository: <https://github.com/X11Libre/xf86-video-sis>. The register block is
mapped from PCI BAR1 (`sis_driver.c`: `PCI_REGION_BASE(...,1,REGION_MEM)`,
`mmioSize = 64` KB at line 3444, mapped in `SISMapMem` around line 6700).

`src/sis310_accel.h`:

| offset | meaning | line |
|---|---|---|
| `SRC_ADDR` 0x8200 | source base (VRAM offset) | 118 |
| `SRC_PITCH` 0x8204 | source pitch (16-bit) | 119 |
| `AGP_BASE` 0x8206 | colour-depth code, written 16-bit | 120 |
| `SRC_Y` 0x8208 | `(x<<16)|y` | 123 |
| `DST_Y` 0x820C | `(x<<16)|y` | 124 |
| `DST_ADDR` 0x8210 | destination base | 125 |
| `DST_PITCH` 0x8214 | pitch low 16, height high 16 | 126 |
| `RECT_WIDTH` 0x8218 | width low 16, height high 16 | 128 |
| `PAT_FGCOLOR` 0x821C | solid-fill colour | 130 |
| `COMMAND_READY` 0x823C | write the command word here | 139 |
| `FIRE_TRIGGER` 0x8240 | trigger | 140 |
| `Q_BASE_ADDR`/`Q_WRITE_PTR`/`Q_READ_PTR`/`Q_STATUS` 0x85C0-0x85CC | command queue | 173-176 |

Command opcodes and flags, same file: `BITBLT` 0 (36), `COLOREXP` 1,
`MULTIPLE_SCANLINE` 3 (315 only), `LINE` 4, `TRAPAZOID_FILL` 5,
`TRANSPARENT_BITBLT` 6 (42), `ALPHA_BLEND` 7 (43), `GRADIENT_FILL` 0xA,
`STRETCH_BITBLT` 0xB (47), `YUVRGB_BLIT_330` 3; flags `SRCSYSTEM` 0x10 (56),
`SRCAGP` 0x20 (58), `DSTAGP` 0x02000000 (82), `PATFG` 0 (61),
`A_PERPIXELALPHA` 0x00080000 (77).

The X driver's EXA hooks (`src/sis310_accel.c`: `SiSPrepareSolid` 302,
`SiSSolid` 343, `SiSPrepareCopy` 361, `SiSCopy` 410, `SiS315AccelInit` 563) show
the order the registers are written in and how addresses are formed:
`exaGetPixmapOffset(pixmap) + FBOFFSET`, i.e. a VRAM offset. They also show what
is X-specific and has to be replaced: the EXA pixmap manager, `exaGetPixmapPitch`,
DGA, RENDER composite (compiled out), Xv and DRI1.

The packet format for the queue path: 16-byte units of
`(SIS_SPKC_HEADER + register, value)` pairs, `SIS_SPKC_HEADER` 0x16800000
(line 179), written by `SiSWritePacketPart` (line 753) into a VRAM ring whose
base goes to `Q_BASE_ADDR` and whose write pointer is `Q_WRITE_PTR`. Queue mode is
chosen by SR26 bits 7:5 (MMIO 0x20 / VRAM 0x40 / AGP 0x80), programmed in
`sis_driver.c` around lines 9590-9660. The X driver uses the VRAM ring.

### MMIO sequence — `sisfb` (Linux `drivers/video/fbdev/sis/`)

The kernel driver uses **MMIO mode**, which is what sis2d copies, because it needs
no queue setup. `sis_accel.h`: `SiS310SetupPATFG` 333, `SiS310SetupDSTRect` 318,
`SiS310SetupDSTColorDepth` 323 (writes the depth code to `AGP_BASE` as 16-bit),
`SiS310SetupDSTBase` 308, `SiS310SetupDSTXY` 313, `SiS310SetupRect` 328,
`SiS310SetupSRCPitch` 298, `SiS310SetupSRCXY` 303, `SiS310DoCMD` 387 (writes the
command word to `COMMAND_READY`, then `FIRE_TRIGGER` = 0), `SiS310Idle` 284
(polls `Q_STATUS+2` for bit 15 of the upper half, i.e. bit 31 of 0x85CC).

`sis_accel.c`: `SiS310SetupForSolidFill` 251 and `SiS310SubsequentSolidFillRect`
261 (fill), `SiS310SetupForScreenToScreenCopy` 185 and
`SiS310SubsequentScreenToScreenCopy` 204 (copy). Depth codes and command bits:
`sis_main.c` 1106-1117 — `DstColor` 0x0000/0x8000/0xC000 and `SiS310_AccelDepth`
0x00000000/0x00010000/0x00020000 for 8/16/32 bpp; the command word is
`AccelDepth | ROP<<8 | flags`.

ROP values (GXcopy): pattern ROP 0xF0, copy ROP 0xCC — the tables are in
`sis_accel.c` (`sisPatALUConv`, `sisALUConv`), duplicated in `xf86-video-sis`
`src/sis_dac.c` around lines 2033 and 2058.

### What is not used, and why

- `SRCSYSTEM` / `SRCAGP` / `DSTAGP` exist in the register map but **neither open
  driver ever sets them**, so system-memory sources are unproven on this chip.
  Treat all buffers as VRAM offsets.
- The engine has **one colour depth per operation** (`CommandReg` bits 17:16) and
  no 32→16 conversion, so it cannot composite 32-bit ARGB layers into a 16-bpp
  framebuffer.
- `ALPHA_BLEND` exists but the X driver's composite path is compiled out
  (`SiS_HAVE_COMPOSITE` is `#if 0`), and the same file records that trapezoid fill
  hangs the 330 and colour-expand does not work on it. Do not assume blending.
- `STRETCH_BITBLT` and `YUVRGB_BLIT_330` exist and are unused by both drivers.

## Building sisfb / sis330mm for this image's kernel

Kernel: Android-x86 8.1-r6, `4.19.195-android-x86-22805-g0676905e8791`.
Source: <https://github.com/android-x86-mirror/kernel>, branch `kernel-4.19`,
commit `0676905e8791e9a838216e02d4974b2c965e3d4b` (the branch head, and the commit
in the image's vermagic). Config: the tree's
`arch/x86/configs/android-x86_defconfig`.

The image's kernel has `CONFIG_MODVERSIONS=y`, so a loadable module needs the
exact symbol CRCs the kernel was built with. They can be recovered from the
image's own modules: every `.ko` carries a `__versions` section of
`(crc, name)` pairs. Harvesting those from the 2,732 modules in
`/lib/modules/<ver>/` gives a symbol→CRC map, which can be written out as a
`Module.symvers` (`0x<CRC>\t<symbol>\tvmlinux\tEXPORT_SYMBOL`).

Vermagic must come out as
`4.19.195-android-x86-22805-g0676905e8791 SMP preempt mod_unload modversions PENTIUMM`,
which means `CONFIG_LOCALVERSION="-android-x86-22805-g0676905e8791"`,
`CONFIG_LOCALVERSION_AUTO=n`, and `scripts/setlocalversion` pinned to print that
string (a shallow clone has no tags, and a dirty tree appends `+`).

If bison/flex/bc are missing (they were on the machine this was built on), Kconfig
cannot run at all; the workable path is to write `.config` directly, generate
`include/generated/autoconf.h` and `include/config/auto.conf` from it with a small
script, create `include/config/auto.conf.cmd` (`include/config/auto.conf: ;`) and
an empty `tristate.conf` newer than `.config` so `syncconfig` is skipped, generate
`include/generated/timeconst.h` for the configured HZ with a Python port of
`kernel/time/timeconst.bc`, and stub `scripts/genksyms` (only needed for modules
that export symbols).

## Kernel options for native 1280x800x32

`arch/x86/configs/android-x86_defconfig` currently has `CONFIG_FB_VESA=y` (line
5072) and `CONFIG_FB_SIS` unset (line 5108). For native mode:

```
CONFIG_FB_SIS=y
CONFIG_FB_SIS_300=y
CONFIG_FB_SIS_315=y
CONFIG_FB_VESA=y      # keep: the only framebuffer known to work, and QEMU needs it
```

with a boot entry that passes **no `vga=`** (so vesafb never registers) and

```
video=sisfb:mode:1280x800x32
```

For a built-in sisfb the option syntax is `video=sisfb:...` — `sisfb.mode=` is
silently wiped, because `sisfb_init()` (`sis_main.c` 6589) calls
`fb_get_options()` and then `sisfb_setup()`, which starts with
`sisfb_setdefaultparms()`. For the *module* the opposite holds:
`insmod sisfb.ko mode=1280x800x32`.

`1280x800x32` is a real table entry for this engine (`sis_main.h` 265, flagged
`MD_SIS315`), and `DEFAULT_MODE` is index 43 = 800x600x8 (`sis_main.h` 209), so
the mode must always be given explicitly.

## Licences: which source each piece came from

This matters if any of it is reused outside this repository, which is GPL-2.0.

- **The register map and command words** (`SRC_ADDR` 0x8200 and the rest, the
  opcodes, the flags) come from `xf86-video-sis`, `src/sis310_accel.h`. That file
  is **BSD-3-Clause**, Copyright (C) 2001-2005 Thomas Winischhofer: redistribution
  is permitted provided the copyright notice and three conditions travel with it,
  the third being that the author's name is not used to endorse the result. It
  contains no GPL clause. `src/sis310_accel.c` and `src/sis_driver.c` in the same
  tree are under the same BSD-3 terms, and `COPYING` is that BSD text plus an
  X11/MIT-style grant for the 1998/1999 parts.
- **The MMIO write sequence** as described above (`SiS310SetupPATFG`,
  `SiS310DoCMD`, `SiS310Idle` and friends) is described from the **kernel's**
  `drivers/video/fbdev/sis/sis_accel.c`, which is **GPL-2-or-later only**. That is
  compatible with this repository, which is GPL-2.0, and it is not compatible
  with a separately licensed module. The same sequence exists in BSD form in the
  X driver: `SiSSolid` calls `SiSSetupDSTXYRect`, `SiSSetupDSTBaseDoCMD` and
  `SiSIdle`, and `SiSIdle` is the same poll of `Q_STATUS+2` for 0x8000. Anything
  meant to ship under another licence should be derived from there instead.
- **The mode-setting tables** (`init301.c`, `310vtbl.h`, `oem310.h` and the rest
  of that family) are dual-licensed: their header applies the GPL-2-or-later
  terms "if distributed as part of the Linux kernel" and the BSD terms otherwise.
  Nothing here uses them.

## Who draws the report on screen

One drawer, not two. `sis2d` owns the drawing: the probe draws its own report
when it finds the card, and `--draw` draws the log when it does not, both
straight to `/dev/fb0`. The shell in `/etc/init.sh` only calls it and then stops
SurfaceFlinger so the frame stays.

The one shell-side fallback left is the HTML page opened in the image's viewer,
and it runs only when the binary itself cannot run (no `/dev/fb0`, `--draw`
returns non-zero). It is the last resort, not a second implementation.

`files/test/sis2d-probe` is this source compiled with the command above and
nothing else: `gcc -m32 -nostdlib -static -Os -fno-stack-protector -fno-builtin`
reproduces it byte for byte (sha256 `81057b09c6fcf18db4fe3966036dcdf391d51b9d43d2020310953286af7d6413`).

## Status

Verified: the program runs, reports "no SiS 330" cleanly on a machine without the
card, the report layout and the renderer were diffed pixel-for-pixel against a
reference implementation (0 differing pixels), and the `--draw` and missing-file
paths were checked visually.

Not verified (needs the chip): the engine accepting these commands, the timings,
and the pixel readback.

## Scripts in `kernel/`

- `harvest_versions.py <dir-of-ko>` — writes a `Module.symvers` from the CRCs in
  installed modules (see "Building sisfb" above).
- `gen_config_headers.py <outdir> <config>` — writes `autoconf.h`, `auto.conf`
  and the files that stop make from running `syncconfig`, so a module can be
  built on a machine with no bison/flex.
- `gen_timeconst.py` — the Python port of `kernel/time/timeconst.bc` used to
  produce `include/generated/timeconst.h` for HZ=1000.
