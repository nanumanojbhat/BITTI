// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_center.inc - included by gui_modals.cpp (shares its widgets): Settings pages 6-13, the search dialog and the torrent tools dialog.
// Pages: 6 Privacy & VPN, 7 Automation, 8 Lifecycle rules, 9 Vault & import, 10 Remote & streaming, 11 Search sources, 12 IRC announce, 13 Power & engines.

static const int CENTER_FIRST = 6, CENTER_LAST = 13;
static std::vector<std::wstring> SplitLinesW(const std::wstring& s) {
    std::vector<std::wstring> v; size_t p = 0;
    while (p <= s.size()) { size_t e = s.find_first_of(L"\r\n", p); std::wstring l = s.substr(p, e == std::wstring::npos ? std::wstring::npos : e - p); p = e == std::wstring::npos ? s.size() + 1 : e + 1;
        while (!l.empty() && iswspace(l.back())) l.pop_back(); size_t a = 0; while (a < l.size() && iswspace(l[a])) a++; l = l.substr(a); if (!l.empty()) v.push_back(l); }
    return v;
}
static std::wstring Trim(std::wstring s) { while (!s.empty() && iswspace(s.back())) s.pop_back(); size_t a = 0; while (a < s.size() && iswspace(s[a])) a++; return s.substr(a); }
static std::wstring JoinLines(const std::vector<std::wstring>& v) { std::wstring o; for (auto& l : v) { if (!o.empty()) o += L"\r\n"; o += l; } return o; }
static bool XOn(const Settings& S, const char* k, bool def = false) { return S.XBool(k, def); }
static void XFlip(Settings& S, const char* k, bool def = false) { S.XSet(k, S.XBool(k, def) ? 0 : 1); }
static void MakePassword(int id, const std::wstring& text) { HWND h = MakeEdit(id, text); SendMessageW(h, EM_SETPASSWORDCHAR, 0x2022, 0); }
static void Para(float x, float y, float w, float h, const std::wstring& s, UINT32 col = C::faint) { D::Text(s, RW(x, y, w, h), col, 11.5f, 400, D::LEFT, 1.f, true); }
static void PostToastW(const std::wstring& s) { std::wstring* p = new std::wstring(s); if (!PostMessageW(g_hwnd, WM_APP + 14, 0, (LPARAM)p)) delete p; }

// ------------------------------------------------------------- shared state
static std::wstring g_leakText; static volatile LONG g_leakBusy = 0, g_leakDone = 0;
static std::vector<eng::AdapterInfo> g_adapters;
static std::vector<Rule> g_rulesParsed; static bool g_rulesDirty = false; static std::wstring g_rulesErr;
static std::vector<SearchProvider> g_provParsed; static bool g_provDirty = false;
static std::wstring g_newRpcPw;
static std::vector<VaultItem> g_vault; static std::vector<ImportItem> g_imp; static bool g_impScanned = false;
static std::vector<SearchHit> g_hits; static std::wstring g_searchErr, g_lastQuery; static volatile LONG g_searchBusy = 0, g_searchDone = 0; static std::vector<SearchHit> g_hitsNew; static std::wstring g_searchErrNew;
// tools dialog
static std::wstring g_toolOut; static volatile LONG g_verBusy = 0, g_verDone = 0; static volatile double g_verProg = 0; static volatile bool g_verCancel = false; static std::wstring g_verOut;

