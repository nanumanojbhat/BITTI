#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Two version numbers: the code (engine/brand.h) and the newest PUBLISHED release, which every download link and install command must name.
bump_version.py --check: all files agree. bump_version.py 2.1.4: new number for the code. bump_version.py --published windows 2.1.4 (or android): run it once that file is public."""
import os, re, sys
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
V = r"(\d+\.\d+\.\d+)"
def code(v): return "".join(v.split("."))
def peer(v): return "%s%s%s0" % tuple(v.split("."))
# file, pattern with one group, what the group must be, how many hits at least
RULES = [
    ("engine/brand.h", r'APP_VERSION_A\s+"' + V, str, 1), ("engine/brand.h", r'APP_VERSION_W\s+L"' + V, str, 1), ("engine/brand.h", r'APP_PEERID\s+"-BZ(\d{4})-"', peer, 1),
    ("windows/app.rc", r'VALUE "(?:File|Product)Version",\s+"' + V, str, 2), ("windows/app.rc", r"(?:FILE|PRODUCT)VERSION\s+(\d+,\d+,\d+)", lambda v: v.replace(".", ","), 2),
    ("android/app/AndroidManifest.xml", r'versionName="' + V, str, 1), ("android/app/AndroidManifest.xml", r'versionCode="(\d+)"', code, 1),
    ("android/app/build.sh", r"--version-name " + V, str, 1), ("android/app/build.sh", r"--version-code (\d+)", code, 1),
    ("PRIVACY.md", r"in version " + V, str, 1), ("README.md", r'BITTI\.exe" ' + V, str, 1), ("docs/SIGNING.md", r"VERSION=" + V, str, 1),
]
# what people can download today, per platform; the first rule of each says which version that is
PUBLISHED = {
    "windows": [("docs/index.html", r'id="vwin">' + V, str, 1), ("docs/INSTALL.md", r"releases/download/v" + V + "'", str, 1)]
        + [(f, r"BITTI-Setup-" + V, str, 1) for f in ("README.md", "docs/index.html", "docs/INSTALL.md", "docs/SIGNING.md")] + [(f, r"releases/download/v" + V + "/BITTI-Setup", str, 1) for f in ("README.md", "docs/index.html", "docs/INSTALL.md")],
    "android": [("docs/index.html", r'id="vapk">' + V, str, 1)]
        + [(f, r"BITTI-" + V, str, 1) for f in ("docs/index.html", "docs/INSTALL.md", "docs/SIGNING.md")] + [(f, r"releases/download/v" + V + r"/BITTI-\d", str, 1) for f in ("docs/index.html", "docs/INSTALL.md")],
}
def main():
    a = sys.argv[1:]; pub = a[:1] == ["--published"]
    if a == ["--check"]: bad = run(RULES, None) + sum((run(r, None) for r in PUBLISHED.values()), [])
    elif pub and len(a) == 3 and a[1] in PUBLISHED and re.fullmatch(V, a[2]): bad = run(PUBLISHED[a[1]], a[2])
    elif len(a) == 1 and re.fullmatch(V, a[0]): bad = run(RULES, a[0])
    else: sys.exit(__doc__)
    now = lambda r: re.search(r[0][1], open(r[0][0], encoding="utf-8").read()).group(1)
    print("\n".join(bad) if bad else "code %s, published: Windows %s, Android %s" % (now(RULES), now(PUBLISHED["windows"]), now(PUBLISHED["android"]))); sys.exit(1 if bad else 0)
def run(rules, new):
    check = new is None; want = re.search(rules[0][1], open(rules[0][0], encoding="utf-8").read()).group(1) if check else new
    if any(int(x) > 9 for x in want.split(".")[1:]): sys.exit("minor and patch must stay below 10: the Android version code and the peer id have one digit for each")
    bad = []
    for path, pat, to, least in rules:
        s = open(path, encoding="utf-8", newline="").read(); hits = list(re.finditer(pat, s))
        if len(hits) < least: bad.append("%s: found %d of %d places for %s" % (path, len(hits), least, pat))
        if check: bad += ["%s: %s, expected %s" % (path, h.group(0), to(want)) for h in hits if h.group(1) != to(want)]
        else:
            for h in reversed(hits): s = s[:h.start(1)] + to(want) + s[h.end(1):]
            open(path, "w", encoding="utf-8", newline="").write(s)
    if not re.search(r"^## " + re.escape(want) + r"\b", open("CHANGELOG.md", encoding="utf-8").read(), re.M): bad.append("CHANGELOG.md: no section for " + want)
    return bad
main()
