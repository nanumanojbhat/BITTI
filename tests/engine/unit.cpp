// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// Unit tests of the pure functions in engine_insight.cpp
#include "internal.h"
static int bad = 0, good = 0;
static void Check(const char* n, bool c) { printf("%s %s\n", c ? "PASS" : "FAIL", n); if (c) good++; else bad++; }
int main() {
    int o[96] = {}, f[96] = {}; auto all = [](int* v, int n) { for (int i = 0; i < 96; i++) v[i] = n; };
    Check("diary: no data, no claim", DiaryForecast(o, f, 0, 720, 0).empty());
    all(o, 7); Check("diary: two days is not enough", DiaryForecast(o, f, 2, 720, 0).empty());
    Check("diary: never seen", DiaryForecast(o, f, 7, 720, 0).find(L"No full copy seen in 168 hours") == 0);
    for (int i = 19 * 4; i < 23 * 4; i++) f[i] = 7;
    std::wstring w = DiaryForecast(o, f, 7, 720, 0); Check("diary: finds the evening window", w.find(L"between 19:00 and 23:00") != std::wstring::npos && w.find(L"about 7 hours") != std::wstring::npos);
    w = DiaryForecast(o, f, 7, 720, 330); Check("diary: India time (+5:30), same data", w.find(L"between 00:30 and 04:30") != std::wstring::npos && w.find(L"about 7 hours") != std::wstring::npos);
    w = DiaryForecast(o, f, 7, 720, 345); Check("diary: Nepal time (+5:45)", w.find(L"between 00:45 and 04:45") != std::wstring::npos);
    w = DiaryForecast(o, f, 7, 720, -300); Check("diary: New York time (-5:00)", w.find(L"between 14:00 and 18:00") != std::wstring::npos);
    Check("diary: minutes before the window", DiaryForecast(o, f, 7, 18 * 60 + 40, 0).find(L"about 20 minutes") != std::wstring::npos);
    Check("diary: window open now", DiaryForecast(o, f, 7, 21 * 60, 330).find(L"open now") != std::wstring::npos);
    { int o2[96], f2[96]; for (int i = 0; i < 96; i++) { bool on = i >= 72; o2[i] = on ? 14 : 0; f2[i] = i >= 80 && i < 96 ? 14 : 0; } w = DiaryForecast(o2, f2, 7, 720, 0); Check("diary: hours never watched do not hide the window", w.find(L"between 20:00 and 00:00") != std::wstring::npos); }
    { int h[24], g[24], o2[96], f2[96]; for (int i = 0; i < 24; i++) { h[i] = 7; g[i] = i >= 19 && i < 23 ? 7 : 0; } DiaryFromHours(h, g, 330, o2, f2); w = DiaryForecast(o2, f2, 7, 0, 330); Check("diary: an old file keeps its local window", w.find(L"between 19:00 and 23:00") != std::wstring::npos && w.find(L"28 of 28 hours") != std::wstring::npos); }
    for (int i = 0; i < 96; i++) f[i] = 3 + (i * 7) % 2; Check("diary: random gives no pattern", DiaryForecast(o, f, 7, 720, 0).find(L"no clear pattern") != std::wstring::npos);
    all(f, 7); Check("diary: always online", DiaryForecast(o, f, 7, 720, 0).find(L"almost always") != std::wstring::npos);
    Check("last copy: leechers together hold everything", OthersHoldAll({ 1, 2, 1 })); Check("last copy: one piece only we have", !OthersHoldAll({ 1, 0, 3 })); Check("last copy: nobody known", !OthersHoldAll({}));
    { std::wstring y; uint8_t msi[64] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 }, mac[64] = { 0xCF, 0xFA, 0xED, 0xFE }, fat[64] = { 0xCA, 0xFE, 0xBA, 0xBE }, sh[64] = "#!/bin/sh\nrm -rf x", webp[64] = { 'R', 'I', 'F', 'F', 1, 2, 3, 4, 'W', 'E', 'B', 'P' }, png[64] = { 0x89, 'P', 'N', 'G' };
      Check("fake: installer (MSI) as mkv", HeadCheck(L"mkv", msi, 64, y) == 3); Check("fake: Mac program as mkv", HeadCheck(L"mkv", mac, 64, y) == 3 && HeadCheck(L"mkv", fat, 64, y) == 3); Check("fake: script as mp4", HeadCheck(L"mp4", sh, 64, y) == 3); Check("fake: script as webp", HeadCheck(L"webp", sh, 20, y) == 3);
      Check("real webp", HeadCheck(L"webp", webp, 64, y) == 1); Check("png named jpg is harmless", HeadCheck(L"jpg", png, 64, y) == 1); }
    Check("magnet source: itorrents.org is refused in any spelling", KnownBadSource("https://itorrents.org/torrent/AA.torrent") && KnownBadSource("HTTP://WWW.iTorrents.ORG:80/x") && KnownBadSource("https://a:b@itorrents.org./x")); Check("magnet source: others are not", !KnownBadSource("https://example.org/itorrents.org") && !KnownBadSource("https://notitorrents.org/x") && !KnownBadSource("https://itorrents.org.example.com/x"));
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