// ------------------------------------------------------------- rules <-> text
static const wchar_t* ActName(int a) { static const wchar_t* n[] = { L"log", L"pause", L"remove", L"removedata", L"category", L"ulimit", L"move" }; return a >= 0 && a <= 6 ? n[a] : L"log"; }
static std::wstring RuleToText(const Rule& r) {
    std::wstring o = r.enabled ? L"" : L"!"; o += L"name=" + r.name; o += L"; state=" + std::wstring(r.state == 5 ? L"seeding" : (r.state == 7 ? L"stopped" : L"any"));
    wchar_t b[64]; if (r.minRatio > 0) { swprintf(b, 64, L"; ratio=%g", r.minRatio); o += b; } if (r.minSeedHours > 0) o += L"; hours=" + std::to_wstring(r.minSeedHours); if (r.minAgeDays > 0) o += L"; days=" + std::to_wstring(r.minAgeDays);
    if (r.minSizeMB > 0) o += L"; minmb=" + std::to_wstring(r.minSizeMB); if (r.maxSizeMB > 0) o += L"; maxmb=" + std::to_wstring(r.maxSizeMB);
    if (!r.category.empty()) o += L"; cat=" + r.category; if (!r.tracker.empty()) o += L"; tracker=" + r.tracker; if (!r.nameContains.empty()) o += L"; contains=" + r.nameContains;
    o += L"; action=" + std::wstring(ActName(r.action)); if (!r.arg.empty()) o += L"; arg=" + r.arg; else if (r.argInt > 0) o += L"; arg=" + std::to_wstring(r.argInt);
    return o;
}
static bool ParseRules(const std::wstring& text, std::vector<Rule>& out, std::wstring& err) {
    out.clear(); err.clear(); int ln = 0;
    for (auto& raw : SplitLinesW(text)) {
        ln++; if (raw[0] == L'#') continue; Rule r; std::wstring l = raw; if (l[0] == L'!') { r.enabled = false; l.erase(0, 1); }
        r.state = -1; r.action = 0; bool haveAct = false; size_t p = 0;
        while (p <= l.size()) {
            size_t e = l.find(L';', p); std::wstring kv = Trim(l.substr(p, e == std::wstring::npos ? std::wstring::npos : e - p)); p = e == std::wstring::npos ? l.size() + 1 : e + 1; if (kv.empty()) continue;
            size_t q = kv.find(L'='); if (q == std::wstring::npos) { err = L"Line " + std::to_wstring(ln) + L": expected key=value near \"" + kv + L"\""; return false; }
            std::wstring k = Trim(kv.substr(0, q)), v = Trim(kv.substr(q + 1)); for (auto& c : k) c = towlower(c); std::wstring lv = v; for (auto& c : lv) c = towlower(c);
            if (k == L"name") r.name = v; else if (k == L"state") r.state = lv == L"seeding" ? 5 : (lv == L"stopped" || lv == L"finished" ? 7 : -1);
            else if (k == L"ratio") r.minRatio = _wtof(v.c_str()); else if (k == L"hours") r.minSeedHours = _wtoi(v.c_str()); else if (k == L"days") r.minAgeDays = _wtoi(v.c_str());
            else if (k == L"minmb") r.minSizeMB = _wtoi(v.c_str()); else if (k == L"maxmb") r.maxSizeMB = _wtoi(v.c_str()); else if (k == L"cat") r.category = v; else if (k == L"tracker") r.tracker = v; else if (k == L"contains") r.nameContains = v;
            else if (k == L"arg") { r.arg = v; r.argInt = _wtoi(v.c_str()); }
            else if (k == L"action") { static const wchar_t* n[] = { L"log", L"pause", L"remove", L"removedata", L"category", L"ulimit", L"move" }; int a = -1; for (int i = 0; i < 7; i++) if (lv == n[i]) a = i; if (a < 0) { err = L"Line " + std::to_wstring(ln) + L": unknown action \"" + v + L"\" (log, pause, remove, removedata, category, ulimit, move)"; return false; } r.action = a; haveAct = true; }
            else { err = L"Line " + std::to_wstring(ln) + L": unknown key \"" + k + L"\""; return false; }
        }
        if (!haveAct) { err = L"Line " + std::to_wstring(ln) + L": action= is required"; return false; }
        if (r.name.empty()) r.name = L"Rule " + std::to_wstring(out.size() + 1);
        if (r.action == 4 && r.arg.empty()) { err = L"Line " + std::to_wstring(ln) + L": action=category needs arg=<category name>"; return false; }
        if (r.action == 6 && r.arg.empty()) { err = L"Line " + std::to_wstring(ln) + L": action=move needs arg=<folder>"; return false; }
        if (r.action == 5 && r.argInt <= 0) { err = L"Line " + std::to_wstring(ln) + L": action=ulimit needs arg=<KiB/s>"; return false; }
        if (r.action >= 2 && r.action <= 3 && r.minRatio <= 0 && r.minSeedHours <= 0 && r.minAgeDays <= 0) { err = L"Line " + std::to_wstring(ln) + L": a remove rule needs at least one of ratio=, hours= or days= so it cannot match every finished torrent"; return false; }
        out.push_back(r);
    }
    return true;
}
// ------------------------------------------------------------- search providers <-> text
static std::wstring ProvToText(const SearchProvider& p) { return p.name + L" | " + p.url + L" | " + (p.kind ? L"rss" : L"json") + L" | " + p.itemsPath + L" | " + p.titleKey + L" | " + p.linkKey + L" | " + p.sizeKey + L" | " + p.seedKey; }
static bool ParseProviders(const std::wstring& text, std::vector<SearchProvider>& out, std::wstring& err) {
    out.clear(); err.clear(); int ln = 0;
    for (auto& l : SplitLinesW(text)) {
        ln++; if (l[0] == L'#') continue; std::vector<std::wstring> f; size_t p = 0; while (p <= l.size()) { size_t e = l.find(L'|', p); f.push_back(Trim(l.substr(p, e == std::wstring::npos ? std::wstring::npos : e - p))); p = e == std::wstring::npos ? l.size() + 1 : e + 1; }
        if (f.size() < 3) { err = L"Line " + std::to_wstring(ln) + L": need at least name | url | json or rss"; return false; }
        SearchProvider sp; sp.name = f[0]; sp.url = f[1]; std::wstring k = f[2]; for (auto& c : k) c = towlower(c);
        if (k != L"json" && k != L"rss") { err = L"Line " + std::to_wstring(ln) + L": type must be json or rss"; return false; }
        sp.kind = k == L"rss" ? 1 : 0;
        if (sp.url.find(L"{q}") == std::wstring::npos) { err = L"Line " + std::to_wstring(ln) + L": the URL must contain {q} where the search words go"; return false; }
        if (_wcsnicmp(sp.url.c_str(), L"http://", 7) != 0 && _wcsnicmp(sp.url.c_str(), L"https://", 8) != 0) { err = L"Line " + std::to_wstring(ln) + L": the URL must start with http:// or https://"; return false; }
        if (sp.kind == 0) { if (f.size() < 6 || f[3].empty() || f[4].empty() || f[5].empty()) { err = L"Line " + std::to_wstring(ln) + L": a json source needs items path, title key and link key"; return false; } sp.itemsPath = f[3]; sp.titleKey = f[4]; sp.linkKey = f[5]; if (f.size() > 6) sp.sizeKey = f[6]; if (f.size() > 7) sp.seedKey = f[7]; }
        sp.enabled = true; out.push_back(sp);
    }
    return true;
}

