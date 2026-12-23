// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// android_main.cpp - BITTI engine as a headless daemon for Android. The app launches it from its native-library folder and talks to it
// over the loopback JSON-RPC server (engine_rpc.cpp). The daemon exits when its stdin closes (the app died) or on SIGTERM.
#include "engine.h"
#include <cstdio>
#include <csignal>
#include <poll.h>
#include <sys/resource.h>
static volatile sig_atomic_t g_stop = 0;
static void OnSig(int) { g_stop = 1; }
// Android applies a seccomp allowlist to app processes; a syscall newer than bionic knows (clone3, rseq ...) raises SIGSYS instead of ENOSYS.
// Answer ENOSYS ourselves so glibc takes its documented fallback path (clone instead of clone3 and so on).
#include <ucontext.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
// glibc's accept() uses the plain accept syscall, which Android's filter does not allow; accept4 it is.
#include <sys/socket.h>
#include <sys/syscall.h>
extern "C" int accept(int fd, struct sockaddr* a, socklen_t* l) { return (int)syscall(SYS_accept4, fd, a, l, 0); }
static void OnSys(int, siginfo_t* si, void* uc) {
    ucontext_t* u = (ucontext_t*)uc;
    char b[64]; int n = 0; b[n++] = 'S'; b[n++] = 'Y'; b[n++] = 'S'; b[n++] = ' ';
    int v = si ? si->si_syscall : -1; char t[12]; int k = 0; if (v == 0) t[k++] = '0'; while (v > 0 && k < 11) { t[k++] = '0' + v % 10; v /= 10; }
    while (k > 0) b[n++] = t[--k]; b[n++] = '\n';
    ssize_t r = write(2, b, n); (void)r;
#if defined(__aarch64__)
    u->uc_mcontext.regs[0] = (unsigned long long)(long long)-ENOSYS;
#endif
}
int main(int argc, char** argv) {
    std::string data, save, dns; int rpc = 0, port = 0; bool noStdin = false; bool lsd = false, noUpnp = false, noFallback = false; int maxPeers = 0, maxGlobal = 0;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i]; auto nx = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--data") data = nx(); else if (a == "--save") save = nx(); else if (a == "--rpc") rpc = atoi(nx().c_str()); else if (a == "--port") port = atoi(nx().c_str()); else if (a == "--dns") dns = nx(); else if (a == "--no-stdin") noStdin = true;
        else if (a == "--lsd") lsd = true;                      // local peer discovery (the app must hold a WifiManager.MulticastLock, otherwise Android drops the multicast packets)
        else if (a == "--no-upnp") noUpnp = true;               // skip UPnP / NAT-PMP port mapping (for example on mobile data)
        else if (a == "--no-dns-fallback") noFallback = true;   // never query public DNS / DoH directly, only BITTI_DNS
        else if (a == "--max-peers") maxPeers = atoi(nx().c_str()); else if (a == "--max-global") maxGlobal = atoi(nx().c_str());
    }
    if (data.empty() || rpc <= 0) { fprintf(stderr, "usage: libbitti --data DIR --save DIR --rpc PORT [--port N] [--dns a,b] [--no-stdin] [--lsd] [--no-upnp] [--no-dns-fallback] [--max-peers N] [--max-global N]\n"); return 2; }
    if (!dns.empty()) setenv("BITTI_DNS", dns.c_str(), 1);
    if (noFallback) setenv("BITTI_DNS_FALLBACK", "0", 1);
    if (noUpnp) setenv("BITTI_NO_UPNP", "1", 1);
    if (lsd) setenv("BITTI_LSD", "1", 1);
    { struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = OnSys; sa.sa_flags = SA_SIGINFO | SA_NODEFER; sigemptyset(&sa.sa_mask); sigaction(SIGSYS, &sa, nullptr); }
    { struct rlimit rl; if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur < rl.rlim_max) { rl.rlim_cur = rl.rlim_max < 4096 ? rl.rlim_max : 4096; setrlimit(RLIMIT_NOFILE, &rl); } } // many peers + piece files
    signal(SIGTERM, OnSig); signal(SIGINT, OnSig); signal(SIGPIPE, SIG_IGN);
    if (!eng::Start(FromUtf8(data))) fprintf(stderr, "engine start reported a problem\n");
    Settings s = eng::GetSettings();
    if (!save.empty()) s.downloadDir = FromUtf8(save);
    if (port > 0) s.port = port;
    // UPnP / NAT-PMP stay ON unless --no-upnp (the engine times them out by itself and runs them on their own threads); LSD is off unless --lsd
    s.dht = true; s.pex = true; s.utp = true; s.addPublicTrackers = true;
    if (maxPeers > 0) s.maxPeersPerTorrent = maxPeers; if (maxGlobal > 0) s.maxPeersGlobal = maxGlobal; if (maxGlobal <= 0 && s.maxPeersGlobal > 600) s.maxPeersGlobal = 600; // phones: a modest default; the user can ask for more
    s.trayOnClose = false; s.preventSleep = false; s.motw = false; s.askOnAdd = false; s.notify = false;
    s.rpcEnabled = true; s.rpcPort = rpc; s.rpcLan = false; s.streamLan = false;
    eng::SetSettings(s);
    std::string key = eng::RpcApiKey(false);
    { FILE* f = fopen((data + "/rpc.key").c_str(), "w"); if (f) { fchmod(fileno(f), 0600); fputs(key.c_str(), f); fclose(f); } }
    eng::ServicesApply();
    printf("READY %ls\n", eng::RpcStatus().c_str()); fflush(stdout);
    while (!g_stop) {
        pollfd pf = { 0, POLLIN, 0 };
        int r = noStdin ? (usleep(500000), 0) : poll(&pf, 1, 500);
        if (r > 0 && (pf.revents & (POLLHUP | POLLERR))) break;
        if (r > 0 && (pf.revents & POLLIN)) { char b[256]; ssize_t k = read(0, b, sizeof b); if (k == 0) break; }
        std::wstring a, b; while (eng::PopEvent(a, b)) { printf("EVENT\t%ls\t%ls\n", a.c_str(), b.c_str()); fflush(stdout); }
    }
    eng::Stop(); printf("BYE\n"); fflush(stdout);
    _exit(0); // everything is saved; lookups and announces may still be running and must not see the global tables being torn down
}
