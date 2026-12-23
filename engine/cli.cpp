// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// cli.cpp - headless test harness for the engine
#include "engine.h"
#include <cstdio>
int wmain(int argc, wchar_t** argv);
#ifndef _WIN32
int main(int argc, char** argv) { std::vector<std::wstring> a; std::vector<wchar_t*> p; for (int i = 0; i < argc; i++) a.push_back(FromUtf8(argv[i])); for (auto& x : a) p.push_back(&x[0]); return wmain(argc, p.data()); }
#endif
int wmain(int argc, wchar_t** argv) {
    if (getenv("TOOL")) {
        std::string tool = getenv("TOOL"); std::wstring err;
        if (tool == "inspect") { wprintf(L"%ls", eng::InspectTorrent(argv[1]).c_str()); return 0; }
        if (tool == "verify") { volatile double pr = 0; wprintf(L"%ls", eng::VerifyTorrentData(argv[1], argv[2], &pr, nullptr).c_str()); return 0; }
        if (tool == "create") { volatile double pr = 0; bool ok = eng::CreateTorrentEx(argv[1], { "http://127.0.0.1:1/announce" }, "test", false, argc > 4 ? _wtoi(argv[4]) : 0, _wtoi(argv[3]), argv[2], &pr, nullptr, err); wprintf(L"create ok=%d err=%ls\n", (int)ok, err.c_str()); return ok ? 0 : 1; }
        if (tool == "edit") { std::vector<std::string> tr = { "http://new.example/announce" }; std::string cm = "edited"; bool pv = true; bool ok = eng::EditTorrent(argv[1], argv[2], &tr, &cm, nullptr, getenv("EDIT_PRIV") ? &pv : nullptr, nullptr, err); wprintf(L"edit ok=%d %ls\n", (int)ok, err.c_str()); return 0; }
        if (tool == "import") { if (!eng::Start(argv[1])) {} auto v = eng::ImportScan(argc > 2 ? argv[2] : L""); for (auto& i : v) wprintf(L"IMPORT [%ls] %ls | save=%ls | cat=%ls | %ls\n", i.client.c_str(), i.name.c_str(), i.savePath.c_str(), i.category.c_str(), i.torrentPath.c_str()); wprintf(L"count=%d\n", (int)v.size()); eng::Stop(); return 0; }
    }
    if (getenv("SRCH")) { eng::Start(argv[1]); std::vector<SearchProvider> v; SearchProvider a; a.name = L"T-json"; a.url = FromUtf8(std::string(getenv("SRCH")) + "/j?q={q}"); a.kind = 0; a.itemsPath = L"data.items"; a.titleKey = L"name"; a.linkKey = L"magnet"; a.sizeKey = L"size"; a.seedKey = L"seeds"; a.enabled = true; v.push_back(a); SearchProvider b; b.name = L"T-rss"; b.url = FromUtf8(std::string(getenv("SRCH")) + "/r?q={q}"); b.kind = 1; b.enabled = true; v.push_back(b); eng::SetSearchProviders(v); std::wstring e; auto h = eng::Search(L"open data", e); for (auto& x : h) wprintf(L"HIT [%ls] %ls | url=%ls | magnet=%ls | size=%ls | seeds=%d\n", x.provider.c_str(), x.title.c_str(), x.url.c_str(), x.magnet.c_str(), x.size.c_str(), x.seeders); wprintf(L"search err=[%ls]\n", e.c_str()); eng::Stop(); return 0; }
    if (argc < 4) { wprintf(L"usage: cli <datadir> <savedir> <torrent|magnet> [seconds] [port]\n"); return 1; }
    std::wstring data = argv[1], save = argv[2], src = argv[3]; int secs = argc > 4 ? _wtoi(argv[4]) : 60;
    if (!eng::Start(data)) { wprintf(L"start failed\n"); }
    if (argc > 5) { Settings s = eng::GetSettings(); s.port = _wtoi(argv[5]); s.upnp = false; eng::SetSettings(s); }
    if (getenv("SETX")) { Settings s = eng::GetSettings(); std::string v = getenv("SETX"); size_t p = 0; while (p < v.size()) { size_t e = v.find(';', p); if (e == std::string::npos) e = v.size(); std::string kv = v.substr(p, e - p); size_t q = kv.find('='); if (q != std::string::npos) s.x[kv.substr(0, q)] = kv.substr(q + 1); p = e + 1; } eng::SetSettings(s); }
    if (getenv("DLDIR")) { Settings s = eng::GetSettings(); s.downloadDir = FromUtf8(getenv("DLDIR")); eng::SetSettings(s); }
    if (getenv("DLLIM")) { Settings s = eng::GetSettings(); s.dlLimit = atoi(getenv("DLLIM")); eng::SetSettings(s); }
    if (getenv("IPFILTER")) { std::wstring e; int n = eng::LoadIpFilter(FromUtf8(getenv("IPFILTER")), &e); wprintf(L"ipfilter ranges=%d count=%d err=%ls\n", n, eng::IpFilterCount(), e.c_str()); }
    if (getenv("RPCPORT")) { Settings s = eng::GetSettings(); s.rpcEnabled = true; s.rpcPort = atoi(getenv("RPCPORT")); eng::SetSettings(s); eng::RpcSetPassword(L"admin", L"s3cret-pw"); eng::SetSettings(eng::GetSettings()); wprintf(L"rpc start=%d %ls\n", (int)eng::RpcStart(), eng::RpcStatus().c_str()); wprintf(L"APIKEY=%ls\n", FromUtf8(eng::RpcApiKey(false)).c_str()); fflush(stdout); }
    std::wstring err; int id = 0;
    if (src != L"-") {
        if (src.compare(0, 7, L"magnet:") == 0) id = eng::AddMagnet(ToUtf8(src), save, false, err);
        else id = eng::AddTorrentFile(src, save, false, err);
        wprintf(L"added id=%d err=%ls\n", id, err.c_str());
    }
    if (getenv("XPE") && id > 0) wprintf(L"xpe %d\n", (int)eng::AddPeer(id, getenv("XPE")));
    int id2 = 0;
    if (getenv("ADD2")) { std::wstring e2; id2 = eng::AddTorrentFile(FromUtf8(getenv("ADD2")), getenv("SAVE2") ? FromUtf8(getenv("SAVE2")) : save, false, e2); wprintf(L"added2 id=%d err=%ls\n", id2, e2.c_str()); }
    if (getenv("XSCAN") && id2 > 0) wprintf(L"crossseed=%d\n", eng::CrossSeedScan(id2));
    if (getenv("EXCL") && id > 0) wprintf(L"exclude=%d\n", eng::SetExcludeRegex(id, FromUtf8(getenv("EXCL"))));
    if (getenv("RULE")) { int st, ac, ai; double mr; char arg[300] = ""; if (sscanf(getenv("RULE"), "%d,%lf,%d,%d,%299[^\n]", &st, &mr, &ac, &ai, arg) >= 4) { Rule r; r.name = L"test"; r.state = st; r.minRatio = mr; r.action = ac; r.argInt = ai; r.arg = FromUtf8(arg); std::vector<Rule> v; v.push_back(r); eng::SetRules(v); wprintf(L"rule set\n"); } }
    if (getenv("SRC2")) { std::wstring e2; id2 = eng::AddMagnet(getenv("SRC2"), save, true, e2); if (getenv("AFTER")) wprintf(L"startAfter ok=%d\n", (int)eng::SetStartAfter(id2, id)); eng::Resume(id2); if (getenv("CYCLE")) wprintf(L"cycle rejected=%d\n", (int)!eng::SetStartAfter(id, id2)); }
    if (getenv("IRCGO")) { wprintf(L"irc start=%d\n", (int)eng::IrcStart()); }
    if (getenv("EXTENG") && id > 0) { std::wstring ee; int w = atoi(getenv("EXTENG")); wprintf(L"extengine avail=%d add=%d err=%ls\n", (int)eng::ExternalEngineAvailable(w), eng::ExternalEngineAdd(w, id, ee), ee.c_str()); }
    if (getenv("SELFTEST")) { extern bool Sha256SelfTest(); wprintf(L"sha256 selftest=%d\n", (int)Sha256SelfTest()); }
    unsigned long long t0 = GetTickCount64();
    for (int i = 0; i < secs; i++) {
        bool done = false;
        for (int k = 0; k < 20 && !done; k++) { Sleep(50); if (argc > 6) { std::vector<TorrentSnap> v; eng::GetList(v); if (!v.empty() && v[0].state == TS_SEEDING) done = true; } }
        std::vector<TorrentSnap> v; eng::GetList(v); EngineStats st = eng::GetStats();
        if (getenv("SRC2")) for (auto& t : v) wprintf(L"   T%d st=%d %.0f%% after=%d waiting=%d src=%ls\n", t.id, t.state, t.progress * 100, t.startAfter, (int)t.waitingOnOther, t.source.c_str());
        if (getenv("SHOWAUTO")) for (auto& t : v) wprintf(L"   A%d st=%d %.0f%% merged=%d vault=%d wf=%ls save=%ls\n", t.id, t.state, t.progress * 100, t.mergedWith, (int)t.vaulted, t.wfStatus.c_str(), t.savePath.c_str());
        for (auto& t : v) wprintf(L"[%2d] st=%d %5.1f%% dl=%.0f ul=%.0f peers=%d seeds=%d meta=%d chk=%.2f up=%lld err=%ls dht=%d port=%d %ls\n", i, t.state, t.progress * 100, t.dlRate, t.ulRate, t.peers, t.seeds, t.hasMeta, t.checkProgress, (long long)t.uploaded, t.error.c_str(), st.dhtNodes, st.port, t.name.c_str());
        fflush(stdout);
        if (getenv("MOVETO") && i == atoi(getenv("MOVEAT") ? getenv("MOVEAT") : "2") && !v.empty()) wprintf(L"move -> %d\n", (int)eng::MoveStorage(v[0].id, FromUtf8(getenv("MOVETO"))));
        if (getenv("MOVETO") && !v.empty() && (v[0].moving || !v[0].error.empty())) wprintf(L"  moving=%d prog=%.2f save=%ls\n", (int)v[0].moving, v[0].moveProgress, v[0].savePath.c_str());
        if (getenv("IRCGO")) { wprintf(L"   IRC: %ls\n", eng::IrcStatus().c_str()); if (i == secs - 1) for (auto& l : eng::IrcLog()) wprintf(L"   IRCLOG: %ls\n", l.c_str()); }
        std::wstring a, b; while (eng::PopEvent(a, b)) wprintf(L"EVENT %ls: %ls\n", a.c_str(), b.c_str());
        if (argc > 6 && !v.empty() && v[0].state == TS_SEEDING) { double el = (GetTickCount64() - t0) / 1000.0; wprintf(L"DONE in %.2f s (%.1f MB/s avg)\n", el, v[0].totalSize / 1e6 / el); break; }
    }
    std::vector<TrackerSnap> tr; std::vector<TorrentSnap> v; eng::GetList(v);
    if (!v.empty()) { eng::GetTrackers(v[0].id, tr); for (auto& t : tr) wprintf(L"tracker %ls: %ls peers=%d\n", t.url.c_str(), t.status.c_str(), t.peersGot); }
    eng::Stop();
    return 0;
}
