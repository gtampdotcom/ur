#ifdef __NABU__

/**
 * @brief   NABU PC network and app keys: the NABU Internet Adapter's RetroNET
 *          file store, over the HCCA
 * @license MIT (written for the NABU port; not from the original game)
 * @verbose The NABU has no FujiNet. The game servers speak HTTPS, which the
 *          NABU can't, but the Internet Adapter opens an http(s) URL as a
 *          file (it fetches it then): getResponse() is open (A3h), size
 *          (A4h), read (A5h), close (A7h).
 *
 *          fujinet-lib's network_open/read/close (Blackjack) and the
 *          CUSTOM_FUJINET_CALLS ones (Fujitzee, Fujirkle) are the same.
 *
 *          App keys are files in the adapter's store, AKccccaakk.KEY
 *          (creator, app and key in hex), so a name typed in one of these
 *          games is the next one's too (the lobby's key). Without a name
 *          key, the player name set in the adapter (EFh 02h, an adapter
 *          from 2026.11.10.00 on) is used.
 *
 *          Each request runs with interrupts off (the HCCA's receive loop,
 *          nabu_hw.asm rn_rx, takes the keyboard's codes meanwhile).
 */

#include <stdint.h>
#include <string.h>

/* (the games' own network.h / appkey.h differ in their pointer types, so
 * they aren't included: the calls are the same) */
#define MAX_APPKEY_LEN 64

__sfr __at 0x80 IO_HCCA;
__sfr __at 0x40 IO_AY_DATA;
__sfr __at 0x41 IO_AY_LATCH;

uint16_t rn_rx(void);                   /* nabu_hw.asm: a reply */
extern uint8_t *rn_dst;
extern uint16_t rn_n, rn_first, rn_len, rn_got;
extern uint8_t rn_pre;

/* rn_rx's arguments: into dst, up to n bytes, a length first (pre: its
 * bytes, 0 none), the first byte waited for first x ~1.4 s */
static uint16_t rx(uint8_t *dst, uint16_t n, uint8_t pre, uint16_t first)
{
    rn_dst = dst;
    rn_n = n;
    rn_pre = pre;
    rn_first = first;
    return rn_rx();
}

static uint8_t saved_mask;
static uint8_t rb[4];

static void rn_begin(void)
{
    __asm__("di");
    IO_AY_LATCH = 14;
    saved_mask = IO_AY_DATA;
}

static void rn_end(void)
{
    IO_AY_LATCH = 14;
    IO_AY_DATA = saved_mask;
    __asm__("ei");
}

static void tx(uint8_t c)
{
    uint16_t t = 0;
    IO_AY_LATCH = 14;
    IO_AY_DATA = 0x40;              /* the mask: send */
    IO_AY_LATCH = 15;
    while (!(IO_AY_DATA & 1))
        if (++t == 0)
            break;                  /* (never: but never hang) */
    IO_HCCA = c;
}

static void tx_n(const uint8_t *p, uint8_t n)
{
    while (n--)
        tx(*p++);
}

static void tx16(uint16_t v)
{
    tx((uint8_t)v);
    tx((uint8_t)(v >> 8));
}

/* A3h: open; the handle, 0xFF if the adapter didn't answer */
static uint8_t rn_open(const char *name, uint16_t flags)
{
    uint8_t n = (uint8_t)strlen(name);
    rn_begin();
    tx(0xA3);
    tx(n);
    tx_n((const uint8_t *)name, n);
    tx16(flags);
    tx(0xFF);                       /* any handle */
    if (rx(rb, 1, 0, 12) != 1)      /* (a URL: up to ~17 s) */
        rb[0] = 0xFF;
    rn_end();
    return rb[0];
}

static void rn_close(uint8_t h)
{
    rn_begin();
    tx(0xA7);
    tx(h);
    rn_end();
}

/* A4h: the size, -1 if none */
static int32_t rn_size(uint8_t h)
{
    int32_t v = -1;
    rn_begin();
    tx(0xA4);
    tx(h);
    if (rx(rb, 4, 0, 2) == 4)
        memcpy(&v, rb, 4);
    rn_end();
    return v;
}

