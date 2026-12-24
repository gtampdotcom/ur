"""tools/nabu/port_main.py -- src/nabu/main.c and sound.c from the Adam's
(src/adam): the same game, its input calls made the NABU's (src/nabu/nabu.c),
its SN76489 writes the AY's (sn.c). Run again after src/adam changes:

    python tools/nabu/port_main.py
"""
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
A = os.path.join(ROOT, "src", "adam")
N = os.path.join(ROOT, "src", "nabu")


def rd(p):
    return open(p, encoding="utf-8", newline="").read().replace("\r\n", "\n")


def sub(s, a, b, n=1):
    assert s.count(a) >= 1, a
    return s.replace(a, b) if n == 0 else s.replace(a, b, n)


s = rd(os.path.join(A, "main.c"))

s = sub(s, " * Coleco Adam (Z80 / z88dk) — Royal Game of Ur, local-play bring-up.\n",
        " * NABU PC (Z80 / z88dk) — Royal Game of Ur: the Coleco Adam's (src/adam/main.c),\n"
        " * made by tools/nabu/port_main.py. Its input is src/nabu/nabu.c's (the NABU\n"
        " * keyboard, joysticks and arrow keys), its online play a TCP socket made by\n"
        " * the NABU Internet Adapter (rn.c), its profile a file in the adapter's store.\n"
        " *\n"
        " * (The Adam's notes:)\n")

# the Adam's EOS keyboard -> nabu.c's queue
s = sub(s, """#include <arch/z80.h>       /* AsmCall + Z80_registers: raw-flag non-blocking kbd poll */
extern unsigned char eos_read_keyboard(void);       /* blocking read (text entry)      */
extern unsigned char eos_start_read_keyboard(void); /* kick off a background read      */
""", """/* NABU: src/nabu/nabu.c (a queue of key codes: nothing to start, one code a press) */
unsigned char nabu_key(void);
unsigned char nabu_getkey(void);
unsigned int nabu_joystick(void);
void nabu_init(void);
void nabu_quit(void);
void rn_player_name(char *out);
#define eos_read_keyboard()       nabu_getkey()
#define eos_start_read_keyboard() ((void)0)
""")
s = sub(s, "joystick(3)", "nabu_joystick()", 0)
s = sub(s, "#define SETTLE_PASSES 2u", "#define SETTLE_PASSES 0u   /* (NABU: one code a press, no debounce) */")
s, k = re.subn(r"static unsigned char kbd_poll\(void\)\n\{.*?\n\}\n",
               "static unsigned char kbd_poll(void)\n{\n    return nabu_key();                               /* NABU: 0 if none */\n}\n",
               s, flags=re.S)
assert k == 1
# RETURN and space confirm, as FIRE (the NABU's controller is rarely plugged in)
s = sub(s, """        k = kbd_poll();
        if (k >= 0x20 && k < 0x7F) {""", """        k = kbd_poll();
        if (k == 0x0D) { g_seed = (uint16_t)(g_seed * 31u + 1); return '\\r'; }   /* NABU: RETURN */
        if (k >= 0x20 && k < 0x7F) {""")
s = sub(s, """    if (k >= '1' && k <= '9') { g_seed = (uint16_t)(g_seed * 31u + k); settle(); return k; }
#endif
    return 0;""", """    if (k >= '1' && k <= '9') { g_seed = (uint16_t)(g_seed * 31u + k); settle(); return k; }
    if (k == 0x0D || k == ' ') return '\\r';         /* NABU: RETURN / space confirm */
#endif
    return 0;""")

# names: the NABU's, and its player name from the adapter
s = sub(s, 'static char     g_name[UR_NAME_LEN + 1] = "ADAM";', 'static char     g_name[UR_NAME_LEN + 1] = "NABU";')
s = sub(s, """    if (network_init() != FN_ERR_OK) {
        gotoxy(TX,3); cputs("No FujiNet found. Key...");""", """    if (network_init() != FN_ERR_OK) {
        gotoxy(TX,3); cputs("No adapter found. Key...");""")
s = sub(s, "    if (!g_loaded) { profile_load(); g_loaded = true; }\n", "    nabu_profile();\n")
s = sub(s, "/* Blocking key read for text entry:", """/* NABU: the profile from the adapter's store at start (the adapter that
 * loaded us is always there); no profile yet: the adapter's player name. */
static void nabu_profile(void)
{
    char an[17];
    unsigned char i;
    if (g_loaded) return;
    g_loaded = true;
    if (profile_load()) return;
    rn_player_name(an);
    for (i = 0; an[i] && i < UR_NAME_LEN; i++) g_name[i] = an[i];
    if (i) g_name[i] = 0;
}

/* Blocking key read for text entry:""")

s = sub(s, """        gotoxy(TX,2);  cputs("Coleco Adam");
        gotoxy(TX,5);  cputs("1) Two players");
        gotoxy(TX,6);  cputs("2) One player vs computer");
        gotoxy(TX,7);  cputs("3) Online (FujiNet)");
        gotoxy(TX,8);  cputs("4) Set name");
        gotoxy(TX,9);  cputs("5) Set server");""", """        gotoxy(TX,2);  cputs("NABU PC");
        gotoxy(TX,5);  cputs("1) Two players");
        gotoxy(TX,6);  cputs("2) One player vs computer");
        gotoxy(TX,7);  cputs("3) Online");
        gotoxy(TX,8);  cputs("4) Set name");
        gotoxy(TX,9);  cputs("5) Set server");
        gotoxy(TX,10); cputs("Q) Quit");""")
s = sub(s, """        if (key == '5') { set_host();    continue; }
""", """        if (key == '5') { set_host();    continue; }
        if (key == 'Q' || key == 'q') nabu_quit();
""")
s = sub(s, """    bordercolor(COL_BG);            /* lapis border around the screen */
""", """    nabu_init();                    /* NABU: the keyboard's interrupt, the AY */
    nabu_profile();                 /* NABU: the name and server, from the adapter's store */
    bordercolor(COL_BG);            /* lapis border around the screen */
""")
open(os.path.join(N, "main.c"), "w", encoding="utf-8", newline="").write(s)

s = rd(os.path.join(A, "sound.c"))
s = sub(s, "#include <stdlib.h>     /* outp() */\n", "void sn_write(uint8_t b);   /* NABU: sn.c, the SN76489 write played on the AY */\n")
s = sub(s, "#define SN_PORT 0xFF\n", "")
s, k = re.subn(r"outp\(SN_PORT, (?:\(unsigned int\))?(.*?)\);", r"sn_write((uint8_t)\1);", s)
assert "outp(SN_PORT" not in s, "outp left"
open(os.path.join(N, "sound.c"), "w", encoding="utf-8", newline="").write(s)
print("src/nabu/main.c, sound.c made (%d sound writes)" % k)

# the hints: the NABU's keys
p = os.path.join(N, "main.c")
s = rd(p)
s = sub(s, 'cputs("Keypad 1-3");', 'cputs("Keys 1-3");')
s = sub(s, 'cputs("Stick+FIRE or 1-N   ");', 'cputs("Arrows+RETURN or 1-N");')
open(p, "w", encoding="utf-8", newline="").write(s)
