/* SPDX-License-Identifier: MIT */
/*
 * NABU PC platform glue for the Royal Game of Ur (src/nabu/main.c is the
 * Adam's, src/adam/main.c, with its input calls pointed here).
 *
 *  - Start-up and quitting: the AY's interrupt mask (keyboard only), our
 *    keyboard interrupt handler (nabu_hw.asm: a queue of codes, kept also
 *    while a RetroNET request has interrupts off); Q goes back to the boot
 *    ROM (the Internet Adapter's menu).
 *  - Input: the Adam's two paths. Keys (nabu_key: printable, RETURN,
 *    DELETE) and a ColecoVision-style controller word (nabu_joystick: the
 *    MOVE_* bits of z88dk's games.h), made from the NABU joysticks and the
 *    arrow keys (E0h-E3h down, F0h-F3h up, so they are held like a stick).
 *  - App keys: fujinet-lib's fuji_*_appkey over rn.c's (files in the
 *    adapter's store, AKccccaakk.KEY), the same blob as every Ur build.
 */
#ifdef __NABU__

#include <stdint.h>
#include <stdbool.h>
#include <games.h>
#include "fujinet-fuji.h"

__sfr __at 0x40 IO_AY_DATA;
__sfr __at 0x41 IO_AY_LATCH;

void kb_install(void);                  /* nabu_hw.asm */
uint8_t kb_get(void);                   /* nabu_hw.asm: the next code, 0 if none */
void sound_off(void);                   /* sn.c */
uint16_t custom_read_appkey(uint16_t creator_id, uint8_t app_id, uint8_t key_id, char *destination);
void custom_write_appkey(uint16_t creator_id, uint8_t app_id, uint8_t key_id, uint16_t count, char *data);

void nabu_init(void)
{
    __asm__("di");
    IO_AY_LATCH = 7;
    IO_AY_DATA = 0x7F;                  /* the tones off; port A an output, B an input */
    IO_AY_LATCH = 14;
    IO_AY_DATA = 0x20;                  /* the keyboard's interrupt only */
    __asm__("ei");
    kb_install();
}

/* back to the boot ROM, as after a reset: silent, the VDP blanked with its
 * interrupt off, the ROM in and its start */
void nabu_quit(void)
{
    sound_off();
    __asm
        di
        ld      a,0x80                  ; VDP register 1: 16K, blanked, no interrupt
        out     (0xA1),a
        ld      a,0x81
        out     (0xA1),a
        in      a,(0xA1)
        ld      a,2                     ; the boot ROM back in
        out     (0),a
        rst     0
    __endasm;
}

/* ---- input ------------------------------------------------------------ */

static uint8_t joy[2], jsel, arrows, pending;

/* the waiting codes taken, up to a key (the codes after it wait in the
 * queue till it has been taken) */
static void poll(void)
{
    static uint8_t k;
    while (!pending && (k = kb_get()) != 0) {
        if (k >= 0x80 && k <= 0x83)             /* joystick 1-4: its byte follows */
            jsel = k & 3;
        else if ((k & 0xE0) == 0xA0) {          /* a joystick byte */
            if (jsel < 2)
                joy[jsel] = k & 0x1F;
        } else if ((k & 0xFC) == 0xE0)          /* an arrow down: right, left, up, down */
            arrows |= (uint8_t)(1 << (k & 3));
        else if ((k & 0xFC) == 0xF0)            /* and up */
            arrows &= (uint8_t)~(1 << (k & 3));
        else if (k < 0x80)
            pending = k;
    }
}

/* a key, 0 if none (RETURN 0Dh, DELETE 7Fh) */
unsigned char nabu_key(void)
{
    uint8_t k;
    poll();
    k = pending;
    pending = 0;
    return k;
}

/* a key, waited for */
unsigned char nabu_getkey(void)
{
    uint8_t k;
    while ((k = nabu_key()) == 0)
        ;
    return k;
}

/* z88dk's joystick() word as the ColecoVision's: no keypad (the high byte
 * 0), the stick and button in the low byte */
unsigned int nabu_joystick(void)
{
    uint8_t raw, v = 0;
    poll();
    raw = joy[0] | joy[1];
    if ((raw & 4) || (arrows & 1))
        v |= MOVE_RIGHT;
    if ((raw & 1) || (arrows & 2))
        v |= MOVE_LEFT;
    if ((raw & 8) || (arrows & 4))
        v |= MOVE_UP;
    if ((raw & 2) || (arrows & 8))
        v |= MOVE_DOWN;
    if (raw & 0x10)
        v |= MOVE_FIRE;
    return v;
}

/* ---- app keys --------------------------------------------------------- */

static uint16_t ak_creator;
static uint8_t ak_app;

uint8_t fuji_set_appkey_details(uint16_t creator_id, uint8_t app_id, uint8_t mode)
{
    (void)mode;
    ak_creator = creator_id;
    ak_app = app_id;
    return 1;
}

bool fuji_read_appkey(uint8_t key_id, uint16_t *count, uint8_t *data)
{
    *count = custom_read_appkey(ak_creator, ak_app, key_id, (char *)data);
    return *count != 0;
}

bool fuji_write_appkey(uint8_t key_id, uint16_t count, uint8_t *data)
{
    custom_write_appkey(ak_creator, ak_app, key_id, count, (char *)data);
    return true;
}

#endif /* __NABU__ */
