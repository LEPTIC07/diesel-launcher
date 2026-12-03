// Diesel Launcher - settings window basics, theme files, keyboard shortcuts
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- settings window
static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool AutostartOn() {
    wchar_t b[MAX_PATH * 2]; DWORD sz = sizeof(b);
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, L"DieselLauncher", RRF_RT_REG_SZ, nullptr, b, &sz) == ERROR_SUCCESS;
}
static void SetAutostart(bool on) {
    if (on) {
        wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
        wstring v = L"\"" + wstring(p) + L"\"";
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"DieselLauncher", REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"DieselLauncher");
}


static void ToTray();
static const wchar_t* HK_NAMES[5] = {L"Off", L"Ctrl+Alt+D", L"Ctrl+Shift+Space", L"Ctrl+Alt+Home", L"Win+Shift+D"};
static const UINT HK_MOD[5] = {0, MOD_CONTROL | MOD_ALT, MOD_CONTROL | MOD_SHIFT, MOD_CONTROL | MOD_ALT, MOD_WIN | MOD_SHIFT};
static const UINT HK_VK[5] = {0, 'D', VK_SPACE, VK_HOME, 'D'};
static int g_hotkey = 1; static bool g_hotkeyBp = false;
static void RegisterLauncherHotkey(bool tell) {
    UnregisterHotKey(g_hwnd, 1);
    if (g_hotkey <= 0 || g_hotkey > 4) return;
    if (!RegisterHotKey(g_hwnd, 1, HK_MOD[g_hotkey] | 0x4000 /* MOD_NOREPEAT */, HK_VK[g_hotkey])) {
        Log(wstring(L"Shortcut ") + HK_NAMES[g_hotkey] + L" could not be registered (used by another program)");
        if (tell) Toast(wstring(HK_NAMES[g_hotkey]) + L" is already used by another program - pick another shortcut", 6000);
    }
}
static const int ST_B_CLOSE_ID = 707;   // = ST_B_CLOSE (checked below)
struct StState {
    HWND wnd = nullptr;
    int page = 0, hov = 0, down = 0, drag = 0;
    vector<Hit> hits;
    vector<std::pair<int, RECT>> tracks;   // slider id -> track rect
    int scroll = 0, maxScroll = 0, clipT = 0, clipB = 0, clipL = 0;   // long pages scroll
};
static StState g_st;
static ULONGLONG g_stAnimT = 0;   // page change: the content slides in
static float StAnimP() { double ak = AnimKf(AN_PANELS); if (ak <= 0) return 1.f; double d = (double)(GetTickCount64() - g_stAnimT) / (200.0 * ak); if (d >= 1) return 1.f; float t = (float)d; return 1 - (1 - t) * (1 - t) * (1 - t); }
static void StAnimStart() { g_stAnimT = GetTickCount64(); if (g_st.wnd) SetTimer(g_st.wnd, 7, 15, nullptr); }
static bool StHitVisible(const Hit& x) {   // page content scrolled out of view can't be clicked
    if (x.idx == ST_B_CLOSE_ID || (x.idx >= 1000 && x.idx < 1100) || x.r.left < g_st.clipL || g_st.clipB <= g_st.clipT) return true;
    return x.r.bottom > g_st.clipT && x.r.top < g_st.clipB;
}
static void StInvalidate() { if (g_st.wnd) InvalidateRect(g_st.wnd, nullptr, FALSE); }
static void SetPerRow(int v);
static const DWORD ACCENTS[] = {0x5aa9e6, 0x2ec4b6, 0x5fbf77, 0xa3d65c, 0xf5c518, 0xf5a524, 0xff5a3c, 0xff7aa2, 0xbd93f9, 0x9d8cff};
static const int WIN_PRESETS[4][2] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}};
static void SetWindowSize(int w, int h);
static bool AskOn() { for (auto k : {L"NoAsk_CloseGame", L"NoAsk_ResetCustom", L"NoAsk_RemoveGame", L"NoAsk_DeleteCollection"}) if (IniInt(L"Launcher", k, 0)) return false; return true; }
static int g_startView = 1;   // 0 last used, 1 all games, 2 collections, 3 favorites, 4 installed
enum { ST_NAV = 1, ST_THEME = 100, ST_ACC_DEF = 200, ST_ACC0 = 201, ST_ACC_CUSTOM = 211,
       ST_BG0 = 300, ST_BG_PICK = 303,
       ST_SL_DIM = 400, ST_SL_BLUR, ST_SL_UI, ST_SL_ROW, ST_SL_GAP, ST_SL_VOL, ST_SL_SIDEW, ST_SL_HUE, ST_SL_SAT, ST_SL_VAL, ST_SL_TEXT, ST_SL_TB, ST_SL_SCROLL,
       ST_T_SIDECOV = 500, ST_T_HIDESIDE, ST_T_UNINST, ST_T_LIFT, ST_T_BOX, ST_T_RESTORE, ST_T_MAX, ST_T_AUTO, ST_T_STEAM,
       ST_T_SND, ST_T_SNDHOVER, ST_T_SNDCLICK, ST_T_SNDLAUNCH, ST_T_SPLASH, ST_T_PADHINTS, ST_T_COMPACT, ST_T_SHELVES, ST_T_BADGES, ST_T_COUNT, ST_T_NAVBTN, ST_T_TRAYMIN, ST_T_TRAYCLOSE, ST_T_ASK, ST_T_TOASTS, ST_T_BELL, ST_T_NOTIFDL, ST_T_NOTIFSND, ST_T_DISCORD, ST_T_STATUSB, ST_T_PGCHIPS, ST_T_PGACH, ST_T_PGLEN, ST_T_PGTOOLS, ST_T_PGLOC, ST_T_BPSTART, ST_T_HKBP, ST_T_SIZE, ST_T_SIZECOV, ST_T_ANIM,
       ST_SORT0 = 600, ST_LAUNCH0 = 610, ST_PACK0 = 620, ST_START0 = 630, ST_WIN0 = 640, ST_FONT0 = 650, ST_CE0 = 660, ST_TILE0 = 670, ST_PAGE0 = 680,
       ST_B_KEY = 700, ST_B_GETKEY, ST_B_REFRESH, ST_B_DELKEY, ST_B_INI, ST_B_CUSTOM, ST_B_FOLDER, ST_B_CLOSE, ST_B_TEST, ST_B_UIAPPLY, ST_B_CRESET, ST_B_DCID, ST_B_TITLE, ST_B_EXPORT, ST_B_IMPORT, ST_B_LOG,
       ST_B_THSAVE, ST_B_THIMP, ST_B_THDIR, ST_B_KEYRST, ST_B_GOGIMP, ST_T_EPIC, ST_B_SNDDIR, ST_B_SGKEY, ST_B_SGDEL, ST_T_AUTOART, ST_B_EAIMP, ST_B_UBIIMP, ST_B_PLUGDIR, ST_B_PLUGLOAD, ST_B_VORTEX, ST_B_PTIMP, ST_T_PTAUTO,
       ST_HK0 = 1280, ST_BPN0 = 1290,
       ST_RND0 = 1200, ST_ASP0 = 1210, ST_PLC0 = 1220, ST_SRH0 = 1230, ST_ANI0 = 1240, ST_DATE0 = 1250, ST_PFMT0 = 1260, ST_CLK0 = 1270, ST_GAL0 = 1300, ST_GAL_UNDO = 1399,
       ST_THF0 = 1400, ST_THDEL0 = 1500, ST_ANB0 = 1800, ST_SNDF0 = 1600, ST_SNDR0 = 1610, ST_SNDP0 = 1620, ST_KEY0 = 1700, ST_PLUG0 = 1900 };
