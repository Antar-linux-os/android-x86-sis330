# Test modules

`sisfb.ko` here is **not** part of the image. It exists so the module can be
tested inside the running system without rebuilding the kernel.

- Built from the android-x86 kernel tree at commit `0676905e8791`
  (4.19.195-android-x86), with the image's own `android-x86_defconfig`.
- vermagic `4.19.195-android-x86-22805-g0676905e8791 SMP preempt mod_unload
  modversions PENTIUMM`, byte-identical to the image's own modules.
- sha256 `48f4529102866b6df013c1200a86dd78e750a53f4257fa8ad452928f43ba8674`.
- GPL-2.0, like the kernel it comes from.

`build.sh` copies it to `/system/etc/sisfb-test.ko` **only** when
`WITH_TEST_MODULE=1`, so it never reaches a published image. Test it in the
guest with `insmod /system/etc/sisfb-test.ko`, then `lsmod` and `dmesg`.
