// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_disk.cpp - disk worker thread: piece hashing + writes off the network thread (bounded queue)
#include "internal.h"
#include <chrono>

void CloseFiles(std::map<int, HANDLE>& fh) { for (auto& kv : fh) CloseHandle(kv.second); fh.clear(); }

static HANDLE OpenStorageFile(const Storage& st, std::map<int, HANDLE>& fh, int i, bool write) {
    auto it = fh.find(i); if (it != fh.end()) return it->second;
    if (fh.size() > 48) CloseFiles(fh);
    const std::wstring& path = st.files[i].path;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE && !write)
        h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE && write) {
        size_t sl = path.find_last_of(L'\\'); if (sl != std::wstring::npos) MakeDirs(path.substr(0, sl));
        h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD br; DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &br, nullptr); }
    }
    if (h == INVALID_HANDLE_VALUE) return h;
    fh[i] = h; return h;
}

// read or write len bytes at torrent offset off. Returns false on any failure.
bool StorageIO(const Storage& st, std::map<int, HANDLE>& fh, int64_t off, char* buf, int64_t len, bool write) {
    int64_t end = off + len;
    // binary search the first file that ends after off
    size_t lo = 0, hi = st.files.size();
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (st.files[mid].off + st.files[mid].len <= off) lo = mid + 1; else hi = mid; }
    for (size_t i = lo; i < st.files.size() && off < end; i++) {
        const StorageFile& f = st.files[i];
        if (f.off + f.len <= off || f.len == 0) continue;
        if (f.off >= end) break;
        int64_t a = std::max(off, f.off), b = std::min(end, f.off + f.len);
        char* p = buf + (a - (end - len));
        if (f.pad) { if (!write) memset(p, 0, (size_t)(b - a)); continue; }
        HANDLE h = OpenStorageFile(st, fh, (int)i, write);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER li; li.QuadPart = a - f.off; if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return false;
        int64_t n = b - a;
        while (n > 0) {
            DWORD chunk = (DWORD)std::min<int64_t>(n, 1 << 24), done = 0;
            BOOL ok = write ? WriteFile(h, p, chunk, &done, nullptr) : ReadFile(h, p, chunk, &done, nullptr);
            if (!ok || done == 0) return false;
            p += done; n -= done;
        }
    }
    return true;
}

// ---------------------------------------------------------------- worker
struct DiskJob { int tid; int type; std::shared_ptr<Storage> st; int piece; int64_t off; std::vector<uint8_t> data; bytes hash; };
static CRITICAL_SECTION g_dcs; static CONDITION_VARIABLE g_dcv;
static std::deque<DiskJob*> g_dq; static std::deque<DiskResult> g_dres;
static int64_t g_dqBytes = 0; static bool g_dstop = false, g_dbusy = false, g_dinit = false; static HANDLE g_dthread = nullptr;

static std::map<int, std::map<int, HANDLE>> g_dhandles; // owned by the worker (or by the caller once it stopped)
// WP0: job statistics (guarded by g_dcs): written bytes, job count, running average and 10 s maximum of the job time in ms
static int64_t g_dWritten = 0, g_dJobs = 0; static double g_dAvgMs = 0, g_dMaxMs = 0; static u64 g_dMaxAt = 0;
static inline double DiskNowMs() { return (double)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0; }
static DiskResult RunJob(DiskJob* j) {
    DiskResult r; r.tid = j->tid; r.type = j->type; r.piece = j->piece; r.len = (int64_t)j->data.size();
    if (j->type == DJ_CLOSE) {
        auto it = g_dhandles.find(j->tid); if (it != g_dhandles.end()) { CloseFiles(it->second); g_dhandles.erase(it); }
    } else {
        if (j->type == DJ_PIECE && (j->hash.size() == 36 ? !V2Check(j->data.data(), j->data.size(), j->hash) : Sha1Of(j->data.data(), j->data.size()) != j->hash)) r.status = 1;
        else if (!StorageIO(*j->st, g_dhandles[j->tid], j->off, (char*)j->data.data(), (int64_t)j->data.size(), true)) { r.status = 2; r.err = GetLastError(); }
    }
    return r;
}
static DWORD WINAPI DiskThread(LPVOID) {
    for (;;) {
        EnterCriticalSection(&g_dcs);
        while (g_dq.empty() && !g_dstop) SleepConditionVariableCS(&g_dcv, &g_dcs, 1000);
        if (g_dq.empty() && g_dstop) { LeaveCriticalSection(&g_dcs); break; }
        DiskJob* j = g_dq.front(); g_dq.pop_front(); g_dbusy = true;
        LeaveCriticalSection(&g_dcs);
        double t0 = DiskNowMs(); DiskResult r = RunJob(j); double ms = DiskNowMs() - t0;
        EnterCriticalSection(&g_dcs);
        g_dqBytes -= (int64_t)j->data.size(); g_dres.push_back(r); g_dbusy = false;
        if (j->type != DJ_CLOSE) { g_dJobs++; if (r.status == 0) g_dWritten += (int64_t)j->data.size(); g_dAvgMs = g_dJobs == 1 ? ms : g_dAvgMs * 0.95 + ms * 0.05; u64 nw = NowMs(); if (ms > g_dMaxMs || nw - g_dMaxAt > 10000) { g_dMaxMs = ms; g_dMaxAt = nw; } }
        LeaveCriticalSection(&g_dcs);
        delete j;
    }
    for (auto& kv : g_dhandles) CloseFiles(kv.second);
    g_dhandles.clear();
    return 0;
}