static const wchar_t* ST_PAGES[] = {L"Theme & colors", L"Background", L"Library", L"General", L"Sounds", L"Games & stores", L"Layout", L"Colors", L"Notifications", L"Look", L"Game page", L"About", L"Gallery", L"Controls", L"Big Picture", L"Plugins"};
static const int ST_PAGE_COUNT = 16;   // pages 6 and 7 are no longer shown (their parts moved)
static const int NAV_N = 14;
static const int NAV_ORD[NAV_N] = {3, 2, 10, 12, 0, 9, 1, 4, 14, 13, 5, 15, 8, 11};   // order for LB / RB and search
static const int THEME_SUB[5] = {12, 0, 9, 1, 4};                                // the pages inside "Appearance"
static const wchar_t* THEME_SUB_NAMES[5] = {L"Gallery", L"Theme & colors", L"Look", L"Background", L"Sounds"};
struct StNav { const wchar_t* name; int first; };
static const int ST_NAV_N = 10;
static const StNav ST_NAVS[ST_NAV_N] = {{L"General", 3}, {L"Library", 2}, {L"Game page", 10}, {L"Appearance", 12}, {L"Big Picture", 14}, {L"Controls", 13}, {L"Games & stores", 5}, {L"Plugins", 15}, {L"Notifications", 8}, {L"About", 11}};
static bool IsThemePage(int p) { for (int k : THEME_SUB) if (k == p) return true; return false; }
static int g_stThemeSub = 12;   // last visited page inside Themes
static int g_uiPending = 100;   // UI size chosen in settings, applied with the Apply button

