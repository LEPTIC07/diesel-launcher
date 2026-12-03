// Diesel Launcher - per-game customisation (custom.ini), launch profiles, tools
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- per-game customisation (custom.ini + custom\ folder)
static wstring g_custIni, g_custDir;
// custom.ini is read once into memory (reading the file per value was slow with big libraries)
static std::unordered_map<wstring, std::unordered_map<wstring, wstring>> g_custCache;
static bool g_custLoaded = false;
static void LoadCustCache() {
    g_custLoaded = true;
    g_custCache.clear();
    vector<wchar_t> names(8192);
    DWORD n;
    while ((n = GetPrivateProfileSectionNamesW(names.data(), (DWORD)names.size(), g_custIni.c_str())) >= names.size() - 2) names.resize(names.size() * 2);
    vector<wchar_t> sec(8192);
    for (const wchar_t* p = names.data(); *p; p += wcslen(p) + 1) {
        DWORD m;
        while ((m = GetPrivateProfileSectionW(p, sec.data(), (DWORD)sec.size(), g_custIni.c_str())) >= sec.size() - 2) sec.resize(sec.size() * 2);
        auto& map = g_custCache[Lower(p)];
        for (const wchar_t* q = sec.data(); *q; q += wcslen(q) + 1) {
            const wchar_t* eq = wcschr(q, L'=');
            if (eq) map[Lower(wstring(q, eq - q))] = eq + 1;
        }
    }
}
static wstring CustStr(const wstring& key, const wchar_t* k) {
    if (!g_custLoaded) LoadCustCache();
    auto s = g_custCache.find(Lower(key));
    if (s == g_custCache.end()) return L"";
    auto v = s->second.find(Lower(k));
    return v == s->second.end() ? L"" : v->second;
}
static void CustSet(const wstring& key, const wchar_t* k, const wstring& v) {   // empty = remove
    WritePrivateProfileStringW(key.c_str(), k, v.empty() ? nullptr : v.c_str(), g_custIni.c_str());
    if (!g_custLoaded) return;
    auto& map = g_custCache[Lower(key)];
    if (v.empty()) map.erase(Lower(k)); else map[Lower(k)] = v;
}
static void CustDropSection(const wstring& key) {
    WritePrivateProfileStringW(key.c_str(), nullptr, nullptr, g_custIni.c_str());
    g_custCache.erase(Lower(key));
}
static void ApplyCustom(Game& g) {
    g.origName = g.name; g.origCover = g.cover; g.origHero = g.hero; g.origLogo = g.logo;
    wstring v;
    if (!(v = CustStr(g.key, L"Name")).empty()) g.name = v;
    if (!(v = CustStr(g.key, L"Cover")).empty() && Exists(Resolve(v))) g.cover = Resolve(v);
    if (!(v = CustStr(g.key, L"Hero")).empty() && Exists(Resolve(v))) g.hero = Resolve(v);
    if (!(v = CustStr(g.key, L"Logo")).empty() && Exists(Resolve(v))) g.logo = Resolve(v);
    if (!(v = CustStr(g.key, L"LogoW")).empty()) {
        g.logoW = _wtof(v.c_str());
        g.logoX = _wtof(CustStr(g.key, L"LogoX").c_str());
        g.logoY = _wtof(CustStr(g.key, L"LogoY").c_str());
    }
    if (!(v = CustStr(g.key, L"LogoAnchor")).empty()) {
        g.logoAnchor = std::max(0, std::min(8, _wtoi(v.c_str())));
        g.logoAX = _wtof(CustStr(g.key, L"LogoAX").c_str());
        g.logoAY = _wtof(CustStr(g.key, L"LogoAY").c_str());
        g.logoAW = _wtof(CustStr(g.key, L"LogoAW").c_str());
    }
    g.fav = CustStr(g.key, L"Favorite") == L"1";
    g.hidden = CustStr(g.key, L"Hidden") == L"1";
    g.status = std::max(0, std::min(4, _wtoi(CustStr(g.key, L"Status").c_str())));
    g.sortName = CustStr(g.key, L"SortAs");
    g.hltb = _wtof(CustStr(g.key, L"Hltb").c_str());
    g.phStyle = std::max(0, std::min(3, _wtoi(CustStr(g.key, L"PhStyle").c_str())));
    { wstring ph = CustStr(g.key, L"PhHue"); g.phHue = ph.empty() ? -1 : _wtoi(ph.c_str()) % 360; }
    g.cols.clear();
    wstring cs = CustStr(g.key, L"Collections"), cur;
    for (wchar_t c : cs + L";") {
        if (c == L';') { if (!cur.empty()) g.cols.push_back(cur); cur.clear(); } else cur += c;
    }
    if (!g.steam || g.child) g.playSec = _wtoi64(CustStr(g.key, L"Playtime").c_str());
    g.lastPlayed = std::max(g.lastPlayed, (long long)_wtoi64(CustStr(g.key, L"LastPlayed").c_str()));
    if (!g.steam) {
        g.added = _wtoi64(CustStr(g.key, L"Added").c_str());
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (!g.added && GetFileAttributesExW(g.exe.c_str(), GetFileExInfoStandard, &fa)) {
            ULARGE_INTEGER u; u.LowPart = fa.ftCreationTime.dwLowDateTime; u.HighPart = fa.ftCreationTime.dwHighDateTime;
            if (u.QuadPart > 116444736000000000ULL) g.added = (long long)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
        }
    }
}
static void SaveCols(Game& g) {
    wstring v;
    for (auto& c : g.cols) { if (!v.empty()) v += L";"; v += c; }
    CustSet(g.key, L"Collections", v);
}

