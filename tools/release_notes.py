#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Release text from CHANGELOG.md: release_notes.py <version>"""
import os, re, sys
v = sys.argv[1]; s = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "CHANGELOG.md"), encoding="utf-8").read(); m = re.search(r"^## " + re.escape(v) + r"\b.*?\n(.*?)(?=^## |\Z)", s, re.M | re.S)
if not m: sys.exit("CHANGELOG.md has no section for " + v)
print(m.group(1).strip() + """

**Install:** %s Already have BITTI? It will offer this version by itself.

Check the files with `SHA256SUMS.txt`: see [SIGNING.md](https://github.com/nanumanojbhat/BITTI/blob/main/docs/SIGNING.md). Crafted by Manoj Bhat.""" % ("Android: `BITTI-%s.apk`. For Windows, take the setup from the [project page](https://nanumanojbhat.github.io/BITTI/#get)." % v if "android" in sys.argv[2:] else "Windows: `BITTI-Setup-%s.exe`. Android: `BITTI-%s.apk`." % (v, v)))