static void StHit(RectF r, int id) { g_st.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, id, 0}); }
// settings search: the field above the page list, matches highlighted on the page
static HWND g_stSearch = nullptr; static wstring g_stFind;
static bool StFound(const wchar_t* t) { return !g_stFind.empty() && t && Lower(t).find(g_stFind) != wstring::npos; }
static const wchar_t* ST_WORDS[16] = {
    L"theme colors colours accent dark background sidebar text hue saturation brightness reset edit",
    L"background wallpaper image picture dim blur",
    L"library view covers names list games per row cover spacing sort order open at start tab hover lift name box badges status icons size sidebar width rows compact tabs title bar count back forward click cover",
    L"general behavior after starting minimize close window size restore bring back maximized windows autostart start with windows splash tray ask confirm questions",
    L"sounds sound effects volume hover click launch pack custom wav own",
    L"import steam epic games gog galaxy ea app origin electronic arts ubisoft connect uplay web api key owned games account refresh uninstalled",
    L"layout font sidebar width tabs compact shelves home badges count title bar back forward library view list names game page cinema minimal",
    L"colors colors accent background sidebar text hue saturation brightness reset",
    L"notifications messages toast bell sound download update discord status rich presence",
    L"look font ui size scale text size corners round square cover shape portrait wide banner play button color green animations title bar height text",
    L"game page style steam cinema minimal chips achievements length tools location size on disk dates date format play time",
    L"about version folder library.ini custom artwork export import share settings log crash report",
    L"gallery styles presets ready made themes one click look undo my themes save share file folder",
    L"controls shortcuts keyboard keys hotkeys f2 f5 f11 ctrl customize rename refresh search favorite random global controller hints scroll speed wheel",
    L"big picture full screen tv couch controller continue playing start",
    L"plugins extensions tools scripts actions before after hooks save backup mod manager vortex"};
