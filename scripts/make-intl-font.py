#!/usr/bin/env python3
# Make patch-data/fonts/wzintl.otf: the fallback font the game draws non-ASCII text with
# (Cyrillic, Chinese, accented letters; cgame cg_text.c Text_GetGlyph, renderer "font#page").
# A subset of Noto Sans SC Bold (SIL Open Font License 1.1, patch-data/fonts/wzintl-LICENSE.txt):
# Latin-1 + Latin Extended-A, Cyrillic, punctuation, CJK symbols, full-width forms, the 3755
# common hanzi of GB2312 level 1 and every character of our catalogs (patch-data/i18n/*.ftl).
#   PYTHONPATH=.state/py python3 scripts/make-intl-font.py   (fontTools wheel unpacked in .state/py,
#   the source font in .state/dl/noto/NotoSansSC-Bold.otf from github.com/notofonts/noto-cjk)
import glob, os
from fontTools import subset
from fontTools.ttLib import TTFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, ".state/dl/noto/NotoSansSC-Bold.otf")
OUT = os.path.join(ROOT, "patch-data/fonts/wzintl.otf")

cps = set(range(0x20, 0x7F)) | set(range(0xA0, 0x180)) | set(range(0x400, 0x460)) | {0x490, 0x491}
cps |= set(range(0x2010, 0x2028)) | set(range(0x2030, 0x203B)) | {0x20AC, 0x2122, 0x2190, 0x2191, 0x2192, 0x2193, 0x2605, 0x2606}
cps |= set(range(0x3000, 0x3040)) | set(range(0xFF01, 0xFF5F))
for hi in range(0xB0, 0xD8):          # GB2312 level 1: rows 16-55
    for lo in range(0xA1, 0xFF):
        try:
            cps.add(ord(bytes([hi, lo]).decode("gb2312")))
        except UnicodeDecodeError:
            pass
for f in glob.glob(os.path.join(ROOT, "patch-data/i18n/*.ftl")):
    cps |= {ord(c) for c in open(f, encoding="utf-8").read() if ord(c) >= 0x20}

font = TTFont(SRC)
have = set(font.getBestCmap())
opts = subset.Options()
opts.layout_features = []
opts.name_IDs = ["*"]
opts.notdef_outline = True
opts.hinting = True
s = subset.Subsetter(opts)
s.populate(unicodes=sorted(cps & have))
s.subset(font)
font.save(OUT)
print(OUT, len(cps & have), "characters,", os.path.getsize(OUT) // 1024, "KB")
