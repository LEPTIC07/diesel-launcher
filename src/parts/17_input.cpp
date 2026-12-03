// Diesel Launcher - keyboard & controller navigation, clicks, on-screen keyboard
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- keyboard & controller navigation
static void NavFocus(bool sound = true) {
    if (g_nav.empty()) return;
    g_navR = std::max(0, std::min(g_navR, (int)g_nav.size() - 1));
    g_navC = std::max(0, std::min(g_navC, (int)g_nav[g_navR].size() - 1));
    NavCell& c = g_nav[g_navR][g_navC];
    if (c.kind == 1) { g_hovT = H_COLCARD; g_hovI = c.idx; g_hovSlot = 0; }
    else if (c.kind == 2) { g_hovT = H_ADD_SHELF; g_hovI = -1; g_hovSlot = 0; }
    else if (c.kind == 3) { g_hovT = H_HERO; g_hovI = c.gi; g_hovSlot = 0; }
    else { g_hovT = H_TILE; g_hovI = c.gi; g_hovSlot = c.slot; }
    int cellH = c.h ? c.h : g_tileH;
    RECT r; GetClientRect(g_hwnd, &r);
    int y0 = TB() + S(63);
    if (c.absY - g_gridScroll < y0 + S(52)) g_gridScroll = std::max(0, c.absY - y0 - S(52));
    else if (c.absY - g_gridScroll + cellH + S(84) > r.bottom) g_gridScroll = c.absY + cellH + S(84) - r.bottom;
    if (c.shelf >= 0 && c.shelf < (int)g_shelfTgt.size()) {
        int areaW = r.right - SW() - S(64);
        if (c.lx < g_shelfTgt[c.shelf]) g_shelfTgt[c.shelf] = c.lx;
        else if (c.lx + g_tileW > g_shelfTgt[c.shelf] + areaW) g_shelfTgt[c.shelf] = c.lx + g_tileW - areaW;
    }
    if (sound) Snd(SND_HOVER);
    Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static double NavVisX(const NavCell& c) { return c.lx - (c.shelf >= 0 && c.shelf < (int)g_shelfTgt.size() ? g_shelfTgt[c.shelf] : 0); }
static void NavMove(int dx, int dy) {
    if (g_nav.empty()) return;
    if (g_navR < 0 || (g_hovT != H_TILE && g_hovT != H_COLCARD && g_hovT != H_ADD_SHELF && g_hovT != H_HERO)) {   // start from the tile under the mouse, else the first one
        g_navR = 0; g_navC = 0;
        for (int r = 0; r < (int)g_nav.size(); r++) for (int c = 0; c < (int)g_nav[r].size(); c++)
            if (g_hovT == H_TILE && g_nav[r][c].slot == g_hovSlot) { g_navR = r; g_navC = c; }
        NavFocus();
        return;
    }
    g_navR = std::max(0, std::min(g_navR, (int)g_nav.size() - 1));
    if (dx) g_navC = std::max(0, std::min(g_navC + dx, (int)g_nav[g_navR].size() - 1));
    if (dy) {
        int nr = std::max(0, std::min(g_navR + dy, (int)g_nav.size() - 1));
        if (nr != g_navR) {   // pick the tile visually closest in the new row
            double x = NavVisX(g_nav[g_navR][std::min(g_navC, (int)g_nav[g_navR].size() - 1)]);
            int best = 0; double bd = 1e18;
            for (int c = 0; c < (int)g_nav[nr].size(); c++) { double d = fabs(NavVisX(g_nav[nr][c]) - x); if (d < bd) { bd = d; best = c; } }
            g_navR = nr; g_navC = best;
        }
    }
    NavFocus();
}
static int NavGame() { return g_hovT == H_TILE ? g_hovI : -1; }
static void GameMenu(int gi, POINT screen, bool alignRight);
static void SettingsMenu(POINT screen);
static void NavMenu() {   // context menu for the focused game (X button)
    int gi = g_detail ? g_sel : NavGame();
    if (gi < 0) return;
    POINT p{0, 0};
    HitType want = g_detail ? H_MANAGE : H_TILE;
    for (auto& h : g_hits) if (h.t == want && (g_detail || h.slot == g_hovSlot)) { p = {g_detail ? h.r.right : h.r.left, h.r.bottom + S(4)}; break; }
    ClientToScreen(g_hwnd, &p);
    GameMenu(gi, p, g_detail);
}
static void StepGame(int dir) {   // previous / next game page
    if (g_view.empty() || g_sel < 0) return;
    auto it = std::find(g_view.begin(), g_view.end(), g_sel);
    int i = it == g_view.end() ? 0 : (int)(it - g_view.begin());
    i = (i + dir + (int)g_view.size()) % (int)g_view.size();
    ShowGame(g_view[i]);
}
// returns true when the key was used
static bool NavKey(WPARAM vk) {
    if (g_detail) {
        switch (vk) {
        case VK_LEFT: StepGame(-1); return true;
        case VK_RIGHT: StepGame(1); return true;
        case VK_BACK: ShowLibrary(); return true;
        }
        return false;
    }
    switch (vk) {
    case VK_LEFT: NavMove(-1, 0); return true;
    case VK_RIGHT: NavMove(1, 0); return true;
    case VK_UP: NavMove(0, -1); return true;
    case VK_DOWN: NavMove(0, 1); return true;
    case VK_PRIOR: NavMove(0, -3); return true;
    case VK_NEXT: NavMove(0, 3); return true;
    case VK_HOME: g_navR = 0; g_navC = 0; NavFocus(); return true;
    case VK_RETURN: if (g_hovT == H_COLCARD) { OpenCard(g_hovI); return true; } if (NavGame() >= 0) { Launch(NavGame()); return true; } break;
    case VK_SPACE:
        if (g_hovT == H_COLCARD) { OpenCard(g_hovI); return true; }
        if (NavGame() >= 0) { if (GetKeyState(VK_CONTROL) < 0) SelectClick(NavGame(), false); else ShowGame(NavGame()); return true; }
        break;
    case VK_APPS: NavMenu(); return true;
    }
    return false;
}

// Xbox-compatible controllers through XInput (loaded at runtime, so the exe also starts without it)
struct XPad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct XState { DWORD packet; XPad pad; };
typedef DWORD (WINAPI *XInputGetState_t)(DWORD, XState*);
static XInputGetState_t g_xget = nullptr;
static void PadInit() {
    for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"})
        if (HMODULE m = LoadLibraryW(dll)) { g_xget = (XInputGetState_t)GetProcAddress(m, "XInputGetState"); g_xset = (XSet_t)(void*)GetProcAddress(m, "XInputSetState"); if (g_xget) break; }
}
// ---- drag covers onto the sidebar: Favorites or a collection
static wstring DropGroup(int x, int y) {
    Hit* h = HitAt(x, y);
    if (!h) return L"";
    wstring grp;
    if (h->t == H_SIDE_HDR && h->idx >= 0 && h->idx < (int)g_sideRows.size()) grp = g_sideRows[h->idx].group;
    else if (h->t == H_SIDE && h->slot >= 0 && h->slot < (int)g_sideRows.size()) grp = g_sideRows[h->slot].group;
    return (grp == L"*fav" || grp.rfind(L"c:", 0) == 0) ? grp : L"";
}
static vector<int> DragSet() {
    vector<int> v;
    if (g_selSet.count(g_dragGi)) v.assign(g_selSet.begin(), g_selSet.end()); else v.push_back(g_dragGi);
    return v;
}
static void TileDrop() {
    wstring grp = DropGroup(g_dragPt.x, g_dragPt.y);
    if (grp.empty() || g_dragGi < 0) return;
    vector<int> v = DragSet();
    if (grp == L"*fav") { for (int gi : v) if (!g_games[gi].fav) SetFav(gi, true); }
    else {
        wstring col = grp.substr(2);
        for (int gi : v) if (!HasCol(g_games[gi], col)) ToggleCol(gi, col);
    }
    Snd(SND_CLICK);
}
static void PaintTileDrag(Graphics& g) {
    if (!g_tileDrag || g_dragGi < 0) return;
    wstring grp = DropGroup(g_dragPt.x, g_dragPt.y);
    if (!grp.empty()) {
        Hit* h = HitAt(g_dragPt.x, g_dragPt.y);
        if (h) { Pen p(C(COL_ACCENT), (REAL)S(2)); GraphicsPath pp; RoundPath(pp, RectF((REAL)h->r.left + 2, (REAL)h->r.top + 1, (REAL)(h->r.right - h->r.left - 4), (REAL)(h->r.bottom - h->r.top - 2)), (REAL)S(4)); g.DrawPath(&p, &pp); }
    }
    REAL w = (REAL)S(64), hh = (REAL)S(96), x = (REAL)g_dragPt.x + S(14), y = (REAL)g_dragPt.y + S(10);
    if (Bitmap* b = Cover(g_dragGi)) {
        ColorMatrix cm = {1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.85f, 0, 0, 0, 0, 0, 1};
        ImageAttributes ia; ia.SetColorMatrix(&cm);
        g.DrawImage(b, RectF(x, y, w, hh), 0, 0, (REAL)b->GetWidth(), (REAL)b->GetHeight(), UnitPixel, &ia);
    }
    int n = (int)DragSet().size();
    wstring t = grp.empty() ? L"Drop on Favorites or a collection" : grp == L"*fav" ? L"Add to Favorites" : L"Add to " + grp.substr(2);
    if (n > 1) t = std::to_wstring(n) + L" games  ·  " + t;
    RectF m; StringFormat nw; nw.SetFormatFlags(StringFormatFlagsNoWrap);
    g.MeasureString(t.c_str(), -1, fLabel, PointF(0, 0), &nw, &m);
    RectF pill(x, y + hh + S(6), m.Width + S(24), (REAL)S(26));
    SolidBrush pb(grp.empty() ? C(0x000000, 200) : C(COL_ACCENT, 240)); FillRound(g, &pb, pill, (REAL)S(13));
    DrawText(g, t, fLabel, C(0xffffff), pill, StringAlignmentCenter);
}
static void DoClick(HitType t, int idx);
static void SettingsWindow(int page);
// ---- middle mouse button: auto-scroll like in a browser
static void AutoStop() { if (!g_auto) return; g_auto = false; KillTimer(g_hwnd, 10); ReleaseCapture(); InvalidateRect(g_hwnd, nullptr, FALSE); }
static void AutoTick() {
    POINT p; GetCursorPos(&p); ScreenToClient(g_hwnd, &p);
    int dy = p.y - g_autoAt.y, dead = S(10);
    if (abs(dy) <= dead) return;
    int v = abs(dy) - dead, d = std::max(1, v / 5 + v * v / 900);
    if (dy < 0) d = -d;
    if (g_autoSide) { g_sideScroll = std::max(0, std::min(g_sideMax, g_sideScroll + d)); g_sidePos = g_sideScroll; }
    else { g_gridScroll = std::max(0, std::min(g_gridMax, g_gridScroll + d)); g_gridPos = g_gridScroll; }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void PaintAutoMark(Graphics& g) {
    if (!g_auto) return;
    REAL cx = (REAL)g_autoAt.x, cy = (REAL)g_autoAt.y, r = (REAL)S(14);
    SolidBrush bg(C(0x000000, 170)); g.FillEllipse(&bg, cx - r, cy - r, r * 2, r * 2);
    Pen ring(C(0xffffff, 140), 1); g.DrawEllipse(&ring, cx - r, cy - r, r * 2, r * 2);
    SolidBrush w(C(0xffffff)); SolidBrush dot(C(0xffffff)); g.FillEllipse(&dot, cx - S(2), cy - S(2), (REAL)S(4), (REAL)S(4));
    PointF up[3] = {PointF(cx - S(4), cy - S(5)), PointF(cx + S(4), cy - S(5)), PointF(cx, cy - S(10))};
    PointF dn[3] = {PointF(cx - S(4), cy + S(5)), PointF(cx + S(4), cy + S(5)), PointF(cx, cy + S(10))};
    g.FillPolygon(&w, up, 3); g.FillPolygon(&w, dn, 3);
}
static void PlayMenu(int gi, POINT p);
// ---- right-click on empty space / sidebar groups
static void BackgroundMenu(POINT sp) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, (L"Add game..." + KeyHint(L"AddGame")).c_str());
    AppendMenuW(m, MF_STRING, 2, (L"Refresh library" + KeyHint(L"Refresh")).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_view.empty() ? MF_GRAYED : 0), 3, L"Select all\tCtrl+A");
    HMENU vm = CreatePopupMenu();
    AppendMenuW(vm, MF_STRING | (g_viewMode == V_HOME ? MF_CHECKED : 0), 14, L"Home");
    AppendMenuW(vm, MF_STRING | (g_viewMode == V_ALL ? MF_CHECKED : 0), 10, L"All games");
    AppendMenuW(vm, MF_STRING | (g_viewMode == V_COLLECTIONS ? MF_CHECKED : 0), 11, L"Collections");
    AppendMenuW(vm, MF_STRING | (g_viewMode == V_FAV ? MF_CHECKED : 0), 12, L"Favorites");
    AppendMenuW(vm, MF_STRING | (g_viewMode == V_INSTALLED ? MF_CHECKED : 0), 13, L"Installed");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)vm, L"View");
    HMENU sm = CreatePopupMenu();
    AppendMenuW(sm, MF_STRING | (g_sort == 0 ? MF_CHECKED : 0), 20, L"Name");
    AppendMenuW(sm, MF_STRING | (g_sort == 1 ? MF_CHECKED : 0), 21, L"Last played");
    AppendMenuW(sm, MF_STRING | (g_sort == 2 ? MF_CHECKED : 0), 22, L"Play time");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sm, L"Sort by");
    HMENU lm = CreatePopupMenu();
    AppendMenuW(lm, MF_STRING | (g_tileStyle == 0 ? MF_CHECKED : 0), 30, L"Covers");
    AppendMenuW(lm, MF_STRING | (g_tileStyle == 1 ? MF_CHECKED : 0), 31, L"Covers + names");
    AppendMenuW(lm, MF_STRING | (g_tileStyle == 2 ? MF_CHECKED : 0), 32, L"List");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)lm, L"Library view");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 4, L"Settings...");
    int cmd = DarkMenu(m, sp.x, sp.y, false);
    DestroyMenu(m);
    if (cmd == 1) AddGameDialog();
    else if (cmd == 2) RefreshLibrary();
    else if (cmd == 3) SelectAll();
    else if (cmd == 4) SettingsWindow(-1);
    else if (cmd == 14) SetView(V_HOME);
    else if (cmd >= 10 && cmd <= 13) { static const int vv[4] = {V_ALL, V_COLLECTIONS, V_FAV, V_INSTALLED}; SetView(vv[cmd - 10]); }
    else if (cmd >= 20 && cmd <= 22) SetSort(cmd - 20);
    else if (cmd >= 30 && cmd <= 32) { g_tileStyle = cmd - 30; SaveInt(L"TileStyle", g_tileStyle); g_gridScroll = 0; g_gridPos = 0; InvalidateRect(g_hwnd, nullptr, FALSE); }
}
static void SideGroupMenu(int k, POINT sp) {
    if (k < 0 || k >= (int)g_sideRows.size()) return;
    wstring grp = g_sideRows[k].group;
    bool col = grp.rfind(L"c:", 0) == 0;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, GroupClosed(grp) ? L"Expand" : L"Collapse");
    if (grp == L"*fav") AppendMenuW(m, MF_STRING, 2, L"Open Favorites");
    if (col) {
        AppendMenuW(m, MF_STRING, 3, L"Open collection");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, 4, L"Rename collection...");
        AppendMenuW(m, MF_STRING, 5, L"Delete collection...");
    }
    int cmd = DarkMenu(m, sp.x, sp.y, false);
    DestroyMenu(m);
    if (cmd == 1) DoClick(H_SIDE_HDR, k);
    else if (cmd == 2) SetView(V_FAV);
    else if (cmd == 3) SetView(V_COL, grp.substr(2));
    else if (cmd == 4) RenameCollection(grp.substr(2));
    else if (cmd == 5) DeleteCollection(grp.substr(2));
}
// ---- recent searches
static vector<wstring> RecentSearches() {
    vector<wstring> v; wstring s = IniStr(L"Launcher", L"RecentSearches");
    size_t a = 0;
    while (a < s.size()) { size_t b = s.find(L'|', a); if (b == wstring::npos) b = s.size(); if (b > a) v.push_back(s.substr(a, b - a)); a = b + 1; }
    return v;
}
static void AddRecentSearch(wstring t) {
    while (!t.empty() && iswspace(t.back())) t.pop_back();
    if (t.size() < 2) return;
    t.erase(std::remove(t.begin(), t.end(), L'|'), t.end());
    vector<wstring> v = RecentSearches();
    v.erase(std::remove_if(v.begin(), v.end(), [&](const wstring& x) { return !_wcsicmp(x.c_str(), t.c_str()); }), v.end());
    v.insert(v.begin(), t);
    if (v.size() > 8) v.resize(8);
    wstring s; for (auto& x : v) { if (!s.empty()) s += L"|"; s += x; }
    WritePrivateProfileStringW(L"Launcher", L"RecentSearches", s.c_str(), g_ini.c_str());
}
static bool RecentMenu() {   // Down in an empty search box
    vector<wstring> v = RecentSearches();
    if (v.empty()) return false;
    HMENU m = CreatePopupMenu();
    for (size_t k = 0; k < v.size(); k++) AppendMenuW(m, MF_STRING, 100 + k, v[k].c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 1, L"Clear recent searches");
    POINT p{g_searchRc.left, g_searchRc.bottom + S(4)}; ClientToScreen(g_hwnd, &p);
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    if (cmd == 1) WritePrivateProfileStringW(L"Launcher", L"RecentSearches", nullptr, g_ini.c_str());
    else if (cmd >= 100 && cmd < 100 + (int)v.size()) { SetWindowTextW(g_edit, v[cmd - 100].c_str()); SetFocus(g_edit); SendMessageW(g_edit, EM_SETSEL, v[cmd - 100].size(), v[cmd - 100].size()); }
    return true;
}
// ---- messages list (bell in the title bar)
static void NotesMenu(POINT sp) {
    HMENU m = CreatePopupMenu();
    if (g_notes.empty()) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"No messages yet");
    for (int k = (int)g_notes.size() - 1, n = 0; k >= 0 && n < 25; k--, n++) {
        tm lt; localtime_s(&lt, &g_notes[k].t);
        wchar_t b[16]; swprintf(b, 16, L"%02d:%02d   ", lt.tm_hour, lt.tm_min);
        wstring line = b + g_notes[k].text; if (line.size() > 110) line = line.substr(0, 107) + L"...";
        wstring esc; for (wchar_t ch : line) { esc += ch; if (ch == L'&') esc += L'&'; }
        AppendMenuW(m, MF_STRING | MF_GRAYED, 0, esc.c_str());
    }
    if (!g_notes.empty()) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); AppendMenuW(m, MF_STRING, 1, L"Clear messages"); }
    g_notesUnseen = 0;
    InvalidateRect(g_hwnd, nullptr, FALSE);
    int cmd = DarkMenu(m, sp.x, sp.y, true);
    DestroyMenu(m);
    if (cmd == 1) { g_notes.clear(); InvalidateRect(g_hwnd, nullptr, FALSE); }
}
// ---- per-monitor window size and UI size
static wstring MonKey() {
    MONITORINFOEXW mi; mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    wstring d = mi.szDevice; size_t p = d.find_last_of(L"\\.");
    return L"Monitor_" + (p == wstring::npos ? d : d.substr(p + 1));
}
static wstring g_lastMon;
static void SaveMonPrefs() {
    if (!g_hwnd || IsIconic(g_hwnd)) return;
    wchar_t b[64]; swprintf(b, 64, L"%d,%d,%d", g_winW, g_winH, g_uiScale);
    WritePrivateProfileStringW(L"Launcher", MonKey().c_str(), b, g_ini.c_str());
}
static void ApplyUiScale(int pct);
static void CheckMonitor() {   // moved to another screen: use what was set there last time
    wstring k = MonKey();
    if (k == g_lastMon) return;
    bool first = g_lastMon.empty();
    g_lastMon = k;
    if (first) return;
    int w = 0, h = 0, ui = 0;
    if (swscanf(IniStr(L"Launcher", k.c_str()).c_str(), L"%d,%d,%d", &w, &h, &ui) != 3) return;
    if (ui >= 80 && ui <= 140 && ui != g_uiScale) ApplyUiScale(ui);
    if (!IsZoomed(g_hwnd) && w >= 800 && h >= 500 && (w != g_winW || h != g_winH)) {
        g_winW = w; g_winH = h;
        SetWindowPos(g_hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}
// ---- small card while the library loads
static HWND StartCard() {
    WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"DieselStartCard";
    RegisterClassW(&wc);
    int w = S(330), h = S(110);
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    HWND card = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"", WS_POPUP,
                                (wa.left + wa.right - w) / 2, (wa.top + wa.bottom - h) / 2, w, h, nullptr, nullptr, wc.hInstance, nullptr);
    if (!card) return nullptr;
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC sdc = GetDC(nullptr), mdc = CreateCompatibleDC(sdc);
    HBITMAP dib = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mdc, dib);
    {
        Bitmap b(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        Graphics g(&b);
        g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(0, 0, 0, 0));
        SolidBrush bg(Color(245, 11, 11, 13)); FillRound(g, &bg, RectF(0, 0, (REAL)w, (REAL)h), (REAL)S(12));
        Pen bo(Color(60, 255, 255, 255), 1); GraphicsPath pp; RoundPath(pp, RectF(0.5f, 0.5f, w - 1.f, h - 1.f), (REAL)S(12)); g.DrawPath(&bo, &pp);
        DrawEmblem(g, (REAL)S(18), (h - S(70)) / 2.0f, (REAL)S(70));
        FontFamily ff(L"Segoe UI");
        Font big(&ff, (REAL)S(20), FontStyleBold, UnitPixel), small(&ff, (REAL)S(13), FontStyleRegular, UnitPixel);
        SolidBrush acc(Color(255, 0x9d, 0x8c, 0xff)), wh(Color(255, 235, 235, 240)), dim(Color(255, 130, 131, 138));
        g.DrawString(L"DIESEL", -1, &big, PointF((REAL)S(102), (REAL)S(30)), &acc);
        RectF m; g.MeasureString(L"DIESEL ", -1, &big, PointF(0, 0), &m);
        g.DrawString(L"LAUNCHER", -1, &big, PointF(S(102) + m.Width - S(4), (REAL)S(30)), &wh);
        g.DrawString(L"Loading your library...", -1, &small, PointF((REAL)S(103), (REAL)S(60)), &dim);
    }
    POINT src{0, 0}; SIZE sz{w, h}; BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(card, sdc, nullptr, &sz, mdc, &src, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, old); DeleteObject(dib); DeleteDC(mdc); ReleaseDC(nullptr, sdc);
    ShowWindow(card, SW_SHOWNOACTIVATE);
    return card;
}
// ---- library.ini / custom.ini: keep a backup, restore it if a file came back empty
static void BackupInis() {
    for (const wchar_t* n : {L"library.ini", L"custom.ini"}) {
        wstring f = g_dir + L"\\" + n, b = f + L".bak";
        WIN32_FILE_ATTRIBUTE_DATA fa{}, ba{};
        bool hasF = GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &fa) != 0, hasB = GetFileAttributesExW(b.c_str(), GetFileExInfoStandard, &ba) != 0;
        if (hasF && fa.nFileSizeLow == 0 && hasB && ba.nFileSizeLow > 0) CopyFileW(b.c_str(), f.c_str(), FALSE);   // damaged: take the backup
        else if (hasF && fa.nFileSizeLow > 0) CopyFileW(f.c_str(), b.c_str(), FALSE);
    }
}
// ---------------------------------------------------------------- full controller support
// Spatial focus: from the focused rectangle, find the closest control in the pressed direction.
static int SpatialPick(const vector<Hit>& hits, RECT cur, int dir, std::function<bool(const Hit&)> ok) {
    POINT c{(cur.left + cur.right) / 2, (cur.top + cur.bottom) / 2};
    int best = -1; double bestScore = 1e18;
    for (int i = 0; i < (int)hits.size(); i++) {
        const Hit& h = hits[i];
        if (!ok(h)) continue;
        const RECT& r = h.r;
        if (r.left == cur.left && r.top == cur.top && r.right == cur.right && r.bottom == cur.bottom) continue;
        bool inDir = dir == 1 ? r.bottom <= cur.top + 2 : dir == 2 ? r.top >= cur.bottom - 2 : dir == 3 ? r.right <= cur.left + 2 : r.left >= cur.right - 2;
        if (!inDir) continue;
        POINT p{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
        double dx = p.x - c.x, dy = p.y - c.y;
        double primary = dir <= 2 ? fabs(dy) : fabs(dx), second = dir <= 2 ? fabs(dx) : fabs(dy);
        bool overlap = dir <= 2 ? (r.left < cur.right && r.right > cur.left) : (r.top < cur.bottom && r.bottom > cur.top);
        double score = primary + (overlap ? second * 0.3 : second * 2.5);
        if (score < bestScore) { bestScore = score; best = i; }
    }
    return best;
}
static void DrawFocusRing(Graphics& g, RECT r) {
    REAL pw = (REAL)S(2.5), o = pw / 2 + 1;   // drawn on the element's own edge, not around it
    RectF rf((REAL)r.left - o, (REAL)r.top - o, (REAL)(r.right - r.left) + 2 * o, (REAL)(r.bottom - r.top) + 2 * o);
    Pen p(C(COL_ACCENT), pw);
    GraphicsPath path; RoundPath(path, rf, (REAL)S(4));
    g.DrawPath(&p, &path);
}

// ---- on-screen keyboard (for search, rename, API key, customize fields)
static const wchar_t* OSK_ROWS[4] = {L"1234567890", L"qwertyuiop", L"asdfghjkl'", L"zxcvbnm-.:"};
static const wchar_t* OSK_SPECIAL[5] = {L"⇧ Shift", L"Space", L"⌫", L"Clear", L"Done"};
static const float OSK_SPW[5] = {1.5f, 4.f, 1.5f, 1.5f, 1.5f};
static RectF OskKeyRect(int r, int c) {
    RECT cr; GetClientRect(g_osk.h, &cr);
    REAL pad = (REAL)S(16), gap = (REAL)S(6), kw = (cr.right - pad * 2 - gap * 9) / 10, kh = (REAL)S(44), top = (REAL)S(16);
    if (r < 4) return RectF(pad + c * (kw + gap), top + r * (kh + gap), kw, kh);
    REAL x = pad;
    for (int i = 0; i < c; i++) x += OSK_SPW[i] * kw + (OSK_SPW[i] - 1) * gap + gap;
    return RectF(x, top + 4 * (kh + gap), OSK_SPW[c] * kw + (OSK_SPW[c] - 1) * gap, kh);
}
static void OskClose() {
    if (g_osk.h) DestroyWindow(g_osk.h);
    HWND t = g_osk.target;
    g_osk = OskState();
    if (t) InvalidateRect(GetAncestor(t, GA_ROOT), nullptr, FALSE);
}
static void OskPress(int r, int c) {
    if (!g_osk.target) return;
    Snd(SND_CLICK);
    if (r < 4) {
        wchar_t ch = OSK_ROWS[r][c];
        if (g_osk.shift) ch = towupper(ch);
        SendMessageW(g_osk.target, WM_CHAR, ch, 1);
        if (g_osk.shift) g_osk.shift = false;
    } else if (c == 0) g_osk.shift = !g_osk.shift;
    else if (c == 1) SendMessageW(g_osk.target, WM_CHAR, L' ', 1);
    else if (c == 2) SendMessageW(g_osk.target, WM_CHAR, VK_BACK, 1);
    else if (c == 3) SetWindowTextW(g_osk.target, L"");
    else { OskClose(); return; }
    InvalidateRect(g_osk.h, nullptr, FALSE);
}
static LRESULT CALLBACK OskProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT cr; GetClientRect(h, &cr);
        HDC mem = CreateCompatibleDC(dc); HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right, cr.bottom); HGDIOBJ old = SelectObject(mem, bmp);
        {
            Graphics g(mem);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
            SolidBrush bg(C(Shade(COL_TITLE, 8))); g.FillRectangle(&bg, 0, 0, cr.right, cr.bottom);
            Pen bp(C(COL_ACCENT, 120), 1); g.DrawRectangle(&bp, 0, 0, cr.right - 1, cr.bottom - 1);
            for (int r = 0; r < 5; r++) for (int c = 0; c < (r < 4 ? 10 : 5); c++) {
                RectF k = OskKeyRect(r, c);
                bool foc = r == g_osk.r && c == g_osk.c, hov = r == g_osk.hovR && c == g_osk.hovC;
                bool on = r == 4 && c == 0 && g_osk.shift;
                SolidBrush kb(foc ? C(COL_ACCENT) : C(0xffffff, on ? 60 : hov ? 40 : 18));
                FillRound(g, &kb, k, (REAL)S(5));
                wstring t = r < 4 ? wstring(1, g_osk.shift ? towupper(OSK_ROWS[r][c]) : OSK_ROWS[r][c]) : OSK_SPECIAL[c];
                DrawText(g, t, r < 4 ? fHead : fInfo, C(0xffffff), k, StringAlignmentCenter);
            }
            DrawText(g, L"A type   B delete   X space   Y shift   ☰ done", fInfo, C(COL_DIM),
                     RectF(0, (REAL)(cr.bottom - S(28)), (REAL)cr.right, (REAL)S(24)), StringAlignmentCenter);
        }
        BitBlt(dc, 0, 0, cr.right, cr.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int hr = -1, hc = -1;
        for (int r = 0; r < 5; r++) for (int c = 0; c < (r < 4 ? 10 : 5); c++) {
            RectF k = OskKeyRect(r, c);
            if (k.Contains((REAL)p.x, (REAL)p.y)) { hr = r; hc = c; }
        }
        if (hr != g_osk.hovR || hc != g_osk.hovC) { g_osk.hovR = hr; g_osk.hovC = hc; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_LBUTTONUP: if (g_osk.hovR >= 0) OskPress(g_osk.hovR, g_osk.hovC); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void OskOpen(HWND target) {
    if (!target) return;
    if (g_osk.h) OskClose();
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc{}; wc.style = CS_DROPSHADOW; wc.lpfnWndProc = OskProc; wc.hInstance = hi;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"DieselKeyboard";
        RegisterClassW(&wc); reg = true;
    }
    HWND root = GetAncestor(target, GA_ROOT);
    RECT rr; GetWindowRect(root, &rr);
    int w = S(680), h = S(16) * 2 + S(44) * 5 + S(6) * 4 + S(30);
    int x = rr.left + (rr.right - rr.left - w) / 2, y = rr.bottom - h - S(24);
    MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST), &mi);
    y = std::min(y, (int)mi.rcWork.bottom - h); x = std::max((int)mi.rcWork.left, std::min(x, (int)mi.rcWork.right - w));
    g_osk = OskState();
    g_osk.target = target; g_osk.r = 1; g_osk.c = 0;
    g_osk.h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"DieselKeyboard", L"", WS_POPUP, x, y, w, h, root, nullptr, hi, nullptr);
    int corner = 2; DwmSetWindowAttribute(g_osk.h, 33, &corner, sizeof(corner));
    ShowWindow(g_osk.h, SW_SHOWNOACTIVATE);
    SetFocus(target);
    SendMessageW(target, EM_SETSEL, (WPARAM)GetWindowTextLengthW(target), (LPARAM)GetWindowTextLengthW(target));
}
static void OskPad(int dir, WORD pressed) {
    if (dir) {
        int r = g_osk.r, c = g_osk.c;
        auto cx = [](int rr, int cc) { RectF k = OskKeyRect(rr, cc); return k.X + k.Width / 2; };
        if (dir == 3) c = std::max(0, c - 1);
        else if (dir == 4) c = std::min(r < 4 ? 9 : 4, c + 1);
        else {
            int nr = std::max(0, std::min(4, r + (dir == 1 ? -1 : 1)));
            if (nr != r) {   // keep the column visually
                REAL x = cx(r, c); int best = 0; REAL bd = 1e9f;
                for (int k = 0; k < (nr < 4 ? 10 : 5); k++) { REAL d = fabsf(cx(nr, k) - x); if (d < bd) { bd = d; best = k; } }
                r = nr; c = best;
            }
        }
        if (r != g_osk.r || c != g_osk.c) { g_osk.r = r; g_osk.c = c; Snd(SND_HOVER); InvalidateRect(g_osk.h, nullptr, FALSE); }
    }
    if (pressed & 0x1000) OskPress(g_osk.r, g_osk.c);
    if (pressed & 0x2000) { if (GetWindowTextLengthW(g_osk.target) == 0) OskClose(); else OskPress(4, 2); }
    if (pressed & 0x4000) OskPress(4, 1);
    if (pressed & 0x8000) OskPress(4, 0);
    if (pressed & 0x0010) OskClose();
}

