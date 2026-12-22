/*
 * SiS 315/330/340 2D engine: solid fill and screen-to-screen copy, driven
 * through MMIO.
 *
 * Derived from xf86-video-sis (XLibre fork), src/sis310_accel.h and
 * src/sis310_accel.c, which are:
 *
 *   Copyright (C) 2001-2005 by Thomas Winischhofer, Vienna, Austria
 *
 *   Redistribution and use in source and binary forms, with or without
 *   modification, are permitted provided that the following conditions
 *   are met:
 *   1) Redistributions of source code must retain the above copyright
 *      notice, this list of conditions and the following disclaimer.
 *   2) Redistributions in binary form must reproduce the above copyright
 *      notice, this list of conditions and the following disclaimer in the
 *      documentation and/or other materials provided with the distribution.
 *   3) The name of the author may not be used to endorse or promote products
 *      derived from this software without specific prior written permission.
 *
 *   THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 *   IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 *   OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 *   IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 *   INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 *   NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 *   DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 *   THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 *   (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 *   THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * The sequence follows the X driver's EXA hooks: SiSPrepareSolid/SiSSolid for
 * fills and SiSPrepareCopy/SiSCopy for copies, with SiSIdle between commands.
 * Nothing here is taken from the kernel's drivers/video/fbdev/sis, which is
 * GPL-2-or-later only; the same sequence exists in the BSD driver above.
 */

#ifndef SIS330_ENGINE_H
#define SIS330_ENGINE_H

#include <stdint.h>

/* Register offsets inside BAR1, from sis310_accel.h. */
#define SIS_SRC_ADDR        0x8200  /* source base, VRAM offset            */
#define SIS_SRC_PITCH       0x8204  /* source pitch, 16-bit                */
#define SIS_AGP_BASE        0x8206  /* destination colour depth, 16-bit    */
#define SIS_SRC_Y           0x8208  /* (x << 16) | y                       */
#define SIS_DST_Y           0x820C  /* (x << 16) | y                       */
#define SIS_DST_ADDR        0x8210  /* destination base, VRAM offset       */
#define SIS_DST_PITCH       0x8214  /* pitch low 16, height high 16        */
#define SIS_RECT_WIDTH      0x8218  /* width low 16, height high 16        */
#define SIS_PAT_FGCOLOR     0x821C  /* solid fill colour                   */
#define SIS_COMMAND_READY   0x823C  /* command word goes here              */
#define SIS_FIRE_TRIGGER    0x8240  /* trigger                             */
#define SIS_Q_STATUS        0x85CC  /* queue status                        */

/* Command words and flags, from sis310_accel.h. */
#define SIS_CMD_BITBLT          0x00000000
#define SIS_ROP_PATFG           0xF0    /* pattern copy, GXcopy            */
#define SIS_ROP_COPY            0xCC    /* screen-to-screen, GXcopy        */
#define SIS_DEPTH_8             0x00000000
#define SIS_DEPTH_16            0x00010000
#define SIS_DEPTH_32            0x00020000
/* Destination colour depth as written to SIS_AGP_BASE, 16-bit. */
#define SIS_DST_DEPTH_8         0x0000
#define SIS_DST_DEPTH_16        0x8000
#define SIS_DST_DEPTH_32        0xC000

/* What the engine needs to know about the card. */
typedef struct sis330_engine {
    volatile uint8_t* mmio;     /* BAR1, 64 KB of registers */
    uint32_t vram_base_phys;    /* physical start of VRAM   */
    uint32_t vram_len;
    int idle_timeouts;          /* commands that never completed */
} sis330_engine_t;

/* Fill a rectangle at a VRAM offset with one colour. Returns 0 or -errno. */
int sis330_fill(sis330_engine_t* e, uint32_t vram_offset, int pitch, int bpp,
                int x, int y, int w, int h, uint32_t colour);

/* Copy a rectangle from one VRAM offset to another, same pitch and depth. */
int sis330_copy(sis330_engine_t* e, uint32_t src_offset, uint32_t dst_offset,
                int pitch, int bpp, int src_x, int src_y,
                int dst_x, int dst_y, int w, int h);

/* Wait for the engine to go idle. Returns 0, or -ETIMEDOUT. */
int sis330_idle(sis330_engine_t* e);

#endif /* SIS330_ENGINE_H */
