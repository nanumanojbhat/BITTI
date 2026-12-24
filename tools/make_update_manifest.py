#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Create update.json for a release (checksums and signatures come from sign-release.sh).
Usage: make_update_manifest.py <version> <base-url> <BITTI-Setup.exe> <BITTI.apk> [notes]
A "-" instead of the setup leaves the Windows entry empty: installed Windows versions then say they are up to date.
The files are expected to be uploaded as <base-url>/<file name>."""
import hashlib, json, os, sys
ver, base, exe, apk = sys.argv[1:5]; notes = sys.argv[5] if len(sys.argv) > 5 else ""
def sha(p): return hashlib.sha256(open(p, "rb").read()).hexdigest()
base = base.rstrip("/")
if not base.startswith("https://"): sys.exit("base-url must be https://")
m = {"version": ver, "notes": notes,
     "windows": {"url": "", "sha256": ""} if exe == "-" else {"url": base + "/" + os.path.basename(exe), "sha256": sha(exe)},
     "android": {"url": base + "/" + os.path.basename(apk), "sha256": sha(apk)}}
json.dump(m, open("update.json", "w"), indent=2)
print(json.dumps(m, indent=2))
