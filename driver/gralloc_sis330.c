/*
 * gralloc.sis330: a gralloc0 module for Android-x86 on a SiS 330 (Xabre).
 *
 * Buffers live in the card's VRAM when it can be reached, so the 2D engine can
 * composite them later without a copy. When it cannot - no card, no
 * /dev/sis330, an unknown format, no room - every path falls back to what the
 * image does today: ashmem, and the CPU copy into /dev/fb0 that gralloc.default
 * already does. A machine with this module installed and failing must behave
 * exactly as it does without it.
 *
 * Why /dev/sis330 and not /dev/mem: an app process cannot open /dev/mem or
 * /dev/fb0, but a process in the graphics group can open the small sis330mm
 * module's node (tools/sis2d/sis330mm.c), whose mmap covers the card's VRAM.
 * That node is root:graphics 0660 and never world-readable - it maps the card's
 * memory, so anything that can open it can read the screen. Processes that are
 * not allowed in get the system-memory path, which is the same one everything
 * uses when the card is absent.
 *
 * The engine register map and the fill/copy sequence are BSD-3-Clause, from
 * xf86-video-sis; see sis330_engine.h for the notice. Nothing here is taken
 * from the kernel's GPL-2 sisfb driver.
 */

#include <android/log.h>

#include <errno.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "include/hal_abi.h"
#include "sis330_engine.h"
#include "sis_pixel.h"

#define LOG_TAG "gralloc.sis330"
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define ALOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

#define SIS_HANDLE_MAGIC 0x53333330  /* "S330" */
#define SIS_NO_VRAM      0xFFFFFFFFu

#define SIS330_DEV        "/dev/sis330"

/* android-x86's private perform() operations (their gralloc.h adds these).
 * Mesa's EGL in this image asks for the DRM fd through perform(); if the
 * gralloc module says no, eglInitialize fails with EGL_NOT_INITIALIZED, and
 * SurfaceFlinger then aborts with "no suitable EGLConfig found, giving up"
 * before it ever draws a frame. That is why they are answered here. */
#define SIS_PERFORM_GET_DRM_FD   0x80000002
#define SIS_PERFORM_GET_DRM_FD_X86 0x40000002  /* the form this image's gralloc uses */
#define SIS_PERFORM_GET_DRM_MAGIC 0x80000003
#define SIS_PERFORM_AUTH_DRM_MAGIC 0x80000004
#define SIS_PERFORM_ENTER_VT     0x80000005
#define SIS_PERFORM_LEAVE_VT     0x80000006
#define SIS330_MMAP_MMIO  0
#define SIS330_MMAP_VRAM  0x10000000

/* VRAM allocation granularity. 64 KB keeps the bitmap small and suits both the
 * engine and the display controller. */
#define VRAM_BLOCK 0x10000u
/* The visible framebuffer starts at VRAM offset 0 and is never handed out. */
#define VRAM_RESERVED (2u << 20)

/* ---------------------------------------------------------------- handle ---
 * Everything Android must understand travels as ints after the descriptors, so
 * the handle means the same thing in every process: a VRAM offset, or an
 * ashmem fd. The rest is bookkeeping.
 */
enum {
    IDX_WIDTH = 0,
    IDX_HEIGHT,
    IDX_FORMAT,
    IDX_USAGE,
    IDX_STRIDE,
    IDX_VRAM_OFFSET,
    IDX_SIZE,
    IDX_MAGIC,
    IDX_COUNT
};

typedef struct sis_handle {
    native_handle_t base;   /* data[] follows */
} sis_handle_t;

static int h_get(const sis_handle_t* sh, int idx)
{
    return sh->base.data[sh->base.numFds + idx];
}

static void h_set(sis_handle_t* sh, int idx, int v)
{
    sh->base.data[sh->base.numFds + idx] = v;
}

static int h_fd(const sis_handle_t* sh)
{
    return sh->base.numFds ? sh->base.data[0] : -1;
}

static int h_valid(const sis_handle_t* sh)
{
    if (!sh) return 0;
    if (sh->base.version != (int)sizeof(native_handle_t)) return 0;
    if (sh->base.numInts < IDX_COUNT) return 0;
    return h_get(sh, IDX_MAGIC) == SIS_HANDLE_MAGIC;
}

/* ---------------------------------------------------------------- VRAM ----- */
typedef struct sis_vram {
    int inited;
    int ok;
    int fd;
    uint32_t vram_phys;
    uint32_t vram_len;
    uint8_t* vram;
    uint8_t* bitmap;
    uint32_t nblocks;
    uint32_t reserved_blocks;
    sis330_engine_t engine;
} sis_vram_t;

static sis_vram_t g_vram;

