// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// util.h - shared helpers: bencode, SHA-1, string conversion, encoding
#pragma once
#ifdef _WIN32
#include <windows.h>
#include <ntsecapi.h> // RtlGenRandom (advapi32)
#else
#include <algorithm>
#include <cerrno>
#include <sys/random.h>
#include "winshim.h"
#endif
#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>

typedef std::string bytes;

// ---------------------------------------------------------------- UTF-8 / UTF-16
static inline std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static inline std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) { // not valid UTF-8: fall back to Latin-1 so nothing is lost silently
        std::wstring w; for (unsigned char c : s) w += (wchar_t)c; return w;
    }
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// ---------------------------------------------------------------- SHA-1
struct Sha1 {
    uint32_t h[5]; uint64_t len; uint8_t buf[64]; size_t bl;
    Sha1() { reset(); }
    void reset() { h[0]=0x67452301; h[1]=0xEFCDAB89; h[2]=0x98BADCFE; h[3]=0x10325476; h[4]=0xC3D2E1F0; len=0; bl=0; }
    static uint32_t rol(uint32_t v, int b) { return (v << b) | (v >> (32 - b)); }
#if defined(__aarch64__) && defined(__linux__)
    static bool HwSha1();                      // ARMv8 crypto extension present (checked once)
    static void BlocksHw(uint32_t* h, const uint8_t* p, size_t nblocks);
#endif
    void block(const uint8_t* p) {
#if defined(__aarch64__) && defined(__linux__)
        if (HwSha1()) { BlocksHw(h, p, 1); return; }
#endif
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i*4]<<24 | (uint32_t)p[i*4+1]<<16 | (uint32_t)p[i*4+2]<<8 | p[i*4+3];
        for (int i = 16; i < 80; i++) w[i] = rol(w[i-3]^w[i-8]^w[i-14]^w[i-16], 1);
        uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = rol(a,5) + f + e + k + w[i];
            e = d; d = c; c = rol(b,30); b = a; a = t;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e;
    }
    void update(const void* data, size_t n) {
        const uint8_t* p = (const uint8_t*)data; len += n;
        if (bl) { size_t t = 64 - bl; if (t > n) t = n; memcpy(buf+bl, p, t); bl += t; p += t; n -= t; if (bl == 64) { block(buf); bl = 0; } }
#if defined(__aarch64__) && defined(__linux__)
        if (n >= 64 && HwSha1()) { size_t nb = n / 64; BlocksHw(h, p, nb); p += nb * 64; n -= nb * 64; }
#endif
        while (n >= 64) { block(p); p += 64; n -= 64; }
        if (n) { memcpy(buf, p, n); bl = n; }
    }
    void final(uint8_t out[20]) {
        uint64_t bits = len * 8; uint8_t pad = 0x80; update(&pad, 1);
        uint8_t z = 0; while (bl != 56) update(&z, 1);
        uint8_t L[8]; for (int i = 0; i < 8; i++) L[i] = (uint8_t)(bits >> (56 - 8*i));
        update(L, 8);
        for (int i = 0; i < 5; i++) { out[i*4]=(uint8_t)(h[i]>>24); out[i*4+1]=(uint8_t)(h[i]>>16); out[i*4+2]=(uint8_t)(h[i]>>8); out[i*4+3]=(uint8_t)h[i]; }
    }
};
#if defined(__aarch64__) && defined(__linux__)
#include <sys/auxv.h>
#include <arm_neon.h>
#ifndef HWCAP_SHA1
#define HWCAP_SHA1 (1 << 5)
#endif
// ARMv8 SHA-1 instructions: roughly 5-10x the portable code, which matters for piece verification and "force recheck" on a phone.
__attribute__((target("+crypto"))) static void Sha1HwBlocks(uint32_t* h, const uint8_t* p, size_t nblocks) {
    uint32x4_t abcd = vld1q_u32(h); uint32_t e0 = h[4];
    static const uint32_t K[4] = { 0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC, 0xCA62C1D6 };
    while (nblocks--) {
        uint32x4_t abcd0 = abcd; uint32_t e00 = e0;
        uint32x4_t m0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p))), m1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16))), m2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 32))), m3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 48)));
        uint32x4_t w[20]; w[0] = m0; w[1] = m1; w[2] = m2; w[3] = m3;
        for (int i = 4; i < 20; i++) w[i] = vsha1su1q_u32(vsha1su0q_u32(w[i - 4], w[i - 3], w[i - 2]), w[i - 1]);
        uint32_t e1;
        for (int i = 0; i < 20; i++) {
            uint32x4_t wk = vaddq_u32(w[i], vdupq_n_u32(K[i / 5]));
            e1 = vsha1h_u32(vgetq_lane_u32(abcd, 0));
            if (i < 5) abcd = vsha1cq_u32(abcd, e0, wk); else if (i < 10) abcd = vsha1pq_u32(abcd, e0, wk); else if (i < 15) abcd = vsha1mq_u32(abcd, e0, wk); else abcd = vsha1pq_u32(abcd, e0, wk);
            e0 = e1;
        }
        abcd = vaddq_u32(abcd, abcd0); e0 += e00; p += 64;
    }
    vst1q_u32(h, abcd); h[4] = e0;
}
inline bool Sha1::HwSha1() { static const int hw = ((getauxval(AT_HWCAP) & HWCAP_SHA1) && !getenv("BITTI_NO_HWSHA")) ? 1 : 0; return hw == 1; }
inline void Sha1::BlocksHw(uint32_t* h, const uint8_t* p, size_t nblocks) { Sha1HwBlocks(h, p, nblocks); }
#endif
static inline bytes Sha1Of(const void* p, size_t n) { Sha1 s; s.update(p, n); uint8_t o[20]; s.final(o); return bytes((char*)o, 20); }

