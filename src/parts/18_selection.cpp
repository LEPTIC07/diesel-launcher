// Diesel Launcher - multiple selection, collections, Home rows, sorting
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- multiple selection + collections actions
static void SetView(int mode, const wstring& col);
static void RenameCollection(const wstring& name) {
    wstring v = name;
    if (!InputBox(L"Rename collection", L"New name for \"" + name + L"\":", v) || !CleanName(v)) return;
    for (auto& g : g_games) {
        if (g.removed || !HasCol(g, name)) continue;
        for (auto& c : g.cols) if (!_wcsicmp(c.c_str(), name.c_str())) c = v;
        std::sort(g.cols.begin(), g.cols.end());
        g.cols.erase(std::unique(g.cols.begin(), g.cols.end()), g.cols.end());
        SaveCols(g);
    }
    if (g_viewMode == V_COL) SetView(V_COL, v); else { Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); }
}
static void DeleteCollection(const wstring& name) {
    if (!DarkConfirm((L"Delete the collection \"" + name + L"\"?\nThe games stay in your library."), L"Yes", L"DeleteCollection")) return;
    for (auto& g : g_games) {
        if (g.removed || !HasCol(g, name)) continue;
        g.cols.erase(std::remove_if(g.cols.begin(), g.cols.end(), [&](const wstring& c) { return !_wcsicmp(c.c_str(), name.c_str()); }), g.cols.end());
        SaveCols(g);
    }
    if (g_viewMode == V_COL) SetView(V_ALL, L""); else { Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); }
}

