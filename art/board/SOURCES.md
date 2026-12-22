# Board art sources

- `sandstone-raw.png`: PixelLab `create_image_pro`, job
  `40a21d30-716d-43ca-813f-572349bcef6d`, candidate 41 of 64 (32×32, restricted
  to SMS colours, max 5). Prompt: a seamless top-down sandstone paving floor of
  staggered blocks with thin mortar joints.
- `sandstone.png`: the same with PixelLab's 1-pixel dark frame removed so it
  tiles: the outer columns copy their neighbours, the top row copies row 1 and
  the bottom row becomes a mortar course (the courses fall every 4 rows).

Regenerate the headers:

    python3 -I tools/sand-art.py art/board/sandstone.png src/sms/sand.h
    python3 -I tools/sand-art.py art/board/sandstone.png src/genesis/sand.h