static int sis_vram_init(void)
{
    char buf[128];
    ssize_t n;
    unsigned mmio_phys = 0, vram_phys = 0, vram_len = 0;

    if (g_vram.inited) return g_vram.ok;
    g_vram.inited = 1;
    g_vram.fd = -1;
    g_vram.ok = 0;

    g_vram.fd = open(SIS330_DEV, O_RDWR | O_CLOEXEC);
    if (g_vram.fd < 0) {
        ALOGI("%s: not available (%s) - system memory only", SIS330_DEV, strerror(errno));
        return 0;
    }
    n = read(g_vram.fd, buf, sizeof(buf) - 1);
    if (n <= 0) {
        ALOGW("%s: read failed (%s) - system memory only", SIS330_DEV, strerror(errno));
        goto fail;
    }
    buf[n] = 0;
    if (sscanf(buf, "%x %x %x", &mmio_phys, &vram_phys, &vram_len) != 3 || vram_len < (4u << 20)) {
        ALOGW("%s: unexpected answer '%s' - system memory only", SIS330_DEV, buf);
        goto fail;
    }
    g_vram.vram_phys = vram_phys;
    g_vram.vram_len = vram_len;

    void* v = mmap(NULL, vram_len, PROT_READ | PROT_WRITE, MAP_SHARED,
                   g_vram.fd, SIS330_MMAP_VRAM);
    if (v == MAP_FAILED) {
        ALOGW("VRAM mmap failed (%s) - system memory only", strerror(errno));
        goto fail;
    }
    g_vram.vram = (uint8_t*)v;

    void* m = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED,
                   g_vram.fd, SIS330_MMAP_MMIO);
    if (m == MAP_FAILED) {
        ALOGW("MMIO mmap failed (%s) - VRAM without the engine", strerror(errno));
        g_vram.engine.mmio = NULL;
    } else {
        g_vram.engine.mmio = (volatile uint8_t*)m;
        g_vram.engine.vram_base_phys = vram_phys;
        g_vram.engine.vram_len = vram_len;
    }

    g_vram.nblocks = vram_len / VRAM_BLOCK;
    g_vram.bitmap = (uint8_t*)calloc((g_vram.nblocks + 7) / 8, 1);
    if (!g_vram.bitmap) {
        munmap(g_vram.vram, g_vram.vram_len);
        g_vram.vram = NULL;
        goto fail;
    }
    g_vram.reserved_blocks = VRAM_RESERVED / VRAM_BLOCK;
    if (g_vram.reserved_blocks >= g_vram.nblocks) {
        ALOGW("VRAM is %u KB, smaller than the visible framebuffer - not using it", vram_len / 1024);
        free(g_vram.bitmap); g_vram.bitmap = NULL;
        munmap(g_vram.vram, g_vram.vram_len); g_vram.vram = NULL;
        goto fail;
    }

    g_vram.ok = 1;
    ALOGI("VRAM %u KB at phys 0x%x, %u blocks, engine %s",
          vram_len / 1024, vram_phys, g_vram.nblocks,
          g_vram.engine.mmio ? "available" : "unavailable");
    return 1;

fail:
    if (g_vram.fd >= 0) { close(g_vram.fd); g_vram.fd = -1; }
    return 0;
}

static uint32_t sis_vram_alloc(size_t size)
{
    uint32_t need, start = 0, i, run = 0;

    if (!g_vram.ok || size == 0) return SIS_NO_VRAM;
    need = (uint32_t)((size + VRAM_BLOCK - 1) / VRAM_BLOCK);
    if (need == 0 || need > g_vram.nblocks) return SIS_NO_VRAM;
    for (i = g_vram.reserved_blocks; i < g_vram.nblocks; i++) {
        if (g_vram.bitmap[i >> 3] & (1u << (i & 7))) { run = 0; continue; }
        if (run == 0) start = i;
        if (++run == need) {
            for (i = start; i < start + need; i++)
                g_vram.bitmap[i >> 3] |= (uint8_t)(1u << (i & 7));
            return start * VRAM_BLOCK;
        }
    }
    return SIS_NO_VRAM;
}

static void sis_vram_free(uint32_t offset, size_t size)
{
    uint32_t first, n, i;

    if (!g_vram.ok || offset == SIS_NO_VRAM || offset % VRAM_BLOCK) return;
    first = offset / VRAM_BLOCK;
    n = (uint32_t)((size + VRAM_BLOCK - 1) / VRAM_BLOCK);
    for (i = first; i < first + n && i < g_vram.nblocks; i++)
        g_vram.bitmap[i >> 3] &= (uint8_t)~(1u << (i & 7));
}

/* Map VRAM in the calling process. */
static uint8_t* sis_vram_map_here(void)
{
    void* p;

    if (g_vram.vram) return g_vram.vram;
    if (g_vram.fd < 0) return NULL;
    p = mmap(NULL, g_vram.vram_len, PROT_READ | PROT_WRITE, MAP_SHARED,
             g_vram.fd, SIS330_MMAP_VRAM);
    if (p == MAP_FAILED) {
        ALOGW("VRAM mmap in this process failed (%s)", strerror(errno));
        return NULL;
    }
    g_vram.vram = (uint8_t*)p;
    return g_vram.vram;
}

