// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// Unit tests of the pure functions in engine_insight.cpp
#include "internal.h"
static int bad = 0, good = 0;
static void Check(const char* n, bool c) { printf("%s %s\n", c ? "PASS" : "FAIL", n); if (c) good++; else bad++; }
int main() {
    int o[24] = {}, f[24] = {};
    Check("diary: no data, no claim", DiaryForecast(o, f, 0, 12).empty());
    for (int i = 0; i < 24; i++) o[i] = 7; Check("diary: two days is not enough", DiaryForecast(o, f, 2, 12).empty());
    Check("diary: never seen", DiaryForecast(o, f, 7, 12).find(L"No full copy seen in 168 hours") == 0);
    for (int i = 19; i < 23; i++) f[i] = 7;
    std::wstring w = DiaryForecast(o, f, 7, 12); Check("diary: finds the evening window", w.find(L"between 19:00 and 23:00") != std::wstring::npos && w.find(L"about 7 hours") != std::wstring::npos);
    Check("diary: window open now", DiaryForecast(o, f, 7, 21).find(L"open now") != std::wstring::npos);
    for (int i = 0; i < 24; i++) f[i] = 3 + (i * 7) % 2; Check("diary: random gives no pattern", DiaryForecast(o, f, 7, 12).find(L"no clear pattern") != std::wstring::npos);
    for (int i = 0; i < 24; i++) f[i] = 7; Check("diary: always online", DiaryForecast(o, f, 7, 12).find(L"almost always") != std::wstring::npos);
    std::wstring x; uint8_t mz[64] = { 'M', 'Z', 0x90 }, mkv[64] = { 0x1A, 0x45, 0xDF, 0xA3, 1 }, mp4[64] = { 0, 0, 0, 0x20, 'f', 't', 'y', 'p' }, rar[64] = { 'R', 'a', 'r', '!', 0x1A }, txt[64] = "this is only some text, not a film at all......................", zero[64] = {}, id3[64] = { 'I', 'D', '3', 4 }, zip[64] = { 'P', 'K', 3, 4 };
    Check("fake: exe as mkv", HeadCheck(L"mkv", mz, 64, x) == 3); Check("fake: rar as mp4", HeadCheck(L"mp4", rar, 64, x) == 3); Check("fake: text as mkv", HeadCheck(L"mkv", txt, 64, x) == 2); Check("fake: zeros", HeadCheck(L"mkv", zero, 64, x) == 2);
    Check("real mkv", HeadCheck(L"mkv", mkv, 64, x) == 1); Check("real mp4", HeadCheck(L"mp4", mp4, 64, x) == 1); Check("real mp3", HeadCheck(L"mp3", id3, 64, x) == 1); Check("real epub", HeadCheck(L"epub", zip, 64, x) == 1);
    Check("no opinion on iso", HeadCheck(L"iso", mz, 64, x) == 0); Check("no opinion on 8 bytes", HeadCheck(L"mkv", mz, 8, x) == 0);
    Check("removable root", VolumeRoot(L"\\storage\\1A2B-3C4D\\Download\\x") == L"/storage/1A2B-3C4D"); Check("internal has no root", VolumeRoot(L"/data/user/0/x").empty());
    UpdateInfo u; std::string e, sha(64, 'A'), good_ = "{\"version\":\"2.1.0\",\"windows\":{\"url\":\"https://x/y.exe\",\"sha256\":\"" + sha + "\"}}";
    Check("update: newer is offered", ParseUpdate(good_, "windows", "2.0.0", u, e) && u.available && u.sha256 == std::string(64, 'a')); Check("update: same version is not", ParseUpdate(good_, "windows", "2.1.0", u, e) && !u.available); Check("update: 2.10 is newer than 2.9", ParseUpdate("{\"version\":\"2.10.0\",\"windows\":{\"url\":\"https://x\",\"sha256\":\"" + sha + "\"}}", "windows", "2.9.0", u, e) && u.available);
    Check("update: http link refused", ParseUpdate("{\"version\":\"3.0.0\",\"windows\":{\"url\":\"http://x\",\"sha256\":\"" + sha + "\"}}", "windows", "2.0.0", u, e) && !u.available); Check("update: no checksum refused", ParseUpdate("{\"version\":\"3.0.0\",\"windows\":{\"url\":\"https://x\",\"sha256\":\"zz\"}}", "windows", "2.0.0", u, e) && !u.available); Check("update: broken file", !ParseUpdate("<html>", "windows", "2.0.0", u, e)); Check("update: other platform", !ParseUpdate(good_, "android", "2.0.0", u, e));
    printf("\n%d passed, %d failed\n", good, bad); return bad ? 1 : 0;
}
