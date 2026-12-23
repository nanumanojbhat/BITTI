// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// tls_mbed.inc - TLS client for the Android build (mbedTLS 3.x). Included from engine_priv.cpp under BITTI_MBEDTLS.
// Same interface as the Schannel code on Windows: Tls, TlsClose, TlsHandshake, TlsWrite, TlsRead.
// Server certificates are always verified against the system CA store (/system/etc/security/cacerts); with no CAs loaded the handshake fails.
#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <psa/crypto.h>
#include <mutex>

struct Tls {
    SOCKET s = INVALID_SOCKET;
    mbedtls_ssl_context ssl; mbedtls_ssl_config conf;
    bool inited = false, shaken = false;
};

namespace {
struct TlsShared {
    std::mutex mu; bool ready = false; int cas = 0;
    mbedtls_entropy_context ent; mbedtls_ctr_drbg_context drbg; mbedtls_x509_crt ca;
};
static TlsShared g_tls;

static bool TlsGlobalInit() {
    std::lock_guard<std::mutex> lk(g_tls.mu);
    if (g_tls.ready) return g_tls.cas > 0;
    g_tls.ready = true;
    psa_crypto_init();
    mbedtls_entropy_init(&g_tls.ent); mbedtls_ctr_drbg_init(&g_tls.drbg); mbedtls_x509_crt_init(&g_tls.ca);
    static const char pers[] = "bitti-tls";
    if (mbedtls_ctr_drbg_seed(&g_tls.drbg, mbedtls_entropy_func, &g_tls.ent, (const unsigned char*)pers, sizeof pers - 1) != 0) return false;
    const char* dirs[] = { "/apex/com.android.conscrypt/cacerts", "/system/etc/security/cacerts" };
    for (const char* d : dirs) { int n = mbedtls_x509_crt_parse_path(&g_tls.ca, d); if (n >= 0) g_tls.cas++; }
    return g_tls.cas > 0 && g_tls.ca.version != 0;
}

static int TlsSend(void* ctx, const unsigned char* b, size_t n) {
    SOCKET s = *(SOCKET*)ctx; int k = (int)send(s, (const char*)b, (int)n, 0);
    if (k < 0) return MBEDTLS_ERR_NET_SEND_FAILED; return k;
}
static int TlsRecv(void* ctx, unsigned char* b, size_t n) {
    SOCKET s = *(SOCKET*)ctx; int k = (int)recv(s, (char*)b, (int)n, 0);
    if (k < 0) return MBEDTLS_ERR_NET_RECV_FAILED; return k; // 0 = peer closed
}
}

static void TlsClose(Tls& t) {
    if (!t.inited) return;
    if (t.shaken) mbedtls_ssl_close_notify(&t.ssl);
    mbedtls_ssl_free(&t.ssl); mbedtls_ssl_config_free(&t.conf); t.inited = false; t.shaken = false;
}

static bool TlsHandshake(Tls& t, const std::string& host, std::wstring& err) {
    if (!TlsGlobalInit()) { err = L"TLS: no system CA certificates found"; return false; }
    mbedtls_ssl_init(&t.ssl); mbedtls_ssl_config_init(&t.conf); t.inited = true;
    int r = mbedtls_ssl_config_defaults(&t.conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (r) { err = L"TLS: config failed"; TlsClose(t); return false; }
    mbedtls_ssl_conf_authmode(&t.conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&t.conf, &g_tls.ca, nullptr);
    mbedtls_ssl_conf_rng(&t.conf, mbedtls_ctr_drbg_random, &g_tls.drbg);
    mbedtls_ssl_conf_min_tls_version(&t.conf, MBEDTLS_SSL_VERSION_TLS1_2);
    if (mbedtls_ssl_setup(&t.ssl, &t.conf) != 0) { err = L"TLS: setup failed"; TlsClose(t); return false; }
    mbedtls_ssl_set_hostname(&t.ssl, host.c_str());
    mbedtls_ssl_set_bio(&t.ssl, &t.s, TlsSend, TlsRecv, nullptr);
    for (;;) {
        r = mbedtls_ssl_handshake(&t.ssl);
        if (r == 0) break;
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        char eb[160]; mbedtls_strerror(r, eb, sizeof eb);
        std::wstring w; for (char* p = eb; *p; p++) w += (wchar_t)(unsigned char)*p;
        err = L"TLS handshake failed: " + w; TlsClose(t); return false;
    }
    t.shaken = true; return true;
}

static bool TlsWrite(Tls& t, const char* d, size_t n) {
    size_t off = 0;
    while (off < n) {
        int r = mbedtls_ssl_write(&t.ssl, (const unsigned char*)d + off, n - off);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) return false;
        off += (size_t)r;
    }
    return true;
}

// returns >0 bytes appended to out, 0 = clean close, -1 = error/timeout
static int TlsRead(Tls& t, bytes& out) {
    unsigned char buf[16384];
    for (;;) {
        int r = mbedtls_ssl_read(&t.ssl, buf, sizeof buf);
        if (r > 0) { out.append((const char*)buf, (size_t)r); return r; }
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
        if (r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
        return -1;
    }
}
