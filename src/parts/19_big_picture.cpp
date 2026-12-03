// Diesel Launcher - Big Picture mode
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- Big Picture mode
// Full-screen, controller-first view.
//  Home: the focused game's banner, logo and Play button, one row "Continue playing" (BigPictureCount games)
//        and a "Library" tile at the end.
//  Library: console-style grid of all games with filter tabs (LB / RB) and sorting (View button).
static int g_bpScreen = 0;                     // 0 home, 1 library
static vector<int> g_bpHome; static int g_bpHomeSel = 0; static float g_bpHomeScroll = 0, g_bpHomeScrollTgt = 0;
struct BpTab { wstring label; int kind; wstring col; };   // kind: 0 all 1 installed 2 favorites 3 steam 4 epic 5 non-steam 6 collection
static vector<BpTab> g_bpTabs; static int g_bpTab = 0, g_bpSort = 0;
static vector<int> g_bpLib; static int g_bpLibSel = 0, g_bpCols = 6; static float g_bpLibY = 0, g_bpLibYTgt = 0;
static ULONGLONG g_bpLastStep = 0, g_bpFocusT = 0, g_bpEnterT = 0, g_bpScreenT = 0;
static WINDOWPLACEMENT g_bpPlace{sizeof(WINDOWPLACEMENT)};
static int g_bpTileW0 = 0, g_bpTileH0 = 0;
static Bitmap *g_bpBg = nullptr, *g_bpBgOld = nullptr; static int g_bpBgFor = -2; static ULONGLONG g_bpBgT = 0;
static HBITMAP g_bpBgH = nullptr, g_bpBgOldH = nullptr;   // the same pictures as GDI bitmaps: copied / faded by Windows (fast)
static void BpBgFree(Bitmap*& b, HBITMAP& h) { delete b; b = nullptr; if (h) DeleteObject(h); h = nullptr; }
struct BpArt { Bitmap* hero = nullptr; Bitmap* logo = nullptr; Bitmap* big = nullptr; bool done = false; };
static std::unordered_map<int, BpArt> g_bpArt;   // banner, logo and sharp big cover per game (home games kept, others few)
static vector<int> g_bpArtOrder;
static Font *fBpName = nullptr, *fBpRow = nullptr, *fBpMeta = nullptr, *fBpBtn = nullptr, *fBpClock = nullptr, *fBpHint = nullptr;
static REAL g_bpU = 1;                         // 1 unit = 1 px at 1080p
static int g_bpHovIdx = -1; static HitType g_bpHovT = H_NONE;
static size_t g_bpBuiltN = 0;
static int g_bpCount = 10;                     // games in Continue playing
static REAL BU(double v) { return (REAL)(v * g_bpU); }
static const wchar_t* BP_SORTS[3] = {L"Name", L"Last played", L"Play time"};
static int BpFocused() {
    if (g_bpScreen == 1) return g_bpLib.empty() ? -1 : g_bpLib[std::max(0, std::min((int)g_bpLib.size() - 1, g_bpLibSel))];
    return g_bpHomeSel >= 0 && g_bpHomeSel < (int)g_bpHome.size() ? g_bpHome[g_bpHomeSel] : -1;   // -1 also = the Library tile
}
static void BpTileSize(REAL& tw, REAL& th) {
    if (g_coverAspect == 1) { tw = BU(240); th = BU(240); }
    else if (g_coverAspect == 2) { tw = BU(400); th = BU(188); }
    else { tw = BU(210); th = BU(315); }
}
static bool BpVisible(const Game& g) { return !g.removed && !g.hidden && (g.installed || g_showUninstalled); }
static void BpBuildHome() {
    g_bpBuiltN = g_games.size();
    int keep = g_bpHomeSel < (int)g_bpHome.size() ? g_bpHome[g_bpHomeSel] : -2;
    g_bpHome.clear();
    for (int i = 0; i < (int)g_games.size(); i++) if (BpVisible(g_games[i]) && g_games[i].lastPlayed > 0) g_bpHome.push_back(i);
    std::stable_sort(g_bpHome.begin(), g_bpHome.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    if ((int)g_bpHome.size() > g_bpCount) g_bpHome.resize(g_bpCount);
    if (g_bpHome.empty()) {   // nothing played yet: favorites, then installed games
        for (int i = 0; i < (int)g_games.size() && (int)g_bpHome.size() < g_bpCount; i++) if (BpVisible(g_games[i]) && g_games[i].fav) g_bpHome.push_back(i);
        for (int i = 0; i < (int)g_games.size() && (int)g_bpHome.size() < g_bpCount; i++)
            if (BpVisible(g_games[i]) && g_games[i].installed && std::find(g_bpHome.begin(), g_bpHome.end(), i) == g_bpHome.end()) g_bpHome.push_back(i);
    }
    g_bpHomeSel = 0;
    for (int k = 0; k < (int)g_bpHome.size(); k++) if (g_bpHome[k] == keep) g_bpHomeSel = k;
    if (keep == -1) g_bpHomeSel = (int)g_bpHome.size();   // was on the Library tile
}
static void BpBuildTabs() {
    wstring cur = g_bpTab < (int)g_bpTabs.size() ? g_bpTabs[g_bpTab].label : L"";
    g_bpTabs.clear();
    int n[6] = {0};
    vector<wstring> cols;
    for (auto& g : g_games) if (BpVisible(g)) {
        n[1] += g.installed; n[2] += g.fav; n[3] += g.steam; n[4] += g.epic; n[5] += !g.steam && !g.epic;
        for (auto& c : g.cols) if (std::find_if(cols.begin(), cols.end(), [&](const wstring& x) { return !_wcsicmp(x.c_str(), c.c_str()); }) == cols.end()) cols.push_back(c);
    }
    g_bpTabs.push_back({L"All games", 0, L""});
    if (g_showUninstalled && n[1]) g_bpTabs.push_back({L"Installed", 1, L""});
    if (n[2]) g_bpTabs.push_back({L"Favorites", 2, L""});
    int src = (n[3] > 0) + (n[4] > 0) + (n[5] > 0);
    if (src > 1) {
        if (n[3]) g_bpTabs.push_back({L"Steam", 3, L""});
        if (n[4]) g_bpTabs.push_back({L"Epic Games", 4, L""});
        if (n[5]) g_bpTabs.push_back({L"Other games", 5, L""});
    }
    std::sort(cols.begin(), cols.end(), [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    for (auto& c : cols) g_bpTabs.push_back({c, 6, c});
    g_bpTab = 0;
    for (int i = 0; i < (int)g_bpTabs.size(); i++) if (g_bpTabs[i].label == cur) g_bpTab = i;
}
static void BpBuildLib() {
    int keep = BpFocused();
    g_bpLib.clear();
    const BpTab& t = g_bpTabs[std::min(g_bpTab, (int)g_bpTabs.size() - 1)];
    for (int i = 0; i < (int)g_games.size(); i++) {
        const Game& g = g_games[i];
        if (!BpVisible(g)) continue;
        bool ok = t.kind == 0 || (t.kind == 1 && g.installed) || (t.kind == 2 && g.fav) || (t.kind == 3 && g.steam) || (t.kind == 4 && g.epic) ||
                  (t.kind == 5 && !g.steam && !g.epic) || (t.kind == 6 && HasCol(g, t.col));
        if (ok) g_bpLib.push_back(i);
    }
    if (g_bpSort == 0) std::stable_sort(g_bpLib.begin(), g_bpLib.end(), ByName);
    else if (g_bpSort == 1) std::stable_sort(g_bpLib.begin(), g_bpLib.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    else std::stable_sort(g_bpLib.begin(), g_bpLib.end(), [](int a, int b) { return g_games[a].playSec > g_games[b].playSec; });
    g_bpLibSel = 0;
    for (int k = 0; k < (int)g_bpLib.size(); k++) if (g_bpLib[k] == keep) g_bpLibSel = k;
}
static void BpFonts(bool make) {
    for (Font* f : {fBpName, fBpRow, fBpMeta, fBpBtn, fBpClock, fBpHint}) delete f;
    fBpName = fBpRow = fBpMeta = fBpBtn = fBpClock = fBpHint = nullptr;
    if (!make) return;
    FontFamily fam(g_fontName.c_str());
    fBpName  = new Font(&fam, BU(60), FontStyleBold, UnitPixel);
    fBpRow   = new Font(&fam, BU(24), FontStyleBold, UnitPixel);
    fBpMeta  = new Font(&fam, BU(22), FontStyleRegular, UnitPixel);
    fBpBtn   = new Font(&fam, BU(26), FontStyleBold, UnitPixel);
    fBpClock = new Font(&fam, BU(26), FontStyleBold, UnitPixel);
    fBpHint  = new Font(&fam, BU(19), FontStyleRegular, UnitPixel);
}
// ---- artwork: banner (kept at up to 1920 px wide), logo, and a sharp big cover, per game
static void BpArtFree(BpArt& a) { delete a.hero; delete a.logo; delete a.big; a = BpArt(); }
static BpArt& BpArtFor(int gi) {   // loads (synchronously) if needed
    BpArt& a = g_bpArt[gi];
    if (a.done) return a;
    a.done = true;
    const Game& g = g_games[gi];
    RECT cr; GetClientRect(g_hwnd, &cr);
    int bw = std::min((int)cr.right, 1920), bh = (int)(bw * cr.bottom * 0.68 / std::max(1L, cr.right));
    a.hero = WicLoad(g.hero, bw, bh, true, 0.3f);
    if (!a.hero) a.hero = WicLoad(g.header, bw / 3, bh / 3, true, 0.5f);   // drawn soft and stretched
    a.logo = WicLoad(g.logo, (int)BU(620), (int)BU(190), false);
    REAL tw, th; BpTileSize(tw, th);
    a.big = MakeCover(g_games[gi], (int)roundf(tw * 1.1f), (int)roundf(th * 1.1f));
    RoundCorners(a.big, (int)BU(8));
    g_bpArtOrder.push_back(gi);
    // keep the home games; forget the oldest others beyond a few
    int others = 0;
    for (int k = (int)g_bpArtOrder.size() - 1; k >= 0; k--) {
        int x = g_bpArtOrder[k];
        if (std::find(g_bpHome.begin(), g_bpHome.end(), x) != g_bpHome.end()) continue;
        if (++others > 8 && x != gi) { BpArtFree(g_bpArt[x]); g_bpArt.erase(x); g_bpArtOrder.erase(g_bpArtOrder.begin() + k); }
    }
    return a;
}
static void BpArtClear() { for (auto& kv : g_bpArt) BpArtFree(kv.second); g_bpArt.clear(); g_bpArtOrder.clear(); }
// the whole backdrop (theme colour + banner + shading) is composed per focused game, then copied each frame
static Bitmap* BpCompose(Bitmap* art, int W, int H, bool library, HBITMAP& hb) {
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    hb = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    Bitmap* b = hb ? new Bitmap(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)bits) : new Bitmap(W, H, PixelFormat32bppPARGB);
    Graphics g(b);
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear); g.SetPixelOffsetMode(PixelOffsetModeHalf);
    SolidBrush base(C(COL_MAIN_BOT)); g.FillRectangle(&base, 0, 0, W, H);
    REAL bgH = H * (library ? 0.5f : 0.8f);
    if (art) {
        DrawFill(g, art, RectF(0, 0, (REAL)W, bgH), 0.3f);   // cropped to fill, never stretched
        if (library) { SolidBrush veil(C(COL_MAIN_BOT, 165)); g.FillRectangle(&veil, RectF(0, 0, (REAL)W, bgH)); }   // only a tint behind the grid
    } else {   // no art: a soft accent glow
        GraphicsPath gp; RectF e(W * 0.45f, -H * 0.35f, W * 0.8f, H * 0.9f); gp.AddEllipse(e);
        PathGradientBrush pb(&gp); pb.SetCenterColor(C(COL_ACCENT, 60)); int n = 1; Color tr = C(COL_ACCENT, 0); pb.SetSurroundColors(&tr, &n);
        g.FillPath(&pb, &gp);
    }
    if (!library) {
        LinearGradientBrush lft(PointF(0, 0), PointF(W * 0.62f, 0), C(COL_MAIN_BOT, 235), C(COL_MAIN_BOT, 0)); lft.SetWrapMode(WrapModeTileFlipXY);
        g.FillRectangle(&lft, RectF(0, 0, W * 0.62f, bgH));
    }
    {   // long, soft fade into the background (ease-in curve, no visible edge)
        LinearGradientBrush bot(PointF(0, bgH * 0.3f), PointF(0, bgH + 1), C(COL_MAIN_BOT, 0), C(COL_MAIN_BOT, 255)); bot.SetWrapMode(WrapModeTileFlipXY);
        REAL f[5] = {0, 0.08f, 0.3f, 0.65f, 1}, pos[5] = {0, 0.3f, 0.6f, 0.85f, 1};
        bot.SetBlend(f, pos, 5);
        g.FillRectangle(&bot, RectF(0, bgH * 0.3f, (REAL)W, bgH * 0.7f + 1));
    }
    LinearGradientBrush top(PointF(0, 0), PointF(0, BU(130)), C(0x000000, 140), C(0x000000, 0)); top.SetWrapMode(WrapModeTileFlipXY);
    g.FillRectangle(&top, RectF(0, 0, (REAL)W, BU(130)));
    return b;
}
static void BpSetBackdrop(bool fade) {
    int gi = BpFocused();
    int key = gi + (g_bpScreen == 1 ? 1000000 : 0);
    if (key == g_bpBgFor) return;
    g_bpBgFor = key;
    RECT cr; GetClientRect(g_hwnd, &cr);
    Bitmap* art = gi >= 0 ? BpArtFor(gi).hero : nullptr;
    HBITMAP hb = nullptr;
    Bitmap* comp = BpCompose(art, cr.right, cr.bottom, g_bpScreen == 1, hb);
    BpBgFree(g_bpBgOld, g_bpBgOldH);
    if (fade) { g_bpBgOld = g_bpBg; g_bpBgOldH = g_bpBgH; } else BpBgFree(g_bpBg, g_bpBgH);
    g_bpBg = comp; g_bpBgH = hb; g_bpBgT = fade ? GetTickCount64() : 0;
    Animate(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpFocusChanged() {
    g_bpFocusT = GetTickCount64();
    int gi = BpFocused();
    bool ready = gi < 0 || (g_bpArt.count(gi) && g_bpArt[gi].done);
    SetTimer(g_hwnd, 11, ready ? 90 : 160, nullptr);   // the banner changes once the focus rests, so moving stays smooth
    Snd(SND_HOVER);
    Animate(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpOpenScreen(int scr) {
    if (scr == 1) { BpBuildTabs(); BpBuildLib(); g_bpLibY = g_bpLibYTgt = 0; }
    g_bpScreen = scr; g_bpScreenT = GetTickCount64();
    g_bpHovT = H_NONE;
    BpFocusChanged();
}
static void ToggleBigPicture() {
    if (!g_bp) {
        HCURSOR oldCur = SetCursor(LoadCursor(nullptr, IDC_WAIT));
        MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        RECT m = mi.rcMonitor;
        g_bpU = (REAL)(std::max(0.55, (m.bottom - m.top) / 1080.0));
        g_bpCount = std::max(3, std::min(30, IniInt(L"Launcher", L"BigPictureCount", 10)));
        g_bp = true; g_bpEnterT = GetTickCount64(); g_bpScreen = 0;
        g_bpPlace.length = sizeof(g_bpPlace); GetWindowPlacement(g_hwnd, &g_bpPlace);
        if (IsIconic(g_hwnd) || IsZoomed(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
        SetWindowPos(g_hwnd, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        ShowWindow(g_edit, SW_HIDE); if (GetFocus() == g_edit) SetFocus(g_hwnd);
        g_fltOpen = g_viewOpen = g_sortOpen = false;
        BpFonts(true);
        g_bpHomeSel = 0; g_bpHome.clear(); BpBuildHome();
        g_bpHomeScroll = g_bpHomeScrollTgt = 0;
        REAL tw, th; BpTileSize(tw, th);
        g_bpTileW0 = g_tileW; g_bpTileH0 = g_tileH;
        g_tileW = (int)tw; g_tileH = (int)th;   // covers are built at the exact tile size (copied, not scaled)
        InterlockedExchange(&g_coverRound, (LONG)BU(6));
        EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen);
        // load everything the home screen shows before it appears: covers, banners, logos
        for (int gi : g_bpHome) {
            Game& gm = g_games[gi];
            Bitmap* b = MakeCover(gm, g_tileW, g_tileH);
            RoundCorners(b, (int)g_coverRound);
            Bitmap* old = (Bitmap*)InterlockedExchangePointer((PVOID*)&gm.coverBmp, b);
            InterlockedExchange(&gm.bmpGen, g_gen); gm.lastUse = GetTickCount64();
            delete old;
            BpArtFor(gi);
        }
        g_bpBgFor = -2; BpSetBackdrop(false);
        SetTimer(g_hwnd, 12, 10000, nullptr);   // clock
        SetCursor(oldCur);
        Log(L"Big Picture on");
    } else {
        int gi = BpFocused();
        g_bp = false;
        KillTimer(g_hwnd, 11); KillTimer(g_hwnd, 12);
        BpBgFree(g_bpBg, g_bpBgH); BpBgFree(g_bpBgOld, g_bpBgOldH); g_bpBgFor = -2;
        BpArtClear();
        BpFonts(false);
        g_tileW = g_bpTileW0; g_tileH = g_bpTileH0; g_lastGap = -1;
        InterlockedExchange(&g_coverRound, 0);
        EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen);
        SetWindowPlacement(g_hwnd, &g_bpPlace);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        if (gi >= 0) g_sel = gi;
        LayoutEdit();
        Log(L"Big Picture off");
    }
    g_hovT = H_NONE; g_hovI = -1; g_bpHovT = H_NONE;
    g_pageAnimT = GetTickCount64(); Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpMove(int dx, int dy) {
    if (g_bpScreen == 0) {
        if (dy) return;
        int n = (int)g_bpHome.size() + 1;   // + the Library tile
        int ns = std::max(0, std::min(n - 1, g_bpHomeSel + dx));
        if (ns == g_bpHomeSel) return;
        g_bpHomeSel = ns;
    } else {
        int n = (int)g_bpLib.size(); if (!n) return;
        int ns = g_bpLibSel;
        if (dx) ns = std::max(0, std::min(n - 1, ns + dx));
        if (dy) { int t = ns + dy * g_bpCols; if (t < 0) t = ns % g_bpCols; if (t >= n) t = (ns / g_bpCols == (n - 1) / g_bpCols) ? ns : n - 1; ns = t; }
        if (ns == g_bpLibSel) return;
        g_bpLibSel = ns;
    }
    BpFocusChanged();
}
static void BpTabStep(int d) {
    if (g_bpScreen != 1 || g_bpTabs.empty()) return;
    g_bpTab = (g_bpTab + d + (int)g_bpTabs.size()) % (int)g_bpTabs.size();
    g_bpLibSel = 0; BpBuildLib(); g_bpLibSel = 0; g_bpLibY = g_bpLibYTgt = 0; g_bpScreenT = GetTickCount64();
    BpFocusChanged();
}
static void BpSortStep() {
    if (g_bpScreen != 1) return;
    g_bpSort = (g_bpSort + 1) % 3;
    BpBuildLib(); BpFocusChanged();
    Toast(wstring(L"Sorted by ") + BP_SORTS[g_bpSort], 1500);
}
static void BpPlay() {
    int gi = BpFocused();
    if (g_bpScreen == 0 && gi < 0) { Snd(SND_CLICK); BpOpenScreen(1); return; }   // the Library tile
    if (gi < 0) return;
    if (g_games[gi].running) CloseGame(gi); else Launch(gi);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpBack() {
    Snd(SND_BACK);
    if (g_bpScreen == 1) { g_bpHomeSel = (int)g_bpHome.size(); BpOpenScreen(0); }   // back onto the Library tile
    else ToggleBigPicture();
}
static void BpFav() {
    int gi = BpFocused(); if (gi < 0) return;
    SetFav(gi, !g_games[gi].fav);
    Toast(g_games[gi].fav ? g_games[gi].name + L" added to Favorites" : g_games[gi].name + L" removed from Favorites", 2500);
    if (g_bpScreen == 1 && g_bpTabs[g_bpTab].kind == 2) BpBuildLib();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpGamePage() {
    int gi = BpFocused();
    ToggleBigPicture();
    if (gi >= 0) ShowGame(gi);
}
// options menu drawn in Big Picture style (centred panel, big rows, controller first)
struct BpMenuItem { wstring label; int id; bool checked; };
static vector<BpMenuItem> g_bpMenu; static int g_bpMenuSel = 0; static bool g_bpMenuOpen = false; static ULONGLONG g_bpMenuT = 0;
static void BpMenu() {
    g_bpMenu.clear();
    int gi = BpFocused();
    if (gi >= 0) {
        g_bpMenu.push_back({g_games[gi].running ? L"Stop game" : g_games[gi].installed ? L"Play" : L"Install", 1, false});
        g_bpMenu.push_back({g_games[gi].fav ? L"Remove from Favorites" : L"Add to Favorites", 2, false});
        g_bpMenu.push_back({L"Game page (leave Big Picture)", 3, false});
    }
    if (g_bpScreen == 1) for (int i = 0; i < 3; i++) g_bpMenu.push_back({wstring(L"Sort by ") + BP_SORTS[i], 20 + i, g_bpSort == i});
    else g_bpMenu.push_back({L"Library", 7, false});
    g_bpMenu.push_back({L"Refresh library", 4, false});
    g_bpMenu.push_back({L"Exit Big Picture", 5, false});
    g_bpMenu.push_back({L"Quit Diesel Launcher", 6, false});
    g_bpMenuSel = 0; g_bpMenuOpen = true; g_bpMenuT = GetTickCount64();
    Snd(SND_CLICK); Animate(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpMenuDo(int cmd) {
    g_bpMenuOpen = false;
    switch (cmd) {
    case 1: BpPlay(); break;
    case 2: BpFav(); break;
    case 3: BpGamePage(); return;
    case 4: RefreshLibrary(); BpBuildHome(); if (g_bpScreen == 1) { BpBuildTabs(); BpBuildLib(); } break;
    case 5: ToggleBigPicture(); return;
    case 6: g_quitting = true; PostMessageW(g_hwnd, WM_CLOSE, 0, 0); break;
    case 7: BpOpenScreen(1); break;
    case 20: case 21: case 22: g_bpSort = cmd - 20; BpBuildLib(); BpFocusChanged(); break;
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpMenuPaint(Graphics& g, int W, int H, ULONGLONG now, double ak) {
    float q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpMenuT) / (180.0 * ak)); q = 1 - (1 - q) * (1 - q);
    SolidBrush dim(C(0x000000, (BYTE)(150 * q))); g.FillRectangle(&dim, 0, 0, W, H);
    REAL rowH = BU(58), pw = BU(520), ph = BU(36) + rowH * g_bpMenu.size();
    RectF pr((W - pw) / 2, (H - ph) / 2 + (1 - q) * BU(24), pw, ph);
    SolidBrush pb(C(Shade(COL_MAIN_BOT, 14), (BYTE)(245 * q))); FillRound(g, &pb, pr, BU(18));
    Pen pe(C(0xffffff, (BYTE)(30 * q)), 1); GraphicsPath pp; RoundPath(pp, pr, BU(18)); g.DrawPath(&pe, &pp);
    for (int i = 0; i < (int)g_bpMenu.size(); i++) {
        RectF r(pr.X + BU(14), pr.Y + BU(18) + i * rowH, pr.Width - BU(28), rowH - BU(6));
        bool sel = i == g_bpMenuSel;
        if (sel) { SolidBrush sb(C(0xffffff, (BYTE)(235 * q))); FillRound(g, &sb, r, BU(12)); }
        DrawText(g, g_bpMenu[i].label, fBpBtn, sel ? C(COL_MAIN_BOT) : C(0xffffff, (BYTE)(220 * q)), RectF(r.X + BU(24), r.Y, r.Width - BU(80), r.Height));
        if (g_bpMenu[i].checked) {
            Pen cp(sel ? C(COL_MAIN_BOT) : C(COL_ACCENT), BU(3)); cp.SetStartCap(LineCapRound); cp.SetEndCap(LineCapRound);
            REAL cx = r.X + r.Width - BU(36), cy = r.Y + r.Height / 2;
            g.DrawLine(&cp, cx - BU(8), cy, cx - BU(2), cy + BU(6)); g.DrawLine(&cp, cx - BU(2), cy + BU(6), cx + BU(9), cy - BU(6));
        }
        AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_MENU, i);
    }
}
static bool BpStep() {   // smooth movement; true while still moving
    ULONGLONG now = GetTickCount64();
    double dt = g_bpLastStep ? std::min(0.05, (now - g_bpLastStep) / 1000.0) : 0.016; g_bpLastStep = now;
    double ak = AnimKf(AN_BP); double k = ak <= 0 ? 1 : 1 - exp(-dt / (0.075 * ak));
    bool moving = false;
    auto ease = [&](float& v, float t) { if (fabsf(t - v) < 0.5f) { v = t; return; } v += (float)((t - v) * k); moving = true; };
    ease(g_bpHomeScroll, g_bpHomeScrollTgt);
    ease(g_bpLibY, g_bpLibYTgt);
    if (now - g_bpFocusT < 220 * ak + 20 || now - g_bpBgT < 420 * ak + 20 || now - g_bpEnterT < 350 * ak + 20 || now - g_bpScreenT < 300 * ak + 20 || (g_bpMenuOpen && now - g_bpMenuT < 200 * ak + 20)) moving = true;
    return moving;
}
static void BpPill(Graphics& g, RectF r, DWORD c1, DWORD c2) {
    LinearGradientBrush pb(PointF(r.X, r.Y), PointF(r.X + r.Width, r.Y), C(c1), C(c2)); pb.SetWrapMode(WrapModeTileFlipXY);
    FillRound(g, &pb, r, r.Height / 2);
}
static void BpButtonGlyph(Graphics& g, int btn, REAL x, REAL y, REAL d) {   // A B X Y circles, 4 = menu, 5 = view, 6 LB, 7 RB
    if (btn <= 3) {
        static const DWORD col[4] = {0x5dbb2f, 0xe0433b, 0x3a8ee8, 0xf2c12e};
        static const wchar_t* let[4] = {L"A", L"B", L"X", L"Y"};
        SolidBrush b(C(col[btn])); g.FillEllipse(&b, x, y, d, d);
        DrawText(g, let[btn], fBpHint, C(0xffffff), RectF(x, y, d, d), StringAlignmentCenter);
    } else if (btn == 4 || btn == 5) {
        SolidBrush b(C(0xffffff, 55)); g.FillEllipse(&b, x, y, d, d);
        Pen lp(C(0xffffff), BU(2));
        if (btn == 4) for (int k = -1; k <= 1; k++) g.DrawLine(&lp, x + d * 0.3f, y + d / 2 + k * BU(5), x + d * 0.7f, y + d / 2 + k * BU(5));
        else { g.DrawRectangle(&lp, x + d * 0.28f, y + d * 0.3f, d * 0.3f, d * 0.26f); g.DrawRectangle(&lp, x + d * 0.42f, y + d * 0.44f, d * 0.3f, d * 0.26f); }
    } else {
        RectF r(x, y + d * 0.1f, d * 1.4f, d * 0.8f);
        SolidBrush b(C(0xffffff, 55)); FillRound(g, &b, r, BU(5));
        DrawText(g, btn == 6 ? L"LB" : L"RB", fBpHint, C(0xffffff), r, StringAlignmentCenter);
    }
}
static REAL BpGlyphW(int btn, REAL d) { return btn >= 6 ? d * 1.4f : d; }
static void BpHints(Graphics& g, int W, int H, const vector<std::tuple<int, wstring, wstring>>& items) {
    REAL x = W - BU(80), y = H - BU(62), d = BU(28);
    StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
    for (int i = (int)items.size() - 1; i >= 0; i--) {
        int btn = std::get<0>(items[i]);
        const wstring& t = g_padConnected ? std::get<1>(items[i]) : std::get<2>(items[i]);
        RectF mb; g.MeasureString(t.c_str(), -1, fBpHint, PointF(0, 0), &nsf, &mb);
        x -= mb.Width;
        DrawText(g, t, fBpHint, C(0xffffff, 190), RectF(x, y, mb.Width + BU(4), d));
        if (g_padConnected) { x -= BpGlyphW(btn, d) + BU(8); BpButtonGlyph(g, btn, x, y, d); }
        x -= BU(30);
    }
}
static void BpExitButton(Graphics& g, int W) {   // top right: a calm "leave" icon (arrow out of a frame)
    RectF ex(W - BU(124), BU(26), BU(48), BU(48));
    bool hv = g_bpHovT == H_CLOSE;
    if (hv) { SolidBrush eb(C(0xffffff, 34)); FillRound(g, &eb, ex, BU(12)); }
    Pen p(C(0xffffff, hv ? 255 : 170), BU(2.2)); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
    REAL cx = ex.X + ex.Width / 2, cy = ex.Y + ex.Height / 2;
    PointF fr[4] = {PointF(cx + BU(2), cy - BU(11)), PointF(cx - BU(11), cy - BU(11)), PointF(cx - BU(11), cy + BU(11)), PointF(cx + BU(2), cy + BU(11))};
    g.DrawLines(&p, fr, 4);
    g.DrawLine(&p, cx - BU(4), cy, cx + BU(12), cy);
    g.DrawLine(&p, cx + BU(7), cy - BU(5), cx + BU(12), cy); g.DrawLine(&p, cx + BU(7), cy + BU(5), cx + BU(12), cy);
    AddHit((int)ex.X, (int)ex.Y, (int)(ex.X + ex.Width), (int)(ex.Y + ex.Height), H_CLOSE);
}
static void BpDrawTile(Graphics& g, int gi, RectF r, float shade, bool hov) {
    r.X = roundf(r.X); r.Y = roundf(r.Y);
    Bitmap* b = Cover(gi);
    if (b) DrawCover(g, b, r, 0);   // exact size: straight copy (corners are baked in)
    else { SolidBrush ph(C(COL_PH)); FillRound(g, &ph, r, BU(6)); DrawText(g, g_games[gi].name, fBpMeta, C(COL_DIM), RectF(r.X + BU(10), r.Y, r.Width - BU(20), r.Height), StringAlignmentCenter, StringAlignmentCenter, true); }
    DrawStateBadge(g, g_games[gi], r, 0);
    DrawStatusBadge(g, g_games[gi], r);
    if (shade < 1) { SolidBrush ov(C(0x000000, (BYTE)((1 - shade) * 255))); FillRound(g, &ov, r, BU(6)); }
    if (hov) { SolidBrush hv(C(0xffffff, 30)); FillRound(g, &hv, r, BU(6)); }
}
static void BpDrawFocus(Graphics& g, int gi, RectF r, ULONGLONG now, double ak) {   // grows a little, accent frame and glow
    float q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpFocusT) / (200.0 * ak)); q = 1 - (1 - q) * (1 - q);
    REAL gw = r.Width * 0.1f * q, gh = r.Height * 0.1f * q;
    r.Inflate(gw / 2, gh / 2);
    for (int k = 4; k >= 1; k--) { SolidBrush gl(C(COL_ACCENT, (BYTE)(18 * q))); RectF gr = r; gr.Inflate(BU(3 * k), BU(3 * k)); FillRound(g, &gl, gr, BU(8 + 3 * k)); }
    SolidBrush sh(C(0x000000, 120)); RectF sr = r; sr.Offset(0, BU(10)); FillRound(g, &sh, sr, BU(8));
    auto it = g_bpArt.find(gi);
    Bitmap* b = (it != g_bpArt.end() && it->second.big) ? it->second.big : Cover(gi);
    if (it != g_bpArt.end() && b == it->second.big && q >= 1) { r.X = roundf(r.X); r.Y = roundf(r.Y); r.Width = (REAL)b->GetWidth(); r.Height = (REAL)b->GetHeight(); }
    GraphicsPath p; RoundPath(p, r, BU(8));
    if (b) { g.SetInterpolationMode(InterpolationModeBilinear); DrawCover(g, b, r, 0); }
    else { SolidBrush ph(C(COL_PH)); g.FillPath(&ph, &p); DrawText(g, g_games[gi].name, fBpMeta, C(COL_TEXT), RectF(r.X + BU(10), r.Y, r.Width - BU(20), r.Height), StringAlignmentCenter, StringAlignmentCenter, true); }
    DrawStateBadge(g, g_games[gi], r, 1);
    DrawStatusBadge(g, g_games[gi], r);
    if (g_games[gi].running) {
        RectF bd(r.X + BU(10), r.Y + BU(10), BU(100), BU(28));
        SolidBrush bb(C(0x5c9e1e, 235)); FillRound(g, &bb, bd, BU(14));
        DrawText(g, L"RUNNING", fBpHint, C(0xffffff), bd, StringAlignmentCenter);
    }
    Pen fr(C(COL_ACCENT), BU(3)); g.DrawPath(&fr, &p);
}
static void BpLibraryTile(Graphics& g, RectF r, bool focus, ULONGLONG now, double ak) {
    float q = 0;
    if (focus) { q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpFocusT) / (200.0 * ak)); q = 1 - (1 - q) * (1 - q); r.Inflate(r.Width * 0.05f * q, r.Height * 0.05f * q); }
    SolidBrush bg(C(0xffffff, focus ? 34 : 16)); FillRound(g, &bg, r, BU(8));
    GraphicsPath p; RoundPath(p, r, BU(8));
    Pen fr(focus ? C(COL_ACCENT) : C(0xffffff, 40), focus ? BU(3) : BU(1.2)); g.DrawPath(&fr, &p);
    REAL cx = r.X + r.Width / 2, cy = r.Y + r.Height * 0.42f, s = BU(14), gap = BU(6);
    SolidBrush sq(C(0xffffff, focus ? 240 : 180));
    for (int yy = 0; yy < 3; yy++) for (int xx = 0; xx < 3; xx++)
        FillRound(g, &sq, RectF(cx - s * 1.5f - gap + xx * (s + gap), cy - s * 1.5f - gap + yy * (s + gap), s, s), BU(3));
    DrawText(g, L"Library", fBpRow, C(0xffffff), RectF(r.X, cy + BU(46), r.Width, BU(34)), StringAlignmentCenter);
    int n = 0; for (auto& gm : g_games) if (BpVisible(gm)) n++;
    DrawText(g, std::to_wstring(n) + L" games", fBpHint, C(0xffffff, 150), RectF(r.X, cy + BU(80), r.Width, BU(28)), StringAlignmentCenter);
}
static void BpGameInfo(Graphics& g, int gi, REAL mx, REAL y, int W, bool buttons) {
    Game& gm = g_games[gi];
    auto it = g_bpArt.find(gi);
    Bitmap* logo = it != g_bpArt.end() ? it->second.logo : nullptr;
    if (logo) {
        REAL lw = (REAL)logo->GetWidth(), lh = (REAL)logo->GetHeight();
        REAL k = std::min(BU(560) / lw, BU(150) / lh);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(logo, RectF(mx, y + BU(150) - lh * k, lw * k, lh * k));
        g.SetInterpolationMode(InterpolationModeBilinear);
    } else DrawText(g, gm.name, fBpName, C(0xffffff), RectF(mx, y + BU(70), W * 0.6f, BU(80)));
    y += BU(166);
    wstring meta;
    if (gm.running) meta = L"Running now";
    else if (gm.playSec > 0) meta = FmtPlay(gm.playSec) + L" played";
    else meta = L"Never played";
    if (gm.lastPlayed > 0 && !gm.running) meta += L"   ·   Last played " + FmtDate(gm.lastPlayed);
    if (!gm.installed) meta += L"   ·   Not installed";
    if (DlBusy(gm)) meta += L"   ·   " + DlWord(gm) + (DlPct(gm).empty() ? L"" : L" " + DlPct(gm));
    DrawText(g, meta, fBpMeta, C(0xffffff, 210), RectF(mx, y, W * 0.6f, BU(34)));
    if (!buttons) return;
    y += BU(56);
    RectF pb(mx, y, BU(240), BU(62));
    bool hp = g_bpHovT == H_PLAY;
    DWORD c1, c2; const wchar_t* lbl;
    if (gm.running) { c1 = hp ? 0x3f8fe0 : 0x2f78c8; c2 = hp ? 0x2f72bf : 0x235aa0; lbl = L"STOP"; }
    else if (!gm.installed) { c1 = hp ? 0x47bfff : 0x1a9fff; c2 = hp ? 0x2a8fe0 : 0x1a6fd0; lbl = L"INSTALL"; }
    else if (g_playCol == 1) { c1 = hp ? Shade(COL_ACCENT, 25) : COL_ACCENT; c2 = hp ? COL_ACCENT : Shade(COL_ACCENT, -30); lbl = L"PLAY"; }
    else if (g_playCol == 2) { c1 = hp ? 0x47bfff : 0x1a9fff; c2 = hp ? 0x2a8fe0 : 0x1a6fd0; lbl = L"PLAY"; }
    else { c1 = hp ? 0x8ed629 : 0x75b022; c2 = hp ? 0x6aa621 : 0x588a1b; lbl = L"PLAY"; }
    BpPill(g, pb, c1, c2);
    SolidBrush wht(C(0xffffff));
    if (gm.running) g.FillRectangle(&wht, RectF(pb.X + BU(36), pb.Y + BU(23), BU(16), BU(16)));
    else if (!gm.installed) DrawDlArrow(g, pb.X + BU(44), pb.Y + pb.Height / 2, BU(11), C(0xffffff), BU(3));
    else { PointF tri[3] = {PointF(pb.X + BU(36), pb.Y + BU(19)), PointF(pb.X + BU(36), pb.Y + BU(43)), PointF(pb.X + BU(56), pb.Y + BU(31))}; g.FillPolygon(&wht, tri, 3); }
    DrawText(g, lbl, fBpBtn, C(0xffffff), RectF(pb.X + BU(70), pb.Y, pb.Width - BU(80), pb.Height));
    AddHit((int)pb.X, (int)pb.Y, (int)(pb.X + pb.Width), (int)(pb.Y + pb.Height), H_PLAY);
}
static void PaintBP(Graphics& g, int W, int H) {
    ULONGLONG now = GetTickCount64();
    double ak = AnimKf(AN_BP);
    if (g_bpBuiltN != g_games.size()) { BpBuildHome(); if (g_bpScreen == 1) { BpBuildTabs(); BpBuildLib(); } }   // library changed
    BpStep();
    // ---- backdrop, cross-faded
    float fq = ak <= 0 || !g_bpBgT ? 1.f : (float)std::min(1.0, (now - g_bpBgT) / (380.0 * ak));
    if (g_bpBg && ((int)g_bpBg->GetWidth() != W || (int)g_bpBg->GetHeight() != H)) { g_bpBgFor = -2; BpSetBackdrop(false); fq = 1; }
    if (fq >= 1 && g_bpBgOld) BpBgFree(g_bpBgOld, g_bpBgOldH);
    if (!g_bpBg) { SolidBrush base(C(COL_MAIN_BOT)); g.FillRectangle(&base, 0, 0, W, H); }
    else if (g_bpBgH && (!g_bpBgOld || g_bpBgOldH)) {   // GDI: plain copy, and a fast constant-alpha blend while changing games
        HDC dc = g.GetHDC(); HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, g_bpBgOld ? g_bpBgOldH : g_bpBgH);
        BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
        if (g_bpBgOld) {
            SelectObject(m, g_bpBgH);
            BLENDFUNCTION bf{AC_SRC_OVER, 0, (BYTE)(fq * 255), 0};
            AlphaBlend(dc, 0, 0, W, H, m, 0, 0, W, H, bf);
        }
        SelectObject(m, o); DeleteDC(m); g.ReleaseHDC(dc);
    } else OpaqueBlit(g, g_bpBg, 0, 0);
    // ---- top bar: small emblem, clock, exit
    REAL mx = BU(80);
    DrawEmblem(g, mx, BU(32), BU(34));
    {
        SYSTEMTIME t; GetLocalTime(&t); wchar_t b[16]; swprintf(b, 16, L"%02d:%02d", t.wHour, t.wMinute);
        DrawText(g, b, fBpClock, C(0xffffff, 230), RectF(W - BU(330), BU(28), BU(186), BU(44)), StringAlignmentFar);
        BpExitButton(g, W);
    }
    if (!g_toast.empty() && now < g_toastUntil) {
        RectF m; StringFormat nf; nf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.MeasureString(g_toast.c_str(), -1, fBpMeta, PointF(0, 0), &nf, &m);
        RectF tr((W - m.Width - BU(48)) / 2, BU(28), m.Width + BU(48), BU(44));
        SolidBrush tb(C(COL_ACCENT, 200)); FillRound(g, &tb, tr, tr.Height / 2);
        DrawText(g, g_toast, fBpMeta, C(0xffffff), tr, StringAlignmentCenter);
    }
    REAL tw, th; BpTileSize(tw, th);
    REAL gap = BU(26), px = tw + gap;
    float sq = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpScreenT) / (300.0 * ak)); sq = 1 - (1 - sq) * (1 - sq);
    REAL slide = (1 - sq) * BU(40);
    int gi = BpFocused();
    if (g_bpScreen == 0) {
        // ---- home: focused game, then one row
        if (gi >= 0) BpGameInfo(g, gi, mx, BU(150), W, true);
        else {   // Library tile focused
            DrawText(g, L"Library", fBpName, C(0xffffff), RectF(mx, BU(220), W * 0.6f, BU(80)));
            int n = 0; for (auto& gm : g_games) if (BpVisible(gm)) n++;
            DrawText(g, std::to_wstring(n) + L" games  ·  filters, collections and sorting", fBpMeta, C(0xffffff, 200), RectF(mx, BU(316), W * 0.6f, BU(34)));
        }
        REAL rowY = std::max(BU(600), H * 0.56f);
        if (rowY + th + BU(110) > H) rowY = H - th - BU(110);
        int n = (int)g_bpHome.size() + 1;
        REAL availW = W - mx * 2;
        float maxS = std::max(0.f, n * px - gap - availW);
        g_bpHomeScrollTgt = std::max(0.f, std::min(maxS, (float)((g_bpHomeSel - 1) * px)));
        DrawText(g, g_bpHome.empty() ? L"" : (g_bpHome.size() && g_games[g_bpHome[0]].lastPlayed > 0 ? L"Continue playing" : L"Your games"), fBpRow, C(0xffffff, 200),
                 RectF(mx, rowY - BU(64) + slide, W * 0.5f, BU(36)), StringAlignmentNear, StringAlignmentNear);
        RectF focusR; bool haveFocus = false;
        for (int k = 0; k < n; k++) {
            RectF r(mx + k * px - g_bpHomeScroll, rowY + slide, tw, th);
            if (r.X > W || r.X + r.Width < 0) continue;
            bool f = k == g_bpHomeSel;
            if (k == n - 1) { BpLibraryTile(g, r, f, now, ak); AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_TILE, k); continue; }
            if (f) { focusR = r; haveFocus = true; }
            else BpDrawTile(g, g_bpHome[k], r, 0.8f, g_bpHovT == H_TILE && g_bpHovIdx == k);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_TILE, k);
        }
        if (haveFocus) BpDrawFocus(g, g_bpHome[g_bpHomeSel], focusR, now, ak);
        bool run = gi >= 0 && g_games[gi].running;
        BpHints(g, W, H, {{0, gi < 0 ? L"Open" : run ? L"Stop" : L"Play", gi < 0 ? L"Enter  Open" : run ? L"Enter  Stop" : L"Enter  Play"},
                          {4, L"Options", L"M  Options"}, {1, L"Exit", L"Esc  Exit"}});
    } else {
        // ---- library: tabs, focused game line, grid
        REAL ty = BU(30);   // the filter tabs sit in the top bar, next to the emblem (compact)
        StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
        REAL x = mx + BU(60);
        if (g_padConnected) { BpButtonGlyph(g, 6, x, ty + BU(6), BU(28)); x += BU(50); }
        for (int i = 0; i < (int)g_bpTabs.size(); i++) {
            RectF mb; g.MeasureString(g_bpTabs[i].label.c_str(), -1, fBpMeta, PointF(0, 0), &nsf, &mb);
            RectF r(x, ty, mb.Width + BU(32), BU(40));
            if (r.X + r.Width > W - BU(400)) break;
            bool on = i == g_bpTab, hv = g_bpHovT == H_TAB && g_bpHovIdx == i;
            if (on) { SolidBrush b(C(0xffffff, 235)); FillRound(g, &b, r, r.Height / 2); }
            else if (hv) { SolidBrush b(C(0xffffff, 30)); FillRound(g, &b, r, r.Height / 2); }
            DrawText(g, g_bpTabs[i].label, fBpMeta, on ? C(COL_MAIN_BOT) : C(0xffffff, 200), r, StringAlignmentCenter);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_TAB, i);
            x += r.Width + BU(8);
        }
        if (g_padConnected) BpButtonGlyph(g, 7, x + BU(6), ty + BU(6), BU(28));
        // focused game: name and facts
        if (gi >= 0) {
            Game& gm = g_games[gi];
            wstring meta = gm.running ? L"Running now" : gm.playSec > 0 ? FmtPlay(gm.playSec) + L" played" : L"Never played";
            if (gm.lastPlayed > 0 && !gm.running) meta += L"   ·   Last played " + FmtDate(gm.lastPlayed);
            if (!gm.installed) meta += L"   ·   Not installed";
            RectF nb; g.MeasureString(gm.name.c_str(), -1, fBpRow, PointF(0, 0), &nsf, &nb);   // one line: name, then the facts
            REAL nw = std::min(nb.Width + BU(4), W * 0.55f);
            DrawText(g, gm.name, fBpRow, C(0xffffff), RectF(mx, BU(92), nw, BU(34)));
            DrawText(g, L"   " + meta, fBpHint, C(0xffffff, 170), RectF(mx + nw, BU(95), W - mx * 2 - nw, BU(30)));
        } else DrawText(g, L"No games here", fBpRow, C(0xffffff, 180), RectF(mx, BU(92), W - mx * 2, BU(34)));
        // grid
        REAL gridTop = BU(160), gridBot = H - BU(90);
        g_bpCols = std::max(1, (int)((W - mx * 2 + gap) / px));
        REAL gx = (W - (g_bpCols * px - gap)) / 2;
        REAL rowH = th + BU(34);
        int n = (int)g_bpLib.size(), rows = (n + g_bpCols - 1) / g_bpCols;
        int fr = g_bpLibSel / g_bpCols;
        REAL viewH = gridBot - gridTop;
        float maxY = std::max(0.f, rows * rowH - viewH + BU(90));   // room under the last row: the focused cover grows and the fade sits there
        float want = g_bpLibYTgt;
        if (fr * rowH < want + BU(20)) want = fr * rowH - BU(20);
        if (fr * rowH + th + BU(90) > want + viewH) want = fr * rowH + th + BU(90) - viewH;
        g_bpLibYTgt = std::max(0.f, std::min(maxY, want));
        g.SetClip(RectF(0, gridTop - BU(26), (REAL)W, gridBot - gridTop + BU(26)));
        RectF focusR; bool haveFocus = false;
        int r0 = std::max(0, (int)((g_bpLibY - BU(40)) / rowH)), r1 = std::min(rows - 1, (int)((g_bpLibY + viewH) / rowH) + 1);
        for (int rr = r0; rr <= r1; rr++) for (int c = 0; c < g_bpCols; c++) {
            int k = rr * g_bpCols + c; if (k >= n) break;
            RectF r(gx + c * px, gridTop + BU(16) + rr * rowH - g_bpLibY + slide, tw, th);
            if (k == g_bpLibSel) { focusR = r; haveFocus = true; }
            else BpDrawTile(g, g_bpLib[k], r, 0.86f, g_bpHovT == H_TILE && g_bpHovIdx == k);
            if (r.Y + r.Height > gridTop - BU(20) && r.Y < gridBot) AddHit((int)r.X, (int)std::max(r.Y, gridTop - BU(20)), (int)(r.X + r.Width), (int)std::min(r.Y + r.Height, gridBot), H_TILE, k);
        }
        if (haveFocus) BpDrawFocus(g, g_bpLib[g_bpLibSel], focusR, now, ak);
        g.ResetClip();
        {   // fade at the edges of the grid
            LinearGradientBrush tf(PointF(0, gridTop - BU(26)), PointF(0, gridTop + BU(4)), C(COL_MAIN_BOT, 255), C(COL_MAIN_BOT, 0)); tf.SetWrapMode(WrapModeTileFlipXY);
            if (g_bpLibY > 1) g.FillRectangle(&tf, RectF(0, gridTop - BU(26), (REAL)W, BU(30)));
            LinearGradientBrush bf(PointF(0, gridBot - BU(70)), PointF(0, gridBot + 1), C(COL_MAIN_BOT, 0), C(COL_MAIN_BOT, 170)); bf.SetWrapMode(WrapModeTileFlipXY);
            if (g_bpLibY < maxY - 1) g.FillRectangle(&bf, RectF(0, gridBot - BU(70), (REAL)W, BU(71)));
        }
        bool run = gi >= 0 && g_games[gi].running;
        wstring srt = wstring(L"Sort: ") + BP_SORTS[g_bpSort];
        BpHints(g, W, H, {{5, srt, L"S  " + srt}, {0, run ? L"Stop" : L"Play", run ? L"Enter  Stop" : L"Enter  Play"}, {3, L"Favorite", L"F  Favorite"},
                          {4, L"Options", L"M  Options"}, {1, L"Back", L"Esc  Back"}});
        if (!g_padConnected) DrawText(g, L"Tab  switch filter", fBpHint, C(0xffffff, 120), RectF(mx, H - BU(62), W * 0.3f, BU(28)));
    }
    if (g_bpMenuOpen) BpMenuPaint(g, W, H, now, ak);
    {   // fade in when entering
        float q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpEnterT) / (350.0 * ak));
        if (q < 1) { SolidBrush f(C(0x000000, (BYTE)(255 * (1 - q)))); g.FillRectangle(&f, 0, 0, W, H); }
    }
    if (BpStep()) { g_fading = true; Animate(); }
}
static void BpPad(int fdir, WORD pressed, bool lt, bool rt) {
    if (g_bpMenuOpen) {
        int n = (int)g_bpMenu.size();
        if (fdir == 1) { g_bpMenuSel = (g_bpMenuSel + n - 1) % n; Snd(SND_HOVER); }
        if (fdir == 2) { g_bpMenuSel = (g_bpMenuSel + 1) % n; Snd(SND_HOVER); }
        if (pressed & 0x1000) { Snd(SND_CLICK); BpMenuDo(g_bpMenu[g_bpMenuSel].id); return; }
        if (pressed & (0x2000 | 0x0010)) { g_bpMenuOpen = false; Snd(SND_BACK); }
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (fdir == 1) BpMove(0, -1); else if (fdir == 2) BpMove(0, 1); else if (fdir == 3) BpMove(-1, 0); else if (fdir == 4) BpMove(1, 0);
    if (pressed & 0x1000) { BpPlay(); return; }
    if (pressed & 0x2000) { BpBack(); return; }
    if (pressed & 0x4000) { BpGamePage(); return; }
    if (pressed & 0x8000) BpFav();
    if (g_bpScreen == 1) {
        if (pressed & 0x0100) BpTabStep(-1);
        if (pressed & 0x0200) BpTabStep(1);
        if (pressed & 0x0020) BpSortStep();
        if (lt) BpMove(0, -3);
        if (rt) BpMove(0, 3);
    } else {
        if (pressed & 0x0100) BpMove(-5, 0);
        if (pressed & 0x0200) BpMove(5, 0);
    }
    if (pressed & 0x0010) BpMenu();
}
static void BpClickTile(int k, bool dbl) {
    if (g_bpScreen == 0) {
        if (k == g_bpHomeSel || dbl) { g_bpHomeSel = k; BpPlay(); }
        else { g_bpHomeSel = k; BpFocusChanged(); }
    } else {
        if (k < 0 || k >= (int)g_bpLib.size()) return;
        if (k == g_bpLibSel || dbl) { g_bpLibSel = k; BpPlay(); }
        else { g_bpLibSel = k; BpFocusChanged(); }
    }
}
// mouse / keyboard while Big Picture is on; returns true when handled
static bool BpMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT& res) {
    res = 0;
    switch (msg) {
    case WM_NCHITTEST: res = HTCLIENT; return true;
    case WM_SETCURSOR:
        if (LOWORD(lp) != HTCLIENT) return false;
        SetCursor(g_padActive ? nullptr : LoadCursor(nullptr, g_bpHovT != H_NONE ? IDC_HAND : IDC_ARROW)); res = TRUE; return true;
    case WM_MOUSEMOVE: {
        POINT mp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (mp.x == g_lastMouse.x && mp.y == g_lastMouse.y) return true;
        if (g_padActive && g_lastMouse.x >= 0) g_padActive = false;
        g_lastMouse = mp;
        Hit* h = HitAt(mp.x, mp.y);
        HitType t = h ? h->t : H_NONE; int i = h ? h->idx : -1;
        if (g_bpMenuOpen && t == H_MENU && i != g_bpMenuSel) { g_bpMenuSel = i; InvalidateRect(hwnd, nullptr, FALSE); }
        if (t != g_bpHovT || i != g_bpHovIdx) { g_bpHovT = t; g_bpHovIdx = i; InvalidateRect(hwnd, nullptr, FALSE); }
        TRACKMOUSEEVENT tm{sizeof(tm), TME_LEAVE, hwnd, 0}; TrackMouseEvent(&tm);
        return true;
    }
    case WM_MOUSELEAVE: g_bpHovT = H_NONE; g_bpHovIdx = -1; InvalidateRect(hwnd, nullptr, FALSE); return true;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        SetFocus(hwnd);
        Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (g_bpMenuOpen) {   // click a row, or outside to close
            if (h && h->t == H_MENU && h->idx >= 0 && h->idx < (int)g_bpMenu.size()) { Snd(SND_CLICK); BpMenuDo(g_bpMenu[h->idx].id); }
            else { g_bpMenuOpen = false; InvalidateRect(hwnd, nullptr, FALSE); }
            return true;
        }
        if (!h) return true;
        switch (h->t) {
        case H_CLOSE: ToggleBigPicture(); break;
        case H_PLAY: BpPlay(); break;
        case H_BROWSE: BpMenu(); break;
        case H_TAB: if (h->idx != g_bpTab) BpTabStep(h->idx - g_bpTab); break;
        case H_SORT: BpSortStep(); break;
        case H_TILE: BpClickTile(h->idx, msg == WM_LBUTTONDBLCLK); break;
        default: break;
        }
        return true;
    }
    case WM_RBUTTONUP: {
        if (g_bpMenuOpen) { g_bpMenuOpen = false; InvalidateRect(hwnd, nullptr, FALSE); return true; }
        Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (h && h->t == H_TILE) {
            if (g_bpScreen == 0 && h->idx != g_bpHomeSel) { g_bpHomeSel = h->idx; BpFocusChanged(); }
            if (g_bpScreen == 1 && h->idx != g_bpLibSel) { g_bpLibSel = h->idx; BpFocusChanged(); }
        }
        BpMenu(); return true;
    }
    case WM_XBUTTONUP: if (GET_XBUTTON_WPARAM(wp) == XBUTTON1) BpBack(); res = TRUE; return true;
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1;
        if (g_bpMenuOpen) { int n = (int)g_bpMenu.size(); g_bpMenuSel = (g_bpMenuSel + n + d) % n; InvalidateRect(hwnd, nullptr, FALSE); return true; }
        if (g_bpScreen == 0) BpMove(d, 0); else BpMove(0, d);
        return true;
    }
    case WM_MOUSEHWHEEL: BpMove(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1, 0); return true;
    case WM_KEYDOWN:
        if (g_bpMenuOpen) {
            int n = (int)g_bpMenu.size();
            if (wp == VK_UP) g_bpMenuSel = (g_bpMenuSel + n - 1) % n;
            else if (wp == VK_DOWN) g_bpMenuSel = (g_bpMenuSel + 1) % n;
            else if (wp == VK_RETURN || wp == VK_SPACE) { BpMenuDo(g_bpMenu[g_bpMenuSel].id); return true; }
            else if (wp == VK_ESCAPE || wp == VK_BACK || wp == 'M' || wp == VK_APPS) g_bpMenuOpen = false;
            InvalidateRect(hwnd, nullptr, FALSE); return true;
        }
        switch (wp) {
        case VK_LEFT: BpMove(-1, 0); break; case VK_RIGHT: BpMove(1, 0); break;
        case VK_UP: BpMove(0, -1); break; case VK_DOWN: BpMove(0, 1); break;
        case VK_PRIOR: if (g_bpScreen == 1) BpMove(0, -3); else BpMove(-5, 0); break;
        case VK_NEXT: if (g_bpScreen == 1) BpMove(0, 3); else BpMove(5, 0); break;
        case VK_HOME: if (g_bpScreen == 1) g_bpLibSel = 0; else g_bpHomeSel = 0; BpFocusChanged(); break;
        case VK_END: if (g_bpScreen == 1) g_bpLibSel = std::max(0, (int)g_bpLib.size() - 1); else g_bpHomeSel = (int)g_bpHome.size(); BpFocusChanged(); break;
        case VK_RETURN: case VK_SPACE: BpPlay(); break;
        case VK_TAB: BpTabStep(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); break;
        case 'S': BpSortStep(); break;
        case 'L': if (g_bpScreen == 0) BpOpenScreen(1); break;
        case 'F': BpFav(); break;
        case 'I': BpGamePage(); break;
        case 'M': case VK_APPS: BpMenu(); break;
        case VK_ESCAPE: case VK_BACK: BpBack(); break;
        case VK_F11: Snd(SND_BACK); ToggleBigPicture(); break;
        case VK_F5: RefreshLibrary(); BpBuildHome(); if (g_bpScreen == 1) { BpBuildTabs(); BpBuildLib(); } InvalidateRect(hwnd, nullptr, FALSE); break;
        }
        return true;
    case WM_CHAR: case WM_SYSCHAR: return true;
    case WM_SIZE: InvalidateRect(hwnd, nullptr, FALSE); return true;   // no search box layout
    case WM_TIMER:
        if (wp == 11) { KillTimer(hwnd, 11); BpSetBackdrop(true); return true; }
        if (wp == 12) { InvalidateRect(hwnd, nullptr, FALSE); return true; }
        return false;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_XBUTTONDOWN: res = TRUE; return true;
    }
    return false;
}
// ---- global shortcut that brings the launcher up from anywhere (also over a running game)
static void HotkeyPressed() {
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    bool front = pid == GetCurrentProcessId() && IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
    if (front && !(g_hotkeyBp && !g_bp)) {   // already in front: the shortcut hides it again
        if (g_trayMin) ToTray(); else ShowWindow(g_hwnd, SW_MINIMIZE);
        return;
    }
    FromTray();
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    // a full-screen game owns the foreground: briefly go topmost so Windows lets us in front
    SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(g_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(g_hwnd); SetFocus(g_hwnd);
    if (g_hotkeyBp && !g_bp) ToggleBigPicture();
}
static int KeyGame() {   // the game a shortcut acts on: open page, cover under the mouse / controller focus, or the one selected
    if (g_detail && g_sel >= 0) return g_sel;
    if ((g_hovT == H_TILE || g_hovT == H_SIDE) && g_hovI >= 0 && g_hovI < (int)g_games.size()) return g_hovI;
    if (g_selSet.size() == 1) return *g_selSet.begin();
    return -1;
}
static bool RunShortcut(WPARAM wp) {
    BYTE mods = (GetKeyState(VK_CONTROL) < 0 ? 1 : 0) | (GetKeyState(VK_SHIFT) < 0 ? 2 : 0) | (GetKeyState(VK_MENU) < 0 ? 4 : 0);
    WORD vk = (WORD)wp;
    if (vk == VK_ADD) vk = VK_OEM_PLUS; else if (vk == VK_SUBTRACT) vk = VK_OEM_MINUS;   // number pad + / - count too
    int a = -1;
    for (int i = 0; i < KEY_COUNT; i++) if (g_keys[i].key && g_keys[i].key == vk && g_keys[i].mods == mods) { a = i; break; }
    if (a < 0) return false;
    wstring id = g_keys[a].id; int gi = KeyGame();
    if (id == L"BigPicture") ToggleBigPicture();
    else if (id == L"Refresh") RefreshLibrary();
    else if (id == L"Search") { if (g_detail) ShowLibrary(); SetFocus(g_edit); SendMessageW(g_edit, EM_SETSEL, 0, -1); }
    else if (id == L"Settings") SettingsWindow(-1);
    else if (id == L"Customize") { if (gi >= 0) CustomizeWindow(gi); else return false; }
    else if (id == L"Favorite") { if (gi >= 0) { SetFav(gi, !g_games[gi].fav); Toast(g_games[gi].name + (g_games[gi].fav ? L" added to Favorites" : L" removed from Favorites"), 2500); } else return false; }
    else if (id == L"Hide") HideKey();
    else if (id == L"AddGame") AddGameDialog();
    else if (id == L"Random") {
        vector<int> v; for (int i : g_view) if (g_games[i].installed) v.push_back(i);
        if (v.empty()) v = g_view;
        if (!v.empty()) ShowGame(v[GetTickCount64() % v.size()]);
    }
    else if (id == L"Undo") DoUndo();
    else if (id == L"Sidebar") ToggleSidebar();
    else if (id == L"Bigger") SetPerRow(g_perRow - 1);
    else if (id == L"Smaller") SetPerRow(g_perRow + 1);
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return true;
}
