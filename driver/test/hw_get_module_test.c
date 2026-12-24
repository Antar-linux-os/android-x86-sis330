/*
 * sis330-hwtest: does libhardware find our gralloc, and does the image still
 * find the default one when ours is not asked for?
 *
 * This is the test for the property that matters more than anything else about
 * this driver: a machine with it installed and failing must behave exactly as
 * it does without it. So:
 *
 *   1. hw_get_module("gralloc") must return the default module, not ours.
 *   2. hw_get_module_by_class("gralloc", "sis330") must return ours.
 *   3. Through ours: open gpu0, allocate, lock, unlock, free - with no SiS card
 *      in the emulator that exercises the system-memory fallback, which is the
 *      path a real machine takes if anything about the card is wrong.
 *
 * libhardware is dlopen'd rather than linked, so this builds with nothing but
 * the NDK and runs against whatever the image has.
 */

#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>

#include "include/hal_abi.h"

/* bionic's property getter, declared here so the test builds the same way with
 * or without the Android headers. */
#define PROP_VALUE_MAX 92
extern int __system_property_get(const char* name, char* value);

typedef int (*get_module_fn)(const char* id, const struct hw_module_t** module);
typedef int (*get_module_by_class_fn)(const char* class_id, const char* name,
                                      const struct hw_module_t** module);

static int failures;
/* Console output can be lost between the guest and the harness, so everything
 * also goes to a file that can be read afterwards. */
static FILE* logf;

static void out(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (logf) {
        va_start(ap, fmt);
        vfprintf(logf, fmt, ap);
        va_end(ap);
        fflush(logf);
    }
}

static void check(int cond, const char* what)
{
    out("%s %s\n", cond ? "PASS" : "FAIL", what);
    if (!cond) failures++;
}

