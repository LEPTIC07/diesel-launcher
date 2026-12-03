// Diesel Launcher - actions, launching games, splash, plugins
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- actions
static void LayoutEdit();
// ---- back / forward history (title bar arrows, mouse buttons 4 / 5, Alt+Left / Alt+Right)
struct NavState { bool detail; int gi; int mode; wstring col; };
static vector<NavState> g_hist; static int g_histPos = -1; static bool g_navBusy = false;
static void NavRecord() {
    if (g_navBusy) return;
    NavState s{g_detail, g_detail ? g_sel : -1, (int)g_viewMode, g_viewCol};
    if (g_histPos >= 0 && g_histPos < (int)g_hist.size()) {
        auto& c = g_hist[g_histPos];
        if (c.detail == s.detail && c.gi == s.gi && c.mode == s.mode && c.col == s.col) return;
    }
    g_hist.resize(g_histPos + 1);
    g_hist.push_back(s);
    if (g_hist.size() > 60) g_hist.erase(g_hist.begin());
    g_histPos = (int)g_hist.size() - 1;
}
static bool NavCan(int d) { int p = g_histPos + d; return p >= 0 && p < (int)g_hist.size(); }
static void ShowGame(int gi); static void ShowLibrary();
static void NavGo(int d) {
    if (!NavCan(d)) return;
    g_histPos += d;
    NavState s = g_hist[g_histPos];
    g_navBusy = true;
    if (s.mode != (int)g_viewMode || s.col != g_viewCol) {
        g_viewMode = (decltype(g_viewMode))s.mode; g_viewCol = s.col; g_gridScroll = 0;
        g_selSet.clear(); g_selAnchor = -1;
        Refilter();
    }
    if (s.detail && s.gi >= 0 && s.gi < (int)g_games.size() && !g_games[s.gi].removed) ShowGame(s.gi);
    else ShowLibrary();
    g_navBusy = false;
}
static void ShowGame(int gi) { Snd(SND_CLICK); if (g_padActive) { g_hovT = H_PLAY; g_hovI = -1; g_hovSlot = 0; } if (gi != g_sel) { g_logoEdit = false; g_achOpen = false; } if (!g_detail || gi != g_sel) { g_pageAnimT = GetTickCount64(); Animate(); } g_sel = gi; g_detail = true; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); NavRecord(); }
static void ShowLibrary() { if (g_detail) { Snd(SND_BACK); g_pageAnimT = GetTickCount64(); Animate(); } g_detail = false; g_achOpen = false; g_logoEdit = false; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); NavRecord(); }

// ---- play sessions: a game counts as running while any process from its folder is alive
static volatile LONG g_sessions = 0;
static bool g_restoreAfter = true, g_closeAfterSessions = false;
struct Session { int gi; wstring dir; HANDLE proc; };

