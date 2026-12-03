// Diesel Launcher - views, sorting, groups, filters
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- views, sorting, groups
enum ViewMode { V_ALL, V_FAV, V_COL, V_HIDDEN, V_COLLECTIONS, V_INSTALLED, V_NOTINST, V_PROBLEMS, V_ACH, V_HOME };
static int g_viewMode = V_ALL; static wstring g_viewCol;
static int g_sort = 0;                      // 0 name, 1 last played, 2 play time
static vector<wstring> g_shelves;           // shelf sources on the home page, e.g. "recent", "fav", "col:Retro"
static vector<vector<int>> g_shelfData;
static vector<double> g_shelfPos, g_shelfTgt;  // horizontal scroll per shelf (current / target)
static const wchar_t* STATUS_NAMES[5] = {L"No status", L"Playing", L"Completed", L"Backlog", L"Abandoned"};
static const DWORD STATUS_COL[5] = {0x8a8f98, 0x1a9fff, 0x4caf50, 0xf0a030, 0xc0605a};
static const wchar_t* SHELF_SOURCES[] = {L"recent", L"added", L"fav", L"unplayed", L"most", L"installed", L"steam", L"nonsteam", L"status1", L"status2", L"status3", L"status4"};
static const int SHELF_SOURCE_N = 12;
static bool g_homeHero = true, g_homeEdit = false;   // "Jump back in" banner; Edit Home panel
// shelf entries are "source" or "source@size" (0 small, 1 normal, 2 large)
static wstring ShelfBase(const wstring& s) { size_t a = s.find(L'@'); return a == wstring::npos ? s : s.substr(0, a); }
static int ShelfSize(const wstring& s) { size_t a = s.find(L'@'); if (a == wstring::npos) return ShelfBase(s) == L"recent" ? 2 : 1; return std::max(0, std::min(2, _wtoi(s.c_str() + a + 1))); }
static double ShelfScaleOf(const wstring& s) { static const double f[3] = {0.78, 1.0, 1.32}; return f[ShelfSize(s)]; }
static wstring ShelfTitle(const wstring& src) {
    if (src == L"recent") return L"CONTINUE PLAYING";
    if (src == L"unplayed") return L"NOT PLAYED YET";
    if (src == L"fav") return L"FAVORITES";
    if (src == L"added") return L"RECENTLY ADDED";
    if (src == L"most") return L"MOST PLAYED";
    if (src == L"steam") return L"STEAM GAMES";
    if (src == L"nonsteam") return L"OTHER GAMES";
    if (src == L"installed") return L"INSTALLED";
    if (src.size() == 7 && src.rfind(L"status", 0) == 0) { wstring u = STATUS_NAMES[(src[6] - L'0') % 5]; CharUpperBuffW(&u[0], (DWORD)u.size()); return u; }
    if (src == L"notinst") return L"NOT INSTALLED";
    if (src.rfind(L"col:", 0) == 0) { wstring t = src.substr(4); CharUpperBuffW(&t[0], (DWORD)t.size()); return t; }
    return src;
}
static const wchar_t* ShelfMenuName(const wstring& src) {
    if (src == L"recent") return L"Continue playing";
    if (src == L"unplayed") return L"Not played yet";
    if (src == L"fav") return L"Favorites";
    if (src == L"added") return L"Recently added";
    if (src == L"most") return L"Most played";
    if (src == L"steam") return L"Steam games";
    if (src == L"nonsteam") return L"Other games (not Steam)";
    if (src == L"installed") return L"Installed";
    if (src.size() == 7 && src.rfind(L"status", 0) == 0) return STATUS_NAMES[(src[6] - L'0') % 5];
    if (src == L"notinst") return L"Not installed";
    return L"";
}
static vector<wstring> g_collections;
struct SideRow { bool header; wstring group, label; int gi; int count; };
static vector<SideRow> g_sideRows;
static vector<wstring> g_closedGroups;

