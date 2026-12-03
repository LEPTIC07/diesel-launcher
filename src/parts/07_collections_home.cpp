// Diesel Launcher - collections page, sort / filter / view panels, Home banner, Edit Home, library grid
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- collections page (cards)
struct ColCard { int type; wstring name; vector<int> games; };   // type 0 favorites, 1 collection, 2 "new collection", 3 installed, 4 not installed
static vector<ColCard> g_cards;
static void BuildCards() {
    g_cards.clear();
    auto collect = [](std::function<bool(const Game&)> in) {
        vector<int> l;
        for (int i = 0; i < (int)g_games.size(); i++) {
            const Game& g = g_games[i];
            if (!g.removed && !g.hidden && (g.installed || g_showUninstalled) && in(g)) l.push_back(i);
        }
        std::stable_sort(l.begin(), l.end(), ByName);
        std::stable_sort(l.begin(), l.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });   // recent first in the collage
        return l;
    };
    vector<int> fav = collect([](const Game& g) { return g.fav; });
    if (!fav.empty()) g_cards.push_back({0, L"Favorites", fav});
    vector<int> ins = collect([](const Game& g) { return g.installed; });
    if (!ins.empty()) g_cards.push_back({3, L"Installed", ins});
    for (auto& c : g_collections) g_cards.push_back({1, c, collect([&](const Game& g) { return HasCol(g, c); })});
    g_cards.push_back({2, L"New collection", {}});
}
// ---- right-hand scrollbar of the grid: drag the thumb, click the track to jump
static int g_sbY0 = 0, g_sbH = 0, g_sbOff = 0; static REAL g_sbTh = 0; static bool g_sbDrag = false;
static void DrawGridScrollbar(Graphics& g, int W, int y0, int areaH) {
    if (g_gridMax <= 0) return;
    REAL th = std::max((REAL)S(40), (REAL)areaH * areaH / (areaH + g_gridMax));
    REAL ty = y0 + (areaH - th) * (REAL)g_gridPos / g_gridMax;
    g_sbY0 = y0; g_sbH = areaH; g_sbTh = th;
    bool hot = Hov(H_SCROLL) || g_sbDrag;
    REAL bw = (REAL)(hot ? S(8) : S(5)), bx = (REAL)(W - S(10)) - bw / 2;
    if (hot) { SolidBrush tr(C(0xffffff, 12)); FillRound(g, &tr, RectF(bx, (REAL)y0 + S(4), bw, (REAL)areaH - S(8)), bw / 2); }
    SolidBrush sb(C(0xffffff, g_sbDrag ? 130 : hot ? 90 : 40));
    FillRound(g, &sb, RectF(bx, ty, bw, th), bw / 2);
    AddHit(W - S(20), y0, W - S(6), y0 + areaH, H_SCROLL);
}
static void ScrollbarTo(int y) {
    REAL free = g_sbH - g_sbTh;
    if (free <= 0 || g_gridMax <= 0) return;
    double f = std::max(0.0, std::min(1.0, (double)(y - g_sbOff - g_sbY0) / free));
    g_gridScroll = (int)(f * g_gridMax); g_gridPos = g_gridScroll;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ScrollbarDown(int y) {
    REAL ty = g_sbY0 + (g_sbH - g_sbTh) * (REAL)g_gridPos / std::max(1, g_gridMax);
    g_sbOff = (y >= ty && y <= ty + g_sbTh) ? (int)(y - ty) : (int)(g_sbTh / 2);   // grab where clicked, or centre on the click
    g_sbDrag = true;
    ScrollbarTo(y);
}
static void PaintCollections(Graphics& g, int W, int H, int x0, int y0, int pad, int gap, int areaW, int areaH) {
    BuildCards();
    int cols = std::max(2, (g_perRow + 1) / 2);
    int cw = (areaW - gap * (cols - 1)) / cols, ch = (int)(cw * 0.66);
    int rows = ((int)g_cards.size() + cols - 1) / cols;
    g_gridMax = std::max(0, rows * (ch + gap) + S(30) - areaH);
    g_gridScroll = std::max(0, std::min(g_gridScroll, g_gridMax));
    g_gridPos = std::max(0.0, std::min(g_gridPos, (double)g_gridMax));
    g_nav.clear();
    g.SetClip(Rect(x0, y0 + 1, W - x0, areaH));
    int top = y0 + S(16) - (int)g_gridPos;
    for (int k = 0; k < (int)g_cards.size(); k++) {
        ColCard& cd = g_cards[k];
        int r = k / cols, c = k % cols;
        int x = x0 + pad + c * (cw + gap), y = top + r * (ch + gap);
        if (c == 0) g_nav.push_back({});
        NavCell nc{-1, k, -1, k, y + (int)g_gridPos, c * (cw + gap)}; nc.kind = 1; nc.h = ch;
        g_nav.back().push_back(nc);
        if (y + ch < y0 || y > H) continue;
        RectF rc((REAL)x, (REAL)y, (REAL)cw, (REAL)ch);
        bool hov = Hov(H_COLCARD, k);
        AddHit(x, std::max(y, y0), x + cw, y + ch, H_COLCARD, k);
        if (cd.type == 2) {   // "+ new collection"
            SolidBrush bg(C(0xffffff, hov ? 22 : 8)); FillRound(g, &bg, rc, (REAL)S(8));
            Pen dash(C(hov ? COL_ACCENT : 0xffffff, hov ? 255 : 60), (REAL)S(1.5)); dash.SetDashStyle(DashStyleDash);
            GraphicsPath p; RoundPath(p, rc, (REAL)S(8)); g.DrawPath(&dash, &p);
            Pen plus(C(hov ? 0xffffff : COL_TEXT), (REAL)S(3));
            REAL cx = rc.X + rc.Width / 2, cy = rc.Y + rc.Height / 2 - S(14), a = (REAL)S(16);
            g.DrawLine(&plus, cx - a, cy, cx + a, cy); g.DrawLine(&plus, cx, cy - a, cx, cy + a);
            DrawText(g, L"New collection", fItem, C(hov ? 0xffffff : COL_TEXT), RectF(rc.X, cy + S(24), rc.Width, (REAL)S(24)), StringAlignmentCenter);
            continue;
        }
        // card body
        LinearGradientBrush bg(PointF(0, rc.Y), PointF(0, rc.Y + rc.Height + 1), C(0xffffff, hov ? 30 : 16), C(0xffffff, hov ? 14 : 6)); bg.SetWrapMode(WrapModeTileFlipXY);
        FillRound(g, &bg, rc, (REAL)S(8));
        if (hov) { Pen bp(C(COL_ACCENT), (REAL)S(2)); GraphicsPath p; RoundPath(p, rc, (REAL)S(8)); g.DrawPath(&bp, &p); }
        // fanned covers
        REAL labelH = (REAL)S(54), areaHc = rc.Height - labelH - S(14);
        REAL coverH = areaHc, coverW = coverH * 2 / 3;
        REAL cx = rc.X + rc.Width / 2, cy = rc.Y + S(14) + areaHc / 2;
        int n = std::min(3, (int)cd.games.size());
        int order[3] = {1, 2, 0};   // left, right, then the front one
        static const REAL ang[3] = {0, -9, 9}, off[3] = {0, -0.55f, 0.55f};
        GraphicsState st0 = g.Save();
        GraphicsPath clip; RoundPath(clip, rc, (REAL)S(8)); g.SetClip(&clip, CombineModeIntersect);
        if (n == 0) DrawText(g, L"Empty", fInfo, C(COL_DIM), RectF(rc.X, cy - S(10), rc.Width, (REAL)S(20)), StringAlignmentCenter);
        for (int oi = 0; oi < 3; oi++) {
            int i = order[oi];
            if (i >= n) continue;
            GraphicsState st = g.Save();
            g.TranslateTransform(cx + off[i] * coverW, cy);
            g.RotateTransform(ang[i]);
            RectF cr(-coverW / 2, -coverH / 2, coverW, coverH);
            SolidBrush sh(C(0x000000, 90)); RectF sr = cr; sr.Offset((REAL)S(3), (REAL)S(5)); g.FillRectangle(&sh, sr);
            if (Bitmap* b = Cover(cd.games[i])) g.DrawImage(b, cr); else { SolidBrush ph(C(COL_PH)); g.FillRectangle(&ph, cr); }
            g.Restore(st);
        }
        g.Restore(st0);
        // label
        RectF lr(rc.X + S(14), rc.Y + rc.Height - labelH, rc.Width - S(28), labelH);
        wstring title = cd.type == 0 ? L"★  Favorites" : cd.name;
        DrawText(g, title, fItem, C(0xffffff), RectF(lr.X, lr.Y + S(6), lr.Width, (REAL)S(22)));
        DrawText(g, std::to_wstring(cd.games.size()) + (cd.games.size() == 1 ? L" game" : L" games"), fInfo, C(COL_DIM), RectF(lr.X, lr.Y + S(27), lr.Width, (REAL)S(20)));
    }
    g.ResetClip();
    DrawGridScrollbar(g, W, y0, areaH);
}

static bool IsHome() { return g_viewMode == V_HOME && g_filter.empty() && !g_flt; }
static RECT g_searchRc{};   // search box in the header (the edit control is placed on it)
static void LayoutEdit();

static wstring FmtSize(unsigned long long b); static wstring FmtPlay(long long sec); static wstring FmtDate(long long t);
static void PaintTileDrag(Graphics& g);
static void PaintAutoMark(Graphics& g);
static void PageFade(Graphics& g, int W, int H, bool detail) {   // new page / view fades in
    float p = PageAnimP(); if (p >= 1) return;
    int top = detail ? TB() : TB() + S(63);
    SolidBrush ov(C(COL_PAGE, (BYTE)(230 * (1 - p)))); g.FillRectangle(&ov, SW(), top, W - SW(), H - top);
}
static void NotesMenu(POINT sp);
static void PaintArtPicker(Graphics& g, int W, int H);
static void LayoutEdit();
static void ToggleMini();
// ---- shared look for floating panels (filters, views, sort, hover card, artwork picker)
static void PopoverBg(Graphics& g, RectF r) {
    SolidBrush sh(C(0x000000, 100)); FillRound(g, &sh, RectF(r.X + S(2), r.Y + S(6), r.Width, r.Height), (REAL)S(10));
    SolidBrush bg(C(Shade(COL_PAGE, 16))); FillRound(g, &bg, r, (REAL)S(10));
    Pen bo(C(0xffffff, 30), 1); GraphicsPath pp; RoundPath(pp, r, (REAL)S(10)); g.DrawPath(&bo, &pp);
}
// ---- sort panel
static const wchar_t* SORT_NAMES[5] = {L"Name", L"Last played", L"Play time", L"Size", L"Date added"};
static void PaintSortPanel(Graphics& g) {
    if (!g_sortOpen || g_sortBtn.right <= 0) return;
    REAL iw = (REAL)S(220), ih = (REAL)S(36), px = (REAL)g_sortBtn.right - iw - S(16), py = (REAL)g_sortBtn.bottom + S(8);
    RectF pr(px, py, iw + S(16), 5 * ih + S(16));
    PopoverBg(g, pr);
    AddHit((int)pr.X, (int)pr.Y, (int)(pr.X + pr.Width), (int)(pr.Y + pr.Height), H_SORTPANEL);
    for (int k = 0; k < 5; k++) {
        RectF r(px + S(8), py + S(8) + k * ih, iw, ih - S(2));
        bool act = g_sort == k, hv = Hov(H_SORTITEM, k);
        if (act || hv) { SolidBrush b(act ? C(COL_ACCENT, hv ? 255 : 220) : C(0xffffff, 24)); FillRound(g, &b, r, (REAL)S(6)); }
        DrawText(g, SORT_NAMES[k], fItem, C(act || hv ? 0xffffff : COL_TEXT), RectF(r.X + S(16), r.Y, r.Width - S(20), r.Height));
        AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_SORTITEM, k);
    }
}
// ---- mini mode: just the game list, docked to the side of the screen
static RECT g_miniPrev{}; static bool g_miniPrevZoom = false, g_miniPrevCollapsed = false;
static void ToggleMini() {
    if (!g_mini) {
        g_miniPrevZoom = IsZoomed(g_hwnd) != 0;
        if (g_miniPrevZoom) ShowWindow(g_hwnd, SW_RESTORE);
        GetWindowRect(g_hwnd, &g_miniPrev);
        g_miniPrevCollapsed = g_collapsed; g_collapsed = false;
        g_detail = false; g_fltOpen = g_viewOpen = g_sortOpen = false;
        MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        RECT wa = mi.rcWork; int w = S(330);
        g_mini = true;
        SetWindowPos(g_hwnd, nullptr, wa.right - w, wa.top, w, wa.bottom - wa.top, SWP_NOZORDER);
    } else {
        g_mini = false;
        g_collapsed = g_miniPrevCollapsed;
        SetWindowPos(g_hwnd, nullptr, g_miniPrev.left, g_miniPrev.top, g_miniPrev.right - g_miniPrev.left, g_miniPrev.bottom - g_miniPrev.top, SWP_NOZORDER);
        if (g_miniPrevZoom) ShowWindow(g_hwnd, SW_MAXIMIZE);
    }
    LayoutEdit();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void PaintMiniTitle(Graphics& g, int W) {
    SolidBrush bg(C(COL_TITLE)); g.FillRectangle(&bg, 0, 0, W, TB());
    REAL es = (REAL)(TB() - S(14)); DrawEmblem(g, (REAL)S(10), (TB() - es) / 2, es);
    DrawText(g, L"DIESEL", fTitle, C(COL_ACCENT), RectF(S(18) + es, 0, (REAL)S(120), (REAL)TB()));
    int bw = S(46);
    HitType ts[2] = {H_MINI, H_CLOSE};
    for (int k = 0; k < 2; k++) {
        int x = W - bw * (2 - k);
        AddHit(x, 0, x + bw, TB(), ts[k]);
        if (Hov(ts[k])) { SolidBrush hb(ts[k] == H_CLOSE ? C(0xe81123) : C(Shade(COL_TITLE, 30))); g.FillRectangle(&hb, x, 0, bw, TB()); }
        Pen p(C(Hov(ts[k]) ? 0xffffff : COL_TEXT), (REAL)std::max(1, S(1)));
        REAL cx = x + bw / 2.0f, cy = TB() / 2.0f, k5 = (REAL)S(5);
        if (ts[k] == H_CLOSE) { g.DrawLine(&p, cx - k5, cy - k5, cx + k5, cy + k5); g.DrawLine(&p, cx - k5, cy + k5, cx + k5, cy - k5); }
        else { g.DrawRectangle(&p, cx - k5, cy - k5 + S(2), k5 * 2 - S(2), k5 * 2 - S(2)); g.DrawLine(&p, cx - k5 + S(3), cy - k5, cx + k5, cy - k5); g.DrawLine(&p, cx + k5, cy - k5, cx + k5, cy + k5 - S(3)); }
    }
}
// ---- hover card, tooltips
static ULONGLONG g_hovSince = 0;
static void TrackHover() {
    static HitType lt = H_NONE; static int li = -1, ls = -1;
    if (g_hovT != lt || g_hovI != li || g_hovSlot != ls) {
        lt = g_hovT; li = g_hovI; ls = g_hovSlot; g_hovSince = GetTickCount64();
        if (g_hovT != H_NONE) SetTimer(g_hwnd, 8, 650, nullptr);
    }
}
static bool HoverAged(int ms) { return g_hovT != H_NONE && GetTickCount64() - g_hovSince >= (ULONGLONG)ms; }
static void PaintHoverCard(Graphics& g, int W, int H) {
    if (g_hovT != H_TILE || g_padActive || g_tileDrag || g_fltOpen || g_viewOpen || g_sortOpen || g_tileStyle == 2 || g_viewMode == V_ACH || !HoverAged(600)) return;
    const Hit* th = nullptr;
    for (auto& h : g_hits) if (h.t == H_TILE && h.idx == g_hovI && h.slot == g_hovSlot) th = &h;
    if (!th || g_hovI < 0) return;
    const Game& gm = g_games[g_hovI];
    REAL cw = (REAL)S(240), ch = (REAL)S(126);
    REAL x = (REAL)th->r.right + S(12), y = (REAL)th->r.top;
    if (x + cw > W - S(8)) x = (REAL)th->r.left - S(12) - cw;
    if (x < S(8)) return;
    y = std::max((REAL)TB() + S(70), std::min(y, (REAL)H - ch - S(10)));
    RectF r(x, y, cw, ch);
    PopoverBg(g, r);
    DrawText(g, gm.name, fTitle, C(0xffffff), RectF(x + S(14), y + S(10), cw - S(28), (REAL)S(22)));
    auto row = [&](int k, const wchar_t* lab, const wstring& v, DWORD vc) {
        REAL ry = y + S(38) + k * S(20);
        DrawText(g, lab, fLabel, C(COL_DIM), RectF(x + S(14), ry, (REAL)S(90), (REAL)S(18)));
        DrawText(g, v, fInfo, C(vc), RectF(x + S(104), ry, cw - S(118), (REAL)S(18)));
    };
    row(0, L"PLAY TIME", gm.playSec >= 60 ? FmtPlay(gm.playSec) : L"Not played yet", COL_TEXT);
    row(1, L"LAST PLAYED", gm.running ? wstring(L"Now") : FmtDate(gm.lastPlayed), gm.running ? 0x8ed629 : COL_TEXT);
    row(2, L"SIZE", !gm.installed ? wstring(L"Not installed") : !g_showSize ? wstring(L"-") : gm.size ? FmtSize(gm.size) : wstring(L"-"), COL_TEXT);
    row(3, L"STATUS", gm.status ? STATUS_NAMES[gm.status] : L"-", gm.status ? STATUS_COL[gm.status] : COL_DIM);
}
static wstring KeyHint(const wchar_t* id);                        // "\tF2" for menus ("" without a key)
static const wchar_t* KeyTip(const wchar_t* text, const wchar_t* id);   // "text  (F2)" for tooltips
static const wchar_t* TipFor(HitType t) {
    switch (t) {
    case H_SETTINGS: return L"Settings and more";
    case H_NOTIF: return L"Messages";
    case H_TOGGLE: return KeyTip(L"Show or hide the sidebar", L"Sidebar");
    case H_MIN: return L"Minimize";
    case H_MAX: return L"Maximize / restore";
    case H_CLOSE: return L"Close";
    case H_NAVBACK: return L"Back  (Alt+Left, mouse button 4)";
    case H_NAVFWD: return L"Forward  (Alt+Right, mouse button 5)";
    case H_FAV: return L"Favorite";
    case H_MANAGE: return L"Manage this game";
    case H_FILTER: return L"Filter the library";
    case H_SORT: return L"Sort order";
    case H_SLIDER: return L"Games per row: click - or +  (Ctrl - / Ctrl +)";
    case H_VIEW: return L"More views: your collections, hidden games";
    case H_BROWSE: return L"Open the game's folder";
    case H_SEARCH: return KeyTip(L"Search (or just start typing)", L"Search");
    case H_SCROLL: return L"Drag to scroll";
    case H_ADD_SHELF: return L"Choose, sort and size the rows on Home";
    case H_HERO: return L"Open the game page";
    case H_HEROPLAY: return L"Play";
    case H_SHELF_MENU: return L"Shelf options: size, order, what it shows";
    case H_UNDO: return KeyTip(L"Undo", L"Undo");
    case H_MINI: return L"Back to the full window  (Ctrl+M)";
    case H_PGCHIP: return L"Show all games like this";
    case H_LOGOADJ: return L"Move and resize the logo on this banner";
    case H_BIGPIC: return KeyTip(L"Big Picture: full screen, made for controllers", L"BigPicture");
    case H_HLTBLINK: return L"Look the game up on howlongtobeat.com";
    default: return nullptr;
    }
}
static void PaintTooltip(Graphics& g, int W, int H) {
    const wchar_t* t = TipFor(g_hovT);
    if (!t || g_padActive || !HoverAged(650)) return;
    RectF m; StringFormat nw; nw.SetFormatFlags(StringFormatFlagsNoWrap);
    g.MeasureString(t, -1, fInfo, PointF(0, 0), &nw, &m);
    REAL w = m.Width + S(20), h = (REAL)S(28);
    REAL x = (REAL)g_lastMouse.x + S(12), y = (REAL)g_lastMouse.y + S(22);
    if (x + w > W - S(6)) x = W - S(6) - w;
    if (y + h > H - S(6)) y = (REAL)g_lastMouse.y - S(10) - h;
    SolidBrush bg(C(0x000000, 225)); FillRound(g, &bg, RectF(x, y, w, h), (REAL)S(5));
    DrawText(g, t, fInfo, C(0xffffff), RectF(x, y, w, h), StringAlignmentCenter);
}
// filter panel, dropped down under the "Filters" button
static void PaintFilterPanel(Graphics& g) {
    if (!g_fltOpen || g_fltBtn.right <= 0) return;
    StringFormat nw; nw.SetFormatFlags(StringFormatFlagsNoWrap);
    auto textW = [&](const wchar_t* t) { RectF m; g.MeasureString(t, -1, fLabel, PointF(0, 0), &nw, &m); return (REAL)m.Width; };
    REAL pw = (REAL)S(480), lab = (REAL)S(92), px = std::max((REAL)S(10), (REAL)g_fltBtn.right - pw), py = (REAL)g_fltBtn.bottom + S(8);
    static const wchar_t* GN[] = {L"INSTALL", L"SOURCE", L"PLAYED", L"STATUS", L"OTHER"};
    vector<vector<int>> rows = {{0, 8}, {4, 5, 15}, {1, 16}, {9, 10, 11, 12, 13}, {6, 7, 14}};
    struct Chip { int b; RectF r; };
    vector<Chip> chips; vector<REAL> ly;
    REAL chH = (REAL)S(28), gp = (REAL)S(6), y = py + S(16);
    for (auto& row : rows) {
        ly.push_back(y);
        REAL x = px + S(16) + lab;
        for (int b : row) {
            REAL w = textW(FLT_NAMES[b]) + S(28) + (b >= 9 && b <= 12 ? S(12) : 0);
            if (x + w > px + pw - S(16)) { x = px + S(16) + lab; y += chH + gp; }
            chips.push_back({b, RectF(x, y, w, chH)});
            x += w + gp;
        }
        y += chH + S(12);
    }
    REAL foot = y + S(4), ph = foot + S(34) + S(14) - py;
    RectF pr(px, py, pw, ph);
    PopoverBg(g, pr);
    AddHit((int)px, (int)py, (int)(px + pw), (int)(py + ph), H_FLTPANEL);
    for (size_t k = 0; k < rows.size(); k++) DrawText(g, GN[k], fLabel, C(COL_DIM), RectF(px + S(16), ly[k], lab, chH));
    for (auto& c : chips) {
        bool on = (g_flt & (1 << c.b)) != 0, hv = Hov(H_FLTCHIP, c.b);
        SolidBrush cb(on ? C(COL_ACCENT, hv ? 255 : 225) : C(0xffffff, hv ? 34 : 14));
        FillRound(g, &cb, c.r, c.r.Height / 2);
        REAL tx = c.r.X + S(14);
        if (c.b >= 9 && c.b <= 12) { SolidBrush d(C(on ? 0xffffff : STATUS_COL[c.b - 8])); g.FillEllipse(&d, tx, c.r.Y + c.r.Height / 2 - S(4), (REAL)S(8), (REAL)S(8)); tx += S(13); }
        DrawText(g, FLT_NAMES[c.b], fLabel, C(on || hv ? 0xffffff : COL_TEXT), RectF(tx, c.r.Y, c.r.Width, c.r.Height));
        AddHit((int)c.r.X, (int)c.r.Y, (int)(c.r.X + c.r.Width), (int)(c.r.Y + c.r.Height), H_FLTCHIP, c.b);
    }
    Pen ln(C(0xffffff, 20), 1); g.DrawLine(&ln, px + S(16), foot - S(4), px + pw - S(16), foot - S(4));
    DrawText(g, std::to_wstring(g_view.size()) + (g_view.size() == 1 ? L" game matches" : L" games match"), fInfo, C(COL_DIM), RectF(px + S(16), foot + S(4), pw / 2, (REAL)S(30)));
    RectF cl(px + pw - S(16) - S(110), foot + S(4), (REAL)S(110), (REAL)S(30));
    bool ch = Hov(H_FLTCHIP, 99);
    SolidBrush clb(C(0xffffff, g_flt ? (ch ? 40 : 20) : 8)); FillRound(g, &clb, cl, (REAL)S(15));
    DrawText(g, L"Clear filters", fLabel, C(g_flt ? 0xffffff : COL_DIM), cl, StringAlignmentCenter);
    if (g_flt) AddHit((int)cl.X, (int)cl.Y, (int)(cl.X + cl.Width), (int)(cl.Y + cl.Height), H_FLTCHIP, 99);
}
static void FilterChip(int b) {
    if (b == 99) g_flt = 0; else g_flt ^= (1 << b);
    SaveInt(L"Filters", g_flt);
    g_gridScroll = 0;
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SetView(int mode, const wstring& col);
// ---- view switcher: one dropdown with every view and its game count
struct VItem { int mode; wstring col, label; int count; DWORD dot; };
static vector<VItem> g_vitems;
static RECT g_viewBtn{};
static const wchar_t* ViewName(int mode) {
    switch (mode) {
    case V_ALL: return L"Library"; case V_COLLECTIONS: return L"Collections"; case V_FAV: return L"Favorites";
    case V_INSTALLED: return L"Installed"; case V_HIDDEN: return L"Hidden games"; case V_PROBLEMS: return L"Problems"; case V_NOTINST: return L"Not installed";
    case V_ACH: return L"Achievements";
    case V_HOME: return L"Home";
    }
    return L"";
}
static void BuildViewItems() {
    g_vitems.clear();
    int all = 0, fav = 0, inst = 0, hid = 0;
    std::map<wstring, int> colN;
    for (auto& g : g_games) {
        if (g.removed) continue;
        if (g.hidden) { hid++; continue; }
        if (!g.installed && !g_showUninstalled) continue;
        all++; if (g.fav) fav++; if (g.installed) inst++;
        for (auto& c : g.cols) colN[c]++;
    }
    g_vitems.push_back({V_HOME, L"", ViewName(V_HOME), (int)g_shelves.size(), 0x9d8cff});
    g_vitems.push_back({V_ALL, L"", ViewName(V_ALL), all, COL_ACCENT});
    g_vitems.push_back({V_COLLECTIONS, L"", ViewName(V_COLLECTIONS), (int)g_collections.size(), 0x8a8f98});
    g_vitems.push_back({V_FAV, L"", L"Favorites (filter)", fav, 0xf5c518});
    g_vitems.push_back({V_INSTALLED, L"", L"Installed (filter)", inst, 0x75b022});
    for (auto& c : g_collections) g_vitems.push_back({V_COL, c, c, colN[c], 0x9aa0a6});
    { int na = 0; for (auto& g : g_games) if (!g.removed && AchOf(g)) na++; if (na) g_vitems.push_back({V_ACH, L"", ViewName(V_ACH), na, 0x4caf50}); }
    if (hid) g_vitems.push_back({V_HIDDEN, L"", ViewName(V_HIDDEN), hid, 0x6d7178});
    if (!g_problems.empty()) g_vitems.push_back({V_PROBLEMS, L"", ViewName(V_PROBLEMS), (int)g_problems.size(), 0xe0a030});
}
static void PaintViewPanel(Graphics& g, int H) {
    if (!g_viewOpen || g_viewBtn.right <= 0) return;
    BuildViewItems();
    REAL iw = (REAL)S(270), ih = (REAL)S(36), px = (REAL)g_viewBtn.left, py = (REAL)g_viewBtn.bottom + S(8);
    int perCol = std::max(4, (int)((H - py - S(30)) / ih));
    int cols = ((int)g_vitems.size() + perCol - 1) / perCol, rows = std::min(perCol, (int)g_vitems.size());
    REAL pw = cols * iw + S(16), ph = rows * ih + S(16);
    RectF pr(px, py, pw, ph);
    PopoverBg(g, pr);
    AddHit((int)px, (int)py, (int)(px + pw), (int)(py + ph), H_VIEWPANEL);
    for (size_t k = 0; k < g_vitems.size(); k++) {
        const VItem& v = g_vitems[k];
        RectF r(px + S(8) + (k / perCol) * iw, py + S(8) + (k % perCol) * ih, iw - S(4), ih - S(2));
        bool act = v.mode == g_viewMode && (v.mode != V_COL || !_wcsicmp(v.col.c_str(), g_viewCol.c_str())), hv = Hov(H_VIEWITEM, (int)k);
        if (act || hv) { SolidBrush b(act ? C(COL_ACCENT, hv ? 255 : 220) : C(0xffffff, 24)); FillRound(g, &b, r, (REAL)S(6)); }
        if (k == 4 || (k > 4 && g_vitems[k - 1].mode == V_COL && v.mode != V_COL)) { Pen ln(C(0xffffff, 22), 1); g.DrawLine(&ln, r.X + S(8), r.Y - S(1), r.X + r.Width - S(8), r.Y - S(1)); }
        SolidBrush d(C(act ? 0xffffff : v.dot)); g.FillEllipse(&d, r.X + S(12), r.Y + r.Height / 2 - S(4), (REAL)S(8), (REAL)S(8));
        DrawText(g, v.label, fItem, C(act || hv ? 0xffffff : COL_TEXT), RectF(r.X + S(30), r.Y, r.Width - S(90), r.Height));
        if (v.mode != V_HOME && v.mode != V_COLLECTIONS) DrawText(g, std::to_wstring(v.count), fInfo, C(act ? 0xffffff : COL_DIM), RectF(r.X + r.Width - S(64), r.Y, (REAL)S(52), r.Height), StringAlignmentFar);
        AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_VIEWITEM, (int)k);
    }
}
static void ViewItemPick(int k) {
    if (k < 0 || k >= (int)g_vitems.size()) return;
    g_viewOpen = false;
    VItem v = g_vitems[k];
    SetView(v.mode, v.col);
}
// Play / Stop / Install / Update button content: icon as tall as the label's capitals, icon + label centered together (like Steam)
static void BtnContent(Graphics& g, RectF r, int icon, const wstring& label, const wstring& sub = L"") {   // icon: 0 play, 1 stop, 2 install, 3 update
    FontFamily ff; fBtn->GetFamily(&ff);
    INT st = fBtn->GetStyle();
    REAL em = fBtn->GetSize(), asc = em * ff.GetCellAscent(st) / ff.GetEmHeight(st), lineH = em * (ff.GetCellAscent(st) + ff.GetCellDescent(st)) / ff.GetEmHeight(st);
    REAL capH = em * 0.70f;
    StringFormat nw; nw.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    RectF m; g.MeasureString(label.c_str(), -1, fBtn, PointF(0, 0), &nw, &m);
    REAL tw = m.Width - em * 0.25f;   // MeasureString adds a little padding
    REAL subH = sub.empty() ? 0 : (REAL)S(16);
    REAL iw = icon == 0 ? capH * 0.86f : icon == 1 ? capH * 0.9f : capH * 0.95f, gap = capH * 0.65f;
    REAL x = r.X + (r.Width - (iw + gap + tw)) / 2;
    REAL capMid = r.Y + r.Height / 2 - subH / 2;          // the middle of the capitals
    REAL textTop = capMid - (asc - capH / 2);             // where the text box starts so the capitals sit on capMid
    SolidBrush w(C(0xffffff));
    if (icon == 0) { PointF tri[3] = {PointF(x, capMid - capH / 2), PointF(x, capMid + capH / 2), PointF(x + iw, capMid)}; g.FillPolygon(&w, tri, 3); }
    else if (icon == 1) g.FillRectangle(&w, RectF(x + (iw - capH * 0.82f) / 2, capMid - capH * 0.41f, capH * 0.82f, capH * 0.82f));
    else {   // download arrow over a line
        Pen p(C(0xffffff), std::max(1.5f, capH * 0.16f)); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        REAL cx = x + iw / 2, t = capMid - capH / 2, b = capMid + capH / 2;
        g.DrawLine(&p, cx, t, cx, b - capH * 0.3f);
        g.DrawLine(&p, cx - iw * 0.38f, b - capH * 0.62f, cx, b - capH * 0.26f);
        g.DrawLine(&p, cx + iw * 0.38f, b - capH * 0.62f, cx, b - capH * 0.26f);
        g.DrawLine(&p, x + iw * 0.05f, b, x + iw * 0.95f, b);
    }
    REAL lx = x + iw + gap - em * 0.12f;
    g.DrawString(label.c_str(), -1, fBtn, RectF(lx, textTop, tw + em, lineH), &nw, &w);
    if (!sub.empty()) DrawText(g, sub, fLabel, C(0xffffff, 215), RectF(lx + em * 0.12f, capMid + capH / 2 + S(4), r.X + r.Width - lx - S(4), (REAL)S(16)));
}
// ---------------------------------------------------------------- Home: "Jump back in" banner and the Edit Home panel
static int LastPlayedGame();
static void SaveShelves();
static Bitmap* g_hhBmp = nullptr; static Image* g_hhLogo = nullptr; static int g_hhFor = -1, g_hhW = 0, g_hhH = 0;
static DWORD PlayC(bool top);
static void PaintHomeHero(Graphics& g, int gi, RectF r, int yTop) {
    Game& gm = g_games[gi];
    if (g_hhFor != gi || g_hhW != (int)r.Width || g_hhH != (int)r.Height) {   // banner scaled once to the box
        delete g_hhBmp; g_hhBmp = nullptr; delete g_hhLogo; g_hhLogo = LoadImg(gm.logo);
        if (Image* im = LoadImg(gm.hero)) {
            g_hhBmp = new Bitmap((int)r.Width, (int)r.Height, PixelFormat32bppPARGB);
            Graphics bg(g_hhBmp); bg.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            DrawFill(bg, im, RectF(0, 0, r.Width, r.Height), 0.3f);
            delete im;
        }
        g_hhFor = gi; g_hhW = (int)r.Width; g_hhH = (int)r.Height;
    }
    GraphicsPath clip; RoundPath(clip, r, (REAL)S(10));
    GraphicsState st = g.Save(); g.SetClip(&clip, CombineModeIntersect);
    if (g_hhBmp) g.DrawImage(g_hhBmp, r.X, r.Y);
    else { LinearGradientBrush b(PointF(r.X, 0), PointF(r.X + r.Width + 1, 0), C(Shade(COL_ACCENT, -60)), C(COL_PAGE)); b.SetWrapMode(WrapModeTileFlipXY); g.FillRectangle(&b, r); }
    LinearGradientBrush shade(PointF(r.X, 0), PointF(r.X + r.Width * 0.7f + 1, 0), C(0x000000, 200), C(0x000000, 0)); shade.SetWrapMode(WrapModeTileFlipXY);
    g.FillRectangle(&shade, RectF(r.X, r.Y, r.Width * 0.7f, r.Height));
    bool hov = Hov(H_HERO, gi);
    if (hov) { SolidBrush hb(C(0xffffff, 14)); g.FillRectangle(&hb, r); }
    g.Restore(st);
    if (hov) { Pen fp(C(COL_ACCENT), (REAL)S(2)); g.DrawPath(&fp, &clip); }
    AddHit((int)r.X, (int)std::max(r.Y, (REAL)(TB() + S(63))), (int)(r.X + r.Width), (int)(r.Y + r.Height), H_HERO, gi);
    REAL lx = r.X + S(32), ly = r.Y + S(24);
    DrawText(g, L"JUMP BACK IN", fLabel, C(COL_ACCENT), RectF(lx, ly, (REAL)S(300), (REAL)S(18)));
    REAL boxH = r.Height - S(130);
    if (g_hhLogo && boxH > S(40)) {
        RectF d = Fit(g_hhLogo, RectF(lx, ly + S(26), r.Width * 0.36f, boxH)); d.X = lx;
        g.DrawImage(g_hhLogo, d);
    } else DrawText(g, gm.name, fHead, C(0xffffff), RectF(lx, ly + S(26), r.Width * 0.5f, (REAL)S(40)));
    {   // play time + last played: bottom right
        wstring l1 = gm.running ? L"Running now" : (gm.playSec > 0 ? FmtPlay(gm.playSec) + L" played" : wstring(L"Never played"));
        wstring l2 = gm.lastPlayed > 0 && !gm.running ? L"Last played " + FmtDate(gm.lastPlayed) : L"";
        REAL rw = r.Width * 0.45f, rx = r.X + r.Width - S(32) - rw, by = r.Y + r.Height - S(28);
        if (!l2.empty()) { DrawText(g, l2, fInfo, C(0xffffff, 190), RectF(rx, by - S(20), rw, (REAL)S(20)), StringAlignmentFar); by -= S(22); }
        DrawText(g, l1, fItem, C(0xffffff, 235), RectF(rx, by - S(20), rw, (REAL)S(22)), StringAlignmentFar);
    }
    // the same Play button as on the game page
    RectF pb(lx, r.Y + r.Height - S(72), (REAL)S(170), (REAL)S(48));
    bool ph = Hov(H_HEROPLAY, gi), run = gm.running != 0, inst = gm.installed;
    if (!run && inst) for (int k = 3; k >= 1; k--) {   // soft glow
        SolidBrush gl(C(0x75b022, (BYTE)(ph ? 26 : 16))); RectF gr = pb; gr.Inflate((REAL)S(2 * k), (REAL)S(2 * k)); FillRound(g, &gl, gr, (REAL)S(3 + 2 * k));
    }
    DWORD c1 = run ? (ph ? 0x3f8fe0 : 0x2f78c8) : !inst ? (ph ? 0x47bfff : 0x1a9fff) : PlayC(true);
    DWORD c2 = run ? (ph ? 0x2f72bf : 0x235aa0) : !inst ? (ph ? 0x2a8fe0 : 0x1a6fd0) : PlayC(false);
    LinearGradientBrush pbb(PointF(pb.X, pb.Y), PointF(pb.X + pb.Width, pb.Y), C(c1), C(c2)); pbb.SetWrapMode(WrapModeTileFlipXY);
    FillRound(g, &pbb, pb, (REAL)S(3));
    BtnContent(g, pb, run ? 1 : !inst ? 2 : 0, run ? L"STOP" : !inst ? L"INSTALL" : L"PLAY");
    AddHit((int)pb.X, (int)pb.Y, (int)(pb.X + pb.Width), (int)(pb.Y + pb.Height), H_HEROPLAY, gi);
    { g_nav.push_back({}); NavCell nc{gi, 0, -1, 0, (int)r.Y + (int)g_gridPos, 0}; nc.kind = 3; nc.h = (int)r.Height; g_nav.back().push_back(nc); }   // controller: the banner is a row of its own
    (void)yTop;
}
// Edit Home: rows on/off, order and size, the banner
static int HE(int act, int n) { return act * 10000 + n; }
static int g_heDrag = -1, g_heDragY = 0, g_heGrab = 0;   // Edit Home: row being dragged, mouse y, where in the row it was grabbed
static REAL g_heRowsY = 0, g_heRowH = 1;                 // where the row list starts, row height
static void PaintHomeEdit(Graphics& g, int W, int H) {
    if (!g_homeEdit || g_detail || g_viewMode != V_HOME) { g_homeEdit = false; return; }
    SolidBrush veil(C(0x000000, 130)); g.FillRectangle(&veil, SW(), TB(), W - SW(), H - TB());
    AddHit(SW(), TB(), W, H, H_HEDIT, HE(9, 0));   // click outside: close
    REAL pw = (REAL)S(620), rowH = (REAL)S(42);
    vector<wstring> addable;
    for (int i = 0; i < SHELF_SOURCE_N; i++) { bool have = false; for (auto& x : g_shelves) if (ShelfBase(x) == SHELF_SOURCES[i]) have = true; if (!have) addable.push_back(SHELF_SOURCES[i]); }
    for (auto& c : g_collections) { bool have = false; for (auto& x : g_shelves) if (ShelfBase(x) == L"col:" + c) have = true; if (!have) addable.push_back(L"col:" + c); }
    int chipRows = ((int)addable.size() + 2) / 3;
    REAL ph = S(150) + rowH * std::max<size_t>(1, g_shelves.size()) + S(54) + chipRows * S(38) + S(70);
    ph = std::min(ph, (REAL)(H - TB() - S(40)));
    REAL px = SW() + (W - SW() - pw) / 2, py = TB() + S(20);
    RectF pr(px, py, pw, ph);
    PopoverBg(g, pr);
    AddHit((int)px, (int)py, (int)(px + pw), (int)(py + ph), H_HEDIT, HE(99, 0));
    DrawText(g, L"Edit Home", fHead, C(0xffffff), RectF(px + S(22), py + S(16), pw - S(160), (REAL)S(30)));
    RectF done(px + pw - S(122), py + S(16), (REAL)S(100), (REAL)S(32));
    { bool hv = Hov(H_HEDIT, HE(9, 1)); SolidBrush b(C(COL_ACCENT, hv ? 255 : 220)); FillRound(g, &b, done, (REAL)S(4)); DrawText(g, L"Done", fItem, C(0xffffff), done, StringAlignmentCenter);
      AddHit((int)done.X, (int)done.Y, (int)(done.X + done.Width), (int)(done.Y + done.Height), H_HEDIT, HE(9, 1)); }
    REAL y = py + S(62);
    {   // banner switch
        RectF row(px + S(14), y, pw - S(28), rowH);
        bool hv = Hov(H_HEDIT, HE(8, 0));
        if (hv) { SolidBrush b(C(0xffffff, 16)); FillRound(g, &b, row, (REAL)S(6)); }
        DrawText(g, L"\"Jump back in\" banner (last played game)", fItem, C(COL_TEXT), RectF(row.X + S(12), row.Y, row.Width - S(80), row.Height));
        RectF sw(row.X + row.Width - S(56), row.Y + S(11), (REAL)S(40), (REAL)S(20));
        SolidBrush sb(g_homeHero ? C(COL_ACCENT) : C(0xffffff, 40)); FillRound(g, &sb, sw, (REAL)S(10));
        SolidBrush kb(C(0xffffff)); g.FillEllipse(&kb, g_homeHero ? sw.X + sw.Width - S(18) : sw.X + S(2), sw.Y + S(2), (REAL)S(16), (REAL)S(16));
        AddHit((int)row.X, (int)row.Y, (int)(row.X + row.Width), (int)(row.Y + row.Height), H_HEDIT, HE(8, 0));
        y += rowH + S(10);
    }
    DrawText(g, L"ROWS", fLabel, C(COL_DIM), RectF(px + S(26), y, (REAL)S(200), (REAL)S(18))); y += S(24);
    if (g_shelves.empty()) { DrawText(g, L"No rows - add some below.", fInfo, C(COL_DIM), RectF(px + S(26), y, pw, rowH)); y += rowH; }
    g_heRowsY = y; g_heRowH = rowH;
    int dragTo = -1;
    if (g_heDrag >= 0 && g_heDrag < (int)g_shelves.size())
        dragTo = std::max(0, std::min((int)g_shelves.size() - 1, (int)floorf((g_heDragY - g_heGrab + rowH / 2 - y) / rowH)));
    REAL listY = y;
    for (int k = 0; k < (int)g_shelves.size(); k++) {
        if (k == g_heDrag) { y += rowH; continue; }   // drawn last, under the pointer
        int slot = k;   // where it sits while another row is dragged over
        if (dragTo >= 0) { if (k > g_heDrag && k <= dragTo) slot = k - 1; else if (k < g_heDrag && k >= dragTo) slot = k + 1; }
        REAL saveY = y; y = listY + slot * rowH;
        RectF row(px + S(14), y, pw - S(28), rowH - S(4));
        if (k % 2 == 0) { SolidBrush zb(C(0xffffff, 7)); FillRound(g, &zb, row, (REAL)S(6)); }
        {   // grip: drag the row to move it
            bool gh = Hov(H_HEDIT, HE(10, k));
            SolidBrush gb(C(gh ? 0xffffff : COL_DIM, gh ? 255 : 160));
            for (int d = 0; d < 3; d++) for (int e = 0; e < 2; e++) g.FillEllipse(&gb, row.X + S(4) + e * S(5), row.Y + row.Height / 2 - S(6) + d * S(5), (REAL)S(3), (REAL)S(3));
            AddHit((int)row.X, (int)row.Y, (int)(row.X + row.Width - S(330)), (int)(row.Y + row.Height), H_HEDIT, HE(10, k));
        }
        wstring base = ShelfBase(g_shelves[k]);
        wstring nm = base.rfind(L"col:", 0) == 0 ? L"Collection: " + base.substr(4) : wstring(ShelfMenuName(base));
        DrawText(g, std::to_wstring(slot + 1) + L".  " + nm, fItem, C(COL_TEXT), RectF(row.X + S(18), row.Y, row.Width - S(336), row.Height));
        REAL bx = row.X + row.Width - S(318);
        static const wchar_t* sz[3] = {L"S", L"M", L"L"};
        int cur = ShelfSize(g_shelves[k]);
        for (int z = 0; z < 3; z++) {
            RectF b(bx + z * S(36), row.Y + S(5), (REAL)S(32), row.Height - S(10));
            bool on = cur == z, hv = Hov(H_HEDIT, HE(1 + z, k));
            SolidBrush bb(on ? C(COL_ACCENT, 220) : C(0xffffff, hv ? 40 : 16)); FillRound(g, &bb, b, (REAL)S(4));
            DrawText(g, sz[z], fLabel, C(on || hv ? 0xffffff : COL_TEXT), b, StringAlignmentCenter);
            AddHit((int)b.X, (int)b.Y, (int)(b.X + b.Width), (int)(b.Y + b.Height), H_HEDIT, HE(1 + z, k));
        }
        auto icon = [&](int act, REAL x, const wchar_t* t, bool en) {
            RectF b(x, row.Y + S(5), (REAL)S(34), row.Height - S(10));
            bool hv = en && Hov(H_HEDIT, HE(act, k));
            SolidBrush bb(C(0xffffff, !en ? 6 : hv ? 40 : 16)); FillRound(g, &bb, b, (REAL)S(4));
            DrawText(g, t, fItem, C(!en ? 0x5a5d63 : hv ? 0xffffff : COL_TEXT), b, StringAlignmentCenter);
            if (en) AddHit((int)b.X, (int)b.Y, (int)(b.X + b.Width), (int)(b.Y + b.Height), H_HEDIT, HE(act, k));
        };
        icon(4, bx + S(122), L"↑", k > 0);
        icon(5, bx + S(160), L"↓", k + 1 < (int)g_shelves.size());
        icon(6, bx + S(206), L"✕", true);
        DrawText(g, std::to_wstring(g_shelfData.size() > (size_t)k ? g_shelfData[k].size() : 0), fInfo, C(COL_DIM), RectF(bx + S(246), row.Y, (REAL)S(60), row.Height), StringAlignmentFar);
        y = saveY + rowH;
    }
    if (dragTo >= 0) {   // the dragged row follows the pointer
        RectF row(px + S(14), std::max(listY - rowH / 2, std::min(listY + (g_shelves.size() - 0.5f) * rowH, (REAL)(g_heDragY - g_heGrab))), pw - S(28), rowH - S(4));
        SolidBrush sh(C(0x000000, 120)); FillRound(g, &sh, RectF(row.X + S(2), row.Y + S(4), row.Width, row.Height), (REAL)S(6));
        SolidBrush rb(C(Shade(COL_PAGE, 34))); FillRound(g, &rb, row, (REAL)S(6));
        Pen rp(C(COL_ACCENT), (REAL)S(1.5)); GraphicsPath pp; RoundPath(pp, row, (REAL)S(6)); g.DrawPath(&rp, &pp);
        wstring base = ShelfBase(g_shelves[g_heDrag]);
        wstring nm = base.rfind(L"col:", 0) == 0 ? L"Collection: " + base.substr(4) : wstring(ShelfMenuName(base));
        DrawText(g, std::to_wstring(dragTo + 1) + L".  " + nm, fItem, C(0xffffff), RectF(row.X + S(12), row.Y, row.Width - S(24), row.Height));
    }
    y += S(14);
    if (!addable.empty()) {
        DrawText(g, L"ADD A ROW", fLabel, C(COL_DIM), RectF(px + S(26), y, (REAL)S(200), (REAL)S(18))); y += S(26);
        REAL cw = (pw - S(28) - S(16)) / 3;
        for (int i = 0; i < (int)addable.size(); i++) {
            const wstring& a = addable[i];
            wstring nm = a.rfind(L"col:", 0) == 0 ? a.substr(4) : wstring(ShelfMenuName(a));
            RectF b(px + S(14) + (i % 3) * (cw + S(8)), y + (i / 3) * S(38), cw, (REAL)S(32));
            if (b.Y + b.Height > py + ph - S(8)) break;
            int code = a.rfind(L"col:", 0) == 0 ? 100 + (int)(std::find(g_collections.begin(), g_collections.end(), a.substr(4)) - g_collections.begin())
                                               : (int)(std::find_if(SHELF_SOURCES, SHELF_SOURCES + SHELF_SOURCE_N, [&](const wchar_t* x) { return a == x; }) - SHELF_SOURCES);
            bool hv = Hov(H_HEDIT, HE(7, code));
            SolidBrush bb(C(0xffffff, hv ? 40 : 14)); FillRound(g, &bb, b, (REAL)S(16));
            DrawText(g, L"+  " + nm, fInfo, C(hv ? 0xffffff : COL_TEXT), RectF(b.X + S(10), b.Y, b.Width - S(16), b.Height));
            AddHit((int)b.X, (int)b.Y, (int)(b.X + b.Width), (int)(b.Y + b.Height), H_HEDIT, HE(7, code));
        }
    }
}
static void HomeEditMove(int from, int to) {   // drag or controller: move a row
    if (from < 0 || from >= (int)g_shelves.size() || to < 0 || to >= (int)g_shelves.size() || from == to) return;
    wstring x = g_shelves[from]; g_shelves.erase(g_shelves.begin() + from); g_shelves.insert(g_shelves.begin() + to, x);
    g_shelfPos.assign(g_shelves.size(), 0); g_shelfTgt.assign(g_shelves.size(), 0);
    Snd(SND_CLICK);
    SaveShelves();
}
static void HomeEditClick(int idx) {
    int act = idx / 10000, n = idx % 10000;
    if (act == 99 || act == 10) return;
    if (act == 9) { g_homeEdit = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (act == 8) { g_homeHero = !g_homeHero; SaveInt(L"HomeHero", g_homeHero); InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (act == 7) {
        wstring src = n >= 100 ? (n - 100 < (int)g_collections.size() ? L"col:" + g_collections[n - 100] : L"") : (n < SHELF_SOURCE_N ? SHELF_SOURCES[n] : L"");
        if (!src.empty()) { g_shelves.push_back(src); g_shelfPos.push_back(0); g_shelfTgt.push_back(0); }
    } else if (n >= 0 && n < (int)g_shelves.size()) {
        if (act >= 1 && act <= 3) g_shelves[n] = ShelfBase(g_shelves[n]) + L"@" + std::to_wstring(act - 1);
        else if (act == 4 && n > 0) std::swap(g_shelves[n], g_shelves[n - 1]);
        else if (act == 5 && n + 1 < (int)g_shelves.size()) std::swap(g_shelves[n], g_shelves[n + 1]);
        else if (act == 6) g_shelves.erase(g_shelves.begin() + n);
        g_shelfPos.assign(g_shelves.size(), 0); g_shelfTgt.assign(g_shelves.size(), 0);
    }
    Snd(SND_CLICK);
    SaveShelves();
}
static void PaintGrid(Graphics& g, int W, int H) {
    int x0 = SW(), top = TB(), pad = S(32), gap = S(g_gapPx);
    int areaW = W - x0 - pad * 2;
    UpdateTileSize(areaW);

    // ---- header: view tabs, search, filters, sort, games per row
    {
        int hy = top + S(14), hh = S(34);
        StringFormat nw; nw.SetFormatFlags(StringFormatFlagsNoWrap);
        auto textW = [&](const wstring& t, Font* f) { RectF m; g.MeasureString(t.c_str(), -1, f, PointF(0, 0), &nw, &m); return (int)m.Width; };
        auto pill = [&](RectF r, bool active, bool hov) {
            if (active) { SolidBrush b(C(COL_ACCENT, 230)); FillRound(g, &b, r, r.Height / 2); }
            else if (hov) { SolidBrush b(C(0xffffff, 24)); FillRound(g, &b, r, r.Height / 2); }
        };
        int tabsEnd = 0;
        if (g_tabsCompact) {   // one pill with the current view; click it for every view
            wstring nm = g_viewMode == V_COL ? g_viewCol : wstring(ViewName(g_viewMode));
            wstring cnt = g_viewMode == V_HOME || g_viewMode == V_COLLECTIONS ? L"" : std::to_wstring(g_view.size());
            int w = textW(nm, fInfo) + (cnt.empty() ? 0 : textW(cnt, fLabel) + S(8)) + S(46);
            RectF r((REAL)(x0 + pad), (REAL)hy, (REAL)w, (REAL)hh);
            bool hv = Hov(H_VIEW) || g_viewOpen;
            SolidBrush b(C(COL_ACCENT, hv ? 255 : 220)); FillRound(g, &b, r, hh / 2.0f);
            DrawText(g, nm, fInfo, C(0xffffff), RectF(r.X + S(16), r.Y, r.Width, r.Height));
            DrawText(g, cnt, fLabel, C(0xffffff, 190), RectF(r.X + S(16) + textW(nm, fInfo) + S(8), r.Y, (REAL)S(60), r.Height));
            SolidBrush ar(C(0xffffff));
            REAL ax = r.X + r.Width - S(18), ay = r.Y + hh / 2.0f;
            PointF tri[3] = {g_viewOpen ? PointF(ax - S(4), ay + S(2)) : PointF(ax - S(4), ay - S(2)), g_viewOpen ? PointF(ax + S(4), ay + S(2)) : PointF(ax + S(4), ay - S(2)), g_viewOpen ? PointF(ax, ay - S(3)) : PointF(ax, ay + S(3))};
            g.FillPolygon(&ar, tri, 3);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_VIEW);
            g_viewBtn = {(LONG)r.X, (LONG)r.Y, (LONG)(r.X + r.Width), (LONG)(r.Y + r.Height)};
            tabsEnd = (int)(r.X + r.Width) + S(12);
        } else {
        // tabs: the active one first; in compact mode the others slide out while the mouse (or controller) is on them
        struct Tab { int mode; wstring name; };
        vector<Tab> all = {{V_HOME, L"Home"}, {V_ALL, L"Library"}, {V_COLLECTIONS, L"Collections"}};   // favorites / installed are filters in Library
        if (g_viewMode == V_COL || g_viewMode == V_HIDDEN || g_viewMode == V_NOTINST || g_viewMode == V_PROBLEMS || g_viewMode == V_ACH) all.push_back({g_viewMode, g_viewMode == V_COL ? g_viewCol : ViewTitle()});
        vector<Tab> tabs;
        for (auto& t : all) if (t.mode == g_viewMode) tabs.push_back(t);
        for (auto& t : all) if (t.mode != g_viewMode) tabs.push_back(t);
        size_t headCount = g_viewMode == V_COLLECTIONS ? g_collections.size() : g_view.size();
        wstring cnt = std::to_wstring(headCount);
        bool showCnt = g_viewMode != V_HOME && g_viewMode != V_COLLECTIONS;   // a number only where it means games in this view
        auto tabW = [&](const Tab& t) { return textW(t.name, fInfo) + S(28) + (t.mode == g_viewMode && showCnt ? textW(cnt, fLabel) + S(10) : 0); };
        if (!g_tabsCompact) g_tabExp = 1.f;
        else if (fabsf(g_tabExp - ((g_hovT == H_TAB || g_hovT == H_VIEW) ? 1.f : 0.f)) > 0.001f) Animate();
        float e = g_tabExp * g_tabExp * (3 - 2 * g_tabExp);   // smoothstep
        int tx = x0 + pad, fullW = S(8) + S(32), curW = S(8) + S(32);
        for (size_t i = 0; i < tabs.size(); i++) { int w = tabW(tabs[i]); fullW += w; curW += i == 0 ? w : (int)(w * e); }
        SolidBrush seg(C(0xffffff, 10)); FillRound(g, &seg, RectF((REAL)tx, (REAL)hy, (REAL)curW, (REAL)hh), hh / 2.0f);
        int cx = tx + S(4);
        {   // more views: collections, hidden games
            RectF r((REAL)cx, (REAL)(hy + S(3)), (REAL)S(32), (REAL)(hh - S(6)));
            bool hov = Hov(H_VIEW);
            if (hov) { SolidBrush b(C(0xffffff, 24)); FillRound(g, &b, r, r.Height / 2); }
            SolidBrush ar(C(hov ? 0xffffff : COL_DIM));
            REAL ax = r.X + r.Width / 2, ay = r.Y + r.Height / 2;
            PointF tri[3] = {PointF(ax - S(4), ay - S(2)), PointF(ax + S(4), ay - S(2)), PointF(ax, ay + S(3))};
            g.FillPolygon(&ar, tri, 3);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_VIEW);
            g_viewBtn = {(LONG)tx, (LONG)hy, (LONG)(r.X + r.Width), (LONG)(hy + hh)};
            cx += S(32);
        }
        for (size_t i = 0; i < tabs.size(); i++) {
            const Tab& t = tabs[i];
            int w = tabW(t), dw = i == 0 ? w : (int)(w * e);
            if (dw < 2) continue;
            bool act = t.mode == g_viewMode, hov = Hov(H_TAB, t.mode);
            BYTE a = (BYTE)(i == 0 ? 255 : 255 * std::min(1.f, e * 1.4f));
            RectF r((REAL)cx, (REAL)(hy + S(3)), (REAL)dw, (REAL)(hh - S(6)));
            if (act) { SolidBrush b(C(COL_ACCENT, 230)); FillRound(g, &b, r, r.Height / 2); }
            else if (hov) { SolidBrush b(C(0xffffff, 24)); FillRound(g, &b, r, r.Height / 2); }
            g.SetClip(r);
            DrawText(g, t.name, fInfo, C(act || hov ? 0xffffff : COL_DIM, a), RectF(r.X + S(14), r.Y, (REAL)w, r.Height));
            if (act && showCnt) DrawText(g, cnt, fLabel, C(0xffffff, 190), RectF(r.X + S(14) + textW(t.name, fInfo) + S(8), r.Y, (REAL)S(60), r.Height));
            g.ResetClip();
            if (i == 0 || e > 0.6f) AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_TAB, t.mode);
            cx += dw;
        }
        tabsEnd = tx + fullW + S(8);
        }

        // right side, from the right edge: games per row
        int rx = W - pad;
        RECT st{rx - S(124), hy, rx, hy + hh};
        g_sliderTrack = st;
        {
            bool sh = Hov(H_SLIDER);
            SolidBrush b(C(0xffffff, sh ? 26 : 12)); FillRound(g, &b, RectF((REAL)st.left, (REAL)st.top, (REAL)(st.right - st.left), (REAL)hh), hh / 2.0f);
            SolidBrush ic(C(COL_DIM));   // grid icon
            REAL gx = (REAL)(st.left + S(14)), gy = (REAL)(hy + hh / 2 - S(6)), q = (REAL)S(5);
            for (int k = 0; k < 4; k++) g.FillRectangle(&ic, gx + (k % 2) * (q + S(2)), gy + (k / 2) * (q + S(2)), q, q);
            Pen pp(C(g_perRow > ROW_MIN ? (sh ? 0xffffff : COL_TEXT) : 0x55585e), (REAL)std::max(1.0, S(1.8) * 1.0));
            REAL mx = (REAL)(st.left + S(46)), py = (REAL)(hy + hh / 2), k6 = (REAL)S(5);
            g.DrawLine(&pp, mx - k6, py, mx + k6, py);
            DrawText(g, std::to_wstring(g_perRow), fTitle, C(0xffffff), RectF(mx + S(8), (REAL)hy, (REAL)S(34), (REAL)hh), StringAlignmentCenter);
            Pen pl(C(g_perRow < ROW_MAX ? (sh ? 0xffffff : COL_TEXT) : 0x55585e), (REAL)std::max(1.0, S(1.8) * 1.0));
            REAL px = (REAL)(st.right - S(20));
            g.DrawLine(&pl, px - k6, py, px + k6, py); g.DrawLine(&pl, px, py - k6, px, py + k6);
            AddHit(st.left, st.top, st.right, st.bottom, H_SLIDER);
        }
        rx = st.left - S(8);
        {   // sort
            wstring sn = SortName();
            int w = S(36) + textW(sn, fLabel) + S(24);
            RectF r((REAL)(rx - w), (REAL)hy, (REAL)w, (REAL)hh);
            bool hov = Hov(H_SORT);
            SolidBrush b(C(0xffffff, hov ? 26 : 12)); FillRound(g, &b, r, hh / 2.0f);
            Pen ip(C(hov ? 0xffffff : COL_DIM), (REAL)std::max(1.0, S(1.6) * 1.0));
            REAL ix = r.X + S(14), iy = r.Y + hh / 2.0f;
            g.DrawLine(&ip, ix, iy - S(5), ix + S(12), iy - S(5));
            g.DrawLine(&ip, ix, iy, ix + S(8), iy);
            g.DrawLine(&ip, ix, iy + S(5), ix + S(4), iy + S(5));
            DrawText(g, sn, fLabel, C(hov ? 0xffffff : COL_TEXT), RectF(r.X + S(34), r.Y, r.Width - S(34), r.Height));
            SolidBrush ar(C(hov ? 0xffffff : COL_DIM));
            REAL ax = r.X + r.Width - S(14), ay = r.Y + hh / 2.0f;
            PointF tri[3] = {PointF(ax - S(4), ay - S(2)), PointF(ax + S(4), ay - S(2)), PointF(ax, ay + S(3))};
            g.FillPolygon(&ar, tri, 3);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_SORT);
            g_sortBtn = {(LONG)r.X, (LONG)r.Y, (LONG)(r.X + r.Width), (LONG)(r.Y + r.Height)};
            rx = (int)r.X - S(8);
        }
        {   // filters
            int nf = 0; for (int k = 0; k < FLT_N; k++) if (g_flt & (1 << k)) nf++;
            wstring lab = L"Filters";
            int w = S(36) + textW(lab, fLabel) + (nf ? S(30) : S(14));
            RectF r((REAL)(rx - w), (REAL)hy, (REAL)w, (REAL)hh);
            bool hov = Hov(H_FILTER) || g_fltOpen;
            SolidBrush b(nf ? C(COL_ACCENT, hov ? 255 : 220) : C(0xffffff, hov ? 26 : 12)); FillRound(g, &b, r, hh / 2.0f);
            SolidBrush fi(C(nf || hov ? 0xffffff : COL_DIM));   // funnel
            REAL ix = r.X + S(14), iy = r.Y + hh / 2.0f - S(6);
            PointF fun[6] = {PointF(ix, iy), PointF(ix + S(12), iy), PointF(ix + S(7.5), iy + S(6)), PointF(ix + S(7.5), iy + S(12)),
                             PointF(ix + S(4.5), iy + S(10)), PointF(ix + S(4.5), iy + S(6))};
            g.FillPolygon(&fi, fun, 6);
            DrawText(g, lab, fLabel, C(nf || hov ? 0xffffff : COL_TEXT), RectF(r.X + S(32), r.Y, r.Width - S(32), r.Height));
            if (nf) {
                RectF bd(r.X + r.Width - S(26), r.Y + hh / 2.0f - S(9), (REAL)S(18), (REAL)S(18));
                SolidBrush bb(C(0xffffff)); g.FillEllipse(&bb, bd);
                DrawText(g, std::to_wstring(nf), fLabel, C(COL_ACCENT), bd, StringAlignmentCenter);
            }
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_FILTER);
            g_fltBtn = {(LONG)r.X, (LONG)r.Y, (LONG)(r.X + r.Width), (LONG)(r.Y + r.Height)};
            rx = (int)r.X - S(12);
            if (nf) {   // one click: all filters off
                RectF c((REAL)(r.X - S(6) - hh), (REAL)hy, (REAL)hh, (REAL)hh);
                bool ch = Hov(H_FLTCLEAR);
                SolidBrush cb(C(0xffffff, ch ? 40 : 14)); g.FillEllipse(&cb, c);
                Pen xp(C(ch ? 0xffffff : COL_TEXT), (REAL)std::max(1.0, S(1.7) * 1.0)); REAL cx2 = c.X + c.Width / 2, cy2 = c.Y + c.Height / 2, k5 = (REAL)S(5);
                g.DrawLine(&xp, cx2 - k5, cy2 - k5, cx2 + k5, cy2 + k5); g.DrawLine(&xp, cx2 + k5, cy2 - k5, cx2 - k5, cy2 + k5);
                AddHit((int)c.X, (int)c.Y, (int)(c.X + c.Width), (int)(c.Y + c.Height), H_FLTCLEAR);
                rx = (int)c.X - S(12);
            }
        }
        {   // search box (the edit control sits on top of it)
            int sw = std::min(S(280), rx - tabsEnd - S(12));
            RECT sr{};
            if (sw >= S(120)) {
                sr = {rx - sw, hy, rx, hy + hh};
                bool foc = GetFocus() == g_edit;
                SolidBrush fb(C(COL_FIELD)); FillRound(g, &fb, RectF((REAL)sr.left, (REAL)sr.top, (REAL)sw, (REAL)hh), hh / 2.0f);
                if (foc) { Pen fp(C(COL_ACCENT, 200), (REAL)std::max(1, S(1))); GraphicsPath pth; RoundPath(pth, RectF((REAL)sr.left, (REAL)sr.top, (REAL)sw, (REAL)hh), hh / 2.0f); g.DrawPath(&fp, &pth); }
                Pen mp(C(COL_DIM), (REAL)std::max(1.0, S(1.6) * 1.0));   // magnifier
                REAL mx = (REAL)(sr.left + S(14)), my = (REAL)(hy + hh / 2 - S(6));
                g.DrawEllipse(&mp, mx, my, (REAL)S(9), (REAL)S(9));
                g.DrawLine(&mp, mx + S(8), my + S(8), mx + S(12), my + S(12));
                AddHit(sr.left, sr.top, sr.right, sr.bottom, H_SEARCH);
            }
            if (!EqualRect(&sr, &g_searchRc)) { g_searchRc = sr; LayoutEdit(); }
        }
    }
    Pen line(C(0xffffff, 16), 1);
    g.DrawLine(&line, x0 + pad, top + S(62), W - pad, top + S(62));

    int y0 = top + S(63), areaH = H - y0;
    if (g_viewMode == V_COLLECTIONS) { PaintCollections(g, W, H, x0, y0, pad, gap, areaW, areaH); return; }
    int cols = g_perRow;
    int shelfTitleH = S(44), gridTitleH = S(48);
    bool home = IsHome();

    // ---- measure content
    int content = S(14);
    int heroLP = home && g_homeHero ? LastPlayedGame() : -1;
    int homeHeroH = heroLP >= 0 ? std::min(S(300), (int)(areaW / 3.4)) + S(24) : 0;
    if (home) {
        content += homeHeroH;
        for (size_t k = 0; k < g_shelves.size(); k++)
            content += shelfTitleH + (g_shelfData[k].empty() ? S(56) : (int)(g_tileH * ShelfScaleOf(g_shelves[k])) + S(22)) + S(8);
        content += S(52) + (g_shelves.empty() ? S(40) : 0);   // "Edit Home" (+ hint)
    }
    int nameH = g_tileStyle == 1 ? S(44) : 0, listRowH = S(58);
    if (g_tileStyle == 2 || g_viewMode == V_ACH) content += S(36) + (int)g_view.size() * listRowH + S(20);
    else content += ((int)(g_view.size() + cols - 1) / cols) * (g_tileH + nameH + gap) + S(20) + (g_hoverBox && !nameH ? S(56) : 0);   // room for the name box under the last row
    g_gridMax = std::max(0, content - areaH);
    if (g_scrollAnchor >= 0) { g_gridScroll = (int)(g_scrollAnchor * g_gridMax); g_gridPos = g_gridScroll; g_scrollAnchor = -1; }
    g_gridScroll = std::max(0, std::min(g_gridScroll, g_gridMax));
    g_gridPos = std::max(0.0, std::min(g_gridPos, (double)g_gridMax));

    g_label = HoverLabel();
    if (g_view.empty() && !home) {
        bool narrowed = !g_filter.empty() || g_flt;
        wstring msg = narrowed ? wstring(g_flt ? L"No games match these filters." : L"Nothing matches your search.")
                    : g_viewMode == V_HIDDEN ? L"No hidden games." : g_viewMode == V_FAV ? L"No favorites yet."
                    : g_viewMode == V_COL ? L"This collection is empty." : L"Nothing here yet.";
        wstring hint = narrowed ? L"" : g_viewMode == V_FAV ? L"Click the star on a game page, or drag a cover onto Favorites in the sidebar."
                    : g_viewMode == V_COL ? L"Right-click a game > Add to collection, or drag covers onto the collection in the sidebar."
                    : g_viewMode == V_HIDDEN ? L"Right-click a game > Hide game, or press Del." : L"";
        REAL cy = (REAL)(y0 + S(80));
        DrawText(g, msg, fItem, C(COL_TEXT), RectF((REAL)x0, cy, (REAL)(W - x0), (REAL)S(26)), StringAlignmentCenter);
        if (!hint.empty()) DrawText(g, hint, fInfo, C(COL_DIM), RectF((REAL)x0, cy + S(30), (REAL)(W - x0), (REAL)S(22)), StringAlignmentCenter);
        if (narrowed) {
            RectF b((REAL)(x0 + (W - x0) / 2 - S(110)), cy + S(42), (REAL)S(220), (REAL)S(36));
            SolidBrush bb(C(COL_ACCENT, Hov(H_CLEARALL) ? 255 : 210)); FillRound(g, &bb, b, (REAL)S(18));
            DrawText(g, g_flt && !g_filter.empty() ? L"Clear filters and search" : g_flt ? L"Clear filters" : L"Clear search", fLabel, C(0xffffff), b, StringAlignmentCenter);
            AddHit((int)b.X, (int)b.Y, (int)(b.X + b.Width), (int)(b.Y + b.Height), H_CLEARALL);
        }
        return;
    }

    g.SetClip(Rect(x0, y0 + 1, W - x0, areaH));
    struct Late { int gi; RectF r; float v; };
    vector<Late> late;
    int y = y0 + S(14) - (int)g_gridPos + (int)(S(18) * (1 - PageAnimP())), slot = 0;
    auto tile = [&](int gi, RectF rc) {
        float v = AnimV(slot);
        { float ep = TileEnterP(slot); if (ep < 1) rc.Y += S(22) * (1 - ep); }
        int hy0 = std::max((int)rc.Y, y0), hy1 = (int)(rc.Y + rc.Height);
        int hx0 = std::max((int)rc.X, x0 + pad - S(2)), hx1 = std::min((int)(rc.X + rc.Width), W - pad + S(2));
        if (hy1 > hy0 && hx1 > hx0) AddHit(hx0, hy0, hx1, hy1, H_TILE, gi, slot);
        if (v > 0) late.push_back({gi, rc, v}); else DrawTile(g, gi, rc, 0);
        slot++;
    };

    g_nav.clear();
    if (home) {
        if (heroLP >= 0) { PaintHomeHero(g, heroLP, RectF((REAL)(x0 + pad), (REAL)(y + S(4)), (REAL)areaW, (REAL)(homeHeroH - S(24))), y); y += homeHeroH; }
        for (int k = 0; k < (int)g_shelves.size(); k++) {
            vector<int>& l = g_shelfData[k];
            double sc = ShelfScaleOf(g_shelves[k]);
            int stw = (int)(g_tileW * sc), sth = (int)(g_tileH * sc);
            int rowH = l.empty() ? S(56) : sth + S(22);
            if (!l.empty()) {
                vector<NavCell> row;
                for (int i = 0; i < (int)l.size(); i++) row.push_back({l[i], slot + i, k, i, y + shelfTitleH + (int)g_gridPos, i * (stw + gap), 0, sth});
                g_nav.push_back(row);
            }
            if (y + shelfTitleH + rowH > y0 && y < H) {
                {   // shelf header: title (click = shelf menu), count, dots, "See all"
                    wstring t = ShelfTitle(ShelfBase(g_shelves[k]));
                    StringFormat nw; nw.SetFormatFlags(StringFormatFlagsNoWrap);
                    RectF tm; g.MeasureString(t.c_str(), -1, fTitle, PointF(0, 0), &nw, &tm);
                    REAL tx0 = (REAL)(x0 + pad), ty0 = (REAL)(y + S(6));
                    bool hv = Hov(H_SHELF_MENU, k);
                    DrawText(g, t, fTitle, C(hv ? 0xffffff : COL_TEXT), RectF(tx0, ty0, tm.Width + S(6), (REAL)S(30)));
                    REAL cx = tx0 + tm.Width + S(10);
                    if (!l.empty()) {
                        wstring c = std::to_wstring(l.size());
                        RectF cm; g.MeasureString(c.c_str(), -1, fLabel, PointF(0, 0), &nw, &cm);
                        RectF cb(cx, ty0 + S(6), cm.Width + S(14), (REAL)S(18));
                        SolidBrush b(C(0xffffff, 22)); FillRound(g, &b, cb, (REAL)S(9));
                        DrawText(g, c, fLabel, C(COL_DIM), cb, StringAlignmentCenter);
                        cx += cb.Width + S(8);
                    }
                    SolidBrush db(C(hv ? 0xffffff : COL_DIM));
                    for (int d = 0; d < 3; d++) g.FillEllipse(&db, cx + d * S(6), ty0 + S(14), (REAL)S(3), (REAL)S(3));
                    cx += S(24);
                    AddHit((int)tx0, (int)ty0, (int)cx, (int)ty0 + S(30), H_SHELF_MENU, k);
                    if (!l.empty()) {
                        RectF sa(cx + S(4), ty0 + S(2), (REAL)S(86), (REAL)S(26));
                        bool sh = Hov(H_SHELF_ALL, k);
                        SolidBrush sb(C(sh ? COL_ACCENT : 0xffffff, sh ? 230 : 14)); FillRound(g, &sb, sa, (REAL)S(13));
                        DrawText(g, L"See all  \u203a", fLabel, C(sh ? 0xffffff : COL_TEXT), sa, StringAlignmentCenter);
                        AddHit((int)sa.X, (int)sa.Y, (int)(sa.X + sa.Width), (int)(sa.Y + sa.Height), H_SHELF_ALL, k);
                    }
                }
                int contentW = (int)l.size() * (stw + gap) - gap;
                int maxS = std::max(0, contentW - areaW);
                g_shelfTgt[k] = std::max(0.0, std::min(g_shelfTgt[k], (double)maxS));
                g_shelfPos[k] = std::max(0.0, std::min(g_shelfPos[k], (double)maxS));
                if (maxS > 0) {
                    REAL bs = (REAL)S(28), by = (REAL)(y + S(7));
                    PaintRoundBtn(g, RectF((REAL)(W - pad - bs * 2 - S(8)), by, bs, bs), H_SHELF_L, k, g_shelfTgt[k] > 0, true);
                    PaintRoundBtn(g, RectF((REAL)(W - pad) - bs, by, bs, bs), H_SHELF_R, k, g_shelfTgt[k] < maxS, false);
                }
                int ry = y + shelfTitleH;
                if (l.empty()) {
                    RectF er((REAL)(x0 + pad), (REAL)ry, (REAL)areaW, (REAL)S(44));
                    Pen dash(C(0xffffff, 40), 1); dash.SetDashStyle(DashStyleDash);
                    GraphicsPath p; RoundPath(p, er, (REAL)S(6)); g.DrawPath(&dash, &p);
                    DrawText(g, ShelfBase(g_shelves[k]) == L"fav" ? L"Star a game to see it here" : L"Nothing here yet", fInfo, C(COL_DIM), er, StringAlignmentCenter);
                } else {
                    GraphicsState st = g.Save();
                    g.SetClip(Rect(x0 + pad - S(12), std::max(y0 + 1, ry - S(14)), areaW + S(24), sth + S(30)), CombineModeIntersect);
                    for (int i = 0; i < (int)l.size(); i++) {
                        int x = x0 + pad + i * (stw + gap) - (int)g_shelfPos[k];
                        if (x + stw < x0 || x > W) { slot++; continue; }
                        tile(l[i], RectF((REAL)x, (REAL)ry, (REAL)stw, (REAL)sth));
                    }
                    for (auto& t : late) DrawTile(g, t.gi, t.r, t.v);   // lifted tiles stay inside the shelf clip
                    late.clear();
                    g.Restore(st);
                }
            } else slot += (int)l.size();
            y += shelfTitleH + rowH + S(8);
        }
        // "+ add shelf"
        if (g_shelves.empty()) {
            DrawText(g, L"Your home page has no rows. Edit Home adds rows for recent games, favorites, collections or a status.", fItem, C(COL_DIM), RectF((REAL)(x0 + pad), (REAL)(y + S(4)), (REAL)areaW, (REAL)S(26)));
            y += S(40);
        }
        RectF ab((REAL)(x0 + pad), (REAL)(y + S(4)), (REAL)S(150), (REAL)S(34));
        bool ah = Hov(H_ADD_SHELF);
        SolidBrush abb(C(0xffffff, ah ? 40 : 18));
        FillRound(g, &abb, ab, (REAL)S(17));
        DrawText(g, L"EDIT HOME", fLabel, C(ah ? 0xffffff : COL_TEXT), ab, StringAlignmentCenter);
        AddHit((int)ab.X, (int)ab.Y, (int)(ab.X + ab.Width), (int)(ab.Y + ab.Height), H_ADD_SHELF);
        { g_nav.push_back({}); NavCell nc{-1, 0, -1, 0, (int)ab.Y + (int)g_gridPos, 0}; nc.kind = 2; nc.h = (int)ab.Height; g_nav.back().push_back(nc); }   // reachable with the controller
        y += S(52);
    }

    if (g_tileStyle == 2 || g_viewMode == V_ACH) {   // ---- list view (always for the achievements view)
        int lx = x0 + pad, lw = areaW, right = lx + lw - S(12), colW = S(140);
        int nC = lw > S(980) ? 4 : lw > S(760) ? 3 : 2;
        static const wchar_t* CL[4] = {L"SIZE", L"LAST PLAYED", L"PLAY TIME", L"STATUS"};
        static const int CS[4] = {-1, 1, 2, -1};
        int nameX = lx + S(56), nameW = right - nC * colW - nameX - S(10);
        if (y + S(30) > y0 - S(10)) {
            auto hdr = [&](const wchar_t* t, int x, int w, int sortId) {
                bool on = sortId >= 0 && g_sort == sortId, hv = sortId >= 0 && Hov(H_LISTSORT, sortId);
                DrawText(g, wstring(t) + (on ? L"  ▾" : L""), fLabel, C(on ? COL_ACCENT : hv ? 0xffffff : COL_DIM), RectF((REAL)x, (REAL)y, (REAL)w, (REAL)S(28)));
                if (sortId >= 0) AddHit(x, std::max(y, y0), x + w, y + S(28), H_LISTSORT, sortId);
            };
            hdr(L"NAME", nameX, nameW, g_viewMode == V_ACH ? -1 : 0);
            if (g_viewMode == V_ACH) hdr(L"ACHIEVEMENTS", right - nC * colW, nC * colW, -1);
            else for (int c = 0; c < nC; c++) hdr(CL[c], right - (c + 1) * colW, colW, CS[c]);
        }
        y += S(36);
        for (int k = 0; k < (int)g_view.size(); k++) {
            int gi = g_view[k], ry = y + k * listRowH;
            g_nav.push_back({});
            g_nav.back().push_back({gi, slot, -1, k, ry + (int)g_gridPos, 0});
            if (ry + listRowH < y0 || ry > H) { slot++; continue; }
            Game& gm = g_games[gi];
            RectF rr((REAL)lx, (REAL)ry, (REAL)lw, (REAL)(listRowH - S(4)));
            bool hv = Hov(H_TILE, gi), sel = g_selSet.count(gi) > 0;
            if (sel || hv || (k & 1)) { SolidBrush rb(sel ? C(COL_ACCENT, 70) : C(0xffffff, hv ? 22 : 6)); FillRound(g, &rb, rr, (REAL)S(6)); }
            AddHit((int)rr.X, std::max((int)rr.Y, y0), (int)(rr.X + rr.Width), (int)(rr.Y + rr.Height), H_TILE, gi, slot);
            RectF th(rr.X + S(10), rr.Y + S(4), (REAL)S(30), rr.Height - S(8));
            if (Bitmap* b = Cover(gi)) DrawCover(g, b, th, (REAL)S(3)); else { SolidBrush pb(C(COL_PH_TOP)); FillRound(g, &pb, th, (REAL)S(3)); }
            DrawText(g, gm.name, fItem, C(sel || hv ? 0xffffff : COL_TEXT), RectF((REAL)nameX, rr.Y + S(5), (REAL)nameW, (REAL)S(22)));
            wstring sub = gm.steam ? L"Steam" : gm.epic ? L"Epic Games" : CustStr(gm.key, L"Source").empty() ? L"Added by you" : CustStr(gm.key, L"Source");
            if (gm.running) sub += L"  ·  Playing now";
            else if (gm.steam && DlBusy(gm)) sub += L"  ·  " + DlWord(gm) + (DlPct(gm).empty() ? L"" : L" " + DlPct(gm));
            else if (!gm.installed) sub += L"  ·  Not installed";
            if (gm.fav) sub += L"  ·  ★";
            DrawText(g, sub, fInfo, C(COL_DIM), RectF((REAL)nameX, rr.Y + S(27), (REAL)nameW, (REAL)S(18)));
            if (g_viewMode == V_ACH) {   // progress bar instead of the columns
                const AchSum* a = AchOf(gm);
                int ax = right - nC * colW, aw = nC * colW - S(10);
                double pc = a ? (double)a->done / a->total : 0;
                wchar_t tb[64]; swprintf(tb, 64, L"%d / %d   \u00b7   %d %%", a ? a->done : 0, a ? a->total : 0, (int)(pc * 100 + 0.5));
                DrawText(g, tb, fInfo, C(pc >= 1 ? 0x75b022 : COL_TEXT), RectF((REAL)ax, rr.Y + S(4), (REAL)aw, (REAL)S(22)));
                RectF bar((REAL)ax, rr.Y + S(32), (REAL)aw, (REAL)S(6));
                SolidBrush tb2(C(0xffffff, 28)); FillRound(g, &tb2, bar, (REAL)S(3));
                if (pc > 0) { SolidBrush fb(C(pc >= 1 ? 0x75b022 : COL_ACCENT)); FillRound(g, &fb, RectF(bar.X, bar.Y, std::max((REAL)S(6), (REAL)(bar.Width * pc)), bar.Height), (REAL)S(3)); }
                slot++; continue;
            }
            for (int c = 0; c < nC; c++) {
                int cx = right - (c + 1) * colW;
                wstring v; DWORD vc = COL_TEXT;
                if (c == 0) v = g_showSize && gm.installed && gm.size ? FmtSize(gm.size) : L"-";
                else if (c == 1) { v = gm.running ? L"Now" : FmtDate(gm.lastPlayed); if (gm.running) vc = 0x8ed629; }
                else if (c == 2) v = gm.playSec >= 60 ? FmtPlay(gm.playSec) : L"-";
                else { v = gm.status ? STATUS_NAMES[gm.status] : L"-"; if (gm.status) vc = STATUS_COL[gm.status]; }
                DrawText(g, v, fInfo, C(vc), RectF((REAL)cx, rr.Y, (REAL)colW, rr.Height));
            }
            slot++;
        }
    } else {
        int step = g_tileH + nameH + gap;
        for (int k = 0; k < (int)g_view.size(); k++) {
            int r = k / cols, c = k % cols;
            if (c == 0) g_nav.push_back({});
            g_nav.back().push_back({g_view[k], slot + k, -1, k, y + r * step + (int)g_gridPos, c * (g_tileW + gap)});
        }
        for (int k = 0; k < (int)g_view.size(); k++) {
            int r = k / cols, c = k % cols;
            int x = x0 + pad + c * (g_tileW + gap);
            int ty = y + r * step;
            if (ty + g_tileH + nameH < y0 - S(10) || ty > H) { slot++; continue; }
            tile(g_view[k], RectF((REAL)x, (REAL)ty, (REAL)g_tileW, (REAL)g_tileH));
            if (nameH) {   // name (and play time) under the cover
                const Game& gm = g_games[g_view[k]];
                bool hv = Hov(H_TILE, g_view[k]);
                DrawText(g, gm.name, fInfo, C(hv ? 0xffffff : COL_TEXT), RectF((REAL)x, (REAL)(ty + g_tileH + S(6)), (REAL)g_tileW, (REAL)S(18)));
                wstring sub = gm.running ? L"Playing now" : gm.playSec >= 60 ? FmtPlay(gm.playSec) : (!gm.installed ? L"Not installed" : L"");
                if (!sub.empty()) DrawText(g, sub, fLabel, C(gm.running ? 0x8ed629 : COL_DIM), RectF((REAL)x, (REAL)(ty + g_tileH + S(24)), (REAL)g_tileW, (REAL)S(16)));
            }
        }
    }
    std::sort(late.begin(), late.end(), [](const Late& a, const Late& b) { return a.v < b.v; });
    for (auto& t : late) DrawTile(g, t.gi, t.r, t.v);
    if (g_hoverBox && g_tileStyle == 0 && g_viewMode != V_ACH) DrawHoverLabel(g, x0 + S(8), W - S(8)); else g_label = HoverLabel();
    g.ResetClip();

    // fade the content under the header edge
    LinearGradientBrush fadeTop(PointF(0, (REAL)y0), PointF(0, (REAL)(y0 + S(14))), C(COL_MAIN_TOP, 150), C(COL_MAIN_TOP, 0)); fadeTop.SetWrapMode(WrapModeTileFlipXY);
    g.FillRectangle(&fadeTop, RectF((REAL)x0, (REAL)y0 + 1, (REAL)(W - x0), (REAL)S(13)));

    DrawGridScrollbar(g, W, y0, areaH);
}