/* A5h: up to len bytes at off into buf; how many came */
static uint16_t rn_read(uint8_t h, uint8_t *buf, uint16_t off, uint16_t len)
{
    uint16_t n = 0;
    rn_begin();
    tx(0xA5);
    tx(h);
    tx16(off);
    tx16(0);
    tx16(len);
    n = rx(buf, len, 2, 2);         /* the count (2 bytes), then the bytes */
    rn_end();
    return n;
}

/* the URL without FujiNet's "N:" */
static const char *url_of(const char *spec)
{
    if ((spec[0] == 'N' || spec[0] == 'n') && spec[1] == ':')
        return spec + 2;
    if ((spec[0] == 'N' || spec[0] == 'n') && spec[1] >= '1' && spec[1] <= '8' && spec[2] == ':')
        return spec + 3;
    return spec;
}

#ifndef NABU_TCP_NETWORK
/* fujinet-lib's network_open / network_read / network_close, as these games
 * use them (an HTTP GET: one open at a time, read from its start) */
static uint8_t net_h = 0xFF;
static int32_t net_size;
static uint16_t net_at;

uint8_t network_open(const char *devicespec, uint8_t mode, uint8_t trans)
{
    (void)mode;
    (void)trans;
    if (net_h != 0xFF)
        rn_close(net_h);
    net_h = rn_open(url_of(devicespec), 0);
    if (net_h == 0xFF)
        return 1;                       /* (fujinet-lib: not FN_ERR_OK) */
    net_size = rn_size(net_h);
    net_at = 0;
    return 0;
}

int16_t network_read(const char *devicespec, uint8_t *buf, uint16_t len)
{
    uint16_t got = 0, n, want;
    (void)devicespec;
    if (net_h == 0xFF || net_size <= 0)
        return -1;
    if ((int32_t)net_at + len > net_size)
        len = (uint16_t)(net_size - net_at);
    while (got < len) {
        want = len - got;
        if (want > 256)
            want = 256;
        n = rn_read(net_h, buf + got, net_at, want);
        if (!n)
            break;
        got += n;
        net_at += n;
    }
    return (int16_t)got;
}

uint8_t network_close(const char *devicespec)
{
    (void)devicespec;
    if (net_h != 0xFF)
        rn_close(net_h);
    net_h = 0xFF;
    return 0;
}

/* a GET into buffer (max_length at most); the bytes read, 0 or less: none */
static int16_t fetch(const char *url, uint8_t *buffer, uint16_t max_length)
{
    int16_t n;
    if (network_open(url, 0, 0))
        return -1;
    n = network_read(url, buffer, max_length);
    network_close(url);
    return n;
}

/* (5 Card Stud, Texas Hold'em: platform-specific/network.h) */
uint8_t getResponse(const char *url, unsigned char *buffer, uint16_t max_length)
{
    return fetch(url, buffer, max_length) > 0;
}

/* (Fujitzee, Fujirkle: CUSTOM_FUJINET_CALLS) */
int16_t custom_network_call(char *url, uint8_t *buffer, uint16_t max_len)
{
    return fetch(url, buffer, max_len);
}

#endif /* !NABU_TCP_NETWORK */

#ifdef NABU_TCP_NETWORK
/* fujinet-lib's network_* for a game on an N:TCP://host:port/ socket (Royal
 * Game of Ur): the adapter's RetroNET TCP calls, one socket at a time.
 *   D0 open   len host[len] port(16) handle(FF = any) -> handle (FF: failed)
 *   D1 close  handle
 *   D2 avail  handle -> int32 bytes waiting (-1: the socket is shut)
 *   D3 read   handle len(16) -> int32 n (-1: shut), then n bytes
 *   D4 write  handle len(16) data -> int32 written */
extern uint16_t rn_hi;
static uint8_t tcp_h = 0xFF;
uint8_t network_close(const char *devicespec);

uint8_t network_init(void)
{
    return 0;                           /* (the adapter: always there) */
}

