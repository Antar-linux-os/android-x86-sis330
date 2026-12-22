/*
 * The parts of Android's HAL ABI this module implements, declared here instead
 * of vendoring the AOSP headers: gralloc.h pulls in system/window.h and half of
 * libui, and none of that is needed to match the ABI. Field order and sizes are
 * copied from AOSP 8.1 (android-8.1.0_r1):
 *
 *   hardware/libhardware/include/hardware/hardware.h
 *   hardware/libhardware/include/hardware/gralloc.h
 *   hardware/libhardware/include/hardware/fb.h
 *   system/core/libcutils/include/cutils/native_handle.h
 *   system/core/libsystem/include/system/graphics.h
 *
 * which are Copyright (C) 2005-2017 The Android Open Source Project, licensed
 * under the Apache License, Version 2.0. This file keeps that licence.
 *
 * Nothing here is new: it is the same structs, in the same order, so that a
 * module built from it is ABI-identical to one built against the real headers.
 */

#ifndef SIS330_HAL_ABI_H
#define SIS330_HAL_ABI_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- native_handle */
typedef struct native_handle {
    int version;        /* sizeof(native_handle_t) */
    int numFds;         /* number of file descriptors in data[0..numFds-1] */
    int numInts;        /* number of ints after the descriptors */
    int data[0];
} native_handle_t;

typedef const native_handle_t* buffer_handle_t;

/* ---------------------------------------------------------------- hardware.h */
#define MAKE_TAG_CONSTANT(A, B, C, D) (((A) << 24) | ((B) << 16) | ((C) << 8) | (D))
#define HARDWARE_MODULE_TAG     MAKE_TAG_CONSTANT('H', 'W', 'M', 'T')
#define HARDWARE_DEVICE_TAG     MAKE_TAG_CONSTANT('H', 'W', 'D', 'T')
#define HAL_MODULE_INFO_SYM     HMI
#define HAL_MODULE_INFO_SYM_AS_STR "HMI"

struct hw_module_t;
struct hw_module_methods_t;
struct hw_device_t;

typedef struct hw_module_methods_t {
    int (*open)(const struct hw_module_t* module, const char* id,
                struct hw_device_t** device);
} hw_module_methods_t;

typedef struct hw_module_t {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char* id;
    const char* name;
    const char* author;
    struct hw_module_methods_t* methods;
    void* dso;
    uint32_t reserved[32 - 7];
} hw_module_t;

typedef struct hw_device_t {
    uint32_t tag;
    uint32_t version;
    struct hw_module_t* module;
    uint32_t reserved[12];
    int (*close)(struct hw_device_t* device);
} hw_device_t;

/* ---------------------------------------------------------------- gralloc.h */
#define GRALLOC_HARDWARE_MODULE_ID "gralloc"
#define GRALLOC_HARDWARE_GPU0      "gpu0"
#define GRALLOC_HARDWARE_FB0       "fb0"

enum {
    GRALLOC_MODULE_PERFORM_GET_STRIDE = 0x12345678,
};

enum {
    GRALLOC_USAGE_SW_READ_NEVER   = 0x00000000U,
    GRALLOC_USAGE_SW_READ_RARELY  = 0x00000002U,
    GRALLOC_USAGE_SW_READ_OFTEN   = 0x00000003U,
    GRALLOC_USAGE_SW_READ_MASK    = 0x0000000FU,
    GRALLOC_USAGE_SW_WRITE_NEVER  = 0x00000000U,
    GRALLOC_USAGE_SW_WRITE_RARELY = 0x00000020U,
    GRALLOC_USAGE_SW_WRITE_OFTEN  = 0x00000030U,
    GRALLOC_USAGE_SW_WRITE_MASK   = 0x000000F0U,
    GRALLOC_USAGE_HW_TEXTURE      = 0x00000100U,
    GRALLOC_USAGE_HW_RENDER       = 0x00000200U,
    GRALLOC_USAGE_HW_2D           = 0x00000400U,
    GRALLOC_USAGE_HW_COMPOSER     = 0x00000800U,
    GRALLOC_USAGE_HW_FB           = 0x00001000U,
    GRALLOC_USAGE_HW_VIDEO_ENCODER= 0x00010000U,
    GRALLOC_USAGE_HW_CAMERA_WRITE = 0x00020000U,
    GRALLOC_USAGE_HW_CAMERA_READ  = 0x00040000U,
    GRALLOC_USAGE_HW_CAMERA_ZSL   = 0x00060000U,
    GRALLOC_USAGE_HW_CAMERA_MASK  = 0x00060000U,
    GRALLOC_USAGE_HW_MASK         = 0x00071F00U,
};