// ---------------------------------------------------------------- Bencode
struct BVal {
    enum T { NONE, INT, STR, LIST, DICT } t = NONE;
    int64_t i = 0; bytes s; std::vector<BVal> l; std::map<bytes, BVal> d;
    BVal() {}
    static BVal Int(int64_t v) { BVal b; b.t = INT; b.i = v; return b; }
    static BVal Str(const bytes& v) { BVal b; b.t = STR; b.s = v; return b; }
    static BVal List() { BVal b; b.t = LIST; return b; }
    static BVal Dict() { BVal b; b.t = DICT; return b; }
    const BVal* get(const char* k) const { if (t != DICT) return nullptr; auto it = d.find(k); return it == d.end() ? nullptr : &it->second; }
    bytes str(const char* k, const bytes& def = bytes()) const { auto v = get(k); return (v && v->t == STR) ? v->s : def; }
    int64_t num(const char* k, int64_t def = 0) const { auto v = get(k); return (v && v->t == INT) ? v->i : def; }
    BVal& operator[](const char* k) { t = DICT; return d[k]; }
};

struct BDecoder {
    const bytes& s; size_t p; bool err = false; int depth = 0;
    size_t infoStart = 0, infoEnd = 0; // raw span of top-level "info"
    BDecoder(const bytes& src, size_t start = 0) : s(src), p(start) {}
    BVal parse() {
        BVal v;
        if (err || p >= s.size() || depth > 64) { err = true; return v; }
        char c = s[p];
        if (c == 'i') {
            p++; size_t e = s.find('e', p); if (e == bytes::npos) { err = true; return v; }
            v.t = BVal::INT; v.i = _strtoi64(s.substr(p, e - p).c_str(), nullptr, 10); p = e + 1;
        } else if (c >= '0' && c <= '9') {
            size_t col = s.find(':', p); if (col == bytes::npos || col - p > 12) { err = true; return v; }
            int64_t n = _strtoi64(s.substr(p, col - p).c_str(), nullptr, 10);
            p = col + 1; if (n < 0 || p + (size_t)n > s.size()) { err = true; return v; }
            v.t = BVal::STR; v.s = s.substr(p, (size_t)n); p += (size_t)n;
        } else if (c == 'l') {
            p++; v.t = BVal::LIST; depth++;
            while (!err && p < s.size() && s[p] != 'e') v.l.push_back(parse());
            depth--; if (p >= s.size()) err = true; else p++;
        } else if (c == 'd') {
            p++; v.t = BVal::DICT; depth++;
            while (!err && p < s.size() && s[p] != 'e') {
                BVal k = parse(); if (err || k.t != BVal::STR) { err = true; break; }
                size_t vs = p;
                BVal val = parse();
                if (depth == 1 && k.s == "info") { infoStart = vs; infoEnd = p; }
                v.d[k.s] = std::move(val);
            }
            depth--; if (p >= s.size()) err = true; else p++;
        } else err = true;
        return v;
    }
};
static inline bool BDecode(const bytes& s, BVal& out, size_t* endPos = nullptr) {
    BDecoder d(s); out = d.parse(); if (endPos) *endPos = d.p; return !d.err;
}
static inline void BEncodeTo(const BVal& v, bytes& o) {
    char tmp[32];
    switch (v.t) {
    case BVal::INT: snprintf(tmp, sizeof tmp, "i%llde", (long long)v.i); o += tmp; break;
    case BVal::STR: snprintf(tmp, sizeof tmp, "%llu:", (unsigned long long)v.s.size()); o += tmp; o += v.s; break;
    case BVal::LIST: o += 'l'; for (auto& x : v.l) BEncodeTo(x, o); o += 'e'; break;
    case BVal::DICT: o += 'd'; for (auto& kv : v.d) { snprintf(tmp, sizeof tmp, "%llu:", (unsigned long long)kv.first.size()); o += tmp; o += kv.first; BEncodeTo(kv.second, o); } o += 'e'; break;
    default: o += "0:"; break;
    }
}
static inline bytes BEncode(const BVal& v) { bytes o; BEncodeTo(v, o); return o; }

