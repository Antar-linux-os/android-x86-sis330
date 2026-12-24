/*
 * engine_test: check the register sequence the engine code writes, without a
 * card. MMIO is a plain buffer, Q_STATUS is pre-set to "idle", and every
 * register the driver writes is compared against the value the X driver's
 * sequence puts there.
 *
 * This is not a hardware test and cannot become one: it proves the code writes
 * the registers in the documented order with the documented values, which is
 * the part that can be wrong in a way no compiler catches. Whether the chip
 * accepts them is the probe's question, on the machine with the card.
 *
 * Build and run on the host:  cc -I.. engine_test.c ../sis330_engine.c
 */

#include <stdio.h>
#include <string.h>

#include "sis330_engine.h"
#include "sis_pixel.h"

#define MMIO_SIZE 65536

static unsigned char mmio[MMIO_SIZE];
static int failures;
static sis330_engine_t e_g;   /* used by the pixel section */

static unsigned rd32(unsigned off) { unsigned v; memcpy(&v, mmio + off, 4); return v; }
static unsigned rd16(unsigned off) { unsigned short v; memcpy(&v, mmio + off, 2); return v; }

static void expect32(const char* what, unsigned off, unsigned want)
{
    unsigned got = rd32(off);
    if (got != want) {
        printf("FAIL %s: reg 0x%04x = 0x%08x, expected 0x%08x\n", what, off, got, want);
        failures++;
    } else {
        printf("PASS %s: reg 0x%04x = 0x%08x\n", what, off, got);
    }
}

static void expect16(const char* what, unsigned off, unsigned want)
{
    unsigned got = rd16(off);
    if (got != want) {
        printf("FAIL %s: reg 0x%04x = 0x%04x, expected 0x%04x\n", what, off, got, want);
        failures++;
    } else {
        printf("PASS %s: reg 0x%04x = 0x%04x\n", what, off, got);
    }
}

static void mark_idle(void)
{
    /* Q_STATUS+2 bit 15 set is what SiSIdle waits for. */
    unsigned short v = 0x8000;
    memcpy(mmio + SIS_Q_STATUS + 2, &v, 2);
}

static int pixels(void);

/* ---------------------------------------------------------------- pixels
 *
 * The registers are only half of correctness. The other half is whether the
 * numbers in them describe the rectangle we meant: the right bytes per pixel,
 * the right row length, the right offset into VRAM, and the right corner. A
 * real chip cannot answer that here - QEMU has no SiS - so this section reads
 * the registers back and applies the operation they describe to a plain
 * buffer, then checks the pixels. It proves the arithmetic, not the silicon.
 */

static unsigned char vram[8u << 20];

static int reg_depth_bits(void)
{
    unsigned d = rd16(SIS_AGP_BASE);
    if (d == 0x8000) return 16;
    if (d == 0xC000) return 32;
    return 8;
}

static void apply_fill(void)
{
    uint32_t dst = rd32(SIS_DST_ADDR);
    int pitch = (int)rd16(SIS_DST_PITCH);
    int bits = reg_depth_bits();
    int bpp = bits / 8;
    uint32_t xy = rd32(SIS_DST_Y);
    int x = (int)(xy >> 16), y = (int)(xy & 0xFFFF);
    uint32_t rect = rd32(SIS_RECT_WIDTH);
    int w = (int)(rect >> 16), h = (int)(rect & 0xFFFF);
    uint32_t colour = rd32(SIS_PAT_FGCOLOR);
    int r, c;

    for (r = 0; r < h; r++) {
        unsigned char* row = vram + dst + (size_t)(y + r) * pitch;
        for (c = 0; c < w; c++) {
            unsigned char* px = row + (size_t)(x + c) * bpp;
            if (bpp == 2) { unsigned short v = (unsigned short)colour; memcpy(px, &v, 2); }
            else if (bpp == 4) { memcpy(px, &colour, 4); }
            else *px = (unsigned char)colour;
        }
    }
}