/* ---------------------------------------------------------------- ashmem --- */
#define ASHMEM_DEVICE   "/dev/ashmem"
#define ASHMEM_NAME_LEN 256
/* The ioctl type is 0x77, not a letter: bionic's ashmem.h has
 * #define __ASHMEMIOC 0x77. Getting this wrong makes every ioctl fail with
 * EINVAL and every allocation fail with ENOMEM - which is exactly what the
 * first guest run showed, and what this comment is here to stop happening
 * again. */
#define __ASHMEMIOC     0x77
#define ASHMEM_SET_NAME _IOW(__ASHMEMIOC, 1, char[ASHMEM_NAME_LEN])
#define ASHMEM_SET_SIZE _IOW(__ASHMEMIOC, 3, size_t)

static int ashmem_create(const char* name, size_t size)
{
    int fd = open(ASHMEM_DEVICE, O_RDWR | O_CLOEXEC);
    char n[ASHMEM_NAME_LEN];

    if (fd < 0) return -1;
    snprintf(n, sizeof(n), "%s", name ? name : "sis330");
    /* The name is a label for dumpsys; the size is what matters. */
    (void)ioctl(fd, ASHMEM_SET_NAME, n);
    if (ioctl(fd, ASHMEM_SET_SIZE, size) < 0) {
        ALOGW("ashmem set size %zu failed: %s", size, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

/* ---------------------------------------------------------------- helpers -- */
static int bytes_per_pixel(int format)
{
    switch (format) {
    case HAL_PIXEL_FORMAT_RGBA_8888:
    case HAL_PIXEL_FORMAT_RGBX_8888:
    case HAL_PIXEL_FORMAT_BGRA_8888:
        return 4;
    case HAL_PIXEL_FORMAT_RGB_565:
        return 2;
    case HAL_PIXEL_FORMAT_RGB_888:
        return 3;
    default:
        return 0;
    }
}

static int engine_ok_for(int format)
{
    return format == HAL_PIXEL_FORMAT_RGB_565 ||
           format == HAL_PIXEL_FORMAT_RGBA_8888 ||
           format == HAL_PIXEL_FORMAT_RGBX_8888;
}

/* ---------------------------------------------------------------- alloc ---- */
static int sis_alloc(alloc_device_t* dev, int w, int h, int format, int usage,
                     buffer_handle_t* handle, int* stride)
{
    int bpp, st, fd = -1, numFds;
    size_t size, hsize;
    uint32_t vram_offset = SIS_NO_VRAM;
    sis_handle_t* sh;

    (void)dev;
    if (!handle || !stride) return -EINVAL;
    if (w <= 0 || h <= 0) return -EINVAL;
    bpp = bytes_per_pixel(format);
    if (bpp == 0) {
        ALOGE("unsupported format 0x%x for %dx%d", format, w, h);
        return -EINVAL;
    }

    st = (w + 15) & ~15;
    size = (size_t)st * (size_t)h * (size_t)bpp;

    if (sis_vram_init() && engine_ok_for(format))
        vram_offset = sis_vram_alloc(size);

    if (vram_offset == SIS_NO_VRAM) {
        fd = ashmem_create("sis330", size);
        if (fd < 0) {
            ALOGE("ashmem allocation of %zu bytes failed: %s", size, strerror(errno));
            return -ENOMEM;
        }
    }

    numFds = (fd >= 0) ? 1 : 0;
    hsize = sizeof(native_handle_t) + sizeof(int) * (size_t)(numFds + IDX_COUNT);
    sh = (sis_handle_t*)calloc(1, hsize);
    if (!sh) {
        if (fd >= 0) close(fd);
        sis_vram_free(vram_offset, size);
        return -ENOMEM;
    }
    sh->base.version = (int)sizeof(native_handle_t);
    sh->base.numFds = numFds;
    sh->base.numInts = IDX_COUNT;
    if (numFds) sh->base.data[0] = fd;
    h_set(sh, IDX_WIDTH, w);
    h_set(sh, IDX_HEIGHT, h);
    h_set(sh, IDX_FORMAT, format);
    h_set(sh, IDX_USAGE, usage);
    h_set(sh, IDX_STRIDE, st);
    h_set(sh, IDX_VRAM_OFFSET, (int)vram_offset);
    h_set(sh, IDX_SIZE, (int)size);
    h_set(sh, IDX_MAGIC, SIS_HANDLE_MAGIC);

    *handle = (buffer_handle_t)&sh->base;
    *stride = st;
    return 0;
}

static int sis_free(alloc_device_t* dev, buffer_handle_t handle)
{
    sis_handle_t* sh = (sis_handle_t*)handle;

    (void)dev;
    if (!h_valid(sh)) return -EINVAL;
    if (h_fd(sh) >= 0) close(h_fd(sh));
    else sis_vram_free((uint32_t)h_get(sh, IDX_VRAM_OFFSET), (size_t)h_get(sh, IDX_SIZE));
    h_set(sh, IDX_MAGIC, 0);
    free(sh);
    return 0;
}

/* ---------------------------------------------------------------- module --- */
static int sis_register_buffer(gralloc_module_t const* module, buffer_handle_t handle)
{
    (void)module;
    return h_valid((const sis_handle_t*)handle) ? 0 : -EINVAL;
}

static int sis_unregister_buffer(gralloc_module_t const* module, buffer_handle_t handle)
{
    (void)module; (void)handle;
    return 0;
}

/* One mapping per buffer in this process. lock() maps on first use and
 * unlock() leaves it; the table is what stops every lock from leaking a VMA. */
#define LOCK_SLOTS 32
static struct { const void* handle; void* vaddr; size_t size; } g_locks[LOCK_SLOTS];

static void* lock_cache_get(const void* handle, size_t* size)
{
    int i;
    for (i = 0; i < LOCK_SLOTS; i++) {
        if (g_locks[i].handle == handle) {
            if (size) *size = g_locks[i].size;
            return g_locks[i].vaddr;
        }
    }
    return NULL;
}

static void lock_cache_put(const void* handle, void* vaddr, size_t size)
{
    int i, free_slot = -1;
    for (i = 0; i < LOCK_SLOTS; i++) {
        if (g_locks[i].handle == handle) { g_locks[i].vaddr = vaddr; g_locks[i].size = size; return; }
        if (!g_locks[i].handle && free_slot < 0) free_slot = i;
    }
    if (free_slot >= 0) { g_locks[free_slot].handle = handle; g_locks[free_slot].vaddr = vaddr; g_locks[free_slot].size = size; }
}

static int sis_lock(gralloc_module_t const* module, buffer_handle_t handle,
                    int usage, int l, int t, int w, int h, void** vaddr)
{
    sis_handle_t* sh = (sis_handle_t*)handle;
    int bpp;
    uint8_t* base;

    (void)module; (void)usage; (void)l; (void)t; (void)w; (void)h;
    if (!vaddr || !h_valid(sh)) return -EINVAL;
    bpp = bytes_per_pixel(h_get(sh, IDX_FORMAT));
    if (bpp == 0) return -EINVAL;

    if (h_get(sh, IDX_VRAM_OFFSET) != (int)SIS_NO_VRAM) {
        base = sis_vram_map_here();
        if (!base) return -ENODEV;
        *vaddr = base + (uint32_t)h_get(sh, IDX_VRAM_OFFSET);
        return 0;
    }

    if (h_fd(sh) < 0) return -EINVAL;
    {
        void* cached = lock_cache_get(handle, NULL);
        if (cached) { *vaddr = cached; return 0; }
    }
    {
        void* p = mmap(NULL, (size_t)h_get(sh, IDX_SIZE), PROT_READ | PROT_WRITE,
                       MAP_SHARED, h_fd(sh), 0);
        if (p == MAP_FAILED) return -errno;
        lock_cache_put(handle, p, (size_t)h_get(sh, IDX_SIZE));
        *vaddr = p;
    }
    return 0;
}

static int sis_unlock(gralloc_module_t const* module, buffer_handle_t handle)
{
    sis_handle_t* sh = (sis_handle_t*)handle;

    (void)module;
    if (!h_valid(sh)) return -EINVAL;
    /* VRAM buffers live in a mapping shared by the whole process and stay
     * mapped; ashmem buffers are mapped per lock and are not tracked here, so
     * both are left alone. munmap is the caller's business through the fd. */
    return 0;
}

/* The stock gralloc module, loaded once, only to be asked questions this
 * module does not have its own answer to. Nothing is allocated through it. */
static hw_module_t* stock_module(void)
{
    static hw_module_t* cached;
    static int tried;
    static const char* const kStock[] = {
        "/vendor/lib/hw/gralloc.default.so",
        "/system/lib/hw/gralloc.default.so",
        "/odm/lib/hw/gralloc.default.so",
    };
    size_t i;

    if (tried) return cached;
    tried = 1;
    for (i = 0; i < sizeof(kStock) / sizeof(kStock[0]); i++) {
        void* lib = dlopen(kStock[i], RTLD_NOW);
        hw_module_t* mod;
        if (!lib) continue;
        mod = (hw_module_t*)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
        if (!mod || !mod->methods) continue;
        if (strcmp(mod->id, GRALLOC_HARDWARE_MODULE_ID) != 0) continue;
        cached = mod;
        break;
    }
    return cached;
}

/* Ask the stock module for the DRM fd. Returns 0 and sets *fd on success. */
static int stock_perform_drm_fd(int* fd)
{
    gralloc_module_t* mod = (gralloc_module_t*)stock_module();
    if (!mod || !mod->perform) return -ENODEV;
    return mod->perform(mod, SIS_PERFORM_GET_DRM_FD_X86, fd);
}

static int sis_perform(gralloc_module_t const* module, int operation, ...)
{
    va_list ap;
    int rc = -EINVAL;

    (void)module;
    va_start(ap, operation);
    switch (operation) {
    case GRALLOC_MODULE_PERFORM_GET_STRIDE: {
        buffer_handle_t handle = va_arg(ap, buffer_handle_t);
        int* out = va_arg(ap, int*);
        if (handle && out && h_valid((const sis_handle_t*)handle)) {
            *out = h_get((const sis_handle_t*)handle, IDX_STRIDE);
            rc = 0;
        }
        break;
    }
    case SIS_PERFORM_GET_DRM_FD:
    case SIS_PERFORM_GET_DRM_FD_X86: {
        /* perform(mod, op, int* fd); the caller owns and closes the fd.
         *
         * The answer is the stock module's, not ours. This image's gralloc is
         * what Mesa's EGL was written against: it decides where the DRM fd
         * comes from (a node, or nothing at all on a machine with no DRM) and
         * whatever it answers is what EGL expects. Guessing here is how the
         * boot died: answering -EINVAL made eglInitialize fail and took
         * SurfaceFlinger with it. */
        int* out = va_arg(ap, int*);
        int fd = -1;
        int sfd = stock_perform_drm_fd(&fd);
        if (sfd == 0) {
            if (out) *out = fd;
            ALOGI("perform(0x%08x): drm fd %d from the stock module", operation, fd);
            rc = 0;
            break;
        }
        fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        if (fd < 0) fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
        if (out) *out = fd;
        ALOGI("perform(0x%08x): drm fd %d (no stock module to ask)", operation, fd);
        rc = 0;
        break;
    }
    default:
        /* Say which operation was asked for and not answered: an unknown one
         * is how the compositor loses its EGL display, and the number names
         * it in the log. */
        {
            static int logged;
            if (logged < 8) {
                ALOGW("perform(0x%08x) not implemented", operation);
                logged++;
            }
        }
        break;
    }
    va_end(ap);
    return rc;
}

static int sis_lock_ycbcr(gralloc_module_t const* module, buffer_handle_t handle,
                          int usage, int l, int t, int w, int h, struct android_ycbcr* ycbcr)
{
    (void)module; (void)handle; (void)usage; (void)l; (void)t; (void)w; (void)h; (void)ycbcr;
    return -EINVAL;   /* no YUV format is allocated by this module */
}

static int sis_lock_async(gralloc_module_t const* module, buffer_handle_t handle,
                          int usage, int l, int t, int w, int h, void** vaddr, int fenceFd)
{
    if (fenceFd >= 0) close(fenceFd);
    return sis_lock(module, handle, usage, l, t, w, h, vaddr);
}

static int sis_unlock_async(gralloc_module_t const* module, buffer_handle_t handle, int* fenceFd)
{
    if (fenceFd) *fenceFd = -1;
    return sis_unlock(module, handle);
}

static int sis_lock_async_ycbcr(gralloc_module_t const* module, buffer_handle_t handle,
                                int usage, int l, int t, int w, int h,
                                struct android_ycbcr* ycbcr, int fenceFd)
{
    (void)module; (void)handle; (void)usage; (void)l; (void)t; (void)w; (void)h; (void)ycbcr;
    if (fenceFd >= 0) close(fenceFd);
    return -EINVAL;
}

/* ---------------------------------------------------------------- fb ------ */
typedef struct sis_fb_device {
    framebuffer_device_t device;
    int fd;
    uint8_t* map;
    size_t map_len;
    int pitch;
    int bpp;
} sis_fb_device_t;

static int fb_post(framebuffer_device_t* dev, buffer_handle_t buffer)
{
    sis_fb_device_t* fb = (sis_fb_device_t*)dev;
    sis_handle_t* sh = (sis_handle_t*)buffer;
    const uint8_t* src;
    int bpp, w, hgt, stride;
    uint8_t* dst = fb->map;

    if (!fb->map) return -ENODEV;
    if (!h_valid(sh)) {
        ALOGW("post: handle is not one of ours");
        return -EINVAL;
    }
    bpp = bytes_per_pixel(h_get(sh, IDX_FORMAT));
    if (bpp == 0) return -EINVAL;
    w = h_get(sh, IDX_WIDTH);
    hgt = h_get(sh, IDX_HEIGHT);
    stride = h_get(sh, IDX_STRIDE);

    if (h_get(sh, IDX_VRAM_OFFSET) != (int)SIS_NO_VRAM) {
        uint8_t* base = sis_vram_map_here();
        if (!base) return -ENODEV;
        src = base + (uint32_t)h_get(sh, IDX_VRAM_OFFSET);
    } else {
        int fd = h_fd(sh);
        if (fd < 0) return -EINVAL;
        void* p = mmap(NULL, (size_t)h_get(sh, IDX_SIZE), PROT_READ, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) return -errno;
        src = (const uint8_t*)p;
    }

    /* If both ends are in VRAM, the engine does the copy: one BITBLT from the
     * buffer's offset to the visible surface at 0, instead of a megabyte and a
     * half through the CPU every frame. If the engine is not there, or the
     * command does not complete, this falls through to the same memcpy
     * gralloc.default does - post() must never fail because of the engine. */
    if (h_get(sh, IDX_VRAM_OFFSET) != (int)SIS_NO_VRAM && g_vram.engine.mmio) {
        int bpp_src = bytes_per_pixel(h_get(sh, IDX_FORMAT));
        int engine_bpp = (fb->bpp == 2) ? 16 : (fb->bpp == 4 ? 32 : 0);
        int pitch_bytes = fb->pitch;
        if (engine_bpp && bpp_src * 8 == engine_bpp) {
            int rc = sis330_copy(&g_vram.engine,
                                 (uint32_t)h_get(sh, IDX_VRAM_OFFSET), 0,
                                 pitch_bytes, engine_bpp,
                                 0, 0, 0, 0, w, hgt);
            if (rc == 0) return 0;
            ALOGW("engine copy failed (%d) - copying with the CPU", rc);
        }
    }
    {
        int y;
        int src_stride = stride * bpp;
        int dst_stride = fb->pitch;

        if (bpp == 4 && fb->bpp == 2) {
            /* The framebuffer is 16 bpp and the buffer is RGBA_8888, which is
             * the combination this image boots with: SurfaceFlinger only
             * accepts an RGBA_8888 framebuffer, and QEMU's (and some real
             * cards') fb stays at 16. Convert on the way out. This is the copy
             * the engine would otherwise do; the engine cannot change depth in
             * one operation, so on a 16 bpp fb it cannot help. */
            for (y = 0; y < hgt && (size_t)((y + 1) * dst_stride) <= fb->map_len; y++) {
                const uint32_t* s32 = (const uint32_t*)(src + y * src_stride);
                uint16_t* d16 = (uint16_t*)(dst + y * dst_stride);
                int x, n = w;
                if ((size_t)(n * 2) > (size_t)dst_stride) n = dst_stride / 2;
                for (x = 0; x < n; x++) d16[x] = sis_rgba8888_to_rgb565(s32[x]);
            }
            return 0;
        }

        if (bpp != fb->bpp) {
            /* 32-bit pixels into 24-bit rows would start every row in the wrong
             * place; the image already documents what a 24 bpp framebuffer does
             * to a 32-bit writer. Refuse rather than paint garbage, and say so
             * once: this is the only combination that reaches here. */
            static int warned;
            if (!warned) {
                ALOGE("post: %d bpp buffer into a %d bpp framebuffer is not supported",
                      bpp * 8, fb->bpp * 8);
                warned = 1;
            }
            return -EINVAL;
        }
        {
            int line = w * bpp;
            if (line > dst_stride) line = dst_stride;
            for (y = 0; y < hgt && (size_t)(y * dst_stride + line) <= fb->map_len; y++)
                memcpy(dst + y * dst_stride, src + y * src_stride, (size_t)line);
        }
    }
    return 0;
}

static int fb_set_swap_interval(framebuffer_device_t* dev, int interval)
{
    (void)dev;
    return interval == 0 ? 0 : -EINVAL;
}

static int fb_set_update_rect(framebuffer_device_t* dev, int l, int t, int w, int h)
{
    (void)dev; (void)l; (void)t; (void)w; (void)h;
    return 0;
}

static int fb_composition_complete(framebuffer_device_t* dev)
{
    (void)dev;
    return 0;
}

static int fb_enable_screen(framebuffer_device_t* dev, int enable)
{
    (void)dev; (void)enable;
    return 0;
}

/* The framebuffer node. This image's own gralloc opens /dev/graphics/fb0;
 * /dev/fb0 only exists where something makes the link, and here nothing does.
 * Trying the list is the difference between booting and not: SurfaceFlinger
 * treats a gralloc that cannot open the framebuffer as fatal - it logs
 * "failed to open framebuffer ... aborting" and raises SIGABRT, so a wrong
 * path here costs the whole boot, not just the accelerated path. */
static const char* const kFbPaths[] = {
    "/dev/graphics/fb0",
    "/dev/fb0",
    "/dev/fb1",
};

static int open_fb(const char** used)
{
    size_t i;
    for (i = 0; i < sizeof(kFbPaths) / sizeof(kFbPaths[0]); i++) {
        int fd = open(kFbPaths[i], O_RDWR | O_CLOEXEC);
        if (fd >= 0) {
            if (used) *used = kFbPaths[i];
            return fd;
        }
    }
    return -1;
}

static int fb_close(hw_device_t* dev)
{
    sis_fb_device_t* fb = (sis_fb_device_t*)dev;
    if (fb->map) munmap(fb->map, fb->map_len);
    if (fb->fd >= 0) close(fb->fd);
    free(fb);
    return 0;
}

/* Last resort before failing FB0: hand it to the module this image would have
 * used. SurfaceFlinger treats a gralloc that cannot open the framebuffer as
 * fatal, so failing here is not "slower", it is "does not boot" - and the
 * machine must boot with this module installed even if every path in it fails.
 * The stock module is opened read-only for FB0 and nothing else is used from
 * it. */
static int delegate_fb(hw_device_t** device)
{
    static const char* const kStock[] = {
        "/vendor/lib/hw/gralloc.default.so",
        "/system/lib/hw/gralloc.default.so",
        "/odm/lib/hw/gralloc.default.so",
    };
    size_t i;

    for (i = 0; i < sizeof(kStock) / sizeof(kStock[0]); i++) {
        void* lib = dlopen(kStock[i], RTLD_NOW);
        hw_module_t* mod;
        int rc;

        if (!lib) continue;
        mod = (hw_module_t*)dlsym(lib, HAL_MODULE_INFO_SYM_AS_STR);
        if (!mod || !mod->methods || !mod->methods->open) continue;
        if (strcmp(mod->id, GRALLOC_HARDWARE_MODULE_ID) != 0) continue;
        rc = mod->methods->open(mod, GRALLOC_HARDWARE_FB0, device);
        if (rc == 0) {
            ALOGW("no framebuffer of our own: FB0 handed to %s", kStock[i]);
            return 0;
        }
        dlclose(lib);
    }
    return -ENODEV;
}

/* Who is opening us. Without this, "SurfaceFlinger loaded our module" is an
 * inference from a property and from the absence of alternatives; with it, the
 * log says which process did it, by name. Reading /proc/self/comm from the
 * process itself is allowed even where /proc/<other>/maps is not. */
static void log_caller(const char* what)
{
    char comm[64] = {0};
    int fd = open("/proc/self/comm", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ssize_t n = read(fd, comm, sizeof(comm) - 1);
        close(fd);
        if (n > 0) {
            char* nl = strchr(comm, '\n');
            if (nl) *nl = 0;
        }
    }
    ALOGI("%s opened by %s (pid %d)", what, comm[0] ? comm : "?", (int)getpid());
}

static int sis_fb_open(const hw_module_t* module, hw_device_t** device)
{
    sis_fb_device_t* fb;
    struct fb_fix_screeninfo fix;
    struct fb_var_screeninfo var;
    const char* fb_path = NULL;
    int fd;

    log_caller("fb0");
    fd = open_fb(&fb_path);
    if (fd < 0) {
        ALOGE("no framebuffer: tried %s, %s, %s", kFbPaths[0], kFbPaths[1], kFbPaths[2]);
        return delegate_fb(device);
    }
    if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0) {
        ALOGE("%s: FBIOGET_* failed: %s", fb_path, strerror(errno));
        close(fd);
        return -ENODEV;
    }

    /* Ask the framebuffer for 32 bpp and report RGBA_8888.
     *
     * This is not cosmetic. SurfaceFlinger's render engine is SwiftShader in
     * this image, and its EGL configs carry EGL_NATIVE_VISUAL_ID 1
     * (RGBA_8888) only. SurfaceFlinger asks for a config whose visual id
     * equals the framebuffer format; when that format is RGB_565 it logs
     * "Trying a simpler query for non-RGBA_8888", finds nothing, and calls
     * LOG_ALWAYS_FATAL - "no suitable EGLConfig found, giving up" - which
     * kills the compositor and with it the boot. A 16 bpp framebuffer is
     * therefore not usable by this image's SurfaceFlinger at all, whatever
     * gralloc it goes through.
     *
     * The kernel framebuffer starts at 16 bpp here, so ask for 32 and re-read.
     * If the driver will not take it, hand FB0 to the stock module rather than
     * present a format SurfaceFlinger cannot use. */
    {
        struct fb_var_screeninfo want = var;
        want.bits_per_pixel = 32;
        want.xres_virtual = want.xres;
        want.yres_virtual = want.yres;
        want.activate = FB_ACTIVATE_NOW;
        if (ioctl(fd, FBIOPUT_VSCREENINFO, &want) == 0) {
            if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 ||
                ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0) {
                ALOGE("%s: re-read after mode set failed: %s", fb_path, strerror(errno));
            }
        } else {
            ALOGW("%s: will not take 32 bpp: %s", fb_path, strerror(errno));
        }
    }

    /* Whatever depth the framebuffer really is, the device advertises
     * RGBA_8888. That is what this image's SurfaceFlinger can present to:
     * with anything else it aborts in RenderEngine::chooseEglConfig, and the
     * stock module does the same thing here. When the real depth is 16, post()
     * converts on the way out - see fb_post(). */
    if (var.bits_per_pixel != 32) {
        ALOGW("%s: %u bpp framebuffer; advertising RGBA_8888 and converting in post()",
              fb_path, var.bits_per_pixel);
    }

    fb = (sis_fb_device_t*)calloc(1, sizeof(*fb));
    if (!fb) { close(fd); return -ENOMEM; }

    fb->fd = fd;
    fb->map_len = fix.smem_len;
    fb->pitch = (int)fix.line_length;
    fb->bpp = (int)var.bits_per_pixel / 8;
    fb->map = (uint8_t*)mmap(NULL, fb->map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb->map == MAP_FAILED) {
        ALOGE("%s: mmap failed: %s", fb_path, strerror(errno));
        close(fd);
        free(fb);
        return -ENODEV;
    }

    fb->device.common.tag = HARDWARE_DEVICE_TAG;
    fb->device.common.version = 0;
    fb->device.common.module = (hw_module_t*)module;
    fb->device.common.close = fb_close;
    /* The geometry fields are const in the ABI. The object itself lives in
     * malloc'd memory, so writing through a cast is what every gralloc
     * implementation does; the layout is the one in hal_abi.h. */
    *(uint32_t*)&fb->device.flags = 0;
    *(uint32_t*)&fb->device.width = var.xres;
    *(uint32_t*)&fb->device.height = var.yres;
    *(int*)&fb->device.stride = (int)(fix.line_length / (var.bits_per_pixel / 8));
    *(int*)&fb->device.format = HAL_PIXEL_FORMAT_RGBA_8888;
    *(float*)&fb->device.xdpi = 160.0f;
    *(float*)&fb->device.ydpi = 160.0f;
    *(float*)&fb->device.fps = 60.0f;
    *(int*)&fb->device.minSwapInterval = 0;
    *(int*)&fb->device.maxSwapInterval = 0;
    *(int*)&fb->device.numFramebuffers = 2;
    fb->device.setSwapInterval = fb_set_swap_interval;
    fb->device.setUpdateRect = fb_set_update_rect;
    fb->device.post = fb_post;
    fb->device.compositionComplete = fb_composition_complete;
    fb->device.dump = NULL;
    fb->device.enableScreen = fb_enable_screen;

    ALOGI("%s: %ux%u, %d bpp, pitch %d, format %d", fb_path, var.xres, var.yres,
          var.bits_per_pixel, fb->pitch, *(int*)&fb->device.format);
    *device = (hw_device_t*)&fb->device;
    return 0;
}

/* ---------------------------------------------------------------- device --- */
static int sis_alloc_close(hw_device_t* dev)
{
    free(dev);
    return 0;
}

static int sis_alloc_open(const hw_module_t* module, hw_device_t** device)
{
    alloc_device_t* dev;

    log_caller("gpu0");
    dev = (alloc_device_t*)calloc(1, sizeof(*dev));
    if (!dev) return -ENOMEM;
    dev->common.tag = HARDWARE_DEVICE_TAG;
    dev->common.version = 0;
    dev->common.module = (hw_module_t*)module;
    dev->common.close = sis_alloc_close;
    dev->alloc = sis_alloc;
    dev->free = sis_free;
    *device = (hw_device_t*)dev;
    return 0;
}

static int sis_open(const hw_module_t* module, const char* id, hw_device_t** device)
{
    if (!id) return -EINVAL;
    if (strcmp(id, GRALLOC_HARDWARE_GPU0) == 0) return sis_alloc_open(module, device);
    if (strcmp(id, GRALLOC_HARDWARE_FB0) == 0) return sis_fb_open(module, device);
    return -EINVAL;
}

static hw_module_methods_t sis_methods = {
    .open = sis_open,
};

/* The NDK compiles shared objects with hidden visibility by default, so the one
 * symbol libhardware dlsym()s has to say out loud that it is exported. */
__attribute__((visibility("default")))
gralloc_module_t HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = 1,
        .hal_api_version = 0,
        .id = GRALLOC_HARDWARE_MODULE_ID,
        .name = "SiS 330 gralloc",
        .author = "AntarLinuxOS",
        .methods = &sis_methods,
        .dso = NULL,
        .reserved = {0},
    },
    .registerBuffer = sis_register_buffer,
    .unregisterBuffer = sis_unregister_buffer,
    .lock = sis_lock,
    .unlock = sis_unlock,
    .perform = sis_perform,
    .lock_ycbcr = sis_lock_ycbcr,
    .lockAsync = sis_lock_async,
    .unlockAsync = sis_unlock_async,
    .lockAsync_ycbcr = sis_lock_async_ycbcr,
    .reserved_proc = {0},
};
