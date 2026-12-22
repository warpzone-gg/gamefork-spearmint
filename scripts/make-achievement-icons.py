#!/usr/bin/env python3
# Our own achievement icons (packaging/warpzone/achievements/<id>.png, 256x256): a badge in the
# achievement's colour with a simple symbol, drawn here with Pillow. `wz publish --descriptor`
# uploads them next to the descriptor's [[achievements]].
#   python3 -I scripts/make-achievement-icons.py
import math, os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "packaging/warpzone/achievements")
FONT = os.path.join(ROOT, "patch-data/fonts/LiberationSans-Bold.ttf")
S = 256

# id: (colour, symbol); symbols are text or a shape name
ICONS = {
    "first-blood": ("#b3261e", "1"),
    "humiliation": ("#6d4c41", "fist"),
    "impressive": ("#1565c0", "rail"),
    "excellent": ("#2e7d32", "x2"),
    "telefrag": ("#6a1b9a", "tele"),
    "rampage": ("#e65100", "x5"),
    "champion": ("#c9a227", "crown"),
    "flawless": ("#90a4ae", "star"),
    "flag-runner": ("#c62828", "flag"),
    "nightmare": ("#263238", "skull"),
    "full-couch": ("#00838f", "4+"),
    "twelve": ("#ad1457", "12"),
    "out-there": ("#283593", "globe"),
}

def badge(colour, symbol):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    c = Image.new("RGB", (1, 1), colour).getpixel((0, 0))
    dark = tuple(int(v * 0.45) for v in c)
    light = tuple(min(255, int(v * 1.35) + 30) for v in c)
    d.ellipse((8, 8, S - 8, S - 8), fill=dark)
    d.ellipse((20, 20, S - 20, S - 20), fill=c)
    d.arc((20, 20, S - 20, S - 20), 200, 340, fill=light, width=8)
    w = (255, 255, 255, 255)
    m = S // 2
    if symbol in ("1", "x2", "x5", "4+", "12"):
        text = symbol.replace("x", "×")
        size = 120 if len(text) < 2 else 96
        f = ImageFont.truetype(FONT, size)
        d.text((m, m + 4), text, font=f, fill=w, anchor="mm")
    elif symbol == "star":
        pts = []
        for i in range(10):
            r = 78 if i % 2 == 0 else 32
            a = -math.pi / 2 + i * math.pi / 5
            pts.append((m + r * math.cos(a), m + 6 + r * math.sin(a)))
        d.polygon(pts, fill=w)
    elif symbol == "crown":
        d.polygon([(60, 170), (60, 92), (96, 128), (128, 74), (160, 128), (196, 92), (196, 170)], fill=w)
        d.rectangle((60, 178, 196, 194), fill=w)
    elif symbol == "flag":
        d.rectangle((78, 60, 90, 200), fill=w)
        d.polygon([(90, 62), (190, 90), (90, 128)], fill=w)
    elif symbol == "skull":
        d.ellipse((70, 58, 186, 168), fill=w)
        d.rectangle((96, 150, 160, 196), fill=w)
        d.ellipse((92, 98, 122, 128), fill=c)
        d.ellipse((134, 98, 164, 128), fill=c)
        for x in (108, 128, 148):
            d.line((x, 170, x, 196), fill=c, width=6)
    elif symbol == "globe":
        d.ellipse((60, 60, 196, 196), outline=w, width=10)
        d.ellipse((100, 60, 156, 196), outline=w, width=8)
        d.line((60, 128, 196, 128), fill=w, width=8)
        d.line((72, 92, 184, 92), fill=w, width=6)
        d.line((72, 164, 184, 164), fill=w, width=6)
    elif symbol == "rail":
        d.line((52, 176, 204, 80), fill=w, width=14)
        for i in range(6):
            t = i / 5
            x, y = 52 + 152 * t, 176 - 96 * t
            d.ellipse((x - 14, y - 14, x + 14, y + 14), outline=w, width=5)
    elif symbol == "fist":
        d.rounded_rectangle((70, 84, 186, 176), radius=24, fill=w)
        for i in range(4):
            d.line((92 + i * 26, 84, 92 + i * 26, 128), fill=c, width=5)
        d.rounded_rectangle((96, 176, 160, 206), radius=8, fill=w)
    elif symbol == "tele":
        for r, wd in ((84, 8), (60, 8), (36, 8)):
            d.ellipse((m - r, m - r * 0.55, m + r, m + r * 0.55), outline=w, width=wd)
        d.line((m, 52, m, 204), fill=w, width=6)
    return img

os.makedirs(OUT, exist_ok=True)
for ident, (colour, symbol) in ICONS.items():
    badge(colour, symbol).save(os.path.join(OUT, ident + ".png"), optimize=True)
print(len(ICONS), "icons in", OUT)
