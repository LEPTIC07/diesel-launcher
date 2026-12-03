// Diesel Launcher - GOG / EA / Ubisoft import, play time from GOG Galaxy and itch
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- GOG Galaxy games (registry), imported as added games
struct GogGame { wstring id, name, exe, dir, args; };
static vector<GogGame> FindGogGames() {
    vector<GogGame> out;
    HKEY root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\GOG.com\\Games", 0, KEY_READ, &root) != ERROR_SUCCESS &&
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games", 0, KEY_READ, &root) != ERROR_SUCCESS) return out;
    wchar_t sub[256];
    for (DWORD i = 0; RegEnumKeyW(root, i, sub, 256) == ERROR_SUCCESS; i++) {
        HKEY k; if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        auto val = [&](const wchar_t* n) { wchar_t b[1024]; DWORD sz = sizeof(b), t = 0; if (RegQueryValueExW(k, n, nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS && t == REG_SZ) return wstring(b); return wstring(); };
        GogGame g{sub, val(L"gameName"), val(L"exe"), val(L"workingDir"), val(L"launchParam")};
        if (g.dir.empty()) g.dir = val(L"path");
        if (!g.name.empty() && !g.exe.empty() && Exists(g.exe)) out.push_back(g);
        RegCloseKey(k);
    }
    RegCloseKey(root);
    std::sort(out.begin(), out.end(), [](const GogGame& a, const GogGame& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
// the game's own exe inside an install folder: the biggest .exe in the folder or one level down (no setup / crash / redist tools)
static wstring MainExeIn(const wstring& dir) {
    wstring best; unsigned long long bestSz = 0;
    std::function<void(const wstring&, int)> scan = [&](const wstring& d, int depth) {
        WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            wstring n = fd.cFileName; if (n == L"." || n == L"..") continue;
            wstring l = Lower(n);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (depth < 1 && l.find(L"redist") == wstring::npos && l.find(L"support") == wstring::npos && l.find(L"__installer") == wstring::npos && l != L"cleanup") scan(d + L"\\" + n, depth + 1);
                continue;
            }
            if (l.size() < 5 || l.substr(l.size() - 4) != L".exe") continue;
            bool skip = false;
            for (auto k : {L"unins", L"setup", L"crash", L"report", L"redist", L"vc_", L"dxsetup", L"easyanticheat", L"battleye", L"touchup", L"cleanup", L"activation", L"helper", L"updater"}) if (l.find(k) != wstring::npos) skip = true;
            if (skip) continue;
            unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (sz > bestSz) { bestSz = sz; best = d + L"\\" + n; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    };
    scan(dir, 0);
    return best;
}
// EA app (and older Origin) games: Windows' list of installed programs, publisher Electronic Arts
static vector<GogGame> FindEaGames() {
    vector<GogGame> out;
    for (const wchar_t* root : {L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"}) {
        HKEY r; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, root, 0, KEY_READ, &r) != ERROR_SUCCESS) continue;
        wchar_t sub[256];
        for (DWORD i = 0; RegEnumKeyW(r, i, sub, 256) == ERROR_SUCCESS; i++) {
            HKEY k; if (RegOpenKeyExW(r, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
            auto val = [&](const wchar_t* n) { wchar_t b[1024]; DWORD sz = sizeof(b), t = 0; if (RegQueryValueExW(k, n, nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS && (t == REG_SZ || t == REG_EXPAND_SZ)) return wstring(b); return wstring(); };
            wstring pub = Lower(val(L"Publisher")), name = val(L"DisplayName"), dir = val(L"InstallLocation");
            RegCloseKey(k);
            if (pub.find(L"electronic arts") == wstring::npos || name.empty() || dir.empty()) continue;
            wstring ln = Lower(name);
            if (ln == L"ea app" || ln.find(L"origin") == 0 || ln.find(L"ea desktop") != wstring::npos) continue;   // the store itself
            while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'"')) dir.pop_back();
            if (!dir.empty() && dir[0] == L'"') dir.erase(0, 1);
            wstring exe = MainExeIn(dir);
            if (exe.empty()) continue;
            bool dup = false; for (auto& o : out) if (!_wcsicmp(o.exe.c_str(), exe.c_str())) dup = true;
            if (!dup) out.push_back({sub, name, exe, dir, L""});
        }
        RegCloseKey(r);
    }
    std::sort(out.begin(), out.end(), [](const GogGame& a, const GogGame& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
// Ubisoft Connect games: its own install list (folder per game id), names from Windows' list of installed programs
static vector<GogGame> FindUbiGames() {
    vector<GogGame> out;
    HKEY r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Ubisoft\\Launcher\\Installs", 0, KEY_READ, &r) != ERROR_SUCCESS) return out;
    wchar_t sub[64];
    for (DWORD i = 0; RegEnumKeyW(r, i, sub, 64) == ERROR_SUCCESS; i++) {
        HKEY k; if (RegOpenKeyExW(r, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        wchar_t b[1024]; DWORD sz = sizeof(b), t = 0; wstring dir;
        if (RegQueryValueExW(k, L"InstallDir", nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS) dir = b;
        RegCloseKey(k);
        for (auto& c : dir) if (c == L'/') c = L'\\';
        while (!dir.empty() && dir.back() == L'\\') dir.pop_back();
        if (dir.empty()) continue;
        wstring name;
        HKEY u;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Uplay Install " + wstring(sub)).c_str(), 0, KEY_READ, &u) == ERROR_SUCCESS) {
            sz = sizeof(b); if (RegQueryValueExW(u, L"DisplayName", nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS) name = b;
            RegCloseKey(u);
        }
        if (name.empty()) name = dir.substr(dir.find_last_of(L'\\') + 1);
        wstring exe = MainExeIn(dir);
        if (!exe.empty()) out.push_back({sub, name, exe, dir, L""});
    }
    RegCloseKey(r);
    std::sort(out.begin(), out.end(), [](const GogGame& a, const GogGame& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
static bool InLibraryExe(const wstring& exe) {
    for (auto& g : g_games) if (!g.removed && !_wcsicmp(g.exe.c_str(), exe.c_str())) return true;
    return false;
}
static int AddGameQuiet(const wstring& exe, const wstring& name, const wstring& args, const wstring& dir);
static void ImportStore(int store);
static void ImportGog() { ImportStore(0); }
static void ImportStore(int store) {   // 0 GOG, 1 EA app, 2 Ubisoft Connect
    static const wchar_t* SN[3] = {L"GOG", L"EA", L"Ubisoft"};
    auto list = store == 0 ? FindGogGames() : store == 1 ? FindEaGames() : FindUbiGames();
    int added = 0;
    vector<int> fresh;
    for (auto& gg : list) {
        if (InLibraryExe(gg.exe)) continue;
        int gi = AddGameQuiet(gg.exe, gg.name, gg.args, gg.dir);
        if (gi < 0) break;
        CustSet(g_games[gi].key, L"Source", SN[store]);
        if (store == 0) CustSet(g_games[gi].key, L"GogId", gg.id);
        fresh.push_back(gi); added++;
    }
    Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE);
    if (!added) { Toast(list.empty() ? L"No " + wstring(SN[store]) + L" games found on this PC" : L"All " + wstring(SN[store]) + L" games are in your library already", 4000); return; }
    Toast(L"Imported " + std::to_wstring(added) + L" " + SN[store] + L" game" + (added == 1 ? L"" : L"s"), 4000);
    Log(L"Imported " + std::to_wstring(added) + L" " + SN[store] + L" games");
    if (!IniStr(L"Launcher", L"SteamGridDBKey").empty()) { for (int gi : fresh) g_sgdbQueue.push_back(gi); if (!g_sgdbBusy) SgdbAutoNext(); }   // covers and banners for them
}
// ---------------------------------------------------------------- play time from other launchers
// GOG Galaxy 2.0 and the itch app keep play time in SQLite databases on this PC. A small read-only SQLite reader
// (tables only, WAL included) gets it out without any library. Epic, EA app and Ubisoft Connect keep none locally.
struct SqlVal { int t = 0; long long i = 0; double f = 0; std::string s; };   // t: 0 null, 1 int, 2 float, 3 text/blob
struct SqlDb {
    std::string d; uint32_t ps = 0, us = 0; std::unordered_map<uint32_t, std::string> wal;
    static uint32_t BE(const unsigned char* p, int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v = (v << 8) | p[i]; return v; }
    bool Open(const wstring& file) {
        d = ReadShared(file, 512u << 20);
        if (d.size() < 512 || d.compare(0, 16, std::string("SQLite format 3\0", 16)) != 0) return false;
        const unsigned char* h = (const unsigned char*)d.data();
        ps = BE(h + 16, 2); if (ps == 1) ps = 65536;
        us = ps - h[20];
        std::string w = ReadShared(file + L"-wal", 512u << 20);   // committed pages not yet written back
        if (w.size() >= 32) {
            const unsigned char* wh = (const unsigned char*)w.data();
            uint32_t wps = BE(wh + 8, 4), s1 = BE(wh + 16, 4), s2 = BE(wh + 20, 4);
            if ((BE(wh, 4) & 0xfffffffe) == 0x377f0682 && wps == ps) {
                std::unordered_map<uint32_t, std::string> pend;
                for (size_t off = 32; off + 24 + ps <= w.size(); off += 24 + ps) {
                    const unsigned char* f = wh + off;
                    if (BE(f + 8, 4) != s1 || BE(f + 12, 4) != s2) break;
                    pend[BE(f, 4)] = w.substr(off + 24, ps);
                    if (BE(f + 4, 4)) { for (auto& e : pend) wal[e.first] = e.second; pend.clear(); }   // commit frame
                }
            }
        }
        return ps >= 512;
    }
    const unsigned char* Page(uint32_t n) {
        auto it = wal.find(n); if (it != wal.end()) return (const unsigned char*)it->second.data();
        if (n == 0 || (size_t)n * ps > d.size()) return nullptr;
        return (const unsigned char*)d.data() + (size_t)(n - 1) * ps;
    }
    static long long Var(const unsigned char*& p, const unsigned char* end) {
        long long v = 0;
        for (int i = 0; i < 9 && p < end; i++) { unsigned char c = *p++; if (i == 8) return (v << 8) | c; v = (v << 7) | (c & 0x7f); if (!(c & 0x80)) return v; }
        return v;
    }
    std::string Payload(const unsigned char* pg, const unsigned char* cell, long long P) {   // cell content incl. overflow pages
        long long M = ((long long)(us - 12) * 32 / 255) - 23, X = us - 35, local = P;
        if (P > X) { long long K = M + ((P - M) % (us - 4)); local = K <= X ? K : M; }
        if (cell + local > pg + ps) return {};
        std::string out((const char*)cell, (size_t)local);
        uint32_t next = local < P ? BE(cell + local, 4) : 0; int guard = 0;
        while (next && (long long)out.size() < P && guard++ < 100000) {
            const unsigned char* op = Page(next); if (!op) break;
            size_t take = (size_t)std::min<long long>(us - 4, P - (long long)out.size());
            out.append((const char*)op + 4, take); next = BE(op, 4);
        }
        return out;
    }
    static vector<SqlVal> Record(const std::string& r) {
        vector<SqlVal> v; const unsigned char* b = (const unsigned char*)r.data(), *e = b + r.size(), *p = b;
        long long hs = Var(p, e); const unsigned char* he = b + hs, *body = he;
        vector<long long> types; while (p < he && p < e) types.push_back(Var(p, e));
        for (long long t : types) {
            SqlVal x;
            static const int isz[10] = {0, 1, 2, 3, 4, 6, 8, 8, 0, 0};
            if (t >= 1 && t <= 6) { int n = isz[t]; if (body + n > e) break; long long q = (signed char)body[0]; for (int i = 1; i < n; i++) q = (q << 8) | body[i]; x.t = 1; x.i = q; body += n; }
            else if (t == 7) { if (body + 8 > e) break; uint64_t q = 0; for (int i = 0; i < 8; i++) q = (q << 8) | body[i]; memcpy(&x.f, &q, 8); x.t = 2; body += 8; }
            else if (t == 8 || t == 9) { x.t = 1; x.i = t - 8; }
            else if (t >= 12) { size_t n = (size_t)((t - (t & 1 ? 13 : 12)) / 2); if (body + n > e) break; x.t = 3; x.s.assign((const char*)body, n); body += n; }
            v.push_back(x);
        }
        return v;
    }
    void Walk(uint32_t pgno, const std::function<void(long long, vector<SqlVal>&)>& fn, int depth = 0) {
        const unsigned char* pg = Page(pgno); if (!pg || depth > 40) return;
        const unsigned char* h = pg + (pgno == 1 ? 100 : 0);
        int type = h[0], n = (int)BE(h + 3, 2), hl = type == 0x05 ? 12 : 8;
        for (int i = 0; i < n; i++) {
            uint32_t off = BE(h + hl + i * 2, 2); if (off >= ps) continue;
            const unsigned char* c = pg + off, *end = pg + ps;
            if (type == 0x05) { Walk(BE(c, 4), fn, depth + 1); continue; }
            if (type != 0x0d) return;
            long long P = Var(c, end), rowid = Var(c, end);
            std::string pl = Payload(pg, c, P); auto rec = Record(pl);
            fn(rowid, rec);
        }
        if (type == 0x05) Walk(BE(h + 8, 4), fn, depth + 1);
    }
    // rows of a table, as name -> value maps (an INTEGER PRIMARY KEY column is the rowid)
    vector<std::map<std::string, SqlVal>> Table(const std::string& name) {
        vector<std::map<std::string, SqlVal>> rows; uint32_t root = 0; std::string sql;
        Walk(1, [&](long long, vector<SqlVal>& r) { if (r.size() >= 5 && r[0].s == "table" && !_stricmp(r[1].s.c_str(), name.c_str())) { root = (uint32_t)r[3].i; sql = r[4].s; } });
        if (!root) return rows;
        vector<std::string> cols; int rowidCol = -1;
        size_t a = sql.find('('), z = sql.rfind(')');
        if (a == std::string::npos || z == std::string::npos) return rows;
        std::string body = sql.substr(a + 1, z - a - 1), cur; int depth = 0;
        auto add = [&](std::string c) {
            size_t i = 0; while (i < c.size() && isspace((unsigned char)c[i])) i++;
            c = c.substr(i); std::string up; for (char ch : c) up += (char)toupper((unsigned char)ch);
            for (const char* k : {"PRIMARY", "UNIQUE", "FOREIGN", "CHECK", "CONSTRAINT"}) if (up.rfind(k, 0) == 0) return;
            std::string nm; size_t j = 0;
            if (j < c.size() && (c[j] == '"' || c[j] == '`' || c[j] == '[')) { char q = c[j] == '[' ? ']' : c[j]; j++; while (j < c.size() && c[j] != q) nm += c[j++]; }
            else while (j < c.size() && !isspace((unsigned char)c[j])) nm += c[j++];
            if (up.find("INTEGER PRIMARY KEY") != std::string::npos) rowidCol = (int)cols.size();
            cols.push_back(nm);
        };
        for (char ch : body) { if (ch == '(') depth++; if (ch == ')') depth--; if (ch == ',' && depth == 0) { add(cur); cur.clear(); } else cur += ch; }
        add(cur);
        Walk(root, [&](long long rowid, vector<SqlVal>& r) {
            std::map<std::string, SqlVal> m;
            for (size_t i = 0; i < cols.size(); i++) {
                SqlVal v = i < r.size() ? r[i] : SqlVal();
                if ((int)i == rowidCol && v.t == 0) { v.t = 1; v.i = rowid; }
                m[cols[i]] = v;
            }
            rows.push_back(m);
        });
        return rows;
    }
};
static long long ParseUtc(const std::string& t) {   // "2024-05-01 18:22:10" or "2024-05-01T18:22:10..." -> unix time (UTC)
    int Y, Mo, D, h = 0, mi = 0, se = 0;
    if (sscanf(t.c_str(), "%d-%d-%d%*c%d:%d:%d", &Y, &Mo, &D, &h, &mi, &se) < 3) return 0;
    Y -= Mo <= 2; long long era = (Y >= 0 ? Y : Y - 399) / 400; unsigned yoe = (unsigned)(Y - era * 400);
    unsigned doy = (153 * (Mo + (Mo > 2 ? -3 : 9)) + 2) / 5 + D - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + (long long)doe - 719468) * 86400 + h * 3600 + mi * 60 + se;
}
static wstring GalaxyDb() { wchar_t b[MAX_PATH]; ExpandEnvironmentStringsW(L"%ProgramData%\\GOG.com\\Galaxy\\storage\\galaxy-2.0.db", b, MAX_PATH); return b; }
static wstring ItchDb() { wchar_t b[MAX_PATH]; ExpandEnvironmentStringsW(L"%APPDATA%\\itch\\db\\butler.db", b, MAX_PATH); return b; }
struct ExtTime { wstring title, key; long long secs = 0, last = 0; };
static int ExtMatch(const ExtTime& e, const std::unordered_map<wstring, wstring>& gogExe) {
    if (e.key.rfind(L"gog_", 0) == 0) {
        auto it = gogExe.find(e.key.substr(4));
        if (it != gogExe.end()) for (int i = 0; i < (int)g_games.size(); i++) if (!g_games[i].removed && !g_games[i].child && !_wcsicmp(g_games[i].exe.c_str(), it->second.c_str())) return i;
        for (int i = 0; i < (int)g_games.size(); i++) if (!g_games[i].removed && !g_games[i].child && CustStr(g_games[i].key, L"GogId") == e.key.substr(4)) return i;
    }
    if (e.key.rfind(L"epic_", 0) == 0) for (int i = 0; i < (int)g_games.size(); i++) if (g_games[i].epic && !g_games[i].removed && !_wcsicmp(g_games[i].appid.c_str(), e.key.substr(5).c_str())) return i;
    wstring t = Squash(e.title); if (t.empty()) return -1;
    for (int i = 0; i < (int)g_games.size(); i++) { const Game& g = g_games[i]; if (!g.removed && !g.steam && !g.child && (Squash(g.origName) == t || Squash(g.name) == t)) return i; }
    return -1;
}
static void ImportPlaytime(bool quiet) {
    vector<ExtTime> found; int sources = 0;
    SqlDb db;
    if (db.Open(GalaxyDb())) {   // GOG Galaxy: GameTimes (minutes), LastPlayedDates, titles from GamePieces
        sources++;
        std::map<wstring, ExtTime> byKey;
        for (auto& r : db.Table("GameTimes")) {
            wstring k = FromUtf8(r["releaseKey"].s); long long m = r["minutesInGame"].i;
            if (k.empty() || k.rfind(L"steam_", 0) == 0) continue;
            ExtTime& e = byKey[k]; e.key = k; e.secs = std::max(e.secs, m * 60);
        }
        for (auto& r : db.Table("LastPlayedDates")) {
            wstring k = FromUtf8(r["gameReleaseKey"].s); auto it = byKey.find(k);
            if (it != byKey.end()) it->second.last = std::max(it->second.last, ParseUtc(r["lastPlayedDate"].s));
        }
        long long titleType = -1;
        for (auto& r : db.Table("GamePieceTypes")) if (r["type"].s == "title") titleType = r["id"].i;
        if (titleType >= 0) for (auto& r : db.Table("GamePieces")) {
            if (r["gamePieceTypeId"].i != titleType) continue;
            auto it = byKey.find(FromUtf8(r["releaseKey"].s)); if (it == byKey.end()) continue;
            const std::string& v = r["value"].s; size_t a = v.find("\"title\":\"");
            if (a != std::string::npos) { size_t b = v.find('"', a + 9); if (b != std::string::npos) it->second.title = FromUtf8(v.substr(a + 9, b - a - 9)); }
        }
        for (auto& e : byKey) if (e.second.secs > 0) found.push_back(e.second);
    }
    SqlDb it;
    if (it.Open(ItchDb())) {   // itch app: caves (installs) with seconds_run, games with titles
        sources++;
        std::map<long long, wstring> titles;
        for (auto& r : it.Table("games")) titles[r["id"].i] = FromUtf8(r["title"].s);
        for (auto& r : it.Table("caves")) {
            ExtTime e; e.title = titles[r["game_id"].i]; e.secs = r["seconds_run"].i; e.last = ParseUtc(r["last_touched_at"].s);
            if (e.secs > 0) found.push_back(e);
        }
    }
    std::unordered_map<wstring, wstring> gogExe;
    for (auto& gg : FindGogGames()) gogExe[gg.id] = gg.exe;
    int updated = 0, matched = 0;
    for (auto& e : found) {
        int gi = ExtMatch(e, gogExe); if (gi < 0) continue;
        matched++;
        Game& g = g_games[gi]; bool ch = false;
        if (e.secs > g.playSec) { g.playSec = e.secs; CustSet(g.key, L"Playtime", std::to_wstring(g.playSec)); ch = true; }   // the higher value wins, nothing is added twice
        if (e.last > g.lastPlayed && e.last < (long long)time(nullptr) + 86400) { g.lastPlayed = e.last; CustSet(g.key, L"LastPlayed", std::to_wstring(g.lastPlayed)); ch = true; }
        if (ch) updated++;
    }
    Log(L"Play time import: " + std::to_wstring(found.size()) + L" entries from " + std::to_wstring(sources) + L" launcher(s), " + std::to_wstring(matched) + L" matched, " + std::to_wstring(updated) + L" updated");
    if (updated) { Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); }
    if (!quiet || updated) Toast(!sources ? wstring(L"No GOG Galaxy or itch data found on this PC") : updated ? L"Play time updated for " + std::to_wstring(updated) + L" game" + (updated == 1 ? L"" : L"s") : wstring(L"Play time is already up to date"), 4000);
}