static const wstring& SortKey(const Game& g) { return g.sortName.empty() ? g.name : g.sortName; }
static bool ByName(int a, int b) {
    return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, SortKey(g_games[a]).c_str(), -1,
                          SortKey(g_games[b]).c_str(), -1) == CSTR_LESS_THAN;
}
static bool HasCol(const Game& g, const wstring& c) {
    for (auto& x : g.cols) if (!_wcsicmp(x.c_str(), c.c_str())) return true;
    return false;
}
static bool GroupClosed(const wstring& k) { return std::find(g_closedGroups.begin(), g_closedGroups.end(), k) != g_closedGroups.end(); }

static float g_tabExp = 0.f;                 // compact tabs: 0 collapsed .. 1 expanded
static bool g_tabsCompact = true, g_homeShelves = true, g_badges = true, g_titleCount = true, g_navBtns = true;
static int g_sideW = 270;
static wstring g_fontName = L"Segoe UI";
static const wchar_t* FONT_CHOICES[5] = {L"Segoe UI", L"Bahnschrift", L"Verdana", L"Trebuchet MS", L"Calibri"};
// ---- look & feel options (Settings > Look / Details)
static int g_roundMode = 1, g_coverAspect = 0, g_playCol = 0, g_textPct = 100, g_tbPx = 36, g_sideRowMode = 1, g_animMode = 2;
static int g_dateFmt = 0, g_playFmt = 0, g_scrollPct = 100;
static bool g_showSize = true, g_sizeOnCovers = false;   // size on disk: game page / hover card / list, and on the covers
static bool g_pgChips = true, g_pgAch = true, g_pgTools = true, g_pgLength = true, g_pgLoc = true, g_clickPlay = false;
static wstring g_titleText;
static double AnimK() { static const double k[4] = {0, 0.55, 1, 1.7}; return k[std::max(0, std::min(3, g_animMode))]; }
// each animation can be switched off on its own (Settings > Appearance > Look)
enum { AN_PAGE = 1, AN_COVERS = 2, AN_SCROLL = 4, AN_HOVER = 8, AN_TABS = 16, AN_MSG = 32, AN_EMBLEM = 64, AN_PANELS = 128, AN_BP = 256 };
static int g_animOff = 0;
static double AnimKf(int bit) { return (g_animOff & bit) ? 0 : AnimK(); }
static int g_tileStyle = 0, g_pageStyle = 0;   // library: covers / covers + names / list;  game page: Steam / cinema / minimal
struct XVib { WORD l, r; }; typedef DWORD(WINAPI* XSet_t)(DWORD, XVib*);
static XSet_t g_xset = nullptr; static int g_padIdx = -1;
static bool g_trayMin = false, g_trayClose = false, g_inTray = false, g_quitting = false;
static void FromTray();
static ULONGLONG g_embSpinStart = 0;          // title bar emblem spins once at start and on refresh
static RECT g_fltBtn{};
static bool g_fltOpen = false, g_viewOpen = false, g_sortOpen = false, g_mini = false;
static RECT g_sortBtn{};
static bool g_artOpen = false;
static void DiscordSet(int gi);
static bool g_statusBadges = true, g_toastsOn = true, g_bellOn = true, g_notifDl = true, g_notifSound = false, g_forceToast = false;
static ULONGLONG g_pageAnimT = 0, g_toastT = 0;   // page / view change and message animations
static float TileEnterP(int slot) {   // covers arrive one after another after a view change
    double ak = AnimKf(AN_COVERS);
    if (ak <= 0) return 1.f;
    double d = (double)(GetTickCount64() - g_pageAnimT) - std::min(slot, 24) * 13.0 * ak, dur = 260 * ak;
    if (d >= dur) return 1.f; if (d <= 0) return 0.f;
    float t = (float)(d / dur); return 1 - (1 - t) * (1 - t) * (1 - t);
}
static float PageAnimP() { double dur = 240 * AnimKf(AN_PAGE); ULONGLONG d = GetTickCount64() - g_pageAnimT; if (dur <= 0 || d >= dur) return 1.f; float t = (float)(d / dur); return 1 - (1 - t) * (1 - t) * (1 - t); }
static bool g_auto = false, g_autoMoved = false, g_autoSide = false; static POINT g_autoAt{};   // middle-mouse auto-scroll
static bool g_tileDrag = false; static int g_dragGi = -1; static POINT g_dragPt{}, g_downPt{};
// ---- launch profiles and tool shortcuts (stored per game in custom.ini)
struct LProfile { wstring name, exe, args, before, after, dir, id; bool split = false; };   // split: also shown as its own game
struct GTool { wstring name, target; };
static vector<wstring> SplitBar(const wstring& s) { vector<wstring> v; size_t a = 0; for (;;) { size_t b = s.find(L'|', a); v.push_back(s.substr(a, b == wstring::npos ? wstring::npos : b - a)); if (b == wstring::npos) break; a = b + 1; } return v; }
static wstring NoBar(wstring s) { s.erase(std::remove(s.begin(), s.end(), L'|'), s.end()); return s; }
static vector<LProfile> LoadProfiles(const wstring& key) {
    vector<LProfile> v;
    for (int i = 1; i <= 8; i++) {
        wstring s = CustStr(key, (L"Profile" + std::to_wstring(i)).c_str());
        if (s.empty()) continue;
        auto f = SplitBar(s); f.resize(8);
        if (f[0].empty()) continue;
        LProfile p{f[0], f[1], f[2], f[3], f[4], f[5], f[7]}; p.split = f[6] == L"1";
        if (p.id.empty()) p.id = std::to_wstring(i);   // older entries: the slot number
        v.push_back(p);
    }
    return v;
}
static void SaveProfiles(const wstring& key, const vector<LProfile>& v) {
    for (int i = 1; i <= 8; i++) {
        wstring val;
        if (i <= (int)v.size()) { const LProfile& p = v[i - 1]; val = NoBar(p.name) + L"|" + NoBar(p.exe) + L"|" + NoBar(p.args) + L"|" + NoBar(p.before) + L"|" + NoBar(p.after) + L"|" + NoBar(p.dir) + L"|" + (p.split ? L"1" : L"") + L"|" + NoBar(p.id); }
        CustSet(key, (L"Profile" + std::to_wstring(i)).c_str(), val);
    }
}
static wstring NewProfileId(const vector<LProfile>& v) {   // unique within the game, never reused by a later profile
    for (unsigned long long n = (unsigned long long)time(nullptr) % 46656ull * 7 + GetTickCount64() % 7;; n++) {
        wstring id; unsigned long long x = n; do { id += L"0123456789abcdefghijklmnopqrstuvwxyz"[x % 36]; x /= 36; } while (x);
        bool used = false; for (auto& p : v) if (p.id == id) used = true;
        if (!used) return id;
    }
}
static int ActiveProfile(const wstring& key, int count) { int a = _wtoi(CustStr(key, L"ActiveProfile").c_str()); return a >= 1 && a <= count ? a : 0; }
// ---- launch profiles shown as their own game: a copy of the game that always starts with that profile
static void ResetCover(Game& g);
static wstring OwnerStr(const Game& g, const wchar_t* k) { wstring v = CustStr(g.key, k); if (v.empty() && g.child) v = CustStr(g.parentKey, k); return v; }
static int GameByKey(const wstring& key) { for (int i = 0; i < (int)g_games.size(); i++) if (!g_games[i].removed && !_wcsicmp(g_games[i].key.c_str(), key.c_str())) return i; return -1; }
static vector<GTool> LoadTools(const wstring& key) {
    vector<GTool> v;
    for (int i = 1; i <= 12; i++) {
        wstring s = CustStr(key, (L"Tool" + std::to_wstring(i)).c_str());
        if (s.empty()) continue;
        auto f = SplitBar(s); f.resize(2);
        if (!f[1].empty()) v.push_back({f[0].empty() ? f[1] : f[0], f[1]});
    }
    return v;
}
static void SaveTools(const wstring& key, const vector<GTool>& v) {
    for (int i = 1; i <= 12; i++)
        CustSet(key, (L"Tool" + std::to_wstring(i)).c_str(), i <= (int)v.size() ? NoBar(v[i - 1].name) + L"|" + NoBar(v[i - 1].target) : L"");
}
// ---- achievement progress for the "Achievements" view (counts only, cached in cache\achsum.txt)
struct AchSum { int total = 0, done = 0; long long when = 0; };
static std::unordered_map<wstring, AchSum> g_achSum;
static volatile LONG g_achSumBusy = 0;
static const AchSum* AchOf(const Game& g) { if (!g.steam) return nullptr; auto it = g_achSum.find(g.appid); return it == g_achSum.end() || it->second.total <= 0 ? nullptr : &it->second; }
// ---- undo (Ctrl+Z or the button in the message): favourites, hidden, collections, status
struct UndoStep { wstring label; vector<std::function<void()>> fns; ULONGLONG t = 0; };
static UndoStep g_undo; static bool g_undoing = false, g_toastUndo = false;
static void Toast(const wstring& t, int ms);
static void PushUndo(const wstring& label, std::function<void()> fn) {
    if (g_undoing) return;
    ULONGLONG now = GetTickCount64();
    if (now - g_undo.t > 250) g_undo.fns.clear();   // a bulk action in one go = one undo step
    g_undo.fns.push_back(fn); g_undo.t = now;
    g_undo.label = g_undo.fns.size() > 1 ? std::to_wstring(g_undo.fns.size()) + L" games: " + label : label;
    g_forceToast = true; Toast(g_undo.label, 6000); g_forceToast = false;
    g_toastUndo = true;
}
static void DoUndo() {
    if (g_undo.fns.empty()) return;
    g_undoing = true;
    for (auto it = g_undo.fns.rbegin(); it != g_undo.fns.rend(); ++it) (*it)();
    g_undoing = false;
    g_undo.fns.clear();
    Toast(L"Undone", 2000);
}
// ---- notification centre: everything the launcher said in its messages
struct Note { time_t t; wstring text; };
static vector<Note> g_notes; static int g_notesUnseen = 0;
// ---- smart search
static wstring Squash(const wstring& s) { wstring o; for (wchar_t c : s) if (iswalnum(c)) o += (wchar_t)towlower(c); return o; }
static wstring Initials(const wstring& s) {
    wstring o; bool start = true;
    for (wchar_t c : s) {
        if (iswdigit(c)) { o += c; start = false; }
        else if (iswalnum(c)) { if (start) o += (wchar_t)towlower(c); start = false; }
        else start = true;
    }
    return o;
}
static const wchar_t* STATUS_NAMES_L[5] = {L"no status", L"playing", L"completed", L"backlog", L"abandoned"};
static bool SearchMatch(const Game& g, const wstring& f) {   // f is lower case
    if (g.sFor != g.name) { g.sFor = g.name; g.sLow = Lower(g.name); g.sSq = Squash(g.name); g.sIni = Initials(g.name); }
    if (g.sLow.find(f) != wstring::npos) return true;
    wstring sf = Squash(f);
    if (sf.empty()) return false;
    if (g.sSq.find(sf) != wstring::npos) return true;             // "gtav", "halflife"
    if (sf.size() >= 2 && g.sIni.compare(0, sf.size(), sf) == 0) return true;   // "rdr2"
    for (auto& c : g.cols) if (Lower(c).find(f) != wstring::npos) return true;          // collection names
    if (f.size() >= 3 && g.status && wstring(STATUS_NAMES_L[g.status]).compare(0, f.size(), f) == 0) return true;
    return false;
}
// ---- filters (header "Filters" panel): OR inside a group, AND between groups
static int g_flt = 0;
static const int FLT_N = 17;
static const wchar_t* FLT_NAMES[FLT_N] = {L"Installed", L"Never played", L"Last 2 weeks", L"10+ hours", L"Steam", L"Other stores", L"Favorites",
                                         L"Downloads & updates", L"Not installed", L"Playing", L"Completed", L"Backlog", L"Abandoned", L"No status", L"Problems", L"Epic Games", L"Short (under 10 h)"};
