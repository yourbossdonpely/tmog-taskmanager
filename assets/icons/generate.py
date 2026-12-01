#!/usr/bin/env python3
"""Generate the Task Manager OG application icon set from one master design.

Own original artwork: a graphite instrument tile with ascending phosphor meter
bars and a peak-hold cap. No reference artwork, fonts, or pixels are used.

Outputs (repository paths unless --sheet-out is given for the review sheet):
  assets/icons/logo-master.png   1024x1024 raster master (squircle-safe)
  assets/icons/hicolor/<size>.png  16,22,24,32,48,64,128,256,512
  assets/icons/windows/app.ico     16..256 multi-size icon
  assets/icons/logo.svg            hand-authored separately, kept in sync

Usage:
  python assets/icons/generate.py [--palette green|blue] [--sheet-out PATH]
"""
from __future__ import annotations

import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

SIZE = 1024
RADIUS = 232
N_BARS = 5

PALETTES = {
    "green": {"bottom": (30, 122, 56), "top": (124, 242, 140), "glow": (70, 224, 106)},
    "blue": {"bottom": (38, 80, 190), "top": (143, 180, 255), "glow": (91, 140, 255)},
}


def rounded_mask(size: int, radius: int) -> Image.Image:
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, size - 1, size - 1], radius=radius, fill=255)
    return mask


def vertical_gradient(size: int, top: tuple, bottom: tuple) -> Image.Image:
    img = Image.new("RGB", (1, size))
    px = img.load()
    assert px is not None
    for y in range(size):
        t = y / max(size - 1, 1)
        px[0, y] = tuple(round(a + (b - a) * t) for a, b in zip(top, bottom))
    return img.resize((size, size))


def draw_tile(base: Image.Image) -> None:
    tile = vertical_gradient(SIZE, (43, 46, 52), (20, 22, 27)).convert("RGBA")
    tile.putalpha(rounded_mask(SIZE, RADIUS))
    base.alpha_composite(tile)
    draw = ImageDraw.Draw(base)
    # Border kept fully inside the silhouette.
    draw.rounded_rectangle([5, 5, SIZE - 6, SIZE - 6], radius=RADIUS - 5,
                           outline=(58, 59, 55, 255), width=9)
    # Top-light sheen fading down.
    sheen = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    spx = sheen.load()
    assert spx is not None
    for y in range(260):
        spx_alpha = round(30 * (1 - y / 260))
        for x in range(SIZE):
            spx[x, y] = (255, 255, 255, spx_alpha)
    sheen.putalpha(Image.composite(sheen.getchannel("A"), Image.new("L", (SIZE, SIZE), 0),
                                   rounded_mask(SIZE, RADIUS)))
    base.alpha_composite(sheen)


def draw_well(base: Image.Image) -> tuple[int, int, int, int]:
    well = (140, 250, 884, 820)
    draw = ImageDraw.Draw(base)
    draw.rounded_rectangle(well, radius=48, fill=(11, 13, 18, 255))
    draw.rounded_rectangle([well[0] + 3, well[1] + 3, well[2] - 3, well[3] - 3],
                           radius=45, outline=(0, 0, 0, 255), width=6)
    return well


def bar_gradient(width: int, height: int, bottom: tuple, top: tuple) -> Image.Image:
    img = Image.new("RGB", (1, height))
    px = img.load()
    assert px is not None
    for y in range(height):
        t = 1 - y / max(height - 1, 1)
        px[0, y] = tuple(round(a + (b - a) * t) for a, b in zip(top, bottom))
    bar = img.resize((width, height)).convert("RGBA")
    mask = Image.new("L", (width, height), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, width - 1, height - 1],
                                           radius=min(30, width // 2), fill=255)
    bar.putalpha(mask)
    return bar


def draw_bars(base: Image.Image, well: tuple[int, int, int, int], palette: dict) -> None:
    x0, y0, x1, y1 = well
    widths = 108
    gap = 40
    total = N_BARS * widths + (N_BARS - 1) * gap
    start_x = (SIZE - total) // 2
    baseline = y1 - 60
    heights = [150, 230, 310, 390, 470]

    glow_layer = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    glow_draw = ImageDraw.Draw(glow_layer)
    boxes = []
    for i, h in enumerate(heights):
        x = start_x + i * (widths + gap)
        box = [x, baseline - h, x + widths, baseline]
        boxes.append(box)
        glow_draw.rounded_rectangle(box, radius=30, fill=palette["glow"] + (255,))
    glow_layer = glow_layer.filter(ImageFilter.GaussianBlur(28))
    # Dim the blurred halo.
    alpha = glow_layer.getchannel("A").point(lambda v: round(v * 0.55))
    glow_layer.putalpha(alpha)
    base.alpha_composite(glow_layer)

    for i, (box, h) in enumerate(zip(boxes, heights)):
        bar = bar_gradient(widths, h, palette["bottom"], palette["top"])
        base.alpha_composite(bar, (box[0], box[1]))

    # Peak-hold cap on the tallest bar.
    cap_h = 64
    cap = Image.new("RGBA", (widths, cap_h), (232, 255, 233, 220))
    cap_mask = Image.new("L", (widths, cap_h), 0)
    ImageDraw.Draw(cap_mask).rounded_rectangle([0, 0, widths - 1, cap_h + 30],
                                               radius=30, fill=255)
    cap.putalpha(cap_mask)
    base.alpha_composite(cap, (boxes[-1][0], boxes[-1][1]))


def build_master(palette_name: str) -> Image.Image:
    base = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    draw_tile(base)
    well = draw_well(base)
    draw_bars(base, well, PALETTES[palette_name])
    return base


def contact_sheet(master: Image.Image) -> Image.Image:
    sheet = Image.new("RGB", (1180, 640), (24, 24, 24))
    sheet.paste(master.resize((560, 560), Image.LANCZOS), (40, 40), master.resize((560, 560), Image.LANCZOS))
    draw = ImageDraw.Draw(sheet)
    y = 60
    for size in (64, 32, 16):
        small = master.resize((size, size), Image.LANCZOS)
        sheet.paste(small, (700, y), small)
        draw.text((700 + size + 24, y + size // 2 - 8), f"{size}px native", fill=(200, 200, 200))
        y += max(size, 40) + 48
    zoom = master.resize((16, 16), Image.LANCZOS).resize((192, 192), Image.NEAREST)
    sheet.paste(zoom, (940, 380))
    draw.text((940, 580), "16px at 12x", fill=(200, 200, 200))
    return sheet


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--palette", default="green", choices=list(PALETTES))
    parser.add_argument("--sheet-out", default=None)
    args = parser.parse_args()

    root = Path(__file__).resolve().parent
    master = build_master(args.palette)
    master.save(root / f"logo-master-{args.palette}.png")

    if args.palette != "green":
        print("alt palette: master only, product assets stay green")
    else:
        hicolor = root / "hicolor"
        hicolor.mkdir(exist_ok=True)
        for size in (16, 22, 24, 32, 48, 64, 128, 256, 512):
            master.resize((size, size), Image.LANCZOS).save(hicolor / f"{size}.png")

        windows = root / "windows"
        windows.mkdir(exist_ok=True)
        master.save(windows / "app.ico",
                    sizes=[(16, 16), (24, 24), (32, 32), (48, 48),
                           (64, 64), (128, 128), (256, 256)])

    sheet_path = Path(args.sheet_out) if args.sheet_out else root / "sheet.png"
    contact_sheet(master).save(sheet_path)
    print(f"wrote {sheet_path}")


if __name__ == "__main__":
    main()