static bool AnyProcessIn(const wstring& dirLower) {
    if (dirLower.size() < 4) return false;   // never track a whole drive
    bool found = false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof(pe)};
    DWORD self = GetCurrentProcessId();
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
        if (pe.th32ProcessID == self || pe.th32ProcessID == 0) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t path[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) {
            wstring lp = Lower(wstring(path, n));
            if (lp.compare(0, dirLower.size(), dirLower) == 0) found = true;
        }
        CloseHandle(p);
    }
    CloseHandle(snap);
    return found;
}
static DWORD WINAPI Tracker(LPVOID param) {
    Session* s = (Session*)param;
    ULONGLONG start = GetTickCount64(), last = start;
    bool seen = false;
    if (s->proc) { WaitForSingleObject(s->proc, INFINITE); CloseHandle(s->proc); last = GetTickCount64(); seen = true; }
    int misses = 0;
    for (;;) {   // launcher stubs often start the real game exe and quit, so keep watching the folder
        if (AnyProcessIn(s->dir)) { last = GetTickCount64(); seen = true; misses = 0; }
        else if (seen) { if (++misses >= 2) break; }
        else if (GetTickCount64() - start > 120000) break;   // never started (e.g. Steam update dialog)
        Sleep(3000);
    }
    LONG secs = seen ? (LONG)((last - start) / 1000) : 0;
    PostMessageW(g_hwnd, WM_APP + 1, (WPARAM)s->gi, (LPARAM)secs);
    delete s;
    return 0;
}
static void LaunchExtrasAfter(int gi);
static void SessionEnded(int gi, long long secs) {
    Game& g = g_games[gi];
    LaunchExtrasAfter(gi);
    DiscordSet(-1);
    InterlockedExchange(&g.running, 0);
    LONG left = InterlockedDecrement(&g_sessions);
    if ((!g.steam || g.child) && secs > 0) {   // Steam tracks its own games; we read that on startup (profiles as own games: we count)
        g.playSec += secs;
        CustSet(g.key, L"Playtime", std::to_wstring(g.playSec));
    }
    if (g_sort == 2) Refilter();
    if (left == 0) {
        if (g_closeAfterSessions) { DestroyWindow(g_hwnd); return; }
        if (g_restoreAfter && (IsIconic(g_hwnd) || g_inTray)) FromTray();
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------- launch splash
// Full-screen banner + logo while a game starts; closes when the game's window comes to the front.
struct SplashState {
    HWND h = nullptr; int gi = -1; ULONGLONG start = 0; int alpha = 0; bool closing = false, sawRunning = false;
    HDC bgDC = nullptr; HBITMAP bgBmp = nullptr; HGDIOBJ bgOld = nullptr; int w = 0, hgt = 0; wstring dirLower;
};
static SplashState g_spl;
static void SplashClose() { if (g_spl.h) g_spl.closing = true; }
static void SplashDestroy() {
    if (g_spl.h) { KillTimer(g_spl.h, 1); DestroyWindow(g_spl.h); }
    if (g_spl.bgDC) { SelectObject(g_spl.bgDC, g_spl.bgOld); DeleteObject(g_spl.bgBmp); DeleteDC(g_spl.bgDC); }
    g_spl = SplashState();
}
static void SplashBuild(Game& gm) {
    int w = g_spl.w, h = g_spl.hgt;
    HDC sdc = GetDC(nullptr);
    g_spl.bgDC = CreateCompatibleDC(sdc);
    g_spl.bgBmp = CreateCompatibleBitmap(sdc, w, h);
    ReleaseDC(nullptr, sdc);
    g_spl.bgOld = SelectObject(g_spl.bgDC, g_spl.bgBmp);
    Graphics g(g_spl.bgDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.Clear(C(COL_PAGE));
    bool blur = false;
    Image* im = LoadImg(gm.hero);
    if (!im) { im = LoadImg(gm.header); blur = true; }
    if (!im) { im = LoadImg(gm.cover); blur = true; }
    if (im) {
        if (!blur) DrawFill(g, im, RectF(0, 0, (REAL)w, (REAL)h), 0.35f);
        else {   // small pictures: use them as a soft blurred backdrop
            Bitmap small(48, 27, PixelFormat32bppPARGB);
            { Graphics gs(&small); gs.SetInterpolationMode(InterpolationModeHighQualityBicubic); DrawFill(gs, im, RectF(0, 0, 48, 27)); }
            g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
            ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);
            g.DrawImage(&small, Rect(0, 0, w, h), 0, 0, 48, 27, UnitPixel, &ia);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        }
        delete im;
    }
    SolidBrush veil(C(0x000000, blur ? 110 : 60));
    g.FillRectangle(&veil, 0, 0, w, h);
    LinearGradientBrush fade(PointF(0, h * 0.35f), PointF(0, (REAL)h + 1), C(COL_PAGE, 0), C(COL_PAGE, 240)); fade.SetWrapMode(WrapModeTileFlipXY);
    g.FillRectangle(&fade, RectF(0, h * 0.35f, (REAL)w, h * 0.65f + 1));
    // logo, or the name in big letters
    RectF box(w * 0.29f, h * 0.22f, w * 0.42f, h * 0.30f);
    if (Image* lg = LoadImg(gm.logo)) {
        RectF d = Fit(lg, box);
        SolidBrush glow(C(0x000000, 0));
        g.DrawImage(lg, d);
        delete lg;
    } else {
        FontFamily ff(L"Segoe UI");
        Font big(&ff, (REAL)std::max(S(36), w / 26), FontStyleBold, UnitPixel);
        RectF sh = box; sh.Offset((REAL)S(3), (REAL)S(3));
        DrawText(g, gm.name, &big, C(0x000000, 150), sh, StringAlignmentCenter, StringAlignmentCenter, true);
        DrawText(g, gm.name, &big, C(0xffffff), box, StringAlignmentCenter, StringAlignmentCenter, true);
    }
    FontFamily ff(L"Segoe UI");
    Font lab(&ff, (REAL)S(15), FontStyleBold, UnitPixel);
    DrawText(g, L"STARTING", &lab, C(COL_ACCENT), RectF(0, h * 0.62f, (REAL)w, (REAL)S(24)), StringAlignmentCenter);
    DrawText(g, gm.name, fItem, C(COL_TEXT), RectF(0, h * 0.62f + S(26), (REAL)w, (REAL)S(24)), StringAlignmentCenter);
    DrawText(g, L"Esc or click to hide", fInfo, C(0xffffff, 110), RectF(0, h - S(48), (REAL)w, (REAL)S(24)), StringAlignmentCenter);
}
static void SplashPaint(HDC hdc) {
    int w = g_spl.w, h = g_spl.hgt;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, g_spl.bgDC, 0, 0, SRCCOPY);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        REAL tw = (REAL)S(300), tx = (w - tw) / 2, ty = h * 0.62f + S(62);
        SolidBrush track(C(0xffffff, 40));
        FillRound(g, &track, RectF(tx, ty, tw, (REAL)S(4)), (REAL)S(2));
        double t = (GetTickCount64() - g_spl.start) / 1000.0;
        double p = fmod(t / 1.3, 1.0);
        double seg = 0.32, a = (p * (1 + seg)) - seg, b2 = a + seg;   // sliding segment
        a = std::max(0.0, a); b2 = std::min(1.0, b2);
        if (b2 > a) { SolidBrush bar(C(COL_ACCENT)); FillRound(g, &bar, RectF(tx + tw * (REAL)a, ty, tw * (REAL)(b2 - a), (REAL)S(4)), (REAL)S(2)); }
        {   // the emblem's pistons spin up while the game starts
            double T = 1.5, ang = t < T ? 120 * t + 200 * t * t : 120 * T + 200 * T * T + 720 * (t - T);
            REAL es = (REAL)S(64); DrawEmblemSpin(g, (w - es) / 2, h * 0.62f - S(86), es, (REAL)fmod(ang, 360.0));
        }
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
}
static void FromTray();
static bool ProcessInDir(DWORD pid, const wstring& dirLower) {
    if (dirLower.size() < 4) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    wchar_t path[MAX_PATH * 2]; DWORD n = MAX_PATH * 2; bool in = false;
    if (QueryFullProcessImageNameW(p, 0, path, &n)) in = Lower(wstring(path, n)).compare(0, dirLower.size(), dirLower) == 0;
    CloseHandle(p);
    return in;
}
static LRESULT CALLBACK SplashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); if (g_spl.bgDC) SplashPaint(dc); EndPaint(h, &ps); return 0; }
    case WM_TIMER: {
        ULONGLONG t = GetTickCount64() - g_spl.start;
        if (!g_spl.closing) {
            g_spl.alpha = std::min(255, g_spl.alpha + 32);
            HWND fg = GetForegroundWindow();
            DWORD pid = 0;
            if (fg && fg != h && fg != g_hwnd && GetWindowThreadProcessId(fg, &pid) && ProcessInDir(pid, g_spl.dirLower)) SplashClose();   // the game is in front
            if (g_spl.gi >= 0) {
                if (g_games[g_spl.gi].running) g_spl.sawRunning = true;
                else if (g_spl.sawRunning) SplashClose();   // game already ended
            }
            if (t > 45000) SplashClose();
        } else {
            g_spl.alpha -= 40;
            if (g_spl.alpha <= 0) { SplashDestroy(); return 0; }
        }
        SetLayeredWindowAttributes(h, 0, (BYTE)std::max(0, g_spl.alpha), LWA_ALPHA);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN: if (wp == VK_ESCAPE || wp == VK_RETURN || wp == VK_SPACE) SplashClose(); return 0;
    case WM_LBUTTONUP: case WM_RBUTTONUP: SplashClose(); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void ShowSplash(int gi) {
    if (!g_splashOn) return;
    SplashDestroy();
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc{}; wc.lpfnWndProc = SplashProc; wc.hInstance = hi;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"DieselSplash";
        RegisterClassW(&wc); reg = true;
    }
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    RECT r = mi.rcMonitor;
    Game& gm = g_games[gi];
    g_spl.gi = gi; g_spl.w = r.right - r.left; g_spl.hgt = r.bottom - r.top;
    g_spl.start = GetTickCount64();
    g_spl.dirLower = Lower(gm.dir) + L"\\";
    SplashBuild(gm);
    // not topmost: Steam's own dialogs (updates, cloud sync) can still come in front of it
    g_spl.h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, L"DieselSplash", L"", WS_POPUP,
                              r.left, r.top, g_spl.w, g_spl.hgt, nullptr, nullptr, hi, nullptr);
    SetLayeredWindowAttributes(g_spl.h, 0, 0, LWA_ALPHA);
    ShowWindow(g_spl.h, SW_SHOW);
    SetForegroundWindow(g_spl.h);
    SetTimer(g_spl.h, 1, 33, nullptr);
}