static void apply_copy(void)
{
    uint32_t src = rd32(SIS_SRC_ADDR);
    uint32_t dst = rd32(SIS_DST_ADDR);
    int pitch = (int)rd16(SIS_DST_PITCH);
    int bpp = reg_depth_bits() / 8;
    uint32_t sxy = rd32(SIS_SRC_Y), dxy = rd32(SIS_DST_Y);
    int sx = (int)(sxy >> 16), sy = (int)(sxy & 0xFFFF);
    int dx = (int)(dxy >> 16), dy = (int)(dxy & 0xFFFF);
    uint32_t rect = rd32(SIS_RECT_WIDTH);
    int w = (int)(rect >> 16), h = (int)(rect & 0xFFFF);
    int r;

    for (r = 0; r < h; r++) {
        const unsigned char* srow = vram + src + (size_t)(sy + r) * pitch;
        unsigned char* drow = vram + dst + (size_t)(dy + r) * pitch;
        memmove(drow + (size_t)dx * bpp, srow + (size_t)sx * bpp, (size_t)w * bpp);
    }
}

static void expect_px(const char* what, uint32_t off, int pitch, int bpp,
                      int x, int y, uint32_t want)
{
    const unsigned char* p = vram + off + (size_t)y * pitch + (size_t)x * bpp;
    uint32_t got = 0;
    if (bpp == 2) { unsigned short v; memcpy(&v, p, 2); got = v; }
    else if (bpp == 4) { memcpy(&got, p, 4); }
    else got = *p;
    if (got != want) {
        printf("FAIL %s: pixel (%d,%d) = 0x%x, expected 0x%x\n", what, x, y, got, want);
        failures++;
    } else {
        printf("PASS %s: pixel (%d,%d) = 0x%x\n", what, x, y, got);
    }
}

static int pixels(void)
{
    const int pitch = 2048;
    const uint32_t base = 0x00100000;
    int i;

    printf("=== pixels: 16 bpp fill at offset (2,3), 4x5, colour 0xF800\n");
    memset(mmio, 0, sizeof(mmio));
    memset(vram, 0, sizeof(vram));
    mark_idle();
    if (sis330_fill(&e_g, base, pitch, 16, 2, 3, 4, 5, 0xF800) != 0) { failures++; }
    apply_fill();
    expect_px("fill inside", base, pitch, 2, 2, 3, 0xF800);
    expect_px("fill inside", base, pitch, 2, 5, 7, 0xF800);
    expect_px("fill left edge", base, pitch, 2, 1, 3, 0);
    expect_px("fill right edge", base, pitch, 2, 6, 3, 0);
    expect_px("fill above", base, pitch, 2, 2, 2, 0);
    expect_px("fill below", base, pitch, 2, 2, 8, 0);

    printf("=== pixels: 16 bpp copy 4x5 from (0,0)@0x200000 to (1,2)@0x100000\n");
    memset(mmio, 0, sizeof(mmio));
    memset(vram, 0, sizeof(vram));
    for (i = 0; i < 4 * 5; i++) {
        uint32_t off = 0x00200000 + (size_t)(i / 4) * pitch + (size_t)(i % 4) * 2;
        unsigned short v = (unsigned short)(0x1000 + i);
        memcpy(vram + off, &v, 2);
    }
    mark_idle();
    if (sis330_copy(&e_g, 0x00200000, base, pitch, 16, 0, 0, 1, 2, 4, 5) != 0) { failures++; }
    apply_copy();
    expect_px("copy first", base, pitch, 2, 1, 2, 0x1000);
    expect_px("copy last", base, pitch, 2, 4, 6, 0x1013);
    expect_px("copy left of dst", base, pitch, 2, 0, 2, 0);
    expect_px("copy above dst", base, pitch, 2, 1, 1, 0);

    printf("=== pixels: 32 bpp fill 3x2 at (0,0)\n");
    memset(mmio, 0, sizeof(mmio));
    memset(vram, 0, sizeof(vram));
    mark_idle();
    if (sis330_fill(&e_g, base, 5120, 32, 0, 0, 3, 2, 0x00FF00FF) != 0) { failures++; }
    apply_fill();
    expect_px("32bpp fill", base, 5120, 4, 0, 0, 0x00FF00FF);
    expect_px("32bpp fill", base, 5120, 4, 2, 1, 0x00FF00FF);
    expect_px("32bpp outside", base, 5120, 4, 3, 0, 0);

    return failures;
}

/* ------------------------------------------------------- pixel conversion
 *
 * The presentation path converts RGBA_8888 to RGB565 whenever the framebuffer
 * is 16 bpp, which is every boot of this image. It calls the same function
 * these lines call, so a mistake there fails here rather than on the machine.
 */