void DiskStart() {
    if (!g_dinit) { InitializeCriticalSection(&g_dcs); InitializeConditionVariable(&g_dcv); g_dinit = true; }
    g_dstop = false;
    g_dthread = CreateThread(nullptr, 0, DiskThread, nullptr, 0, nullptr);
}
// drains the queue (all pending writes complete) and stops the worker
void DiskStop() {
    if (!g_dthread) return;
    EnterCriticalSection(&g_dcs); g_dstop = true; WakeAllConditionVariable(&g_dcv); LeaveCriticalSection(&g_dcs);
    WaitForSingleObject(g_dthread, 120000); CloseHandle(g_dthread); g_dthread = nullptr;
    for (auto& kv : g_dhandles) CloseFiles(kv.second); // synchronous jobs after this reopen as needed
    g_dhandles.clear();
}
void DiskPost(int tid, int type, const std::shared_ptr<Storage>& st, int piece, int64_t off, std::vector<uint8_t>&& data, const bytes& hash) {
    DiskJob* j = new DiskJob; j->tid = tid; j->type = type; j->st = st; j->piece = piece; j->off = off; j->data.swap(data); j->hash = hash;
    if (!g_dthread) { // worker stopped (shutdown): do it synchronously
        DiskResult r = RunJob(j); delete j;
        if (r.tid == tid) { auto it = g_dhandles.find(tid); if (it != g_dhandles.end()) { CloseFiles(it->second); g_dhandles.erase(it); } } // don't keep handles open after shutdown
        EnterCriticalSection(&g_dcs); g_dres.push_back(r); LeaveCriticalSection(&g_dcs); return;
    }
    EnterCriticalSection(&g_dcs); g_dqBytes += (int64_t)j->data.size(); g_dq.push_back(j); WakeConditionVariable(&g_dcv); LeaveCriticalSection(&g_dcs);
}
bool DiskPopResult(DiskResult& r) {
    EnterCriticalSection(&g_dcs); bool ok = !g_dres.empty(); if (ok) { r = g_dres.front(); g_dres.pop_front(); } LeaveCriticalSection(&g_dcs); return ok;
}
void DiskStats(DiskStatsT& s) { EnterCriticalSection(&g_dcs); s.written = g_dWritten; s.jobs = g_dJobs; s.queued = g_dqBytes; s.avgMs = g_dAvgMs; s.maxMs = (NowMs() - g_dMaxAt > 10000) ? 0 : g_dMaxMs; LeaveCriticalSection(&g_dcs); }
int64_t DiskQueuedBytes() { EnterCriticalSection(&g_dcs); int64_t n = g_dqBytes; LeaveCriticalSection(&g_dcs); return n; }
bool DiskIdle() { EnterCriticalSection(&g_dcs); bool idle = g_dq.empty() && !g_dbusy; LeaveCriticalSection(&g_dcs); return idle; }
