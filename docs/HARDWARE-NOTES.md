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
[GRAPHICS-ROADMAP.md](GRAPHICS-ROADMAP.md) lays out each layer, what it would
have to do, what already exists for the 2D engine, and what is missing for 3D.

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

## 7. Why Taskbar is asked for as home, and Launcher3 stays

Android-x86 8.1-r6 ships two activities that declare `android.intent.category.HOME`:
Launcher3 and Taskbar (`com.farmerbb.taskbar.androidx86`, a build of farmerbb's
Taskbar for Android-x86). With two candidates and no stored default, the first
boot lands in `android/com.android.internal.app.ResolverActivity`, the "choose
home app" dialog, and stays there until somebody picks one.

The obvious fix is to delete one of them. The owner of this build asked for
Launcher3 to be kept, so the repack asks for Taskbar as the default instead:
`/etc/init.sh` runs

    cmd package set-home-activity com.farmerbb.taskbar.androidx86/com.farmerbb.taskbar.activity.HomeActivity

at every boot, and logs the exit status plus the result of
`cmd package resolve-activity` for the HOME intent to
`/data/local/tmp/sis330-boot.log`. That command does exist in this build
(`PackageManagerShellCommand` in `services.jar` carries `set-home-activity`), but
existing is not the same as taking effect, so the boot test reads the log back
and the release notes report which happened.

What this cannot fix: on the live image `/data` is a tmpfs, so whatever is
stored about a default home is gone at the next boot. A choice made by hand in
the dialog is remembered only on an installed system.

The observed failure that started this is in the repository's history: the screen
settled at 643 s on the resolver with a SystemUI "isn't responding" dialog over
it, and a pixel-only heuristic called that a launcher.

## 8. Why Google services are not in the image

The base image carries the Google account layer: GmsCore, GoogleServicesFramework,
GoogleLoginService, GoogleBackupTransport, GoogleFeedback, GooglePartnerSetup,
Phonesky (Play Store), SetupWizard, Velvet (search) and two sync adapters. On one
Prescott core with 768 MB, Play Services alone is a large part of the first-boot
load, and none of it works usefully without a Google account.

They are removed. What deliberately stays:

| kept | why |
|---|---|
| `GooglePackageInstaller` (`com.android.packageinstaller`) | it is the package installer; without it nothing can be sideloaded |
| `WebViewGoogle` (`com.google.android.webview`) | it is the only WebView provider in the image |
| `FusedLocation` (`com.android.location.fused`) | AOSP, not Google |
| `ProxyHandler` (`com.android.proxyhandler`) | AOSP, not Google |
| `GoogleExtServices` / `GoogleExtShared` | Google builds of platform components, not account services |

Apps that require Play Services will refuse to run. That is a stated
consequence, not a bug.

## 9. Why the settings need a boot hook

`ro.sf.lcd_density` and `ro.config.low_ram` live in `build.prop`, which is on
the read-only system image and applies on every boot by itself. Everything in
`Settings.Global`, `Settings.Secure` and `Settings.System` does not: those rows
live in `/data/data/com.android.providers.settings/databases/settings.db`, and on
the live image `/data` is a tmpfs. A value set by hand is gone at the next boot.

Android-x86 runs `/etc/init.sh bootcomplete` once Android reports boot complete,
so the repack appends a `sis330_boot_complete` function to that script and calls
it from `do_bootcomplete`. It writes each command's result and the read-back
values to `/data/local/tmp/sis330-boot.log`, which is also the only place the
guest's own uptime at boot-complete is recorded.

The "background process limit" that Developer options offers is not reachable
from a shell on 8.1: the switch calls `ActivityManager.setProcessLimit()`
through binder and there is no `cmd`/`am` equivalent. What the hook sets instead
is `activity_manager_constants` with `max_cached_processes=4`, which the activity
manager does read and does apply, plus `ro.config.low_ram` for the wider
behaviour.
