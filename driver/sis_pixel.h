/*
 * Pixel conversion used by the presentation path.
 *
 * Kept in a header so the host test can call the exact function the driver
 * calls: a conversion tested by a copy of itself proves nothing.
 */
#ifndef SIS_PIXEL_H
#define SIS_PIXEL_H

#include <stdint.h>

/* RGBA_8888 (bytes R,G,B,A in memory, so a little-endian uint32 is 0xAABBGGRR)
 * to RGB565: 5 bits red, 6 green, 5 blue, the framebuffer's layout at 16 bpp. */
static inline uint16_t sis_rgba8888_to_rgb565(uint32_t p)
{
    uint16_t r5 = (uint16_t)((p & 0xFF) >> 3);
    uint16_t g6 = (uint16_t)(((p >> 8) & 0xFF) >> 2);
    uint16_t b5 = (uint16_t)(((p >> 16) & 0xFF) >> 3);
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

#endif /* SIS_PIXEL_H */
