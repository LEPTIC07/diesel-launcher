// Diesel Launcher - main window procedure and wWinMain
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_HOTKEY && wp == 1) { HotkeyPressed(); return 0; }
    if (g_bp) { LRESULT r; if (BpMsg(hwnd, msg, wp, lp, r)) return r; }
    if (msg == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    if (msg == WM_SETCURSOR && g_auto) { SetCursor(LoadCursor(nullptr, IDC_SIZENS)); return TRUE; }
    switch (msg) {
    case WM_NCACTIVATE:
        return DefWindowProcW(hwnd, msg, wp, -1);   // -1: don't repaint the (hidden) frame -> no white outline when inactive
    case WM_NCCALCSIZE:
        if (wp) {   // remove the standard frame but keep resize/snap behaviour
            if (IsZoomed(hwnd)) {   // maximized: exactly the monitor's work area (the frame metrics are not DPI-exact and left a light strip)
                auto* p = (NCCALCSIZE_PARAMS*)lp;
                MONITORINFO mi{sizeof(mi)};
                if (GetMonitorInfoW(MonitorFromRect(&p->rgrc[0], MONITOR_DEFAULTTONEAREST), &mi)) p->rgrc[0] = mi.rcWork;
            }
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &p);
        RECT r; GetClientRect(hwnd, &r);
        int b = S(6);
        if (!IsZoomed(hwnd)) {
            bool L = p.x < b, R = p.x >= r.right - b, T = p.y < b, B = p.y >= r.bottom - b;
            if (T && L) return HTTOPLEFT; if (T && R) return HTTOPRIGHT;
            if (B && L) return HTBOTTOMLEFT; if (B && R) return HTBOTTOMRIGHT;
            if (L) return HTLEFT; if (R) return HTRIGHT; if (T) return HTTOP; if (B) return HTBOTTOM;
        }
        if (p.y < TB()) { Hit* h = HitAt(p.x, p.y); if (h && (h->t == H_NAVBACK || h->t == H_NAVFWD || h->t == H_UNDO)) return HTCLIENT; }
        if (p.y < TB() && p.x >= (g_mini ? 0 : S(44)) && p.x < r.right - S(46) * (g_mini ? 2 : 6)) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && !g_menuDone) { g_menuDone = true; g_menuResult = 0; PostMessageW(hwnd, WM_NULL, 0, 0); }
        if (LOWORD(wp) != WA_INACTIVE) CheckInstalls();   // installed / uninstalled in Steam meanwhile?
        break;
    case WM_APP + 8: SgdbArrived((SgdbResult*)lp); return 0;
    case WM_APP + 10: EpicArtArrived((EpicArtResult*)lp); return 0;
    case WM_APP + 11: AchSumArrived((AchSumRes*)lp); return 0;
    case WM_APP + 12: ArtListArrived((ArtListRes*)lp); return 0;
    case WM_APP + 13: ArtGot((ArtGetJob*)lp); return 0;
    case WM_APP + 14: SizeArrived((SizeRes*)lp); return 0;
    case WM_APP + 16: VortexArrived((VxScan*)lp); StInvalidate(); return 0;
    case WM_APP + 15: FromTray(); if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE); SetForegroundWindow(hwnd); return 0;   // launched again
    case WM_APP + 9:
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) FromTray();
        else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) TrayMenu();
        return 0;
    case WM_APP + 2: g_steamErr.clear(); MergeOwned((vector<OwnedEntry>*)lp); StInvalidate(); return 0;
    case WM_APP + 3: ArtArrived((int)wp, (int)lp); return 0;
    case WM_APP + 4: {
        wstring code = lp ? L" (HTTP " + std::to_wstring((int)lp) + L")" : L"";
        if (wp == 1) g_steamErr = L"No connection to api.steampowered.com - check the internet connection or firewall.";
        else if (wp == 2) g_steamErr = !KeyLooksValid(g_apiKey)
            ? L"Steam rejected the key" + code + L". It doesn't look like a Web API key: it should be 32 characters, 0-9 and A-F."
            : L"Steam rejected the key" + code + L". Copy it again from steamcommunity.com/dev/apikey; a revoked or not yet confirmed key (Steam Guard approval in the app) is rejected.";
        else if (wp == 4) g_steamErr = L"Steam returned no games. In your Steam profile privacy settings, set 'Game details' to Public.";
        else g_steamErr = L"The Steam Web API returned an error" + code + L". Try again later.";
        Toast(wp == 2 ? L"Steam: the Web API key was rejected - see Settings > Steam" : L"Steam: " + g_steamErr, 8000);
        StInvalidate();
        return 0;
    }
    case WM_GETMINMAXINFO: ((MINMAXINFO*)lp)->ptMinTrackSize = {S(900), S(560)}; return 0;
    case WM_SIZE: if (wp == SIZE_MINIMIZED && g_trayMin) { ToTray(); return 0; } LayoutEdit(); InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_CLOSE: if (g_trayClose && !g_quitting) { ToTray(); return 0; } break;
    case WM_XBUTTONDOWN: return TRUE;
    case WM_MBUTTONDOWN: {
        if (g_auto) { AutoStop(); return 0; }
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (g_detail || p.y < TB()) return 0;
        g_auto = true; g_autoMoved = false; g_autoAt = p; g_autoSide = p.x < SW();
        SetCapture(hwnd); SetTimer(hwnd, 10, 15, nullptr); SetCursor(LoadCursor(nullptr, IDC_SIZENS)); InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MBUTTONUP: if (g_auto && g_autoMoved) AutoStop(); return 0;   // a click without moving keeps it on until the next click
    case WM_XBUTTONUP: NavGo(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? -1 : 1); return TRUE;
    case WM_SYSKEYDOWN:
        if (wp == VK_LEFT || wp == VK_RIGHT) { NavGo(wp == VK_LEFT ? -1 : 1); return 0; }
        if (wp != VK_F4 && !g_logoEdit && RunShortcut(wp)) return 0;
        break;
    case WM_EXITSIZEMOVE:   // remember a size dragged by hand
        if (!g_mini) CheckMonitor();
        if (!IsZoomed(hwnd) && !IsIconic(hwnd) && !g_mini) {
            RECT r; GetWindowRect(hwnd, &r);
            int w = r.right - r.left, h = r.bottom - r.top;
            if (w != g_winW || h != g_winH) { g_winW = w; g_winH = h; SaveInt(L"Width", w); SaveInt(L"Height", h); if (g_st.wnd) InvalidateRect(g_st.wnd, nullptr, FALSE); }
            SaveMonPrefs();
        }
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps); Paint(dc); EndPaint(hwnd, &ps); return 0; }
    case WM_APP:   // a cover finished loading
        if (!lp && wp < g_games.size() && !g_games[wp].loadTick) { g_games[wp].loadTick = GetTickCount64(); Animate(); }
        delete (Bitmap*)lp;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_APP + 1: if ((int)wp >= 0 && (int)wp < (int)g_games.size()) Log(L"Game closed: " + g_games[(int)wp].name + L" after " + std::to_wstring((long long)lp / 60) + L" min"); SessionEnded((int)wp, (long long)lp); return 0;                     // a game was closed
    case WM_APP + 6: AchArrived((AchSet*)lp); return 0;
    case WM_APP + 7: AchIconsArrived((AchIcons*)lp); return 0;
    case WM_APP + 5: delete (Bitmap*)lp; if (!g_collapsed) InvalidateRect(hwnd, nullptr, FALSE); return 0;   // a thumbnail arrived
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        vector<wstring> files;
        for (UINT k = 0; k < n; k++) { wchar_t f[MAX_PATH]; if (DragQueryFileW(d, k, f, MAX_PATH)) files.push_back(f); }
        DragFinish(d);
        SetForegroundWindow(hwnd);
        if (files.size() == 1) {   // one picture dropped on a cover, banner or logo: use it as custom art
            wstring ext = Lower(files[0].substr(files[0].find_last_of(L'.') + 1));
            if (ext == L"png" || ext == L"jpg" || ext == L"jpeg" || ext == L"bmp" || ext == L"gif") {
                POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
                int gi = -1, kind = 0;
                if (g_detail && g_sel >= 0) {
                    gi = g_sel;
                    if (g_logoImg && g_logoRect.Contains((REAL)pt.x, (REAL)pt.y)) kind = 2;
                    else if (g_pgCoverRect.Width > 0 && g_pgCoverRect.Contains((REAL)pt.x, (REAL)pt.y)) kind = 0;
                    else if (g_heroBox.Contains((REAL)pt.x, (REAL)pt.y)) kind = 1;
                    else gi = -1;
                } else if (Hit* h = HitAt(pt.x, pt.y)) { if ((h->t == H_TILE || h->t == H_SIDE) && h->idx >= 0) gi = h->idx; }
                if (gi < 0) { Toast(L"Drop the picture on a cover, or on the banner or logo of a game page", 4000); return 0; }
                Image* t = LoadImg(files[0]);
                if (!t) { Toast(L"This image can't be read.\nUse PNG, JPG, BMP or GIF.", 6000); return 0; }
                delete t;
                g_czPreKind = kind; g_czPreFile = files[0];   // artwork is changed in Customize: open it with the picture picked
                CustomizeWindowTab(gi, 1);
                return 0;
            }
        }
        for (auto& f : files) AddGame(f);
        return 0;
    }
    case WM_TIMER:
        if (wp == 3) { KillTimer(hwnd, 3); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (wp == 8) { KillTimer(hwnd, 8); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (wp == 10) { AutoTick(); return 0; }
        if (wp == 13) { SgdbAutoScan(); return 0; }   // missing artwork (if switched on)
        if (wp == 9) { KillTimer(hwnd, 9); if (g_xset && g_padIdx >= 0) { XVib z{0, 0}; g_xset((DWORD)g_padIdx, &z); } return 0; }
        if (wp == 4) { PadPoll(); return 0; }
        if (wp == 5) { CloseGameTick(); return 0; }
        if (wp == 6) { EvictCovers(); return 0; }
        if (wp == 7) {   // every 2 s; every 10 s while hidden, minimized or a game runs (unless Steam is downloading)
            static int skip = 0;
            DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            bool bg = !IsWindowVisible(hwnd) || IsIconic(hwnd) || g_sessions > 0 || pid != GetCurrentProcessId();
            bool busy = false; for (auto& gm : g_games) if (gm.dl == 1 || gm.dl == 4) { busy = true; break; }
            if (bg && !busy && ++skip % 5) return 0;
            PollSteam(); return 0;
        }
        if (wp == 2) {
            g_fading = false;   // set again by any tile still fading during this paint
            bool more = StepAnims();
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
            if (!more && !g_fading) AnimStop();
            else if (!IsIconic(hwnd)) DwmFlush();   // wait for the next screen refresh: one frame per refresh, evenly spaced
            return 0;
        }
        if (wp == 1) {
            KillTimer(hwnd, 1);
            if (g_dragSlider) { SetTimer(hwnd, 1, 250, nullptr); return 0; }
            EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs);
            InterlockedIncrement(&g_gen);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, CR(COL_TEXT)); SetBkColor((HDC)wp, CR(COL_FIELD));
        return (LRESULT)g_editBrush;
    case WM_COMMAND:
        if ((HWND)lp == g_edit && HIWORD(wp) == EN_KILLFOCUS) { wchar_t b[256]; GetWindowTextW(g_edit, b, 256); AddRecentSearch(b); }
        if ((HWND)lp == g_edit && HIWORD(wp) == EN_CHANGE) {
            wchar_t b[256]; GetWindowTextW(g_edit, b, 256);
            g_filter = b; Refilter(); g_sideScroll = g_gridScroll = 0; if (g_detail) { g_detail = false; LayoutEdit(); }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE: {
        {
            POINT mp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (mp.x == g_lastMouse.x && mp.y == g_lastMouse.y) return 0;   // scrolling, not the mouse
            if (g_padActive && g_lastMouse.x >= 0) { g_padActive = false; InvalidateRect(hwnd, nullptr, FALSE); }   // mouse in use: hide pad hints
            g_lastMouse = mp;
        }
        if (g_auto) { if (abs(GET_Y_LPARAM(lp) - g_autoAt.y) > S(12)) g_autoMoved = true; SetCursor(LoadCursor(nullptr, IDC_SIZENS)); return 0; }
        if (g_dragSlider) { SliderTo(GET_X_LPARAM(lp)); return 0; }
        if (g_sbDrag) { ScrollbarTo(GET_Y_LPARAM(lp)); return 0; }
        if (g_heDrag >= 0) { g_heDragY = GET_Y_LPARAM(lp); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_downT == H_TILE && (wp & MK_LBUTTON)) {
            POINT mp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (!g_tileDrag && (abs(mp.x - g_downPt.x) > S(10) || abs(mp.y - g_downPt.y) > S(10))) { g_tileDrag = true; g_dragGi = g_downI; }
            if (g_tileDrag) { g_dragPt = mp; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        }
        if (g_logoDrag && g_logoImg) {
            REAL mx = (REAL)GET_X_LPARAM(lp), my = (REAL)GET_Y_LPARAM(lp);
            if (g_logoDrag == 1) {
                double lx = mx - g_dragDX - g_heroBox.X, ly = my - g_dragDY - g_heroBox.Y, lw = g_logoRect.Width, lh = g_logoRect.Height;
                double snap = S(10), Wb = g_heroBox.Width, Hb = g_heroBox.Height, mg = S(40);
                g_snapX = g_snapY = 0;
                if (GetKeyState(VK_MENU) >= 0) {   // hold Alt to place freely
                    if (fabs(lx + lw / 2 - Wb / 2) < snap) { lx = Wb / 2 - lw / 2; g_snapX = 1; }
                    else if (fabs(lx - mg) < snap) { lx = mg; g_snapX = 2; }
                    else if (fabs(lx + lw - (Wb - mg)) < snap) { lx = Wb - mg - lw; g_snapX = 3; }
                    if (fabs(ly + lh / 2 - Hb / 2) < snap) { ly = Hb / 2 - lh / 2; g_snapY = 1; }
                    else if (fabs(ly + lh - (Hb - S(28))) < snap) { ly = Hb - S(28) - lh; g_snapY = 3; }
                }
                g_ex = lx / Wb; g_ey = ly / Hb;
            } else {
                g_ew = (mx - g_logoRect.X) / g_heroBox.Width;
            }
            ClampLogo();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        HitType t = h ? h->t : H_NONE; int i = h ? h->idx : -1, sl = h ? h->slot : 0;
        if (t != g_hovT || i != g_hovI || sl != g_hovSlot) {
            if (t == H_TILE) Snd(SND_HOVER);
            g_hovT = t; g_hovI = i; g_hovSlot = sl; g_navR = -1; Animate(); InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tm{sizeof(tm), TME_LEAVE, hwnd, 0}; TrackMouseEvent(&tm);
        return 0;
    }
    case WM_MOUSELEAVE: case WM_NCMOUSEMOVE:
        if (g_hovT != H_NONE) { g_hovT = H_NONE; g_hovI = -1; Animate(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            if (g_logoDrag == 2 || g_hovT == H_LOGO_SIZE) { SetCursor(LoadCursor(nullptr, IDC_SIZENWSE)); return TRUE; }
            if (g_logoDrag == 1 || g_hovT == H_LOGO) { SetCursor(LoadCursor(nullptr, IDC_SIZEALL)); return TRUE; }
            if (g_heDrag >= 0 || (g_hovT == H_HEDIT && g_hovI / 10000 == 10)) { SetCursor(LoadCursor(nullptr, IDC_SIZENS)); return TRUE; }
            bool hand = g_hovT == H_TILE || g_hovT == H_SIDE || g_hovT == H_PLAY || g_hovT == H_BACK || g_hovT == H_BROWSE ||
                        g_hovT == H_STORE || g_hovT == H_MANAGE || g_hovT == H_SETTINGS || g_hovT == H_TOGGLE ||
                        g_hovT == H_LOGO_DONE || g_hovT == H_LOGO_CANCEL || g_hovT == H_LOGO_RESET ||
                        g_hovT == H_COLCARD || g_hovT == H_BULK;
            SetCursor(LoadCursor(nullptr, hand ? IDC_HAND : IDC_ARROW)); return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        if (g_auto) { AutoStop(); return 0; }
        SetFocus(hwnd);
        Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (g_fltOpen && (!h || (h->t != H_FLTCHIP && h->t != H_FLTPANEL && h->t != H_FILTER))) { g_fltOpen = false; g_downT = H_NONE; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_viewOpen && (!h || (h->t != H_VIEWITEM && h->t != H_VIEWPANEL && h->t != H_VIEW && h->t != H_TAB))) { g_viewOpen = false; g_downT = H_NONE; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_sortOpen && (!h || (h->t != H_SORTITEM && h->t != H_SORTPANEL && h->t != H_SORT))) { g_sortOpen = false; g_downT = H_NONE; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        g_downT = h ? h->t : H_NONE; g_downI = h ? h->idx : -1;
        if (h && h->t == H_HEDIT && h->idx / 10000 == 10) {   // Edit Home: grab a row
            g_heDrag = h->idx % 10000; g_heDragY = GET_Y_LPARAM(lp); g_heGrab = (int)(GET_Y_LPARAM(lp) - (g_heRowsY + g_heDrag * g_heRowH));
            SetCapture(hwnd); InvalidateRect(hwnd, nullptr, FALSE); return 0;
        }
        g_downPt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        SetCapture(hwnd);
        if (g_downT == H_SCROLL) ScrollbarDown(GET_Y_LPARAM(lp));
        if (g_downT == H_SLIDER) SetPerRow(g_perRow + (GET_X_LPARAM(lp) < (g_sliderTrack.left + g_sliderTrack.right) / 2 ? -1 : 1));
        if (g_downT == H_LOGO) { g_logoDrag = 1; g_dragDX = GET_X_LPARAM(lp) - g_logoRect.X; g_dragDY = GET_Y_LPARAM(lp) - g_logoRect.Y; }
        if (g_downT == H_LOGO_SIZE) g_logoDrag = 2;
        return 0;
    }
    case WM_LBUTTONUP: {
        ReleaseCapture();
        if (g_dragSlider) { g_dragSlider = false; g_downT = H_NONE; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_heDrag >= 0) {
            int from = g_heDrag, to = std::max(0, std::min((int)g_shelves.size() - 1, (int)floorf((GET_Y_LPARAM(lp) - g_heGrab + g_heRowH / 2 - g_heRowsY) / g_heRowH)));
            g_heDrag = -1; g_downT = H_NONE;
            HomeEditMove(from, to);
            InvalidateRect(hwnd, nullptr, FALSE); return 0;
        }
        if (g_sbDrag) { g_sbDrag = false; g_downT = H_NONE; ReleaseCapture(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_tileDrag) { g_tileDrag = false; TileDrop(); g_downT = H_NONE; ReleaseCapture(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_logoDrag) { g_logoDrag = 0; g_snapX = g_snapY = 0; g_downT = H_NONE; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (h && h->t == g_downT && h->idx == g_downI) DoClick(h->t, h->idx);
        g_downT = H_NONE;
        return 0;
    }
    case WM_RBUTTONUP: {   // right-click a game = customise menu
        if (g_logoEdit) return 0;
        POINT sp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        Hit* h = HitAt(sp.x, sp.y);
        int gi = -1;
        if (h && h->t == H_COLCARD) { ClientToScreen(hwnd, &sp); CardMenu(h->idx, sp); return 0; }
        if (h && h->t == H_SIDE_HDR) { ClientToScreen(hwnd, &sp); SideGroupMenu(h->idx, sp); return 0; }
        if (h && h->t == H_TOOL && g_detail) { ClientToScreen(hwnd, &sp); ToolMenu(g_sel, h->idx, sp); return 0; }
        if (h && h->t == H_VIEWITEM && h->idx < (int)g_vitems.size() && g_vitems[h->idx].mode == V_COL) {
            ClientToScreen(hwnd, &sp); wstring c = g_vitems[h->idx].col; g_viewOpen = false;
            HMENU m = CreatePopupMenu(); AppendMenuW(m, MF_STRING, 1, L"Rename collection..."); AppendMenuW(m, MF_STRING, 2, L"Delete collection...");
            int cmd = DarkMenu(m, sp.x, sp.y, false); DestroyMenu(m);
            if (cmd == 1) RenameCollection(c); else if (cmd == 2) DeleteCollection(c);
            InvalidateRect(hwnd, nullptr, FALSE); return 0;
        }
        if (h && h->t == H_TILE && g_selSet.count(h->idx) && g_selSet.size() > 1) { ClientToScreen(hwnd, &sp); BulkMenu(sp); return 0; }
        if (h && (h->t == H_TILE || h->t == H_SIDE)) gi = h->idx;
        else if (g_detail && g_sel >= 0 && sp.x >= SW()) gi = g_sel;
        if (gi < 0) { if (!g_detail && sp.x >= SW() && sp.y > TB() + S(62) && !h) { ClientToScreen(hwnd, &sp); BackgroundMenu(sp); } return 0; }
        ClientToScreen(hwnd, &sp);
        GameMenu(gi, sp);
        return 0;
    }
    case WM_CONTEXTMENU:
        if (lp == -1 && g_detail && g_sel >= 0) { POINT p; GetCursorPos(&p); GameMenu(g_sel, p); return 0; }   // menu key
        break;
    case WM_LBUTTONDBLCLK:   // double-click a cover = play right away
        if (g_logoEdit) return 0;
        if (g_lastTile >= 0 && GetTickCount() - g_lastTileTime <= GetDoubleClickTime()) { int t = g_lastTile; g_lastTile = -1; if (g_clickPlay) ShowGame(t); else Launch(t); }
        else { Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); if (h && h->t == H_SIDE) Launch(h->idx); }
        return 0;
    case WM_MOUSEWHEEL: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(hwnd, &p);
        if (g_artOpen) { g_artScroll = std::max(0, std::min(g_artMax, g_artScroll - GET_WHEEL_DELTA_WPARAM(wp) * S(130) / WHEEL_DELTA)); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_achOpen) { g_achScroll = std::max(0, std::min(g_achMax, g_achScroll - GET_WHEEL_DELTA_WPARAM(wp) * S(130) / WHEEL_DELTA)); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_logoEdit && g_ew > 0) {   // scale logo around its centre
            double f = pow(1.06, GET_WHEEL_DELTA_WPARAM(wp) / (double)WHEEL_DELTA);
            double cxF = g_ex + g_ew / 2, hOld = g_logoRect.Height / g_heroBox.Height, cyF = g_ey + hOld / 2;
            g_ew *= f;
            g_ex = cxF - g_ew / 2; g_ey = cyF - hOld * f / 2;
            ClampLogo();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if ((GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) && !g_detail) { SetPerRow(g_perRow - (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1)); return 0; }
        if ((GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) && !g_detail && p.x >= SW()) {   // shift+wheel scrolls a shelf sideways
            int k = ShelfAt(p.y);
            if (k >= 0) { g_shelfTgt[k] -= GET_WHEEL_DELTA_WPARAM(wp) * S(160) / WHEEL_DELTA; Animate(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        }
        int d = -GET_WHEEL_DELTA_WPARAM(wp) * S(120) * g_scrollPct / 100 / WHEEL_DELTA;
        if (p.x < SW()) g_sideScroll = std::max(0, std::min(g_sideScroll + d, g_sideMax));
        else if (!g_detail) g_gridScroll = std::max(0, std::min(g_gridScroll + d, g_gridMax));
        Animate();   // the animation timer paints the next frame; no extra paint here
        return 0;
    }
    case WM_MOUSEHWHEEL: {   // tilt wheel / touchpad sideways
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(hwnd, &p);
        int k = g_detail ? -1 : ShelfAt(p.y);
        if (k >= 0) { g_shelfTgt[k] += GET_WHEEL_DELTA_WPARAM(wp) * S(160) / WHEEL_DELTA; Animate(); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && g_auto) { AutoStop(); return 0; }
        if (!g_logoEdit && !g_achOpen && !g_artOpen && RunShortcut(wp)) return 0;
        if (wp == VK_TAB && GetKeyState(VK_CONTROL) >= 0 && !g_logoEdit && !g_achOpen) {   // Tab / Shift+Tab: next / previous tab
            static const int order[3] = {V_HOME, V_ALL, V_COLLECTIONS};
            int k = 1; for (int i = 0; i < 3; i++) if (order[i] == g_viewMode) k = i;
            if (!g_detail) k = (k + (GetKeyState(VK_SHIFT) < 0 ? 2 : 1)) % 3;   // from a game page: back to the same tab
            Snd(SND_HOVER); SetView(order[k]); return 0;
        }
        if (wp == VK_SPACE && !g_detail && g_hovT == H_TILE && g_hovI >= 0) { ShowGame(g_hovI); return 0; }
        if (wp == VK_ESCAPE && g_artOpen) { g_artOpen = false; ArtFree(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (wp == VK_ESCAPE && g_homeEdit) { g_homeEdit = false; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (wp == VK_ESCAPE && (g_fltOpen || g_viewOpen || g_sortOpen)) { g_fltOpen = g_viewOpen = g_sortOpen = false; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (g_logoEdit) {
            int st = GetKeyState(VK_SHIFT) < 0 ? 10 : 1;
            if (wp == VK_ESCAPE) EndLogoEdit(0);
            else if (wp == VK_RETURN) EndLogoEdit(1);
            else if (wp == VK_LEFT) LogoNudge(-st, 0, 1); else if (wp == VK_RIGHT) LogoNudge(st, 0, 1);
            else if (wp == VK_UP) LogoNudge(0, -st, 1); else if (wp == VK_DOWN) LogoNudge(0, st, 1);
            else if (wp == VK_ADD || wp == VK_OEM_PLUS) LogoNudge(0, 0, st > 1 ? 1.1 : 1.02);
            else if (wp == VK_SUBTRACT || wp == VK_OEM_MINUS) LogoNudge(0, 0, st > 1 ? 1 / 1.1 : 1 / 1.02);
            else if (wp >= '1' && wp <= '9') SetLogoAnchor((int)(wp - '1'));
            return 0;
        }
        if (g_achOpen) {
            if (wp == VK_ESCAPE || wp == VK_BACK) g_achOpen = false;
            else if (wp == VK_DOWN) AchFocusMove(1);
            else if (wp == VK_UP) AchFocusMove(-1);
            else if (wp == VK_NEXT) AchFocusMove(6);
            else if (wp == VK_PRIOR) AchFocusMove(-6);
            else if (wp == VK_TAB) { g_achFilter = (g_achFilter + (GetKeyState(VK_SHIFT) < 0 ? 2 : 1)) % 3; g_achScroll = 0; g_achFocus = -1; }
            else if (wp == 'S') { g_achSort = (g_achSort + 1) % 4; g_achScroll = 0; g_achFocus = -1; }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == VK_ESCAPE && (!g_selSet.empty() || !g_pendingCol.empty())) { g_pendingCol.clear(); ClearSelection(); }
        else if (wp == 'A' && GetKeyState(VK_CONTROL) < 0 && !g_detail) SelectAll();
        else if (wp == VK_ESCAPE && g_detail) ShowLibrary();
        else if (wp == VK_RETURN && g_detail && g_sel >= 0) { if (!g_games[g_sel].running) Launch(g_sel); }
        else if (GetKeyState(VK_CONTROL) >= 0 && NavKey(wp)) {}
        return 0;
    case WM_CHAR:   // just start typing to search
        if (wp >= 33 && wp != 127 && GetKeyState(VK_CONTROL) >= 0 && !g_logoEdit && !g_achOpen) {
            if (g_detail) ShowLibrary();
            SetFocus(g_edit); SendMessageW(g_edit, WM_CHAR, wp, lp); return 0;
        }
        break;
    case WM_DESTROY: {
        if (g_inTray) TrayIcon(false);
        WritePrivateProfileStringW(L"Launcher", L"LastGame", g_detail && g_sel >= 0 ? g_games[g_sel].key.c_str() : L"", g_ini.c_str());
        wchar_t b[32]; swprintf(b, 32, L"%.4f", g_gridMax > 0 ? g_gridPos / g_gridMax : 0.0);
        WritePrivateProfileStringW(L"Launcher", L"LastScroll", b, g_ini.c_str());
        Log(L"Launcher closed");
        PostQuitMessage(0); return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    {   // only one launcher: a second start brings the running one to the front (also out of the tray)
        HANDLE mx = CreateMutexW(nullptr, TRUE, L"DieselLauncher_SingleInstance");
        if (mx && GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND other = FindWindowW(L"DieselLauncher", nullptr);
            if (other) { DWORD pid = 0; GetWindowThreadProcessId(other, &pid); AllowSetForegroundWindow(pid); PostMessageW(other, WM_APP + 15, 0, 0); }
            return 0;
        }
    }
    HDC sdc = GetDC(nullptr);
    g_dpiScale = g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    GdiplusStartupInput gsi; ULONG_PTR tok;
    GdiplusStartup(&tok, &gsi, nullptr);

    HWND card = StartCard();
    LoadAll();
    LoadPlugins();
    LogRotate();
    InstallCrashHandler();
    {
        int st = 0, ep = 0, ot = 0; for (auto& g : g_games) if (!g.removed) (g.steam ? st : g.epic ? ep : ot)++;
        Log(L"---- Diesel Launcher " APP_VERSION L" started (built " + wstring(_CRT_WIDE(__DATE__)) + L") - " + std::to_wstring(st) + L" Steam, " + std::to_wstring(ep) + L" Epic, " + std::to_wstring(ot) + L" other games");
        if (Exists(g_dir + L"\\crash.txt")) Log(L"Note: crash.txt from an earlier crash is in the launcher folder");
    }
    g_uiScale = std::max(80, std::min(140, IniInt(L"Launcher", L"UiSize", 100)));
    g_scale = g_dpiScale * g_uiScale / 100.0;
    g_gapPx = std::max(4, std::min(48, IniInt(L"Launcher", L"CoverSpacing", 20)));
    g_hoverLift = IniInt(L"Launcher", L"HoverLift", 1) != 0;
    g_hoverBox = IniInt(L"Launcher", L"HoverNameBox", 1) != 0;
    g_sndOn = IniInt(L"Launcher", L"Sounds", 1) != 0;
    g_splashOn = IniInt(L"Launcher", L"LaunchSplash", 1) != 0;
    g_padHints = IniInt(L"Launcher", L"ControllerHints", 1) != 0;
    g_sndVol = std::max(0, std::min(100, IniInt(L"Launcher", L"SoundVolume", 60)));
    g_sndHover = IniInt(L"Launcher", L"SoundHover", 1) != 0;
    g_sndClick = IniInt(L"Launcher", L"SoundClick", 1) != 0;
    g_sndLaunch = IniInt(L"Launcher", L"SoundLaunch", 1) != 0;
    g_flt = IniInt(L"Launcher", L"Filters", 0) & 0x1fff3;   // bits 2 / 3 (last 2 weeks, 10+ hours) were removed
    g_tileStyle = std::max(0, std::min(2, IniInt(L"Launcher", L"TileStyle", 0)));
    g_pageStyle = std::max(0, std::min(2, IniInt(L"Launcher", L"PageStyle", 0)));
    g_trayMin = IniInt(L"Launcher", L"TrayMinimize", 0) != 0;
    g_roundMode = std::max(0, std::min(2, IniInt(L"Launcher", L"Corners", 1)));
    g_coverAspect = std::max(0, std::min(2, IniInt(L"Launcher", L"CoverShape", 0)));
    g_playCol = std::max(0, std::min(2, IniInt(L"Launcher", L"PlayButton", 0)));
    g_textPct = std::max(85, std::min(130, IniInt(L"Launcher", L"TextSize", 100)));
    g_tbPx = std::max(30, std::min(56, IniInt(L"Launcher", L"TitleBarHeight", 36)));
    g_sideRowMode = std::max(0, std::min(2, IniInt(L"Launcher", L"SidebarRows", 1)));
    g_animMode = std::max(0, std::min(3, IniInt(L"Launcher", L"Animations", 2)));
    g_dateFmt = std::max(0, std::min(2, IniInt(L"Launcher", L"DateFormat", 0)));
    g_playFmt = std::max(0, std::min(1, IniInt(L"Launcher", L"PlayTimeFormat", 0)));
    g_scrollPct = std::max(50, std::min(200, IniInt(L"Launcher", L"ScrollSpeed", 100)));
    g_clickPlay = IniInt(L"Launcher", L"ClickToPlay", 0) != 0;
    g_pgChips = IniInt(L"Launcher", L"PageChips", 1) != 0; g_pgAch = IniInt(L"Launcher", L"PageAchievements", 1) != 0;
    g_showSize = IniInt(L"Launcher", L"ShowSize", 1) != 0; g_sizeOnCovers = IniInt(L"Launcher", L"SizeOnCovers", 0) != 0;
    g_pgLength = IniInt(L"Launcher", L"PageLength", 1) != 0; g_pgTools = IniInt(L"Launcher", L"PageTools", 1) != 0; g_pgLoc = IniInt(L"Launcher", L"PageLocation", 1) != 0;
    g_titleText = IniStr(L"Launcher", L"TitleText");
    g_animOff = IniInt(L"Launcher", L"AnimOff", 0);
    g_styleApplied = std::max(0, std::min(STYLE_COUNT, IniInt(L"Launcher", L"StylePreset", 0))) - 1;
    g_toastsOn = IniInt(L"Launcher", L"Toasts", 1) != 0;
    g_bellOn = IniInt(L"Launcher", L"BellButton", 1) != 0;
    g_notifDl = IniInt(L"Launcher", L"DownloadMessages", 1) != 0;
    g_notifSound = IniInt(L"Launcher", L"MessageSound", 0) != 0;
    g_statusBadges = IniInt(L"Launcher", L"StatusIcons", 1) != 0;
    g_discordOn = IniInt(L"Launcher", L"Discord", 0) != 0;
    g_trayClose = IniInt(L"Launcher", L"TrayClose", 0) != 0;
    g_tabsCompact = IniInt(L"Launcher", L"CompactTabs", 1) != 0;
    g_homeShelves = IniInt(L"Launcher", L"HomeShelves", 1) != 0;
    g_badges = IniInt(L"Launcher", L"CoverBadges", 1) != 0;
    g_titleCount = IniInt(L"Launcher", L"TitleCount", 1) != 0;
    g_navBtns = IniInt(L"Launcher", L"NavButtons", 1) != 0;
    g_sideW = std::max(200, std::min(400, IniInt(L"Launcher", L"SidebarWidth", 270)));
    { wstring fn = IniStr(L"Launcher", L"Font", L"Segoe UI"); for (auto c : FONT_CHOICES) if (fn == c) g_fontName = c; }
    {   // which tab opens at start
        g_startView = std::max(0, std::min(5, IniInt(L"Launcher", L"StartView", 5)));
        wstring v = g_startView == 0 ? IniStr(L"Launcher", L"LastView", L"home") : g_startView == 5 ? L"home" : g_startView == 2 ? L"collections" : g_startView == 3 ? L"fav" : g_startView == 4 ? L"installed" : L"all";
        if (v == L"home") g_viewMode = V_HOME; else if (v == L"collections") g_viewMode = V_COLLECTIONS; else if (v == L"fav") g_viewMode = V_FAV; else if (v == L"installed") g_viewMode = V_INSTALLED;
        else if (v.rfind(L"col:", 0) == 0 && v.size() > 4) { g_viewMode = V_COL; g_viewCol = v.substr(4); }
    }
    NavRecord();   // first history entry: the start view
    {
        wstring sp = Lower(IniStr(L"Launcher", L"SoundStyle", L"soft"));
        g_sndPack = sp == L"retro" ? 1 : sp == L"diesel" ? 2 : 0;
    }
    BuildSounds();
    {
        wstring bm = Lower(IniStr(L"Launcher", L"BackgroundMode", L"theme"));
        g_bgMode = bm == L"image" ? 1 : bm == L"lastplayed" ? 2 : 0;
        g_bgImage = Resolve(IniStr(L"Launcher", L"BackgroundImage"));
        g_bgDim = std::max(0, std::min(95, IniInt(L"Launcher", L"BackgroundDim", 65)));
        g_bgBlur = std::max(0, std::min(10, IniInt(L"Launcher", L"BackgroundBlur", 4)));
    }
    Refilter();
    g_perRow = std::max(ROW_MIN, std::min(ROW_MAX, IniInt(L"Launcher", L"GamesPerRow", 6)));
    {
        wstring sv = IniStr(L"Launcher", L"Shelves", L"recent@2|added|fav|unplayed"), cur;
        g_homeHero = IniInt(L"Launcher", L"HomeHero", 1) != 0;
        if (Lower(sv) != L"none")
            for (wchar_t c : sv + L"|") { if (c == L'|') { if (!cur.empty()) g_shelves.push_back(cur); cur.clear(); } else cur += c; }
    }
    g_collapsed = IniInt(L"Launcher", L"SidebarCollapsed", 0) != 0;
    g_sideCovers = IniInt(L"Launcher", L"SidebarCovers", 1) != 0;
    g_restoreAfter = IniInt(L"Launcher", L"RestoreAfterGame", 1) != 0;
    {
        wstring sb = Lower(IniStr(L"Launcher", L"SortBy", L"name"));
        g_sort = sb == L"lastplayed" ? 1 : sb == L"playtime" ? 2 : sb == L"size" ? 3 : sb == L"added" ? 4 : 0;
        wstring cg = IniStr(L"Launcher", L"ClosedGroups"), cur;
        for (wchar_t c : cg + L"|") { if (c == L'|') { if (!cur.empty()) g_closedGroups.push_back(cur); cur.clear(); } else cur += c; }
        Refilter();
    }
    g_tileW = S(150); g_tileH = S(225);   // replaced on first paint from the window width

    CreateFonts();

    InitializeCriticalSection(&g_cs);
    g_evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(hi, MAKEINTRESOURCE(1));
    wc.lpszClassName = L"DieselLauncher";
    RegisterClassW(&wc);

    int w = g_winW, h = g_winH;   // window size in pixels, as written in the ini
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min(w, (int)(wa.right - wa.left)); h = std::min(h, (int)(wa.bottom - wa.top));
    int x = wa.left + ((wa.right - wa.left) - w) / 2, y = wa.top + ((wa.bottom - wa.top) - h) / 2;

    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"Diesel Launcher",
                             WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
                             x, y, w, h, nullptr, nullptr, hi, nullptr);
    SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    DragAcceptFiles(g_hwnd, TRUE);
    DarkTitle(g_hwnd);
    {   // Windows 11 draws a light 1-px border around windows: none for ours
        COLORREF none = 0xFFFFFFFE; DwmSetWindowAttribute(g_hwnd, 34 /* DWMWA_BORDER_COLOR */, &none, sizeof(none));
        MARGINS m{0, 0, 0, 0}; DwmExtendFrameIntoClientArea(g_hwnd, &m);
    }

    g_editBrush = CreateSolidBrush(CR(COL_FIELD));
    g_editFont = CreateFontW(-S(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, g_fontName.c_str());
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, g_hwnd, nullptr, hi, nullptr);
    SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search games");
    DragAcceptFiles(g_hwnd, TRUE);   // drop .exe files / shortcuts to add games
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_editFont, TRUE);
    SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search");
    SetWindowSubclass(g_edit, EditProc, 1, 0);
    LayoutEdit();

    CreateThread(nullptr, 0, Loader, nullptr, 0, nullptr);
    StartOwnedFetch();
    PadInit();
    SetTimer(g_hwnd, 4, 30, nullptr);   // controller polling
    SetTimer(g_hwnd, 6, 2000, nullptr); // cover cache clean-up
    SetTimer(g_hwnd, 7, 2000, nullptr); // Steam installs / downloads / updates
    {   // explicit big + small window icons (taskbar, Alt+Tab)
        HICON big = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
        HICON sm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
        if (big) SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, (LPARAM)big);
        if (sm) SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)sm);
    }

    {   // show it hidden from the compositor until the first frame is painted: no white flash / outline at start
        BOOL cloak = TRUE; DwmSetWindowAttribute(g_hwnd, 13 /* DWMWA_CLOAK */, &cloak, sizeof(cloak));
        ShowWindow(g_hwnd, g_startMax ? SW_MAXIMIZE : SW_SHOW);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        RedrawWindow(g_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_UPDATENOW);
        cloak = FALSE; DwmSetWindowAttribute(g_hwnd, 13, &cloak, sizeof(cloak));
    }
    if (card) DestroyWindow(card);
    if (AutostartOn()) SetAutostart(true);   // keeps the path right if the launcher folder moved
    g_lastMon = MonKey();
    StartEpicArt();
    StartSizeScan();
    LoadAchSum(); RequestAchSums();
    {   // where you left off
        wstring lg = IniStr(L"Launcher", L"LastGame");
        if (!lg.empty()) for (int i = 0; i < (int)g_games.size(); i++) if (g_games[i].key == lg && !g_games[i].removed) { g_sel = i; g_detail = true; LayoutEdit(); NavRecord(); break; }
        double f = _wtof(IniStr(L"Launcher", L"LastScroll").c_str());
        if (f > 0 && f <= 1) g_scrollAnchor = f;
    }
    if (!(g_animOff & AN_EMBLEM) && g_animMode) { g_embSpinStart = GetTickCount64(); Animate(); }
    LoadKeys();
    ScanThemeFiles();
    { wstring tf = IniStr(L"Launcher", L"ThemeFile"); if (!tf.empty()) g_themeApplied = Resolve(tf); }
    g_hotkey = std::max(0, std::min(4, IniInt(L"Launcher", L"Hotkey", 1)));
    g_hotkeyBp = IniInt(L"Launcher", L"HotkeyBigPicture", 0) != 0;
    RegisterLauncherHotkey(false);
    SetTimer(g_hwnd, 13, 30000, nullptr);
    if (IniInt(L"Launcher", L"ImportPlaytime", 0)) ImportPlaytime(true);   // GOG Galaxy / itch play time
    if (IniInt(L"Launcher", L"StartBigPicture", 0)) ToggleBigPicture();
    UpdateWindow(g_hwnd);
    SetFocus(g_hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) { TranslateMessage(&m); DispatchMessageW(&m); }
    ExitProcess(0);   // loader thread may still be busy; skip orderly GDI+ teardown
}
