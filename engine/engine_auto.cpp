// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_auto.cpp - peer reputation, swarm merging, exclude-regex, lifecycle rules, cross-seed
// Everything here runs in the engine thread with g_cs held, except the eng:: API which locks itself.
#include "engine.h"
#include "internal.h"
#include <regex>
#include <cmath>
#include <deque>
#include <set>

// ============================================================== peer reputation
struct Rep { uint32_t ok = 0, fail = 0, hf = 0; double dlMiB = 0, ulMiB = 0; uint32_t last = 0; };
static std::map<uint32_t, Rep> g_rep;
static bool g_repDirty = false; static u64 g_repSaved = 0;
static std::wstring RepPath() { return g_dataDir + L"\\peerrep.dat"; }
bool RepEnabled() { return g_set.XBool("peerscore", true); }
static uint32_t Now32() { return (uint32_t)UnixNow(); }
static Rep& RepOf(const Addr& a) {
    Rep& r = g_rep[a.ip]; r.last = Now32(); g_repDirty = true;
    if (g_rep.size() > 20000) { // drop the stalest quarter
        std::vector<std::pair<uint32_t, uint32_t>> v; for (auto& kv : g_rep) v.push_back({ kv.second.last, kv.first });
        std::sort(v.begin(), v.end()); for (size_t i = 0; i < v.size() / 4; i++) if (v[i].second != a.ip) g_rep.erase(v[i].second);
    }
    return g_rep[a.ip];
}
void RepConnect(const Addr& a, bool ok) { if (!RepEnabled() || !a.valid()) return; Rep& r = RepOf(a); if (ok) r.ok++; else r.fail++; }
void RepData(const Addr& a, int64_t dl, int64_t ul) { if (!RepEnabled() || !a.valid()) return; Rep& r = RepOf(a); r.dlMiB += dl / 1048576.0; r.ulMiB += ul / 1048576.0; }
void RepHashFail(const Addr& a) { if (!RepEnabled() || !a.valid()) return; RepOf(a).hf++; }
double RepScore(const Addr& a) {
    auto it = g_rep.find(a.ip); if (it == g_rep.end()) return 0;
    const Rep& r = it->second;
    return std::min<double>(r.ok, 10) * 0.6 - std::min<double>(r.fail, 10) * 0.8 + std::min(std::log2(1 + r.dlMiB), 10.0) + std::min(std::log2(1 + r.ulMiB), 4.0) * 0.3 - r.hf * 4.0;
}
static void RepLoad() {
    bytes raw; if (!ReadWholeFile(RepPath(), raw)) return; uint32_t cut = Now32() - 60u * 86400u;
    size_t p = 0; while (p < raw.size()) {
        size_t e = raw.find('\n', p); if (e == std::string::npos) e = raw.size();
        unsigned ip, ok, fail, hf, last; double dl, ul;
        if (sscanf(raw.substr(p, e - p).c_str(), "%u %u %u %u %lf %lf %u", &ip, &ok, &fail, &hf, &dl, &ul, &last) == 7 && last >= cut) { Rep r; r.ok = ok; r.fail = fail; r.hf = hf; r.dlMiB = dl; r.ulMiB = ul; r.last = last; g_rep[ip] = r; }
        p = e + 1;
    }
}
static void RepSave() {
    if (!g_repDirty) return; g_repDirty = false; bytes o; char b[160];
    for (auto& kv : g_rep) { snprintf(b, sizeof b, "%u %u %u %u %.2f %.2f %u\n", kv.first, kv.second.ok, kv.second.fail, kv.second.hf, kv.second.dlMiB, kv.second.ulMiB, kv.second.last); o += b; }
    WriteWholeFileAtomic(RepPath(), o);
}

