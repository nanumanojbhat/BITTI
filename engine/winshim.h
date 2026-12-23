// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// winshim.h - minimal Win32 surface on Linux, ONLY for running the engine test harness natively.
// Never part of the shipped Windows build.
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <strings.h>
#include <signal.h>
#include <algorithm>
#define MAX_PATH 260

typedef uint32_t DWORD; typedef int BOOL; typedef uint8_t BYTE; typedef uint16_t WORD; typedef long LONG; typedef unsigned long u_long; typedef unsigned short u_short;
typedef void* LPVOID; typedef intptr_t INT_PTR;
#define TRUE 1
#define FALSE 0
#define WINAPI
#define CP_UTF8 65001
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket close
#define ioctlsocket ioctl
#define WSAEWOULDBLOCK EWOULDBLOCK
static inline int WSAGetLastError() { return (errno == EAGAIN || errno == EINPROGRESS) ? EWOULDBLOCK : errno; }
struct WSADATA { int x; };
#define MAKEWORD(a, b) ((a) | ((b) << 8))
static inline int WSAStartup(int, WSADATA*) { signal(SIGPIPE, SIG_IGN); return 0; }
#define SO_EXCLUSIVEADDRUSE SO_REUSEADDR
#define IOC_VENDOR 0
#define _WSAIOW(a, b) 0
static inline int WSAIoctl(SOCKET, int, void*, DWORD, void*, DWORD, DWORD*, void*, void*) { return 0; }
#define select select_is_not_used_here__descriptors_may_be_above_1024
#define send(s, b, l, f) send(s, b, l, (f) | MSG_NOSIGNAL)
#include <signal.h>

struct LARGE_INTEGER { int64_t QuadPart; };
struct ULARGE_INTEGER { union { struct { DWORD LowPart, HighPart; }; uint64_t QuadPart; }; };
struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };

static inline uint64_t GetTickCount64() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }
static inline BOOL QueryPerformanceCounter(LARGE_INTEGER* q) { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); q->QuadPart = ts.tv_sec * 1000000000LL + ts.tv_nsec; return 1; }
static inline DWORD GetCurrentProcessId() { return (DWORD)getpid(); }
static inline void Sleep(DWORD ms) { usleep(ms * 1000); }
static inline void GetSystemTimeAsFileTime(FILETIME* ft) { uint64_t t = ((uint64_t)time(nullptr) + 11644473600ULL) * 10000000ULL; ft->dwLowDateTime = (DWORD)t; ft->dwHighDateTime = (DWORD)(t >> 32); }
static inline void GetLocalTime(SYSTEMTIME* s) { time_t t = time(nullptr); tm m; localtime_r(&t, &m); s->wYear = m.tm_year + 1900; s->wMonth = m.tm_mon + 1; s->wDayOfWeek = m.tm_wday; s->wDay = m.tm_mday; s->wHour = m.tm_hour; s->wMinute = m.tm_min; s->wSecond = m.tm_sec; s->wMilliseconds = 0; }

