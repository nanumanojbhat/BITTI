// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_mse.cpp - Message Stream Encryption / Protocol Encryption (MSE/PE, "Vuze/uTorrent protocol encryption")
// DH-768 key exchange (standard prime P, g = 2), RC4 with 1024-byte discard, HASH = SHA-1.
#include "internal.h"

// ============================================================== 768-bit Montgomery arithmetic (32-bit limbs, little endian)
namespace {
const int NL = 24; // 24 * 32 = 768 bits
typedef uint32_t Big[NL];

const uint8_t kPrime[96] = {
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xC9,0x0F,0xDA,0xA2,0x21,0x68,0xC2,0x34,0xC4,0xC6,0x62,0x8B,0x80,0xDC,0x1C,0xD1,
    0x29,0x02,0x4E,0x08,0x8A,0x67,0xCC,0x74,0x02,0x0B,0xBE,0xA6,0x3B,0x13,0x9B,0x22,0x51,0x4A,0x08,0x79,0x8E,0x34,0x04,0xDD,
    0xEF,0x95,0x19,0xB3,0xCD,0x3A,0x43,0x1B,0x30,0x2B,0x0A,0x6D,0xF2,0x5F,0x14,0x37,0x4F,0xE1,0x35,0x6D,0x6D,0x51,0xC2,0x45,
    0xE4,0x85,0xB5,0x76,0x62,0x5E,0x7E,0xC6,0xF4,0x4C,0x42,0xE9,0xA6,0x3A,0x36,0x21,0x00,0x00,0x00,0x00,0x00,0x09,0x05,0x63 };

void FromBytes(Big r, const uint8_t* b96) { for (int i = 0; i < NL; i++) { const uint8_t* q = b96 + 96 - 4 * (i + 1); r[i] = (uint32_t)q[0] << 24 | (uint32_t)q[1] << 16 | (uint32_t)q[2] << 8 | q[3]; } }
bytes ToBytes(const Big a) { bytes o(96, 0); for (int i = 0; i < NL; i++) { uint32_t v = a[i]; int k = 96 - 4 * (i + 1); o[k] = (char)(v >> 24); o[k + 1] = (char)(v >> 16); o[k + 2] = (char)(v >> 8); o[k + 3] = (char)v; } return o; }
bool GeQ(const Big a, const Big b) { for (int i = NL - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] > b[i]; return true; }
void SubIn(Big a, const Big b) { uint64_t br = 0; for (int i = 0; i < NL; i++) { uint64_t d = (uint64_t)a[i] - b[i] - br; a[i] = (uint32_t)d; br = (d >> 63) & 1; } }

struct Mont {
    Big P, R2; uint32_t n0;
    Mont() {
        FromBytes(P, kPrime);
        uint32_t x = P[0]; for (int k = 0; k < 5; k++) x *= 2 - P[0] * x; n0 = (uint32_t)(0 - x);
        // R2 = 2^(2*768) mod P by repeated doubling of 1
        Big v = {}; v[0] = 1;
        for (int k = 0; k < 2 * 768; k++) {
            uint32_t carry = 0; for (int i = 0; i < NL; i++) { uint32_t nc = v[i] >> 31; v[i] = (v[i] << 1) | carry; carry = nc; }
            if (carry || GeQ(v, P)) SubIn(v, P);
        }
        memcpy(R2, v, sizeof v);
    }
    void Mul(Big r, const Big a, const Big b) const { // r = a*b*R^-1 mod P (CIOS)
        uint32_t t[NL + 2] = {};
        for (int i = 0; i < NL; i++) {
            uint64_t C = 0;
            for (int j = 0; j < NL; j++) { uint64_t s = (uint64_t)t[j] + (uint64_t)a[j] * b[i] + C; t[j] = (uint32_t)s; C = s >> 32; }
            uint64_t s = (uint64_t)t[NL] + C; t[NL] = (uint32_t)s; t[NL + 1] = (uint32_t)(s >> 32);
            uint32_t m = t[0] * n0;
            s = (uint64_t)t[0] + (uint64_t)m * P[0]; C = s >> 32;
            for (int j = 1; j < NL; j++) { s = (uint64_t)t[j] + (uint64_t)m * P[j] + C; t[j - 1] = (uint32_t)s; C = s >> 32; }
            s = (uint64_t)t[NL] + C; t[NL - 1] = (uint32_t)s; C = s >> 32;
            t[NL] = t[NL + 1] + (uint32_t)C; t[NL + 1] = 0;
        }
        Big res; memcpy(res, t, sizeof res);
        if (t[NL] || GeQ(res, P)) SubIn(res, P);
        memcpy(r, res, sizeof res);
    }
    // base^exp mod P; base given as 96 big-endian bytes, exp as big-endian bytes of any length
    bytes ModExp(const bytes& base96, const bytes& exp) const {
        Big b; FromBytes(b, (const uint8_t*)base96.data());
        if (GeQ(b, P)) SubIn(b, P); // inputs are < 2^768 < 2P
        Big bm, acc, one = {}; one[0] = 1;
        Mul(bm, b, R2);           // to Montgomery form
        Mul(acc, one, R2);        // 1 in Montgomery form
        for (unsigned char c : exp) for (int k = 7; k >= 0; k--) { Mul(acc, acc, acc); if ((c >> k) & 1) Mul(acc, acc, bm); }
        Big out; Mul(out, acc, one); // from Montgomery form
        return ToBytes(out);
    }
};
const Mont& M() { static Mont m; return m; }

bytes Two96() { bytes b(96, 0); b[95] = 2; return b; }
bytes H(const char* tag, const bytes& a, const bytes& b = bytes()) { bytes s = tag; s += a; s += b; return Sha1Of(s.data(), s.size()); }
bytes Xor20(const bytes& a, const bytes& b) { bytes o(20, 0); for (int i = 0; i < 20; i++) o[i] = a[i] ^ b[i]; return o; }
const uint32_t CRYPTO_PLAIN = 1, CRYPTO_RC4 = 2;

void Raw(Peer* p, const bytes& b) { p->outbuf += b; p->encPos = p->outbuf.size(); } // bytes already in wire format
bytes Pad() { return RandBytes((int)(Rand32() % 129)); } // 0..128 random bytes (spec allows up to 512)
}

