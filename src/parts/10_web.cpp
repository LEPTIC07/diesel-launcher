// Diesel Launcher - Steam Web API, downloads, owned games, artwork and per-game actions
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- Steam Web API + artwork downloads (background)
static void ResetCover(Game& g);
static void ReleaseLogo();
static bool HttpGet(const wchar_t* host, const wstring& path, std::string& out, DWORD& status, const wchar_t* hdr = nullptr) {
    out.clear(); status = 0;
    bool ok = false;
    HINTERNET ses = WinHttpOpen(L"DieselLauncher/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 8000, 8000, 15000, 20000);
    HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (req && WinHttpSendRequest(req, hdr ? hdr : WINHTTP_NO_ADDITIONAL_HEADERS, hdr ? (DWORD)-1L : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD len = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail) {
            size_t old = out.size(); out.resize(old + avail);
            DWORD rd = 0;
            if (!WinHttpReadData(req, &out[old], avail, &rd)) break;
            out.resize(old + rd);
            if (out.size() > 32u * 1024 * 1024) break;
        }
        ok = true;
    }
    if (!ok) { wchar_t eb[16]; swprintf(eb, 16, L"%lu", GetLastError()); Log(L"Web: no connection to " + wstring(host) + L" (error " + eb + L") " + RedactKey(path)); }
    else if (status >= 400) Log(L"Web: HTTP " + std::to_wstring(status) + L" from " + wstring(host) + RedactKey(path));
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}
static bool DownloadTo(const wchar_t* host, const wstring& path, const wstring& file) {
    std::string data; DWORD st;
    if (!HttpGet(host, path, data, st) || st != 200 || data.size() < 512) return false;
    CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
    HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w; WriteFile(f, data.data(), (DWORD)data.size(), &w, nullptr);
    CloseHandle(f);
    return w == data.size();
}

// minimal JSON reading for GetOwnedGames: {"response":{"game_count":N,"games":[{"appid":..,"name":"..",...},...]}}
struct OwnedEntry { wstring appid, name; long long mins = 0, last = 0; };
static wstring JsonStr(const wstring& t, size_t& i) {   // i at opening quote
    wstring r; i++;
    while (i < t.size() && t[i] != L'"') {
        if (t[i] == L'\\' && i + 1 < t.size()) {
            wchar_t c = t[++i];
            if (c == L'n') r += L'\n'; else if (c == L't') r += L'\t'; else if (c == L'r') {}
            else if (c == L'u' && i + 4 < t.size()) { r += (wchar_t)wcstoul(t.substr(i + 1, 4).c_str(), nullptr, 16); i += 4; }
            else r += c;
        } else r += t[i];
        i++;
    }
    i++;
    return r;
}
static void JsonSkip(const wstring& t, size_t& i) {   // skip any value
    while (i < t.size() && iswspace(t[i])) i++;
    if (i >= t.size()) return;
    if (t[i] == L'"') { JsonStr(t, i); return; }
    if (t[i] == L'{' || t[i] == L'[') {
        int d = 0;
        while (i < t.size()) {
            if (t[i] == L'"') { JsonStr(t, i); continue; }
            if (t[i] == L'{' || t[i] == L'[') d++;
            else if (t[i] == L'}' || t[i] == L']') { d--; if (d == 0) { i++; return; } }
            i++;
        }
        return;
    }
    while (i < t.size() && t[i] != L',' && t[i] != L'}' && t[i] != L']') i++;
}
static bool ParseOwned(const wstring& t, vector<OwnedEntry>& out) {
    size_t i = t.find(L"\"games\"");
    if (i == wstring::npos) return false;
    i = t.find(L'[', i);
    if (i == wstring::npos) return false;
    i++;
    for (;;) {
        while (i < t.size() && (iswspace(t[i]) || t[i] == L',')) i++;
        if (i >= t.size() || t[i] != L'{') break;
        i++;
        OwnedEntry e;
        for (;;) {
            while (i < t.size() && (iswspace(t[i]) || t[i] == L',')) i++;
            if (i >= t.size() || t[i] == L'}') { i++; break; }
            if (t[i] != L'"') return false;
            wstring k = JsonStr(t, i);
            while (i < t.size() && (iswspace(t[i]) || t[i] == L':')) i++;
            if (k == L"name" && i < t.size() && t[i] == L'"') e.name = JsonStr(t, i);
            else if (k == L"appid" || k == L"playtime_forever" || k == L"rtime_last_played") {
                size_t st = i; JsonSkip(t, i);
                wstring num = t.substr(st, i - st);
                if (k == L"appid") e.appid = std::to_wstring(_wtoi64(num.c_str()));
                else if (k == L"playtime_forever") e.mins = _wtoi64(num.c_str());
                else e.last = _wtoi64(num.c_str());
            } else JsonSkip(t, i);
        }
        if (!e.appid.empty() && e.appid != L"0") out.push_back(e);
    }
    return true;
}

static volatile LONG g_fetching = 0;
static bool ManifestInstalled(const wstring& appid, wstring* dir, unsigned long long* size);
static DWORD WINAPI OwnedFetch(LPVOID) {
    wstring path = L"/IPlayerService/GetOwnedGames/v1/?key=" + g_apiKey + L"&steamid=" + g_steamId +
                   L"&include_appinfo=1&include_played_free_games=1&format=json";
    std::string raw; DWORD st = 0;
    bool ok = HttpGet(L"api.steampowered.com", path, raw, st);
    int err = !ok ? 1 : (st == 401 || st == 403) ? 2 : st != 200 ? 3 : 0;
    auto* list = new vector<OwnedEntry>();
    if (!err) {
        int n = MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0);
        wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), &w[0], n);
        if (!ParseOwned(w, *list)) err = 4;   // {"response":{}} = no game details visible
    }
    if (err) { delete list; PostMessageW(g_hwnd, WM_APP + 4, err, (LPARAM)st); InterlockedExchange(&g_fetching, 0); return 0; }
    // offline cache
    std::string out;
    for (auto& e : *list) {
        wstring line = e.appid + L"\t" + std::to_wstring(e.mins) + L"\t" + std::to_wstring(e.last) + L"\t" + e.name + L"\r\n";
        int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), &u[0], n, nullptr, nullptr);
        out += u;
    }
    HANDLE f = CreateFileW((g_dir + L"\\steam_owned.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, out.data(), (DWORD)out.size(), &w, nullptr); CloseHandle(f); }
    vector<wstring> needArt;
    for (auto& e : *list) {
        if (ManifestInstalled(e.appid, nullptr, nullptr)) continue;
        if (FindGrid(e.appid, L"p").empty() && FindArt(e.appid, L"library_600x900", L".jpg").empty() &&
            CachedArt(e.appid, L"cover").empty() && CachedArt(e.appid, L"header").empty()) needArt.push_back(e.appid);
    }
    PostMessageW(g_hwnd, WM_APP + 2, 0, (LPARAM)list);   // UI thread merges and frees the list
    // covers for games Steam has no local pictures of (newer games may use other file names, then we keep the placeholder)
    for (auto& id : needArt) {
        wstring base = L"/steam/apps/" + id + L"/";
        bool got = DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"library_600x900.jpg", g_dir + L"\\cache\\" + id + L"_cover.jpg");
        if (!got) DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"header.jpg", g_dir + L"\\cache\\" + id + L"_header.jpg");
        PostMessageW(g_hwnd, WM_APP + 3, (WPARAM)_wtoi(id.c_str()), 0);
    }
    InterlockedExchange(&g_fetching, 0);
    return 0;
}
static void StartOwnedFetch() {
    if (g_apiKey.empty() || g_steamId.empty() || g_steam.empty()) return;
    if (InterlockedExchange(&g_fetching, 1)) return;
    HANDLE t = CreateThread(nullptr, 0, OwnedFetch, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else InterlockedExchange(&g_fetching, 0);
}
static DWORD WINAPI HeroFetch(LPVOID p) {   // banner + logo for a game page of an uninstalled game
    wstring id = *(wstring*)p; delete (wstring*)p;
    wstring base = L"/steam/apps/" + id + L"/";
    DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"library_hero.jpg", g_dir + L"\\cache\\" + id + L"_hero.jpg");
    DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"logo.png", g_dir + L"\\cache\\" + id + L"_logo.png");
    PostMessageW(g_hwnd, WM_APP + 3, (WPARAM)_wtoi(id.c_str()), 1);
    return 0;
}