static void expect565(const char* what, uint32_t rgba, uint16_t want)
{
    uint16_t got = sis_rgba8888_to_rgb565(rgba);
    if (got != want) {
        printf("FAIL %s: 0x%08x -> 0x%04x, expected 0x%04x\n", what, rgba, got, want);
        failures++;
    } else {
        printf("PASS %s: 0x%08x -> 0x%04x\n", what, rgba, got);
    }
}

static int conversion(void)
{
    /* In memory the bytes are R,G,B,A, so a little-endian uint32 is 0xAABBGGRR. */
    expect565("red",   0xFF0000FFu, 0xF800);
    expect565("green", 0xFF00FF00u, 0x07E0);
    expect565("blue",  0xFFFF0000u, 0x001F);
    expect565("white", 0xFFFFFFFFu, 0xFFFF);
    expect565("black", 0xFF000000u, 0x0000);
    expect565("grey",  0xFF808080u, 0x8410);
    return failures;
}

int main(void)
{
    sis330_engine_t e;
    int rc;

    memset(&e, 0, sizeof(e));
    e.mmio = (volatile uint8_t*)mmio;
    e.vram_len = 32u << 20;

    printf("=== engine fill, 640x480 at 16 bpp, colour 0xF800\n");
    memset(mmio, 0, sizeof(mmio));
    mark_idle();
    rc = sis330_fill(&e, 0x00100000, 2048, 16, 0, 0, 640, 480, 0xF800);
    if (rc != 0) { printf("FAIL sis330_fill returned %d\n", rc); failures++; }
    expect32("dst base", SIS_DST_ADDR, 0x00100000);
    expect16("dst pitch", SIS_DST_PITCH, 2048);
    expect16("depth code", SIS_AGP_BASE, 0x8000);
    expect32("pattern colour", SIS_PAT_FGCOLOR, 0xF800);
    expect32("dst x/y", SIS_DST_Y, 0);
    expect32("rect w/h", SIS_RECT_WIDTH, (640u << 16) | 480u);
    /* BITBLT | ROP 0xF0 in bits 15:8 | depth 16 in bits 17:16 */
    expect32("command", SIS_COMMAND_READY, 0x00000000u | (0xF0u << 8) | 0x00010000u);
    expect32("trigger", SIS_FIRE_TRIGGER, 0);

    printf("=== engine copy, 640x240 from 0x200000 to 0, 16 bpp\n");
    memset(mmio, 0, sizeof(mmio));
    mark_idle();
    rc = sis330_copy(&e, 0x00200000, 0x00000000, 2048, 16, 0, 0, 0, 0, 640, 240);
    if (rc != 0) { printf("FAIL sis330_copy returned %d\n", rc); failures++; }
    expect32("src base", SIS_SRC_ADDR, 0x00200000);
    expect16("src pitch", SIS_SRC_PITCH, 2048);
    expect32("src x/y", SIS_SRC_Y, 0);
    expect32("dst base", SIS_DST_ADDR, 0);
    expect32("rect w/h", SIS_RECT_WIDTH, (640u << 16) | 240u);
    /* BITBLT | ROP 0xCC in bits 15:8 | depth 16 */
    expect32("command", SIS_COMMAND_READY, 0x00000000u | (0xCCu << 8) | 0x00010000u);

    printf("=== a command that never completes must not hang\n");
    memset(mmio, 0, sizeof(mmio));   /* Q_STATUS stays 0: never idle */
    rc = sis330_fill(&e, 0x00100000, 2048, 16, 0, 0, 64, 64, 0);
    if (rc == 0) { printf("FAIL sis330_fill succeeded with a dead engine\n"); failures++; }
    else printf("PASS a dead engine returns %d instead of spinning\n", rc);
    if (e.idle_timeouts < 1) { printf("FAIL idle timeout not counted\n"); failures++; }
    else printf("PASS idle timeouts counted: %d\n", e.idle_timeouts);

    printf("=== 32 bpp depth code\n");
    memset(mmio, 0, sizeof(mmio));
    mark_idle();
    sis330_fill(&e, 0, 5120, 32, 0, 0, 1280, 800, 0x00FF00FF);
    expect16("depth code", SIS_AGP_BASE, 0xC000);
    expect32("command", SIS_COMMAND_READY, (0xF0u << 8) | 0x00020000u);

    printf("=== engine pixels (registers applied to a plain buffer)\n");
    e_g.mmio = (volatile uint8_t*)mmio;
    e_g.vram_len = sizeof(vram);
    pixels();

    printf("=== pixel conversion (the function post() calls)\n");
    conversion();

    printf("=== %s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