void RC4::init(const bytes& key) {
    for (int k = 0; k < 256; k++) S[k] = (uint8_t)k;
    uint8_t jj = 0;
    for (int k = 0; k < 256; k++) { jj = (uint8_t)(jj + S[k] + (uint8_t)key[k % key.size()]); std::swap(S[k], S[jj]); }
    i = j = 0;
    char drop[1024]; crypt(drop, sizeof drop);
}
void RC4::crypt(char* d, size_t n) {
    uint8_t a = i, b = j;
    for (size_t k = 0; k < n; k++) { a = (uint8_t)(a + 1); b = (uint8_t)(b + S[a]); std::swap(S[a], S[b]); d[k] ^= (char)S[(uint8_t)(S[a] + S[b])]; }
    i = a; j = b;
}

void MseFlushOut(Peer* p) {
    if (p->encPos > p->outbuf.size()) p->encPos = p->outbuf.size();
    if (p->encOut && p->encPos < p->outbuf.size()) p->encOut->crypt(&p->outbuf[p->encPos], p->outbuf.size() - p->encPos);
    p->encPos = p->outbuf.size();
}

static void NewKey(MseState* m) {
    m->priv = RandBytes(20); // 160-bit private exponent
    if (!m->priv[0]) m->priv[0] = 1;
}

void MseStartOutgoing(Peer* p) {
    p->mse.reset(new MseState); MseState* m = p->mse.get();
    m->role = 0; m->step = 0; m->started = NowMs(); m->skey = PeerIh(p); NewKey(m);
    p->mseTried = true;
    Raw(p, M().ModExp(Two96(), m->priv) + Pad());
    // initial payload = our BT handshake (sent inside the encrypted step 3)
    m->ia = MakeHandshake(PeerIh(p));
}

void MseStartIncoming(Peer* p) {
    p->mse.reset(new MseState); MseState* m = p->mse.get();
    m->role = 1; m->step = 0; m->started = NowMs(); NewKey(m);
    m->rbuf.swap(p->inbuf); p->inbuf.clear();
}

// complete the handshake: install the selected payload streams and hand the remaining bytes to the BT parser
static void Finish(Peer* p, uint32_t select, size_t consumed) {
    MseState* m = p->mse.get();
    bytes rest = m->rbuf.substr(consumed);
    if (select == CRYPTO_RC4) {
        p->encIn.reset(new RC4(m->in)); p->encOut.reset(new RC4(m->out));
        if (!rest.empty()) p->encIn->crypt(&rest[0], rest.size());
        p->encrypted = true;
    } else { p->encIn.reset(); p->encOut.reset(); }
    p->encPos = p->outbuf.size();
    p->inbuf += rest;
    p->mse.reset();
#ifndef _WIN32
    if (getenv("TDEBUG")) fprintf(stderr, "mse done select=%u incoming=%d\n", select, (int)p->incoming);
#endif
}

