// Diesel Launcher - dark popup menus, Epic, SteamGridDB, tray, tools, game menu
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- dark popup menus (replace the Windows ones)
// Menus are still built with AppendMenu; DarkMenu() reads the HMENU and shows it in our own style.
struct MItem { wstring text; int id = 0; bool sep = false, checked = false, disabled = false; vector<MItem> sub; };
struct MLevel { HWND h = nullptr; vector<MItem>* items = nullptr; int hot = -1, w = 0, hgt = 0; vector<RECT> rows; vector<char> subLeft; };
static vector<MLevel> g_menu;
static int g_menuResult = 0;

static vector<MItem> MenuFromHandle(HMENU m) {
    vector<MItem> out;
    int n = GetMenuItemCount(m);
    for (int i = 0; i < n; i++) {
        wchar_t buf[256] = L"";
        MENUITEMINFOW mi{sizeof(mi)};
        mi.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
        mi.dwTypeData = buf; mi.cch = 255;
        if (!GetMenuItemInfoW(m, i, TRUE, &mi)) continue;
        MItem it;
        if (mi.fType & MFT_SEPARATOR) it.sep = true;
        else {
            wstring t = buf, r;
            for (size_t k = 0; k < t.size(); k++) {   // "&&" -> "&", single "&" is a mnemonic marker
                if (t[k] == L'&') { if (k + 1 < t.size() && t[k + 1] == L'&') { r += L'&'; k++; } }
                else r += t[k];
            }
            it.text = r; it.id = (int)mi.wID;
            it.checked = (mi.fState & MFS_CHECKED) != 0;
            it.disabled = (mi.fState & MFS_DISABLED) != 0;
            if (mi.hSubMenu) it.sub = MenuFromHandle(mi.hSubMenu);
        }
        out.push_back(it);
    }
    return out;
}
static bool MenuSelectable(const MItem& it) { return !it.sep && !it.disabled; }
static void MenuCloseFrom(size_t level) {
    while (g_menu.size() > level) { DestroyWindow(g_menu.back().h); g_menu.pop_back(); }
}
static int MenuWidth(const vector<MItem>& items) {
    HDC dc = GetDC(nullptr);
    int textW = 0;
    {
        Graphics g(dc);
        for (auto& it : items) if (!it.sep) {   // "Name\tKey": the key is shown on the right
            size_t t = it.text.find(L'\t');
            wstring a = it.text.substr(0, t), k = t == wstring::npos ? L"" : it.text.substr(t + 1);
            RectF b; g.MeasureString(a.c_str(), -1, fItem, PointF(0, 0), &b);
            RectF kb; if (!k.empty()) g.MeasureString(k.c_str(), -1, fInfo, PointF(0, 0), &kb);
            textW = std::max(textW, (int)(b.Width + (k.empty() ? 0 : kb.Width + S(28))));
        }
    }
    ReleaseDC(nullptr, dc);
    return std::max(S(190), textW + S(36) + S(40));
}
static void MenuOpen(vector<MItem>* items, int x, int y, bool alignRight, const RECT* parentWnd) {
    MLevel L; L.items = items;
    L.w = MenuWidth(*items);
    int y0 = S(6);
    for (auto& it : *items) {
        int h = it.sep ? S(9) : S(30);
        L.rows.push_back({S(5), y0, L.w - S(5), y0 + h});
        y0 += h;
    }
    L.hgt = y0 + S(6);
    // keep it on screen
    HMONITOR mon = MonitorFromPoint(POINT{x, y}, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;
    if (alignRight) x -= L.w;
    if (parentWnd && x + L.w > wa.right) x = parentWnd->left - L.w + S(4);
    x = std::max((int)wa.left, std::min(x, (int)wa.right - L.w));
    if (y + L.hgt > wa.bottom) y = parentWnd ? wa.bottom - L.hgt : y - L.hgt;
    y = std::max((int)wa.top, y);
    // which way will each submenu open? (same rule as below when it is opened) -> arrow direction
    for (auto& it : *items) {
        bool left = false;
        if (!it.sub.empty()) left = (x + L.w - S(4)) + MenuWidth(it.sub) > wa.right;
        L.subLeft.push_back(left);
    }
    L.h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"DieselMenu", L"", WS_POPUP,
                          x, y, L.w, L.hgt, g_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetWindowLongPtrW(L.h, GWLP_USERDATA, (LONG_PTR)g_menu.size());
    int corner = 3;   // Windows 11: small rounded corners (ignored on Windows 10)
    DwmSetWindowAttribute(L.h, 33, &corner, sizeof(corner));
    COLORREF mb = CR(Shade(COL_SIDE, 30));
    DwmSetWindowAttribute(L.h, 34, &mb, sizeof(mb));
    g_menu.push_back(L);
    ShowWindow(L.h, SW_SHOWNOACTIVATE);
}
static void MenuOpenSub(size_t level, int idx, bool selectFirst) {
    MLevel& L = g_menu[level];
    MItem& it = (*L.items)[idx];
    if (it.sub.empty() || it.disabled) return;
    MenuCloseFrom(level + 1);
    RECT wr; GetWindowRect(L.h, &wr);
    MenuOpen(&it.sub, wr.right - S(4), wr.top + L.rows[idx].top - S(6), false, &wr);
    if (selectFirst) {
        MLevel& C2 = g_menu.back();
        for (int k = 0; k < (int)C2.items->size(); k++) if (MenuSelectable((*C2.items)[k])) { C2.hot = k; break; }
        InvalidateRect(C2.h, nullptr, FALSE);
    }
}
static void MenuActivate(size_t level, int idx) {
    if (idx < 0) return;
    MItem& it = (*g_menu[level].items)[idx];
    if (!MenuSelectable(it)) return;
    if (!it.sub.empty()) { MenuOpenSub(level, idx, true); return; }
    Snd(SND_CLICK);
    g_menuResult = it.id; g_menuDone = true;
}
static void MenuPaint(HWND h, HDC hdc) {
    size_t level = (size_t)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (level >= g_menu.size()) return;
    MLevel& L = g_menu[level];
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, L.w, L.hgt);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        SolidBrush bg(C(Shade(COL_SIDE, 8)));
        g.FillRectangle(&bg, 0, 0, L.w, L.hgt);
        Pen border(C(0xffffff, 26), 1);
        g.DrawRectangle(&border, 0, 0, L.w - 1, L.hgt - 1);
        int ar = (COL_ACCENT >> 16) & 255, ag = (COL_ACCENT >> 8) & 255, ab = COL_ACCENT & 255;
        DWORD hotText = (ar * 299 + ag * 587 + ab * 114) / 1000 > 150 ? 0x101214 : 0xffffff;
        for (int k = 0; k < (int)L.items->size(); k++) {
            MItem& it = (*L.items)[k];
            RECT r = L.rows[k];
            if (it.sep) {
                Pen p(C(0xffffff, 22), 1);
                g.DrawLine(&p, (INT)(r.left + S(8)), (INT)((r.top + r.bottom) / 2), (INT)(r.right - S(8)), (INT)((r.top + r.bottom) / 2));
                continue;
            }
            bool hot = k == L.hot && !it.disabled;
            bool open = level + 1 < g_menu.size() && g_menu[level + 1].items == &it.sub;
            if (hot || open) {
                SolidBrush hb(hot ? C(COL_ACCENT, 230) : C(0xffffff, 22));
                FillRound(g, &hb, RectF((REAL)r.left, (REAL)r.top + 1, (REAL)(r.right - r.left), (REAL)(r.bottom - r.top - 2)), (REAL)S(4));
            }
            DWORD col = it.disabled ? (it.id == 0 ? COL_TEXT : 0x62656b) : hot ? hotText : COL_TEXT;
            if (it.checked) {
                Pen cp(C(hot ? hotText : COL_ACCENT), (REAL)std::max(1, S(2)));
                REAL cx = (REAL)(r.left + S(15)), cy = (REAL)(r.top + r.bottom) / 2;
                g.DrawLine(&cp, cx - S(5), cy, cx - S(1.5), cy + S(4));
                g.DrawLine(&cp, cx - S(1.5), cy + S(4), cx + S(5), cy - S(4));
            }
            {
                size_t t = it.text.find(L'\t');
                DrawText(g, it.text.substr(0, t), fItem, C(col), RectF((REAL)(r.left + S(30)), (REAL)r.top, (REAL)(r.right - r.left - S(56)), (REAL)(r.bottom - r.top)));
                if (t != wstring::npos)   // shortcut key, right side
                    DrawText(g, it.text.substr(t + 1), fInfo, C(hot ? hotText : 0x8a8f98, hot ? 200 : 255), RectF((REAL)(r.left + S(30)), (REAL)r.top, (REAL)(r.right - r.left - S(44)), (REAL)(r.bottom - r.top)), StringAlignmentFar);
            }
            if (!it.sub.empty()) {
                Pen ap(C(col), (REAL)std::max(1, S(1.5)));
                REAL ax = (REAL)(r.right - S(14)), ay = (REAL)(r.top + r.bottom) / 2;
                bool left = k < (int)L.subLeft.size() && L.subLeft[k];
                REAL d = left ? -1.f : 1.f;   // chevron points to the side the submenu opens on
                g.DrawLine(&ap, ax - d * S(2), ay - S(4), ax + d * S(2), ay);
                g.DrawLine(&ap, ax + d * S(2), ay, ax - d * S(2), ay + S(4));
            }
        }
    }
    BitBlt(hdc, 0, 0, L.w, L.hgt, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
}
static LRESULT CALLBACK MenuProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    size_t level = (size_t)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); MenuPaint(h, dc); EndPaint(h, &ps); return 0; }
    case WM_MOUSEMOVE: {
        if (level >= g_menu.size()) return 0;
        MLevel& L = g_menu[level];
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int idx = -1;
        for (int k = 0; k < (int)L.rows.size(); k++) if (PtInRect(&L.rows[k], p) && MenuSelectable((*L.items)[k])) idx = k;
        if (idx != L.hot && idx >= 0) {
            L.hot = idx;
            if (!(*L.items)[idx].sub.empty()) MenuOpenSub(level, idx, false);
            else MenuCloseFrom(level + 1);
            for (auto& x : g_menu) InvalidateRect(x.h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (level < g_menu.size() && level + 1 == g_menu.size()) { g_menu[level].hot = -1; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONUP:
        if (level < g_menu.size()) MenuActivate(level, g_menu[level].hot);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void MenuKey(WPARAM vk) {
    if (g_menu.empty()) return;
    size_t level = g_menu.size() - 1;
    MLevel& L = g_menu[level];
    int n = (int)L.items->size();
    auto move = [&](int dir) {
        for (int step = 1; step <= n; step++) {
            int k = ((L.hot < 0 ? (dir > 0 ? -1 : 0) : L.hot) + dir * step + n * 4) % n;
            if (MenuSelectable((*L.items)[k])) { L.hot = k; break; }
        }
        InvalidateRect(L.h, nullptr, FALSE);
    };
    switch (vk) {
    case VK_DOWN: move(1); break;
    case VK_UP: move(-1); break;
    case VK_RIGHT: if (L.hot >= 0) MenuOpenSub(level, L.hot, true); break;
    case VK_LEFT: if (level > 0) { MenuCloseFrom(level); InvalidateRect(g_menu.back().h, nullptr, FALSE); } break;
    case VK_ESCAPE: if (level > 0) { MenuCloseFrom(level); InvalidateRect(g_menu.back().h, nullptr, FALSE); } else g_menuDone = true; break;
    case VK_RETURN: case VK_SPACE: MenuActivate(level, L.hot); break;
    case VK_MENU: case VK_F10: g_menuDone = true; break;
    }
}
// Show an HMENU as a dark menu and return the chosen command (0 = cancelled). The HMENU is not destroyed.
static int DarkMenu(HMENU hm, int x, int y, bool alignRight) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc{}; wc.style = CS_DROPSHADOW; wc.lpfnWndProc = MenuProc; wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"DieselMenu";
        RegisterClassW(&wc); reg = true;
    }
    vector<MItem> root = MenuFromHandle(hm);
    if (root.empty()) return 0;
    g_menuResult = 0; g_menuDone = false;
    g_menu.clear();
    g_menu.reserve(8);
    MenuOpen(&root, x, y, alignRight, nullptr);
    if (g_padActive) { InvalidateRect(g_hwnd, nullptr, FALSE); UpdateWindow(g_hwnd); }   // hints switch to Select / Close
    MSG msg;
    while (!g_menuDone && GetMessageW(&msg, nullptr, 0, 0)) {
        bool inMenu = false;
        for (auto& l : g_menu) if (msg.hwnd == l.h) inMenu = true;
        switch (msg.message) {
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_NCLBUTTONDOWN: case WM_NCRBUTTONDOWN:
            if (!inMenu) { g_menuDone = true; continue; }   // click outside closes the menu (and is swallowed)
            break;
        case WM_KEYDOWN: case WM_SYSKEYDOWN: MenuKey(msg.wParam); continue;
        case WM_CHAR: case WM_SYSCHAR: case WM_KEYUP: case WM_SYSKEYUP: case WM_MOUSEWHEEL: continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    MenuCloseFrom(0);
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return g_menuDone ? g_menuResult : 0;
}

static void CustomizeWindow(int gi);
static void CustomizeWindowTab(int gi, int tab);
// ---- status, generated-cover options
static const wchar_t* PH_STYLES[4] = {L"Automatic", L"Banner", L"Icon", L"Big letter"};
static const wchar_t* PH_COLNAMES[9] = {L"Color: automatic", L"Red", L"Orange", L"Yellow", L"Green", L"Teal", L"Blue", L"Violet", L"Pink"};
static const int PH_HUES[9] = {-1, 0, 25, 48, 125, 172, 212, 262, 322};
static void SetStatus(int gi, int s) {
    Game& g = g_games[gi];
    { int was = g.status; if (was != s) PushUndo(L"Status: " + wstring(STATUS_NAMES[s]), [gi, was]() { SetStatus(gi, was); }); }
    g.status = s;
    CustSet(g.key, L"Status", s ? std::to_wstring(s) : L"");
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SetPh(int gi, int style, int hue) {   // style -1 / hue -2 = keep
    Game& g = g_games[gi];
    if (style >= 0) { g.phStyle = style; CustSet(g.key, L"PhStyle", style ? std::to_wstring(style) : L""); }
    if (hue != -2) { g.phHue = hue; CustSet(g.key, L"PhHue", hue >= 0 ? std::to_wstring(hue) : L""); }
    ResetCover(g);
    if (Exists(g.cover)) Toast(L"This game has cover art - the generated cover shows only without it.", 4000);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
// ---- Epic Games Store: installed games from the launcher's manifests, art from its catalog cache
static wstring EpicDataDir() {
    wchar_t b[MAX_PATH]; DWORD sz = sizeof(b);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Epic Games\\EpicGamesLauncher", L"AppDataPath", RRF_RT_REG_SZ, nullptr, b, &sz) == ERROR_SUCCESS) {
        wstring d = b; if (!d.empty() && d.back() != L'\\') d += L'\\'; return d;
    }
    return L"C:\\ProgramData\\Epic\\EpicGamesLauncher\\Data\\";
}
static wstring Bs(wstring s) { for (auto& c : s) if (c == L'/') c = L'\\'; while (!s.empty() && s.back() == L'\\') s.pop_back(); return s; }
static void ScanEpic() {
    wstring dir = EpicDataDir() + L"Manifests";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.item").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        JVal v; size_t i = 0;
        wstring txt = ReadUtf8(dir + L"\\" + fd.cFileName);
        if (!JParse(txt, i, v) || v.t != 5) continue;
        auto str = [&](const wchar_t* k) { const JVal* x = v.get(k); return x ? x->str() : wstring(); };
        if (const JVal* inc = v.get(L"bIsIncompleteInstall")) if (inc->t == 1 && inc->b) continue;
        wstring app = str(L"AppName"), mainApp = str(L"MainGameAppName");
        if (app.empty() || (!mainApp.empty() && mainApp != app)) continue;   // DLC
        bool game = false;
        if (const JVal* cats = v.get(L"AppCategories")) for (auto& c : cats->a) if (c.str() == L"games") game = true;
        if (!game) continue;
        Game g; g.steam = false; g.epic = true; g.installed = true;
        g.name = str(L"DisplayName"); g.dir = Bs(str(L"InstallLocation"));
        if (g.name.empty() || g.dir.empty() || !Exists(g.dir)) continue;
        wstring le = Bs(str(L"LaunchExecutable"));
        if (!le.empty()) g.exe = g.dir + L"\\" + le;
        g.appid = app; g.epicNs = str(L"CatalogNamespace"); g.epicId = str(L"CatalogItemId");
        g.key = L"epic_" + app; g.origName = g.name;
        if (const JVal* s = v.get(L"InstallSize")) g.size = (unsigned long long)s->num();
        ULARGE_INTEGER u; u.LowPart = fd.ftCreationTime.dwLowDateTime; u.HighPart = fd.ftCreationTime.dwHighDateTime;
        if (u.QuadPart > 116444736000000000ULL) g.added = (long long)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
        for (const wchar_t* ext : {L".jpg", L".png"}) {
            wstring c = g_dir + L"\\cache\\epic_" + app + L"_cover" + ext, hr = g_dir + L"\\cache\\epic_" + app + L"_hero" + ext;
            if (Exists(c)) g.cover = g.origCover = c;
            if (Exists(hr)) g.hero = g.origHero = hr;
        }
        bool dup = false; for (auto& o : g_games) if (o.epic && o.appid == app) dup = true;
        if (!dup) g_games.push_back(g);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
static std::string B64Decode(const std::string& in) {
    static int T[256]; static bool init = false;
    if (!init) { for (int k = 0; k < 256; k++) T[k] = -1; const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; for (int k = 0; k < 64; k++) T[(unsigned char)a[k]] = k; init = true; }
    std::string out; out.reserve(in.size() * 3 / 4);
    int val = 0, bits = -8;
    for (unsigned char c : in) { if (T[c] < 0) continue; val = (val << 6) | T[c]; bits += 6; if (bits >= 0) { out.push_back((char)((val >> bits) & 0xff)); bits -= 8; } }
    return out;
}
struct EpicArtJob { vector<std::pair<int, std::pair<wstring, wstring>>> games; };   // gi, (catalog id, app name)
struct EpicArtResult { int gi; wstring cover, hero; };
static DWORD WINAPI EpicArtFetch(LPVOID p) {
    EpicArtJob* job = (EpicArtJob*)p;
    std::string raw;
    { HANDLE f = CreateFileW((EpicDataDir() + L"Catalog\\catcache.bin").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
      if (f != INVALID_HANDLE_VALUE) { DWORD sz = GetFileSize(f, nullptr), rd = 0; if (sz && sz < 200u * 1024 * 1024) { raw.resize(sz); ReadFile(f, &raw[0], sz, &rd, nullptr); raw.resize(rd); } CloseHandle(f); } }
    if (!raw.empty()) {
        std::string js = B64Decode(raw);
        int n = MultiByteToWideChar(CP_UTF8, 0, js.data(), (int)js.size(), nullptr, 0);
        wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, js.data(), (int)js.size(), &w[0], n);
        JVal arr; size_t i = 0;
        if (JParse(w, i, arr) && arr.t == 4) {
            CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
            for (auto& gm : job->games) {
                for (auto& it : arr.a) {
                    const JVal* id = it.get(L"id");
                    if (!id || id->str() != gm.second.first) continue;
                    wstring tall, wide;
                    if (const JVal* ki = it.get(L"keyImages"))
                        for (auto& img : ki->a) {
                            const JVal* t = img.get(L"type"); const JVal* u = img.get(L"url");
                            if (!t || !u) continue;
                            if (t->str() == L"DieselGameBoxTall") tall = u->str();
                            else if (t->str() == L"DieselGameBox" && wide.empty()) wide = u->str();
                        }
                    EpicArtResult* r = new EpicArtResult{gm.first, L"", L""};
                    auto get = [&](const wstring& url, const wchar_t* kind) -> wstring {
                        if (url.empty()) return L"";
                        wstring ext = Lower(url).find(L".png") != wstring::npos ? L".png" : L".jpg";
                        wstring file = g_dir + L"\\cache\\epic_" + gm.second.second + L"_" + kind + ext;
                        return DownloadUrl(url, file) ? file : L"";
                    };
                    r->cover = get(tall, L"cover"); r->hero = get(wide, L"hero");
                    if (!r->cover.empty() || !r->hero.empty()) PostMessageW(g_hwnd, WM_APP + 10, 0, (LPARAM)r); else delete r;
                    break;
                }
            }
        }
    }
    delete job;
    return 0;
}
static void StartEpicArt() {
    EpicArtJob* j = new EpicArtJob();
    for (int i = 0; i < (int)g_games.size(); i++) {
        const Game& g = g_games[i];
        if (g.epic && !g.epicId.empty() && (g.cover.empty() || g.hero.empty())) j->games.push_back({i, {g.epicId, g.appid}});
    }
    if (j->games.empty()) { delete j; return; }
    HANDLE t = CreateThread(nullptr, 0, EpicArtFetch, j, 0, nullptr);
    if (t) CloseHandle(t); else delete j;
}
static void EpicArtArrived(EpicArtResult* r) {
    if (r->gi >= 0 && r->gi < (int)g_games.size()) {
        Game& g = g_games[r->gi];
        EnterCriticalSection(&g_cs);
        if (!r->cover.empty()) { g.origCover = r->cover; if (CustStr(g.key, L"Cover").empty()) g.cover = r->cover; }
        if (!r->hero.empty()) { g.origHero = r->hero; if (CustStr(g.key, L"Hero").empty()) g.hero = r->hero; }
        LeaveCriticalSection(&g_cs);
        ResetCover(g);
        if (g_sel == r->gi) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }
    delete r;
}
static void LoadAchSum() {
    wstring t = ReadUtf8(g_dir + L"\\cache\\achsum.txt");
    size_t a = 0;
    while (a < t.size()) {
        size_t b = t.find(L'\n', a); if (b == wstring::npos) b = t.size();
        wchar_t id[64]; int tot = 0, dn = 0; long long w = 0;
        if (swscanf(t.substr(a, b - a).c_str(), L"%63s %d %d %lld", id, &tot, &dn, &w) == 4) g_achSum[id] = {tot, dn, w};
        a = b + 1;
    }
}
static void SaveAchSum() {
    std::string out;
    for (auto& kv : g_achSum) {
        char line[160]; int n = WideCharToMultiByte(CP_UTF8, 0, kv.first.c_str(), -1, line, 64, nullptr, nullptr);
        if (n <= 0) continue;
        out += line; out += " " + std::to_string(kv.second.total) + " " + std::to_string(kv.second.done) + " " + std::to_string(kv.second.when) + "\n";
    }
    CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
    HANDLE f = CreateFileW((g_dir + L"\\cache\\achsum.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, out.data(), (DWORD)out.size(), &w, nullptr); CloseHandle(f); }
}
struct AchSumRes { wstring id; AchSum s; };
static DWORD WINAPI AchSumFetch(LPVOID p) {
    vector<wstring>* ids = (vector<wstring>*)p;
    for (auto& id : *ids) {
        JVal v; DWORD st = 0;
        AchSumRes* r = new AchSumRes{id, {0, 0, (long long)time(nullptr)}};
        if (GetJson(L"/ISteamUserStats/GetPlayerAchievements/v1/?appid=" + id + L"&key=" + g_apiKey + L"&steamid=" + g_steamId, v, st)) {
            const JVal* ps = v.get(L"playerstats");
            const JVal* list = ps ? ps->get(L"achievements") : nullptr;
            if (list && list->t == 4) { r->s.total = (int)list->a.size(); for (auto& a : list->a) if (const JVal* x = a.get(L"achieved")) if (x->num() > 0) r->s.done++; }
        } else if (st == 0) { delete r; Sleep(1500); continue; }   // no connection: try again next time
        PostMessageW(g_hwnd, WM_APP + 11, 0, (LPARAM)r);
        Sleep(350);   // be gentle with the Web API
    }
    delete ids;
    InterlockedExchange(&g_achSumBusy, 0);
    return 0;
}
static void RequestAchSums() {   // played Steam games whose counts are older than a day
    if (g_apiKey.empty() || g_steamId.empty() || InterlockedExchange(&g_achSumBusy, 1)) return;
    vector<wstring>* ids = new vector<wstring>();
    long long now = (long long)time(nullptr);
    for (auto& g : g_games) {
        if (!g.steam || g.removed || g.playSec < 60) continue;
        auto it = g_achSum.find(g.appid);
        if (it == g_achSum.end() || now - it->second.when > 86400) ids->push_back(g.appid);
    }
    if (ids->empty()) { delete ids; InterlockedExchange(&g_achSumBusy, 0); return; }
    HANDLE t = CreateThread(nullptr, 0, AchSumFetch, ids, 0, nullptr);
    if (t) CloseHandle(t); else { delete ids; InterlockedExchange(&g_achSumBusy, 0); }
}
static void AchSumArrived(AchSumRes* r) {
    g_achSum[r->id] = r->s;
    delete r;
    static ULONGLONG lastSave = 0;
    if (GetTickCount64() - lastSave > 5000) { SaveAchSum(); lastSave = GetTickCount64(); }
    if (g_viewMode == V_ACH) { Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); }
}
// ---- artwork from SteamGridDB (needs a free API key from steamgriddb.com)
struct SgdbJob { int gi; wstring appid, name, key, gkey; bool steam; bool need[3] = {true, true, true}; int mode = 0; };   // mode 0 menu, 1 automatic (quiet), 2 Customize
struct SgdbResult { int gi; wstring files[3]; int err = 0; int mode = 0; };
static wstring UrlEnc(const wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(n > 0 ? n - 1 : 0, '\0'); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, &u[0], n, nullptr, nullptr);
    wstring o; wchar_t b[8];
    for (unsigned char c : u) { if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (wchar_t)c; else { swprintf(b, 8, L"%%%02X", c); o += b; } }
    return o;
}
static DWORD WINAPI SgdbFetch(LPVOID p) {
    SgdbJob* j = (SgdbJob*)p;
    SgdbResult* res = new SgdbResult(); res->gi = j->gi; res->mode = j->mode;
    wstring auth = L"Authorization: Bearer " + j->key;
    auto api = [&](const wstring& path, JVal& out) -> bool {
        std::string raw; DWORD st = 0;
        if (!HttpGet(L"www.steamgriddb.com", L"/api/v2" + path, raw, st, auth.c_str())) { res->err = -1; return false; }
        if (st != 200) { if (!res->err) res->err = (int)st; return false; }
        int n = MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0);
        wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), &w[0], n);
        size_t i = 0; return JParse(w, i, out);
    };
    wstring idPath;
    if (j->steam) idPath = L"steam/" + j->appid;
    else {
        JVal s;
        if (api(L"/search/autocomplete/" + UrlEnc(j->name), s)) {
            const JVal* d = s.get(L"data");
            if (d && d->t == 4 && !d->a.empty()) { const JVal* id = d->a[0].get(L"id"); if (id) idPath = L"game/" + std::to_wstring((long long)id->num()); }
        }
        if (idPath.empty() && !res->err) res->err = 404;
    }
    if (!idPath.empty()) {
        static const wchar_t* kinds[3] = {L"/grids/", L"/heroes/", L"/logos/"};
        static const wchar_t* opts[3] = {L"?dimensions=600x900&types=static&mimes=image/png,image/jpeg", L"?types=static&mimes=image/png,image/jpeg", L"?types=static&mimes=image/png"};
        static const wchar_t* tag[3] = {L"cover", L"hero", L"logo"};
        CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
        for (int k = 0; k < 3; k++) {
            if (!j->need[k]) continue;
            JVal v;
            if (!api(kinds[k] + idPath + opts[k], v)) continue;
            const JVal* d = v.get(L"data");
            if (!d || d->t != 4 || d->a.empty()) continue;
            const JVal* u = d->a[0].get(L"url");
            if (!u) continue;
            wstring url = u->str(), ext = url.substr(url.find_last_of(L'.'));
            if (ext.size() > 5) ext = L".png";
            wstring file = g_dir + L"\\cache\\sgdb_" + j->gkey + L"_" + tag[k] + ext;
            if (DownloadUrl(url, file)) res->files[k] = file;
        }
    }
    PostMessageW(g_hwnd, WM_APP + 8, 0, (LPARAM)res);
    delete j;
    return 0;
}
static bool SgdbStart(int gi, const wstring& key, int mode);
static void CzSgdbGot(int gi, const wstring* files);
static wstring CzEffPathFor(int k);
static void SgdbDownload(int gi, int mode = 0);
static void SgdbDownload(int gi, int mode) {
    wstring key = IniStr(L"Launcher", L"SteamGridDBKey");
    if (key.empty()) {
        if (!InputBox(L"SteamGridDB", L"Paste your SteamGridDB API key (free: steamgriddb.com > Preferences > API):", key)) return;
        while (!key.empty() && iswspace(key.back())) key.pop_back();
        while (!key.empty() && iswspace(key[0])) key.erase(0, 1);
        if (key.empty()) return;
        WritePrivateProfileStringW(L"Launcher", L"SteamGridDBKey", key.c_str(), g_ini.c_str());
    }
    SgdbStart(gi, key, mode);
}
static vector<int> g_sgdbQueue; static bool g_sgdbBusy = false; static int g_sgdbGot = 0;
static bool SgdbStart(int gi, const wstring& key, int mode) {
    Game& g = g_games[gi];
    SgdbJob* j = new SgdbJob{gi, g.appid, g.name, key, g.key, g.steam};
    j->mode = mode;
    j->need[0] = !Exists(g.cover); j->need[1] = !Exists(g.hero); j->need[2] = !Exists(g.logo);   // only what is missing
    if (mode == 2) for (int k = 0; k < 3; k++) j->need[k] = !Exists(CzEffPathFor(k));   // in Customize: what the window shows now
    if (!j->need[0] && !j->need[1] && !j->need[2]) { delete j; if (mode != 1) Toast(L"This game has all its artwork already.", 3000); return false; }
    HANDLE t = CreateThread(nullptr, 0, SgdbFetch, j, 0, nullptr);
    if (!t) { delete j; return false; }
    CloseHandle(t);
    if (mode != 1) Toast(L"Looking for artwork on SteamGridDB...", 3000);
    return true;
}
// automatic: games without cover / banner / logo get them from SteamGridDB, one after another, asked once per game
static void SgdbAutoNext() {
    wstring key = IniStr(L"Launcher", L"SteamGridDBKey");
    while (!g_sgdbQueue.empty() && !key.empty()) {
        int gi = g_sgdbQueue.front(); g_sgdbQueue.erase(g_sgdbQueue.begin());
        if (gi < 0 || gi >= (int)g_games.size()) continue;
        CustSet(g_games[gi].key, L"SgdbAsked", L"1");
        if (SgdbStart(gi, key, 1)) { g_sgdbBusy = true; return; }
    }
    g_sgdbBusy = false;
    if (g_sgdbGot) { Toast(L"Downloaded missing artwork for " + std::to_wstring(g_sgdbGot) + (g_sgdbGot == 1 ? L" game" : L" games"), 4000); g_sgdbGot = 0; }
}
static void SgdbAutoScan() {
    if (!IniInt(L"Launcher", L"AutoArtwork", 0) || IniStr(L"Launcher", L"SteamGridDBKey").empty()) return;
    for (int i = 0; i < (int)g_games.size(); i++) {
        Game& g = g_games[i];
        if (g.removed || !CustStr(g.key, L"SgdbAsked").empty()) continue;
        if (Exists(g.cover) && Exists(g.hero) && Exists(g.logo)) continue;
        if (std::find(g_sgdbQueue.begin(), g_sgdbQueue.end(), i) == g_sgdbQueue.end()) g_sgdbQueue.push_back(i);
    }
    if (!g_sgdbBusy) SgdbAutoNext();
}
static void SetArtFile(int gi, int kind, const wstring& src);
static void SgdbArrived(SgdbResult* r) {
    int got = 0;
    if (r->mode == 2) {   // for the open Customize window: shown there, kept with Save
        CzSgdbGot(r->gi, r->files);
        for (int k = 0; k < 3; k++) got += !r->files[k].empty();
        if (!got) Toast(r->err == -1 ? L"SteamGridDB can't be reached right now." : L"SteamGridDB has nothing more for this game.", 4000);
        delete r; return;
    }
    if (r->gi >= 0 && r->gi < (int)g_games.size())
        for (int k = 0; k < 3; k++) if (!r->files[k].empty()) { SetArtFile(r->gi, k, r->files[k]); got++; }
    if (r->mode == 1) {   // automatic: one summary at the end
        if (got) g_sgdbGot++;
        if (r->err == 401 || r->err == 403) { g_sgdbQueue.clear(); WritePrivateProfileStringW(L"Launcher", L"SteamGridDBKey", nullptr, g_ini.c_str()); Toast(L"SteamGridDB rejected the API key - it was removed.", 7000); }
        delete r; SgdbAutoNext(); return;
    }
    if (got) Toast(L"SteamGridDB: " + std::to_wstring(got) + (got == 1 ? L" picture" : L" pictures") + L" added", 4000);
    else if (r->err == 401 || r->err == 403) { Toast(L"SteamGridDB rejected the API key - it was removed, try again with a new one.", 7000); WritePrivateProfileStringW(L"Launcher", L"SteamGridDBKey", nullptr, g_ini.c_str()); }
    else if (r->err == -1) Toast(L"SteamGridDB can't be reached right now.", 5000);
    else Toast(L"SteamGridDB has no artwork for this game.", 5000);
    delete r;
}
// ---- system tray

static void TrayIcon(bool add) {
    NOTIFYICONDATAW n{sizeof(n)};
    n.hWnd = g_hwnd; n.uID = 1;
    if (add) {
        n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        n.uCallbackMessage = WM_APP + 9;
        n.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
        wcscpy_s(n.szTip, L"Diesel Launcher");
        Shell_NotifyIconW(NIM_ADD, &n);
    } else Shell_NotifyIconW(NIM_DELETE, &n);
}
static void ToTray() { ShowWindow(g_hwnd, SW_HIDE); if (!g_inTray) { TrayIcon(true); g_inTray = true; } }
static void FromTray() {
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE); else ShowWindow(g_hwnd, SW_SHOW);
    SetForegroundWindow(g_hwnd);
    if (g_inTray) { TrayIcon(false); g_inTray = false; }
}
static void TrayMenu() {
    static bool dark = false;
    if (!dark) {   // dark native menus (Windows 10 1903+)
        dark = true;
        if (HMODULE ux = LoadLibraryW(L"uxtheme.dll")) {
            typedef int(WINAPI * SPAM)(int); typedef void(WINAPI * FMT)();
            if (SPAM f = (SPAM)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135))) f(2);
            if (FMT f = (FMT)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136))) f();
        }
    }
    vector<int> rec;
    for (int i = 0; i < (int)g_games.size(); i++) if (!g_games[i].removed && !g_games[i].hidden && g_games[i].lastPlayed > 0) rec.push_back(i);
    std::sort(rec.begin(), rec.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    if (rec.size() > 8) rec.resize(8);
    HMENU m = CreatePopupMenu();
    for (size_t k = 0; k < rec.size(); k++) AppendMenuW(m, MF_STRING, 100 + k, g_games[rec[k]].name.c_str());
    if (!rec.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 1, L"Open Diesel Launcher");
    AppendMenuW(m, MF_STRING, 2, L"Exit");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd == 1) FromTray();
    else if (cmd == 2) { g_quitting = true; PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
    else if (cmd >= 100 && cmd < 100 + (int)rec.size()) Launch(rec[cmd - 100]);
}
static bool PickAnyFile(const wchar_t* title, const wchar_t* filter, wstring& out) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW o{sizeof(o)};
    o.hwndOwner = g_hwnd; o.lpstrFilter = filter; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrTitle = title;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return false;
    out = file; return true;
}
static bool PickFolder(wstring& out) {
    IFileOpenDialog* d = nullptr; bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
        DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        if (SUCCEEDED(d->Show(g_hwnd))) {
            IShellItem* it = nullptr;
            if (SUCCEEDED(d->GetResult(&it))) { PWSTR p = nullptr; if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); ok = true; } it->Release(); }
        }
        d->Release();
    }
    return ok;
}
static wstring BaseName(const wstring& p) {
    wstring s = p; while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t k = s.find_last_of(L"\\/"); if (k != wstring::npos) s = s.substr(k + 1);
    size_t d = s.find_last_of(L'.'); if (d != wstring::npos && d > 0) s = s.substr(0, d);
    return s;
}
static void ToolAdd(int gi) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Program or file...");
    AppendMenuW(m, MF_STRING, 2, L"Folder...");
    AppendMenuW(m, MF_STRING, 3, L"Web link...");
    POINT p; GetCursorPos(&p);
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    wstring target, name;
    if (cmd == 1) { if (!PickAnyFile(L"Choose a program or file", L"Programs and files\0*.*\0", target)) return; name = BaseName(target); }
    else if (cmd == 2) { if (!PickFolder(target)) return; name = BaseName(target); }
    else if (cmd == 3) {
        if (!InputBox(L"Add a web link", L"Address (e.g. a wiki or mod page):", target) || target.empty()) return;
        if (target.find(L"://") == wstring::npos) target = L"https://" + target;
        size_t a = target.find(L"://") + 3, b = target.find(L'/', a);
        name = target.substr(a, b == wstring::npos ? wstring::npos : b - a);
        if (name.rfind(L"www.", 0) == 0) name = name.substr(4);
    } else return;
    if (!InputBox(L"Tool name", L"Name for this shortcut:", name)) return;
    if (name.empty()) name = BaseName(target);
    Game& g = g_games[gi];
    auto v = LoadTools(g.key);
    if (v.size() >= 12) { Toast(L"12 tools per game at most", 3000); return; }
    v.push_back({name, target});
    SaveTools(g.key, v);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ToolOpen(int gi, int k) {
    auto v = LoadTools(g_games[gi].key);
    if (k < 0 || k >= (int)v.size()) return;
    const wstring& t = v[k].target;
    wstring dir; if (t.find(L"://") == wstring::npos) { size_t s = t.find_last_of(L"\\/"); if (s != wstring::npos) dir = t.substr(0, s); }
    Snd(SND_CLICK);
    if ((INT_PTR)ShellExecuteW(g_hwnd, L"open", t.c_str(), nullptr, dir.empty() ? nullptr : dir.c_str(), SW_SHOWNORMAL) <= 32) Toast(L"Could not open " + t, 5000);
}
static void ToolMenu(int gi, int k, POINT p) {
    Game& g = g_games[gi];
    auto v = LoadTools(g.key);
    if (k < 0 || k >= (int)v.size()) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Open");
    AppendMenuW(m, MF_STRING, 2, L"Rename...");
    AppendMenuW(m, MF_STRING | (k > 0 ? 0 : MF_GRAYED), 4, L"Move left");
    AppendMenuW(m, MF_STRING, 3, L"Remove");
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    if (cmd == 1) ToolOpen(gi, k);
    else if (cmd == 2) { wstring n = v[k].name; if (InputBox(L"Rename tool", L"Name:", n) && !n.empty()) { v[k].name = n; SaveTools(g.key, v); } }
    else if (cmd == 3) { v.erase(v.begin() + k); SaveTools(g.key, v); }
    else if (cmd == 4) { std::swap(v[k], v[k - 1]); SaveTools(g.key, v); }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void Launch(int gi);
static bool g_czNewProfile = false;   // Customize opens on Launch profiles with a new profile
static void CustomizeWindowTab(int gi, int tab);
static void PlayMenu(int gi, POINT p) {
    Game& g = g_games[gi];
    if (g.child) { int pi = GameByKey(g.parentKey); if (pi >= 0) CustomizeWindowTab(pi, 3); return; }
    auto v = LoadProfiles(g.key);
    int ap = ActiveProfile(g.key, (int)v.size());
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (ap == 0 ? MF_CHECKED : 0), 1, L"Normal");
    for (size_t k = 0; k < v.size(); k++) AppendMenuW(m, MF_STRING | (ap == (int)k + 1 ? MF_CHECKED : 0), 10 + k, v[k].name.c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 2, v.empty() ? L"New launch profile..." : L"Manage launch profiles...");
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    if (cmd == 1) { CustSet(g.key, L"ActiveProfile", L""); InvalidateRect(g_hwnd, nullptr, FALSE); }   // only selects: Play starts it
    else if (cmd >= 10 && cmd < 10 + (int)v.size()) { CustSet(g.key, L"ActiveProfile", std::to_wstring(cmd - 9)); Toast(L"Play now starts \"" + v[cmd - 10].name + L"\"", 2500); InvalidateRect(g_hwnd, nullptr, FALSE); }
    else if (cmd == 2) { g_czNewProfile = v.empty(); CustomizeWindowTab(gi, 3); }
}
// ---- artwork picker: choose a cover / banner / logo from SteamGridDB, with previews
struct ArtOpt { wstring thumb, url; Bitmap* bmp = nullptr; bool tried = false; };
static int g_artGi = -1, g_artKind = 0, g_artState = 0, g_artScroll = 0, g_artMax = 0, g_artGen = 0, g_artApplied[3] = {-1, -1, -1};
static vector<ArtOpt> g_artOpts[3];
struct ArtListJob { int gen; wstring appid, name, key; bool steam; };
struct ArtListRes { int gen; vector<ArtOpt> opts[3]; int err = 0; };
static wstring SgdbKey(bool ask) {
    wstring key = IniStr(L"Launcher", L"SteamGridDBKey");
    if (key.empty() && ask) {
        if (!InputBox(L"SteamGridDB", L"Paste your SteamGridDB API key (free: steamgriddb.com > Preferences > API):", key)) return L"";
        while (!key.empty() && iswspace(key.back())) key.pop_back();
        while (!key.empty() && iswspace(key[0])) key.erase(0, 1);
        if (!key.empty()) WritePrivateProfileStringW(L"Launcher", L"SteamGridDBKey", key.c_str(), g_ini.c_str());
    }
    return key;
}
static DWORD WINAPI ArtListFetch(LPVOID p) {
    ArtListJob* j = (ArtListJob*)p;
    ArtListRes* res = new ArtListRes(); res->gen = j->gen;
    wstring auth = L"Authorization: Bearer " + j->key;
    auto api = [&](const wstring& path, JVal& out) -> bool {
        std::string raw; DWORD st = 0;
        if (!HttpGet(L"www.steamgriddb.com", L"/api/v2" + path, raw, st, auth.c_str())) { res->err = -1; return false; }
        if (st != 200) { if (!res->err) res->err = (int)st; return false; }
        int n = MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0);
        wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), &w[0], n);
        size_t i = 0; return JParse(w, i, out);
    };
    wstring idPath;
    if (j->steam) idPath = L"steam/" + j->appid;
    else {
        JVal s;
        if (api(L"/search/autocomplete/" + UrlEnc(j->name), s)) {
            const JVal* d = s.get(L"data");
            if (d && d->t == 4 && !d->a.empty()) { const JVal* id = d->a[0].get(L"id"); if (id) idPath = L"game/" + std::to_wstring((long long)id->num()); }
        }
    }
    if (!idPath.empty()) {
        static const wchar_t* kinds[3] = {L"/grids/", L"/heroes/", L"/logos/"};
        static const wchar_t* opts[3] = {L"?dimensions=600x900&types=static&mimes=image/png,image/jpeg", L"?types=static&mimes=image/png,image/jpeg", L"?types=static&mimes=image/png"};
        wstring tdir = g_dir + L"\\cache\\sgdbthumb";
        CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr); CreateDirectoryW(tdir.c_str(), nullptr);
        for (int k = 0; k < 3; k++) {
            JVal v;
            if (!api(kinds[k] + idPath + opts[k], v)) continue;
            const JVal* d = v.get(L"data");
            if (!d || d->t != 4) continue;
            for (size_t i = 0; i < d->a.size() && i < 30; i++) {
                const JVal* u = d->a[i].get(L"url"); const JVal* t = d->a[i].get(L"thumb"); const JVal* id = d->a[i].get(L"id");
                if (!u || !t) continue;
                wstring tu = t->str(), ext = tu.substr(tu.find_last_of(L'.')); if (ext.size() > 5) ext = L".png";
                wstring tf = tdir + L"\\" + std::to_wstring(id ? (long long)id->num() : (long long)i) + L"_" + std::to_wstring(k) + ext;
                if (Exists(tf) || DownloadUrl(tu, tf)) res->opts[k].push_back({tf, u->str()});
            }
        }
    } else if (!res->err) res->err = 404;
    PostMessageW(g_hwnd, WM_APP + 12, 0, (LPARAM)res);
    delete j;
    return 0;
}
static void ArtFree() { for (auto& v : g_artOpts) { for (auto& o : v) delete o.bmp; v.clear(); } }
static bool g_artCz = false;   // the picker is open inside the Customize window (picks wait for Save there)
static void CzArtGot(int kind, const wstring& file); static void CzInvalidate();
static void ArtPickerOpenCz(int gi, int kind) {
    wstring key = SgdbKey(true);
    if (key.empty()) return;
    ArtFree();
    g_artCz = true; g_artGi = gi; g_artKind = kind; g_artState = 1; g_artScroll = 0; g_artGen++;
    for (int& a : g_artApplied) a = -1;
    Game& g = g_games[gi];
    ArtListJob* j = new ArtListJob{g_artGen, g.appid, g.name, key, g.steam};
    HANDLE t = CreateThread(nullptr, 0, ArtListFetch, j, 0, nullptr);
    if (t) CloseHandle(t); else { delete j; g_artState = 3; }
    CzInvalidate();
}
static void ArtPickerOpen(int gi) {
    wstring key = SgdbKey(true);
    if (key.empty()) return;
    ArtFree();
    g_artOpen = true; g_artGi = gi; g_artKind = 0; g_artState = 1; g_artScroll = 0; g_artGen++;
    for (int& a : g_artApplied) a = -1;
    Game& g = g_games[gi];
    ArtListJob* j = new ArtListJob{g_artGen, g.appid, g.name, key, g.steam};
    HANDLE t = CreateThread(nullptr, 0, ArtListFetch, j, 0, nullptr);
    if (t) CloseHandle(t); else { delete j; g_artState = 3; }
    if (!g_detail || g_sel != gi) ShowGame(gi);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ArtListArrived(ArtListRes* r) {
    if (r->gen == g_artGen && (g_artOpen || g_artCz)) {
        ArtFree();
        for (int k = 0; k < 3; k++) g_artOpts[k] = r->opts[k];
        g_artState = (g_artOpts[0].empty() && g_artOpts[1].empty() && g_artOpts[2].empty()) ? 3 : 2;
        if (r->err == 401 || r->err == 403) { WritePrivateProfileStringW(L"Launcher", L"SteamGridDBKey", nullptr, g_ini.c_str()); Toast(L"SteamGridDB rejected the API key - it was removed, try again with a new one.", 7000); }
        if (g_artState == 2 && !g_artCz && g_artOpts[0].empty()) g_artKind = g_artOpts[1].empty() ? 2 : 1;
        InvalidateRect(g_hwnd, nullptr, FALSE); CzInvalidate();
    }
    delete r;
}
struct ArtGetJob { int gi, kind, idx, gen; wstring url, file; bool cz = false; };
static DWORD WINAPI ArtGet(LPVOID p) {
    ArtGetJob* j = (ArtGetJob*)p;
    if (!DownloadUrl(j->url, j->file)) j->file.clear();
    PostMessageW(g_hwnd, WM_APP + 13, 0, (LPARAM)j);
    return 0;
}
static void SetArtFile(int gi, int kind, const wstring& src);
static void ArtPick(int idx) {
    auto& v = g_artOpts[g_artKind];
    if (idx < 0 || idx >= (int)v.size() || g_artGi < 0) return;
    wstring url = v[idx].url, ext = url.substr(url.find_last_of(L'.')); if (ext.size() > 5) ext = L".png";
    static const wchar_t* tag[3] = {L"cover", L"hero", L"logo"};
    ArtGetJob* j = new ArtGetJob{g_artGi, g_artKind, idx, g_artGen, url, g_dir + L"\\cache\\sgdb_pick_" + g_games[g_artGi].key + L"_" + tag[g_artKind] + ext, g_artCz};
    HANDLE t = CreateThread(nullptr, 0, ArtGet, j, 0, nullptr);
    if (t) { CloseHandle(t); Toast(L"Downloading the picture...", 2500); } else delete j;
}
static void ArtGot(ArtGetJob* j) {
    if (j->file.empty()) Toast(L"Download failed - try another picture.", 4000);
    else if (j->cz) { if (g_artCz && j->gen == g_artGen) CzArtGot(j->kind, j->file); }
    else if (j->gi >= 0 && j->gi < (int)g_games.size()) {
        SetArtFile(j->gi, j->kind, j->file);
        if (j->gen == g_artGen) g_artApplied[j->kind] = j->idx;
        static const wchar_t* nm[3] = {L"Cover", L"Banner", L"Logo"};
        Toast(wstring(nm[j->kind]) + L" changed", 2500);
    }
    delete j;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void PaintArtPicker(Graphics& g, int W, int H) {
    if (!g_artOpen) return;
    SolidBrush dim(C(0x000000, 170)); g.FillRectangle(&dim, 0, TB(), W, H - TB());
    AddHit(0, TB(), W, H, H_ARTBG);
    REAL pw = std::min((REAL)W - S(80), (REAL)S(1100)), ph = (REAL)H - TB() - S(70), px = (W - pw) / 2, py = (REAL)TB() + S(35);
    RectF pr(px, py, pw, ph);
    PopoverBg(g, pr);
    AddHit((int)px, (int)py, (int)(px + pw), (int)(py + ph), H_ARTPANEL);
    DrawText(g, L"Choose artwork", fHead, C(0xffffff), RectF(px + S(24), py + S(18), pw - S(200), (REAL)S(30)));
    if (g_artGi >= 0) DrawText(g, g_games[g_artGi].name + L"  ·  from SteamGridDB", fInfo, C(COL_DIM), RectF(px + S(24), py + S(50), pw - S(200), (REAL)S(20)));
    RectF xb(px + pw - S(54), py + S(18), (REAL)S(34), (REAL)S(34));
    { SolidBrush xbb(C(0xffffff, Hov(H_ARTCLOSE) ? 45 : 18)); g.FillEllipse(&xbb, xb);
      Pen xp(C(0xffffff), (REAL)std::max(1, S(2))); REAL cx = xb.X + xb.Width / 2, cy = xb.Y + xb.Height / 2, k = (REAL)S(6);
      g.DrawLine(&xp, cx - k, cy - k, cx + k, cy + k); g.DrawLine(&xp, cx - k, cy + k, cx + k, cy - k); }
    AddHit((int)xb.X, (int)xb.Y, (int)(xb.X + xb.Width), (int)(xb.Y + xb.Height), H_ARTCLOSE);
    static const wchar_t* tn[3] = {L"Covers", L"Banners", L"Logos"};
    REAL tx = px + S(24), ty = py + S(82);
    for (int k = 0; k < 3; k++) {
        wstring t = wstring(tn[k]) + L"  " + std::to_wstring(g_artOpts[k].size());
        RectF r(tx, ty, (REAL)S(120), (REAL)S(32));
        bool act = g_artKind == k, hv = Hov(H_ARTTAB, k);
        if (act || hv) { SolidBrush b(act ? C(COL_ACCENT, 230) : C(0xffffff, 24)); FillRound(g, &b, r, (REAL)S(16)); }
        DrawText(g, t, fInfo, C(act || hv ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
        AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_ARTTAB, k);
        tx += S(128);
    }
    REAL gy0 = ty + S(48), gh = py + ph - gy0 - S(16);
    if (g_artState == 1) { DrawText(g, L"Loading pictures...", fItem, C(COL_DIM), RectF(px, gy0, pw, (REAL)S(60)), StringAlignmentCenter); return; }
    auto& v = g_artOpts[g_artKind];
    if (v.empty()) { DrawText(g, g_artState == 3 && g_artOpts[0].empty() && g_artOpts[1].empty() && g_artOpts[2].empty() ? L"SteamGridDB has no artwork for this game." : L"Nothing in this category.", fItem, C(COL_DIM), RectF(px, gy0, pw, (REAL)S(60)), StringAlignmentCenter); return; }
    int cols = g_artKind == 0 ? std::max(3, (int)((pw - S(48)) / S(170))) : g_artKind == 1 ? 2 : 3;
    REAL gap = (REAL)S(14), cw = (pw - S(48) - gap * (cols - 1)) / cols;
    REAL ch = g_artKind == 0 ? cw * 1.5f : g_artKind == 1 ? cw / 3.1f : cw * 0.45f;
    int rows = ((int)v.size() + cols - 1) / cols;
    g_artMax = std::max(0, (int)(rows * (ch + gap) - gh));
    g_artScroll = std::max(0, std::min(g_artScroll, g_artMax));
    GraphicsState st = g.Save();
    g.SetClip(RectF(px, gy0, pw, gh));
    for (int i = 0; i < (int)v.size(); i++) {
        RectF r(px + S(24) + (i % cols) * (cw + gap), gy0 + (i / cols) * (ch + gap) - g_artScroll, cw, ch);
        if (r.Y + r.Height < gy0 || r.Y > gy0 + gh) continue;
        if (!v[i].tried) { v[i].tried = true; if (Image* im = LoadImg(v[i].thumb)) { v[i].bmp = new Bitmap(im->GetWidth(), im->GetHeight(), PixelFormat32bppPARGB); Graphics tg(v[i].bmp); tg.DrawImage(im, 0, 0, im->GetWidth(), im->GetHeight()); delete im; } }
        bool hv = Hov(H_ARTITEM, i), on = g_artApplied[g_artKind] == i;
        SolidBrush cb(C(g_artKind == 2 ? 0x2a2b30 : 0x000000, g_artKind == 2 ? 255 : 80)); FillRound(g, &cb, r, (REAL)S(6));
        if (v[i].bmp) { RectF d = g_artKind == 2 ? Fit(v[i].bmp, RectF(r.X + S(10), r.Y + S(10), r.Width - S(20), r.Height - S(20))) : r; if (g_artKind == 2) g.DrawImage(v[i].bmp, d); else DrawFill(g, v[i].bmp, r); }
        if (hv || on) { Pen p(C(on ? 0x75b022 : COL_ACCENT), (REAL)S(3)); GraphicsPath pp; RoundPath(pp, r, (REAL)S(6)); g.DrawPath(&p, &pp); }
        if (on) { RectF bd(r.X + r.Width - S(30), r.Y + S(8), (REAL)S(22), (REAL)S(22)); SolidBrush gb(C(0x75b022)); g.FillEllipse(&gb, bd);
                  Pen ck(C(0xffffff), (REAL)S(2)); g.DrawLine(&ck, bd.X + S(6), bd.Y + S(11), bd.X + S(10), bd.Y + S(15)); g.DrawLine(&ck, bd.X + S(10), bd.Y + S(15), bd.X + S(16), bd.Y + S(7)); }
        int y0c = std::max((int)r.Y, (int)gy0), y1c = std::min((int)(r.Y + r.Height), (int)(gy0 + gh));
        if (y1c > y0c) AddHit((int)r.X, y0c, (int)(r.X + r.Width), y1c, H_ARTITEM, i);
    }
    g.Restore(st);
}
// ---- real folder size of non-Steam games (background, cached in custom.ini)
struct SizeRes { int gi; unsigned long long size; };
static unsigned long long DirSize(const wstring& d, int& budget) {
    unsigned long long total = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (--budget < 0) break;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) total += DirSize(d + L"\\" + fd.cFileName, budget);
        else total += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return total;
}
static DWORD WINAPI SizeScan(LPVOID p) {
    auto* list = (vector<std::pair<int, wstring>>*)p;
    for (auto& e : *list) {
        int budget = 400000;   // files; stop on folders that are clearly not one game
        unsigned long long s = DirSize(e.second, budget);
        if (budget >= 0 && s > 0) PostMessageW(g_hwnd, WM_APP + 14, 0, (LPARAM)new SizeRes{e.first, s});
    }
    delete list;
    return 0;
}
static void StartSizeScan() {
    auto* list = new vector<std::pair<int, wstring>>();
    for (int i = 0; i < (int)g_games.size(); i++) {
        Game& g = g_games[i];
        if (g.steam || g.epic || g.removed) continue;
        wstring v = CustStr(g.key, L"ScanSize"); if (!v.empty()) g.size = _wcstoui64(v.c_str(), nullptr, 10);
        wstring d = g.dir;
        if (d.size() <= 3 || !Exists(d)) continue;   // never a whole drive
        wstring ld = Lower(d);
        if (ld.find(L"\\windows") != wstring::npos || ld == Lower(g_dir)) continue;
        list->push_back({i, d});
    }
    if (list->empty()) { delete list; return; }
    HANDLE t = CreateThread(nullptr, 0, SizeScan, list, 0, nullptr);
    if (t) { SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(t); } else delete list;
}
static void SizeArrived(SizeRes* r) {
    if (r->gi >= 0 && r->gi < (int)g_games.size()) {
        Game& g = g_games[r->gi];
        if (g.size != r->size) { g.size = r->size; CustSet(g.key, L"ScanSize", std::to_wstring(r->size)); if (g_sort == 3) Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); }
    }
    delete r;
}
static void GameMenu(int gi, POINT screen, bool alignRight = false) {
    Game& g = g_games[gi];
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, M_PLAY, !g.installed ? L"Install" : g.running ? L"Close game..." : L"Play");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, M_FAV, ((g.fav ? L"Remove from Favorites" : L"Add to Favorites") + KeyHint(L"Favorite")).c_str());
    HMENU cm = CreatePopupMenu();
    for (int i = 0; i < (int)g_collections.size(); i++)
        AppendMenuW(cm, MF_STRING | (HasCol(g, g_collections[i]) ? MF_CHECKED : 0), M_COL0 + i, g_collections[i].c_str());
    if (!g_collections.empty()) AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(cm, MF_STRING, M_NEWCOL, L"New collection...");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)cm, L"Add to collection");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, M_RENAME, (L"Customize..." + KeyHint(L"Customize")).c_str());   // name, start options and all artwork live there
    if (g.child) AppendMenuW(m, MF_STRING, 7301, L"Open the main game");
    else AppendMenuW(m, MF_STRING, 7300, L"Launch profiles...");
    vector<std::pair<int, int>> plugItems;   // (plugin, action) per menu id 7400+
    {
        HMENU pm = CreatePopupMenu();
        for (int pi = 0; pi < (int)g_plugins.size(); pi++) if (g_plugins[pi].on)
            for (int ai = 0; ai < (int)g_plugins[pi].acts.size(); ai++) {
                const PlugAction& a = g_plugins[pi].acts[ai];
                if (a.when != L"menu" || !PlugMatches(a, g) || plugItems.size() >= 90) continue;
                AppendMenuW(pm, MF_STRING, 7400 + (int)plugItems.size(), a.name.c_str());
                plugItems.push_back({pi, ai});
            }
        if (!plugItems.empty()) AppendMenuW(m, MF_POPUP, (UINT_PTR)pm, L"Plugins"); else DestroyMenu(pm);
    }
    HMENU stm = CreatePopupMenu();
    for (int k = 0; k < 5; k++) AppendMenuW(stm, MF_STRING | (g.status == k ? MF_CHECKED : 0), 7100 + k, STATUS_NAMES[k]);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)stm, L"Status");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g.installed ? 0 : MF_GRAYED), M_BROWSE, L"Browse local files");
    if (g.steam) {   // Steam's own actions via the steam:// protocol (Valve notes some commands may stop working)
        HMENU sm = CreatePopupMenu();
        AppendMenuW(sm, MF_STRING, M_ST_LIBRARY, L"Show in Steam library");
        AppendMenuW(sm, MF_STRING, M_ST_PROPS, L"Steam properties...");
        AppendMenuW(sm, MF_STRING, M_STORE, L"Store page");
        AppendMenuW(sm, MF_SEPARATOR, 0, nullptr);
        UINT need = g.installed ? 0 : MF_GRAYED;
        AppendMenuW(sm, MF_STRING | need, M_ST_VERIFY, L"Verify integrity of game files");
        AppendMenuW(sm, MF_STRING | need, M_ST_BACKUP, L"Back up game files...");
        AppendMenuW(sm, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sm, MF_STRING | ((g.running || !g.installed) ? MF_GRAYED : 0), M_ST_UNINSTALL, L"Uninstall...");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)sm, L"Steam");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, M_HIDE, ((g.hidden ? L"Unhide game" : L"Hide game") + KeyHint(L"Hide")).c_str());
    if ((!g.steam && !g.epic) || g.child) AppendMenuW(m, MF_STRING, M_REMOVE, L"Remove from library...");
    int cmd = DarkMenu(m, screen.x, screen.y, alignRight);
    DestroyMenu(m);
    if (cmd >= 7100 && cmd <= 7104) { SetStatus(gi, cmd - 7100); return; }
    if (cmd == 7300) { CustomizeWindowTab(gi, 3); return; }
    if (cmd == 7301) { int pi = GameByKey(g.parentKey); if (pi >= 0) ShowGame(pi); return; }
    if (cmd >= 7400 && cmd < 7400 + (int)plugItems.size()) { auto pa = plugItems[cmd - 7400]; PlugRun(g_plugins[pa.first], g_plugins[pa.first].acts[pa.second], g, L"", 0); return; }
    if (cmd >= 7200 && cmd <= 7203) { SetPh(gi, cmd - 7200, -2); return; }
    if (cmd >= 7210 && cmd <= 7218) { SetPh(gi, -1, PH_HUES[cmd - 7210]); return; }
    if (cmd == 7230) { SgdbDownload(gi); return; }
    if (cmd == 7231) { ArtPickerOpen(gi); return; }
    switch (cmd) {
    case M_PLAY: if (g.running) CloseGame(gi); else Launch(gi); break;
    case M_RENAME: CustomizeWindow(gi); break;
    case M_COVER: SetArt(gi, 0); break;
    case M_HERO: SetArt(gi, 1); break;
    case M_LOGO: SetArt(gi, 2); break;
    case M_LOGOPOS: CustomizeWindowTab(gi, 2); break;
    case M_RESET: ResetCustom(gi); break;
    case M_BROWSE: BrowseFiles(gi); break;
    case M_STORE: case M_ST_LIBRARY: case M_ST_PROPS: case M_ST_VERIFY: case M_ST_BACKUP: case M_ST_UNINSTALL: {
        const wchar_t* verb = cmd == M_STORE ? L"store/" : cmd == M_ST_LIBRARY ? L"nav/games/details/" : cmd == M_ST_PROPS ? L"gameproperties/"
                            : cmd == M_ST_VERIFY ? L"validate/" : cmd == M_ST_BACKUP ? L"backup/" : L"uninstall/";
        wstring u = wstring(L"steam://") + verb + g.appid;   // Steam shows its own confirmation for uninstall
        ShellExecuteW(g_hwnd, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    case M_FAV: SetFav(gi, !g.fav); break;
    case M_NEWCOL: NewCol(gi); break;
    case M_HIDE: SetHidden(gi, !g.hidden); break;
    case M_REMOVE: RemoveGame(gi); break;
    default:
        if (cmd >= M_COL0 && cmd < M_COL0 + (int)g_collections.size()) ToggleCol(gi, g_collections[cmd - M_COL0]);
    }
}