// ------------------------------------------------------------- settings pages: build / harvest
static void CenterBuild() {
    Settings& S = M.S;
    switch (M.page) {
    case 6: MakeEdit(1, S.proxyHost, false, false, L"Host, e.g. 127.0.0.1"); MakeEdit(2, std::to_wstring(S.proxyPort), false, true); MakeEdit(3, S.proxyUser, false, false, L"Optional"); MakePassword(4, S.proxyPass); MakeEdit(5, S.bindAdapter, false, false, L"Any adapter");
        g_adapters.clear(); eng::GetAdapters(g_adapters); break;
    case 7: MakeEdit(1, S.XStr("wf_library"), false, false, L"Default: <download folder>\\Library"); MakeEdit(2, S.XStr("scan_cmd"), false, false, L"Empty = Windows Defender. Use {path} for the file");
        MakeEdit(3, S.XStr("extract_cmd"), false, false, L"Empty = 7-Zip if installed. Use {archive} and {dest}"); MakeEdit(4, S.XStr("exclude_regex"), false, false, L"e.g. (?i)\\.(exe|scr|lnk)$|sample"); MakeEdit(5, S.XStr("wf_rename", L"{name}"), false, false, L"{name} {title} {year} {category} {date} {torrent} {ext}"); break;
    case 8: { std::vector<std::wstring> ls; ls.push_back(L"# One rule per line. A leading ! disables the rule. Only finished torrents are ever touched.");
        if (g_rulesDirty) { for (auto& r : g_rulesParsed) ls.push_back(RuleToText(r)); } else { for (auto& r : eng::GetRules()) ls.push_back(RuleToText(r)); }
        MakeEdit(1, JoinLines(ls), true); MakeEdit(2, std::to_wstring(S.XInt("rule_interval", 60)), false, true); g_rulesErr.clear(); } break;
    case 9: g_vault = eng::GetVault(); MakeEdit(1, L"", false, false, L"Extra folder to scan for other clients (optional)"); break;
    case 10: MakeEdit(1, std::to_wstring(S.rpcPort), false, true); MakeEdit(2, S.rpcUser); MakePassword(3, L""); MakeEdit(4, S.XStr("player"), false, false, L"VLC is found automatically"); break;
    case 11: { std::vector<std::wstring> ls; ls.push_back(L"# name | url with {q} | json or rss | items path | title key | link key | size key | seeders key"); for (auto& p : eng::GetSearchProviders()) if (!p.builtin) ls.push_back(ProvToText(p)); MakeEdit(1, JoinLines(ls), true); } break;
    case 12: MakeEdit(1, S.XStr("irc_host"), false, false, L"irc.example.org"); MakeEdit(2, S.XStr("irc_port", L"6697"), false, true); MakeEdit(3, S.XStr("irc_nick", L"bitti"), false, false, L"Nick"); MakeEdit(4, S.XStr("irc_channels"), false, false, L"#announce, #releases");
        MakeEdit(5, S.XStr("irc_filter"), false, false, L"Only lines matching (regex), e.g. linux|debian"); MakeEdit(6, S.XStr("irc_exclude"), false, false, L"Skip lines matching (regex)"); MakeEdit(7, S.XStr("irc_announcer"), false, false, L"Only from these nicks (optional)"); MakeEdit(8, S.XStr("irc_category"), false, false, L"Category (optional)");
        MakePassword(9, S.XStr("irc_pass")); MakePassword(10, S.XStr("irc_nickserv")); break;
    case 13: MakeEdit(1, std::to_wstring(S.XInt("pwr_low_pct", 0)), false, true); MakeEdit(2, S.XStr("aria2_path"), false, false, L"Empty = search PATH for aria2c"); MakeEdit(3, S.XStr("webtorrent_path"), false, false, L"Empty = search PATH for webtorrent"); break;
    }
}
static void CenterHarvest() {
    Settings& S = M.S;
    switch (M.page) {
    case 6: S.proxyHost = Trim(EditText(1)); { int p = EditInt(2, S.proxyPort); S.proxyPort = (p > 0 && p < 65536) ? p : 1080; } S.proxyUser = EditText(3); S.proxyPass = EditText(4); S.bindAdapter = Trim(EditText(5)); break;
    case 7: S.XSetS("wf_library", Trim(EditText(1))); S.XSetS("scan_cmd", Trim(EditText(2))); S.XSetS("extract_cmd", Trim(EditText(3))); S.XSetS("exclude_regex", Trim(EditText(4))); { std::wstring t = Trim(EditText(5)); S.XSetS("wf_rename", t.empty() ? L"{name}" : t); } break;
    case 8: { std::vector<Rule> v; std::wstring err; if (ParseRules(EditText(1), v, err)) { g_rulesParsed = v; g_rulesDirty = true; g_rulesErr.clear(); } else g_rulesErr = err; S.XSet("rule_interval", std::max(10, std::min(3600, EditInt(2, 60)))); } break;
    case 10: { int p = EditInt(1, S.rpcPort); S.rpcPort = (p >= 1024 && p < 65536) ? p : 8765; } { std::wstring u = Trim(EditText(2)); S.rpcUser = u.empty() ? L"admin" : u; } { std::wstring pw = EditText(3); if (!pw.empty()) g_newRpcPw = pw; } S.XSetS("player", Trim(EditText(4))); break;
    case 11: { std::vector<SearchProvider> v; std::wstring err; if (ParseProviders(EditText(1), v, err)) { g_provParsed = v; g_provDirty = true; g_rulesErr.clear(); } else g_rulesErr = err; } break;
    case 12: S.XSetS("irc_host", Trim(EditText(1))); { int p = EditInt(2, 6697); S.XSet("irc_port", p > 0 && p < 65536 ? p : 6697); } S.XSetS("irc_nick", Trim(EditText(3))); S.XSetS("irc_channels", Trim(EditText(4))); S.XSetS("irc_filter", EditText(5)); S.XSetS("irc_exclude", EditText(6)); S.XSetS("irc_announcer", Trim(EditText(7))); S.XSetS("irc_category", Trim(EditText(8))); S.XSetS("irc_pass", EditText(9)); S.XSetS("irc_nickserv", EditText(10)); break;
    case 13: S.XSet("pwr_low_pct", std::max(0, std::min(95, EditInt(1, 0)))); S.XSetS("aria2_path", Trim(EditText(2))); S.XSetS("webtorrent_path", Trim(EditText(3))); break;
    }
}
// called after Settings were saved: things that are not part of Settings itself
static bool CenterAfterSave() {
    bool ok = true;
    if (g_rulesDirty) { eng::SetRules(g_rulesParsed); g_rulesDirty = false; }
    if (g_provDirty) { std::vector<SearchProvider> all = eng::GetSearchProviders(), keep; for (auto& p : all) if (p.builtin) keep.push_back(p); for (auto& p : g_provParsed) keep.push_back(p); eng::SetSearchProviders(keep); g_provDirty = false; }
    if (!g_newRpcPw.empty()) { Settings s = eng::GetSettings(); eng::RpcSetPassword(s.rpcUser, g_newRpcPw); g_newRpcPw.clear(); }
    eng::ServicesApply();
    return ok;
}

