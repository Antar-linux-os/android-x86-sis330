# What the SiS 330 can and cannot do under Android

Notes collected while building this image, with the evidence for each claim.
They are written down so the next person with this chipset does not have to
repeat the search.

## 1. No Android graphics driver exists for this chip, and none can be written

Android-x86 accelerates only Intel i915 and AMD radeon, through Mesa plus
`drm_gralloc`. Its own technical discussion says no x86 vendor would release
GLES binaries for the chipsets it did not cover, and SiS is not on the list
([android-x86 group](https://groups.google.com/g/android-x86/c/RaIP7qcVitw)).

Writing one would mean implementing `gralloc` and a hardware composer for a
chip whose 2D/3D programming interface was never documented publicly. That is
years of reverse engineering, not a configuration change.

## 2. Software rendering is SwiftShader, chosen automatically

- Android-x86 8.1 release notes: "Support OpenGL ES 2.0 via SwiftShader for
  software rendering on unsupported GPU devices"
  ([releasenote-8-1-r1](https://www.android-x86.org/releases/releasenote-8-1-r1.html)).
- llvmpipe was dropped from Android-x86 from oreo-x86 onwards; the project lead
  switched to SwiftShader because the older Mesa patches no longer applied
  ([Mauro Rossi on the Replicant list](https://www.mail-archive.com/replicant@osuosl.org/msg00701.html)).
- Selection is automatic when no supported GPU is detected
  ([Chih-Wei Huang](https://groups.google.com/g/android-x86/c/4dmACn2ycds)).

Consequence: every pixel Android draws costs CPU time on the same single core
that has to decode video.

## 3. Presentation costs a full frame copy

`gralloc.default` presents through `/dev/fb0`. Its `fb_post` asks for a page
flip; when the framebuffer cannot do one it copies the entire frame:

- <https://android.googlesource.com/platform/hardware/libhardware/+/master/modules/gralloc/framebuffer.cpp>

At 1024x768x32 that is 3.1 MB per frame, at 1280x800x32 it would be 4.1 MB.

## 4. The kernel in 8.1-r6 has no `sisfb`

Checked directly on the release, not assumed:

```
$ 7z x android-x86-8.1-r6.iso -o iso/        # kernel, initrd.img, system.sfs
$ # the kernel is a bzImage: decompress the payload, then look for the driver
$ strings -a vmlinux | grep -c sisfb        -> 0
$ strings -a vmlinux | grep -c vesafb       -> 13   (built in)
$ # from system.img: /lib/modules/4.19.195-android-x86-.../
$ grep -E 'sisfb|fb_sis' modules.dep modules.builtin modules.alias   -> nothing
$ grep uvesafb modules.dep                  -> kernel/drivers/video/fbdev/uvesafb.ko
```

So the display path can only be `vesafb`, the plain VESA framebuffer. `uvesafb`
is present as a module but it needs the `v86d` userspace helper to set a VBE
mode, and `v86d` is not in the image, so it is not usable here.

What that costs: no mode setting, so the panel runs at whatever VBE mode the
boot loader set (1024x768x32 in this image, or whatever `vga=ask` lists), and
no hardware 2D acceleration for fills and copies.

What adding `sisfb` would buy: native 1280x800 and cheaper screen fills. What it
would **not** buy: any 3D, any hardware video decode, or any help for
SwiftShader. Getting it means building a kernel module against this exact kernel
(4.19.195-android-x86) from the Android-x86 kernel tree, which is a separate,
larger job.

## 5. Xv is not reusable

The SiS driver's real strength on Linux - the Xv overlay that makes video
playback cheap on a Pentium 4 - is an **X server** extension. Android's display
stack (SurfaceFlinger, gralloc, hwcomposer) never talks to X, so there is
nothing to carry over. The same is true of the reverse trick: Waydroid, which
runs Android apps on a Linux desktop where the SiS driver does work, needs a CPU
with SSSE3 (roughly 2007 and later), which a Prescott does not have.

## 6. What is left, honestly

- Software rendering (SwiftShader) on one 3 GHz core, presenting through vesafb.
- Software video decode on the same core.
- An expectation, not a measurement: 480p may be watchable, 720p will not.

If you have this hardware and run it, a measurement of `top`, of the frame rate
in a 480p file, and of the time from boot to launcher would be the most useful
thing anyone could add to this repository.