// ============================================================== lifecycle rules
static std::vector<Rule> g_rules;
static std::deque<std::wstring> g_ruleLog;
static std::set<std::pair<int, int>> g_fired;   // (rule id, torrent id): each rule acts once per torrent
static u64 g_lastRule = 0;
static std::wstring RulesPath() { return g_dataDir + L"\\rules.dat"; }
static std::string Clean(std::string s) { for (auto& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' '; return s; }
static void RulesSave() {
    bytes o; for (auto& r : g_rules) {
        char h[200]; snprintf(h, sizeof h, "%d\t%d\t%d\t%.3f\t%d\t%d\t%d\t%d\t%d\t%d\t", r.id, (int)r.enabled, r.state, r.minRatio, r.minSeedHours, r.minAgeDays, r.minSizeMB, r.maxSizeMB, r.action, r.argInt);
        o += h; o += Clean(ToUtf8(r.name)) + "\t" + Clean(ToUtf8(r.category)) + "\t" + Clean(ToUtf8(r.tracker)) + "\t" + Clean(ToUtf8(r.nameContains)) + "\t" + Clean(ToUtf8(r.arg)) + "\n";
    }
    WriteWholeFileAtomic(RulesPath(), o);
}
static void RulesLoad() {
    g_rules.clear(); bytes raw; if (!ReadWholeFile(RulesPath(), raw)) return; size_t p = 0;
    while (p < raw.size()) {
        size_t e = raw.find('\n', p); if (e == std::string::npos) e = raw.size();
        std::string line = raw.substr(p, e - p); p = e + 1; std::vector<std::string> f; size_t s = 0;
        for (;;) { size_t t = line.find('\t', s); if (t == std::string::npos) { f.push_back(line.substr(s)); break; } f.push_back(line.substr(s, t - s)); s = t + 1; }
        if (f.size() < 15) continue;
        Rule r; r.id = atoi(f[0].c_str()); r.enabled = atoi(f[1].c_str()) != 0; r.state = atoi(f[2].c_str()); r.minRatio = atof(f[3].c_str());
        r.minSeedHours = atoi(f[4].c_str()); r.minAgeDays = atoi(f[5].c_str()); r.minSizeMB = atoi(f[6].c_str()); r.maxSizeMB = atoi(f[7].c_str());
        r.action = atoi(f[8].c_str()); r.argInt = atoi(f[9].c_str()); r.name = FromUtf8(f[10]); r.category = FromUtf8(f[11]); r.tracker = FromUtf8(f[12]); r.nameContains = FromUtf8(f[13]); r.arg = FromUtf8(f[14]);
        g_rules.push_back(r);
    }
}
static void RuleLog(const std::wstring& s) { g_ruleLog.push_front(s); while (g_ruleLog.size() > 100) g_ruleLog.pop_back(); CorePushEvent(L"Rule", s); }
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
static bool RuleMatches(const Rule& r, Torrent* t, int64_t now) {
    if (!t->hasMeta || t->removeReq) return false;
    if (r.state == 5 && t->state != TS_SEEDING) return false;
    if (r.state == 7 && t->state != TS_DONE) return false;
    if (r.state == -1 && t->state != TS_SEEDING && t->state != TS_DONE) return false; // "any" means finished torrents; rules never touch active downloads
    if (!t->completedTime) return false;
    double ratio = t->downloaded > 0 ? (double)t->uploaded / t->downloaded : (t->total > 0 ? (double)t->uploaded / t->total : 0);
    if (r.minRatio > 0 && ratio < r.minRatio) return false;
    if (r.minSeedHours > 0 && now - t->completedTime < (int64_t)r.minSeedHours * 3600) return false;
    if (r.minAgeDays > 0 && now - t->addedTime < (int64_t)r.minAgeDays * 86400) return false;
    if (r.minSizeMB > 0 && t->total < (int64_t)r.minSizeMB * 1048576) return false;
    if (r.maxSizeMB > 0 && t->total > (int64_t)r.maxSizeMB * 1048576) return false;
    if (!r.category.empty() && Lower(t->category) != Lower(r.category)) return false;
    if (!r.nameContains.empty() && Lower(t->name).find(Lower(r.nameContains)) == std::wstring::npos) return false;
    if (!r.tracker.empty()) { bool hit = false; std::string tk = ToUtf8(Lower(r.tracker)); for (auto& tr : t->trackers) { std::string u = tr.url; for (auto& c : u) c = (char)tolower((unsigned char)c); if (u.find(tk) != std::string::npos) hit = true; } if (!hit) return false; }
    return true;
}
static void RulesRun(u64 now) {
    int64_t n = UnixNow();
    for (auto& r : g_rules) if (r.enabled) {
        for (auto t : std::vector<Torrent*>(g_torrents)) {
            if (g_fired.count({ r.id, t->id }) || !RuleMatches(r, t, n)) continue;
            g_fired.insert({ r.id, t->id }); std::wstring who = r.name + L": " + t->name;
            switch (r.action) {
            case 1: eng::Pause(t->id); RuleLog(who + L" \x2014 paused"); break;
            case 2: eng::Remove(t->id, false); RuleLog(who + L" \x2014 removed from the list"); break;
            case 3: eng::Remove(t->id, true); RuleLog(who + L" \x2014 removed, files sent to the Recycle Bin"); break;
            case 4: eng::SetCategory(t->id, r.arg); RuleLog(who + L" \x2014 category set to " + r.arg); break;
            case 5: eng::SetTorrentLimits(t->id, t->dlLimit, r.argInt); RuleLog(who + L" \x2014 upload limit " + std::to_wstring(r.argInt) + L" KiB/s"); break;
            case 6: if (!r.arg.empty() && eng::MoveStorage(t->id, r.arg)) RuleLog(who + L" \x2014 moving to " + r.arg); break;
            default: RuleLog(who + L" \x2014 matched"); break;
            }
        }
    }
    (void)now;
}
std::vector<Rule> eng::GetRules() { Lock l; return g_rules; }
void eng::SetRules(const std::vector<Rule>& v) {
    Lock l; g_rules = v; int mx = 0; for (auto& r : g_rules) mx = std::max(mx, r.id); for (auto& r : g_rules) if (r.id <= 0) r.id = ++mx;
    g_fired.clear(); RulesSave();
}
std::vector<std::wstring> eng::GetRuleLog() { Lock l; return std::vector<std::wstring>(g_ruleLog.begin(), g_ruleLog.end()); }

// ============================================================== exclude files by regex
static int ApplyExclude(Torrent* t, const std::string& patternIn) {
    if (patternIn.empty() || !t->hasMeta) return 0;
    std::regex re; std::string pattern = patternIn; while (pattern.compare(0, 4, "(?i)") == 0) pattern.erase(0, 4); // matching is always case-insensitive; the PCRE flag is not valid here
    try { re = std::regex(pattern, std::regex::ECMAScript | std::regex::icase); } catch (...) { return -1; }
    int n = 0;
    for (auto& f : t->files) {
        if (f.pad || f.prio == 0) continue;
        std::string p = ToUtf8(f.path); for (auto& c : p) if (c == '\\') c = '/';
        bool hit = false; try { hit = std::regex_search(p, re); } catch (...) {}
        if (hit) { f.prio = 0; n++; }
    }
    if (n) CoreComputePrio(t);
    return n;
}
int eng::SetExcludeRegex(int id, const std::wstring& pattern) {
    Lock l; Torrent* t = FindTorrent(id); if (!t || !t->hasMeta) return -1;
    int n = ApplyExclude(t, ToUtf8(pattern)); if (n > 0) { for (auto& pt : t->parts) (void)pt; t->pickDirty = true; CoreSaveResume(t); } return n;
}

// ============================================================== swarm merging
static bytes MergeKeyOf(Torrent* t) {
    if (!t->hasMeta || t->v2 || t->hashes.empty() || t->isPrivate) return bytes();
    bytes k; PutU32(k, (uint32_t)t->numPieces); PutU32(k, (uint32_t)(t->pieceLen >> 4)); PutU32(k, (uint32_t)(t->total >> 4)); k += t->hashes;
    return Sha1Of(k.data(), k.size());
}
static void MergeRound(u64 now) {
    if (!g_set.XBool("merge", true)) { for (auto t : g_torrents) t->mergedWith = 0; return; }
    std::map<bytes, std::vector<Torrent*>> groups;
    for (auto t : g_torrents) {
        if (t->removeReq || !t->hasMeta) continue; if (t->mergeKey.empty()) t->mergeKey = MergeKeyOf(t);
        if (t->mergeKey.empty() || !(t->state == TS_DOWNLOADING || t->state == TS_SEEDING)) continue;
        groups[t->mergeKey].push_back(t);
    }
    for (auto& g : groups) {
        auto& v = g.second; if (v.size() < 2) continue;
        for (auto b : v) {
            if (CoreIsComplete(b) || now - b->lastMerge < 15000) continue; b->lastMerge = now; int src = 0;
            for (auto a : v) {
                if (a == b || a->ih == b->ih) continue; src++;
                for (auto p : a->peers) {
                    if (p->dead || !p->handshook || ForeignSwarm(p)) continue;
                    Addr ad = p->addr; if (p->incoming) { if (!p->listenPort) continue; ad.port = p->listenPort; }
                    CoreAdoptCandidate(b, ad, a->ih);
                }
                for (auto& kv : a->cands) if (kv.second.worked && (kv.second.altIh.empty() || IhIs(a, kv.second.altIh))) CoreAdoptCandidate(b, kv.first, a->ih);
            }
            b->mergedWith = src;
        }
    }
}

// ============================================================== cross-seed (match existing data on disk)
static bool FileSizeIs(const std::wstring& p, int64_t len) {
    WIN32_FILE_ATTRIBUTE_DATA d; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return false;
    return (((int64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow) == len;
}
static bool DataPresentIn(Torrent* t, const std::wstring& dir) {
    std::wstring base = dir; if (base.empty()) return false; if (base.back() != L'\\') base += L'\\';
    if (t->multi) base += t->name + L"\\";
    bool any = false;
    for (auto& f : t->files) { if (f.pad || f.prio == 0) continue; any = true; if (!FileSizeIs(LongPath(base + f.path), f.len)) return false; }
    return any;
}
static std::wstring FindExistingData(Torrent* t) {
    std::vector<std::wstring> dirs; dirs.push_back(g_set.downloadDir);
    for (auto o : g_torrents) if (o != t && !o->removeReq && o->hasMeta) dirs.push_back(o->saveDir);
    std::set<std::wstring> seen;
    for (auto& d : dirs) { std::wstring k = Lower(d); if (!seen.insert(k).second) continue; if (DataPresentIn(t, d)) return d; }
    return L"";
}
int eng::CrossSeedScan(int id) {
    Lock l; Torrent* t = FindTorrent(id); if (!t || !t->hasMeta || t->haveCnt > 0) return 0;
    std::wstring d = FindExistingData(t); if (d.empty() || Lower(d) == Lower(t->saveDir)) return 0;
    t->saveDir = d; t->storage.reset(); t->crossSeed = true; CoreStartCheck(t); CoreSaveResume(t);
    CorePushEvent(L"Cross-seed", t->name + L" \x2014 existing data found, verifying"); return 1;
}

// ============================================================== hooks used by the core
void FlowOnComplete(Torrent* t); void FlowTick(u64 now); void FlowInit(); void FlowShutdown(); std::wstring FlowPreAdd(Torrent* t, const std::wstring& saveDir);
std::wstring AutoPreAdd(Torrent* t, const std::wstring& saveDir, bool& crossSeeded) {
    crossSeeded = false;
    if (t->hasMeta && g_set.XBool("crossseed", false)) { std::wstring d = FindExistingData(t); if (!d.empty()) { crossSeeded = true; return d; } }
    return FlowPreAdd(t, saveDir);
}
// BEP 53: so=0,2,4-6 selects files by index
static void ApplySelectOnly(Torrent* t) {
    std::string s; s.swap(t->selectOnly); if (s.empty()) return; std::set<int> on; size_t i = 0; int n = (int)t->files.size();
    while (i < s.size()) { size_t e = s.find(',', i); if (e == std::string::npos) e = s.size(); std::string p = s.substr(i, e - i); i = e + 1; if (p.empty() || !isdigit((unsigned char)p[0])) continue; int a = atoi(p.c_str()), b = a; size_t d = p.find('-'); if (d != std::string::npos) b = atoi(p.c_str() + d + 1); for (int k = std::max(0, a); k <= b && k < n; k++) on.insert(k); }
    if (on.empty()) return; for (int k = 0; k < n; k++) if (!t->files[k].pad && !on.count(k)) t->files[k].prio = 0; CoreComputePrio(t); t->pickDirty = true;
}
void AutoOnMeta(Torrent* t) {
    ApplySelectOnly(t); InsightOnMeta(t);
    t->mergeKey = MergeKeyOf(t);
    std::string rx = ToUtf8(g_set.XStr("exclude_regex")); if (!rx.empty()) { int n = ApplyExclude(t, rx); if (n < 0) CorePushEvent(L"Exclude pattern", L"The exclude pattern in Settings is not valid, so no file was skipped"); if (n > 0) CorePushEvent(L"Excluded files", t->name + L": " + std::to_wstring(n) + L" file(s) match the exclude pattern"); }
}
void AutoOnComplete(Torrent* t) { t->crossSeed = false; FlowOnComplete(t); ReliabilityOnComplete(t); }

static std::map<int, int> g_csSeen; // cross-seed guard: torrent id -> saw checking
void AutoTick(u64 now) {
    // cross-seed guard: if the verified data is not complete, never let the client download over somebody else's files
    for (auto t : g_torrents) if (t->crossSeed) {
        if (t->state == TS_CHECKING) { g_csSeen[t->id] = 1; continue; }
        if (!g_csSeen.count(t->id)) continue;
        g_csSeen.erase(t->id); t->crossSeed = false;
        if (!CoreIsComplete(t)) { eng::Pause(t->id); CorePushEvent(L"Cross-seed", t->name + L" \x2014 the existing files do not match this torrent; paused so they are not overwritten"); }
        else CorePushEvent(L"Cross-seed", t->name + L" \x2014 verified, seeding from the existing files");
    }
    MergeRound(now);
    if (now - g_lastRule >= (u64)std::max(1, g_set.XInt("rule_interval", 60)) * 1000) { g_lastRule = now; RulesRun(now); }
    if (g_repDirty && now - g_repSaved > 300000) { g_repSaved = now; RepSave(); }
    FlowTick(now);
    ReliabilityTick(now); InsightTick(now);
}
void AutoInit() { RepLoad(); RulesLoad(); g_repSaved = NowMs(); FlowInit(); }
void AutoShutdown() { RepSave(); FlowShutdown(); }