// ------------------------------------------------------------- settings pages: drawing
static void ChipRow(float x, float y, const wchar_t* const* labels, int n, int baseId, int cur) { float px = x; for (int i = 0; i < n; i++) { float cw = D::TextW(labels[i], 12, 600) + 30; Chip(RW(px, y, cw, 28), labels[i], baseId + i, cur == i); px += cw + 8; } }
static void CenterDrawPage(const RectF& c, float x, float y, float w) {
    Settings& S = M.S; float hw = (w - 24) / 2;
    if (M.page == 6) {
        D::Text(L"Proxy / VPN", RW(x, y, w, 22), C::text, 14, 600); y += 26;
        static const wchar_t* pt[] = { L"No proxy", L"SOCKS5", L"Http connect" }; ChipRow(x, y, pt, 3, 800, S.proxyType); y += 38;
        Label(x, y, w - 130, L"Host"); Label(x + w - 120, y, 120, L"Port"); y += 20; Field(1, RW(x, y, w - 130, 32)); Field(2, RW(x + w - 120, y, 120, 32)); y += 40;
        Label(x, y, hw, L"User"); Label(x + hw + 24, y, hw, L"Password"); y += 20; Field(3, RW(x, y, hw, 32)); Field(4, RW(x + hw + 24, y, hw, 32)); y += 40;
        Toggle(x, y, hw, L"Peer connections via proxy", L"", 30, S.proxyPeers); Toggle(x + hw + 24, y, hw, L"Tracker requests via proxy", L"", 31, S.proxyTrackers); y += 36;
        Toggle(x, y, hw, L"Strict: no UDP, no incoming", L"Uses only the proxy, or stops", 32, S.proxyStrict); Toggle(x + hw + 24, y, hw, L"Kill switch", L"Stop everything if the VPN drops", 33, S.killSwitch); y += 50;
        Label(x, y, w, L"Bind to network adapter", L"e.g. your VPN's tunnel adapter"); y += 20; Field(5, RW(x, y, w, 32)); y += 38;
        float px = x; { float cw = D::TextW(L"Any", 12, 600) + 26; Chip(RW(px, y, cw, 26), L"Any", 900, S.bindAdapter.empty()); px += cw + 6; }
        for (size_t i = 0; i < g_adapters.size() && i < 4; i++) { std::wstring n = g_adapters[i].name; if (n.size() > 22) n = n.substr(0, 21) + L"\x2026"; n += g_adapters[i].up ? (g_adapters[i].tunnel ? L"  \x00B7 VPN" : L"") : L"  (down)"; float cw = D::TextW(n, 12, 600) + 26; if (px + cw > x + w) break; Chip(RW(px, y, cw, 26), n, 901 + (int)i, S.bindAdapter == g_adapters[i].name); px += cw + 6; }
        y += 34; D::Text(L"Status: " + eng::NetworkStatus(), RW(x, y, w, 18), C::text2, 12); y += 24;
        Btn(RW(x, y, 160, 32), g_leakBusy ? L"Testing\x2026" : L"Run leak test", 40, 0, !g_leakBusy); if (g_leakText.empty()) D::Text(L"Tests the saved settings \x2014 press Save first after changing them.", RW(x + 172, y, w - 172, 32), C::faint, 11.5f);
        if (!g_leakText.empty()) Para(x + 172, y - 2, w - 172, 80, g_leakText, C::text2);
    } else if (M.page == 7) {
        D::Text(L"Download workflow", RW(x, y, w, 22), C::text, 14, 600); D::Text(L"Runs when a torrent finishes, in this order: scan, extract, organise", RW(x, y + 20, w, 18), C::faint, 12); y += 46;
        Toggle(x, y, hw, L"Swarm merging", L"Join identical-content swarms", 50, XOn(S, "merge", true)); Toggle(x + hw + 24, y, hw, L"Smart peer scoring", L"Prefer peers that deliver", 51, XOn(S, "peerscore", true)); y += 48;
        Toggle(x, y, hw, L"Cross-seed", L"Seed from identical files on disk", 52, XOn(S, "crossseed")); Toggle(x + hw + 24, y, hw, L"Download Vault", L"Quarantine until it is clean", 53, XOn(S, "vault")); y += 48;
        Toggle(x, y, hw, L"Scan with antivirus", L"Defender or your own command", 54, XOn(S, "wf_scan")); Toggle(x + hw + 24, y, hw, L"Extract archives", L"zip, rar, 7z (nested too)", 55, XOn(S, "wf_extract")); y += 48;
        Toggle(x, y, hw, L"Organise into library", L"Hard-links so seeding continues", 56, XOn(S, "wf_organise")); y += 50;
        static const wchar_t* om[] = { L"By file type", L"By category", L"Rename only" }; Label(x, y, w, L"Organise"); y += 20; ChipRow(x, y, om, 3, 820, S.XInt("wf_orgmode", 0)); y += 36;
        Label(x, y, w, L"Library folder"); y += 20; Field(1, RW(x, y, w, 32)); y += 38;
        Label(x, y, hw, L"Scan command"); Label(x + hw + 24, y, hw, L"Extract command"); y += 20; Field(2, RW(x, y, hw, 32)); Field(3, RW(x + hw + 24, y, hw, 32)); y += 38;
        Label(x, y, hw, L"SKIP FILES MATCHING (REGEX)"); Label(x + hw + 24, y, hw, L"Rename template"); y += 20; Field(4, RW(x, y, hw, 32)); Field(5, RW(x + hw + 24, y, hw, 32));
    } else if (M.page == 8) {
        D::Text(L"Lifecycle rules", RW(x, y, w, 22), C::text, 14, 600); y += 22;
        Para(x, y, w, 52, L"state= any|seeding|stopped; ratio=; hours=; days=; minmb=; maxmb=; cat=; tracker=; contains=; action= log|pause|remove|removedata|category|ulimit|move; arg= for the last three. Remove rules need ratio, hours or days. removedata sends files to the Recycle Bin."); y += 58;
        Field(1, RW(x, y, w, 150)); y += 158;
        Label(x, y, 200, L"CHECK EVERY (SECONDS)"); y += 20; Field(2, RW(x, y, 120, 32)); if (!g_rulesErr.empty()) D::Text(g_rulesErr, RW(x + 136, y - 6, w - 136, 44), C::err, 12, 400, D::LEFT, 1.f, true); y += 42;
        auto log = eng::GetRuleLog(); D::Text(L"Recent rule activity", RW(x, y, w, 20), C::text2, 12, 600); y += 20;
        if (log.empty()) D::Text(L"Nothing yet", RW(x, y, w, 18), C::faint, 12); for (size_t i = 0; i < log.size() && i < 5; i++) D::Text(log[log.size() - 1 - i], RW(x, y + i * 17, w, 17), C::faint, 11.5f);
    } else if (M.page == 9) {
        D::Text(L"Download Vault", RW(x, y, w, 22), C::text, 14, 600); D::Text(L"Downloads held for scanning. Release moves them to the real folder.", RW(x, y + 20, w, 18), C::faint, 12); y += 46;
        if (g_vault.empty()) D::Text(L"Nothing is being held.", RW(x, y, w, 20), C::faint, 12.5f);
        for (size_t i = 0; i < g_vault.size() && i < 4; i++) { RectF row = RW(x, y, w, 40); D::FillR(row, 8, C::list); std::wstring n = g_vault[i].name; if (n.size() > 46) n = n.substr(0, 45) + L"\x2026";
            D::Text(n, RW(row.l + 12, row.t + 3, w - 250, 18), C::text, 12.5f, 600); D::Text(g_vault[i].status, RW(row.l + 12, row.t + 21, w - 250, 16), C::text2, 11.5f);
            Btn(RW(row.r - 190, row.t + 5, 88, 30), L"Rescan", 60 + (int)i); Btn(RW(row.r - 96, row.t + 5, 88, 30), L"Release", 70 + (int)i); y += 46; }
        y = std::max(y, c.t + 66 + 46 + 4 * 46 + 10);
        D::Line(x, y, x + w, y, C::border); y += 12; D::Text(L"Import from other clients", RW(x, y, w, 22), C::text, 14, 600); D::Text(L"qBittorrent, Transmission, Deluge, uTorrent / BitTorrent, BiglyBT, aria2", RW(x, y + 20, w, 18), C::faint, 12); y += 46;
        Field(1, RW(x, y, w - 130, 32)); Btn(RW(x + w - 120, y, 120, 32), L"Scan", 80); y += 40;
        if (g_impScanned && g_imp.empty()) D::Text(L"No torrents were found.", RW(x, y, w, 20), C::faint, 12.5f);
        for (size_t i = 0; i < g_imp.size() && i < 4; i++) { RectF row = RW(x, y, w, 30); std::wstring n = g_imp[i].name; if (n.size() > 52) n = n.substr(0, 51) + L"\x2026";
            Checkbox(RW(row.l, row.t + 6, 18, 18), g_imp[i].selected); D::Text(n, RW(row.l + 28, row.t, w - 200, 30), C::text, 12.5f); D::Text(g_imp[i].client + L"  " + FormatSize(g_imp[i].size), RW(row.l, row.t, w, 30), C::faint, 11.5f, 400, D::RIGHT);
            G.hits.push_back({row, H_MODAL_CHK, 100 + (int)i, 0, L""}); y += 30; }
        if (g_imp.size() > 4) D::Text(L"+ " + std::to_wstring(g_imp.size() - 4) + L" more (all selected ones are imported)", RW(x, y, w, 18), C::faint, 11.5f);
        if (!g_imp.empty()) Btn(RW(x + w - 190, c.b - 64 - 46, 190, 32), L"Import selected (paused)", 81, 1);
    } else if (M.page == 10) {
        D::Text(L"Remote control (JSON-RPC)", RW(x, y, w, 22), C::text, 14, 600); y += 26;
        Toggle(x, y, hw, L"Enable remote control", L"Browser extension and scripts", 60, S.rpcEnabled); Toggle(x + hw + 24, y, hw, L"Reachable from other devices", L"Off = this PC only", 61, S.rpcLan); y += 50;
        Label(x, y, 110, L"Port"); Label(x + 126, y, 150, L"User"); Label(x + 292, y, w - 292, L"New password", L"leave empty to keep"); y += 20; Field(1, RW(x, y, 110, 32)); Field(2, RW(x + 126, y, 150, 32)); Field(3, RW(x + 292, y, w - 292, 32)); y += 40;
        std::string key = eng::RpcApiKey(false); std::wstring kw = FromUtf8(key); if (kw.size() > 10) kw = kw.substr(0, 8) + L"\x2026\x2026";
        Label(x, y, w, L"Api key", L"for the browser extension and scripts"); y += 20; D::FillR(RW(x, y, w - 232, 32), 8, C::field); D::Text(kw, RW(x + 12, y, w - 250, 32), C::text, 12.5f); Btn(RW(x + w - 224, y, 104, 32), L"Copy", 90); Btn(RW(x + w - 112, y, 112, 32), L"New key", 91); y += 40;
        D::Text(L"Address  http://127.0.0.1:" + std::to_wstring(S.rpcPort) + L"/rpc   \x00B7   " + eng::RpcStatus(), RW(x, y, w, 18), C::text2, 12); y += 28;
        Btn(RW(x, y, 250, 34), L"Export browser extension\x2026", 92); Para(x + 262, y - 2, w - 262, 40, L"Chrome / Edge / Brave: Extensions \x203A Developer mode \x203A Load unpacked, then paste the API key in its options."); y += 50;
        D::Line(x, y, x + w, y, C::border); y += 12; D::Text(L"Streaming", RW(x, y, w, 22), C::text, 14, 600); y += 26;
        Toggle(x, y, w, L"Allow other devices to open the stream", L"Needs a secret link; still local network only", 62, S.streamLan); y += 50;
        Label(x, y, w, L"Player program", L"empty = VLC if installed, otherwise the default player"); y += 20; Field(4, RW(x, y, w, 32));
    } else if (M.page == 11) {
        D::Text(L"Search sources", RW(x, y, w, 22), C::text, 14, 600); Para(x, y + 22, w, 36, L"Only sources you list here are queried. Use sites that offer open, public-domain or openly licensed content you are entitled to download."); y += 58;
        bool ia = true; for (auto& p : eng::GetSearchProviders()) if (p.builtin) ia = p.enabled; Toggle(x, y, w, L"Internet Archive", L"Built in \x2014 millions of public-domain and open-licence items", 63, ia); y += 52;
        Label(x, y, w, L"YOUR SOURCES (ONE PER LINE)"); y += 22; Field(1, RW(x, y, w, 150)); y += 158;
        Para(x, y, w, 44, L"Example:  My library | https://example.org/api/search?q={q} | json | results | title | magnet | size | seeders"); y += 44;
        if (!g_rulesErr.empty()) D::Text(g_rulesErr, RW(x, y, w, 36), C::err, 12, 400, D::LEFT, 1.f, true);
    } else if (M.page == 12) {
        D::Text(L"IRC announce monitor", RW(x, y, w, 22), C::text, 14, 600); Para(x, y + 22, w, 32, L"Listens to a release channel and adds torrents whose announce lines match your filter."); y += 54;
        Toggle(x, y, hw, L"Enable", L"", 64, XOn(S, "irc_enable")); Toggle(x + hw + 24, y, hw, L"Use TLS", L"Port 6697 is usually TLS", 65, XOn(S, "irc_tls", true)); y += 38;
        Label(x, y, hw, L"Server"); Label(x + hw + 24, y, 100, L"Port"); Label(x + hw + 140, y, hw - 116, L"Nick"); y += 20; Field(1, RW(x, y, hw, 32)); Field(2, RW(x + hw + 24, y, 100, 32)); Field(3, RW(x + hw + 140, y, hw - 116, 32)); y += 38;
        Label(x, y, w, L"CHANNELS (COMMA SEPARATED)"); y += 20; Field(4, RW(x, y, w, 32)); y += 38;
        Label(x, y, hw, L"INCLUDE (REGEX)"); Label(x + hw + 24, y, hw, L"EXCLUDE (REGEX)"); y += 20; Field(5, RW(x, y, hw, 32)); Field(6, RW(x + hw + 24, y, hw, 32)); y += 38;
        Label(x, y, hw, L"Only from nicks"); Label(x + hw + 24, y, hw, L"Category"); y += 20; Field(7, RW(x, y, hw, 32)); Field(8, RW(x + hw + 24, y, hw, 32)); y += 38;
        Label(x, y, hw, L"Server password"); Label(x + hw + 24, y, hw, L"NickServ password"); y += 20; Field(9, RW(x, y, hw, 32)); Field(10, RW(x + hw + 24, y, hw, 32)); y += 40;
        Toggle(x, y, w, L"Add announced torrents paused", L"At most 20 per hour are added", 66, XOn(S, "irc_paused")); y += 40;
        D::Text(L"Status: " + eng::IrcStatus(), RW(x, y, w, 18), C::text2, 12);
    } else if (M.page == 13) {
        D::Text(L"Power", RW(x, y, w, 22), C::text, 14, 600); y += 26;
        PowerStatus ps = eng::GetPower(); std::wstring st = ps.onBattery ? (L"On battery" + (ps.percent >= 0 ? L", " + std::to_wstring(ps.percent) + L"%" : L"")) : L"Plugged in"; if (ps.pausedByPower) st += L" \x2014 transfers paused by BITTI";
        D::Text(st, RW(x, y, w, 18), C::text2, 12); y += 26;
        Toggle(x, y, w, L"Pause everything while on battery", L"Resumes by itself when power returns", 67, XOn(S, "pwr_batt_pause")); y += 50;
        Label(x, y, 260, L"ALSO PAUSE BELOW BATTERY %", L"0 = off"); y += 20; Field(1, RW(x, y, 120, 32)); y += 46;
        Toggle(x, y, w, L"Keep the PC awake while downloading", L"Same as General \x203A Keep PC awake", 68, S.preventSleep); y += 50;
        D::Text(L"When all downloads finish", RW(x, y, w, 22), C::text, 14, 600); y += 28;
        static const wchar_t* acts[] = { L"Nothing", L"Sleep", L"Shut down", L"Quit BITTI", L"Hibernate", L"Lock", L"Restart" }; static const int ids[] = { 0, 1, 2, 3, 4, 5, 6 };
        float ax = x, ay = y; for (int i = 0; i < 7; i++) { float cw = D::TextW(acts[i], 12, 600) + 28; if (ax + cw > x + w) { ax = x; ay += 34; } Chip(RW(ax, ay, cw, 28), acts[i], 200 + ids[i], S.doneAction == ids[i]); ax += cw + 6; } y = ay + 44;
        D::Line(x, y - 6, x + w, y - 6, C::border); D::Text(L"External engines (optional)", RW(x, y, w, 22), C::text, 14, 600); y += 24;
        Para(x, y, w, 34, L"Right-click a torrent \x203A Hand over to aria2 / WebTorrent. BITTI pauses its own copy so the two never write the same files. A second client on the same torrent does not make it faster."); y += 40;
        Label(x, y, hw, L"ARIA2C PROGRAM", eng::ExternalEngineAvailable(0) ? L"found" : L"not found"); Label(x + hw + 24, y, hw, L"WebTorrent program", eng::ExternalEngineAvailable(1) ? L"found" : L"not found"); y += 20; Field(2, RW(x, y, hw, 32)); Field(3, RW(x + hw + 24, y, hw, 32));
    }
}

