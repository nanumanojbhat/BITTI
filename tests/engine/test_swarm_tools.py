# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Make a small single-file v1 torrent for tests."""
import base64, hashlib
def benc(x):
    if isinstance(x, int): return b"i%de" % x
    if isinstance(x, str): x = x.encode()
    if isinstance(x, bytes): return b"%d:%s" % (len(x), x)
    return b"d" + b"".join(benc(k) + benc(x[k]) for k in sorted(x)) + b"e"
def torrent(name, data, pl=262144):
    return base64.b64encode(benc({"info": {"name": name, "piece length": pl, "length": len(data), "pieces": b"".join(hashlib.sha1(data[i:i + pl]).digest() for i in range(0, len(data), pl))}})).decode()
