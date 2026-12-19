# Title pictures

Both were made with PixelLab (pixellab.ai), "ziggurat of Ur at dusk". The
"THE ROYAL GAME OF / UR" logo is stamped on with `tools/title-logo.py`, using the
letters in `font-atlas.png` (so the spelling is exact), and the result is
converted to a C header by `tools/title-art.py`:

    tools/title-logo.py sms     art/title/sms.png     build/title-sms.png
    tools/title-art.py  sms     build/title-sms.png   src/sms/title.h
    tools/title-logo.py genesis art/title/genesis.png build/title-genesis.png
    tools/title-art.py  genesis build/title-genesis.png src/genesis/title.h

If a header is missing, the port's build falls back to its plain text title
(`-DUR_SMS_TITLE` / `-DUR_GENESIS_TITLE` are set only when the header exists).

| File | Screen | PixelLab job | How |
|---|---|---|---|
| `sms.png` | SMS 256x192 | `ba9b1959-13ee-44ce-aee8-d2f044f8dac2` | `create_image_pro`, palette = the 64 SMS colours, max 16; `genesis.png` as the composition reference. 11 colours, 331 tiles before the logo. |
| `genesis.png` | Genesis 320x224 | `18710753-5fae-4892-8cab-3d1ec8964696` | `create_image_pixen`. 29 colours, split over PAL2/PAL3/PAL1; 788 tiles before the logo, 860 with it. |
| `font-atlas.png` | logo letters | `080b20b1-0f41-4f6c-9431-91785085e2cf` | `create_font`, 16px Bold slab-serif ("Ur Royal Gold"); black glyphs, coloured by title-logo.py. |

With the logo the SMS picture is 13 colours and 407 tiles, leaving 41 tiles for
the menu text; the SMS ROM has well under 1 KB free.

The SMS picture is not used on the Game Gear: its 160x144 window would crop it.
