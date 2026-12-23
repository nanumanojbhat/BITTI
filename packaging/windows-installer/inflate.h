// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// inflate.h - small RFC 1951 decoder for the packed program in the setup. Every read and write is bounds-checked.
// Packed form: "BZP1", size (u32 LE), CRC-32 (u32 LE), raw deflate stream.
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <vector>
namespace unpack {
struct In { const uint8_t* p; size_t n, i = 0; uint32_t b = 0; int c = 0; bool bad = false;
    int bit() { if (!c) { if (i >= n) { bad = true; return 0; } b = p[i++]; c = 8; } int r = b & 1; b >>= 1; c--; return r; }
    int bits(int k) { int v = 0; for (int j = 0; j < k; j++) v |= bit() << j; return v; } };
struct Huff { uint16_t count[16], sym[288];
    bool make(const uint8_t* len, int n) {
        memset(count, 0, sizeof count); for (int i = 0; i < n; i++) count[len[i]]++;
        int left = 1; for (int l = 1; l < 16; l++) { left = left * 2 - count[l]; if (left < 0) return false; }
        uint16_t off[16]; off[1] = 0; for (int l = 1; l < 15; l++) off[l + 1] = off[l] + count[l];
        for (int i = 0; i < n; i++) if (len[i]) sym[off[len[i]]++] = (uint16_t)i;
        count[0] = 0; return true; }
    int get(In& s) const { int code = 0, first = 0, at = 0; for (int l = 1; l < 16; l++) { code |= s.bit(); int k = count[l]; if (code - k < first) return sym[at + code - first]; at += k; first = (first + k) * 2; code *= 2; if (s.bad) return -1; } return -1; } };
inline bool Inflate(const uint8_t* p, size_t n, std::vector<uint8_t>& out, size_t want) {
    static const uint16_t lb[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 }, le[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const uint16_t db[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 }, de[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static const uint8_t ord[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    In s{ p, n }; out.clear(); out.reserve(want); int last;
    do {
        last = s.bit(); int type = s.bits(2);
        if (type == 0) {
            s.c = 0; if (s.i + 4 > n) return false; size_t len = p[s.i] | p[s.i + 1] << 8, inv = p[s.i + 2] | p[s.i + 3] << 8; s.i += 4;
            if (len != (~inv & 0xFFFF) || s.i + len > n || out.size() + len > want) return false; out.insert(out.end(), p + s.i, p + s.i + len); s.i += len; continue;
        }
        if (type == 3 || s.bad) return false;
        uint8_t len[320] = {}; Huff L, D;
        if (type == 1) { for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; L.make(len, 288); for (int i = 0; i < 30; i++) len[i] = 5; D.make(len, 30); }
        else {
            int nl = s.bits(5) + 257, nd = s.bits(5) + 1, nc = s.bits(4) + 4; if (nl > 286 || nd > 30) return false;
            for (int i = 0; i < nc; i++) len[ord[i]] = (uint8_t)s.bits(3); if (!L.make(len, 19)) return false; memset(len, 0, sizeof len);
            for (int i = 0; i < nl + nd;) { int c = L.get(s); if (c < 0) return false; if (c < 16) { len[i++] = (uint8_t)c; continue; }
                uint8_t v = 0; int r; if (c == 16) { if (!i) return false; v = len[i - 1]; r = 3 + s.bits(2); } else r = c == 17 ? 3 + s.bits(3) : 11 + s.bits(7);
                if (i + r > nl + nd) return false; while (r--) len[i++] = v; }
            if (!len[256] || !L.make(len, nl) || !D.make(len + nl, nd)) return false;
        }
        for (;;) {
            int c = L.get(s); if (c < 0 || s.bad) return false; if (c < 256) { if (out.size() >= want) return false; out.push_back((uint8_t)c); continue; } if (c == 256) break;
            c -= 257; if (c >= 29) return false; size_t k = lb[c] + s.bits(le[c]); int d = D.get(s); if (d < 0 || d >= 30) return false; size_t back = db[d] + s.bits(de[d]);
            if (s.bad || back > out.size() || out.size() + k > want) return false; for (size_t at = out.size() - back; k--; at++) out.push_back(out[at]);
        }
    } while (!last);
    return !s.bad && out.size() == want;
}
inline uint32_t Crc32(const uint8_t* p, size_t n) { uint32_t c = ~0u; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); } return ~c; }
inline bool Unpack(const uint8_t* p, size_t n, std::vector<uint8_t>& out) {
    if (n < 16 || memcmp(p, "BZP1", 4)) return false; auto u = [&](int o) { return (uint32_t)p[o] | (uint32_t)p[o + 1] << 8 | (uint32_t)p[o + 2] << 16 | (uint32_t)p[o + 3] << 24; };
    size_t want = u(4); return want > 1024 && want < (64u << 20) && Inflate(p + 12, n - 12, out, want) && Crc32(out.data(), out.size()) == u(8) && out[0] == 'M' && out[1] == 'Z';
}
}