uint8_t network_open(const char *devicespec, uint8_t mode, uint8_t trans)
{
    const char *u = url_of(devicespec);
    uint8_t n = 0, i;
    uint16_t port = 0;

    (void)mode;
    (void)trans;
    if ((u[0] | 32) == 't' && (u[1] | 32) == 'c' && (u[2] | 32) == 'p' && u[3] == ':')
        u += 4;
    while (*u == '/')
        ++u;
    while (u[n] && u[n] != ':' && u[n] != '/' && n < 64)
        ++n;
    if (u[n] == ':')
        for (i = n + 1; u[i] >= '0' && u[i] <= '9'; ++i)
            port = port * 10 + (u[i] - '0');
    if (tcp_h != 0xFF)
        network_close(devicespec);
    rn_begin();
    tx(0xD0);
    tx(n);
    tx_n((const uint8_t *)u, n);
    tx16(port);
    tx(0xFF);
    if (rx(rb, 1, 0, 12) != 1)          /* (DNS and a connect: up to ~17 s) */
        rb[0] = 0xFF;
    rn_end();
    tcp_h = rb[0];
    return tcp_h == 0xFF;
}

/* the bytes waiting; conn 0 once the socket is shut */
uint8_t network_status(const char *devicespec, uint16_t *bw, uint8_t *conn, uint8_t *err)
{
    int32_t v = -1;
    uint16_t n;

    (void)devicespec;
    *bw = 0;
    *conn = 0;
    *err = 1;
    if (tcp_h == 0xFF)
        return 1;
    rn_begin();
    tx(0xD2);
    tx(tcp_h);
    n = rx(rb, 4, 0, 2);
    rn_end();
    if (n != 4)
        return 1;
    memcpy(&v, rb, 4);
    if (v < 0)
        return 0;
    *conn = 1;
    *bw = v > 65535L ? 65535U : (uint16_t)v;
    return 0;
}

int16_t network_read(const char *devicespec, uint8_t *buf, uint16_t len)
{
    uint16_t n;

    (void)devicespec;
    if (tcp_h == 0xFF)
        return -1;
    rn_begin();
    tx(0xD3);
    tx(tcp_h);
    tx16(len);
    n = rx(buf, len, 4, 2);             /* the count (an int32), then the bytes */
    rn_end();
    if (rn_got == 0xFFFF || rn_hi)
        return -1;
    return (int16_t)n;
}

uint8_t network_write(const char *devicespec, const uint8_t *buf, uint16_t len)
{
    (void)devicespec;
    if (tcp_h == 0xFF)
        return 1;
    rn_begin();
    tx(0xD4);
    tx(tcp_h);
    tx16(len);
    while (len--)
        tx(*buf++);
    len = rx(rb, 4, 0, 2);
    rn_end();
    return len != 4;
}

uint8_t network_close(const char *devicespec)
{
    (void)devicespec;
    if (tcp_h != 0xFF) {
        rn_begin();
        tx(0xD1);
        tx(tcp_h);
        rn_end();
    }
    tcp_h = 0xFF;
    return 0;
}
#endif /* NABU_TCP_NETWORK */

/* ---- app keys ---------------------------------------------------------- */

static char key_name[16];

static void hex(char *p, uint8_t v)
{
    static const char d[] = "0123456789ABCDEF";
    p[0] = d[v >> 4];
    p[1] = d[v & 15];
}

static const char *key_file(uint16_t creator_id, uint8_t app_id, uint8_t key_id)
{
    key_name[0] = 'A';
    key_name[1] = 'K';
    hex(key_name + 2, (uint8_t)(creator_id >> 8));
    hex(key_name + 4, (uint8_t)creator_id);
    hex(key_name + 6, app_id);
    hex(key_name + 8, key_id);
    strcpy(key_name + 10, ".KEY");
    return key_name;
}

/* The player name set in the Internet Adapter (RetroNET Multiplayer: EFh
 * 02h -> 16 bytes, NUL ended), letters and digits kept, 8 at most; "" if
 * none. An adapter older than MP_VERSION never answers EFh, so its version
 * (BAh 16h: a length, then "yyyy.mm.dd.bb") is asked first: every adapter
 * since 2024 answers that one (an older one times out). */