// ---------------------------------------------------------------- hex / url / base32
static inline std::string ToHex(const bytes& b) {
    static const char* hx = "0123456789abcdef"; std::string o;
    for (unsigned char c : b) { o += hx[c >> 4]; o += hx[c & 15]; } return o;
}
static inline int HexVal(char c) { if (c>='0'&&c<='9') return c-'0'; if (c>='a'&&c<='f') return c-'a'+10; if (c>='A'&&c<='F') return c-'A'+10; return -1; }
static inline bool FromHex(const std::string& h, bytes& out) {
    if (h.size() % 2) return false; out.clear();
    for (size_t i = 0; i < h.size(); i += 2) { int a = HexVal(h[i]), b = HexVal(h[i+1]); if (a < 0 || b < 0) return false; out += (char)(a*16+b); }
    return true;
}
static inline bool FromBase32(const std::string& s, bytes& out) {
    out.clear(); uint32_t buf = 0; int bits = 0;
    for (char c : s) {
        int v; if (c>='A'&&c<='Z') v=c-'A'; else if (c>='a'&&c<='z') v=c-'a'; else if (c>='2'&&c<='7') v=c-'2'+26; else if (c=='=') break; else return false;
        buf = (buf << 5) | v; bits += 5; if (bits >= 8) { bits -= 8; out += (char)((buf >> bits) & 0xFF); }
    }
    return true;
}
static inline std::string UrlEncode(const bytes& b) {
    static const char* hx = "0123456789ABCDEF"; std::string o;
    for (unsigned char c : b) {
        if (isalnum(c) || c=='-'||c=='_'||c=='.'||c=='~') o += (char)c;
        else { o += '%'; o += hx[c >> 4]; o += hx[c & 15]; }
    }
    return o;
}
static inline std::string UrlDecode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && HexVal(s[i+1]) >= 0 && HexVal(s[i+2]) >= 0) { o += (char)(HexVal(s[i+1])*16 + HexVal(s[i+2])); i += 2; }
        else if (s[i] == '+') o += ' ';
        else o += s[i];
    }
    return o;
}

// ---------------------------------------------------------------- random
// From the operating system's generator only: session keys, the API key and DHT tokens are made of it. No state of our own, so any thread may call it.
static inline void OsRandom(void* p, size_t n) {
    uint8_t* o = (uint8_t*)p;
#ifdef _WIN32
    if (RtlGenRandom(o, (ULONG)n)) return;
#else
    while (n) { ssize_t k = getrandom(o, n, 0); if (k > 0) { o += k; n -= (size_t)k; } else if (errno != EINTR) break; }
    if (!n) return;
    if (FILE* f = fopen("/dev/urandom", "rb")) { size_t k = fread(o, 1, n, f); fclose(f); if (k == n) return; } // kernels before 3.17 (Android 5 and 6)
#endif
    abort(); // never go on with guessable keys
}
static inline uint32_t Rand32() { uint32_t v; OsRandom(&v, sizeof v); return v; }
static inline bytes RandBytes(int n) { bytes b((size_t)n, 0); if (n > 0) OsRandom(&b[0], b.size()); return b; }

// ---------------------------------------------------------------- big-endian
static inline uint32_t RdU32(const void* p) { const uint8_t* b = (const uint8_t*)p; return (uint32_t)b[0]<<24 | (uint32_t)b[1]<<16 | (uint32_t)b[2]<<8 | b[3]; }
static inline uint16_t RdU16(const void* p) { const uint8_t* b = (const uint8_t*)p; return (uint16_t)(b[0]<<8 | b[1]); }
static inline void PutU32(bytes& o, uint32_t v) { o += (char)(v>>24); o += (char)(v>>16); o += (char)(v>>8); o += (char)v; }
static inline void PutU16(bytes& o, uint16_t v) { o += (char)(v>>8); o += (char)v; }
static inline void PutU64(bytes& o, uint64_t v) { PutU32(o, (uint32_t)(v >> 32)); PutU32(o, (uint32_t)v); }

