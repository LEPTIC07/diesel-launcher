// Diesel Launcher - Steam: libraries, installed and owned games, play time
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- Steam
static wstring ReadUtf8(const wstring& p) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    DWORD sz = GetFileSize(f, nullptr), rd = 0;
    std::string s(sz, '\0');
    ReadFile(f, &s[0], sz, &rd, nullptr);
    CloseHandle(f);
    s.resize(rd);
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

struct KV { wstring k, v; int depth; wstring parent, grand; };
// Minimal Valve KeyValues (VDF/ACF) reader: returns flat key/value pairs with nesting depth.
static vector<KV> ParseVdf(const wstring& t) {
    vector<wstring> tok; vector<int> kind; // 0 string, 1 '{', 2 '}'
    size_t i = 0;
    while (i < t.size()) {
        wchar_t c = t[i];
        if (c == L'"') {
            wstring s; i++;
            while (i < t.size() && t[i] != L'"') {
                if (t[i] == L'\\' && i + 1 < t.size()) { i++; s += t[i] == L'n' ? L'\n' : t[i] == L't' ? L'\t' : t[i]; }
                else s += t[i];
                i++;
            }
            i++; tok.push_back(s); kind.push_back(0);
        } else if (c == L'{') { tok.push_back(L""); kind.push_back(1); i++; }
        else if (c == L'}') { tok.push_back(L""); kind.push_back(2); i++; }
        else if (c == L'/' && i + 1 < t.size() && t[i + 1] == L'/') { while (i < t.size() && t[i] != L'\n') i++; }
        else i++;
    }
    vector<KV> out; vector<wstring> stack; wstring pending;
    for (size_t j = 0; j < tok.size(); j++) {
        if (kind[j] == 1) stack.push_back(pending);
        else if (kind[j] == 2) { if (!stack.empty()) stack.pop_back(); }
        else if (j + 1 < tok.size() && kind[j + 1] == 0) {
            KV kv{tok[j], tok[j + 1], (int)stack.size(), L"", L""};
            if (stack.size() >= 1) kv.parent = stack.back();
            if (stack.size() >= 2) kv.grand = stack[stack.size() - 2];
            out.push_back(kv); j++;
        } else pending = tok[j];
    }
    return out;
}

static wstring RegStr(HKEY root, const wchar_t* sub, const wchar_t* val) {
    wchar_t b[MAX_PATH * 2]; DWORD sz = sizeof(b);
    if (RegGetValueW(root, sub, val, RRF_RT_REG_SZ, nullptr, b, &sz) == ERROR_SUCCESS) return b;
    return L"";
}