#define MP_VERSION "2026.11.10.00"

static void adapter_name(char *out)
{
    static uint8_t v[17];
    const char *m = MP_VERSION;
    uint8_t i, n = 0, c;

    out[0] = 0;
    memset(v, 0, sizeof(v));
    rn_begin();
    tx(0xBA);
    tx(0x16);
    if (rx(v, 16, 1, 1) < 13 || rn_got == 0xFFFF)
        goto done;
    for (i = 0; m[i]; ++i) {        /* text order is age */
        if (v[i] > (uint8_t)m[i])
            break;
        if (v[i] < (uint8_t)m[i])
            goto done;              /* too old for a name */
    }
    tx(0xEF);
    tx(0x02);
    memset(v, 0, sizeof(v));
    if (rx(v, 16, 0, 1) != 16)
        goto done;
    for (i = 0; i < 16 && v[i] && n < 8; ++i) {
        c = v[i];
        if (c >= 'a' && c <= 'z')
            c -= 32;
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            out[n++] = c;
    }
    out[n] = 0;
done:
    rn_end();
}

static uint8_t adapter_checked;

/* (a game with its own name key: the adapter's player name, "" if none) */
void rn_player_name(char *out)
{
    adapter_name(out);
}

/* a key into data (MAX_APPKEY_LEN at most, NUL after); its length */
static uint16_t key_read(uint16_t creator_id, uint8_t app_id, uint8_t key_id, char *data)
{
    uint8_t h;
    int32_t size;
    uint16_t n = 0;

    data[0] = 0;
    h = rn_open(key_file(creator_id, app_id, key_id), 0);
    if (h != 0xFF) {
        size = rn_size(h);
        if (size > 0)
            n = rn_read(h, (uint8_t *)data, 0, size > MAX_APPKEY_LEN ? MAX_APPKEY_LEN : (uint16_t)size);
        rn_close(h);
    }
    data[n] = 0;
    /* the lobby's user name, not kept yet: the adapter's player name */
    if (!n && creator_id == 1 && app_id == 1 && key_id == 0 && !adapter_checked) {
        adapter_checked = 1;
        adapter_name(data);
        n = (uint16_t)strlen(data);
    }
    return n;
}

static void key_write(uint16_t creator_id, uint8_t app_id, uint8_t key_id, const char *data, uint16_t n)
{
    uint8_t h;

    if (n > MAX_APPKEY_LEN)
        n = MAX_APPKEY_LEN;
    h = rn_open(key_file(creator_id, app_id, key_id), 1);   /* read and write */
    if (h == 0xFF)
        return;
    rn_begin();
    tx(0xB0);                       /* emptied */
    tx(h);
    tx(0xA9);                       /* then the key appended */
    tx(h);
    tx16(n);
    tx_n((const uint8_t *)data, (uint8_t)n);
    rn_end();
    rn_close(h);
}

#ifndef CUSTOM_FUJINET_CALLS
/* (5 Card Stud, Texas Hold'em, Blackjack: platform-specific/appkey.h; the
 * dice games' misc.c has its own, over the custom_ ones below) */
void read_appkey(uint16_t creator_id, uint8_t app_id, uint8_t key_id, char *data)
{
    key_read(creator_id, app_id, key_id, data);
}

void write_appkey(uint16_t creator_id, uint8_t app_id, uint8_t key_id, const char *data)
{
    key_write(creator_id, app_id, key_id, data, (uint16_t)strlen(data));
}
#endif

/* (Fujitzee, Fujirkle: CUSTOM_FUJINET_CALLS) */
uint16_t custom_read_appkey(uint16_t creator_id, uint8_t app_id, uint8_t key_id, char *destination)
{
    return key_read(creator_id, app_id, key_id, destination);
}

void custom_write_appkey(uint16_t creator_id, uint8_t app_id, uint8_t key_id, uint16_t count, char *data)
{
    key_write(creator_id, app_id, key_id, data, count);
}

#endif /* __NABU__ */
