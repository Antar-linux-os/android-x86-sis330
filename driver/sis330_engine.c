/*
 * SiS 315/330/340 2D engine: solid fill and screen-to-screen copy over MMIO.
 *
 * Licence and provenance: see sis330_engine.h. Derived from xf86-video-sis
 * (BSD-3-Clause, Copyright (C) 2001-2005 Thomas Winischhofer).
 *
 * The register sequence is the one the X driver uses, in the same order:
 * base address, pitch, depth, position, rectangle, colour, then the command
 * word into COMMAND_READY and a zero into FIRE_TRIGGER, then wait for idle.
 * Everything is little-endian MMIO; the engine takes VRAM byte offsets, not
 * pointers, which is why nothing here needs a virtual address for the surface.
 */

#include "sis330_engine.h"

#include <errno.h>
#include <time.h>

/* The X driver writes the command word through a VRAM queue; the direct path
 * below is the same sequence with the registers written one by one, which is
 * what the engine does when the queue is not set up. */
static inline void wr32(sis330_engine_t* e, uint32_t off, uint32_t v)
{
    *(volatile uint32_t*)(e->mmio + off) = v;
}

static inline void wr16(sis330_engine_t* e, uint32_t off, uint16_t v)
{
    *(volatile uint16_t*)(e->mmio + off) = v;
}

static inline uint16_t rd16(sis330_engine_t* e, uint32_t off)
{
    return *(volatile uint16_t*)(e->mmio + off);
}

static uint32_t depth_word(int bpp)
{
    switch (bpp) {
    case 8:  return SIS_DEPTH_8;
    case 16: return SIS_DEPTH_16;
    case 32: return SIS_DEPTH_32;
    default: return 0xFFFFFFFFu;
    }
}

static uint16_t depth_reg(int bpp)
{
    switch (bpp) {
    case 8:  return SIS_DST_DEPTH_8;
    case 16: return SIS_DST_DEPTH_16;
    case 32: return SIS_DST_DEPTH_32;
    default: return 0xFFFF;
    }
}

int sis330_idle(sis330_engine_t* e)
{
    /* SiSIdle in the X driver: poll Q_STATUS+2 for bit 15, four times, because
     * one read can catch the engine between two commands. A command that never
     * completes must not hang the compositor, so this gives up. */
    int spins;
    for (spins = 0; spins < 4; spins++) {
        int i;
        int ok = 0;
        for (i = 0; i < 2000000; i++) {
            if ((rd16(e, SIS_Q_STATUS + 2) & 0x8000) == 0x8000) { ok = 1; break; }
        }
        if (!ok) {
            e->idle_timeouts++;
            return -ETIMEDOUT;
        }
    }
    return 0;
}

static int set_rect(sis330_engine_t* e, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0 || w > 0xFFFF || h > 0xFFFF) return -EINVAL;
    wr32(e, SIS_DST_Y, ((uint32_t)(x & 0xFFFF) << 16) | (uint32_t)(y & 0xFFFF));
    wr32(e, SIS_RECT_WIDTH, ((uint32_t)(w & 0xFFFF) << 16) | (uint32_t)(h & 0xFFFF));
    return 0;
}

static int fire(sis330_engine_t* e, uint32_t command)
{
    wr32(e, SIS_COMMAND_READY, command);
    wr32(e, SIS_FIRE_TRIGGER, 0);
    return sis330_idle(e);
}

int sis330_fill(sis330_engine_t* e, uint32_t vram_offset, int pitch, int bpp,
                int x, int y, int w, int h, uint32_t colour)
{
    uint32_t depth = depth_word(bpp);
    uint16_t dreg = depth_reg(bpp);
    int rc;

    if (!e || !e->mmio) return -ENODEV;
    if (depth == 0xFFFFFFFFu || dreg == 0xFFFF) return -EINVAL;
    if (pitch <= 0 || pitch > 0xFFFF) return -EINVAL;

    rc = sis330_idle(e);
    if (rc) return rc;

    wr32(e, SIS_DST_ADDR, vram_offset);
    wr16(e, SIS_DST_PITCH, (uint16_t)pitch);
    wr16(e, SIS_AGP_BASE, dreg);
    wr32(e, SIS_PAT_FGCOLOR, colour);
    rc = set_rect(e, x, y, w, h);
    if (rc) return rc;

    /* BITBLT with the pattern ROP: the colour in PAT_FGCOLOR is the source. */
    return fire(e, SIS_CMD_BITBLT | ((uint32_t)SIS_ROP_PATFG << 8) | depth);
}

int sis330_copy(sis330_engine_t* e, uint32_t src_offset, uint32_t dst_offset,
                int pitch, int bpp, int src_x, int src_y,
                int dst_x, int dst_y, int w, int h)
{
    uint32_t depth = depth_word(bpp);
    uint16_t dreg = depth_reg(bpp);
    int rc;

    if (!e || !e->mmio) return -ENODEV;
    if (depth == 0xFFFFFFFFu || dreg == 0xFFFF) return -EINVAL;
    if (pitch <= 0 || pitch > 0xFFFF) return -EINVAL;

    rc = sis330_idle(e);
    if (rc) return rc;

    wr32(e, SIS_SRC_ADDR, src_offset);
    wr16(e, SIS_SRC_PITCH, (uint16_t)pitch);
    wr32(e, SIS_SRC_Y, ((uint32_t)(src_x & 0xFFFF) << 16) | (uint32_t)(src_y & 0xFFFF));
    wr32(e, SIS_DST_ADDR, dst_offset);
    wr16(e, SIS_DST_PITCH, (uint16_t)pitch);
    wr16(e, SIS_AGP_BASE, dreg);
    rc = set_rect(e, dst_x, dst_y, w, h);
    if (rc) return rc;

    return fire(e, SIS_CMD_BITBLT | ((uint32_t)SIS_ROP_COPY << 8) | depth);
}