static wstring FindSteam() {
    wstring p = IniStr(L"Launcher", L"SteamPath");
    if (p.empty()) p = RegStr(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (p.empty()) p = RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    if (p.empty()) p = RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath");
    std::replace(p.begin(), p.end(), L'/', L'\\');
    while (!p.empty() && p.back() == L'\\') p.pop_back();
    return Exists(p) ? p : L"";
}

static vector<wstring> g_gridDirs;   // userdata\<id>\config\grid (user-chosen custom artwork)

static wstring FirstExisting(std::initializer_list<wstring> list) {
    for (auto& s : list) if (Exists(s)) return s;
    return L"";
}
// Steam artwork lives in appcache\librarycache, either flat ("<id>_library_600x900.jpg")
// or, in newer clients, in a per-game folder (possibly with one extra hashed subfolder).
static std::unordered_map<wstring, vector<wstring>> g_artIndex;   // appid -> files in Steam's librarycache
static std::unordered_map<wstring, wstring> g_gridIndex;            // lower-case file name -> path (custom Steam artwork)
static bool g_artIndexed = false;
static void BuildArtIndex() {
    g_artIndexed = true;
    if (g_steam.empty()) return;
    wstring cache = g_steam + L"\\appcache\\librarycache\\";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((cache + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        size_t d = 0; while (d < n.size() && iswdigit(n[d])) d++;
        if (d == 0) continue;
        wstring id = n.substr(0, d);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (d != n.size()) continue;
            wstring sub = cache + n + L"\\";
            WIN32_FIND_DATAW f2;
            HANDLE h2 = FindFirstFileW((sub + L"*").c_str(), &f2);
            if (h2 == INVALID_HANDLE_VALUE) continue;
            do {
                wstring m = f2.cFileName;
                if (m == L"." || m == L"..") continue;
                if (f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {   // newer clients: one hashed subfolder
                    WIN32_FIND_DATAW f3;
                    HANDLE h3 = FindFirstFileW((sub + m + L"\\*").c_str(), &f3);
                    if (h3 == INVALID_HANDLE_VALUE) continue;
                    do { if (!(f3.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) g_artIndex[id].push_back(sub + m + L"\\" + f3.cFileName); } while (FindNextFileW(h3, &f3));
                    FindClose(h3);
                } else g_artIndex[id].push_back(sub + m);
            } while (FindNextFileW(h2, &f2));
            FindClose(h2);
        } else if (d < n.size() && n[d] == L'_') g_artIndex[id].push_back(cache + n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (auto& gd : g_gridDirs) {
        HANDLE hg = FindFirstFileW((gd + L"\\*").c_str(), &fd);
        if (hg == INVALID_HANDLE_VALUE) continue;
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) g_gridIndex.emplace(Lower(fd.cFileName), gd + L"\\" + fd.cFileName); } while (FindNextFileW(hg, &fd));
        FindClose(hg);
    }
}
static wstring FindArt(const wstring& appid, const wchar_t* name, const wchar_t* ext) {
    if (g_artIndexed) {
        auto it = g_artIndex.find(appid);
        if (it == g_artIndex.end()) return L"";
        wstring flat = Lower(appid + L"_" + name + ext), inDir = Lower(wstring(name) + ext);
        wstring best;
        for (auto& p : it->second) {
            wstring fn = Lower(p.substr(p.find_last_of(L'\\') + 1));
            if (fn == flat) return p;
            if (fn == inDir && best.empty()) best = p;
        }
        return best;
    }
    wstring cache = g_steam + L"\\appcache\\librarycache\\";
    wstring f = cache + appid + L"_" + name + ext;
    if (Exists(f)) return f;
    wstring d = cache + appid + L"\\";
    f = d + name + ext;
    if (Exists(f)) return f;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((d + L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') {
                f = d + fd.cFileName + L"\\" + name + ext;
                if (Exists(f)) { FindClose(h); return f; }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return L"";
}
static wstring FindGrid(const wstring& appid, const wchar_t* suffix) {
    if (g_artIndexed) {
        for (const wchar_t* e : {L".png", L".jpg", L".jpeg", L".webp"}) {
            auto it = g_gridIndex.find(Lower(appid + suffix + e));
            if (it != g_gridIndex.end()) return it->second;
        }
        return L"";
    }
    for (auto& g : g_gridDirs)
        for (const wchar_t* e : {L".png", L".jpg", L".jpeg", L".webp"}) {
            wstring f = g + L"\\" + appid + suffix + e;
            if (Exists(f)) return f;
        }
    return L"";
}

static wstring g_dirForCache;   // set in LoadAll (g_dir is declared later than these helpers need)
static wstring CachedArt(const wstring& appid, const wchar_t* name) {   // pictures downloaded for games Steam has no local art for
    for (const wchar_t* e : {L".jpg", L".png"}) {
        wstring f = g_dirForCache + L"\\cache\\" + appid + L"_" + name + e;
        if (Exists(f)) return f;
    }
    return L"";
}
static void FillSteamArt(Game& g) {
    g.cover = FindGrid(g.appid, L"p");
    if (g.cover.empty()) g.cover = FindArt(g.appid, L"library_600x900", L".jpg");
    if (g.cover.empty()) g.cover = CachedArt(g.appid, L"cover");
    g.hero = FindGrid(g.appid, L"_hero");
    if (g.hero.empty()) g.hero = FindArt(g.appid, L"library_hero", L".jpg");
    if (g.hero.empty()) g.hero = CachedArt(g.appid, L"hero");
    g.logo = FindGrid(g.appid, L"_logo");
    if (g.logo.empty()) g.logo = FindArt(g.appid, L"logo", L".png");
    if (g.logo.empty()) g.logo = CachedArt(g.appid, L"logo");
    g.header = FindGrid(g.appid, L"");
    if (g.header.empty()) g.header = FindArt(g.appid, L"header", L".jpg");
    if (g.header.empty()) g.header = CachedArt(g.appid, L"header");
}
static bool IsTool(const wstring& id, const wstring& name, const wstring& exclude) {
    static const wchar_t* ids[] = {L"228980", L"1070560", L"1391110", L"1628350", L"1493710", L"1826330", L"250820", L"1007"};
    for (auto x : ids) if (id == x) return true;
    if (name.rfind(L"Proton", 0) == 0 || name.rfind(L"Steam Linux Runtime", 0) == 0 ||
        name.rfind(L"Steamworks Common", 0) == 0) return true;
    wstring e = L"," + exclude + L",";
    e.erase(std::remove(e.begin(), e.end(), L' '), e.end());
    return e.find(L"," + id + L",") != wstring::npos;
}

static vector<wstring> g_steamLibs;
static void ScanSteam() {
    g_steam = FindSteam();
    if (g_steam.empty()) return;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_steam + L"\\userdata\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') {
                wstring gd = g_steam + L"\\userdata\\" + fd.cFileName + L"\\config\\grid";
                if (Exists(gd)) g_gridDirs.push_back(gd);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    vector<wstring> libs{g_steam};
    for (auto& kv : ParseVdf(ReadUtf8(g_steam + L"\\steamapps\\libraryfolders.vdf")))
        if (_wcsicmp(kv.k.c_str(), L"path") == 0) {
            wstring p = kv.v;
            std::replace(p.begin(), p.end(), L'/', L'\\');
            bool dup = false;
            for (auto& l : libs) if (_wcsicmp(l.c_str(), p.c_str()) == 0) dup = true;
            if (!dup) libs.push_back(p);
        }

    g_steamLibs = libs;
    BuildArtIndex();
    wstring exclude = IniStr(L"Launcher", L"Exclude");
    vector<wstring> seen;
    for (auto& lib : libs) {
        wstring apps = lib + L"\\steamapps\\";
        h = FindFirstFileW((apps + L"appmanifest_*.acf").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            Game g; g.steam = true;
            int flags = 0;
            for (auto& kv : ParseVdf(ReadUtf8(apps + fd.cFileName))) {
                if (kv.depth != 1) continue;
                const wchar_t* k = kv.k.c_str();
                if (!_wcsicmp(k, L"appid")) g.appid = kv.v;
                else if (!_wcsicmp(k, L"name")) g.name = kv.v;
                else if (!_wcsicmp(k, L"installdir")) g.dir = apps + L"common\\" + kv.v;
                else if (!_wcsicmp(k, L"SizeOnDisk")) g.size = _wcstoui64(kv.v.c_str(), nullptr, 10);
                else if (!_wcsicmp(k, L"LastPlayed")) g.lastPlayed = _wcstoi64(kv.v.c_str(), nullptr, 10);
                else if (!_wcsicmp(k, L"StateFlags")) flags = _wtoi(kv.v.c_str());
            }
            if (g.appid.empty() || g.name.empty() || !(flags & 4)) continue;     // 4 = fully installed
            if (IsTool(g.appid, g.name, exclude)) continue;
            if (std::find(seen.begin(), seen.end(), g.appid) != seen.end()) continue;
            seen.push_back(g.appid);
            FillSteamArt(g);
            g.key = L"steam_" + g.appid;
            {   // the app manifest is created at install time
                ULARGE_INTEGER u; u.LowPart = fd.ftCreationTime.dwLowDateTime; u.HighPart = fd.ftCreationTime.dwHighDateTime;
                if (u.QuadPart > 116444736000000000ULL) g.added = (long long)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
            }
            g_games.push_back(g);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

// Steam keeps per-account play time in userdata\<id>\config\localconfig.vdf (...\apps\<appid>\Playtime, minutes)
static void RebuildSteamIndex();
static Game* FindSteamGame(const wstring& appid);
static void LoadSteamPlaytime() {
    if (g_steam.empty()) return;
    RebuildSteamIndex();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_steam + L"\\userdata\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        wstring f = g_steam + L"\\userdata\\" + fd.cFileName + L"\\config\\localconfig.vdf";
        if (!Exists(f)) continue;
        for (auto& kv : ParseVdf(ReadUtf8(f))) {
            if (_wcsicmp(kv.grand.c_str(), L"apps") != 0) continue;
            bool pt = !_wcsicmp(kv.k.c_str(), L"Playtime"), lp = !_wcsicmp(kv.k.c_str(), L"LastPlayed");
            if (!pt && !lp) continue;
            if (Game* g = FindSteamGame(kv.parent)) {
                long long v = _wcstoi64(kv.v.c_str(), nullptr, 10);
                if (pt) g->playSec = std::max(g->playSec, v * 60);
                else g->lastPlayed = std::max(g->lastPlayed, v);
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static const int MAX_CUSTOM = 200;
static bool LoadCustomSection(const wchar_t* sec, Game& g) {
    wstring exe = IniStr(sec, L"Exe");
    if (exe.empty()) return false;
    {
        g.exe = Resolve(exe);
        g.name = IniStr(sec, L"Name");
        if (g.name.empty()) g.name = IniStr(sec, L"Title", sec);
        g.args = IniStr(sec, L"Args");
        g.cover = Resolve(IniStr(sec, L"Cover"));
        if (g.cover.empty()) g.cover = Resolve(IniStr(sec, L"Image"));
        g.hero = Resolve(IniStr(sec, L"Hero"));
        g.logo = Resolve(IniStr(sec, L"Logo"));
        g.dir = g.exe.substr(0, g.exe.find_last_of(L"\\/"));
        g.workDir = IniStr(sec, L"WorkDir");
        g.key = wstring(L"custom_") + sec;
        g.sec = sec;
    }
    return true;
}
static void LoadCustom() {
    for (int i = 1; i <= MAX_CUSTOM; i++) {
        wchar_t sec[16]; wsprintfW(sec, L"Game%d", i);
        Game g;
        if (LoadCustomSection(sec, g)) g_games.push_back(g);
    }
}