static void BuildHero(int gi, int w, int h) {
    delete g_heroBmp; g_heroBmp = nullptr;
    delete g_ambient; g_ambient = nullptr;
    g_heroFor = gi; g_heroW = w; g_heroH = h;
    Game& gm = g_games[gi];
    g_heroBmp = new Bitmap(w, h, PixelFormat32bppPARGB);
    g_ambient = new Bitmap(48, 18, PixelFormat32bppPARGB);
    Graphics g(g_heroBmp), ga(g_ambient);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    ga.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    LinearGradientBrush base(PointF(0, 0), PointF((REAL)w, (REAL)h), C(COL_PH_TOP), C(COL_PAGE)); base.SetWrapMode(WrapModeTileFlipXY);
    g.FillRectangle(&base, 0, 0, w, h);
    ga.Clear(C(COL_PAGE));
    Image* im = LoadImg(gm.hero);
    bool fallback = false;
    if (!im) { im = LoadImg(gm.header); fallback = true; }
    if (!im) { im = LoadImg(gm.cover); fallback = true; }
    if (im) {
        DrawFill(g, im, RectF(0, 0, (REAL)w, (REAL)h), fallback ? 0.3f : 0.5f);
        DrawFill(ga, im, RectF(0, 0, 48, 18), 0.5f);
        delete im;
        if (fallback) { SolidBrush dim(C(COL_PAGE, 140)); g.FillRectangle(&dim, 0, 0, w, h); }
    }
}