// ------------------------------------------------------------- settings pages: toggles, chips, buttons
static DWORD WINAPI LeakWorker(LPVOID) { std::wstring r = eng::LeakTest(); g_leakText = r; InterlockedExchange(&g_leakBusy, 0); InterlockedExchange(&g_leakDone, 1); return 0; }
static DWORD WINAPI ImportWorker(LPVOID p) { std::wstring* folder = (std::wstring*)p; g_imp = eng::ImportScan(*folder); delete folder; g_impScanned = true; InterlockedExchange(&g_leakDone, 1); return 0; }
static bool CenterChk(int a) {
    Settings& S = M.S;
    if (M.page == 6) { if (a == 30) S.proxyPeers = !S.proxyPeers; else if (a == 31) S.proxyTrackers = !S.proxyTrackers; else if (a == 32) S.proxyStrict = !S.proxyStrict; else if (a == 33) S.killSwitch = !S.killSwitch; return true; }
    if (M.page == 7) { static const char* k[] = { "merge", "peerscore", "crossseed", "vault", "wf_scan", "wf_extract", "wf_organise" }; static const bool d[] = { true, true, false, false, false, false, false }; if (a >= 50 && a < 57) XFlip(S, k[a - 50], d[a - 50]); return true; }
    if (M.page == 9 && a >= 100 && a < 100 + (int)g_imp.size()) { g_imp[a - 100].selected = !g_imp[a - 100].selected; return true; }
    if (M.page == 10) { if (a == 60) S.rpcEnabled = !S.rpcEnabled; else if (a == 61) S.rpcLan = !S.rpcLan; else if (a == 62) S.streamLan = !S.streamLan; return true; }
    if (M.page == 11 && a == 63) { auto v = eng::GetSearchProviders(); for (auto& p : v) if (p.builtin) p.enabled = !p.enabled; eng::SetSearchProviders(v); return true; }
    if (M.page == 12) { if (a == 64) XFlip(S, "irc_enable"); else if (a == 65) XFlip(S, "irc_tls", true); else if (a == 66) XFlip(S, "irc_paused"); return true; }
    if (M.page == 13) { if (a == 67) XFlip(S, "pwr_batt_pause"); else if (a == 68) S.preventSleep = !S.preventSleep; return true; }
    return false;
}
static bool CenterChip(int a) {
    Settings& S = M.S;
    if (M.page == 6) { if (a >= 800 && a < 803) S.proxyType = a - 800; else if (a == 900) SetEdit(5, L""); else if (a >= 901 && a < 905 && a - 901 < (int)g_adapters.size()) SetEdit(5, g_adapters[a - 901].name); return true; }
    if (M.page == 7 && a >= 820 && a < 823) { S.XSet("wf_orgmode", a - 820); return true; }
    if (M.page == 13 && a >= 200 && a < 207) { S.doneAction = a - 200; return true; }
    return false;
}
static bool CenterBtn(int a) {
    if (M.kind != M_SETTINGS || M.page < CENTER_FIRST) return false;
    if (a == 40 && !g_leakBusy) { InterlockedExchange(&g_leakBusy, 1); g_leakText = L"Testing\x2026"; HANDLE th = CreateThread(nullptr, 0, LeakWorker, nullptr, 0, nullptr); if (th) CloseHandle(th); else { InterlockedExchange(&g_leakBusy, 0); g_leakText.clear(); } return true; }
    if (a >= 60 && a < 64 && M.page == 9) { if (a - 60 < (int)g_vault.size()) { bool ok = eng::VaultRescan(g_vault[a - 60].id); ShowToast(ok ? L"Scanning again" : L"Cannot rescan that item"); g_vault = eng::GetVault(); } return true; }
    if (a >= 70 && a < 74 && M.page == 9) { if (a - 70 < (int)g_vault.size()) { bool ok = eng::VaultRelease(g_vault[a - 70].id); ShowToast(ok ? L"Released from the Vault" : L"Not released \x2014 the scan has not finished or flagged it"); g_vault = eng::GetVault(); } return true; }
    if (a == 80 && M.page == 9) { g_imp.clear(); g_impScanned = false; HANDLE th = CreateThread(nullptr, 0, ImportWorker, new std::wstring(Trim(EditText(1))), 0, nullptr); if (th) CloseHandle(th); return true; }
    if (a == 81 && M.page == 9) { std::wstring err; int n = eng::ImportAdd(g_imp, true, err); ShowToast(n > 0 ? std::to_wstring(n) + L" torrents imported (paused \x2014 check, then resume)" : (err.empty() ? L"Nothing was imported" : err)); if (n > 0) { g_imp.clear(); g_impScanned = false; } return true; }
    if (a == 90 && M.page == 10) { ClipboardSetText(FromUtf8(eng::RpcApiKey(false))); ShowToast(L"API key copied"); return true; }
    if (a == 91 && M.page == 10) { eng::RpcApiKey(true); ShowToast(L"New API key created \x2014 update the browser extension"); return true; }
    if (a == 92 && M.page == 10) { std::wstring f = PickFolder(L""); if (!f.empty()) { std::wstring dir = f + L"\\BITTI-browser-extension", err; if (eng::ExportBrowserExtension(dir, err)) { ShowToast(L"Extension saved to " + dir); ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); } else ShowToast(err); } return true; }
    return false;
}