typedef struct android_ycbcr {
    void* y;
    void* cb;
    void* cr;
    size_t ystride;
    size_t cstride;
    size_t chroma_step;
    uint32_t reserved[8];
} android_ycbcr;

typedef struct gralloc_module_t {
    struct hw_module_t common;
    int (*registerBuffer)(struct gralloc_module_t const* module, buffer_handle_t handle);
    int (*unregisterBuffer)(struct gralloc_module_t const* module, buffer_handle_t handle);
    int (*lock)(struct gralloc_module_t const* module, buffer_handle_t handle,
                int usage, int l, int t, int w, int h, void** vaddr);
    int (*unlock)(struct gralloc_module_t const* module, buffer_handle_t handle);
    int (*perform)(struct gralloc_module_t const* module, int operation, ...);
    int (*lock_ycbcr)(struct gralloc_module_t const* module, buffer_handle_t handle,
                      int usage, int l, int t, int w, int h,
                      struct android_ycbcr* ycbcr);
    int (*lockAsync)(struct gralloc_module_t const* module, buffer_handle_t handle,
                     int usage, int l, int t, int w, int h, void** vaddr, int fenceFd);
    int (*unlockAsync)(struct gralloc_module_t const* module, buffer_handle_t handle,
                       int* fenceFd);
    int (*lockAsync_ycbcr)(struct gralloc_module_t const* module, buffer_handle_t handle,
                           int usage, int l, int t, int w, int h,
                           struct android_ycbcr* ycbcr, int fenceFd);
    void* reserved_proc[3];
} gralloc_module_t;

typedef struct alloc_device_t {
    struct hw_device_t common;
    int (*alloc)(struct alloc_device_t* dev, int w, int h, int format, int usage,
                 buffer_handle_t* handle, int* stride);
    int (*free)(struct alloc_device_t* dev, buffer_handle_t handle);
    void (*dump)(struct alloc_device_t* dev, char* buff, int buff_len);
    void* reserved_proc[7];
} alloc_device_t;

/* ---------------------------------------------------------------- fb.h */
typedef struct framebuffer_device_t {
    struct hw_device_t common;
    const uint32_t flags;
    const uint32_t width;
    const uint32_t height;
    const int stride;
    const int format;
    const float xdpi;
    const float ydpi;
    const float fps;
    const int minSwapInterval;
    const int maxSwapInterval;
    const int numFramebuffers;
    int reserved[7];
    int (*setSwapInterval)(struct framebuffer_device_t* window, int interval);
    int (*setUpdateRect)(struct framebuffer_device_t* window, int left, int top,
                         int width, int height);
    int (*post)(struct framebuffer_device_t* dev, buffer_handle_t buffer);
    int (*compositionComplete)(struct framebuffer_device_t* dev);
    void (*dump)(struct framebuffer_device_t* dev, char* buff, int buff_len);
    int (*enableScreen)(struct framebuffer_device_t* dev, int enable);
    void* reserved_proc[6];
} framebuffer_device_t;

/* ---------------------------------------------------------------- graphics.h */
enum {
    HAL_PIXEL_FORMAT_RGBA_8888   = 1,
    HAL_PIXEL_FORMAT_RGBX_8888   = 2,
    HAL_PIXEL_FORMAT_RGB_888     = 3,
    HAL_PIXEL_FORMAT_RGB_565     = 4,
    HAL_PIXEL_FORMAT_BGRA_8888   = 5,
    HAL_PIXEL_FORMAT_RGBA_FP16   = 22,
    HAL_PIXEL_FORMAT_YCbCr_422_SP = 0x10,
    HAL_PIXEL_FORMAT_YCrCb_420_SP = 0x11,
    HAL_PIXEL_FORMAT_YCbCr_420_888 = 0x23,
    HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED = 0x22,
};

#ifdef __cplusplus
}
#endif

#endif /* SIS330_HAL_ABI_H */