static wstring FmtSize(unsigned long long b) {
    wchar_t s[64];
    if (b >= (1ull << 30)) swprintf(s, 64, L"%.1f GB", b / 1073741824.0);
    else swprintf(s, 64, L"%.0f MB", b / 1048576.0);
    return s;
}
static wstring FmtPlay(long long sec) {
    if (sec < 60) return sec > 0 ? L"< 1 minute" : L"None";
    wchar_t s[64];
    if (g_playFmt == 1) { if (sec < 3600) swprintf(s, 64, L"%lld min", sec / 60); else swprintf(s, 64, L"%lld h %lld min", sec / 3600, (sec % 3600) / 60); return s; }
    if (sec < 3600) swprintf(s, 64, L"%lld minutes", sec / 60);
    else swprintf(s, 64, L"%.1f hours", sec / 3600.0);
    return s;
}
static wstring FmtDate(long long t) {
    if (t <= 0) return L"Never";
    ULARGE_INTEGER u; u.QuadPart = (ULONGLONG)t * 10000000ULL + 116444736000000000ULL;
    FILETIME ft{u.LowPart, u.HighPart}, lt; SYSTEMTIME st;
    FileTimeToLocalFileTime(&ft, &lt); FileTimeToSystemTime(&lt, &st);
    // always English, like Steam: Today / Yesterday / Dec 1 / Dec 1, 2025
    static const wchar_t* mon[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    SYSTEMTIME now; GetLocalTime(&now);
    auto dayNum = [](const SYSTEMTIME& d) {   // days since an epoch, for "today"/"yesterday"
        FILETIME f; SYSTEMTIME x = d; x.wHour = x.wMinute = x.wSecond = x.wMilliseconds = 0;
        SystemTimeToFileTime(&x, &f);
        ULARGE_INTEGER q; q.LowPart = f.dwLowDateTime; q.HighPart = f.dwHighDateTime;
        return (long long)(q.QuadPart / 864000000000ULL);
    };
    long long diff = dayNum(now) - dayNum(st);
    if (diff == 0) return L"Today";
    if (diff == 1) return L"Yesterday";
    wchar_t s[64];
    if (g_dateFmt == 1) { swprintf(s, 64, L"%02d.%02d.%d", st.wDay, st.wMonth, st.wYear); return s; }
    if (g_dateFmt == 2) { swprintf(s, 64, L"%d-%02d-%02d", st.wYear, st.wMonth, st.wDay); return s; }
    if (st.wYear == now.wYear) swprintf(s, 64, L"%ls %d", mon[(st.wMonth + 11) % 12], st.wDay);
    else swprintf(s, 64, L"%ls %d, %d", mon[(st.wMonth + 11) % 12], st.wDay, st.wYear);
    return s;
}