// ------------------------------------------------------------- search dialog
static DWORD WINAPI SearchWorker(LPVOID p) {
    std::wstring* q = (std::wstring*)p; std::wstring err; std::vector<SearchHit> h = eng::Search(*q, err); delete q;
    g_hitsNew = h; g_searchErrNew = err; InterlockedExchange(&g_searchBusy, 0); InterlockedExchange(&g_searchDone, 1); return 0;
}
static DWORD WINAPI UrlAddWorker(LPVOID p) {
    std::string* u = (std::string*)p; std::wstring err; int id = eng::AddUrl(*u, L"", false, err); delete u;
    PostToastW(id > 0 ? L"Added from search" : (err.empty() ? L"Could not add that item" : err)); return 0;
}
static void SearchGo() {
    std::wstring q = Trim(EditText(1)); if (q.empty() || g_searchBusy) return; g_lastQuery = q; g_searchErr.clear(); g_hits.clear(); M.scroll = 0;
    InterlockedExchange(&g_searchBusy, 1); HANDLE th = CreateThread(nullptr, 0, SearchWorker, new std::wstring(q), 0, nullptr); if (th) CloseHandle(th); else InterlockedExchange(&g_searchBusy, 0);
}
static void DrawSearch(float W, float H) {
    RectF c = Card(W, H, 840, 620, L"Search open sources", L"Internet Archive plus the sources you added in Settings \x203A Search sources");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 78;
    Field(1, RW(x, y, w - 116, 36)); Btn(RW(x + w - 108, y, 108, 36), g_searchBusy ? L"Searching\x2026" : L"Search", 90, 1, !g_searchBusy); y += 48;
    RectF vp = R(x, y, x + w, c.b - 70);
    if (!g_searchErr.empty()) { D::Text(g_searchErr, RW(x, y, w, 36), C::warn, 12, 400, D::LEFT, 1.f, true); vp.t += 38; }
    float rowH = 62; float content = g_hits.size() * rowH; float maxS = std::max(0.f, content - vp.h()); M.scroll = std::min(M.scroll, maxS);
    if (g_hits.empty() && !g_searchBusy) D::Text(g_lastQuery.empty() ? L"Type what you are looking for and press Enter." : L"No results.", RW(x, vp.t + 8, w, 20), C::faint, 13);
    D::PushClip(vp);
    for (size_t i = 0; i < g_hits.size(); i++) {
        float ry = vp.t + i * rowH - M.scroll; if (ry + rowH < vp.t || ry > vp.b) continue; RectF row = RW(x, ry, w, rowH - 6); D::FillR(row, 8, C::list); D::StrokeR(row, 8, C::border);
        std::wstring t = g_hits[i].title; if (t.size() > 80) t = t.substr(0, 79) + L"\x2026"; D::Text(t, RW(row.l + 12, row.t + 6, w - 150, 20), C::text, 13, 600);
        std::wstring sub = g_hits[i].provider; if (!g_hits[i].size.empty()) sub += L"  \x00B7  " + g_hits[i].size; if (g_hits[i].seeders >= 0) sub += L"  \x00B7  " + std::to_wstring(g_hits[i].seeders) + L" seeders"; D::Text(sub, RW(row.l + 12, row.t + 28, w - 150, 18), C::text2, 11.5f);
        RectF b = RW(row.r - 100, row.t + 10, 88, 30); RectF hit = Isect(b, vp); if (hit.w() > 0 && hit.h() > 0) Btn(b, L"Add", 200 + (int)i, 1);
    }
    D::PopClip();
    if (maxS > 0) D::Text(L"Scroll for more", RW(x, c.b - 100, w, 16), C::faint, 11, 400, D::RIGHT);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Close", 1);
}
static bool SearchBtn(int a) {
    if (M.kind != M_SEARCH) return false;
    if (a == 90) { SearchGo(); return true; }
    if (a >= 200 && a < 200 + (int)g_hits.size()) {
        const SearchHit& h = g_hits[a - 200]; std::wstring dir = eng::GetSettings().downloadDir, err;
        if (!h.magnet.empty()) { int id = eng::AddMagnet(ToUtf8(h.magnet), dir, false, err); if (id) { G.sel = { id }; G.focus = id; ShowToast(L"Added " + h.title); } else ShowToast(err); }
        else if (!h.url.empty()) { HANDLE th = CreateThread(nullptr, 0, UrlAddWorker, new std::string(ToUtf8(h.url)), 0, nullptr); if (th) { CloseHandle(th); ShowToast(L"Fetching the torrent\x2026"); } }
        return true;
    }
    return false;
}

