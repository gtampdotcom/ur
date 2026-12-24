#ifdef __NABU__

/**
 * @brief   The Adam's SN76489 writes, played on the NABU PC's AY-3-8910
 * @license MIT (written for the NABU port; not from the original game)
 * @verbose sound.c is the Adam's, its port write (psg_port = b) made a call
 *          of sn_write(b): this keeps the SN76489's registers and sets the
 *          AY's to match.
 *          - A tone: the SN's 10-bit period N (3579545 / (32 N) Hz) is the
 *            AY's period too (its clock is half: 1789772 / (16 N) Hz).
 *            Tones 0, 1, 2 -> AY channels A, B, C.
 *          - An attenuation (0 loudest, 15 off, 2 dB steps) -> the AY's
 *            volume 15 - it (about 3 dB steps: a little more range).
 *          - The noise channel: the AY's noise generator, mixed into
 *            channel C (its volume the louder of tone 2's and the noise's).
 *            Its rate: N/512, N/1024, N/2048 (periods 16, 32, 64) or tone
 *            2's period, divided down into the AY's 5-bit noise period.
 *          The AY's I/O port A (the interrupt mask) stays an output, port
 *          B an input (register 7's top bits 01).
 */

#include <stdint.h>

__sfr __at 0x40 IO_AY_DATA;
__sfr __at 0x41 IO_AY_LATCH;

static uint16_t per[3];
static uint8_t att[4] = { 15, 15, 15, 15 };
static uint8_t latch, noise_ctl, mixer;

static void ay(uint8_t r, uint8_t v)
{
    IO_AY_LATCH = r;
    IO_AY_DATA = v;
}

static void set_noise(void)
{
    uint16_t p;
    switch (noise_ctl & 3) {
    case 0: p = 16; break;
    case 1: p = 32; break;
    case 2: p = 64; break;
    default: p = per[2]; break;
    }
    p >>= 1;                            /* (the SN's shifter steps at half the tone's rate) */
    if (p > 31)
        p = 31;
    if (!p)
        p = 1;
    ay(6, (uint8_t)p);
}

static void set_c(void)
{
    uint8_t a = att[2], m;
    /* noise on: in channel C, at the louder of the two */
    if (att[3] < 15) {
        if (att[3] < a)
            a = att[3];
        m = (uint8_t)(mixer & ~0x20);   /* channel C's noise on */
        if (att[2] == 15)
            m |= 0x04;                  /* (only the noise: C's tone off) */
        else
            m &= ~0x04;
    } else
        m = (uint8_t)((mixer & ~0x04) | 0x20);
    if (m != mixer) {
        mixer = m;
        ay(7, mixer);
    }
    ay(10, 15 - a);
}

void sn_write(uint8_t b)
{
    uint8_t ch;
    if (!mixer) {
        mixer = 0x78;                   /* (01 111 000: ports A out, B in; the noise off, the tones on) */
        ay(7, mixer);
    }
    if (b & 0x80) {
        latch = b;
        ch = (b >> 5) & 3;
        if (b & 0x10) {                 /* an attenuation */
            att[ch] = b & 15;
            if (ch < 2)
                ay(8 + ch, 15 - att[ch]);
            else
                set_c();
            return;
        }
        if (ch == 3) {                  /* the noise's control */
            noise_ctl = b & 7;
            set_noise();
            return;
        }
        per[ch] = (per[ch] & 0x3F0) | (b & 15);
    } else {                            /* data: the period's top 6 bits (the latched tone) */
        ch = (latch >> 5) & 3;
        if (ch == 3 || (latch & 0x10))
            return;
        per[ch] = (per[ch] & 15) | ((uint16_t)(b & 0x3F) << 4);
    }
    ay(ch * 2, (uint8_t)per[ch]);
    ay(ch * 2 + 1, (uint8_t)(per[ch] >> 8));
    if (ch == 2 && (noise_ctl & 3) == 3)
        set_noise();
}

/* everything quiet (util.c's quit) */
void sound_off(void)
{
    sn_write(0x9F);
    sn_write(0xBF);
    sn_write(0xDF);
    sn_write(0xFF);
}

#endif /* __NABU__ */