// ---- small JSON reader (for the achievement APIs)
struct JVal {
    int t = 0;   // 0 null, 1 bool, 2 number, 3 string, 4 array, 5 object
    double n = 0; bool b = false; wstring s; vector<JVal> a; vector<std::pair<wstring, JVal>> o;
    const JVal* get(const wchar_t* k) const { for (auto& p : o) if (p.first == k) return &p.second; return nullptr; }
    double num() const { return t == 2 ? n : t == 3 ? _wtof(s.c_str()) : t == 1 ? (b ? 1 : 0) : 0; }
    wstring str() const { return t == 3 ? s : L""; }
};
static bool JParse(const wstring& t, size_t& i, JVal& v, int depth = 0) {
    while (i < t.size() && iswspace(t[i])) i++;
    if (i >= t.size() || depth > 64) return false;
    wchar_t c = t[i];
    if (c == L'"') { v.t = 3; v.s = JsonStr(t, i); return true; }
    if (c == L'{' || c == L'[') {
        bool obj = c == L'{'; v.t = obj ? 5 : 4; i++;
        for (;;) {
            while (i < t.size() && (iswspace(t[i]) || t[i] == L',')) i++;
            if (i >= t.size()) return false;
            if (t[i] == (obj ? L'}' : L']')) { i++; return true; }
            wstring key;
            if (obj) {
                if (t[i] != L'"') return false;
                key = JsonStr(t, i);
                while (i < t.size() && (iswspace(t[i]) || t[i] == L':')) i++;
            }
            JVal child;
            if (!JParse(t, i, child, depth + 1)) return false;
            if (obj) v.o.push_back({key, std::move(child)}); else v.a.push_back(std::move(child));
        }
    }
    if (t.compare(i, 4, L"true") == 0) { v.t = 1; v.b = true; i += 4; return true; }
    if (t.compare(i, 5, L"false") == 0) { v.t = 1; i += 5; return true; }
    if (t.compare(i, 4, L"null") == 0) { v.t = 0; i += 4; return true; }
    size_t st = i;
    while (i < t.size() && (iswdigit(t[i]) || t[i] == L'-' || t[i] == L'+' || t[i] == L'.' || t[i] == L'e' || t[i] == L'E')) i++;
    if (i == st) return false;
    v.t = 2; v.n = _wtof(t.substr(st, i - st).c_str());
    return true;
}
static bool GetJson(const wstring& path, JVal& out, DWORD& status) {
    std::string raw;
    if (!HttpGet(L"api.steampowered.com", path, raw, status)) return false;
    int n = MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0);
    wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), &w[0], n);
    size_t i = 0;
    return JParse(w, i, out);
}
static bool DownloadUrl(const wstring& url, const wstring& file) {   // https://host/path
    size_t a = url.find(L"://");
    if (a == wstring::npos) return false;
    size_t b = url.find(L'/', a + 3);
    if (b == wstring::npos) return false;
    wstring host = url.substr(a + 3, b - a - 3);
    return DownloadTo(host.c_str(), url.substr(b), file);
}
struct AchIcons { wstring appid; int gen; vector<std::pair<int, Bitmap*>> icons; };
struct AchReq { wstring appid; int gen; };
static DWORD WINAPI AchFetch(LPVOID p) {
    AchReq rq = *(AchReq*)p; delete (AchReq*)p;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const wstring& id = rq.appid;
    auto* res = new AchSet(); res->gen = rq.gen; res->state = 2;
    DWORD st = 0; JVal schema;
    if (!GetJson(L"/ISteamUserStats/GetSchemaForGame/v2/?key=" + g_apiKey + L"&appid=" + id + L"&l=english", schema, st) || st != 200) {
        res->state = 3; res->err = st ? L"Steam could not load the achievement list (HTTP " + std::to_wstring(st) + L")." : L"No connection to Steam.";
        PostMessageW(g_hwnd, WM_APP + 6, 0, (LPARAM)res); CoUninitialize(); return 0;
    }
    const JVal* game = schema.get(L"game");
    const JVal* stats = game ? game->get(L"availableGameStats") : nullptr;
    const JVal* achs = stats ? stats->get(L"achievements") : nullptr;
    if (!achs || achs->a.empty()) { res->state = 4; PostMessageW(g_hwnd, WM_APP + 6, 0, (LPARAM)res); CoUninitialize(); return 0; }
    for (auto& a : achs->a) {
        Ach x;
        if (auto v = a.get(L"name")) x.api = v->str();
        if (auto v = a.get(L"displayName")) x.name = v->str();
        if (auto v = a.get(L"description")) x.desc = v->str();
        if (auto v = a.get(L"icon")) x.icon = v->str();
        if (auto v = a.get(L"icongray")) x.iconGray = v->str();
        if (auto v = a.get(L"hidden")) x.hidden = v->num() != 0;
        if (x.name.empty()) x.name = x.api;
        res->list.push_back(x);
    }
    std::unordered_map<wstring, int> byApi;
    for (int i = 0; i < (int)res->list.size(); i++) byApi[res->list[i].api] = i;
    JVal pl;
    if (GetJson(L"/ISteamUserStats/GetPlayerAchievements/v1/?key=" + g_apiKey + L"&steamid=" + g_steamId + L"&appid=" + id, pl, st)) {
        const JVal* ps = pl.get(L"playerstats");
        const JVal* list = ps ? ps->get(L"achievements") : nullptr;
        if (list) {
            for (auto& a : list->a) {
                const JVal* n = a.get(L"apiname");
                if (!n) continue;
                auto f = byApi.find(n->str());
                if (f == byApi.end()) continue;
                Ach& x = res->list[f->second];
                if (auto v = a.get(L"achieved")) x.done = v->num() != 0;
                if (auto v = a.get(L"unlocktime")) x.when = (long long)v->num();
                if (x.done) res->done++;
            }
        } else {
            const JVal* e = ps ? ps->get(L"error") : nullptr;
            res->state = 3;
            res->err = e && !e->str().empty() ? L"Steam: " + e->str() + L" (set 'Game details' to Public in your Steam privacy settings)."
                                              : L"Your unlocked achievements could not be read.";
        }
    }
    JVal gl;
    if (GetJson(L"/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v2/?gameid=" + id, gl, st)) {
        const JVal* ap = gl.get(L"achievementpercentages");
        const JVal* list = ap ? ap->get(L"achievements") : nullptr;
        if (list) for (auto& a : list->a) {
            const JVal* n = a.get(L"name"); const JVal* pc = a.get(L"percent");
            if (!n || !pc) continue;
            auto f = byApi.find(n->str());
            if (f != byApi.end()) res->list[f->second].pct = pc->num();
        }
    }
    vector<Ach> copy = res->list;   // the UI owns res after posting
    PostMessageW(g_hwnd, WM_APP + 6, 0, (LPARAM)res);
    // icons, in batches so they appear while loading
    wstring dir = g_dir + L"\\cache\\ach";
    CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\" + id;
    CreateDirectoryW(dir.c_str(), nullptr);
    auto* batch = new AchIcons{id, rq.gen, {}};
    for (int i = 0; i < (int)copy.size(); i++) {
        const Ach& a = copy[i];
        wstring url = a.done || a.iconGray.empty() ? a.icon : a.iconGray;
        if (url.empty()) continue;
        wstring safe;
        for (wchar_t c : a.api) safe += iswalnum(c) ? c : L'_';
        wstring file = dir + L"\\" + safe + (a.done ? L"" : L"_g") + L".jpg";
        if (!Exists(file)) DownloadUrl(url, file);
        if (Bitmap* b = WicLoad(file, S(64), S(64), true)) batch->icons.push_back({i, b});
        if (batch->icons.size() >= 12) { PostMessageW(g_hwnd, WM_APP + 7, 0, (LPARAM)batch); batch = new AchIcons{id, rq.gen, {}}; }
    }
    PostMessageW(g_hwnd, WM_APP + 7, 0, (LPARAM)batch);
    CoUninitialize();
    return 0;
}
static void RequestAch(const wstring& appid, bool) {
    if (g_apiKey.empty() || g_steamId.empty()) return;
    AchSet& s = g_ach[appid];
    if (s.state == 1) return;
    s.state = 1; s.gen = ++g_achGen;
    HANDLE t = CreateThread(nullptr, 0, AchFetch, new AchReq{appid, s.gen}, 0, nullptr);
    if (t) CloseHandle(t);
}
static void AchArrived(AchSet* r) {
    for (auto& kv : g_ach) {
        if (kv.second.gen != r->gen) continue;
        for (auto& a : kv.second.list) delete a.bmp;
        kv.second = std::move(*r);
        kv.second.fetched = GetTickCount64();
        break;
    }
    delete r;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void AchIconsArrived(AchIcons* b) {
    auto it = g_ach.find(b->appid);
    for (auto& p : b->icons) {
        if (it != g_ach.end() && it->second.gen == b->gen && p.first < (int)it->second.list.size()) {
            delete it->second.list[p.first].bmp;
            it->second.list[p.first].bmp = p.second;
        } else delete p.second;
    }
    delete b;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// toast message in the title bar
static bool NoteWorthy(const wstring& t) {   // problems, updates, downloads, imports: kept in the bell list; everything else is just a short message
    wstring l = t; CharLowerBuffW(&l[0], (DWORD)l.size());
    for (auto k : {L"could not", L"couldn't", L"can't", L"cannot", L"failed", L"error", L"rejected", L"crash", L"problem", L"not found", L"missing",
                   L"update", L"download", L"installed", L"uninstalled", L"import", L"no longer", L"is full"})
        if (l.find(k) != wstring::npos) return true;
    return false;
}
static void Toast(const wstring& t, int ms) {
    Log(L"Message: " + t);
    g_toastUndo = g_toastUndo && GetTickCount64() - g_undo.t < 250;   // same action as the undo step: keep its button
    if (NoteWorthy(t)) { g_notes.push_back({time(nullptr), t}); if (g_notes.size() > 60) g_notes.erase(g_notes.begin()); g_notesUnseen++; }
    if (!g_toastsOn && !g_forceToast) { InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_notifSound && !g_forceToast) Snd(SND_CLICK);
    if (GetTickCount64() >= g_toastUntil) g_toastT = GetTickCount64();   // a new message slides in
    g_toast = t;
    for (auto& ch : g_toast) if (ch == L'\n') ch = L' '; g_toastUntil = GetTickCount64() + ms;
    SetTimer(g_hwnd, 3, ms + 50, nullptr);
    Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void MergeOwned(vector<OwnedEntry>* list) {
    wstring exclude = IniStr(L"Launcher", L"Exclude");
    int added = 0, skipped = 0;
    for (auto& e : *list) {
        if (Game* g = FindSteamGame(e.appid)) {
            g->playSec = std::max(g->playSec, e.mins * 60);
            g->lastPlayed = std::max(g->lastPlayed, e.last);
            continue;
        }
        if (e.name.empty() || IsTool(e.appid, e.name, exclude)) continue;
        if (g_games.size() >= g_games.capacity()) { skipped++; continue; }
        Game g; g.steam = true; g.installed = false; g.appid = e.appid; g.name = e.name;
        g.key = L"steam_" + e.appid; g.playSec = e.mins * 60; g.lastPlayed = e.last;
        FillSteamArt(g);
        ApplyCustom(g);
        EnterCriticalSection(&g_cs);
        g_games.push_back(g);   // capacity reserved: the loader thread's view stays valid
        LeaveCriticalSection(&g_cs);
        g_steamIdx[e.appid] = (int)g_games.size() - 1;
        added++;
    }
    g_ownedCount = (int)list->size();
    delete list;
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    if (skipped) Toast(L"Steam: " + std::to_wstring(skipped) + L" more games appear after a restart");
    else if (added) Toast(L"Steam: " + std::to_wstring(added) + L" games added from your account");
}
static void ArtArrived(int appidNum, int kind) {
    Game* g = FindSteamGame(std::to_wstring(appidNum));
    if (!g) return;
    Game tmp; tmp.appid = g->appid; FillSteamArt(tmp);
    bool custom[3] = {!CustStr(g->key, L"Cover").empty(), !CustStr(g->key, L"Hero").empty(), !CustStr(g->key, L"Logo").empty()};
    EnterCriticalSection(&g_cs);
    if (!custom[0]) { g->cover = tmp.cover; g->origCover = tmp.cover; }
    g->header = tmp.header;
    if (!custom[1]) { g->hero = tmp.hero; g->origHero = tmp.hero; }
    if (!custom[2]) { g->logo = tmp.logo; g->origLogo = tmp.logo; }
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(*g);
    else {
        int gi = (int)(g - &g_games[0]);
        if (g_heroFor == gi) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
        if (g_logoFor == gi) ReleaseLogo();
        ResetCover(*g);
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// is a Steam app fully installed in any library? (also fills folder and size)
static bool ManifestInstalled(const wstring& appid, wstring* dir, unsigned long long* size) {
    for (auto& lib : g_steamLibs) {
        wstring apps = lib + L"\\steamapps\\";
        wstring f = apps + L"appmanifest_" + appid + L".acf";
        if (!Exists(f)) continue;
        int flags = 0; wstring inst; unsigned long long sz = 0;
        for (auto& kv : ParseVdf(ReadUtf8(f))) {
            if (kv.depth != 1) continue;
            if (!_wcsicmp(kv.k.c_str(), L"StateFlags")) flags = _wtoi(kv.v.c_str());
            else if (!_wcsicmp(kv.k.c_str(), L"installdir")) inst = kv.v;
            else if (!_wcsicmp(kv.k.c_str(), L"SizeOnDisk")) sz = _wcstoui64(kv.v.c_str(), nullptr, 10);
        }
        wstring d = apps + L"common\\" + inst;
        if (!(flags & 4) && !(sz > 0 && !inst.empty() && Exists(d))) continue;   // updating games may lack the "installed" flag
        if (dir) *dir = d;
        if (size) *size = sz;
        return true;
    }
    return false;
}
// notice games installed or uninstalled through Steam while the launcher is open
// ---- Steam install / download / update state, read from the app manifests (only re-parsed when they change)
struct MfInfo { int flags = 0; unsigned long long size = 0, toDl = 0, dl = 0, toSt = 0, st = 0; wstring dir; bool inst = false; };
static std::unordered_map<wstring, std::pair<ULONGLONG, MfInfo>> g_mf;   // manifest path -> (write stamp, parsed)
static void PollSteam() {
    if (g_steamLibs.empty() || !g_hwnd) return;
    std::unordered_map<wstring, const MfInfo*> byApp;
    std::unordered_set<wstring> seen;
    for (auto& lib : g_steamLibs) {
        wstring apps = lib + L"\\steamapps\\";
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((apps + L"appmanifest_*.acf").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            wstring n = fd.cFileName;   // appmanifest_<id>.acf
            if (n.size() <= 16) continue;
            wstring id = n.substr(12, n.size() - 16), path = apps + n;
            ULONGLONG stamp = (((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime) ^ ((ULONGLONG)fd.nFileSizeLow << 7);
            seen.insert(path);
            auto it = g_mf.find(path);
            if (it == g_mf.end() || it->second.first != stamp) {
                MfInfo m; wstring inst; bool ok = false;
                for (auto& kv : ParseVdf(ReadUtf8(path))) {
                    if (kv.depth != 1) continue;
                    const wchar_t* k = kv.k.c_str();
                    unsigned long long num = _wcstoui64(kv.v.c_str(), nullptr, 10);
                    if (!_wcsicmp(k, L"StateFlags")) { m.flags = (int)num; ok = true; }
                    else if (!_wcsicmp(k, L"installdir")) inst = kv.v;
                    else if (!_wcsicmp(k, L"SizeOnDisk")) m.size = num;
                    else if (!_wcsicmp(k, L"BytesToDownload")) m.toDl = num;
                    else if (!_wcsicmp(k, L"BytesDownloaded")) m.dl = num;
                    else if (!_wcsicmp(k, L"BytesToStage")) m.toSt = num;
                    else if (!_wcsicmp(k, L"BytesStaged")) m.st = num;
                }
                if (!ok && it != g_mf.end()) { byApp[id] = &it->second.second; continue; }   // caught mid-write: keep the old state
                m.dir = apps + L"common\\" + inst;
                m.inst = (m.flags & 4) || (m.size > 0 && !inst.empty() && Exists(m.dir));
                it = g_mf.insert_or_assign(path, std::make_pair(stamp, m)).first;
            }
            byApp[id] = &it->second.second;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (auto it = g_mf.begin(); it != g_mf.end();) { if (seen.count(it->first)) ++it; else it = g_mf.erase(it); }

    bool changed = false, refilter = false;
    for (auto& g : g_games) {
        if (!g.steam || g.removed) continue;
        auto f = byApp.find(g.appid);
        const MfInfo* m = f == byApp.end() ? nullptr : f->second;
        int dl = 0; float pct = -1; unsigned long long done = 0, tot = 0;
        bool inst = m && m->inst;
        if (m) {
            int fl = m->flags;
            if (fl & 16384) dl = 4;                                           // validating
            else if (fl & 512) dl = 2;                                        // paused
            else if (fl & (256 | 65536 | 131072 | 262144 | 524288)) dl = 1;   // running / preallocating / downloading / staging / committing
            else if (fl & (2 | 1024)) dl = 3;                                 // update required / queued
            tot = m->toDl + m->toSt; done = m->dl + m->st;
            if (tot > 0) pct = (float)((double)std::min(done, tot) / (double)tot);
        }
        if (g.running && !inst) inst = g.installed;   // never flip a running game
        int old = g.dl;
        if (dl != g.dl || done != g.dlDone || tot != g.dlTotal) { g.dl = dl; g.dlPct = pct; g.dlDone = done; g.dlTotal = tot; changed = true; }
        if (inst != g.installed) {
            g.installed = inst;
            if (inst) { EnterCriticalSection(&g_cs); g.dir = m->dir; LeaveCriticalSection(&g_cs); g.size = m->size; }
            else g.size = 0;
            ResetCover(g);
            refilter = true;
        } else if (inst && m && m->size && m->size != g.size) { g.size = m->size; changed = true; }
        if (old == 1 && dl == 0 && inst && g_notifDl) Toast(g.name + (g.playSec > 0 ? L" is up to date" : L" is ready to play"), 5000);
    }
    if (refilter) Refilter();
    if (changed || refilter) InvalidateRect(g_hwnd, nullptr, FALSE);
}
// notice games installed or uninstalled through Steam while the launcher was in the background
static void CheckInstalls() { PollSteam(); }

// ---------------------------------------------------------------- customisation UI
static void ResetCover(Game& g) {
    InterlockedExchange(&g.bmpGen, -1); InterlockedExchange(&g.queuedGen, -1);
    delete (Bitmap*)InterlockedExchangePointer((PVOID*)&g.thumb, nullptr);
    InterlockedExchange(&g.thumbQueued, 0);
}
static void ReleaseLogo() { delete g_logoImg; g_logoImg = nullptr; g_logoFor = -1; }   // GDI+ keeps image files locked

// Small modal text prompt (rename)
static HWND g_ibEdit; static wstring g_ibPrompt, g_ibResult; static int g_ibState;
static LRESULT CALLBACK InputProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            if (LOWORD(wp) == IDOK) { wchar_t b[512]; GetWindowTextW(g_ibEdit, b, 512); g_ibResult = b; g_ibState = 1; }
            else g_ibState = 2;
            EnableWindow(g_hwnd, TRUE);
            DestroyWindow(h);
            return 0;
        }
        break;
    case WM_CLOSE: g_ibState = 2; EnableWindow(g_hwnd, TRUE); DestroyWindow(h); return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, CR(COL_TEXT)); SetBkColor((HDC)wp, CR(COL_FIELD));
        return (LRESULT)g_editBrush;
    case WM_ERASEBKGND: {
        RECT r; GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(CR(COL_SIDE)); FillRect((HDC)wp, &r, b); DeleteObject(b);
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, CR(COL_TEXT));
        HGDIOBJ o = SelectObject(dc, g_editFont);
        RECT r; GetClientRect(h, &r); r.left = S(16); r.top = S(14); r.right -= S(16); r.bottom = S(38);
        DrawTextW(dc, g_ibPrompt.c_str(), -1, &r, DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, o);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void DarkTitle(HWND h) {
    BOOL on = TRUE;
    if (FAILED(DwmSetWindowAttribute(h, 20, &on, sizeof(on)))) DwmSetWindowAttribute(h, 19, &on, sizeof(on));
    COLORREF border = CR(COL_TITLE);   // Windows 11 draws a 1px border; match the theme instead of white/grey
    DwmSetWindowAttribute(h, 34, &border, sizeof(border));
}
static bool InputBox(const wstring& title, const wstring& prompt, wstring& val) {
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc{}; wc.lpfnWndProc = InputProc; wc.hInstance = hi;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"GLInputBox";
        RegisterClassW(&wc); reg = true;
    }
    int w = S(440), h = S(140);
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT rc{0, 0, w, h}; AdjustWindowRectEx(&rc, st, FALSE, WS_EX_DLGMODALFRAME);
    RECT pr; GetWindowRect(g_hwnd, &pr);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    g_ibPrompt = prompt; g_ibState = 0;
    HWND d = CreateWindowExW(WS_EX_DLGMODALFRAME, L"GLInputBox", title.c_str(), st,
                             pr.left + (pr.right - pr.left - ww) / 2, pr.top + (pr.bottom - pr.top - wh) / 2, ww, wh,
                             g_hwnd, nullptr, hi, nullptr);
    g_ibEdit = CreateWindowExW(0, L"EDIT", val.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                               S(16), S(44), w - S(32), S(28), d, (HMENU)100, hi, nullptr);
    HWND ok = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                              w - S(16) - S(196), h - S(46), S(94), S(30), d, (HMENU)IDOK, hi, nullptr);
    HWND ca = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                              w - S(16) - S(94), h - S(46), S(94), S(30), d, (HMENU)IDCANCEL, hi, nullptr);
    for (HWND c : {g_ibEdit, ok, ca}) SendMessageW(c, WM_SETFONT, (WPARAM)g_editFont, TRUE);
    DarkTitle(d);
    g_ibWnd = d;
    EnableWindow(g_hwnd, FALSE);
    ShowWindow(d, SW_SHOW);
    SetFocus(g_ibEdit);
    SendMessageW(g_ibEdit, EM_SETSEL, 0, -1);
    if (g_padActive) OskOpen(g_ibEdit);   // controller: type with the on-screen keyboard
    MSG m;
    while (g_ibState == 0 && GetMessageW(&m, nullptr, 0, 0)) {
        if (!IsDialogMessageW(d, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    OskClose();
    g_ibWnd = nullptr;
    SetForegroundWindow(g_hwnd);
    if (g_ibState == 1) { val = g_ibResult; return true; }
    return false;
}

static bool PickImage(const wchar_t* title, wstring& out) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW o{sizeof(o)};
    o.hwndOwner = g_hwnd;
    o.lpstrFilter = L"Images (PNG, JPG, BMP, GIF)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0All files\0*.*\0";
    o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrTitle = title;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return false;
    out = file;
    return true;
}

static void RemoveArtFiles(const wstring& base) {
    for (const wchar_t* e : {L".png", L".jpg", L".jpeg", L".bmp", L".gif"}) DeleteFileW((g_custDir + L"\\" + base + e).c_str());
}

// kind: 0 cover, 1 banner (hero), 2 logo
static const wchar_t* ART_NAMES[] = {L"cover", L"hero", L"logo"};
static const wchar_t* ART_KEYS[] = {L"Cover", L"Hero", L"Logo"};
// copy an image into custom\ and use it as cover (0), banner (1) or logo (2)
static bool ApplyArtFile(int gi, int kind, const wstring& src, HWND owner) {
    Game& g = g_games[gi];
    if (kind == 2) ReleaseLogo();
    if (kind == 1) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
    CreateDirectoryW(g_custDir.c_str(), nullptr);
    wstring ext = Lower(src.substr(src.find_last_of(L'.')));
    wstring base = g.key + L"_" + ART_NAMES[kind];
    wstring rel = L"custom\\" + base + ext, full = g_dir + L"\\" + rel;
    if (_wcsicmp(src.c_str(), full.c_str()) != 0) {
        RemoveArtFiles(base);
        if (!CopyFileW(src.c_str(), full.c_str(), FALSE)) { Toast((L"Could not copy the image to\n" + full), 8000); return false; }
    }
    CustSet(g.key, ART_KEYS[kind], rel);
    EnterCriticalSection(&g_cs);
    if (kind == 0) g.cover = full; else if (kind == 1) g.hero = full; else g.logo = full;
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(g);
    return true;
}
static void ResetArt(int gi, int kind) {
    Game& g = g_games[gi];
    if (kind == 2) ReleaseLogo();
    if (kind == 1) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
    CustSet(g.key, ART_KEYS[kind], L"");
    RemoveArtFiles(g.key + L"_" + ART_NAMES[kind]);
    EnterCriticalSection(&g_cs);
    if (kind == 0) g.cover = g.origCover; else if (kind == 1) g.hero = g.origHero; else g.logo = g.origLogo;
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(g);
}
static void SetArtFile(int gi, int kind, const wstring& src);
static void SetArt(int gi, int kind) {
    static const wchar_t* titles[] = {L"Choose a cover (portrait, ideal 600x900)", L"Choose a banner (wide, ideal 1920x620)", L"Choose a logo (transparent PNG works best)"};
    static const wchar_t* names[] = {L"cover", L"hero", L"logo"};
    static const wchar_t* keys[] = {L"Cover", L"Hero", L"Logo"};
    wstring src;
    if (!PickImage(titles[kind], src)) return;
    SetArtFile(gi, kind, src);
}
static void SetArtFile(int gi, int kind, const wstring& src) {
    static const wchar_t* names[] = {L"cover", L"hero", L"logo"};
    static const wchar_t* keys[] = {L"Cover", L"Hero", L"Logo"};
    Game& g = g_games[gi];
    Image* test = LoadImg(src);
    if (!test) { Toast(L"This image can't be read.\nUse PNG, JPG, BMP or GIF (WebP is not supported).", 8000); return; }
    delete test;
    if (kind == 2) ReleaseLogo();
    if (kind == 1) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
    CreateDirectoryW(g_custDir.c_str(), nullptr);
    wstring ext = Lower(src.substr(src.find_last_of(L'.')));
    wstring base = g.key + L"_" + names[kind];
    wstring rel = L"custom\\" + base + ext, full = g_dir + L"\\" + rel;
    if (_wcsicmp(src.c_str(), full.c_str()) != 0) {
        RemoveArtFiles(base);
        if (!CopyFileW(src.c_str(), full.c_str(), FALSE)) { Toast((L"Could not copy the image to\n" + full), 8000); return; }
    }
    CustSet(g.key, keys[kind], rel);
    EnterCriticalSection(&g_cs);
    if (kind == 0) g.cover = full; else if (kind == 1) g.hero = full; else g.logo = full;
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(g);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void Rename(int gi) {
    Game& g = g_games[gi];
    wstring v = g.name;
    if (!InputBox(L"Rename", L"Name for \"" + g.origName + L"\" (leave empty to restore):", v)) return;
    while (!v.empty() && iswspace(v.back())) v.pop_back();
    while (!v.empty() && iswspace(v[0])) v.erase(0, 1);
    if (v.empty() || v == g.origName) { v = g.origName; CustSet(g.key, L"Name", L""); }
    else CustSet(g.key, L"Name", v);
    EnterCriticalSection(&g_cs); g.name = v; LeaveCriticalSection(&g_cs);
    ResetCover(g);   // placeholder covers show the name
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void ResetCustom(int gi) {
    Game& g = g_games[gi];
    if (!DarkConfirm((L"Remove the custom name, artwork and logo position of\n" + g.name + L"?"), L"Yes", L"ResetCustom")) return;
    ReleaseLogo();
    delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1;
    for (const wchar_t* k : {L"Name", L"Cover", L"Hero", L"Logo", L"LogoX", L"LogoY", L"LogoW", L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");   // keeps favorites, collections, play time
    for (const wchar_t* n : {L"_cover", L"_hero", L"_logo"}) RemoveArtFiles(g.key + n);
    EnterCriticalSection(&g_cs);
    g.name = g.origName; g.cover = g.origCover; g.hero = g.origHero; g.logo = g.origLogo;
    LeaveCriticalSection(&g_cs);
    g.logoW = -1; g.logoAnchor = -1;
    ResetCover(g);
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void StartLogoEdit(int gi) {
    ShowGame(gi);
    g_logoEdit = true; g_ew = -1; g_logoDrag = 0;   // initialised from the current placement on next paint
    g_eAnchor = g_games[gi].logoAnchor;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void EndLogoEdit(int how) {   // 0 cancel, 1 save, 2 reset to default
    Game& g = g_games[g_sel];
    if (how == 1 && g_ew > 0) {
        g.logoX = g_ex; g.logoY = g_ey; g.logoW = g_ew;
        wchar_t b[32];
        swprintf(b, 32, L"%.4f", g_ex); CustSet(g.key, L"LogoX", b);
        swprintf(b, 32, L"%.4f", g_ey); CustSet(g.key, L"LogoY", b);
        swprintf(b, 32, L"%.4f", g_ew); CustSet(g.key, L"LogoW", b);
        g.logoAnchor = g_eAnchor;
        if (g_eAnchor >= 0 && g_heroBox.Width > 0) {   // remember the distance to the anchor point in unscaled pixels
            int col = g_eAnchor % 3, row = g_eAnchor / 3;
            double Wb = g_heroBox.Width, Hb = g_heroBox.Height, Lw = g_ew * Wb, Lh = g_logoRect.Height;
            g.logoAX = (g_ex * Wb + col * Lw / 2 - col * Wb / 2) / g_scale;
            g.logoAY = (g_ey * Hb + row * Lh / 2 - row * Hb / 2) / g_scale;
            g.logoAW = Lw / g_scale;
            CustSet(g.key, L"LogoAnchor", std::to_wstring(g_eAnchor));
            swprintf(b, 32, L"%.1f", g.logoAX); CustSet(g.key, L"LogoAX", b);
            swprintf(b, 32, L"%.1f", g.logoAY); CustSet(g.key, L"LogoAY", b);
            swprintf(b, 32, L"%.1f", g.logoAW); CustSet(g.key, L"LogoAW", b);
        } else for (const wchar_t* k : {L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");
    } else if (how == 2) {
        g.logoW = -1; g.logoAnchor = -1;
        for (const wchar_t* k : {L"LogoX", L"LogoY", L"LogoW", L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");
    }
    g_logoEdit = false; g_logoDrag = 0;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
// pick an anchor: the logo jumps to that spot and keeps its distance to it when the window size changes
static void SetLogoAnchor(int k) {
    if (k < 0 || k == g_eAnchor) { g_eAnchor = -1; InvalidateRect(g_hwnd, nullptr, FALSE); return; }   // click again: free placement
    g_eAnchor = k;
    if (g_ew > 0 && g_heroBox.Width > 0) {
        double Wb = g_heroBox.Width, Hb = g_heroBox.Height, Lw = g_ew * Wb, Lh = g_logoRect.Height, mx = S(40), my = S(28);
        int col = k % 3, row = k / 3;
        double Lx = col == 0 ? mx : col == 1 ? (Wb - Lw) / 2 : Wb - Lw - mx;
        double Ly = row == 0 ? my + S(40) : row == 1 ? (Hb - Lh) / 2 : Hb - Lh - my;   // leave room for the back button at the top
        g_ex = std::max(0.0, Lx / Wb); g_ey = std::max(0.0, Ly / Hb);
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ClampLogo();
static void LogoNudge(int dx, int dy, double scale) {   // keyboard / controller fine-tuning
    if (g_ew <= 0 || g_heroBox.Width <= 0) return;
    if (scale != 1) {
        double cxF = g_ex + g_ew / 2, hOld = g_logoRect.Height / g_heroBox.Height, cyF = g_ey + hOld / 2;
        g_ew *= scale; g_ex = cxF - g_ew / 2; g_ey = cyF - hOld * scale / 2;
    }
    g_ex += dx / (double)g_heroBox.Width; g_ey += dy / (double)g_heroBox.Height;
    ClampLogo(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
// keep the logo inside the banner
static void ClampLogo() {
    if (!g_logoImg || g_heroBox.Width <= 0) return;
    double aspect = (double)g_logoImg->GetHeight() / g_logoImg->GetWidth();
    double minW = (double)S(40) / g_heroBox.Width;
    double maxW = std::min(1.0, (double)g_heroBox.Height / (aspect * g_heroBox.Width));
    g_ew = std::max(minW, std::min(maxW, g_ew));
    double hFrac = g_ew * g_heroBox.Width * aspect / g_heroBox.Height;
    g_ex = std::max(0.0, std::min(1.0 - g_ew, g_ex));
    g_ey = std::max(0.0, std::min(1.0 - hFrac, g_ey));
}

enum { M_PLAY = 1, M_RENAME, M_COVER, M_HERO, M_LOGO, M_LOGOPOS, M_RESET, M_BROWSE, M_STORE,
       M_FAV, M_HIDE, M_REMOVE, M_NEWCOL,
       M_ST_LIBRARY, M_ST_PROPS, M_ST_VERIFY, M_ST_BACKUP, M_ST_UNINSTALL,
       M_SIDECOVERS = 50, M_THEME_GRAPHITE, M_THEME_MIDNIGHT, M_THEME_STEAM, M_OPEN_INI, M_OPEN_CUSTOM, M_ADDGAME,
       M_UNINST, M_STEAMKEY, M_GETKEY, M_REFRESH,
       M_V_ALL = 100, M_V_FAV, M_V_HIDDEN, M_V_RENAMECOL, M_V_DELCOL, M_V_COLS, M_V_INST, M_V_NOTINST, M_V_PROBLEMS,
       M_S_NAME = 150, M_S_LAST, M_S_TIME,
       M_COL0 = 1000, M_VCOL0 = 2000 };

// ---- favorites / collections / hiding / removing
static void SetFav(int gi, bool on) {
    Game& g = g_games[gi];
    { bool was = g.fav; if (was != on) PushUndo(on ? L"Added to Favorites" : L"Removed from Favorites", [gi, was]() { SetFav(gi, was); }); }
    g.fav = on;
    CustSet(g.key, L"Favorite", on ? L"1" : L"");
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ToggleCol(int gi, const wstring& c) {
    Game& g = g_games[gi];
    auto it = std::find_if(g.cols.begin(), g.cols.end(), [&](const wstring& x) { return !_wcsicmp(x.c_str(), c.c_str()); });
    PushUndo((it != g.cols.end() ? L"Removed from " : L"Added to ") + c, [gi, c]() { ToggleCol(gi, c); });
    if (it != g.cols.end()) g.cols.erase(it); else g.cols.push_back(c);
    SaveCols(g);
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static bool CleanName(wstring& v) {
    while (!v.empty() && iswspace(v.back())) v.pop_back();
    while (!v.empty() && iswspace(v[0])) v.erase(0, 1);
    v.erase(std::remove(v.begin(), v.end(), L';'), v.end());   // ';' separates collections in custom.ini
    return !v.empty();
}
static void NewCol(int gi) {
    wstring v;
    if (!InputBox(L"New collection", L"Collection name:", v) || !CleanName(v)) return;
    Game& g = g_games[gi];
    if (!HasCol(g, v)) { g.cols.push_back(v); SaveCols(g); }
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SetHidden(int gi, bool on) {
    Game& g = g_games[gi];
    { bool was = g.hidden; if (was != on) PushUndo(on ? L"Game hidden" : L"Game shown again", [gi, was]() { SetHidden(gi, was); }); }
    g.hidden = on;
    CustSet(g.key, L"Hidden", on ? L"1" : L"");
    if (on && g_detail && g_sel == gi && g_viewMode != V_HIDDEN) { g_detail = false; g_logoEdit = false; }
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ShowLibrary();
static void RemoveGame(int gi) {
    Game& g = g_games[gi];
    if (g.child) {   // only the separate entry goes; the profile stays on the game
        if (!DarkConfirm(L"Remove \"" + g.name + L"\" from the library?\n\nThe launch profile stays on the game and can be shown again in Customize > Launch profiles.", L"Remove")) return;
        auto v = LoadProfiles(g.parentKey);
        for (auto& x : v) if (x.id == g.profId) x.split = false;
        SaveProfiles(g.parentKey, v);
        BuildProfileGames();
        if (g_sel == gi) { g_sel = -1; ShowLibrary(); }
        Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (g.steam || g.sec.empty()) return;
    if (!DarkConfirm((L"Remove " + g.name + L" from the library?\n\nThe game files are not touched."), L"Yes", L"RemoveGame")) return;
    WritePrivateProfileStringW(g.sec.c_str(), nullptr, nullptr, g_ini.c_str());
    CustDropSection(g.key);
    if (g_logoFor == gi) ReleaseLogo();
    for (const wchar_t* n : {L"_cover", L"_hero", L"_logo"}) RemoveArtFiles(g.key + n);
    g.removed = true;
    if (g_sel == gi) { g_sel = -1; ShowLibrary(); }
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void BrowseFiles(int gi) {
    wstring d = g_games[gi].dir;
    if (Exists(d)) ShellExecuteW(g_hwnd, L"explore", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
static void Launch(int gi);