// ---- dark confirm (replaces Windows message boxes, works with the controller)
static bool DarkConfirm(const wstring& text, const wstring& yes, const wchar_t* key) {
    wstring nk = key ? wstring(L"NoAsk_") + key : L"";
    if (key && IniInt(L"Launcher", nk.c_str(), 0)) return true;
    HMENU m = CreatePopupMenu();
    size_t a = 0;
    while (a <= text.size()) {
        size_t b = text.find(L'\n', a); if (b == wstring::npos) b = text.size();
        wstring line = text.substr(a, b - a);
        if (!line.empty()) {
            wstring esc; for (wchar_t ch : line) { esc += ch; if (ch == L'&') esc += L'&'; }
            AppendMenuW(m, MF_STRING | MF_GRAYED, 0, esc.c_str());
        }
        a = b + 1;
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 1, yes.c_str());
    if (key) AppendMenuW(m, MF_STRING, 3, (yes + L", and don't ask again").c_str());
    AppendMenuW(m, MF_STRING, 2, L"Cancel");
    HWND fg = GetForegroundWindow();
    RECT r; GetWindowRect(fg && (fg == g_hwnd || fg == g_st.wnd || fg == g_cz.wnd) ? fg : g_hwnd, &r);
    int cmd = DarkMenu(m, (r.left + r.right) / 2 - S(150), (r.top + r.bottom) / 2 - S(80), false);
    DestroyMenu(m);
    if (cmd == 3) WritePrivateProfileStringW(L"Launcher", nk.c_str(), L"1", g_ini.c_str());
    return cmd == 1 || cmd == 3;
}

