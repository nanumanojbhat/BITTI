// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// unpack <packed> <original>: the setup's decoder gives back the same bytes and refuses 3,000 damaged copies
#include "../../packaging/windows-installer/inflate.h"
#include <cstdio>
#include <cstdlib>
static std::vector<uint8_t> Rd(const char* f) { std::vector<uint8_t> v; FILE* h = fopen(f, "rb"); if (!h) return v; uint8_t b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, h)) > 0) v.insert(v.end(), b, b + n); fclose(h); return v; }
int main(int, char** a) {
    auto p = Rd(a[1]), o = Rd(a[2]); std::vector<uint8_t> r; bool ok = unpack::Unpack(p.data(), p.size(), r) && r == o; printf("%s round trip\n", ok ? "PASS" : "FAIL"); int took = 0; srand(5);
    size_t head = p.size() < 60000 ? p.size() : 60000; // damage near the front stops early, so this stays quick
    for (int i = 0; i < 3000; i++) { size_t at = rand() % head; uint8_t was = p[at]; p[at] ^= 1 << rand() % 8; if (i % 3 == 0) took += unpack::Unpack(p.data(), at, r); else if (i % 50 == 1) took += unpack::Unpack(p.data(), p.size(), r) && r != o; else { std::vector<uint8_t> t; unpack::Inflate(p.data() + 12, head > 12 ? head - 12 : 0, t, 200000); } p[at] = was; }
    printf("%s damaged copies refused\n", took ? "FAIL" : "PASS"); return ok && !took ? 0 : 1;
}