// ---------------------------------------------------------------- file helpers
static inline bool ReadWholeFile(const std::wstring& path, bytes& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(f, &sz);
    if (sz.QuadPart > 256LL * 1024 * 1024) { CloseHandle(f); return false; }
    out.resize((size_t)sz.QuadPart); DWORD rd = 0; bool ok = true; size_t off = 0;
    while (off < out.size()) { if (!ReadFile(f, &out[off], (DWORD)(out.size() - off), &rd, nullptr) || !rd) { ok = false; break; } off += rd; }
    CloseHandle(f); return ok;
}
static inline bool WriteWholeFileAtomic(const std::wstring& path, const bytes& data) {
    std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0; bool ok = data.empty() || (WriteFile(f, data.data(), (DWORD)data.size(), &wr, nullptr) && wr == data.size());
    FlushFileBuffers(f); CloseHandle(f);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}
static inline void MakeDirs(const std::wstring& dir) {
    // Create every component; works with drive paths and \\?\ prefixed paths.
    size_t start = 0;
    if (dir.compare(0, 4, L"\\\\?\\") == 0) start = 4;
    if (dir.size() > start + 2 && dir[start + 1] == L':') start += 3;
    else if (dir.compare(0, 2, L"\\\\") == 0 && start == 0) { size_t a = dir.find(L'\\', 2); if (a != std::wstring::npos) a = dir.find(L'\\', a + 1); start = (a == std::wstring::npos) ? dir.size() : a + 1; }
    for (size_t i = start; i <= dir.size(); i++) {
        if (i == dir.size() || dir[i] == L'\\' || dir[i] == L'/') {
            std::wstring part = dir.substr(0, i);
            if (!part.empty()) CreateDirectoryW(part.c_str(), nullptr);
        }
    }
}
static inline std::wstring LongPath(const std::wstring& p) {
    if (p.size() < 240 || p.compare(0, 4, L"\\\\?\\") == 0) return p;
    std::wstring q = p; for (auto& c : q) if (c == L'/') c = L'\\';
    if (q.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + q.substr(2);
    return L"\\\\?\\" + q;
}
static inline std::wstring SanitizeComponent(const std::wstring& in) {
    std::wstring o;
    for (wchar_t c : in) {
        if (c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' || c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*') o += L'_';
        else o += c;
    }
    while (!o.empty() && (o.back() == L'.' || o.back() == L' ')) o.pop_back();
    if (o.empty() || o == L"..") o = L"_";
    static const wchar_t* reserved[] = { L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9", L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9" };
    std::wstring base = o.substr(0, o.find(L'.'));
    for (auto r : reserved) if (_wcsicmp(base.c_str(), r) == 0) { o = L"_" + o; break; }
    if (o.size() > 200) o = o.substr(0, 200);
    return o;
}

static inline std::wstring FormatSize(int64_t b) {
    wchar_t buf[64];
    if (b < 1024) swprintf(buf, 64, L"%lld B", (long long)b);
    else if (b < 1024LL*1024) swprintf(buf, 64, L"%.1f KB", b / 1024.0);
    else if (b < 1024LL*1024*1024) swprintf(buf, 64, L"%.1f MB", b / 1048576.0);
    else if (b < 1024LL*1024*1024*1024) swprintf(buf, 64, L"%.2f GB", b / 1073741824.0);
    else swprintf(buf, 64, L"%.2f TB", b / 1099511627776.0);
    return buf;
}
static inline std::wstring FormatRate(double r) {
    if (r < 1) return L"";
    return FormatSize((int64_t)r) + L"/s";
}
static inline std::wstring FormatEta(int64_t s) {
    if (s < 0) return L"\x221E";
    wchar_t buf[64];
    if (s < 60) swprintf(buf, 64, L"%llds", (long long)s);
    else if (s < 3600) swprintf(buf, 64, L"%lldm %llds", (long long)s/60, (long long)s%60);
    else if (s < 86400) swprintf(buf, 64, L"%lldh %lldm", (long long)s/3600, (long long)(s%3600)/60);
    else if (s < 86400LL*100) swprintf(buf, 64, L"%lldd %lldh", (long long)s/86400, (long long)(s%86400)/3600);
    else return L"\x221E";
    return buf;
}
