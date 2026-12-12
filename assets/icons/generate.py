#!/usr/bin/env python3
"""Generate the TaskManagerOG application icon set from one master design.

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


GOLD_TOP = (246, 216, 124)
GOLD_BOTTOM = (199, 150, 44)
GOLD_EDGE = (138, 100, 20)
GOLD_LINE = (122, 92, 20)
PINK = (240, 107, 168)
CREAM = (243, 234, 210)


def build_gold_master() -> Image.Image:
    """Gold instrument tile (owner's SSD-cloner reference style, redrawn):
    tilted gold body with corner screws, black gauge face with a pink ring
    and tick marks, and a gold download arrow at the center over a tray.
    Transparent background. Original drawing, no reference pixels used."""
    import math

    base = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    # --- tilted gold tile on an oversize layer, then center-crop ---
    big = 1400
    tile = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    td = ImageDraw.Draw(tile)
    inset = (big - 980) // 2
    td.rounded_rectangle([inset, inset + 26, inset + 980, inset + 980 + 26],
                         radius=210, fill=GOLD_EDGE + (255,))
    grad = vertical_gradient(980, GOLD_TOP, GOLD_BOTTOM).convert("RGBA")
    grad.putalpha(rounded_mask(980, 210))
    tile.alpha_composite(grad, (inset, inset))
    td = ImageDraw.Draw(tile)
    for sx, sy, ang in ((inset + 84, inset + 84, 25), (inset + 896, inset + 84, -30),
                        (inset + 84, inset + 896, 60), (inset + 896, inset + 896, 10)):
        td.ellipse([sx - 30, sy - 30, sx + 30, sy + 30],
                   fill=(176, 134, 32, 255), outline=GOLD_LINE + (255,), width=6)
        dx = math.cos(math.radians(ang)) * 19
        dy = math.sin(math.radians(ang)) * 19
        td.line([sx - dx, sy - dy, sx + dx, sy + dy], fill=GOLD_LINE + (255,), width=9)
    td.ellipse([inset + 688, inset + 856, inset + 722, inset + 890],
               fill=CREAM + (255,), outline=GOLD_LINE + (255,), width=5)
    td.ellipse([inset + 740, inset + 856, inset + 774, inset + 890],
               fill=PINK + (255,), outline=GOLD_LINE + (255,), width=5)
    tile = tile.rotate(-12, resample=Image.BICUBIC, center=(big / 2, big / 2))
    off = (big - SIZE) // 2
    base.alpha_composite(tile.crop((off, off, off + SIZE, off + SIZE)))

    cx = cy = SIZE // 2
    r = 302
    # --- black gauge face with a soft top-left light ---
    face = vertical_gradient(SIZE, (42, 43, 49), (15, 16, 19)).convert("RGBA")
    fmask = Image.new("L", (SIZE, SIZE), 0)
    ImageDraw.Draw(fmask).ellipse([cx - r, cy - r, cx + r, cy + r], fill=255)
    face.putalpha(fmask)
    base.alpha_composite(face)
    draw = ImageDraw.Draw(base)
    draw.ellipse([cx - r + 4, cy - r + 4, cx + r - 4, cy + r - 4],
                 outline=PINK + (255,), width=24)
    # --- tick marks inside the ring ---
    for i in range(60):
        a = math.radians(i * 6)
        major = i % 5 == 0
        r_out = r - 26
        r_in = r - 56 if major else r - 45
        draw.line([cx + math.cos(a) * r_in, cy + math.sin(a) * r_in,
                   cx + math.cos(a) * r_out, cy + math.sin(a) * r_out],
                  fill=CREAM + (255,), width=12 if major else 7)
    # --- pink hand toward eight o'clock ---
    hx, hy = cx - 168, cy + 98
    draw.line([cx, cy, hx, hy], fill=PINK + (255,), width=17)
    draw.ellipse([hx - 14, hy - 14, hx + 14, hy + 14], fill=PINK + (255,))
    # --- gold download arrow, gradient-filled and outlined ---
    arrow_grad = vertical_gradient(SIZE, (248, 222, 139), (224, 170, 46)).convert("RGBA")
    amask = Image.new("L", (SIZE, SIZE), 0)
    am = ImageDraw.Draw(amask)
    am.rounded_rectangle([cx - 31, cy - 118, cx + 31, cy + 96], radius=28, fill=255)
    am.polygon([(cx - 84, cy + 72), (cx + 84, cy + 72), (cx, cy + 184)], fill=255)
    arrow_grad.putalpha(amask)
    base.alpha_composite(arrow_grad)
    draw = ImageDraw.Draw(base)
    draw.rounded_rectangle([cx - 31, cy - 118, cx + 31, cy + 96], radius=28,
                           outline=(150, 110, 24, 255), width=9)
    draw.line([(cx - 84, cy + 72), (cx, cy + 184), (cx + 84, cy + 72)],
              fill=(150, 110, 24, 255), width=9)
    # --- tray the arrow points into ---
    draw.rounded_rectangle([cx - 118, cy + 198, cx + 118, cy + 226], radius=14,
                           fill=CREAM + (255,))
    # --- hub ---
    draw.ellipse([cx - 54, cy - 54, cx + 54, cy + 54],
                 outline=(240, 200, 90, 255), width=10)
    draw.ellipse([cx - 44, cy - 44, cx + 44, cy + 44],
                 fill=(43, 34, 22, 255), outline=PINK + (255,), width=12)
    return base


def build_gold_svg() -> str:
    """Scalable twin of build_gold_master (Linux scalable icon)."""
    import math

    ticks = []
    for i in range(60):
        a = math.radians(i * 6)
        major = i % 5 == 0
        r_out, r_in = 276, 246 if major else 257
        x1, y1 = 512 + math.cos(a) * r_in, 512 + math.sin(a) * r_in
        x2, y2 = 512 + math.cos(a) * r_out, 512 + math.sin(a) * r_out
        ticks.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" '
                     f'stroke="#F3EAD2" stroke-width="{12 if major else 7}" stroke-linecap="round"/>')
    screws = []
    for sx, sy, ang in ((186, 186, 25), (838, 186, -30), (186, 838, 60), (838, 838, 10)):
        dx = math.cos(math.radians(ang)) * 19
        dy = math.sin(math.radians(ang)) * 19
        screws.append(f'<circle cx="{sx}" cy="{sy}" r="30" fill="#B08620" stroke="#7A5C14" stroke-width="6"/>'
                      f'<line x1="{sx - dx:.1f}" y1="{sy - dy:.1f}" x2="{sx + dx:.1f}" y2="{sy + dy:.1f}" stroke="#7A5C14" stroke-width="9" stroke-linecap="round"/>')
    return f'''<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024">
  <defs>
    <linearGradient id="gold" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#F6D87C"/><stop offset="1" stop-color="#C7962C"/>
    </linearGradient>
    <radialGradient id="face" cx="0.38" cy="0.32" r="0.95">
      <stop offset="0" stop-color="#2C2D33"/><stop offset="1" stop-color="#101114"/>
    </radialGradient>
    <linearGradient id="arrow" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#F8DE8B"/><stop offset="1" stop-color="#E0AA2E"/>
    </linearGradient>
  </defs>
  <g transform="rotate(-12 512 512)">
    <rect x="102" y="128" width="820" height="820" rx="210" fill="#8A6414"/>
    <rect x="102" y="102" width="820" height="820" rx="210" fill="url(#gold)" stroke="#7A5C14" stroke-width="6"/>
    {''.join(screws)}
    <circle cx="790" cy="873" r="17" fill="#F3EAD2" stroke="#7A5C14" stroke-width="5"/>
    <circle cx="842" cy="873" r="17" fill="#F06BA8" stroke="#7A5C14" stroke-width="5"/>
  </g>
  <circle cx="512" cy="512" r="302" fill="url(#face)"/>
  <circle cx="512" cy="512" r="298" fill="none" stroke="#F06BA8" stroke-width="24"/>
  {''.join(ticks)}
  <line x1="512" y1="512" x2="344" y2="610" stroke="#F06BA8" stroke-width="17" stroke-linecap="round"/>
  <circle cx="344" cy="610" r="14" fill="#F06BA8"/>
  <path d="M481 394 H543 V584 H593 L512 696 L431 584 H481 Z" fill="url(#arrow)" stroke="#966E18" stroke-width="9" stroke-linejoin="round"/>
  <rect x="394" y="710" width="236" height="28" rx="14" fill="#F3EAD2"/>
  <circle cx="512" cy="512" r="54" fill="none" stroke="#F0C85A" stroke-width="10"/>
  <circle cx="512" cy="512" r="44" fill="#2B2216" stroke="#F06BA8" stroke-width="12"/>
</svg>
'''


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
    parser.add_argument("--palette", default="gold", choices=["gold", *PALETTES])
    parser.add_argument("--sheet-out", default=None)
    args = parser.parse_args()

    root = Path(__file__).resolve().parent
    if args.palette == "gold":
        master = build_gold_master()
        master.save(root / "logo-master-gold.png")
        (root / "logo.svg").write_text(build_gold_svg(), encoding="utf-8")
        hicolor = root / "hicolor"
        hicolor.mkdir(exist_ok=True)
        for size in (16, 22, 24, 32, 48, 64, 128, 256, 512):
            master.resize((size, size), Image.LANCZOS).save(hicolor / f"{size}.png")

        windows = root / "windows"
        windows.mkdir(exist_ok=True)
        master.save(windows / "app.ico",
                    sizes=[(16, 16), (24, 24), (32, 32), (48, 48),
                           (64, 64), (128, 128), (256, 256)])
    else:
        master = build_master(args.palette)
        master.save(root / f"logo-master-{args.palette}.png")
        print("alt palette: master only, product assets stay gold")

    sheet_path = Path(args.sheet_out) if args.sheet_out else root / "sheet.png"
    contact_sheet(master).save(sheet_path)
    print(f"wrote {sheet_path}")


if __name__ == "__main__":
    main()
