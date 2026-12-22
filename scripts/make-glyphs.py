#!/usr/bin/env python3
# Draw the controller button glyphs (Xbox layout) used by the menus.
#   python3 -I scripts/make-glyphs.py
# Output: patch-data/{baseoa,baseq3}/gfx/wz/pad_*.png (committed; our own art, GPLv3+ like the code).
import os, sys
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(ROOT, "patch-data/fonts/LiberationSans-Bold.ttf")
S = 64   # drawn at 4x and scaled down for smooth edges
K = 4

def canvas():
    im = Image.new("RGBA", (S * K, S * K), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)

def finish(im):
    return im.resize((S, S), Image.LANCZOS)

def text(d, s, size, fill, cy=None):
    f = ImageFont.truetype(FONT, size * K)
    l, t, r, b = d.textbbox((0, 0), s, font=f)
    x = (S * K - (r - l)) / 2 - l
    y = (S * K - (b - t)) / 2 - t if cy is None else cy * K - (b - t) / 2 - t
    d.text((x, y), s, font=f, fill=fill)

def face(letter, col):
    im, d = canvas()
    m = 3 * K
    d.ellipse((m, m, S * K - m, S * K - m), fill=(20, 20, 20, 255))
    m2 = 7 * K
    d.ellipse((m2, m2, S * K - m2, S * K - m2), fill=col)
    text(d, letter, 34, (255, 255, 255, 255))
    return finish(im)

def roundbtn(draw_inner):
    im, d = canvas()
    m = 3 * K
    d.ellipse((m, m, S * K - m, S * K - m), fill=(20, 20, 20, 255))
    m2 = 7 * K
    d.ellipse((m2, m2, S * K - m2, S * K - m2), fill=(90, 90, 90, 255))
    draw_inner(d)
    return finish(im)

def menu_inner(d):   # START: three lines
    w = (S * K) // 3
    x0 = (S * K - w) // 2
    for i in (-1, 0, 1):
        y = S * K // 2 + i * 9 * K
        d.rounded_rectangle((x0, y - 2 * K, x0 + w, y + 2 * K), radius=2 * K, fill=(255, 255, 255, 255))

def view_inner(d):   # BACK: two overlapping windows
    a = 14 * K
    c = S * K // 2
    d.rectangle((c - a // 2 - 5 * K, c - a // 2 - 5 * K, c + a // 2 - 5 * K, c + a // 2 - 5 * K), outline=(255, 255, 255, 255), width=3 * K)
    d.rectangle((c - a // 2 + 4 * K, c - a // 2 + 4 * K, c + a // 2 + 4 * K, c + a // 2 + 4 * K), fill=(255, 255, 255, 255))

def shoulder(label):
    im, d = canvas()
    d.rounded_rectangle((2 * K, 14 * K, S * K - 2 * K, S * K - 14 * K), radius=12 * K, fill=(20, 20, 20, 255))
    d.rounded_rectangle((5 * K, 17 * K, S * K - 5 * K, S * K - 17 * K), radius=9 * K, fill=(90, 90, 90, 255))
    text(d, label, 22, (255, 255, 255, 255))
    return finish(im)

def trigger(label):
    im, d = canvas()
    d.rounded_rectangle((10 * K, 4 * K, S * K - 10 * K, S * K - 4 * K), radius=14 * K, fill=(20, 20, 20, 255))
    d.rounded_rectangle((13 * K, 7 * K, S * K - 13 * K, S * K - 7 * K), radius=11 * K, fill=(90, 90, 90, 255))
    text(d, label, 22, (255, 255, 255, 255))
    return finish(im)

def dpad(hl):
    im, d = canvas()
    c = S * K // 2
    a, b = 28 * K, 10 * K
    d.rounded_rectangle((c - b - 2 * K, c - a - 2 * K, c + b + 2 * K, c + a + 2 * K), radius=4 * K, fill=(20, 20, 20, 255))
    d.rounded_rectangle((c - a - 2 * K, c - b - 2 * K, c + a + 2 * K, c + b + 2 * K), radius=4 * K, fill=(20, 20, 20, 255))
    g, w = (110, 110, 110, 255), (255, 255, 255, 255)
    d.rectangle((c - b, c - a, c + b, c + a), fill=g)
    d.rectangle((c - a, c - b, c + a, c + b), fill=g)
    if "u" in hl: d.rectangle((c - b, c - a, c + b, c - b), fill=w)
    if "d" in hl: d.rectangle((c - b, c + b, c + b, c + a), fill=w)
    if "l" in hl: d.rectangle((c - a, c - b, c - b, c + b), fill=w)
    if "r" in hl: d.rectangle((c + b, c - b, c + a, c + b), fill=w)
    return finish(im)

def stick(label):
    im, d = canvas()
    m = 3 * K
    d.ellipse((m, m, S * K - m, S * K - m), fill=(20, 20, 20, 255))
    m2 = 8 * K
    d.ellipse((m2, m2, S * K - m2, S * K - m2), outline=(200, 200, 200, 255), width=3 * K, fill=(60, 60, 60, 255))
    text(d, label, 24, (255, 255, 255, 255))
    return finish(im)

glyphs = {
    "pad_a": face("A", (16, 160, 40, 255)),
    "pad_b": face("B", (210, 30, 30, 255)),
    "pad_x": face("X", (20, 90, 220, 255)),
    "pad_y": face("Y", (230, 175, 0, 255)),
    "pad_start": roundbtn(menu_inner),
    "pad_back": roundbtn(view_inner),
    "pad_lb": shoulder("LB"),
    "pad_rb": shoulder("RB"),
    "pad_lt": trigger("LT"),
    "pad_rt": trigger("RT"),
    "pad_ls": stick("L"),
    "pad_rs": stick("R"),
    "pad_dpad": dpad(""),
    "pad_dpad_ud": dpad("ud"),
    "pad_dpad_lr": dpad("lr"),
}

for game in ("baseoa", "baseq3"):
    out = os.path.join(ROOT, "patch-data", game, "gfx", "wz")
    os.makedirs(out, exist_ok=True)
    for name, im in glyphs.items():
        im.save(os.path.join(out, name + ".png"), optimize=True)
print("wrote", len(glyphs), "glyphs")
