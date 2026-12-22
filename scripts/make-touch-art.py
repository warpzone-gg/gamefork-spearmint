#!/usr/bin/env python3
# Draw the on-screen touch controls (Android) drawn by the engine (code/sdl/sdl_input.c IN_TouchDraw).
#   python3 -I scripts/make-touch-art.py
# Output: patch-data/{baseoa,baseq3}/gfx/wz/touch_*.png (committed; our own art, GPLv3+ like the code).
# White on a dark translucent disc; the engine fades them with in_touchAlpha.
import os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = os.path.join(ROOT, "patch-data/fonts/LiberationSans-Bold.ttf")
S = 128
K = 4
W = (255, 255, 255, 255)

def canvas():
    im = Image.new("RGBA", (S * K, S * K), (0, 0, 0, 0))
    return im, ImageDraw.Draw(im)

def finish(im):
    return im.resize((S, S), Image.LANCZOS)

def disc(d, fill=(0, 0, 0, 110), ring=W, width=5):
    m = 3 * K
    d.ellipse((m, m, S * K - m, S * K - m), fill=fill, outline=ring, width=width * K)

def text(d, s, size, cy=None, font=None):
    f = ImageFont.truetype(font or FONT, size * K)
    l, t, r, b = d.textbbox((0, 0), s, font=f)
    while r - l > S * K * 0.68 and size > 12:   # long words in other languages: smaller
        size -= 1
        f = ImageFont.truetype(font or FONT, size * K)
        l, t, r, b = d.textbbox((0, 0), s, font=f)
    x = (S * K - (r - l)) / 2 - l
    y = (S * K - (b - t)) / 2 - t if cy is None else cy * K - (b - t) / 2 - t
    d.text((x, y), s, font=f, fill=W)

def label(s, size=30, font=None):
    im, d = canvas()
    disc(d)
    text(d, s, size, font=font)
    return finish(im)

def ring():          # stick base
    im, d = canvas()
    disc(d, fill=(0, 0, 0, 70), width=4)
    c = S * K // 2
    for a in range(4):   # four small arrows
        p = 18 * K
        q = 9 * K
        pts = {0: [(c, p), (c - q, p + q), (c + q, p + q)],
               1: [(c, S * K - p), (c - q, S * K - p - q), (c + q, S * K - p - q)],
               2: [(p, c), (p + q, c - q), (p + q, c + q)],
               3: [(S * K - p, c), (S * K - p - q, c - q), (S * K - p - q, c + q)]}[a]
        d.polygon(pts, fill=(255, 255, 255, 200))
    return finish(im)

def knob():
    im, d = canvas()
    m = 3 * K
    d.ellipse((m, m, S * K - m, S * K - m), fill=(255, 255, 255, 150), outline=W, width=4 * K)
    return finish(im)

def crosshair():     # fire
    im, d = canvas()
    disc(d, fill=(150, 20, 20, 130))
    c = S * K // 2
    r = 30 * K
    d.ellipse((c - r, c - r, c + r, c + r), outline=W, width=6 * K)
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        d.line((c + dx * 16 * K, c + dy * 16 * K, c + dx * 44 * K, c + dy * 44 * K), fill=W, width=6 * K)
    return finish(im)

def arrow(up):       # jump / crouch
    im, d = canvas()
    disc(d)
    c = S * K // 2
    s = 1 if up else -1
    d.polygon([(c, c - s * 34 * K), (c - 30 * K, c + s * 2 * K), (c + 30 * K, c + s * 2 * K)], fill=W)
    d.rectangle((c - 12 * K, min(c, c + s * 30 * K), c + 12 * K, max(c, c + s * 30 * K)), fill=W)
    return finish(im)

def menu():
    im, d = canvas()
    disc(d)
    w = S * K // 2.6
    x0 = (S * K - w) / 2
    for i in (-1, 0, 1):
        y = S * K // 2 + i * 18 * K
        d.rounded_rectangle((x0, y - 4 * K, x0 + w, y + 4 * K), radius=4 * K, fill=W)
    return finish(im)

art = {
    "touch_ring": ring(),
    "touch_knob": knob(),
    "touch_fire": crosshair(),
    "touch_jump": arrow(True),
    "touch_crouch": arrow(False),
    "touch_zoom": label("ZOOM", 26),
    "touch_next": label("WPN+", 26),
    "touch_prev": label("WPN-", 26),
    "touch_use": label("USE", 30),
    "touch_menu": menu(),
    "touch_scores": label("TAB", 30),
}

for game in ("baseoa", "baseq3"):
    out = os.path.join(ROOT, "patch-data", game, "gfx", "wz")
    os.makedirs(out, exist_ok=True)
    for name, im in art.items():
        im.save(os.path.join(out, name + ".png"), optimize=True)
# the labelled buttons in the other languages: gfx/wz/<lang>/touch_*.png (the engine takes them
# for wz_lang, else the English ones)
INTL = os.path.join(ROOT, "patch-data/fonts/wzintl.otf")
LABELS = {
    "de": {"zoom": "ZOOM", "next": "WAF+", "prev": "WAF-", "use": "BENUTZ.", "scores": "PUNKTE"},
    "fr": {"zoom": "ZOOM", "next": "ARME+", "prev": "ARME-", "use": "UTIL.", "scores": "SCORES"},
    "es": {"zoom": "ZOOM", "next": "ARMA+", "prev": "ARMA-", "use": "USAR", "scores": "PUNTOS"},
    "ru": {"zoom": "ЗУМ", "next": "ОРУЖ+", "prev": "ОРУЖ-", "use": "ИСП.", "scores": "СЧЁТ"},
    "zh-Hans": {"zoom": "缩放", "next": "武器+", "prev": "武器-", "use": "使用", "scores": "比分"},
}
n = 0
for lang, labels in LABELS.items():
    font = INTL if lang == "zh-Hans" else None
    for game in ("baseoa", "baseq3"):
        out = os.path.join(ROOT, "patch-data", game, "gfx", "wz", lang)
        os.makedirs(out, exist_ok=True)
        for name, s in labels.items():
            label(s, 30 if name in ("use", "scores") else 26, font).save(os.path.join(out, "touch_" + name + ".png"), optimize=True)
            n += 1
print("wrote", len(art), "touch images and", n, "translated ones")