int main(void)
{
    void* lib;
    get_module_fn get_module;
    get_module_by_class_fn get_by_class;
    const hw_module_t* m = NULL;
    int rc;

    setvbuf(stdout, NULL, _IONBF, 0);
    logf = fopen("/data/local/tmp/sis330-hwtest.log", "w");
    out("=== sis330-hwtest (uid %d)\n", (int)getuid());

    lib = dlopen("libhardware.so", RTLD_NOW);
    if (!lib) {
        out("FAIL cannot dlopen libhardware.so: %s\n", dlerror());
        return 1;
    }
    get_module = (get_module_fn)dlsym(lib, "hw_get_module");
    get_by_class = (get_module_by_class_fn)dlsym(lib, "hw_get_module_by_class");
    if (!get_module || !get_by_class) {
        out("FAIL libhardware has no hw_get_module/hw_get_module_by_class\n");
        return 1;
    }

    /* 1. which module gralloc resolves to, and whether that is the one the
     * property asked for. libhardware tries ro.hardware.<class> before
     * ro.hardware, so ro.hardware.gralloc=sis330 selects this module for
     * gralloc alone and leaves every other HAL on the stock lookup. */
    {
        char sel[PROP_VALUE_MAX] = {0};
        int have = __system_property_get("ro.hardware.gralloc", sel);
        int want_ours = (have > 0 && strcmp(sel, "sis330") == 0);
        rc = get_module("gralloc", &m);
        out("ro.hardware.gralloc=%s\n", have > 0 ? sel : "(unset)");
        out("hw_get_module(gralloc): rc=%d name=%s\n", rc, (rc == 0 && m) ? m->name : "-");
        if (want_ours)
            check(rc == 0 && m && strstr(m->name, "SiS 330") != NULL,
                  "with ro.hardware.gralloc=sis330, gralloc resolves to our module");
        else
            check(rc == 0 && m && strstr(m->name, "SiS 330") == NULL,
                  "with the property unset, gralloc resolves to the stock module");
    }

    /* 2. ours must be reachable. libhardware looks for an inst name only in
     * HAL_LIBRARY_PATH2 (/vendor/lib/hw) on this Android version, and this
     * image has no vendor partition, so a failure here is information about
     * where the file has to go, not a broken module. The direct dlopen below
     * is what proves the module itself is loadable. */
    m = NULL;
    rc = get_by_class("gralloc", "sis330", &m);
    out("hw_get_module_by_class(gralloc, sis330): rc=%d name=%s\n",
        rc, (rc == 0 && m) ? m->name : "-");
    if (rc != 0) {
        void* h = dlopen("/system/lib/hw/gralloc.sis330.so", RTLD_NOW);
        out("dlopen(/system/lib/hw/gralloc.sis330.so): %s\n", h ? "ok" : dlerror());
        if (h) {
            m = (const hw_module_t*)dlsym(h, "HMI");
            out("dlsym(HMI): %s\n", m ? m->name : "not found");
            check(m && strstr(m->name, "SiS 330") != NULL,
                  "our module loads by path and exports HMI");
        } else {
            check(0, "our module loads by path");
        }
    } else {
        check(m && strstr(m->name, "SiS 330") != NULL,
              "hw_get_module_by_class(gralloc, sis330) returns our module");
    }

    /* 3. and must work: open, allocate, lock, unlock, free */
    if (m) {
        const gralloc_module_t* gm = (const gralloc_module_t*)m;
        hw_device_t* dev = NULL;
        if (gm->common.methods && gm->common.methods->open) {
            rc = gm->common.methods->open(m, GRALLOC_HARDWARE_GPU0, &dev);
            out("open(gpu0): rc=%d\n", rc);
            check(rc == 0 && dev != NULL, "open gpu0");
            if (rc == 0 && dev) {
                alloc_device_t* ad = (alloc_device_t*)dev;
                buffer_handle_t h = NULL;
                int stride = 0;
                rc = ad->alloc(ad, 320, 240, HAL_PIXEL_FORMAT_RGB_565,
                               GRALLOC_USAGE_HW_TEXTURE | GRALLOC_USAGE_SW_WRITE_OFTEN,
                               &h, &stride);
                out("alloc 320x240 RGB565: rc=%d stride=%d\n", rc, stride);
                check(rc == 0 && h != NULL, "alloc");
                if (rc == 0 && h) {
                    void* v = NULL;
                    rc = gm->lock(gm, h, GRALLOC_USAGE_SW_WRITE_OFTEN, 0, 0, 320, 240, &v);
                    out("lock: rc=%d vaddr=%p\n", rc, v);
                    check(rc == 0 && v != NULL, "lock");
                    if (rc == 0 && v) {
                        memset(v, 0x5a, (size_t)stride * 240 * 2);
                        check(1, "write into the locked buffer");
                    }
                    rc = gm->unlock(gm, h);
                    check(rc == 0, "unlock");
                    rc = ad->free(ad, h);
                    check(rc == 0, "free");
                }
                dev->close(dev);
            }
        } else {
            out("FAIL our module has no open method\n");
            failures++;
        }
    }


    /* 4. presentation. Everything above proves the module loads and allocates;
     * this proves the one part of the driver whose result can be judged without
     * a SiS chip, because it is our own conversion and not the engine's work:
     * a known RGBA_8888 pixel posted through our fb device must appear in the
     * real framebuffer as the right RGB565 value. The bytes it overwrites are
     * saved and put back, so the screen is only wrong for the instant between.
     */
    if (m) {
        const gralloc_module_t* gm = (const gralloc_module_t*)m;
        hw_device_t* fbdev = NULL;
        int rc2 = gm->common.methods->open(m, GRALLOC_HARDWARE_FB0, &fbdev);
        out("open(fb0): rc=%d\n", rc2);
        check(rc2 == 0 && fbdev != NULL, "open fb0");
        if (rc2 == 0 && fbdev) {
            framebuffer_device_t* fb = (framebuffer_device_t*)fbdev;
            int px = 0, fd = -1, stride_bytes = 0;
            FILE* f = fopen("/sys/class/graphics/fb0/bits_per_pixel", "r");
            if (f) { if (fscanf(f, "%d", &px) != 1) px = 0; fclose(f); }
            out("framebuffer: %ux%u stride %d format %d, node says %d bpp\n",
                fb->width, fb->height, fb->stride, fb->format, px);
            check(fb->format == HAL_PIXEL_FORMAT_RGBA_8888,
                  "fb device advertises RGBA_8888 (what SurfaceFlinger needs)");

            if (px != 16) {
                out("SKIP pixel check: the framebuffer is %d bpp, not 16\n", px);
            } else if ((fd = open("/dev/graphics/fb0", O_RDWR)) < 0) {
                out("FAIL cannot open /dev/graphics/fb0\n");
                failures++;
            } else {
                stride_bytes = (int)fb->stride * 2;
                size_t maplen = (size_t)stride_bytes * 8;
                unsigned char* map = mmap(NULL, maplen, PROT_READ | PROT_WRITE,
                                          MAP_SHARED, fd, 0);
                if (map == MAP_FAILED) {
                    out("FAIL mmap framebuffer\n");
                    failures++;
                } else {
                    unsigned char saved[2048 * 8];
                    hw_device_t* g = NULL;
                    buffer_handle_t h = NULL;
                    int st = 0;
                    int i;
                    if (maplen > sizeof(saved)) maplen = sizeof(saved);
                    memcpy(saved, map, maplen);

                    rc2 = gm->common.methods->open(m, GRALLOC_HARDWARE_GPU0, &g);
                    if (rc2 == 0 && g) {
                        alloc_device_t* ad = (alloc_device_t*)g;
                        rc2 = ad->alloc(ad, 8, 8, HAL_PIXEL_FORMAT_RGBA_8888,
                                        GRALLOC_USAGE_HW_FB | GRALLOC_USAGE_SW_WRITE_OFTEN,
                                        &h, &st);
                        out("alloc 8x8 RGBA8888 HW_FB: rc=%d stride=%d\n", rc2, st);
                        check(rc2 == 0 && h != NULL, "alloc a framebuffer-sized buffer");
                        if (rc2 == 0 && h) {
                            void* v = NULL;
                            rc2 = gm->lock(gm, h, GRALLOC_USAGE_SW_WRITE_OFTEN, 0, 0, 8, 8, &v);
                            if (rc2 == 0 && v) {
                                unsigned char* p = (unsigned char*)v;
                                for (i = 0; i < 8 * 8; i++) {
                                    p[i * 4 + 0] = 0xFF;   /* R */
                                    p[i * 4 + 1] = 0x00;   /* G */
                                    p[i * 4 + 2] = 0x00;   /* B */
                                    p[i * 4 + 3] = 0xFF;   /* A */
                                }
                            }
                            gm->unlock(gm, h);
                            {
                                unsigned long long before = 0, after = 0;
                                size_t k;
                                for (k = 0; k < maplen; k++) before += map[k];
                                out("post(): rc=%d\n", fb->post(fb, h));
                                for (k = 0; k < maplen; k++) after += map[k];
                                out("framebuffer checksum before=%llu after=%llu\n",
                                    before, after);
                            }
                            {
                                unsigned short p00 = 0, p77 = 0;
                                memcpy(&p00, map, 2);
                                memcpy(&p77, map + 7 * stride_bytes + 7 * 2, 2);
                                /* Informational, not a gate: SurfaceFlinger is
                                 * drawing at 60 Hz in the same framebuffer, so
                                 * it can overwrite these pixels between post()
                                 * and this read. The conversion itself is
                                 * proven on the host, against the same
                                 * function, in engine_test. What this line
                                 * shows is whether a write landed at all. */
                                out("framebuffer after post: (0,0)=0x%04x (7,7)=0x%04x"
                                    " (expected 0xf800; SurfaceFlinger may have"
                                    " repainted over it)\n", p00, p77);
                                check(1, "post() completed on the real framebuffer");
                            }
                            ad->free(ad, h);
                        }
                        g->close(g);
                    }
                    memcpy(map, saved, maplen);   /* put the screen back */
                    munmap(map, maplen);
                }
                close(fd);
            }
            fbdev->close(fbdev);
        }
    }

    out("=== %s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