// ---- main window
static bool FindFocusRect(RECT& out) {
    for (auto& h : g_hits) {
        if (h.t != g_hovT || h.idx != g_hovI) continue;
        if ((h.t == H_TILE || h.t == H_SIDE) && h.slot != g_hovSlot) continue;
        out = h.r; return true;
    }
    return false;
}
static void FocusHit(const Hit& h) {
    if (h.t == H_TILE || h.t == H_COLCARD) {
        for (int r = 0; r < (int)g_nav.size(); r++) for (int c = 0; c < (int)g_nav[r].size(); c++) {
            const NavCell& n = g_nav[r][c];
            if ((h.t == H_TILE && n.kind == 0 && n.slot == h.slot) || (h.t == H_COLCARD && n.kind == 1 && n.idx == h.idx)) { g_navR = r; g_navC = c; NavFocus(); return; }
        }
    }
    g_hovT = h.t; g_hovI = h.idx; g_hovSlot = h.slot;
    Snd(SND_HOVER);
    Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static bool PadFocusable(const Hit& h) {
    if (g_homeEdit) return h.t == H_HEDIT && h.idx != HE(9, 0) && h.idx != HE(99, 0) && h.idx / 10000 != 10;
    if (g_achOpen) return h.t == H_ACHCLOSE;
    if (g_artOpen) return h.t == H_ARTITEM || h.t == H_ARTTAB || h.t == H_ARTCLOSE;
    if (g_sortOpen) return h.t == H_SORTITEM;
    if (g_viewOpen) return h.t == H_VIEWITEM;
    if (g_fltOpen) return h.t == H_FLTCHIP;
    switch (h.t) {
    case H_NONE: case H_ACHBG: case H_ACHPANEL: case H_LOGO: case H_LOGO_SIZE: case H_LOGOZONE: case H_LOGOADJ: return false;
    default: return true;
    }
}
static void SideNav(int d) {
    if (g_sideRows.empty()) return;
    int k = g_hovT == H_SIDE ? g_hovSlot : g_hovI;
    k = std::max(0, std::min((int)g_sideRows.size() - 1, k + d));
    SideRow& r = g_sideRows[k];
    if (r.header) { g_hovT = H_SIDE_HDR; g_hovI = k; g_hovSlot = 0; }
    else { g_hovT = H_SIDE; g_hovI = r.gi; g_hovSlot = k; }
    int rh = (int)((g_sideCovers ? S(32) : S(28)) * (g_sideRowMode == 0 ? 0.82 : g_sideRowMode == 2 ? 1.25 : 1.0)), hh = S(32), y = 0;   // keep it visible
    for (int i = 0; i < k; i++) y += g_sideRows[i].header ? hh : rh;
    RECT cr; GetClientRect(g_hwnd, &cr);
    int listH = cr.bottom - (TB() + S(8)), h = r.header ? hh : rh;
    if (y < g_sideScroll) g_sideScroll = y;
    else if (y + h > g_sideScroll + listH) g_sideScroll = y + h - listH;
    Snd(SND_HOVER);
    Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void MainPadDir(int dir) {
    if (g_achOpen) { if (dir == 1 || dir == 2) AchFocusMove(dir == 1 ? -1 : 1); return; }
    int dx = dir == 3 ? -1 : dir == 4 ? 1 : 0, dy = dir == 1 ? -1 : dir == 2 ? 1 : 0;
    if (g_hovT == H_SLIDER && dx) { SetPerRow(g_perRow + dx); return; }
    if ((g_hovT == H_SIDE || g_hovT == H_SIDE_HDR) && dy) { SideNav(dy); return; }
    bool panel = g_fltOpen || g_viewOpen || g_sortOpen || g_artOpen || g_homeEdit;
    if (g_homeEdit && g_hovT != H_HEDIT) { for (auto& h : g_hits) if (h.t == H_HEDIT && h.idx == HE(9, 1)) { FocusHit(h); return; } }
    if (!panel && !g_detail && (g_hovT == H_TILE || g_hovT == H_COLCARD || g_hovT == H_ADD_SHELF) && g_navR >= 0) {
        int r0 = g_navR, c0 = g_navC;
        NavMove(dx, dy);
        if (g_navR != r0 || g_navC != c0) return;   // moved inside the grid
    } else if (!panel && !g_detail && g_hovT == H_NONE) { NavMove(0, 0); return; }
    RECT cur;
    if (!FindFocusRect(cur)) {
        if (g_detail) { for (auto& h : g_hits) if (h.t == H_PLAY) { FocusHit(h); return; } }
        RECT cr; GetClientRect(g_hwnd, &cr); cur = {cr.right / 2, cr.bottom / 2, cr.right / 2 + 1, cr.bottom / 2 + 1};
    }
    int k = SpatialPick(g_hits, cur, dir, PadFocusable);
    if (k >= 0) FocusHit(g_hits[k]);
}
static int FocusGame() {
    if (g_hovT == H_TILE || g_hovT == H_SIDE) return g_hovI;
    if (g_detail) return g_sel;
    return -1;
}
static void MainPadA() {
    if (g_achOpen) return;
    if (g_hovT == H_TILE) { if (!g_pendingCol.empty()) SelectClick(g_hovI, false); else ShowGame(g_hovI); return; }
    if (g_hovT == H_COLCARD) { OpenCard(g_hovI); return; }
    if (g_hovT == H_HERO) { if (g_hovI >= 0) ShowGame(g_hovI); return; }
    if (g_hovT == H_SEARCH) { OskOpen(g_edit); return; }
    if (g_hovT == H_SLIDER) return;
    RECT r;
    if (g_hovT != H_NONE && FindFocusRect(r)) { DoClick(g_hovT, g_hovI); return; }
    if (g_detail) DoClick(H_PLAY, -1); else NavMove(0, 0);
}
static void HideKey() {   // Del: hide (or show again) the selected / focused game
    if (!g_selSet.empty()) { vector<int> v(g_selSet.begin(), g_selSet.end()); for (int gi : v) SetHidden(gi, g_viewMode != V_HIDDEN); ClearSelection(); return; }
    int gi = g_detail ? g_sel : (g_hovT == H_TILE || g_hovT == H_SIDE) ? g_hovI : -1;
    if (gi >= 0) SetHidden(gi, !g_games[gi].hidden);
}
static void MainPadB() {
    if (g_homeEdit) { g_homeEdit = false; g_hovT = H_NONE; Snd(SND_BACK); InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_artOpen) { g_artOpen = false; ArtFree(); InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_sortOpen) { g_sortOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_viewOpen) { g_viewOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_fltOpen) { g_fltOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_achOpen) { g_achOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_detail) { ShowLibrary(); if (g_navR >= 0) NavFocus(false); return; }
    if (!g_selSet.empty() || !g_pendingCol.empty()) { g_pendingCol.clear(); ClearSelection(); return; }
    if (g_hovT != H_TILE && g_hovT != H_COLCARD && g_navR >= 0) { NavFocus(false); return; }   // back into the grid
    if (g_viewMode != V_HOME) { SetView(g_viewMode == V_COL || g_viewMode == V_FAV ? V_COLLECTIONS : V_HOME, L""); g_navR = -1; g_hovT = H_NONE; }
}
static void MainPadX() {
    RECT r; POINT p;
    bool have = FindFocusRect(r);
    p = have ? POINT{r.left, r.bottom + S(4)} : POINT{S(200), S(200)};
    ClientToScreen(g_hwnd, &p);
    if (!g_selSet.empty() && !g_detail) { BulkMenu(p); return; }
    if (g_hovT == H_COLCARD) { CardMenu(g_hovI, p); return; }
    if (g_hovT == H_SIDE) { GameMenu(g_hovI, p, false); return; }
    if (g_hovT == H_TOOL && g_detail) { ToolMenu(g_sel, g_hovI, p); return; }
    NavMenu();
}
static void MainPadY() {
    if (!g_pendingCol.empty()) { if (!g_selSet.empty()) BulkAction(7); return; }
    int gi = FocusGame();
    if (gi >= 0) SetFav(gi, !g_games[gi].fav);
}
static void CycleView(int d) {
    vector<std::pair<int, wstring>> v = {{V_HOME, L""}, {V_ALL, L""}, {V_COLLECTIONS, L""}, {V_FAV, L""}, {V_INSTALLED, L""}};
    for (auto& c : g_collections) v.push_back({V_COL, c});
    v.push_back({V_HIDDEN, L""});
    int cur = 0;
    for (int i = 0; i < (int)v.size(); i++) if (v[i].first == g_viewMode && (g_viewMode != V_COL || !_wcsicmp(v[i].second.c_str(), g_viewCol.c_str()))) cur = i;
    int n = (cur + d + (int)v.size()) % (int)v.size();
    SetView(v[n].first, v[n].second);
    g_navR = -1; g_hovT = H_NONE;
    Snd(SND_CLICK);
}

// ---- settings window
static void StSliderStep(int id, int d) {
    switch (id) {
    case ST_SL_DIM: g_bgDim = std::max(0, std::min(95, g_bgDim + d * 5)); SaveInt(L"BackgroundDim", g_bgDim); break;
    case ST_SL_BLUR: g_bgBlur = std::max(0, std::min(10, g_bgBlur + d)); SaveInt(L"BackgroundBlur", g_bgBlur); break;
    case ST_SL_UI: g_uiPending = std::max(80, std::min(140, g_uiPending + d * 5)); break;
    case ST_SL_ROW: SetPerRow(g_perRow + d); break;
    case ST_SL_GAP: g_gapPx = std::max(4, std::min(48, g_gapPx + d * 2)); SaveInt(L"CoverSpacing", g_gapPx); break;
    case ST_SL_SIDEW: g_sideW = std::max(200, std::min(400, g_sideW + d * 10)); SaveInt(L"SidebarWidth", g_sideW); g_searchRc = {}; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_SL_TEXT: g_textPct = std::max(85, std::min(130, g_textPct + d * 5)); SaveInt(L"TextSize", g_textPct); CreateFonts(); g_searchRc = {}; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_SL_TB: g_tbPx = std::max(30, std::min(56, g_tbPx + d * 2)); SaveInt(L"TitleBarHeight", g_tbPx); g_searchRc = {}; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_SL_SCROLL: g_scrollPct = std::max(50, std::min(200, g_scrollPct + d * 10)); SaveInt(L"ScrollSpeed", g_scrollPct); break;
    case ST_SL_HUE: case ST_SL_SAT: case ST_SL_VAL: {
        double h, sa, va; RgbToHsv(CeColor(g_ceTarget), h, sa, va);
        if (id == ST_SL_HUE) CeSet(0, fmod(h + d * 5 + 360, 360)); else if (id == ST_SL_SAT) CeSet(1, std::max(0.0, std::min(1.0, sa + d * 0.05))); else CeSet(2, std::max(0.0, std::min(1.0, va + d * 0.05)));
        ColoursChanged(true); break;
    }
    case ST_SL_VOL: g_sndVol = std::max(0, std::min(100, g_sndVol + d * 5)); SaveInt(L"SoundVolume", g_sndVol); BuildSounds(); { bool k = g_sndClick; g_sndClick = true; Snd(SND_CLICK); g_sndClick = k; } break;
    }
    StRefreshAll();
}
static void StPad(int dir, WORD pressed) {
    if (!g_st.hov) g_st.hov = 1000 + g_st.page;
    if (dir) {
        bool slider = g_st.hov >= ST_SL_DIM && g_st.hov <= ST_SL_SCROLL;
        if (slider && (dir == 3 || dir == 4)) StSliderStep(g_st.hov, dir == 4 ? 1 : -1);
        else {
            RECT cur{0, 0, 0, 0};
            for (auto& h : g_st.hits) if (h.idx == g_st.hov) cur = h.r;
            int k = SpatialPick(g_st.hits, cur, dir, [](const Hit&) { return true; });
            if (k >= 0) {
                g_st.hov = g_st.hits[k].idx; Snd(SND_HOVER);
                const RECT& r = g_st.hits[k].r;   // scroll the page so the picked item is visible
                if (r.left >= g_st.clipL && g_st.hov != ST_B_CLOSE_ID && !(g_st.hov >= 1000 && g_st.hov < 1100)) {
                    if (r.top < g_st.clipT) g_st.scroll = std::max(0, (int)(g_st.scroll - (g_st.clipT - r.top) - S(16)));
                    else if (r.bottom > g_st.clipB) g_st.scroll = std::min(g_st.maxScroll, (int)(g_st.scroll + (r.bottom - g_st.clipB) + S(16)));
                }
            }
        }
        InvalidateRect(g_st.wnd, nullptr, FALSE);
    }
    if (pressed & 0x1000) { int id = g_st.hov; if (!(id >= ST_SL_DIM && id <= ST_SL_SCROLL)) StClick(id); }
    if (pressed & 0x2000) { DestroyWindow(g_st.wnd); return; }
    if (pressed & 0x0300) {   // LB / RB: previous / next page
        int d = (pressed & 0x0200) ? 1 : -1;
        int k = 0; while (k < NAV_N && NAV_ORD[k] != g_st.page) k++;
        g_st.page = NAV_ORD[(k + d + NAV_N) % NAV_N]; g_st.scroll = 0; StAnimStart();
        g_st.hov = 1000 + g_st.page;
        Snd(SND_CLICK);
        InvalidateRect(g_st.wnd, nullptr, FALSE);
    }
}
// ---- customize window
static void CzPad(int dir, WORD pressed) {
    if (!g_cz.hov) g_cz.hov = g_cz.tab == 0 ? 900 : g_cz.tab == 1 ? CZ_CHG0 : CZ_LANCH0 + 6;
    if ((pressed & 0x0100) || (pressed & 0x0200)) {   // LB / RB: tabs
        int t = (g_cz.tab + ((pressed & 0x0200) ? 1 : 2)) % 3;
        if (t == 2 && !Exists(CzEffPath(2))) t = (t + ((pressed & 0x0200) ? 1 : 2)) % 3;
        CzSetTab(t); Snd(SND_HOVER); return;
    }
    if (dir) {
        RECT cur{0, 0, 0, 0};
        for (auto& h : g_cz.hits) if (h.idx == g_cz.hov) cur = h.r;
        int k = SpatialPick(g_cz.hits, cur, dir, [](const Hit& x) { return !(x.idx >= 9100 && x.idx < 9103) && x.idx != CZ_LBANNER; });
        if (k >= 0) { g_cz.hov = g_cz.hits[k].idx; Snd(SND_HOVER); InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    }
    if (pressed & 0x1000) CzClick(g_cz.hov);
    if (pressed & 0x8000) { CzSave(); CzClose(1); return; }   // Y: save
    if (pressed & 0x2000) CzClose(2);                         // B: cancel
}

static void PadPoll() {
    if (g_padActive) {   // the mouse moved (over any of our windows or elsewhere): pointer back, hints off
        POINT cp; GetCursorPos(&cp);
        if (abs(cp.x - g_padCur.x) > 2 || abs(cp.y - g_padCur.y) > 2) { g_padActive = false; SetCursor(LoadCursor(nullptr, IDC_ARROW)); InvalidateRect(g_hwnd, nullptr, FALSE); }
    }
    if (!g_xget) return;
    auto setConnected = [](bool c) { if (c != g_padConnected) { g_padConnected = c; if (!c) g_padActive = false; InvalidateRect(g_hwnd, nullptr, FALSE); } };
    static WORD prev = 0; static int heldDir = 0; static ULONGLONG nextRepeat = 0;
    static ULONGLONG lastScan = 0; static int pad = -1; static bool trigPrev[2] = {false, false};
    {   // another program (a game) is in front: don't touch XInput at all; buttons held now don't count later
        DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid != GetCurrentProcessId()) { prev = 0xFFFF; heldDir = 0; trigPrev[0] = trigPrev[1] = true; return; }
    }
    XState st{};
    if (pad < 0) {   // look for a controller now and then
        if (GetTickCount64() - lastScan < 1500) return;
        lastScan = GetTickCount64();
        for (int i = 0; i < 4; i++) if (g_xget(i, &st) == ERROR_SUCCESS) { pad = i; break; }
        if (pad < 0) return;
        setConnected(true);
    }
    if (g_xget(pad, &st) != ERROR_SUCCESS) { pad = -1; prev = 0; heldDir = 0; setConnected(false); return; }
    g_padIdx = pad;
    WORD b = st.pad.buttons, pressed = b & ~prev;
    prev = b;
    int dir = 0;   // 1 up, 2 down, 3 left, 4 right
    const int dz = 16000;
    if ((b & 0x0001) || st.pad.ly > dz) dir = 1;
    else if ((b & 0x0002) || st.pad.ly < -dz) dir = 2;
    else if ((b & 0x0004) || st.pad.lx < -dz) dir = 3;
    else if ((b & 0x0008) || st.pad.lx > dz) dir = 4;
    ULONGLONG now = GetTickCount64();
    bool fire = false;
    if (dir && dir != heldDir) { fire = true; nextRepeat = now + 380; }
    else if (dir && now >= nextRepeat) { fire = true; nextRepeat = now + 95; }
    heldDir = dir;
    int fdir = fire ? dir : 0;
    bool lt = st.pad.lt > 128, rt = st.pad.rt > 128;
    bool ltPress = lt && !trigPrev[0], rtPress = rt && !trigPrev[1];
    trigPrev[0] = lt; trigPrev[1] = rt;

    HWND fg = GetForegroundWindow();
    bool ours = fg == g_hwnd || (g_st.wnd && fg == g_st.wnd) || (g_cz.wnd && fg == g_cz.wnd) || (g_ibWnd && fg == g_ibWnd) || (g_spl.h && fg == g_spl.h);
    if (!ours) { heldDir = 0; return; }   // never react while a game (or anything else) is in front
    bool any = fdir || pressed || ltPress || rtPress || abs(st.pad.ry) > 9000;
    if (any && !g_padActive) { g_padActive = true; GetCursorPos(&g_padCur); SetCursor(nullptr); InvalidateRect(g_hwnd, nullptr, FALSE); }   // show button hints, hide the pointer

    if (g_spl.h && fg == g_spl.h) { if (pressed & 0x3000) SplashClose(); return; }
    if (g_osk.h) { OskPad(fdir, pressed); return; }
    static const WPARAM dirKey[5] = {0, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT};
    if (!g_menuDone) {   // dark menus (also confirm dialogs) from any window
        if (fdir) MenuKey(dirKey[fdir]);
        if (pressed & 0x1000) MenuKey(VK_RETURN);
        if (pressed & 0x2000) MenuKey(VK_ESCAPE);
        return;
    }
    if (g_ibWnd && fg == g_ibWnd) {   // rename / new collection / API key box
        if (pressed & 0x1000) OskOpen(g_ibEdit);
        if (pressed & (0x8000 | 0x0010)) PostMessageW(g_ibWnd, WM_COMMAND, IDOK, 0);
        if (pressed & 0x2000) PostMessageW(g_ibWnd, WM_COMMAND, IDCANCEL, 0);
        return;
    }
    if (g_st.wnd && fg == g_st.wnd) { StPad(fdir, pressed); return; }
    if (g_cz.wnd && fg == g_cz.wnd) { CzPad(fdir, pressed); return; }
    if (fg != g_hwnd) return;

    if (g_logoEdit) {
        if (pressed & 0x1000) EndLogoEdit(1);
        if (pressed & 0x2000) EndLogoEdit(0);
        if (fdir == 1) LogoNudge(0, -8, 1); else if (fdir == 2) LogoNudge(0, 8, 1); else if (fdir == 3) LogoNudge(-8, 0, 1); else if (fdir == 4) LogoNudge(8, 0, 1);
        if (pressed & 0x0100) LogoNudge(0, 0, 1 / 1.06);
        if (pressed & 0x0200) LogoNudge(0, 0, 1.06);
        if (pressed & 0x4000) SetLogoAnchor(g_eAnchor < 0 ? 0 : g_eAnchor >= 8 ? -1 : g_eAnchor + 1);   // X: next anchor
        return;
    }
    if (g_bp) { BpPad(fdir, pressed, ltPress, rtPress); return; }
    if (fdir) MainPadDir(fdir);
    if (pressed & 0x1000) MainPadA();
    if (pressed & 0x2000) MainPadB();
    if (pressed & 0x4000) MainPadX();
    if (pressed & 0x8000) MainPadY();
    if (g_homeEdit && (pressed & 0x0300)) {   // Edit Home: LB / RB move the focused row up / down
        int act = g_hovT == H_HEDIT ? g_hovI / 10000 : 0, n = g_hovT == H_HEDIT ? g_hovI % 10000 : -1;
        if (act >= 1 && act <= 6 && n >= 0) {
            int to = n + ((pressed & 0x0100) ? -1 : 1);
            if (to >= 0 && to < (int)g_shelves.size()) { HomeEditMove(n, to); g_hovI = HE(act == 4 && to == 0 ? 5 : act == 5 && to == (int)g_shelves.size() - 1 ? 4 : act, to); }
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        return;
    }
    if (pressed & 0x0100) { if (g_detail) StepGame(-1); else CycleView(-1); }   // LB
    if (pressed & 0x0200) { if (g_detail) StepGame(1); else CycleView(1); }     // RB
    if (ltPress && !g_detail) NavKey(VK_PRIOR);                                // LT / RT: page up / down
    if (rtPress && !g_detail) NavKey(VK_NEXT);
    if (abs(st.pad.ry) > 9000 && !g_detail && !g_achOpen) {                     // right stick: scroll
        g_gridScroll = std::max(0, std::min(g_gridMax, g_gridScroll - st.pad.ry * S(36) / 32767));
        Animate();
    }
    if (pressed & 0x0020) {                                                    // View / Back: filters, or launch profiles on a game page
        if (g_detail && g_sel >= 0) { RECT r; POINT p{S(260), TB() + S(300)}; for (auto& h : g_hits) if (h.t == H_PLAY) { r = h.r; p = {r.left, r.bottom + S(4)}; } ClientToScreen(g_hwnd, &p); PlayMenu(g_sel, p); }
        else { g_viewOpen = false; g_fltOpen = !g_fltOpen; InvalidateRect(g_hwnd, nullptr, FALSE); }
    }
    if (pressed & 0x0010) {                                                    // Menu / Start: launcher menu
        RECT r; GetClientRect(g_hwnd, &r);
        POINT p{r.right - S(46) * 3, TB()}; ClientToScreen(g_hwnd, &p);
        SettingsMenu(p);
    }
}