// ------------------------------------------------ strings (wchar_t is UTF-32 here)
static inline int WideCharToMultiByte(int, int, const wchar_t* w, int n, char* out, int cap, void*, void*) {
    std::string s;
    for (int i = 0; i < n; i++) { uint32_t c = (uint32_t)w[i];
        if (c < 0x80) s += (char)c; else if (c < 0x800) { s += (char)(0xC0 | c >> 6); s += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { s += (char)(0xE0 | c >> 12); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
        else { s += (char)(0xF0 | c >> 18); s += (char)(0x80 | ((c >> 12) & 63)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); } }
    if (out) memcpy(out, s.data(), std::min<size_t>(s.size(), cap));
    return (int)s.size();
}
static inline int MultiByteToWideChar(int, int, const char* s, int n, wchar_t* out, int cap) {
    std::vector<wchar_t> w; const unsigned char* p = (const unsigned char*)s; int i = 0;
    while (i < n) { uint32_t c = p[i]; int extra = 0;
        if (c < 0x80) {} else if ((c >> 5) == 6) { c &= 31; extra = 1; } else if ((c >> 4) == 14) { c &= 15; extra = 2; } else if ((c >> 3) == 30) { c &= 7; extra = 3; } else return 0;
        if (i + extra >= n + (extra ? 0 : 1) && extra) return 0;
        for (int k = 1; k <= extra; k++) { if ((p[i + k] >> 6) != 2) return 0; c = (c << 6) | (p[i + k] & 63); }
        w.push_back((wchar_t)c); i += 1 + extra; }
    if (out) memcpy(out, w.data(), std::min<size_t>(w.size(), cap) * sizeof(wchar_t));
    return (int)w.size();
}
#define _wcsicmp wcscasecmp
#define _strnicmp strncasecmp
#define _strtoi64 strtoll
#define _wtoi(s) ((int)wcstol(s, nullptr, 10))
static inline std::string ShimPath(const wchar_t* w) {
    std::wstring s(w); if (s.compare(0, 4, L"\\\\?\\") == 0) s = s.substr(4);
    if (s.size() > 2 && s[1] == L':') s = s.substr(2); // "Z:\tmp" -> "\tmp"
    for (auto& c : s) if (c == L'\\') c = L'/';
    char buf[8192]; int n = WideCharToMultiByte(0, 0, s.c_str(), (int)s.size(), buf, sizeof buf - 1, 0, 0); buf[n] = 0; return buf;
}

// ------------------------------------------------ handles
struct ShimObj { int type; int fd; pthread_t th; DIR* dir; std::string dirPath, pattern; };
typedef ShimObj* HANDLE;
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
static thread_local DWORD t_lastErr = 0;
static inline DWORD GetLastError() { return t_lastErr; }
#define ERROR_DISK_FULL 112
#define ERROR_NOT_SAME_DEVICE 17
#define ERROR_FILE_EXISTS 80
#define ERROR_HANDLE_DISK_FULL 39
#define ERROR_ALREADY_EXISTS 183
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_SHARE_DELETE 4
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_HIDDEN 2
#define FILE_ATTRIBUTE_SYSTEM 4
#define FILE_FLAG_SEQUENTIAL_SCAN 0
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_BEGIN 0
#define FSCTL_SET_SPARSE 0
#define MOVEFILE_REPLACE_EXISTING 1
#define MOVEFILE_WRITE_THROUGH 8
static inline HANDLE CreateFileW(const wchar_t* path, DWORD acc, DWORD, void*, DWORD disp, DWORD, void*) {
    std::string p = ShimPath(path); int fl = (acc & GENERIC_WRITE) ? O_RDWR : O_RDONLY;
    if (disp == CREATE_ALWAYS) fl |= O_CREAT | O_TRUNC; else if (disp == OPEN_ALWAYS) fl |= O_CREAT;
    int fd = open(p.c_str(), fl, 0644); if (fd < 0) { t_lastErr = errno; return INVALID_HANDLE_VALUE; }
    ShimObj* o = new ShimObj(); o->type = 1; o->fd = fd; return o;
}
static inline BOOL CloseHandle(HANDLE h) { if (!h || h == INVALID_HANDLE_VALUE) return 0; if (h->type == 1) close(h->fd); if (h->type == 2) pthread_detach(h->th); delete h; return 1; }
static inline BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* s) { struct stat st; fstat(h->fd, &st); s->QuadPart = st.st_size; return 1; }
static inline BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER li, void*, int) { return lseek(h->fd, li.QuadPart, SEEK_SET) >= 0; }
static inline BOOL ReadFile(HANDLE h, void* b, DWORD n, DWORD* r, void*) { ssize_t k = read(h->fd, b, n); if (k < 0) { t_lastErr = errno; return 0; } *r = (DWORD)k; return 1; }
static inline BOOL WriteFile(HANDLE h, const void* b, DWORD n, DWORD* r, void*) { ssize_t k = write(h->fd, b, n); if (k < 0) { t_lastErr = errno == ENOSPC ? ERROR_DISK_FULL : errno; return 0; } *r = (DWORD)k; return 1; }
static inline BOOL FlushFileBuffers(HANDLE) { return 1; }
static inline BOOL DeviceIoControl(HANDLE, int, void*, int, void*, int, DWORD*, void*) { return 1; }
static inline BOOL DeleteFileW(const wchar_t* p) { return unlink(ShimPath(p).c_str()) == 0; }
static inline BOOL MoveFileExW(const wchar_t* a, const wchar_t* b, int) { if (rename(ShimPath(a).c_str(), ShimPath(b).c_str()) == 0) return 1; t_lastErr = errno == EXDEV ? ERROR_NOT_SAME_DEVICE : errno; return 0; }
static inline BOOL CreateDirectoryW(const wchar_t* p, void*) { return mkdir(ShimPath(p).c_str(), 0755) == 0; }
static inline BOOL RemoveDirectoryW(const wchar_t* p) { return rmdir(ShimPath(p).c_str()) == 0; }