// ---- owned Steam games that are not installed (Steam Web API, cached in steam_owned.txt)
static wstring g_apiKey, g_steamId;
static wstring g_steamErr;   // last Web API problem, shown on the Steam settings page
static bool KeyLooksValid(const wstring& k) {   // Steam Web API keys are 32 hexadecimal characters
    if (k.size() != 32) return false;
    for (wchar_t c : k) if (!iswxdigit(c)) return false;
    return true;
}
static bool g_showUninstalled = true;
static int g_ownedCount = -1;   // -1 = never fetched
static wstring FindSteamId() {
    wstring id = IniStr(L"Launcher", L"SteamId");
    if (!id.empty() || g_steam.empty()) return id;
    wstring first;
    for (auto& kv : ParseVdf(ReadUtf8(g_steam + L"\\config\\loginusers.vdf"))) {
        if (_wcsicmp(kv.grand.c_str(), L"users") != 0) continue;
        if (first.empty()) first = kv.parent;
        if (!_wcsicmp(kv.k.c_str(), L"MostRecent") && kv.v == L"1") return kv.parent;
    }
    return first;
}
static std::unordered_map<wstring, int> g_steamIdx;   // appid -> index into g_games
static void RebuildSteamIndex() {
    g_steamIdx.clear();
    for (int i = 0; i < (int)g_games.size(); i++) if (g_games[i].steam && !g_games[i].child) g_steamIdx[g_games[i].appid] = i;
}
static Game* FindSteamGame(const wstring& appid) {
    auto it = g_steamIdx.find(appid);
    if (it == g_steamIdx.end() || it->second >= (int)g_games.size()) return nullptr;
    Game& g = g_games[it->second];
    return g.steam && g.appid == appid ? &g : nullptr;
}
static void LoadOwnedCache() {
    RebuildSteamIndex();
    wstring t = ReadUtf8(g_dir + L"\\steam_owned.txt");
    if (t.empty()) return;
    wstring exclude = IniStr(L"Launcher", L"Exclude");
    size_t p = 0; int n = 0;
    while (p < t.size()) {
        size_t e = t.find(L'\n', p); if (e == wstring::npos) e = t.size();
        wstring line = t.substr(p, e - p); p = e + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        vector<wstring> f; size_t a = 0;
        for (int k = 0; k < 3; k++) { size_t b = line.find(L'\t', a); if (b == wstring::npos) break; f.push_back(line.substr(a, b - a)); a = b + 1; }
        if (f.size() < 3) continue;
        wstring appid = f[0], name = line.substr(a);
        long long mins = _wtoi64(f[1].c_str()), last = _wtoi64(f[2].c_str());
        n++;
        if (Game* g = FindSteamGame(appid)) { g->playSec = std::max(g->playSec, mins * 60); g->lastPlayed = std::max(g->lastPlayed, last); continue; }
        if (name.empty() || IsTool(appid, name, exclude)) continue;
        Game g; g.steam = true; g.installed = false; g.appid = appid; g.name = name;
        g.key = L"steam_" + appid; g.playSec = mins * 60; g.lastPlayed = last;
        FillSteamArt(g);
        g_games.push_back(g);
        g_steamIdx[appid] = (int)g_games.size() - 1;
    }
    g_ownedCount = n;
}

static void BackupInis();
static void BuildProfileGames();
static void ScanEpic();
static void LoadTheme();
static void LoadAll() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    g_dir = p; g_dir = g_dir.substr(0, g_dir.find_last_of(L"\\/"));
    BackupInis();
    g_ini = g_dir + L"\\library.ini";
    if (!Exists(g_ini)) WriteDefaultIni();
    g_winW = IniInt(L"Launcher", L"Width", 1280);
    g_winH = IniInt(L"Launcher", L"Height", 760);
    g_startMax = IniInt(L"Launcher", L"Maximized", 0) != 0;
    wstring ol = Lower(IniStr(L"Launcher", L"OnLaunch", L"minimize"));
    g_onLaunch = ol == L"none" ? 0 : ol == L"close" ? 2 : 1;
    LoadTheme();
    g_dirForCache = g_dir;
    g_apiKey = IniStr(L"Launcher", L"SteamApiKey");
    g_showUninstalled = IniInt(L"Launcher", L"ShowUninstalled", 1) != 0;
    if (IniInt(L"Launcher", L"ShowSteamGames", 1)) { ScanSteam(); LoadOwnedCache(); g_steamId = FindSteamId(); }
    if (IniInt(L"Launcher", L"ShowEpicGames", 1)) ScanEpic();
    LoadCustom();
    g_custIni = g_dir + L"\\custom.ini";
    g_custDir = g_dir + L"\\custom";
    LoadSteamPlaytime();
    for (auto& g : g_games) ApplyCustom(g);
    BuildProfileGames();
    std::sort(g_games.begin(), g_games.end(), [](const Game& a, const Game& b) {
        return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1) == CSTR_LESS_THAN;
    });
    g_games.reserve(g_games.size() + 256);   // room for games added at runtime without reallocating (loader thread)
    RebuildSteamIndex();                     // indices changed by the sort
}
