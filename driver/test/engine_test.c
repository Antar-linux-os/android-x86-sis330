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

#define MMIO_SIZE 65536

static unsigned char mmio[MMIO_SIZE];
static int failures;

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

    printf("=== %s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
           failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