#include <sys/statvfs.h>
static inline BOOL GetDiskFreeSpaceExW(const wchar_t* p, ULARGE_INTEGER* f, void*, void*) { struct statvfs v; if (statvfs(ShimPath(p).c_str(), &v)) return 0; f->QuadPart = (unsigned long long)v.f_bavail * v.f_frsize; return 1; }
static inline DWORD GetFileAttributesW(const wchar_t* p) { struct stat st; if (stat(ShimPath(p).c_str(), &st)) return INVALID_FILE_ATTRIBUTES; return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL; }
struct WIN32_FILE_ATTRIBUTE_DATA { DWORD dwFileAttributes; DWORD nFileSizeHigh, nFileSizeLow; FILETIME ftLastWriteTime; };
#define GetFileExInfoStandard 0
static inline BOOL GetFileAttributesExW(const wchar_t* p, int, WIN32_FILE_ATTRIBUTE_DATA* d) { struct stat st; if (stat(ShimPath(p).c_str(), &st)) return 0; d->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0; d->nFileSizeHigh = (DWORD)(st.st_size >> 32); d->nFileSizeLow = (DWORD)st.st_size; { uint64_t ft = ((uint64_t)st.st_mtime + 11644473600ULL) * 10000000ULL; d->ftLastWriteTime.dwLowDateTime = (DWORD)ft; d->ftLastWriteTime.dwHighDateTime = (DWORD)(ft >> 32); } return 1; }
static inline DWORD GetEnvironmentVariableW(const wchar_t*, wchar_t*, DWORD) { return 0; }
struct WIN32_FIND_DATAW { DWORD dwFileAttributes; DWORD nFileSizeHigh, nFileSizeLow; wchar_t cFileName[260]; };
static inline bool ShimMatch(const std::string& pat, const char* n) {
    if (pat == "*") return true; if (pat[0] == '*') { std::string suf = pat.substr(1); size_t l = strlen(n); return l >= suf.size() && strcmp(n + l - suf.size(), suf.c_str()) == 0; } return pat == n;
}
static inline BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW* fd) {
    while (dirent* e = readdir(h->dir)) {
        if (!ShimMatch(h->pattern, e->d_name)) continue;
        std::string full = h->dirPath + "/" + e->d_name; struct stat st; stat(full.c_str(), &st);
        fd->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0; fd->nFileSizeHigh = (DWORD)(st.st_size >> 32); fd->nFileSizeLow = (DWORD)st.st_size;
        int n = MultiByteToWideChar(0, 0, e->d_name, (int)strlen(e->d_name), fd->cFileName, 259); fd->cFileName[n] = 0; return 1;
    }
    return 0;
}
static inline HANDLE FindFirstFileW(const wchar_t* spec, WIN32_FIND_DATAW* fd) {
    std::string p = ShimPath(spec); size_t sl = p.rfind('/'); std::string dir = p.substr(0, sl), pat = p.substr(sl + 1);
    DIR* d = opendir(dir.c_str()); if (!d) return INVALID_HANDLE_VALUE;
    ShimObj* o = new ShimObj(); o->type = 3; o->dir = d; o->dirPath = dir; o->pattern = pat;
    if (!FindNextFileW(o, fd)) { closedir(d); delete o; return INVALID_HANDLE_VALUE; } return o;
}
static inline BOOL FindClose(HANDLE h) { closedir(h->dir); delete h; return 1; }

// ------------------------------------------------ threads / sync
typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
struct ShimThreadArg { LPTHREAD_START_ROUTINE f; LPVOID a; };
static inline void* ShimThreadMain(void* x) { ShimThreadArg* t = (ShimThreadArg*)x; t->f(t->a); delete t; return nullptr; }
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0
static inline HANDLE CreateThread(void*, size_t, LPTHREAD_START_ROUTINE f, LPVOID a, DWORD, DWORD*) {
    ShimObj* o = new ShimObj(); o->type = 2; ShimThreadArg* t = new ShimThreadArg{f, a};
    pthread_create(&o->th, nullptr, ShimThreadMain, t); return o;
}
static inline DWORD WaitForSingleObject(HANDLE h, DWORD) { if (h && h->type == 2) { pthread_join(h->th, nullptr); h->type = 0; } return 0; }
struct CRITICAL_SECTION { pthread_mutex_t m; };
static inline void InitializeCriticalSection(CRITICAL_SECTION* c) { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&c->m, &a); }
static inline void EnterCriticalSection(CRITICAL_SECTION* c) { pthread_mutex_lock(&c->m); }
static inline void LeaveCriticalSection(CRITICAL_SECTION* c) { pthread_mutex_unlock(&c->m); }
struct CONDITION_VARIABLE { pthread_cond_t c; };
static inline void InitializeConditionVariable(CONDITION_VARIABLE* v) { pthread_cond_init(&v->c, nullptr); }
static inline BOOL SleepConditionVariableCS(CONDITION_VARIABLE* v, CRITICAL_SECTION* cs, DWORD ms) {
    timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += ms / 1000; ts.tv_nsec += (ms % 1000) * 1000000L; if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    return pthread_cond_timedwait(&v->c, &cs->m, &ts) == 0;
}
static inline void WakeConditionVariable(CONDITION_VARIABLE* v) { pthread_cond_signal(&v->c); }
static inline void WakeAllConditionVariable(CONDITION_VARIABLE* v) { pthread_cond_broadcast(&v->c); }

// ------------------------------------------------ shell
struct SHFILEOPSTRUCTW { void* hwnd; int wFunc; const wchar_t* pFrom; const wchar_t* pTo; int fFlags; };
#define FO_DELETE 3
#define FOF_ALLOWUNDO 0x40
#define FOF_NOCONFIRMATION 0x10
#define FOF_SILENT 4
#define FOF_NOERRORUI 0x400
static inline int SHFileOperationW(SHFILEOPSTRUCTW* op) { std::string cmd = "rm -rf '" + ShimPath(op->pFrom) + "'"; return system(cmd.c_str()); }