bool MseOnData(Peer* p, const char* d, int n) {
    MseState* m = p->mse.get(); if (!m) return true;
    if (n > 0) m->rbuf.append(d, n);
    for (;;) {
        bytes& r = m->rbuf;
        if (m->role == 0) {
            if (m->step == 0) {                       // waiting for Yb
                if (r.size() < 96) return true;
                bytes yb = r.substr(0, 96); r.erase(0, 96);
                m->S = M().ModExp(yb, m->priv);
                m->out.init(H("keyA", m->S, m->skey)); m->in.init(H("keyB", m->S, m->skey));
                RC4 probe = m->in; m->vcEnc.assign(8, 0); probe.crypt(&m->vcEnc[0], 8);
                uint32_t prov = g_set.encryption >= 2 ? CRYPTO_RC4 : (CRYPTO_RC4 | CRYPTO_PLAIN);
                bytes plain(8, 0); PutU32(plain, prov); PutU16(plain, 0); PutU16(plain, (uint16_t)m->ia.size()); plain += m->ia;
                m->out.crypt(&plain[0], plain.size());
                Raw(p, H("req1", m->S) + Xor20(H("req2", m->skey), H("req3", m->S)) + plain);
                p->sentHs = true; m->provide = prov; m->step = 1;
            } else if (m->step == 1) {                // looking for the encrypted VC after PadB
                size_t at = r.find(m->vcEnc);
                if (at == bytes::npos) { if (r.size() > 512 + 8) return false; return true; }
                if (at > 512) return false;
                if (r.size() < at + 14) return true;
                bytes h = r.substr(at, 14); m->in.crypt(&h[0], 14);
                uint32_t sel = RdU32(h.data() + 8); int padD = RdU16(h.data() + 12);
                if (padD > 512 || !(sel & m->provide) || (sel != CRYPTO_RC4 && sel != CRYPTO_PLAIN)) return false;
                r.erase(0, at + 14); m->padLen = padD; m->provide = sel; m->step = 2;
            } else if (m->step == 2) {                // skip padD
                if ((int)r.size() < m->padLen) return true;
                if (m->padLen) { bytes pd = r.substr(0, m->padLen); m->in.crypt(&pd[0], pd.size()); }
                Finish(p, m->provide, m->padLen); return true;
            }
        } else {
            if (m->step == 0) {                       // waiting for Ya
                if (r.size() < 96) return true;
                bytes ya = r.substr(0, 96); r.erase(0, 96);
                m->S = M().ModExp(ya, m->priv);
                Raw(p, M().ModExp(Two96(), m->priv) + Pad());
                m->step = 1;
            } else if (m->step == 1) {                // looking for HASH('req1', S) after PadA
                bytes req1 = H("req1", m->S); size_t at = r.find(req1);
                if (at == bytes::npos) { if (r.size() > 512 + 20) return false; return true; }
                if (at > 512) return false;
                if (r.size() < at + 40 + 14) return true;
                bytes x = Xor20(bytes(r.data() + at + 20, 20), H("req3", m->S));
                Torrent* found = nullptr;
                for (auto t : g_torrents) { if (t->removeReq) continue; if (H("req2", t->ih) == x) { found = t; m->skey = t->ih; break; } if (t->hyb.size() == 32) { bytes h2 = t->hyb.substr(0, 20); if (H("req2", h2) == x) { found = t; m->skey = h2; break; } } }
                if (!found) return false;
                m->in.init(H("keyA", m->S, m->skey)); m->out.init(H("keyB", m->S, m->skey));
                bytes h = r.substr(at + 40, 14); m->in.crypt(&h[0], 14);
                for (int k = 0; k < 8; k++) if (h[k]) return false;
                m->provide = RdU32(h.data() + 8); m->padLen = RdU16(h.data() + 12);
                if (m->padLen > 512) return false;
                r.erase(0, at + 40 + 14); m->step = 2;
            } else if (m->step == 2) {                // padC + len(IA)
                if ((int)r.size() < m->padLen + 2) return true;
                bytes pc = r.substr(0, m->padLen + 2); m->in.crypt(&pc[0], pc.size());
                int ialen = RdU16(pc.data() + m->padLen);
                if (ialen > 68 * 8) return false;
                r.erase(0, m->padLen + 2); m->padLen = ialen; m->step = 3;
            } else if (m->step == 3) {                // IA
                if ((int)r.size() < m->padLen) return true;
                bytes ia = r.substr(0, m->padLen); if (!ia.empty()) m->in.crypt(&ia[0], ia.size());
                r.erase(0, m->padLen);
                uint32_t sel = 0;
                if (m->provide & CRYPTO_RC4) sel = CRYPTO_RC4;
                else if ((m->provide & CRYPTO_PLAIN) && g_set.encryption < 2) sel = CRYPTO_PLAIN;
                if (!sel) return false;
                bytes resp(8, 0); PutU32(resp, sel); PutU16(resp, 0); m->out.crypt(&resp[0], resp.size());
                Raw(p, resp);
                p->inbuf += ia; // IA is the peer's BitTorrent handshake (already decrypted)
                Finish(p, sel, 0);
                if (sel == CRYPTO_PLAIN) p->encrypted = false; else p->encrypted = true;
                return true;
            }
        }
    }
}

bool MseSelfTest() {
    // DH agreement check: (g^a)^b == (g^b)^a
    bytes a = RandBytes(20), b = RandBytes(20);
    bytes ya = M().ModExp(Two96(), a), yb = M().ModExp(Two96(), b);
    return M().ModExp(yb, a) == M().ModExp(ya, b);
}

bytes MseModExpForTest(const bytes& base96, const bytes& exp) { return M().ModExp(base96, exp); }
