## A test image for the SiS 330 (Xabre) machine - two photographs

**This is a test image, not a finished release.** It exists to answer two
questions in one burn, so the machine only has to be written to once.

**Nothing in it is proven on a real SiS 330.** Everything measured so far was
measured under emulation, and QEMU has no SiS chip: it cannot run the 2D engine,
it cannot say what the card's VBIOS offers, and it cannot say whether the
picture on that machine is right.

### What it is

An unofficial repack of the official Android-x86 8.1-r6 32-bit image, set up for
a Pentium 4 Prescott with a SiS 330 "Xabre". Android has no driver for this chip,
so it renders with SwiftShader on the CPU and presents through a VESA framebuffer
at 16 bits per pixel. It boots, and it is not fast.

### The two entries that matter

| Entry | What it does |
|---|---|
| **PROBE: graphics card test** - the default | Runs by itself if you touch nothing. It loads a small kernel module, reaches the card's register window, issues a 2D command, draws a report straight to the screen and stops Android so the report stays. **Photograph that report.** |
| **Live: list VESA modes this card offers (vga=ask)** | Lists the display modes the card's own VBIOS reports, with their numbers and bit depths. **Photograph that list.** It needs no probing and writes nothing. |

The other entries are the normal ones from this repack: the 16-bit desktop, an
800x600 fallback, a Radeon entry for a card swap, and the plain live boot.

### What the two photographs answer

1. The probe report says whether the card's 2D engine can be reached and driven
   from Android at all - the whole project depends on that answer.
2. The mode list says whether the card offers a real 32 bits per pixel mode at
   1024x768 or at 1280x800. That decides whether the 2D engine can ever do the
   per-frame copy on this machine, because at 16 bits per pixel it cannot: the
   engine has one depth per operation, and a 16-bit framebuffer needs a
   conversion the engine cannot do.

### What this image does not contain

It does **not** contain the gralloc driver that was being written for this chip.
That driver is not in this image at all, by choice: it was measured to end the
boot on this Android version unless the image's EGL stack is changed, and
changing the EGL stack would break other machines. It is not being shipped until
it can be selected without risking a boot.

### Supersedes

This image supersedes **v0.3.0-probe**. If the earlier one was already written to
a stick, write this one instead; it has the same probe and adds the mode list
entry, and its boot menu now draws properly and names the probe entry as the
default.

### Measured, on this build, under emulation only

| | |
|---|---|
| Boot menu | draws, every label readable, probe entry is the default |
| Default entry, untouched | runs the probe by itself and leaves the report on screen |
| Boot to desktop (16-bit entry) | Android reports boot complete; Taskbar comes up as home |
| Picture | `vesafb: mode is 1024x768x16, linelength=2048`, one correct image, no tiling |

The timings in earlier notes were measured on emulated cores and are a guide, not
a promise; this machine's memory and AGP path are nothing like a host's.