// ------------------------------------------------------------- torrent tools dialog (inspect / verify / edit)
static DWORD WINAPI VerifyWorker(LPVOID p) {
    std::pair<std::wstring, std::wstring>* a = (std::pair<std::wstring, std::wstring>*)p;
    g_verCancel = false; g_verProg = 0; std::wstring r = eng::VerifyTorrentData(a->first, a->second, &g_verProg, &g_verCancel); delete a; g_verOut = r; InterlockedExchange(&g_verBusy, 0); InterlockedExchange(&g_verDone, 1); return 0;
}
static std::wstring BrowseTorrent() { wchar_t buf[MAX_PATH * 2] = {}; OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"Torrent files (*.torrent)\0*.torrent\0All files\0*.*\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH * 2; of.Flags = OFN_FILEMUSTEXIST; return GetOpenFileNameW(&of) ? buf : L""; }
static void ToolsOpenFor(const std::wstring& path) { OpenModal(M_TOOLS, 0); if (M.kind == M_TOOLS) { SetEdit(1, path); } }
static void DrawTools(float W, float H) {
    RectF c = Card(W, H, 880, 680, L"Torrent tools", L"Inspect a .torrent, verify data against it without adding it, or edit trackers and flags");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 76; float hw = (w - 24) / 2;
    Label(x, y, w, L"Torrent file"); y += 20; Field(1, RW(x, y, w - 104, 34)); Btn(RW(x + w - 96, y, 96, 34), L"Browse\x2026", 91); y += 42;
    Label(x, y, w, L"DATA FOLDER (for Verify)", L"the folder that contains the torrent's files"); y += 20; Field(2, RW(x, y, w - 104, 34)); Btn(RW(x + w - 96, y, 96, 34), L"Browse\x2026", 92); y += 42;
    Btn(RW(x, y, 110, 34), L"Inspect", 93); Btn(RW(x + 120, y, 130, 34), L"Verify data", 94, 0, !g_verBusy); if (g_verBusy) Btn(RW(x + 260, y, 90, 34), L"Stop", 95, 2);
    if (g_verBusy) { RectF pb = RW(x + 366, y + 14, w - 366, 6); D::FillR(pb, 3, C::border); D::GradR(RW(pb.l, pb.t, std::max(6.f, pb.w() * (float)g_verProg), pb.h()), 3, C::accent, 0x7D97FF); wchar_t b[32]; swprintf(b, 32, L"%.0f%%", g_verProg * 100); D::Text(b, RW(x + 366, y - 10, 80, 18), C::text2, 11.5f); }
    y += 46; D::Line(x, y - 6, x + w, y - 6, C::border);
    Label(x, y, hw, L"REPLACE TRACKERS (OPTIONAL, ONE PER LINE)"); Label(x + hw + 24, y, hw, L"NEW COMMENT (OPTIONAL)"); y += 20; Field(3, RW(x, y, hw, 62)); Field(4, RW(x + hw + 24, y, hw, 34));
    Toggle(x + hw + 24, y + 38, hw, L"Mark as private", L"Trackers only, no DHT/PEX", 1, M.tog[1]); y += 72;
    Btn(RW(x, y, 220, 34), L"Save edited copy\x2026", 96); D::Text(L"The original file is never changed. Editing the info dictionary would change the info-hash, so only trackers, comment and the private flag are offered.", RW(x + 232, y - 4, w - 232, 40), C::faint, 11.5f, 400, D::LEFT, 1.f, true); y += 46;
    RectF vp = R(x, y, x + w, c.b - 70); D::FillR(vp, 8, C::list); D::StrokeR(vp, 8, C::border);
    const std::wstring& txt = g_toolOut; float th = txt.empty() ? 0.f : (float)(std::count(txt.begin(), txt.end(), L'\n') + 2) * 17.f; float maxS = std::max(0.f, th - vp.h() + 20); M.scroll = std::min(M.scroll, maxS);
    D::PushClip(vp); if (txt.empty()) D::Text(L"Results appear here.", RW(vp.l + 14, vp.t + 10, vp.w() - 28, 20), C::faint, 12.5f); else D::Text(txt, RW(vp.l + 14, vp.t + 10 - M.scroll, vp.w() - 28, th + 40), C::text2, 12, 400, D::LEFT, 1.f, true); D::PopClip();
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Close", 1);
}
static bool ToolsBtn(int a) {
    if (M.kind != M_TOOLS) return false;
    std::wstring tf = Trim(EditText(1));
    if (a == 91) { std::wstring f = BrowseTorrent(); if (!f.empty() && M.kind == M_TOOLS) SetEdit(1, f); return true; }
    if (a == 92) { std::wstring f = PickFolder(EditText(2)); if (!f.empty() && M.kind == M_TOOLS) SetEdit(2, f); return true; }
    if (a == 93) { if (tf.empty()) { g_toolOut = L"Choose a .torrent file first."; return true; } g_toolOut = eng::InspectTorrent(tf); M.scroll = 0; return true; }
    if (a == 94) { std::wstring df = Trim(EditText(2)); if (tf.empty() || df.empty()) { g_toolOut = L"Choose the .torrent file and the folder that holds its data."; return true; } g_toolOut = L"Verifying\x2026"; g_verProg = 0; InterlockedExchange(&g_verBusy, 1); HANDLE th = CreateThread(nullptr, 0, VerifyWorker, new std::pair<std::wstring, std::wstring>(tf, df), 0, nullptr); if (th) CloseHandle(th); else InterlockedExchange(&g_verBusy, 0); return true; }
    if (a == 95) { g_verCancel = true; return true; }
    if (a == 96) {
        if (tf.empty()) { g_toolOut = L"Choose a .torrent file first."; return true; }
        std::wstring nm = tf; size_t s = nm.find_last_of(L"\\/"); if (s != std::wstring::npos) nm = nm.substr(s + 1); if (nm.size() > 8 && _wcsicmp(nm.c_str() + nm.size() - 8, L".torrent") == 0) nm = nm.substr(0, nm.size() - 8); nm += L"-edited.torrent";
        wchar_t buf[MAX_PATH] = {}; wcsncpy(buf, nm.c_str(), MAX_PATH - 1); OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"Torrent files (*.torrent)\0*.torrent\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH; of.lpstrDefExt = L"torrent"; of.Flags = OFN_OVERWRITEPROMPT;
        if (!GetSaveFileNameW(&of)) return true;
        std::vector<std::string> trk; std::wstring trT = EditText(3); for (auto& l : SplitLinesW(trT)) trk.push_back(ToUtf8(l)); std::string cm = ToUtf8(EditText(4)); bool pv = M.tog[1]; std::wstring err;
        bool ok = eng::EditTorrent(tf, buf, trk.empty() ? nullptr : &trk, cm.empty() ? nullptr : &cm, nullptr, &pv, nullptr, err); g_toolOut = ok ? L"Saved " + std::wstring(buf) + L"\n\n" + eng::InspectTorrent(buf) : L"Not saved: " + err; M.scroll = 0; return true;
    }
    return false;
}
static void CenterTick() {
    if (InterlockedExchange(&g_leakDone, 0)) Inval();
    if (g_leakBusy || g_searchBusy || g_verBusy) Inval();
    if (InterlockedExchange(&g_searchDone, 0)) { g_hits = g_hitsNew; g_searchErr = g_searchErrNew; while (!g_searchErr.empty() && (g_searchErr.back() == L'\n' || g_searchErr.back() == L' ')) g_searchErr.pop_back(); M.scroll = 0; Inval(); }
    if (InterlockedExchange(&g_verDone, 0)) { g_toolOut = g_verOut; Inval(); }
}
static void CenterOpen(int kind) {
    if (kind == M_SEARCH) { MakeEdit(1, g_lastQuery, false, false, L"Search\x2026"); }
    if (kind == M_TOOLS) { MakeEdit(1, L"", false, false, L"C:\\path\\to\\file.torrent"); MakeEdit(2, L"", false, false, L"C:\\path\\to\\downloaded\\data"); MakeEdit(3, L"", true, false, L"http://tracker.example/announce"); MakeEdit(4, L"", false, false, L"Leave empty to keep"); g_toolOut.clear(); }
}