static void StSearchChanged() {
    wchar_t b[128]; GetWindowTextW(g_stSearch, b, 128);
    g_stFind = Lower(b);
    while (!g_stFind.empty() && iswspace(g_stFind.back())) g_stFind.pop_back();
    if (!g_stFind.empty())
        for (int k = 0; k < NAV_N; k++) {
            int i = NAV_ORD[k];
            if (Lower(ST_PAGES[i]).find(g_stFind) != wstring::npos || wstring(ST_WORDS[i]).find(g_stFind) != wstring::npos) { if (g_st.page != i) g_st.scroll = 0; g_st.page = i; break; }
        }
    InvalidateRect(g_st.wnd, nullptr, FALSE);
}
static void StLabel(Graphics& g, const wchar_t* t, REAL x, REAL y) {
    if (StFound(t)) { SolidBrush hb(C(COL_ACCENT, 60)); FillRound(g, &hb, RectF(x - S(6), y - S(3), (REAL)S(300), (REAL)S(24)), (REAL)S(4)); }
    DrawText(g, t, fLabel, C(COL_DIM), RectF(x, y, (REAL)S(400), (REAL)S(18)));
}
static void StRowText(Graphics& g, const wchar_t* t, const wchar_t* sub, REAL x, REAL y, REAL w) {
    if (StFound(t) || StFound(sub)) { SolidBrush hb(C(COL_ACCENT, 55)); FillRound(g, &hb, RectF(x - S(8), y - S(5), w + S(16), (REAL)S(48)), (REAL)S(6)); }
    DrawText(g, t, fItem, C(COL_TEXT), RectF(x, y, w, (REAL)S(20)));
    if (sub && *sub) DrawText(g, sub, fInfo, C(COL_DIM), RectF(x, y + S(20), w, (REAL)S(18)));
}
static void StToggle(Graphics& g, REAL x, REAL y, int id, bool on) {
    RectF r(x, y, (REAL)S(42), (REAL)S(24));
    bool hov = g_st.hov == id;
    SolidBrush b(on ? C(hov ? Shade(COL_ACCENT, 20) : COL_ACCENT) : C(0xffffff, hov ? 60 : 38));
    FillRound(g, &b, r, r.Height / 2);
    SolidBrush k(C(0xffffff));
    REAL d = (REAL)S(18);
    g.FillEllipse(&k, on ? r.X + r.Width - d - S(3) : r.X + S(3), r.Y + S(3), d, d);
    StHit(r, id);
}
static void StToggleRow(Graphics& g, REAL x, REAL& y, REAL w, const wchar_t* t, const wchar_t* sub, int id, bool on) {
    StRowText(g, t, sub, x, y, w - S(60));
    StToggle(g, x + w - S(42), y + S(6), id, on);
    y += S(52);
}
static void StSeg(Graphics& g, REAL x, REAL y, int id0, const vector<const wchar_t*>& opts, int sel) {
    REAL h = (REAL)S(32), cx = x;
    vector<REAL> ws;
    for (auto o : opts) { RectF m; g.MeasureString(o, -1, fInfo, PointF(0, 0), &m); ws.push_back(m.Width + S(28)); }
    REAL total = 0; for (REAL w : ws) total += w;
    SolidBrush bg(C(0xffffff, 18));
    FillRound(g, &bg, RectF(x, y, total + S(6), h), (REAL)S(6));
    cx += S(3);
    for (size_t i = 0; i < opts.size(); i++) {
        RectF r(cx, y + S(3), ws[i], h - S(6));
        bool on = (int)i == sel, hov = g_st.hov == id0 + (int)i;
        if (on) { SolidBrush a(C(COL_ACCENT)); FillRound(g, &a, r, (REAL)S(4)); }
        else if (hov) { SolidBrush a(C(0xffffff, 22)); FillRound(g, &a, r, (REAL)S(4)); }
        int ar = (COL_ACCENT >> 16) & 255, ag = (COL_ACCENT >> 8) & 255, ab = COL_ACCENT & 255;
        DWORD onText = (ar * 299 + ag * 587 + ab * 114) / 1000 > 150 ? 0x101214 : 0xffffff;
        DrawText(g, opts[i], fInfo, C(on ? onText : COL_TEXT), r, StringAlignmentCenter);
        StHit(r, id0 + (int)i);
        cx += ws[i];
    }
}
static void StSlider(Graphics& g, REAL x, REAL y, REAL w, int id, int mn, int mx, int val, const wstring& valText, bool enabled = true) {
    REAL cy = y + S(12);
    RectF track(x, cy - S(2), w, (REAL)S(4));
    SolidBrush t(C(0xffffff, enabled ? 30 : 12));
    FillRound(g, &t, track, (REAL)S(2));
    REAL kx = x + w * (REAL)(val - mn) / (mx - mn);
    SolidBrush f(C(COL_ACCENT, enabled ? 255 : 80));
    FillRound(g, &f, RectF(x, cy - S(2), std::max((REAL)S(4), kx - x), (REAL)S(4)), (REAL)S(2));
    bool hov = enabled && (g_st.hov == id || g_st.drag == id);
    REAL kr = (REAL)(hov ? S(9) : S(8));
    SolidBrush ks(C(0x000000, 70)); g.FillEllipse(&ks, kx - kr, cy - kr + S(1.5), kr * 2, kr * 2);
    SolidBrush k(C(enabled ? 0xffffff : 0x777777)); g.FillEllipse(&k, kx - kr, cy - kr, kr * 2, kr * 2);
    DrawText(g, valText, fInfo, C(COL_TEXT), RectF(x + w + S(16), y, (REAL)S(90), (REAL)S(24)));
    if (enabled) {
        g_st.tracks.push_back({id, {(int)x, (int)y, (int)(x + w), (int)(y + S(24))}});
        StHit(RectF(x - S(10), y - S(4), w + S(20), (REAL)S(32)), id);
    }
}
static void StSliderRow(Graphics& g, REAL x, REAL& y, REAL w, const wchar_t* t, const wchar_t* sub, int id, int mn, int mx, int val, const wstring& vt, bool en = true) {
    StRowText(g, t, sub, x, y, (REAL)S(260));
    StSlider(g, x + S(280), y + S(6), w - S(280) - S(100), id, mn, mx, val, vt, en);
    y += S(56);
}
static void StBtn(Graphics& g, RectF r, const wchar_t* t, int id, bool primary = false, bool enabled = true) {
    bool hov = enabled && g_st.hov == id;
    if (primary) {
        LinearGradientBrush b(PointF(r.X, r.Y), PointF(r.X + r.Width, r.Y), C(hov ? Shade(COL_ACCENT, 25) : COL_ACCENT), C(hov ? COL_ACCENT : Shade(COL_ACCENT, -20))); b.SetWrapMode(WrapModeTileFlipXY);
        FillRound(g, &b, r, (REAL)S(4));
    } else { SolidBrush b(C(0xffffff, !enabled ? 8 : hov ? 42 : 22)); FillRound(g, &b, r, (REAL)S(4)); }
    int ar = (COL_ACCENT >> 16) & 255, ag = (COL_ACCENT >> 8) & 255, ab = COL_ACCENT & 255;
    DWORD pt = (ar * 299 + ag * 587 + ab * 114) / 1000 > 150 ? 0x101214 : 0xffffff;
    DrawText(g, t, FitFont(g, t, fInfo, fLabel, r.Width - S(12)), C(!enabled ? 0x6a6d72 : primary ? pt : hov ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
    if (enabled) StHit(r, id);
}


// ---------------------------------------------------------------- own themes: one .ini file per theme in the themes folder
static const wchar_t* THEME_KEYS[] = {L"Theme", L"Accent", L"Background", L"Sidebar", L"TextColor", L"Corners", L"CoverShape", L"PlayButton", L"SidebarRows",
    L"Animations", L"Font", L"TileStyle", L"PageStyle", L"BackgroundMode", L"BackgroundImage", L"BackgroundDim", L"BackgroundBlur", L"CoverSpacing", L"HoverLift",
    L"HoverNameBox", L"SidebarCovers", L"SoundStyle", L"SoundFileHover", L"SoundFileClick", L"SoundFileBack", L"SoundFileLaunch", L"TextSize", L"TitleBarHeight"};
static int g_styleApplied = -1;
struct ThemeFile { wstring file, name; DWORD bg, side, acc; };
static vector<ThemeFile> g_themeFiles;
static wstring g_themeApplied;
static wstring ThemesDir() { return g_dir + L"\\themes"; }
static bool ParseHex(const wstring& v, DWORD& c) { if (v.size() < 6) return false; wchar_t* e; unsigned long x = wcstoul(v.c_str() + (v[0] == L'#'), &e, 16); c = x & 0xffffff; return true; }
static void ScanThemeFiles() {
    g_themeFiles.clear();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((ThemesDir() + L"\\*.ini").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wstring f = ThemesDir() + L"\\" + fd.cFileName;
        wchar_t b[256];
        GetPrivateProfileStringW(L"Theme", L"Name", L"", b, 256, f.c_str());
        ThemeFile t; t.file = f; t.name = b[0] ? b : wstring(fd.cFileName).substr(0, wcslen(fd.cFileName) - 4);
        GetPrivateProfileStringW(L"Theme", L"Theme", L"", b, 256, f.c_str());
        int ti = 0; for (int i = 0; i < THEME_COUNT; i++) if (!_wcsicmp(THEMES[i].id, b)) ti = i;
        t.bg = THEMES[ti].mainBot; t.side = THEMES[ti].side; t.acc = THEMES[ti].accent;
        DWORD c;
        GetPrivateProfileStringW(L"Theme", L"Background", L"", b, 256, f.c_str()); if (ParseHex(b, c)) t.bg = c;
        GetPrivateProfileStringW(L"Theme", L"Sidebar", L"", b, 256, f.c_str()); if (ParseHex(b, c)) t.side = c;
        GetPrivateProfileStringW(L"Theme", L"Accent", L"", b, 256, f.c_str()); if (ParseHex(b, c)) t.acc = c;
        g_themeFiles.push_back(t);
        if (g_themeFiles.size() >= 60) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_themeFiles.begin(), g_themeFiles.end(), [](const ThemeFile& a, const ThemeFile& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
}
static wstring SafeName(wstring n) {
    for (auto& c : n) if (wcschr(L"\\/:*?\"<>|", c)) c = L'_';
    while (!n.empty() && (n.back() == L' ' || n.back() == L'.')) n.pop_back();
    return n.substr(0, 60);
}
static void SaveThemeFile() {
    wstring name = L"My theme";
    if (!InputBox(L"Save theme", L"Name for your theme (saved in the themes folder, ready to share):", name)) return;
    wstring safe = SafeName(name);
    if (safe.empty()) return;
    CreateDirectoryW(ThemesDir().c_str(), nullptr);
    wstring file = ThemesDir() + L"\\" + safe + L".ini", assets = ThemesDir() + L"\\" + safe;
    if (Exists(file) && !DarkConfirm(L"A theme called \"" + name + L"\" exists already. Replace it?", L"Replace")) return;
    DeleteFileW(file.c_str());
    WritePrivateProfileStringW(L"Theme", L"Name", name.c_str(), file.c_str());
    for (auto k : THEME_KEYS) {
        wstring v = IniStr(L"Launcher", k);
        bool asset = !wcscmp(k, L"BackgroundImage") || !wcsncmp(k, L"SoundFile", 9);
        if (asset && !v.empty()) {   // pictures and sounds travel with the theme
            wstring src = Resolve(v);
            if (!Exists(src)) continue;
            CreateDirectoryW(assets.c_str(), nullptr);
            wstring fn = src.substr(src.find_last_of(L"\\/") + 1), dst = assets + L"\\" + fn;
            if (_wcsicmp(src.c_str(), dst.c_str())) CopyFileW(src.c_str(), dst.c_str(), FALSE);
            v = L"themes\\" + safe + L"\\" + fn;
        }
        if (!v.empty()) WritePrivateProfileStringW(L"Theme", k, v.c_str(), file.c_str());
    }
    g_themeApplied = file; SaveStr(L"ThemeFile", L"themes\\" + safe + L".ini");
    ScanThemeFiles();
    Toast(L"Theme \"" + name + L"\" saved", 3000);
}
static void ReloadLook() {   // after a theme file was applied: read the look again and redraw everything
    g_gapPx = std::max(4, std::min(48, IniInt(L"Launcher", L"CoverSpacing", 20)));
    g_hoverLift = IniInt(L"Launcher", L"HoverLift", 1) != 0;
    g_hoverBox = IniInt(L"Launcher", L"HoverNameBox", 1) != 0;
    g_tileStyle = std::max(0, std::min(2, IniInt(L"Launcher", L"TileStyle", 0)));
    g_pageStyle = std::max(0, std::min(2, IniInt(L"Launcher", L"PageStyle", 0)));
    g_roundMode = std::max(0, std::min(2, IniInt(L"Launcher", L"Corners", 1)));
    g_coverAspect = std::max(0, std::min(2, IniInt(L"Launcher", L"CoverShape", 0)));
    g_playCol = std::max(0, std::min(2, IniInt(L"Launcher", L"PlayButton", 0)));
    g_textPct = std::max(85, std::min(130, IniInt(L"Launcher", L"TextSize", 100)));
    g_tbPx = std::max(30, std::min(56, IniInt(L"Launcher", L"TitleBarHeight", 36)));
    g_sideRowMode = std::max(0, std::min(2, IniInt(L"Launcher", L"SidebarRows", 1)));
    g_animMode = std::max(0, std::min(3, IniInt(L"Launcher", L"Animations", 2)));
    g_sideCovers = IniInt(L"Launcher", L"SidebarCovers", 1) != 0;
    { wstring fn = IniStr(L"Launcher", L"Font", L"Segoe UI"); g_fontName = FONT_CHOICES[0]; for (auto c : FONT_CHOICES) if (fn == c) g_fontName = c; }
    { wstring sp = Lower(IniStr(L"Launcher", L"SoundStyle", L"soft")); g_sndPack = sp == L"retro" ? 1 : sp == L"diesel" ? 2 : 0; }
    {
        wstring bm = Lower(IniStr(L"Launcher", L"BackgroundMode", L"theme"));
        g_bgMode = bm == L"image" ? 1 : bm == L"lastplayed" ? 2 : 0;
        g_bgImage = Resolve(IniStr(L"Launcher", L"BackgroundImage"));
        if (g_bgMode == 1 && !Exists(g_bgImage)) g_bgMode = 0;
        g_bgDim = std::max(0, std::min(95, IniInt(L"Launcher", L"BackgroundDim", 65)));
        g_bgBlur = std::max(0, std::min(10, IniInt(L"Launcher", L"BackgroundBlur", 4)));
    }
    BuildSounds();
    ColoursChanged();
    CreateFonts();
    g_bgW = 0; g_lastGap = -1; g_searchRc = {}; g_styleApplied = -1; SaveInt(L"StylePreset", 0);
    EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen);
    LayoutEdit();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ApplyThemeFile(const wstring& file) {
    if (!Exists(file)) { ScanThemeFiles(); return; }
    for (auto k : THEME_KEYS) {
        wchar_t b[1024];
        GetPrivateProfileStringW(L"Theme", k, L"\x01", b, 1024, file.c_str());
        WritePrivateProfileStringW(L"Launcher", k, (b[0] == 1 || !b[0]) ? nullptr : b, g_ini.c_str());   // keys the theme leaves out go back to default
    }
    g_themeApplied = file;
    wstring rel = file.rfind(g_dir + L"\\", 0) == 0 ? file.substr(g_dir.size() + 1) : file;
    SaveStr(L"ThemeFile", rel);
    ReloadLook();
}
static void ImportThemeFile() {
    wchar_t f[MAX_PATH] = L"";
    OPENFILENAMEW o{sizeof(o)}; o.hwndOwner = g_st.wnd ? g_st.wnd : g_hwnd;
    o.lpstrFilter = L"Diesel themes (*.ini)\0*.ini\0"; o.lpstrFile = f; o.nMaxFile = MAX_PATH; o.lpstrTitle = L"Import a theme";
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    wchar_t b[16]; GetPrivateProfileSectionNamesW(b, 16, f);
    if (_wcsicmp(b, L"Theme")) { Toast(L"This file is not a Diesel theme (no [Theme] section).", 5000); return; }
    CreateDirectoryW(ThemesDir().c_str(), nullptr);
    wstring src = f, dst = ThemesDir() + L"\\" + src.substr(src.find_last_of(L"\\/") + 1);
    if (_wcsicmp(src.c_str(), dst.c_str())) CopyFileW(src.c_str(), dst.c_str(), FALSE);
    ScanThemeFiles();
    ApplyThemeFile(dst);
    Toast(L"Theme imported", 3000);
}
// ---------------------------------------------------------------- keyboard shortcuts (Settings > Shortcuts)
struct KeyAct { const wchar_t* id; const wchar_t* name; WORD defKey; BYTE defMods; WORD key; BYTE mods; };   // mods: 1 Ctrl, 2 Shift, 4 Alt
static KeyAct g_keys[] = {
    {L"BigPicture", L"Big Picture on / off", VK_F11, 0},
    {L"Refresh", L"Refresh the library", VK_F5, 0},
    {L"Search", L"Search", 'F', 1},
    {L"Settings", L"Settings", VK_OEM_COMMA, 1},
    {L"Customize", L"Customize the selected game", VK_F2, 0},
    {L"Favorite", L"Favorite on / off", 'D', 1},
    {L"Hide", L"Hide / show the selected game", VK_DELETE, 0},
    {L"AddGame", L"Add game", 'N', 1},
    {L"Random", L"Random game", 'R', 1},
    {L"Undo", L"Undo", 'Z', 1},
    {L"Sidebar", L"Sidebar on / off", 'B', 1},
    {L"Bigger", L"Bigger covers", VK_OEM_PLUS, 1},
    {L"Smaller", L"Smaller covers", VK_OEM_MINUS, 1},
};
static const int KEY_COUNT = sizeof(g_keys) / sizeof(g_keys[0]);
static int g_keyCapture = -1;   // settings: waiting for a key for this action
static void LoadKeys() {
    for (auto& k : g_keys) {
        k.key = k.defKey; k.mods = k.defMods;
        wstring v = IniStr(L"Shortcuts", k.id);
        if (!v.empty()) { int a = 0, b = 0; if (swscanf(v.c_str(), L"%d,%d", &a, &b) >= 1) { k.key = (WORD)a; k.mods = (BYTE)b; } }
    }
}
static wstring KeyName(WORD vk, BYTE mods) {
    if (!vk) return L"-";
    wstring r;
    if (mods & 1) r += L"Ctrl+"; if (mods & 2) r += L"Shift+"; if (mods & 4) r += L"Alt+";
    switch (vk) {
    case VK_OEM_PLUS: return r + L"+"; case VK_OEM_MINUS: return r + L"-"; case VK_OEM_COMMA: return r + L","; case VK_OEM_PERIOD: return r + L".";
    case VK_DELETE: return r + L"Delete"; case VK_INSERT: return r + L"Insert"; case VK_HOME: return r + L"Home"; case VK_END: return r + L"End";
    case VK_PRIOR: return r + L"Page Up"; case VK_NEXT: return r + L"Page Down"; case VK_SPACE: return r + L"Space"; case VK_RETURN: return r + L"Enter";
    case VK_TAB: return r + L"Tab"; case VK_BACK: return r + L"Backspace";
    }
    if (vk >= VK_F1 && vk <= VK_F24) return r + L"F" + std::to_wstring(vk - VK_F1 + 1);
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t b[64] = L""; GetKeyNameTextW((LONG)(sc << 16), b, 64);
    return r + (b[0] ? b : L"?");
}
static wstring KeyHint(const wchar_t* id) {
    for (auto& k : g_keys) if (!wcscmp(k.id, id)) return k.key ? L"\t" + KeyName(k.key, k.mods) : L"";
    return L"";
}
static const wchar_t* KeyTip(const wchar_t* text, const wchar_t* id) {
    static wstring buf[4]; static int n = 0;
    wstring& b = buf[n++ % 4];
    wstring k = KeyHint(id);
    b = text; if (!k.empty()) b += L"  (" + k.substr(1) + L")";
    return b.c_str();
}
static void SetKey(int i, WORD vk, BYTE mods) {
    for (int j = 0; j < KEY_COUNT; j++) if (j != i && vk && g_keys[j].key == vk && g_keys[j].mods == mods) {   // a key does one thing
        g_keys[j].key = 0; WritePrivateProfileStringW(L"Shortcuts", g_keys[j].id, L"0,0", g_ini.c_str());
        Toast(KeyName(vk, mods) + L" was used for \"" + g_keys[j].name + L"\" - that one has no key now", 5000);
    }
    g_keys[i].key = vk; g_keys[i].mods = mods;
    bool def = vk == g_keys[i].defKey && mods == g_keys[i].defMods;
    WritePrivateProfileStringW(L"Shortcuts", g_keys[i].id, def ? nullptr : (std::to_wstring(vk) + L"," + std::to_wstring(mods)).c_str(), g_ini.c_str());
}