static void ClearSelection() { g_selSet.clear(); g_selAnchor = -1; InvalidateRect(g_hwnd, nullptr, FALSE); }
static void SelectClick(int gi, bool range) {
    g_lastTile = -1;
    if (range && g_selAnchor >= 0) {
        auto a = std::find(g_view.begin(), g_view.end(), g_selAnchor), b = std::find(g_view.begin(), g_view.end(), gi);
        if (a != g_view.end() && b != g_view.end()) {
            if (a > b) std::swap(a, b);
            for (auto it = a; it <= b; ++it) g_selSet.insert(*it);
            Snd(SND_CLICK);
            InvalidateRect(g_hwnd, nullptr, FALSE);
            return;
        }
    }
    if (g_selSet.count(gi)) g_selSet.erase(gi); else g_selSet.insert(gi);
    g_selAnchor = gi;
    Snd(SND_CLICK);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SelectAll() { for (int gi : g_view) g_selSet.insert(gi); InvalidateRect(g_hwnd, nullptr, FALSE); }

static void BulkAddCol(const wstring& name) {
    int n = 0;
    for (int gi : g_selSet) { Game& g = g_games[gi]; if (!HasCol(g, name)) { g.cols.push_back(name); SaveCols(g); n++; } }
    Refilter();
    Toast(L"Added " + std::to_wstring(n) + (n == 1 ? L" game to " : L" games to ") + name);
}
static void BulkRemoveCol(const wstring& name) {
    for (int gi : g_selSet) {
        Game& g = g_games[gi];
        g.cols.erase(std::remove_if(g.cols.begin(), g.cols.end(), [&](const wstring& c) { return !_wcsicmp(c.c_str(), name.c_str()); }), g.cols.end());
        SaveCols(g);
    }
    Toast(L"Removed " + std::to_wstring(g_selSet.size()) + L" from " + name);
    ClearSelection();
    Refilter();
}
static bool SelAllFav() { for (int gi : g_selSet) if (!g_games[gi].fav) return false; return !g_selSet.empty(); }
static void BulkFav() {
    bool on = !SelAllFav();
    for (int gi : g_selSet) { Game& g = g_games[gi]; g.fav = on; CustSet(g.key, L"Favorite", on ? L"1" : L""); }
    Refilter();
    Toast(on ? L"Added to Favorites" : L"Removed from Favorites");
}
static void BulkHide() {
    bool on = g_viewMode != V_HIDDEN;
    for (int gi : g_selSet) { Game& g = g_games[gi]; g.hidden = on; CustSet(g.key, L"Hidden", on ? L"1" : L""); }
    Toast(std::to_wstring(g_selSet.size()) + (on ? L" hidden" : L" shown again"));
    ClearSelection();
    Refilter();
}
// pick a collection (or create one) for the selected games
static void BulkCollectionMenu(POINT p) {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < (int)g_collections.size(); i++) AppendMenuW(m, MF_STRING, 7000 + i, g_collections[i].c_str());
    if (!g_collections.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 6999, L"New collection...");
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    if (cmd == 6999) {
        wstring v;
        if (!InputBox(L"New collection", L"Collection name:", v) || !CleanName(v)) return;
        BulkAddCol(v);
    } else if (cmd >= 7000 && cmd < 7000 + (int)g_collections.size()) BulkAddCol(g_collections[cmd - 7000]);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BulkMenu(POINT p) {   // right-click on a selected game
    HMENU m = CreatePopupMenu(), cm = CreatePopupMenu();
    for (int i = 0; i < (int)g_collections.size(); i++) AppendMenuW(cm, MF_STRING, 7000 + i, g_collections[i].c_str());
    if (!g_collections.empty()) AppendMenuW(cm, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(cm, MF_STRING, 6999, L"New collection...");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)cm, (std::to_wstring(g_selSet.size()) + L" selected: add to collection").c_str());
    if (g_viewMode == V_COL) AppendMenuW(m, MF_STRING, 6001, (L"Remove from " + g_viewCol).c_str());
    AppendMenuW(m, MF_STRING, 6002, SelAllFav() ? L"Remove from Favorites" : L"Add to Favorites");
    AppendMenuW(m, MF_STRING, 6003, g_viewMode == V_HIDDEN ? L"Unhide" : L"Hide");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 6004, L"Select all");
    AppendMenuW(m, MF_STRING, 6005, L"Clear selection");
    { HMENU sm2 = CreatePopupMenu(); for (int k = 0; k < 5; k++) AppendMenuW(sm2, MF_STRING, 8100 + k, STATUS_NAMES[k]);
      AppendMenuW(m, MF_POPUP, (UINT_PTR)sm2, L"Set status"); }
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    if (cmd >= 8100 && cmd <= 8104) { vector<int> v(g_selSet.begin(), g_selSet.end()); for (int gi : v) SetStatus(gi, cmd - 8100); return; }
    if (cmd == 6999) { wstring v; if (InputBox(L"New collection", L"Collection name:", v) && CleanName(v)) BulkAddCol(v); }
    else if (cmd >= 7000 && cmd < 7000 + (int)g_collections.size()) BulkAddCol(g_collections[cmd - 7000]);
    else if (cmd == 6001) BulkRemoveCol(g_viewCol);
    else if (cmd == 6002) BulkFav();
    else if (cmd == 6003) BulkHide();
    else if (cmd == 6004) SelectAll();
    else if (cmd == 6005) ClearSelection();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void NewCollectionFlow() {
    wstring v;
    if (!InputBox(L"New collection", L"Collection name:", v) || !CleanName(v)) return;
    g_pendingCol = v;
    SetView(V_ALL, L"");
    g_selSet.clear();
    Toast(L"Click games to add them to " + v + L", then press Add", 7000);
}
static void OpenCard(int k) {
    if (k < 0 || k >= (int)g_cards.size()) return;
    ColCard& c = g_cards[k];
    if (c.type == 0) SetView(V_FAV, L"");
    else if (c.type == 1) SetView(V_COL, c.name);
    else if (c.type == 3) SetView(V_INSTALLED, L"");
    else if (c.type == 4) SetView(V_NOTINST, L"");
    else NewCollectionFlow();
}
static void CardMenu(int k, POINT p) {
    if (k < 0 || k >= (int)g_cards.size() || g_cards[k].type != 1) { OpenCard(k); return; }
    wstring name = g_cards[k].name;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Open");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 2, L"Rename...");
    AppendMenuW(m, MF_STRING, 3, L"Delete...");
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    if (cmd == 1) OpenCard(k);
    else if (cmd == 2) RenameCollection(name);
    else if (cmd == 3) DeleteCollection(name);
}

