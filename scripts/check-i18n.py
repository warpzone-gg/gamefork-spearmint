#!/usr/bin/env python3
# Check our own UI text catalogs (patch-data/i18n/<lang>.ftl, Project Fluent):
# every key the code uses (WZ_T("key", "English") in q3_ui, T("key", "English") in the engine)
# is in all six languages, en.ftl matches the English in the code, and every translation
# has the same printf conversions as the English (the game falls back to English otherwise).
#   python3 -I scripts/check-i18n.py
import glob, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANGS = ["en", "de", "fr", "es", "zh-Hans", "ru"]

def code_keys():
    keys = {}
    files = glob.glob(os.path.join(ROOT, "mint-arena/code/q3_ui/ui_wz*.c")) + [os.path.join(ROOT, "mint-arena/code/q3_ui/ui_menu.c"), os.path.join(ROOT, "mint-arena/code/q3_ui/ui_startserver.c")] + [os.path.join(ROOT, "code/qcommon/net_warpzone.c"), os.path.join(ROOT, "mint-arena/code/cgame/cg_main.c")]
    for f in files:
        s = open(f, encoding="utf-8").read()
        pairs = re.findall(r'\bWZ_T\(\s*"([^"]+)",\s*"((?:[^"\\]|\\.)*)"\s*\)', s)
        pairs += re.findall(r'\bT\(\s*"(q3-[^"]+)",\s*"((?:[^"\\]|\\.)*)"\s*\)', s)
        for k, v in pairs:
            keys[k] = v.encode().decode("unicode_escape")
    return keys

def read_ftl(path):
    msgs, key, lines = {}, None, []
    def flush():
        if key is not None:
            v = "\n".join(l.strip() for l in lines if l.strip() != "" or True).strip("\n")
            v = re.sub(r'\{"([^"]*)"\}', lambda m: m.group(1), v)
            msgs[key] = v
    for raw in open(path, encoding="utf-8").read().split("\n"):
        if raw.startswith("#") or (not raw.strip() and key is None):
            continue
        m = re.match(r"^([a-zA-Z][\w-]*)\s*=\s?(.*)$", raw)
        if m:
            flush()
            key, lines = m.group(1), ([m.group(2)] if m.group(2) else [])
        elif raw.startswith(" ") and key is not None:
            lines.append(raw)
        elif not raw.strip():
            flush()
            key, lines = None, []
    flush()
    return msgs

def convs(s):
    return re.findall(r"%[-+ #0-9.]*([a-zA-Z%])", s)

def main():
    keys = code_keys()
    bad = 0
    for lang in LANGS:
        path = os.path.join(ROOT, "patch-data/i18n", lang + ".ftl")
        if not os.path.exists(path):
            print("missing", path); bad += 1; continue
        msgs = read_ftl(path)
        for k, eng in sorted(keys.items()):
            if k not in msgs:
                print(f"{lang}: missing {k}"); bad += 1; continue
            if lang == "en" and msgs[k] != eng:
                print(f"en: {k} differs from the code: {msgs[k]!r} vs {eng!r}"); bad += 1
            if convs(msgs[k]) != convs(eng):
                print(f"{lang}: {k} conversions {convs(msgs[k])} != {convs(eng)}"); bad += 1
        for k in msgs:
            if k not in keys:
                print(f"{lang}: unused {k}")
    print(f"{len(keys)} keys, {len(LANGS)} languages, {bad} problems")
    return 1 if bad else 0

if __name__ == "__main__":
    sys.exit(main())