static const vector<vector<int>> FLT_GROUPS = {{0, 8}, {4, 5, 15}, {1, 2, 3, 16}, {9, 10, 11, 12, 13}, {6}, {7}, {14}};
static std::unordered_map<int, wstring> g_problems;   // game -> what's wrong (missing exe, listed twice)
static bool FltBit(const Game& g, int gi, int b) {
    long long now = (long long)time(nullptr);
    switch (b) {
    case 0: return g.installed;
    case 1: return g.playSec < 60;
    case 2: return g.lastPlayed > 0 && now - g.lastPlayed <= 14 * 86400;
    case 3: return g.playSec >= 36000;
    case 4: return g.steam;
    case 5: return !g.steam && !g.epic;
    case 15: return g.epic;
    case 16: return g.hltb > 0 && g.hltb < 10;
    case 6: return g.fav;
    case 7: return g.dl != 0;
    case 8: return !g.installed;
    case 9: case 10: case 11: case 12: return g.status == b - 8;
    case 13: return g.status == 0;
    case 14: return g_problems.count(gi) > 0;
    }
    return true;
}
static bool PassFlt(const Game& g, int gi) {
    if (!g_flt) return true;
    for (auto& grp : FLT_GROUPS) {
        bool any = false, ok = false;
        for (int b : grp) if (g_flt & (1 << b)) { any = true; if (FltBit(g, gi, b)) { ok = true; break; } }
        if (any && !ok) return false;
    }
    return true;
}
static bool ExistsCached(const wstring& p) {   // file checks while typing in search cost time: keep them 20 s
    static std::unordered_map<wstring, std::pair<bool, ULONGLONG>> cache;
    ULONGLONG now = GetTickCount64();
    auto it = cache.find(p);
    if (it != cache.end() && now - it->second.second < 20000) return it->second.first;
    bool e = GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
    cache[p] = {e, now};
    return e;
}
static void ComputeProblems() {
    g_problems.clear();
    std::unordered_map<wstring, int> byName;
    vector<std::pair<wstring, int>> steamDirs;
    for (int i = 0; i < (int)g_games.size(); i++) {
        const Game& g = g_games[i];
        if (g.removed) continue;
        if (!g.steam && !g.epic && !g.exe.empty() && !ExistsCached(g.exe)) g_problems[i] = L"Exe not found: " + g.exe;
        if (g.steam && g.installed && g.dir.size() > 3) steamDirs.push_back({Lower(g.dir) + L"\\", i});
        wstring k; for (wchar_t ch : Lower(g.name)) if (iswalnum(ch)) k += ch;
        if (k.empty()) continue;
        auto it = byName.find(k);
        if (it == byName.end()) { byName[k] = i; continue; }
        int j = it->second;
        auto src = [](const Game& x) { if (x.steam) return wstring(L"Steam"); if (x.epic) return wstring(L"Epic Games"); wstring s = CustStr(x.key, L"Source"); return s.empty() ? wstring(L"Other") : s == L"Ubisoft" ? wstring(L"Ubisoft Connect") : s == L"EA" ? wstring(L"EA app") : s; };
        if (!g_problems.count(i)) g_problems[i] = L"Listed twice - also as \"" + g_games[j].name + L"\" (" + src(g_games[j]) + L")";
        if (!g_problems.count(j)) g_problems[j] = L"Listed twice - also as \"" + g.name + L"\" (" + src(g) + L")";
    }
    for (int i = 0; i < (int)g_games.size(); i++) {
        const Game& g = g_games[i];
        if (g.removed || g.steam || g.exe.empty() || g_problems.count(i)) continue;
        wstring le = Lower(g.exe);
        for (auto& sd : steamDirs) if (le.compare(0, sd.first.size(), sd.first) == 0) { g_problems[i] = L"Already in your Steam library as \"" + g_games[sd.second].name + L"\""; break; }
    }
}
static void Refilter() {
    ComputeProblems();
    // g_games itself is never reordered (the cover loader thread holds indices into it)
    wstring f = Lower(g_filter);
    g_collections.clear();
    for (auto& g : g_games) if (!g.removed) for (auto& c : g.cols) {
        bool have = false;
        for (auto& x : g_collections) if (!_wcsicmp(x.c_str(), c.c_str())) have = true;
        if (!have) g_collections.push_back(c);
    }
    std::sort(g_collections.begin(), g_collections.end(), [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    if (g_viewMode == V_COL) {
        bool ok = false;
        for (auto& c : g_collections) if (!_wcsicmp(c.c_str(), g_viewCol.c_str())) ok = true;
        if (!ok) g_viewMode = V_ALL;
    }

    vector<int> visible, byName;
    for (int i = 0; i < (int)g_games.size(); i++) {
        Game& g = g_games[i];
        if (g.removed) continue;
        if (!g.installed && !g_showUninstalled && g_viewMode != V_NOTINST) continue;
        if (!f.empty() && !SearchMatch(g, f)) continue;
        if (!PassFlt(g, i)) continue;
        if (!g.hidden) byName.push_back(i);
        if (g_viewMode == V_HIDDEN ? !g.hidden : g.hidden) continue;
        if (g_viewMode == V_FAV && !g.fav) continue;
        if (g_viewMode == V_COL && !HasCol(g, g_viewCol)) continue;
        if (g_viewMode == V_INSTALLED && !g.installed) continue;
        if (g_viewMode == V_NOTINST && g.installed) continue;
        if (g_viewMode == V_PROBLEMS && !g_problems.count(i)) continue;
        if (g_viewMode == V_ACH && !AchOf(g)) continue;
        visible.push_back(i);
    }
    std::stable_sort(byName.begin(), byName.end(), ByName);
    std::stable_sort(visible.begin(), visible.end(), ByName);
    if (g_sort == 1) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    if (g_sort == 2) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].playSec > g_games[b].playSec; });
    if (g_sort == 3) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].size > g_games[b].size; });
    if (g_sort == 4) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].added > g_games[b].added; });
    if (g_viewMode == V_ACH) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) {   // closest to 100 % first, finished ones last
        const AchSum* x = AchOf(g_games[a]); const AchSum* y = AchOf(g_games[b]);
        double px = x ? (double)x->done / x->total : 0, py = y ? (double)y->done / y->total : 0;
        bool fx = px >= 1, fy = py >= 1;
        if (fx != fy) return !fx;
        return px > py;
    });
    g_view = visible;
    if (g_viewMode == V_COLLECTIONS) g_view.clear();

    // shelves on the home page (all games, no search)
    g_shelfData.assign(g_shelves.size(), {});
    g_shelfPos.resize(g_shelves.size(), 0); g_shelfTgt.resize(g_shelves.size(), 0);
    if (g_viewMode == V_HOME && f.empty() && !g_flt) {
        for (size_t k = 0; k < g_shelves.size(); k++) {
            wstring src = ShelfBase(g_shelves[k]);
            vector<int>& l = g_shelfData[k];
            for (int i : byName) {
                Game& g = g_games[i];
                bool in = src == L"recent" ? g.lastPlayed > 0 : src == L"fav" ? g.fav : src == L"added" ? g.added > 0 : src == L"unplayed" ? (g.installed && g.lastPlayed <= 0 && g.playSec <= 0) :
                          src == L"most" ? g.playSec > 0 : src == L"steam" ? g.steam : src == L"nonsteam" ? !g.steam : src == L"installed" ? g.installed : src == L"notinst" ? !g.installed : (src.size() == 7 && src.rfind(L"status", 0) == 0) ? g.status == src[6] - L'0' :
                          src.rfind(L"col:", 0) == 0 ? HasCol(g, src.substr(4)) : false;
                if (in) l.push_back(i);
            }
            if (src == L"recent") std::stable_sort(l.begin(), l.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
            if (src == L"added") std::stable_sort(l.begin(), l.end(), [](int a, int b) { return g_games[a].added > g_games[b].added; });
            if (src == L"most") std::stable_sort(l.begin(), l.end(), [](int a, int b) { return g_games[a].playSec > g_games[b].playSec; });
            if (l.size() > 40) l.resize(40);
        }
        g_view.clear();   // Home shows only shelves
    }

    // sidebar: grouped like Steam (favorites, collections, all), flat while searching
    g_sideRows.clear();
    auto group = [&](const wstring& key, const wstring& label, const vector<int>& list) {
        if (list.empty()) return;
        g_sideRows.push_back({true, key, label, -1, (int)list.size()});
        if (!GroupClosed(key)) for (int i : list) g_sideRows.push_back({false, key, L"", i, 0});
    };
    if (!f.empty()) { group(L"*search", L"RESULTS", byName); return; }
    vector<int> favs;
    for (int i : byName) if (g_games[i].fav) favs.push_back(i);
    group(L"*fav", L"FAVORITES", favs);
    for (auto& c : g_collections) {
        vector<int> l;
        for (int i : byName) if (HasCol(g_games[i], c)) l.push_back(i);
        group(L"c:" + c, c, l);
    }
    group(L"*all", L"ALL GAMES", byName);
}