static void Toast(const wstring& t, int ms = 5000);
// ---- closing a running game by hand: ask its windows to close, offer to force it after a few seconds
static vector<DWORD> GamePids(const wstring& dirLower) {
    vector<DWORD> pids;
    if (dirLower.size() < 4) return pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{sizeof(pe)};
    DWORD self = GetCurrentProcessId();
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (pe.th32ProcessID != self && pe.th32ProcessID != 0 && ProcessInDir(pe.th32ProcessID, dirLower)) pids.push_back(pe.th32ProcessID);
    CloseHandle(snap);
    return pids;
}
static int g_closingGi = -1; static ULONGLONG g_closingStart = 0;
static BOOL CALLBACK CloseWindowsOf(HWND w, LPARAM lp) {
    auto* pids = (vector<DWORD>*)lp;
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (IsWindowVisible(w) && std::find(pids->begin(), pids->end(), pid) != pids->end()) PostMessageW(w, WM_CLOSE, 0, 0);
    return TRUE;
}
static void CloseGame(int gi) {
    if (gi < 0) return;
    Game& g = g_games[gi];
    wstring dir = Lower(g.dir) + L"\\";
    vector<DWORD> pids = GamePids(dir);
    if (pids.empty()) { Toast(g.name + L" is not running anymore"); InterlockedExchange(&g.running, 0); InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (!DarkConfirm((L"Close " + g.name + L"?\nUnsaved progress may be lost."), L"Yes", L"CloseGame")) return;
    EnumWindows(CloseWindowsOf, (LPARAM)&pids);   // polite first, like clicking the window's X
    g_closingGi = gi; g_closingStart = GetTickCount64();
    SetTimer(g_hwnd, 5, 500, nullptr);
    Toast(L"Closing " + g.name + L"...", 8000);
}
static void CloseGameTick() {
    if (g_closingGi < 0) { KillTimer(g_hwnd, 5); return; }
    Game& g = g_games[g_closingGi];
    vector<DWORD> pids = GamePids(Lower(g.dir) + L"\\");
    if (pids.empty()) { KillTimer(g_hwnd, 5); Toast(g.name + L" was closed"); g_closingGi = -1; return; }
    if (GetTickCount64() - g_closingStart < 6000) return;
    KillTimer(g_hwnd, 5);
    int gi = g_closingGi; g_closingGi = -1;
    if (!DarkConfirm((g_games[gi].name + L" is not closing.\nForce it to close?"), L"Yes")) return;
    int failed = 0;
    for (DWORD pid : GamePids(Lower(g_games[gi].dir) + L"\\")) {
        HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (!p || !TerminateProcess(p, 1)) failed++;
        if (p) CloseHandle(p);
    }
    Toast(failed ? L"Could not close every process (the game may run as administrator)" : g_games[gi].name + L" was closed", 7000);
}

// ---- per-game launch extras (custom.ini): run before / after, apps to close while playing
static std::map<int, vector<wstring>> g_reopen;   // game -> exe paths closed for it, started again afterwards
static void RunCmd(const wstring& cmd, DWORD waitMs) {
    if (cmd.empty()) return;
    wstring line = L"cmd.exe /c " + cmd;
    STARTUPINFOW si{sizeof(si)}; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &line[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        if (waitMs) WaitForSingleObject(pi.hProcess, waitMs);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    } else Toast(L"Could not run: " + cmd, 5000);
}
// ---------------------------------------------------------------- plugins
// A plugin is an .ini file in the "plugins" folder (or plugins\<name>\plugin.ini, next to its scripts).
// It adds actions to the game menu, or runs them before / after a game. See plugins\README.txt.
static wstring BaseName(const wstring& p);
struct PlugAction { wstring name, when, run, args, games; bool wait = false, hidden = false; };
struct Plugin { wstring id, name, desc, author, version, file, folder; bool on = true; vector<PlugAction> acts; };
static vector<Plugin> g_plugins;
static wstring PluginsDir() { return g_dir + L"\\plugins"; }
static wstring PlugIni(const wstring& f, const wchar_t* sec, const wchar_t* k) {   // value without a trailing "  ; comment"
    wchar_t b[2048]; GetPrivateProfileStringW(sec, k, L"", b, 2048, f.c_str());
    wstring v = b;
    for (size_t i = 1; i < v.size(); i++) if (v[i] == L';' && iswspace(v[i - 1])) { v.resize(i); break; }
    while (!v.empty() && iswspace(v.back())) v.pop_back();
    return v;
}
static bool PluginOff(const wstring& id) { wstring l = L";" + Lower(IniStr(L"Launcher", L"PluginsOff")) + L";"; return l.find(L";" + Lower(id) + L";") != wstring::npos; }
static void SetPluginOff(const wstring& id, bool off) {
    wstring l = IniStr(L"Launcher", L"PluginsOff"), out;
    for (size_t a = 0; a <= l.size();) { size_t b = l.find(L';', a); if (b == wstring::npos) b = l.size(); wstring x = l.substr(a, b - a); if (!x.empty() && _wcsicmp(x.c_str(), id.c_str())) out += (out.empty() ? L"" : L";") + x; a = b + 1; }
    if (off) out += (out.empty() ? L"" : L";") + id;
    SaveStr(L"PluginsOff", out);
}
static void LoadPlugin(const wstring& file, const wstring& id) {
    Plugin pl; pl.file = file; pl.id = id; pl.folder = file.substr(0, file.find_last_of(L"\\"));
    pl.name = PlugIni(file, L"Plugin", L"Name"); if (pl.name.empty()) pl.name = id;
    pl.desc = PlugIni(file, L"Plugin", L"Description"); pl.author = PlugIni(file, L"Plugin", L"Author"); pl.version = PlugIni(file, L"Plugin", L"Version");
    for (int i = 1; i <= 20; i++) {
        wstring sec = L"Action" + std::to_wstring(i);
        PlugAction a; a.run = PlugIni(file, sec.c_str(), L"Run");
        if (a.run.empty()) continue;
        a.name = PlugIni(file, sec.c_str(), L"Name"); if (a.name.empty()) a.name = BaseName(a.run);
        a.when = Lower(PlugIni(file, sec.c_str(), L"When")); if (a.when != L"before" && a.when != L"after") a.when = L"menu";
        a.args = PlugIni(file, sec.c_str(), L"Args"); a.games = PlugIni(file, sec.c_str(), L"Games");
        a.wait = PlugIni(file, sec.c_str(), L"Wait") == L"1"; a.hidden = PlugIni(file, sec.c_str(), L"Hidden") == L"1";
        pl.acts.push_back(a);
    }
    pl.on = !PluginOff(id);
    g_plugins.push_back(pl);
}
static void LoadPlugins() {
    g_plugins.clear();
    wstring dir = PluginsDir();
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { wstring f = dir + L"\\" + n + L"\\plugin.ini"; if (Exists(f)) LoadPlugin(f, n); }
        else if (n.size() > 4 && !_wcsicmp(n.c_str() + n.size() - 4, L".ini")) LoadPlugin(dir + L"\\" + n, n.substr(0, n.size() - 4));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_plugins.begin(), g_plugins.end(), [](const Plugin& a, const Plugin& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    Log(L"Plugins: " + std::to_wstring(g_plugins.size()) + L" loaded");
}
static bool PlugMatches(const PlugAction& a, const Game& g) {
    wstring list = Lower(a.games);
    if (list.empty() || list == L"*") return true;
    wstring store = g.steam ? L"steam" : g.epic ? L"epic" : Lower(CustStr(g.key, L"Source"));
    for (size_t p = 0; p <= list.size();) {
        size_t e = list.find_first_of(L";,", p); if (e == wstring::npos) e = list.size();
        wstring t = list.substr(p, e - p); p = e + 1;
        while (!t.empty() && iswspace(t.back())) t.pop_back(); while (!t.empty() && iswspace(t[0])) t.erase(0, 1);
        if (t.empty()) continue;
        if (t == L"*") return true;
        if (t == L"steam" || t == L"epic" || t == L"gog" || t == L"ea" || t == L"ubisoft") { if (store == t) return true; continue; }
        if (t == L"nonsteam") { if (!g.steam) return true; continue; }
        if (t.rfind(L"key:", 0) == 0) { if (Lower(g.key) == t.substr(4)) return true; continue; }
        if (std::all_of(t.begin(), t.end(), iswdigit)) { if (g.appid == t) return true; continue; }
        if (PathMatchSpecW(Lower(g.name).c_str(), t.c_str()) || PathMatchSpecW(Lower(g.origName).c_str(), t.c_str())) return true;
    }
    return false;
}
static wstring PlugExpand(wstring s, const Game& g, const Plugin& pl, const wstring& profile) {
    const std::pair<const wchar_t*, wstring> vars[] = {{L"{name}", g.name}, {L"{dir}", g.dir}, {L"{exe}", g.exe}, {L"{appid}", g.appid}, {L"{key}", g.key},
        {L"{store}", g.steam ? L"steam" : g.epic ? L"epic" : CustStr(g.key, L"Source")}, {L"{profile}", profile}, {L"{launcher}", g_dir}, {L"{plugin}", pl.folder}};
    for (auto& v : vars) for (size_t p = 0; (p = s.find(v.first, p)) != wstring::npos; p += v.second.size()) s.replace(p, wcslen(v.first), v.second);
    return s;
}
static void PlugRun(const Plugin& pl, const PlugAction& a, const Game& g, const wstring& profile, DWORD waitMs) {
    wstring run = PlugExpand(a.run, g, pl, profile), args = PlugExpand(a.args, g, pl, profile);
    if (run.find(L':') == wstring::npos && run.rfind(L"\\\\", 0) != 0) run = pl.folder + L"\\" + run;   // relative to the plugin
    wstring ext = Lower(run.size() > 4 ? run.substr(run.size() - 4) : L"");
    wstring file = run, par = args;
    if (ext == L".ps1") { file = L"powershell.exe"; par = L"-NoProfile -ExecutionPolicy Bypass -File \"" + run + L"\" " + args; }
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI; sei.hwnd = g_hwnd; sei.lpVerb = L"open"; sei.lpFile = file.c_str();
    sei.lpParameters = par.empty() ? nullptr : par.c_str(); sei.lpDirectory = pl.folder.c_str(); sei.nShow = a.hidden ? SW_HIDE : SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) { Log(L"Plugin " + pl.name + L": could not run " + run); Toast(L"Plugin \"" + pl.name + L"\": could not run " + BaseName(run), 6000); return; }
    Log(L"Plugin " + pl.name + L": " + a.name + L" (" + g.name + L")");
    if (sei.hProcess) { if (waitMs) WaitForSingleObject(sei.hProcess, waitMs); CloseHandle(sei.hProcess); }
}
static void PlugHooks(int gi, const wchar_t* when, const wstring& profile) {   // "before" / "after" actions of all switched-on plugins
    const Game& g = g_games[gi];
    for (auto& pl : g_plugins) if (pl.on) for (auto& a : pl.acts)
        if (a.when == when && PlugMatches(a, g)) { if (a.wait && !wcscmp(when, L"before")) SetCursor(LoadCursor(nullptr, IDC_WAIT)); PlugRun(pl, a, g, profile, a.wait && !wcscmp(when, L"before") ? 60000 : 0); }
}
static void PluginsReadme() {
    wstring dir = PluginsDir(); CreateDirectoryW(dir.c_str(), nullptr);
    wstring f = dir + L"\\README.txt";
    if (Exists(f)) return;
    std::string t =
        "Diesel Launcher plugins\r\n=======================\r\n\r\n"
        "A plugin is a small .ini file in this folder - or a folder with a plugin.ini inside, next to its scripts.\r\n"
        "It can add actions to a game's menu (right-click > Plugins) and run things before or after a game starts.\r\n"
        "Switch plugins on or off in Settings > Plugins. After editing a file, press \"Reload plugins\" there.\r\n\r\n"
        "[Plugin]\r\nName=Save backup\r\nDescription=Copies the save folder before each start\r\nAuthor=you\r\nVersion=1.0\r\n\r\n"
        "[Action1]                     ; up to Action20\r\nName=Back up saves now\r\n"
        "When=menu                     ; menu (game menu > Plugins), before (game start), after (game closed)\r\n"
        "Run=backup.bat                ; .exe .bat .cmd .ps1 .lnk - relative to the plugin's folder, or a full path\r\n"
        "Args=\"{dir}\" \"{name}\"\r\n"
        "Games=*                       ; * = all, or a list: steam; epic; gog; ea; ubisoft; nonsteam; 489830 (Steam app id); Skyrim* (name); key:steam_489830\r\n"
        "Wait=1                        ; before: wait until it has finished (at most 60 s) before the game starts\r\n"
        "Hidden=1                      ; no window\r\n\r\n"
        "Placeholders in Run and Args: {name} {dir} {exe} {appid} {key} {store} {profile} (launch profile name) {launcher} {plugin} (the plugin's folder)\r\n";
    AppendFile(f, t);
}
static BOOL CALLBACK CloseWndProc(HWND h, LPARAM pid) {
    DWORD p = 0; GetWindowThreadProcessId(h, &p);
    if (p == (DWORD)pid) PostMessageW(h, WM_CLOSE, 0, 0);
    return TRUE;
}
static void CloseAppsFor(int gi, const wstring& list) {
    vector<wstring> names;
    for (size_t a = 0; a <= list.size();) {
        size_t b = list.find_first_of(L",;", a); if (b == wstring::npos) b = list.size();
        wstring n = list.substr(a, b - a);
        while (!n.empty() && iswspace(n.back())) n.pop_back();
        while (!n.empty() && iswspace(n[0])) n.erase(0, 1);
        if (!n.empty()) { if (Lower(n).find(L".exe") == wstring::npos) n += L".exe"; names.push_back(Lower(n)); }
        a = b + 1;
    }
    if (names.empty()) return;
    vector<HANDLE> procs; vector<wstring> paths;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    if (snap != INVALID_HANDLE_VALUE && Process32FirstW(snap, &pe)) do {
        if (std::find(names.begin(), names.end(), Lower(pe.szExeFile)) == names.end()) continue;
        HANDLE ph = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!ph) continue;
        wchar_t p[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(ph, 0, p, &n)) {
            wstring s = p;
            if (std::find(paths.begin(), paths.end(), s) == paths.end()) paths.push_back(s);
        }
        EnumWindows(CloseWndProc, (LPARAM)pe.th32ProcessID);
        procs.push_back(ph);
    } while (Process32NextW(snap, &pe));
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    if (!procs.empty()) {
        WaitForMultipleObjects((DWORD)std::min<size_t>(procs.size(), MAXIMUM_WAIT_OBJECTS), procs.data(), TRUE, 1500);
        for (HANDLE ph : procs) { if (WaitForSingleObject(ph, 0) == WAIT_TIMEOUT) TerminateProcess(ph, 0); CloseHandle(ph); }   // tray apps ignore WM_CLOSE
    }
    if (!paths.empty()) g_reopen[gi] = paths;
}
// before the game starts
static std::map<int, wstring> g_afterCmd;   // game -> command to run when it closes
static std::map<int, wstring> g_lastProfName;   // profile a running game was started with (for plugins)
static void LaunchExtrasBefore(int gi, const LProfile* pr) {
    const Game& g = g_games[gi];
    wstring close = OwnerStr(g, L"CloseApps"), before = pr && !pr->before.empty() ? pr->before : OwnerStr(g, L"RunBefore");
    g_afterCmd[gi] = pr && !pr->after.empty() ? pr->after : OwnerStr(g, L"RunAfter");
    if (!close.empty()) CloseAppsFor(gi, close);
    if (!before.empty()) { SetCursor(LoadCursor(nullptr, IDC_WAIT)); RunCmd(before, 15000); }
    g_lastProfName[gi] = pr ? pr->name : L"";
    PlugHooks(gi, L"before", g_lastProfName[gi]);
}
// after the game has closed
static void LaunchExtrasAfter(int gi) {
    if (gi < 0 || gi >= (int)g_games.size()) return;
    { auto ac = g_afterCmd.find(gi); RunCmd(ac != g_afterCmd.end() ? ac->second : OwnerStr(g_games[gi], L"RunAfter"), 0); if (ac != g_afterCmd.end()) g_afterCmd.erase(ac); }
    PlugHooks(gi, L"after", g_lastProfName[gi]);
    auto it = g_reopen.find(gi);
    if (it != g_reopen.end()) {
        for (auto& p : it->second) {
            wstring d = p.substr(0, p.find_last_of(L"\\/"));
            ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, d.c_str(), SW_SHOWMINNOACTIVE);
        }
        g_reopen.erase(it);
    }
}
// ---- Discord status ("Playing <game> via Diesel Launcher"), through Discord's local IPC pipe
static bool g_discordOn = false;
static HANDLE g_dcPipe = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_dcCs; static bool g_dcInit = false;
static std::string JEsc(const wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(n > 0 ? n - 1 : 0, '\0'); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &u[0], n, nullptr, nullptr);
    std::string o;
    for (char c : u) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if ((unsigned char)c < 32) o += ' '; else o += c; }
    return o;
}
static bool DcFrame(int op, const std::string& js) {
    if (g_dcPipe == INVALID_HANDLE_VALUE) return false;
    std::string b(8, '\0'); int len = (int)js.size();
    memcpy(&b[0], &op, 4); memcpy(&b[4], &len, 4); b += js;
    DWORD w = 0;
    if (!WriteFile(g_dcPipe, b.data(), (DWORD)b.size(), &w, nullptr)) { CloseHandle(g_dcPipe); g_dcPipe = INVALID_HANDLE_VALUE; return false; }
    char hdr[8]; DWORD r = 0;   // read (and ignore) Discord's answer
    if (ReadFile(g_dcPipe, hdr, 8, &r, nullptr) && r == 8) { int l = 0; memcpy(&l, hdr + 4, 4); if (l > 0 && l < 65536) { std::string body(l, '\0'); ReadFile(g_dcPipe, &body[0], l, &r, nullptr); } }
    return true;
}
static bool DcConnect(const wstring& appId) {
    if (g_dcPipe != INVALID_HANDLE_VALUE) return true;
    for (int i = 0; i < 10 && g_dcPipe == INVALID_HANDLE_VALUE; i++)
        g_dcPipe = CreateFileW((L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i)).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (g_dcPipe == INVALID_HANDLE_VALUE) return false;
    return DcFrame(0, "{\"v\":1,\"client_id\":\"" + JEsc(appId) + "\"}");
}
struct DcJob { wstring app, name, image; long long start; bool clear; };
static DWORD WINAPI DcWork(LPVOID p) {
    DcJob* j = (DcJob*)p;
    EnterCriticalSection(&g_dcCs);
    if (DcConnect(j->app)) {
        std::string act = j->clear ? "null" :
            "{\"details\":\"" + JEsc(j->name) + "\",\"state\":\"via Diesel Launcher\",\"timestamps\":{\"start\":" + std::to_string(j->start) + "}" +
            (j->image.empty() ? std::string() : ",\"assets\":{\"large_image\":\"" + JEsc(j->image) + "\",\"large_text\":\"" + JEsc(j->name) + "\"}") + "}";
        static int nonce = 0;
        DcFrame(1, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) + ",\"activity\":" + act + "},\"nonce\":\"" + std::to_string(++nonce) + "\"}");
    }
    LeaveCriticalSection(&g_dcCs);
    delete j;
    return 0;
}
static void DiscordSet(int gi) {   // gi < 0: clear
    if (!g_discordOn) return;
    wstring app = IniStr(L"Launcher", L"DiscordAppId");
    if (app.empty()) return;
    if (!g_dcInit) { InitializeCriticalSection(&g_dcCs); g_dcInit = true; }
    DcJob* j = new DcJob{app, L"", L"", (long long)time(nullptr), gi < 0};
    if (gi >= 0) {
        const Game& g = g_games[gi];
        j->name = g.name;
        if (g.steam) j->image = L"https://cdn.cloudflare.steamstatic.com/steam/apps/" + g.appid + L"/library_600x900.jpg";
    }
    HANDLE t = CreateThread(nullptr, 0, DcWork, j, 0, nullptr);
    if (t) CloseHandle(t); else delete j;
}
static void Rumble(int ms) {   // short controller buzz
    if (!g_xset || g_padIdx < 0) return;
    XVib v{26000, 30000}; g_xset((DWORD)g_padIdx, &v);
    SetTimer(g_hwnd, 9, ms, nullptr);
}
static void Launch(int gi) {
    Game& g = g_games[gi];
    if (g.steam && g.dl && !(g.dl == 3 && g.installed)) {   // downloading / paused / verifying: show Steam's downloads page
        Snd(SND_CLICK);
        ShellExecuteW(g_hwnd, L"open", L"steam://open/downloads", nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (g.steam && g.dl == 3 && g.installed) {   // update pending: Steam's downloads page, where it can be started right away
        Snd(SND_CLICK);
        ShellExecuteW(g_hwnd, L"open", L"steam://open/downloads", nullptr, nullptr, SW_SHOWNORMAL);
        Toast(L"Update pending - start it in Steam's downloads", 4000);
        return;
    }
    if (g.steam && !g.installed) {   // Steam's install dialog
        Snd(SND_CLICK);
        wstring url = L"steam://install/" + g.appid;
        ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    BOOL ok;
    HANDLE proc = nullptr;
    vector<LProfile> profs = LoadProfiles(g.child ? g.parentKey : g.key);
    const LProfile* pr = nullptr;
    if (g.child) {   // a profile shown as its own game always starts with that profile
        for (auto& x : profs) if (x.id == g.profId) pr = &x;
        if (!pr) { Toast(L"The launch profile behind this entry no longer exists.", 6000); return; }
        wstring own = CustStr(g.key, L"LaunchArgs");   // this entry's own extra options go after the profile's
        if (!own.empty()) { static LProfile prc; prc = *pr; prc.args += (prc.args.empty() ? L"" : L" ") + own; pr = &prc; }
    } else { int apn = ActiveProfile(g.key, (int)profs.size()); pr = apn ? &profs[apn - 1] : nullptr; }
    if (pr && !pr->exe.empty() && !Exists(pr->exe)) { Toast(L"Program of the profile not found: " + pr->exe, 8000); return; }
    if (!g.running) LaunchExtrasBefore(gi, pr);
    if (pr && !pr->exe.empty()) {   // a profile with its own program (mod loader, launcher...)
        wstring pd = !pr->dir.empty() ? pr->dir : pr->exe.substr(0, pr->exe.find_last_of(L"\\/"));
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS; sei.hwnd = g_hwnd; sei.lpVerb = L"open"; sei.lpFile = pr->exe.c_str();
        sei.lpParameters = pr->args.empty() ? nullptr : pr->args.c_str(); sei.lpDirectory = pd.c_str(); sei.nShow = SW_SHOWNORMAL;
        ok = ShellExecuteExW(&sei); proc = sei.hProcess;
    } else if (g.epic) {   // through the Epic Games launcher
        wstring url = L"com.epicgames.launcher://apps/" + g.epicNs + L"%3A" + g.epicId + L"%3A" + g.appid + L"?action=launch&silent=true";
        ok = (INT_PTR)ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
    } else if (g.steam) {
        wstring extra = pr ? pr->args : CustStr(g.key, L"LaunchArgs");
        if (!extra.empty() && Exists(g_steam + L"\\steam.exe")) {   // extra options: steam.exe -applaunch <id> <options>
            wstring par = L"-applaunch " + g.appid + L" " + extra;
            ok = (INT_PTR)ShellExecuteW(g_hwnd, L"open", (g_steam + L"\\steam.exe").c_str(), par.c_str(), g_steam.c_str(), SW_SHOWNORMAL) > 32;
        } else {
            wstring url = L"steam://rungameid/" + g.appid;
            ok = (INT_PTR)ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
        }
    } else {
        if (!Exists(g.exe)) {
            Toast((L"Exe not found:\n" + g.exe + L"\n\nCheck the entry in library.ini"), 8000);
            return;
        }
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = g_hwnd; sei.lpVerb = L"open"; sei.lpFile = g.exe.c_str();
        sei.lpParameters = (pr && !pr->args.empty()) ? pr->args.c_str() : (g.args.empty() ? nullptr : g.args.c_str());
        sei.lpDirectory = pr && !pr->dir.empty() ? pr->dir.c_str() : g.workDir.empty() ? g.dir.c_str() : g.workDir.c_str();   // run from the game's own folder
        sei.nShow = SW_SHOWNORMAL;
        ok = ShellExecuteExW(&sei);
        proc = sei.hProcess;
    }
    if (!ok) { Log(L"Start failed: " + g.name + L" (error " + std::to_wstring(GetLastError()) + L")"); Toast((L"Could not start " + g.name), 8000); return; }
    Log(L"Started: " + g.name + (pr ? L" [profile " + pr->name + L"]" : L"") + (g.steam ? L" (Steam " + g.appid + L")" : g.epic ? L" (Epic)" : L" (" + g.exe + L")"));
    Snd(SND_LAUNCH);
    if (g_padActive) Rumble(180);
    DiscordSet(gi);

    g.lastPlayed = (long long)time(nullptr);
    CustSet(g.key, L"LastPlayed", std::to_wstring(g.lastPlayed));
    if (InterlockedExchange(&g.running, 1) == 0 && Exists(g.dir)) {
        InterlockedIncrement(&g_sessions);
        Session* s = new Session{gi, Lower(g.dir) + L"\\", proc};
        HANDLE t = CreateThread(nullptr, 0, Tracker, s, 0, nullptr);
        if (t) CloseHandle(t); else { delete s; InterlockedDecrement(&g_sessions); InterlockedExchange(&g.running, 0); }
    } else if (proc) CloseHandle(proc);
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);

    if (g_onLaunch == 2) {   // "close": hide now, quit once the game has ended (so play time still gets saved)
        if (g_sessions > 0) { g_closeAfterSessions = true; ShowWindow(g_hwnd, SW_HIDE); }
        else PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    } else if (g_onLaunch == 1) ShowWindow(g_hwnd, SW_MINIMIZE);
    ShowSplash(gi);   // after minimizing, so nothing else gets pulled in front of it
}

static Hit* HitAt(int x, int y) {
    POINT p{x, y};
    for (int i = (int)g_hits.size() - 1; i >= 0; i--) if (PtInRect(&g_hits[i].r, p)) return &g_hits[i];
    return nullptr;
}