// floating action bar while games are selected (or a new collection is being filled)
static void PaintBulkBar(Graphics& g, int W, int H) {
    if (g_detail || (g_selSet.empty() && g_pendingCol.empty())) return;
    struct B { int id; wstring t; bool primary, enabled; };
    vector<B> bs;
    wstring info;
    int n = (int)g_selSet.size();
    if (!g_pendingCol.empty()) {
        info = n ? std::to_wstring(n) + L" selected for " + g_pendingCol : L"Click games to add to " + g_pendingCol;
        bs = {{7, L"Add to " + g_pendingCol, true, n > 0}, {8, L"Cancel", false, true}};
    } else {
        info = std::to_wstring(n) + (n == 1 ? L" game selected" : L" games selected");
        bs.push_back({1, L"Add to collection ▾", true, true});
        if (g_viewMode == V_COL) bs.push_back({2, L"Remove from " + g_viewCol, false, true});
        bs.push_back({3, SelAllFav() ? L"Unfavorite" : L"★ Favorite", false, true});
        bs.push_back({4, g_viewMode == V_HIDDEN ? L"Unhide" : L"Hide", false, true});
        bs.push_back({5, L"Select all", false, true});
        bs.push_back({6, L"✕", false, true});
    }
    REAL h = (REAL)S(48), bh = (REAL)S(32), padX = (REAL)S(14);
    RectF im; g.MeasureString(info.c_str(), -1, fItem, PointF(0, 0), &im);
    vector<REAL> ws; REAL total = padX + im.Width + S(18);
    for (auto& b : bs) { RectF m; g.MeasureString(b.t.c_str(), -1, fInfo, PointF(0, 0), &m); ws.push_back(m.Width + S(26)); total += ws.back() + S(8); }
    total += padX - S(8);
    int x0 = SW();
    REAL x = x0 + (W - x0 - total) / 2, y = H - h - S(22);
    SolidBrush sh(C(0x000000, 90)); FillRound(g, &sh, RectF(x, y + S(4), total, h), h / 2);
    SolidBrush bg(C(Shade(COL_TITLE, 10), 245)); FillRound(g, &bg, RectF(x, y, total, h), h / 2);
    Pen bp(C(COL_ACCENT, 160), (REAL)S(1.5)); GraphicsPath pp; RoundPath(pp, RectF(x, y, total, h), h / 2); g.DrawPath(&bp, &pp);
    DrawText(g, info, fItem, C(0xffffff), RectF(x + padX, y, im.Width + S(4), h));
    REAL bx = x + padX + im.Width + S(18);
    int ar = (COL_ACCENT >> 16) & 255, ag = (COL_ACCENT >> 8) & 255, ab = COL_ACCENT & 255;
    DWORD pt = (ar * 299 + ag * 587 + ab * 114) / 1000 > 150 ? 0x101214 : 0xffffff;
    for (size_t i = 0; i < bs.size(); i++) {
        RectF r(bx, y + (h - bh) / 2, ws[i], bh);
        bool hov = bs[i].enabled && Hov(H_BULK, bs[i].id);
        SolidBrush b(bs[i].primary ? C(hov ? Shade(COL_ACCENT, 20) : COL_ACCENT, bs[i].enabled ? 255 : 90) : C(0xffffff, hov ? 40 : 18));
        FillRound(g, &b, r, bh / 2);
        DrawText(g, bs[i].t, fInfo, C(bs[i].primary ? pt : hov ? 0xffffff : COL_TEXT, bs[i].enabled ? 255 : 120), r, StringAlignmentCenter);
        if (bs[i].enabled) AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_BULK, bs[i].id);
        bx += ws[i] + S(8);
    }
}
static void BulkAction(int id) {
    POINT p{0, 0};
    for (auto& h : g_hits) if (h.t == H_BULK && h.idx == id) { p = {h.r.left, h.r.top}; break; }
    ClientToScreen(g_hwnd, &p);
    switch (id) {
    case 1: BulkCollectionMenu(p); break;   // opens upwards (no room below the bar)
    case 2: BulkRemoveCol(g_viewCol); break;
    case 3: BulkFav(); break;
    case 4: BulkHide(); break;
    case 5: SelectAll(); break;
    case 6: ClearSelection(); break;
    case 7: { wstring c = g_pendingCol; BulkAddCol(c); g_pendingCol.clear(); ClearSelection(); SetView(V_COL, c); break; }
    case 8: g_pendingCol.clear(); ClearSelection(); break;
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void ShelfStep(int k, int dir);
static void AddShelfMenu(POINT p);
static void ShelfMenu(int k, POINT p);
static int W_NOTIF_X() { RECT r; GetClientRect(g_hwnd, &r); return r.right - S(46) * 5; }
static void OpenShelf(int k);
static void DoClick(HitType t, int idx) {
    if (g_fltOpen && t != H_FLTCHIP && t != H_FLTPANEL && t != H_FILTER) { g_fltOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_viewOpen && t != H_VIEWITEM && t != H_VIEWPANEL && t != H_VIEW && t != H_TAB) { g_viewOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_sortOpen && t != H_SORTITEM && t != H_SORTPANEL && t != H_SORT) { g_sortOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (t != H_PLAY && t != H_TILE && t != H_SIDE && t != H_BACK && t != H_NONE) Snd(SND_CLICK);
    switch (t) {
    case H_MIN: ShowWindow(g_hwnd, SW_MINIMIZE); break;
    case H_MAX: ShowWindow(g_hwnd, IsZoomed(g_hwnd) ? SW_RESTORE : SW_MAXIMIZE); break;
    case H_CLOSE: PostMessageW(g_hwnd, WM_CLOSE, 0, 0); break;
    case H_SIDE: if (g_mini) { ToggleMini(); ShowGame(idx); break; } if (GetKeyState(VK_SHIFT) < 0 || GetKeyState(VK_CONTROL) < 0) SelectClick(idx, GetKeyState(VK_SHIFT) < 0); else ShowGame(idx); break;
    case H_TILE:
        if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_SHIFT) < 0 || !g_pendingCol.empty()) { SelectClick(idx, GetKeyState(VK_SHIFT) < 0); break; }
        if (!g_selSet.empty()) ClearSelection();
        g_lastTile = idx; g_lastTileTime = GetTickCount();
        if (g_clickPlay && g_games[idx].installed && !g_games[idx].running) Launch(idx); else ShowGame(idx);
        break;
    case H_COLCARD: OpenCard(idx); break;
    case H_ACHALL: g_achOpen = true; g_achScroll = 0; g_achFocus = -1; g_achFilter = 0; g_achOpenT = GetTickCount64(); Animate(); break;
    case H_ACH: g_achOpen = true; g_achScroll = 0; g_achFilter = 0; g_achSort = 0; g_achFocus = idx; g_achOpenT = GetTickCount64(); Animate(); break;
    case H_ACHFILT: g_achFilter = idx; g_achScroll = 0; g_achFocus = -1; break;
    case H_ACHSORT: g_achSort = (g_achSort + 1) % 4; g_achScroll = 0; g_achFocus = -1; break;
    case H_ACHCLOSE: case H_ACHBG: g_achOpen = false; break;
    case H_BULK: BulkAction(idx); break;
    case H_PLAY: if (g_games[g_sel].running) CloseGame(g_sel); else Launch(g_sel); break;
    case H_BACK: ShowLibrary(); break;
    case H_BROWSE: {
        wstring d = g_games[g_sel].dir;
        if (d.empty() || !Exists(d)) { wstring e = g_games[g_sel].exe; size_t k = e.find_last_of(L"\\/"); if (k != wstring::npos) d = e.substr(0, k); }
        if (Exists(d)) ShellExecuteW(g_hwnd, L"explore", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    case H_TOGGLE: ToggleSidebar(); break;
    case H_SEARCH: if (g_padActive) OskOpen(g_edit); else { SetFocus(g_edit); SendMessageW(g_edit, EM_SETSEL, 0, -1); } break;
    case H_SETTINGS: { POINT p{0, TB()}; RECT r; GetClientRect(g_hwnd, &r); p.x = r.right - S(46) * 3; ClientToScreen(g_hwnd, &p); SettingsMenu(p); break; }
    case H_MANAGE: {
        POINT p{0, 0};
        for (auto& h : g_hits) if (h.t == H_MANAGE) { p = {h.r.right, h.r.bottom + S(4)}; break; }
        ClientToScreen(g_hwnd, &p);
        GameMenu(g_sel, p, true);
        break;
    }
    case H_LOGO_DONE: EndLogoEdit(1); break;
    case H_LOGO_ANCHOR: SetLogoAnchor(idx); break;
    case H_FAV: SetFav(g_sel, !g_games[g_sel].fav); break;
    case H_SHELF_L: ShelfStep(idx, -1); break;
    case H_SHELF_R: ShelfStep(idx, 1); break;
    case H_SHELF_ALL: OpenShelf(idx); break;
    case H_SHELF_MENU: case H_ADD_SHELF: {
        POINT p{0, 0};
        for (auto& h : g_hits) if (h.t == t && h.idx == idx) { p = {h.r.left, h.r.bottom}; break; }
        ClientToScreen(g_hwnd, &p);
        if (t == H_ADD_SHELF) { g_homeEdit = true; g_fltOpen = g_viewOpen = g_sortOpen = false; if (g_padActive) { g_hovT = H_HEDIT; g_hovI = HE(9, 1); } InvalidateRect(g_hwnd, nullptr, FALSE); } else ShelfMenu(idx, p);
        break;
    }
    case H_TAB: if (idx == g_viewMode) { g_fltOpen = false; g_viewOpen = !g_viewOpen; InvalidateRect(g_hwnd, nullptr, FALSE); } else SetView(idx); break;
    case H_UNDO: DoUndo(); break;
    case H_NOTIF: { POINT p{W_NOTIF_X(), TB()}; ClientToScreen(g_hwnd, &p); NotesMenu(p); break; }
    case H_CLEARALL: g_flt = 0; SaveInt(L"Filters", 0); SetWindowTextW(g_edit, L""); g_filter.clear(); Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case H_NAVBACK: NavGo(-1); break;
    case H_NAVFWD: NavGo(1); break;
    case H_FILTER: g_viewOpen = false; g_fltOpen = !g_fltOpen; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case H_FLTCLEAR: g_flt = 0; SaveInt(L"Filters", 0); g_fltOpen = false; Snd(SND_CLICK); Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case H_FLTCHIP: FilterChip(idx); break;
    case H_LOGOADJ: if (g_sel >= 0) StartLogoEdit(g_sel); break;
    case H_HERO: if (idx >= 0) ShowGame(idx); break;
    case H_HEROPLAY: if (idx >= 0) { if (g_games[idx].running) CloseGame(idx); else Launch(idx); } break;
    case H_HEDIT: HomeEditClick(idx); break;
    case H_PGCHIP: {   // a chip on the game page: show the library filtered by it
        int gi = g_sel;
        SetWindowTextW(g_edit, L""); g_filter.clear();
        if (idx >= 1000) {
            if (gi >= 0 && idx - 1000 < (int)g_games[gi].cols.size()) { g_flt = 0; SaveInt(L"Filters", 0); SetView(V_COL, g_games[gi].cols[idx - 1000]); }
        } else if (idx == 200) { g_flt = 0; SaveInt(L"Filters", 0); SetView(V_HIDDEN); }
        else { g_flt = 1 << idx; SaveInt(L"Filters", g_flt); SetView(V_ALL); }
        g_gridScroll = g_gridPos = 0; Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE);
        break;
    }
    case H_FLTPANEL: break;
    case H_LISTSORT: SetSort(idx); break;
    case H_VIEW: g_fltOpen = false; g_viewOpen = !g_viewOpen; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case H_VIEWITEM: ViewItemPick(idx); break;
    case H_VIEWPANEL: break;
    case H_PLAYMENU: { POINT p; GetCursorPos(&p); PlayMenu(g_sel, p); break; }
    case H_TOOL: ToolOpen(g_sel, idx); break;
    case H_TOOLADD: ToolAdd(g_sel); break;
    case H_SORT: g_fltOpen = g_viewOpen = false; g_sortOpen = !g_sortOpen; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case H_SORTITEM: g_sortOpen = false; SetSort(idx); break;
    case H_SORTPANEL: break;
    case H_MINI: ToggleMini(); break;
    case H_BIGPIC: ToggleBigPicture(); break;
    case H_HLTB: { Game& gm = g_games[g_sel]; wstring v = gm.hltb > 0 ? std::to_wstring((int)(gm.hltb + 0.5)) : L"";
        if (InputBox(L"How long to beat", L"About how many hours does " + gm.name + L" take? (empty = remove)", v)) { gm.hltb = _wtof(v.c_str()); CustSet(gm.key, L"Hltb", gm.hltb > 0 ? v : L""); Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); } break; }
    case H_HLTBLINK: ShellExecuteW(g_hwnd, L"open", (L"https://howlongtobeat.com/?q=" + UrlEnc(g_games[g_sel].name)).c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case H_ARTCLOSE: case H_ARTBG: g_artOpen = false; ArtFree(); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case H_ARTTAB: g_artKind = idx; g_artScroll = 0; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case H_ARTITEM: ArtPick(idx); break;
    case H_ARTPANEL: break;
    old_sort_menu: {
        POINT p{0, 0};
        for (auto& h : g_hits) if (h.t == t) { p = {h.r.left, h.r.bottom}; break; }   // copy: menus repaint and rebuild g_hits
        ClientToScreen(g_hwnd, &p);
        SortMenu(p);
        break;
    }
    case H_SIDE_HDR:
        if (idx >= 0 && idx < (int)g_sideRows.size()) {
            wstring k = g_sideRows[idx].group;
            auto it = std::find(g_closedGroups.begin(), g_closedGroups.end(), k);
            if (it != g_closedGroups.end()) g_closedGroups.erase(it); else g_closedGroups.push_back(k);
            wstring v; for (auto& c : g_closedGroups) { if (!v.empty()) v += L"|"; v += c; }
            WritePrivateProfileStringW(L"Launcher", L"ClosedGroups", v.c_str(), g_ini.c_str());
            Refilter();
            InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        break;
    case H_LOGO_CANCEL: EndLogoEdit(0); break;
    case H_LOGO_RESET: EndLogoEdit(2); break;
    case H_STORE: {
        wstring u = L"steam://store/" + g_games[g_sel].appid;
        ShellExecuteW(g_hwnd, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    default: break;
    }
}

static void LayoutEdit() {
    int h = S(20);
    if (g_bp || g_mini || g_detail || g_searchRc.right - g_searchRc.left < S(60)) { ShowWindow(g_edit, SW_HIDE); return; }
    MoveWindow(g_edit, g_searchRc.left + S(34), g_searchRc.top + (g_searchRc.bottom - g_searchRc.top - h) / 2, g_searchRc.right - g_searchRc.left - S(48), h, TRUE);
    ShowWindow(g_edit, SW_SHOW);
}

static void ToggleSidebar() {
    g_collapsed = !g_collapsed;
    SaveInt(L"SidebarCollapsed", g_collapsed ? 1 : 0);
    if (g_collapsed && GetFocus() == g_edit) SetFocus(g_hwnd);
    LayoutEdit();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
// Games per row: redraw immediately with scaled bitmaps, rebuild sharp covers shortly after.
static void SetPerRow(int v) {
    v = std::max(ROW_MIN, std::min(ROW_MAX, v));
    if (v == g_perRow) return;
    g_scrollAnchor = g_gridMax > 0 ? g_gridPos / g_gridMax : 0;   // keep roughly the same place
    g_perRow = v;
    SaveInt(L"GamesPerRow", v);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SliderTo(int x) {
    int tl = g_sliderTrack.left, tr = g_sliderTrack.right;
    if (tr <= tl) return;
    double f = std::max(0.0, std::min(1.0, (double)(x - tl) / (tr - tl)));
    SetPerRow(ROW_MIN + (int)(f * (ROW_MAX - ROW_MIN) + 0.5));
}

// ---- shelves
static void SaveShelves() {
    wstring v; for (auto& x : g_shelves) { if (!v.empty()) v += L"|"; v += x; }
    WritePrivateProfileStringW(L"Launcher", L"Shelves", v.empty() ? L"none" : v.c_str(), g_ini.c_str());
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
// menu of shelf sources; returns the chosen source or ""
static wstring PickShelfSource(HMENU m, int base, const wstring& current) {
    for (int i = 0; i < SHELF_SOURCE_N; i++)
        AppendMenuW(m, MF_STRING | (current == SHELF_SOURCES[i] ? MF_CHECKED : 0), base + i, ShelfMenuName(SHELF_SOURCES[i]));
    if (!g_collections.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    for (int i = 0; i < (int)g_collections.size(); i++)
        AppendMenuW(m, MF_STRING | (current == L"col:" + g_collections[i] ? MF_CHECKED : 0), base + 100 + i, (L"Collection: " + g_collections[i]).c_str());
    return L"";
}
static wstring SourceFromCmd(int cmd, int base) {
    if (cmd >= base && cmd < base + SHELF_SOURCE_N) return SHELF_SOURCES[cmd - base];
    if (cmd >= base + 100 && cmd < base + 100 + (int)g_collections.size()) return L"col:" + g_collections[cmd - base - 100];
    return L"";
}
static void AddShelfMenu(POINT p) {
    HMENU m = CreatePopupMenu();
    PickShelfSource(m, 3000, L"");
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    wstring src = SourceFromCmd(cmd, 3000);
    if (src.empty()) return;
    g_shelves.push_back(src);
    g_shelfPos.push_back(0); g_shelfTgt.push_back(0);
    SaveShelves();
}
static void SetSort(int v);
static void OpenShelf(int k) {   // "See all": the matching view, filter or sort order
    if (k < 0 || k >= (int)g_shelves.size()) return;
    wstring src = ShelfBase(g_shelves[k]);
    if (src == L"fav") { SetView(V_FAV); return; }
    if (src == L"installed") { SetView(V_INSTALLED); return; }
    if (src.rfind(L"col:", 0) == 0) { SetView(V_COL, src.substr(4)); return; }
    int fl = 0, so = -1;
    if (src == L"recent") so = 1; else if (src == L"most") so = 2; else if (src == L"added") so = 4;
    else if (src == L"steam") fl = 1 << 4; else if (src == L"nonsteam") fl = 1 << 5; else if (src == L"notinst") fl = 1 << 8;
    else if (src.size() == 7 && src.rfind(L"status", 0) == 0) fl = 1 << (8 + (src[6] - L'0'));
    g_flt = fl; SaveInt(L"Filters", g_flt);
    if (so >= 0) g_sort = so;
    SetView(V_ALL);
    if (so >= 0) SetSort(so);
}
static void ShelfMenu(int k, POINT p) {
    if (k < 0 || k >= (int)g_shelves.size()) return;
    HMENU m = CreatePopupMenu(), ch = CreatePopupMenu();
    PickShelfSource(ch, 4000, ShelfBase(g_shelves[k]));
    AppendMenuW(m, MF_STRING, 5, L"See all");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ch, L"Show instead");
    HMENU sz = CreatePopupMenu(); int cs = ShelfSize(g_shelves[k]);
    AppendMenuW(sz, MF_STRING | (cs == 0 ? MF_CHECKED : 0), 10, L"Small");
    AppendMenuW(sz, MF_STRING | (cs == 1 ? MF_CHECKED : 0), 11, L"Normal");
    AppendMenuW(sz, MF_STRING | (cs == 2 ? MF_CHECKED : 0), 12, L"Large");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sz, L"Size");
    AppendMenuW(m, MF_STRING | (k > 0 ? 0 : MF_GRAYED), 1, L"Move up");
    AppendMenuW(m, MF_STRING | (k + 1 < (int)g_shelves.size() ? 0 : MF_GRAYED), 2, L"Move down");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 3, L"Remove shelf");
    int cmd = DarkMenu(m, p.x, p.y, false);
    DestroyMenu(m);
    wstring src = SourceFromCmd(cmd, 4000);
    if (cmd == 5) { OpenShelf(k); return; }
    if (cmd >= 10 && cmd <= 12) { g_shelves[k] = ShelfBase(g_shelves[k]) + L"@" + std::to_wstring(cmd - 10); SaveShelves(); return; }
    if (!src.empty()) { size_t at = g_shelves[k].find(L'@'); g_shelves[k] = src + (at == wstring::npos ? L"" : g_shelves[k].substr(at)); g_shelfPos[k] = g_shelfTgt[k] = 0; }
    else if (cmd == 1) { std::swap(g_shelves[k], g_shelves[k - 1]); std::swap(g_shelfPos[k], g_shelfPos[k - 1]); std::swap(g_shelfTgt[k], g_shelfTgt[k - 1]); }
    else if (cmd == 2) { std::swap(g_shelves[k], g_shelves[k + 1]); std::swap(g_shelfPos[k], g_shelfPos[k + 1]); std::swap(g_shelfTgt[k], g_shelfTgt[k + 1]); }
    else if (cmd == 3) { g_shelves.erase(g_shelves.begin() + k); g_shelfPos.erase(g_shelfPos.begin() + k); g_shelfTgt.erase(g_shelfTgt.begin() + k); }
    else return;
    SaveShelves();
}
static void ShelfStep(int k, int dir) {
    if (k < 0 || k >= (int)g_shelfTgt.size()) return;
    RECT r; GetClientRect(g_hwnd, &r);
    int areaW = r.right - SW() - S(64);
    int gp = S(g_gapPx), tw = (int)(g_tileW * ShelfScaleOf(g_shelves[k]));
    int step = std::max(tw + gp, ((areaW + gp) / (tw + gp) - 1) * (tw + gp));
    g_shelfTgt[k] += dir * step;   // clamped on paint
    Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static int ShelfAt(int y) {   // which shelf row a y coordinate falls into (for horizontal wheel)
    for (auto& h : g_hits) if ((h.t == H_SHELF_MENU) && h.idx >= 0 && h.idx < (int)g_shelves.size() && y >= h.r.top && y < h.r.top + S(44) + (int)(g_tileH * ShelfScaleOf(g_shelves[h.idx])) + S(22)) return h.idx;
    return -1;
}

static LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && wp == VK_ESCAPE) { SetWindowTextW(h, L""); SetFocus(g_hwnd); return 0; }
    if (m == WM_KEYDOWN && wp == VK_DOWN) { if (GetWindowTextLengthW(h) == 0 && RecentMenu()) return 0; SetFocus(g_hwnd); NavMove(0, 0); return 0; }
    if (m == WM_KEYDOWN && wp == VK_RETURN) { { wchar_t b[256]; GetWindowTextW(h, b, 256); AddRecentSearch(b); } if (!g_view.empty()) { ShowGame(g_view[0]); SetFocus(g_hwnd); } return 0; }
    if (m == WM_CHAR && (wp == VK_ESCAPE || wp == VK_RETURN)) return 0;
    if (m == WM_KEYDOWN && wp == 'F' && GetKeyState(VK_CONTROL) < 0) { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
    if (m == WM_KEYDOWN && wp == 'B' && GetKeyState(VK_CONTROL) < 0) { ToggleSidebar(); return 0; }
    if (m == WM_CHAR && (wp == 2 || wp == 6)) return 0;   // swallow Ctrl+B / Ctrl+F beeps
    return DefSubclassProc(h, m, wp, lp);
}
