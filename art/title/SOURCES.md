# Title pictures

Both were made with PixelLab (pixellab.ai), "ziggurat of Ur at dusk". The
"THE ROYAL GAME OF / UR" logo is stamped on with `tools/title-logo.py`, using the
letters in `font-atlas.png` (so the spelling is exact), and the result is
converted to a C header by `tools/title-art.py`:

    tools/title-logo.py sms     art/title/sms.png     build/title-sms.png
    tools/title-art.py  sms     build/title-sms.png   src/sms/title.h
    tools/title-logo.py gg      art/title/gg.png      build/title-gg.png
    tools/title-art.py  gg      build/title-gg.png    src/sms/title_gg.h
    tools/title-logo.py genesis art/title/genesis.png build/title-genesis.png
    tools/title-art.py  genesis build/title-genesis.png src/genesis/title.h
    tools/title-logo.py pc      art/title/genesis.png build/title-pc.png
    tools/title-pc.py           build/title-pc.png    src/common/title_pc.h
    tools/c64-title.py          art/title/c64.png     src/c64/title_pic.h
    tools/tms-title.py          art/title/tms.png     src/adam/title_pic.h
    tools/gb-title.py           art/title/gb.png      src/gb/title_pic.h
    tools/nes-title.py          art/title/nes.png     src/nes/title_chr.s src/nes/title_pic.h
    tools/apple2-title.py       art/title/apple2.png  build/apple2/ur.pic   (run by make apple2)

If a header is missing, the port's build falls back to its plain text title
(`-DUR_SMS_TITLE` / `-DUR_GG_TITLE` / `-DUR_GENESIS_TITLE` are set only when
the header exists). DOS, the Atari ST family and the Amiga share
`src/common/title_pc.h` (`-DUR_PIC_TITLE`); without it they draw the old
procedural ziggurat.

The "pc" picture is `genesis.png` cropped to 320x200 (rows 14-213) with the
logo: 36 colours. `title_pc.h` holds it twice, row-RLE coded: all 36 colours
(DOS VGA and the TT at palette 128+, the Falcon as RGB565; ~15 KB) and a
16-colour version for the ST, STe and Amiga (~12 KB) that keeps the menu text
colours in their usual palette slots, so the text code is unchanged. Menu
text over the picture gets a dark outline.

| File | Screen | PixelLab job | How |
|---|---|---|---|
| `sms.png` | SMS 256x192 | `ba9b1959-13ee-44ce-aee8-d2f044f8dac2` | `create_image_pro`, palette = the 64 SMS colours, max 16; `genesis.png` as the composition reference. 11 colours, 331 tiles before the logo. |
| `genesis.png` | Genesis 320x224 | `18710753-5fae-4892-8cab-3d1ec8964696` | `create_image_pixen`. 29 colours, split over PAL2/PAL3/PAL1; 788 tiles before the logo, 860 with it. |
| `gg.png` | Game Gear 160x144 | `9c83d7a7-10b1-44cc-9bb7-27bf6fdd0308` | `create_image_pixen`. title-logo.py cuts it to 11 colours in 12-bit (GG) colour before stamping the logo (stacked "THE ROYAL / GAME OF" beside a 2x "UR"); 16 colours, 322 tiles. |
| `c64.png` | C64 160x100 (rows doubled to multicolour 160x200) | `2e5b0ee5-b331-450a-9504-4a11cebdff70`, candidate 2 of 4 | `create_image_pro`, palette = the 16 C64 (Pepto) colours; `genesis.png` as the composition reference. c64-title.py stamps the stacked logo and fits each 4x8 cell to background + 3 colours (~430 pixels remapped). |
| `tms.png` | Adam / ColecoVision 128x96 (doubled to 256x192 Graphics II) | `23b99a76-7230-4028-a454-37c7d99a03b2`, candidate 4 of 4 | `create_image_pro`, palette = the 15 TMS9918 colours; `genesis.png` as the composition reference. tms-title.py stamps the logo at full resolution and keeps the best 2 colours per 8x1 row (~900 pixels remapped). |
| `gb.png` | Game Boy / GBC 160x144 | `53b631d2-c526-4e14-a167-5e0f19a2e577`, candidate 2 of 4 | `create_image_pro`, max 12 colours, flat banded sky; `genesis.png` as the composition reference. gb-title.py cuts each tile to 4 colours, packs them into 8 CGB palettes ordered light-to-dark so the same tiles read as DMG greys (~3,100 pixels remapped), 225 tiles. |
| `nes.png` | NES 128x120 (doubled to 256x240) | `8c65dc6f-7143-42a2-b13b-641879921e7b`, candidate 2 of 4 | `create_image_pro`, palette = the NES 2C02 colours, max 10; `genesis.png` as the composition reference. nes-title.py fits a shared black backdrop + 4 palettes of 3 per 16x16 block (~2,600 pixels recoloured) and 256 tiles for CHR pattern table 1 (277 pixels merged). |
| `apple2.png` | Apple II 140x96 (rows doubled to 140x192 double-hi-res) | `172fefa9-83d1-4e12-815b-02b71f87f16a`, candidate 1 of 4 | `create_image_pro`, palette = the 15 Apple II colours, max 12; `genesis.png` as the composition reference. apple2-title.py stamps a three-line logo (the side-by-side one is 152 px wide) and writes the 16 KB DHGR page-2 image (AUX half, then MAIN). |
| `font-atlas.png` | logo letters | `080b20b1-0f41-4f6c-9431-91785085e2cf` | `create_font`, 16px Bold slab-serif ("Ur Royal Gold"); black glyphs, coloured by title-logo.py. |

With the logo the SMS picture is 13 colours and 407 tiles, leaving 41 tiles for
the menu letters. On SMS/GG the picture data sits in ROM bank 2 (title.asm /
title_gg.asm, written next to the header), so the ROMs are banked and padded to 64 KB.
