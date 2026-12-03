// Diesel Launcher - UI state, animations, fonts, title bar, sidebar, tiles, toasts
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- UI state
enum HitType { H_NONE, H_MIN, H_MAX, H_CLOSE, H_SIDE, H_TILE, H_PLAY, H_BACK, H_BROWSE, H_STORE, H_TOGGLE, H_SLIDER, H_SETTINGS, H_MANAGE, H_LOGO, H_LOGO_SIZE, H_LOGO_DONE, H_LOGO_CANCEL, H_LOGO_RESET, H_SIDE_HDR, H_VIEW, H_SORT, H_FAV, H_SHELF_MENU, H_SHELF_L, H_SHELF_R, H_ADD_SHELF, H_COLCARD, H_BULK, H_ACH, H_ACHALL, H_ACHBG, H_ACHPANEL, H_ACHCLOSE, H_SEARCH, H_TAB, H_FILTER, H_NAVBACK, H_NAVFWD, H_SCROLL, H_LOGO_ANCHOR, H_FLTCHIP, H_FLTPANEL, H_LISTSORT, H_UNDO, H_NOTIF, H_CLEARALL, H_TOOL, H_TOOLADD, H_PLAYMENU, H_VIEWITEM, H_VIEWPANEL, H_ARTBG, H_ARTPANEL, H_ARTCLOSE, H_ARTTAB, H_ARTITEM, H_SORTPANEL, H_SORTITEM, H_MINI, H_HLTB, H_HLTBLINK, H_SHELF_ALL, H_BIGPIC, H_PGCHIP, H_LOGOADJ, H_LOGOZONE, H_MENU, H_ACHFILT, H_ACHSORT, H_HERO, H_HEROPLAY, H_HEDIT, H_FLTCLEAR };
struct Hit { RECT r; HitType t; int idx; int slot; };
static wstring g_toast; static ULONGLONG g_toastUntil = 0;   // short message shown in the title bar
static DWORD WINAPI HeroFetch(LPVOID p);
static vector<Hit> g_hits;
static HitType g_hovT = H_NONE; static int g_hovI = -1, g_hovSlot = 0;
static HitType g_downT = H_NONE; static int g_downI = -1;
static int g_sel = -1;            // selected game (index into g_games)
static bool g_detail = false;
static bool g_collapsed = false, g_dragSlider = false;
static RECT g_sliderTrack{};
static double g_scrollAnchor = -1;
static bool g_sideCovers = true;
// logo placement editor
static bool g_logoEdit = false;
static RectF g_pgCoverRect;   // cover on the game page (for dropped pictures)
static int g_logoDrag = 0;                 // 1 move, 2 resize
static int g_snapX = 0, g_snapY = 0;       // guide lines shown while dragging: 1 = centre, 2/3 = margin
static int g_eAnchor = -1;               // anchor chosen while editing
static double g_ex, g_ey, g_ew = -1;       // placement being edited (fractions of banner)
static REAL g_dragDX, g_dragDY;
static RectF g_logoRect; static Rect g_heroBox;
static void ToggleSidebar();
static int g_sideScroll = 0, g_gridScroll = 0, g_sideMax = 0, g_gridMax = 0;   // scroll targets
static double g_sidePos = 0, g_gridPos = 0;                                     // animated scroll positions
// keyboard / controller navigation map, rebuilt on every library paint
struct NavCell { int gi, slot, shelf, idx, absY, lx, kind = 0, h = 0; };   // kind 1 = collection card   // absY: y with scroll 0; lx: x inside the row (shelves scroll)
static vector<vector<NavCell>> g_nav;
static int g_navR = -1, g_navC = 0;
static POINT g_padCur{};   // pointer position when the controller took over
static bool g_padConnected = false, g_padActive = false, g_padHints = true;   // controller button hints
static bool g_bp = false;   // Big Picture mode
static void PaintBP(Graphics& g, int W, int H); static void BpPad(int fdir, WORD pressed, bool lt, bool rt); static void ToggleBigPicture();
static bool g_splashOn = true;                                                 // launch splash
static bool g_menuDone = true;                                                 // no dark menu open
static POINT g_lastMouse{-1, -1};
struct Anim { int slot; float v; };
static vector<Anim> g_anims;               // hover lift of individual tiles
static bool g_animTimer = false, g_fading = false;
static float AnimV(int slot) { for (auto& a : g_anims) if (a.slot == slot) return a.v; return 0; }
static ULONGLONG g_animLast = 0; static double g_animF = 1;   // frames (at 60 Hz) since the last animation step
static double Ek(double k) { k = std::min(1.0, std::max(0.0, k)); return 1 - pow(1 - k, g_animF); }   // per-frame easing factor, made independent of the frame rate
static void Animate() {
    if (!g_animTimer) { timeBeginPeriod(1); SetTimer(g_hwnd, 2, 8, nullptr); g_animTimer = true; g_animLast = GetTickCount64() - 16; }
}
static void AnimStop() { if (g_animTimer) { KillTimer(g_hwnd, 2); timeEndPeriod(1); g_animTimer = false; } }
static bool StepAnims() {
    bool active = false;
    {
        ULONGLONG now = GetTickCount64();
        double dt = g_animLast ? (double)(now - g_animLast) : 16.667;
        g_animF = std::max(0.2, std::min(4.0, dt / 16.667)); g_animLast = now;
    }
    if (g_embSpinStart) active = true;   // title bar emblem spin
    if (GetTickCount64() - g_pageAnimT < 560 * AnimK() + 20 || GetTickCount64() - g_toastT < 220 * AnimK() + 20) active = true;   // page and message transitions (covers arrive staggered)
    {   // compact tabs open / close
        float t = (!g_tabsCompact || g_hovT == H_TAB || g_hovT == H_VIEW) ? 1.f : 0.f;
        if (g_tabExp != t) { g_tabExp += (t - g_tabExp) * (AnimKf(AN_TABS) > 0 ? (float)Ek(0.22 / AnimK()) : 1.f); if (fabsf(t - g_tabExp) < 0.01f) g_tabExp = t; active = true; }
    }
    int target = g_hovT == H_TILE ? g_hovSlot : -1;
    if (target >= 0 && AnimV(target) == 0 && std::none_of(g_anims.begin(), g_anims.end(), [&](const Anim& a) { return a.slot == target; }))
        g_anims.push_back({target, 0});
    for (auto& a : g_anims) {
        float t = a.slot == target ? 1.f : 0.f;
        a.v += (t - a.v) * (AnimKf(AN_HOVER) > 0 ? (float)Ek(0.32 / AnimK()) : 1.f);
        if (fabs(t - a.v) < 0.02f) a.v = t; else active = true;
    }
    g_anims.erase(std::remove_if(g_anims.begin(), g_anims.end(), [](const Anim& a) { return a.v <= 0; }), g_anims.end());
    auto ease = [&](double& cur, double tgt) {
        if (fabs(tgt - cur) < 0.6 || AnimKf(AN_SCROLL) <= 0) cur = tgt; else { cur += (tgt - cur) * Ek(0.24 / AnimK()); active = true; }
    };
    ease(g_gridPos, g_gridScroll);
    ease(g_sidePos, g_sideScroll);
    for (size_t k = 0; k < g_shelfPos.size() && k < g_shelfTgt.size(); k++) ease(g_shelfPos[k], g_shelfTgt[k]);
    return active || g_fading;
}
static int g_lastTile = -1; static DWORD g_lastTileTime = 0;
static Font *fTitle = nullptr, *fItem = nullptr, *fLabel = nullptr, *fHead = nullptr, *fBig = nullptr, *fBtn = nullptr, *fInfo = nullptr;
static HFONT g_editFont; static HBRUSH g_editBrush;

static Bitmap* g_heroBmp = nullptr; static int g_heroFor = -1, g_heroW = 0, g_heroH = 0;
static void CreateFonts() {
    for (Font* f : {fTitle, fItem, fInfo, fLabel, fHead, fBig, fBtn}) delete f;
    FontFamily ff(g_fontName.c_str());
    if (!ff.IsAvailable()) { g_fontName = L"Segoe UI"; }
    FontFamily ff2(g_fontName.c_str());
    FontFamily& fam = ff.IsAvailable() ? ff : ff2;
    fTitle = new Font(&fam, (REAL)(S(14) * g_textPct / 100.0), FontStyleBold, UnitPixel);
    fItem  = new Font(&fam, (REAL)(S(14) * g_textPct / 100.0), FontStyleRegular, UnitPixel);
    fInfo  = new Font(&fam, (REAL)(S(13) * g_textPct / 100.0), FontStyleRegular, UnitPixel);
    fLabel = new Font(&fam, (REAL)(S(11) * g_textPct / 100.0), FontStyleBold, UnitPixel);
    fHead  = new Font(&fam, (REAL)(S(18) * g_textPct / 100.0), FontStyleBold, UnitPixel);
    fBig   = new Font(&fam, (REAL)(S(44) * g_textPct / 100.0), FontStyleBold, UnitPixel);
    fBtn   = new Font(&fam, (REAL)(S(19) * g_textPct / 100.0), FontStyleBold, UnitPixel);
}
static Bitmap* g_ambient = nullptr;        // tiny copy of the banner, stretched as a blurred colour wash
static Image* g_logoImg = nullptr; static int g_logoFor = -1;

static int TB() { return S(g_tbPx); }   // title bar height
static int SW() { if (g_mini) { RECT r; GetClientRect(g_hwnd, &r); return r.right; } return g_collapsed ? 0 : S(g_sideW); }  // sidebar width

static void AddHit(int l, int t, int r, int b, HitType ty, int idx = -1, int slot = 0) { g_hits.push_back({{l, t, r, b}, ty, idx, slot}); }
static bool Hov(HitType t, int i = -1) { return g_hovT == t && (i < 0 || g_hovI == i); }

// the Diesel emblem: PNG resources 2 (whole), 3 frame, 4 pistons, 5 hub (the pistons can spin)
static Bitmap* LoadPngRes(int id) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return nullptr;
    DWORD sz = SizeofResource(nullptr, r); const void* src = LockResource(LoadResource(nullptr, r));
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!src || !mem) return nullptr;
    memcpy(GlobalLock(mem), src, sz); GlobalUnlock(mem);
    IStream* st = nullptr;
    if (FAILED(CreateStreamOnHGlobal(mem, TRUE, &st))) return nullptr;
    Bitmap* tmp = Bitmap::FromStream(st), *bmp = nullptr;
    if (tmp && tmp->GetLastStatus() == Ok) {   // copy out, so the stream can go
        bmp = new Bitmap(tmp->GetWidth(), tmp->GetHeight(), PixelFormat32bppPARGB);
        Graphics eg(bmp); eg.DrawImage(tmp, 0, 0, tmp->GetWidth(), tmp->GetHeight());
    }
    delete tmp; st->Release();
    return bmp;
}
static Bitmap* EmbLayer(int id) {
    static Bitmap* cache[6] = {}; static bool tried[6] = {};
    if (id < 2 || id > 5) return nullptr;
    if (!tried[id]) { tried[id] = true; cache[id] = LoadPngRes(id); }
    return cache[id];
}
static Bitmap* Emblem() { return EmbLayer(2); }

static void DrawEmblemSpin(Graphics& g, REAL x, REAL y, REAL sz, REAL angle) {
    InterpolationMode im = g.GetInterpolationMode();
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    if (Bitmap* f = EmbLayer(3)) g.DrawImage(f, RectF(x, y, sz, sz));
    if (Bitmap* b = EmbLayer(4)) {
        GraphicsState st = g.Save();
        g.TranslateTransform(x + sz / 2, y + sz / 2);
        g.RotateTransform(angle);
        g.DrawImage(b, RectF(-sz / 2, -sz / 2, sz, sz));
        g.Restore(st);
    }
    if (Bitmap* h = EmbLayer(5)) g.DrawImage(h, RectF(x, y, sz, sz));
    g.SetInterpolationMode(im);
}
static REAL EmblemAngle() {   // decelerating double turn
    if (!g_embSpinStart) return 0;
    double p = (GetTickCount64() - g_embSpinStart) / 1600.0;
    if (p >= 1) { g_embSpinStart = 0; return 0; }
    return (REAL)(720.0 * (1 - pow(1 - p, 3)));
}
static void DrawEmblem(Graphics& g, REAL x, REAL y, REAL sz) {
    if (EmbLayer(3) && EmbLayer(4)) { DrawEmblemSpin(g, x, y, sz, EmblemAngle()); return; }
    if (Bitmap* e = Emblem()) {
        InterpolationMode im = g.GetInterpolationMode();
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(e, RectF(x, y, sz, sz));
        g.SetInterpolationMode(im);
    }
}
static bool NavCan(int d);
static void PaintTitle(Graphics& g, int W) {
    SolidBrush bg(C(COL_TITLE));
    g.FillRectangle(&bg, 0, 0, W, TB());
    // sidebar toggle (hamburger)
    int tw = S(44);
    AddHit(0, 0, tw, TB(), H_TOGGLE);
    if (Hov(H_TOGGLE)) { SolidBrush hb(C(Shade(COL_TITLE, 30))); g.FillRectangle(&hb, 0, 0, tw, TB()); }
    {
        Pen p(C(Hov(H_TOGGLE) ? 0xffffff : COL_TEXT), (REAL)std::max(1, S(2)));
        REAL cx = tw / 2.0f, cy = TB() / 2.0f, hw = (REAL)S(8);
        for (int k = -1; k <= 1; k++) g.DrawLine(&p, cx - hw, cy + k * S(5), cx + hw, cy + k * S(5));
    }
    if (g_navBtns) {   // back / forward
        for (int k = 0; k < 2; k++) {
            HitType ht = k ? H_NAVFWD : H_NAVBACK;
            bool en = NavCan(k ? 1 : -1);
            int bx0 = tw + k * S(36);
            if (en) AddHit(bx0, 0, bx0 + S(36), TB(), ht);
            if (en && Hov(ht)) { SolidBrush hb(C(Shade(COL_TITLE, 30))); g.FillRectangle(&hb, bx0, 0, S(36), TB()); }
            Pen p(C(!en ? 0x4f5257 : Hov(ht) ? 0xffffff : COL_TEXT), (REAL)std::max(1.0, S(2) * 1.0));
            p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
            REAL cx = bx0 + S(18), cy = TB() / 2.0f, d = (REAL)S(5);
            if (!k) { g.DrawLine(&p, cx + d / 2, cy - d, cx - d / 2, cy); g.DrawLine(&p, cx - d / 2, cy, cx + d / 2, cy + d); }
            else { g.DrawLine(&p, cx - d / 2, cy - d, cx + d / 2, cy); g.DrawLine(&p, cx + d / 2, cy, cx - d / 2, cy + d); }
        }
        tw += S(72);
    }
    // brand: "DIESEL" in the accent color, "LAUNCHER" in white, then the game count
    RectF mb; StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.MeasureString(L"DIESEL", -1, fTitle, PointF(0, 0), &nsf, &mb);
    REAL bx = (REAL)(tw + S(8));
    { REAL es = (REAL)(TB() - S(14)); DrawEmblem(g, bx, (TB() - es) / 2, es); bx += es + S(8); }
    RectF lb;
    if (!g_titleText.empty()) {   // own text from Settings > Look
        g.MeasureString(g_titleText.c_str(), -1, fTitle, PointF(0, 0), &nsf, &mb);
        DrawText(g, g_titleText, fTitle, C(COL_ACCENT), RectF(bx, 0, mb.Width + S(4), (REAL)TB()));
    } else {
        DrawText(g, L"DIESEL", fTitle, C(COL_ACCENT), RectF(bx, 0, mb.Width + S(4), (REAL)TB()));
        g.MeasureString(L"LAUNCHER", -1, fTitle, PointF(0, 0), &nsf, &lb);
        DrawText(g, L"LAUNCHER", fTitle, C(0xffffff), RectF(bx + mb.Width + S(1), 0, lb.Width + S(4), (REAL)TB()));
    }
    int cntLive = 0; for (auto& x : g_games) if (!x.removed && !x.hidden) cntLive++;
    if (g_titleCount) DrawText(g, std::to_wstring(cntLive) + L" games", fInfo, C(COL_DIM), RectF(bx + mb.Width + lb.Width + S(16), 0, (REAL)S(200), (REAL)TB()));

    int bw = S(46);
    if (g_bellOn) {   // messages (bell)
        int x = W - bw * 5;
        AddHit(x, 0, x + bw, TB(), H_NOTIF);
        if (Hov(H_NOTIF)) { SolidBrush hb(C(Shade(COL_TITLE, 30))); g.FillRectangle(&hb, x, 0, bw, TB()); }
        REAL cx = x + bw / 2.0f, cy = TB() / 2.0f;
        Pen p(C(Hov(H_NOTIF) ? 0xffffff : COL_TEXT), (REAL)std::max(1.0, S(1.6) * 1.0)); p.SetLineJoin(LineJoinRound);
        GraphicsPath bell;
        bell.AddLine(cx - S(6), cy + S(4), cx - S(5), cy - S(1));
        bell.AddArc(cx - S(5), cy - S(7), (REAL)S(10), (REAL)S(10), 180, 180);
        bell.AddLine(cx + S(5), cy - S(1), cx + S(6), cy + S(4));
        bell.CloseFigure();
        g.DrawPath(&p, &bell);
        SolidBrush cl(C(Hov(H_NOTIF) ? 0xffffff : COL_TEXT)); g.FillEllipse(&cl, cx - S(1.5), cy + S(5), (REAL)S(3), (REAL)S(3));
        if (g_notesUnseen > 0) {
            RectF bd(cx + S(3), cy - S(11), (REAL)S(14), (REAL)S(14));
            SolidBrush bb(C(COL_ACCENT)); g.FillEllipse(&bb, bd);
            DrawText(g, g_notesUnseen > 9 ? L"9+" : std::to_wstring(g_notesUnseen), fLabel, C(0xffffff), bd, StringAlignmentCenter);
        }
    }
    {   // Big Picture (TV) button
        int x = W - bw * (g_bellOn ? 6 : 5);
        AddHit(x, 0, x + bw, TB(), H_BIGPIC);
        if (Hov(H_BIGPIC)) { SolidBrush hb(C(Shade(COL_TITLE, 30))); g.FillRectangle(&hb, x, 0, bw, TB()); }
        REAL cx = x + bw / 2.0f, cy = TB() / 2.0f;
        Pen p(C(Hov(H_BIGPIC) ? 0xffffff : COL_TEXT), (REAL)std::max(1.0, S(1.6) * 1.0)); p.SetLineJoin(LineJoinRound);
        GraphicsPath tv; RoundPath(tv, RectF(cx - S(8), cy - S(6), (REAL)S(16), (REAL)S(11)), (REAL)S(2)); g.DrawPath(&p, &tv);
        g.DrawLine(&p, cx - S(4), cy + S(8), cx + S(4), cy + S(8));
    }
    {   // settings (gear) button
        int x = W - bw * 4;
        AddHit(x, 0, x + bw, TB(), H_SETTINGS);
        if (Hov(H_SETTINGS)) { SolidBrush hb(C(Shade(COL_TITLE, 30))); g.FillRectangle(&hb, x, 0, bw, TB()); }
        REAL cx = x + bw / 2.0f, cy = TB() / 2.0f;
        Pen p(C(Hov(H_SETTINGS) ? 0xffffff : COL_TEXT), (REAL)std::max(1, S(2)));
        for (int k = 0; k < 8; k++) {
            double a = k * 3.14159265 / 4;
            g.DrawLine(&p, cx + (REAL)(cos(a) * S(5)), cy + (REAL)(sin(a) * S(5)), cx + (REAL)(cos(a) * S(8)), cy + (REAL)(sin(a) * S(8)));
        }
        g.DrawEllipse(&p, cx - S(5), cy - S(5), (REAL)S(10), (REAL)S(10));
    }
    if (!g_toast.empty() && GetTickCount64() < g_toastUntil) {
        RectF m; StringFormat nf; nf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.MeasureString(g_toast.c_str(), -1, fInfo, PointF(0, 0), &nf, &m);
        REAL ub = g_toastUndo ? (REAL)S(70) : 0, tw2 = m.Width + S(28) + ub, tx = (W - tw2) / 2;
        { ULONGLONG d = GetTickCount64() - g_toastT; double dur = 200 * AnimKf(AN_MSG); if (dur > 0 && d < dur) { float q = (float)(d / dur); q = 1 - (1 - q) * (1 - q); tx += (1 - q) * S(14); } }
        SolidBrush tb(C(COL_ACCENT, 60));
        FillRound(g, &tb, RectF(tx, (REAL)S(6), tw2, (REAL)(TB() - S(12))), (REAL)(TB() - S(12)) / 2);
        DrawText(g, g_toast, fInfo, C(0xffffff), RectF(tx, 0, tw2 - ub, (REAL)TB()), StringAlignmentCenter);
        if (g_toastUndo) {   // undo button inside the message
            RectF u(tx + tw2 - ub - S(4), (REAL)S(9), ub, (REAL)(TB() - S(18)));
            SolidBrush ubb(C(COL_ACCENT, Hov(H_UNDO) ? 255 : 200)); FillRound(g, &ubb, u, u.Height / 2);
            DrawText(g, L"UNDO", fLabel, C(0xffffff), u, StringAlignmentCenter);
            AddHit((int)u.X, (int)u.Y, (int)(u.X + u.Width), (int)(u.Y + u.Height), H_UNDO);
        }
    }
    HitType ts[3] = {H_MIN, H_MAX, H_CLOSE};
    for (int k = 0; k < 3; k++) {
        int x = W - bw * (3 - k);
        AddHit(x, 0, x + bw, TB(), ts[k]);
        if (Hov(ts[k])) { SolidBrush hb(ts[k] == H_CLOSE ? C(0xe81123) : C(Shade(COL_TITLE, 30))); g.FillRectangle(&hb, x, 0, bw, TB()); }
        Pen p(C(0xdcdedf), (REAL)std::max(1, S(1)));
        REAL cx = x + bw / 2.0f, cy = TB() / 2.0f, s = (REAL)S(5);
        if (ts[k] == H_MIN) g.DrawLine(&p, cx - s, cy, cx + s, cy);
        else if (ts[k] == H_MAX) {
            if (IsZoomed(g_hwnd)) { g.DrawRectangle(&p, cx - s, cy - s + S(2), s * 2 - S(2), s * 2 - S(2)); g.DrawLine(&p, cx - s + S(2), cy - s, cx + s, cy - s); g.DrawLine(&p, cx + s, cy - s, cx + s, cy + s - S(2)); }
            else g.DrawRectangle(&p, cx - s, cy - s, s * 2, s * 2);
        } else { g.DrawLine(&p, cx - s, cy - s, cx + s, cy + s); g.DrawLine(&p, cx - s, cy + s, cx + s, cy - s); }
    }
}

static void PaintSidebar(Graphics& g, int H) {
    int top = TB(), w = SW();
    SolidBrush bg(C(COL_SIDE));
    g.FillRectangle(&bg, 0, top, w, H - top);
    Pen sep(C(0xffffff, 12), 1);
    g.DrawLine(&sep, w - 1, top, w - 1, H);

    int y0 = top + S(8), listH = H - y0;
    int rh = (int)((g_sideCovers ? S(32) : S(28)) * (g_sideRowMode == 0 ? 0.82 : g_sideRowMode == 2 ? 1.25 : 1.0)), hh = S(32);
    int total = 0;
    for (auto& r : g_sideRows) total += r.header ? hh : rh;
    g_sideMax = std::max(0, total - listH);
    g_sideScroll = std::max(0, std::min(g_sideScroll, g_sideMax));
    g_sidePos = std::max(0.0, std::min(g_sidePos, (double)g_sideMax));
    g.SetClip(Rect(0, y0, w, listH));
    int y = y0 - (int)g_sidePos;
    for (int k = 0; k < (int)g_sideRows.size(); k++) {
        SideRow& r = g_sideRows[k];
        int h = r.header ? hh : rh;
        if (y + h < y0) { y += h; continue; }
        if (y > H) break;
        if (r.header) {
            AddHit(0, std::max(y, y0), w, y + h, H_SIDE_HDR, k);
            bool open = !GroupClosed(r.group);
            SolidBrush ar(C(Hov(H_SIDE_HDR, k) ? COL_TEXT : COL_DIM));
            REAL ax = (REAL)S(16), ay = y + h / 2.0f;
            if (open) { PointF t[3] = {PointF(ax - S(4), ay - S(2)), PointF(ax + S(4), ay - S(2)), PointF(ax, ay + S(3))}; g.FillPolygon(&ar, t, 3); }
            else { PointF t[3] = {PointF(ax - S(2), ay - S(4)), PointF(ax - S(2), ay + S(4)), PointF(ax + S(3), ay)}; g.FillPolygon(&ar, t, 3); }
            wchar_t cnt[16]; wsprintfW(cnt, L"  (%d)", r.count);
            wstring label = r.group.rfind(L"c:", 0) == 0 ? Lower(r.label) : r.label;
            if (r.group.rfind(L"c:", 0) == 0) CharUpperBuffW(&label[0], (DWORD)label.size());
            DrawText(g, label + cnt, fLabel, C(Hov(H_SIDE_HDR, k) ? COL_TEXT : COL_DIM),
                     RectF((REAL)S(28), (REAL)y, (REAL)(w - S(40)), (REAL)h));
        } else {
            int gi = r.gi;
            AddHit(0, std::max(y, y0), w, y + h, H_SIDE, gi, k);
            bool sel = gi == g_sel && g_detail, hov = g_hovT == H_SIDE && g_hovI == gi && g_hovSlot == k;
            RectF pill((REAL)S(8), (REAL)(y + S(2)), (REAL)(w - S(16)), (REAL)(h - S(4)));
            if (sel) {
                SolidBrush sb(C(COL_ACCENT, 48)); FillRound(g, &sb, pill, (REAL)S(5));
                SolidBrush bar(C(COL_ACCENT)); FillRound(g, &bar, RectF(pill.X, pill.Y + S(5), (REAL)S(3), pill.Height - S(10)), (REAL)S(1.5));
            } else if (hov) { SolidBrush sb(C(0xffffff, 16)); FillRound(g, &sb, pill, (REAL)S(5)); }
            int tx = S(28);
            if (g_sideCovers) {
                RectF th((REAL)S(26), (REAL)(y + S(4)), (REAL)S(16), (REAL)S(24));
                if (Bitmap* b = Thumb(gi)) g.DrawImage(b, th); else { SolidBrush ph(C(COL_PH)); g.FillRectangle(&ph, th); }
                tx = S(52);
            }
            Game& gm = g_games[gi];
            DWORD col = sel || hov ? 0xffffff : COL_TEXT;
            if (gm.running) col = 0x8ed629;
            REAL rightW = 0;
            if (gm.steam && !gm.running && (gm.dl || !gm.installed)) {
                if (DlBusy(gm)) {   // percentage + thin progress line
                    wstring pc = DlPct(gm); if (pc.empty()) pc = gm.dl == 4 ? L"CHECK" : L"...";
                    DrawText(g, pc, fLabel, C(gm.dl == 2 || gm.dl == 3 ? COL_DIM : 0x66c0f4), RectF((REAL)(w - S(60)), (REAL)y, (REAL)S(44), (REAL)h), StringAlignmentFar);
                    rightW = (REAL)S(50);
                    RectF tr((REAL)tx, (REAL)(y + h - S(6)), (REAL)(w - tx - S(18)), (REAL)S(2));
                    SolidBrush tb(C(0xffffff, 30)); g.FillRectangle(&tb, tr);
                    if (gm.dlPct > 0) { SolidBrush fb(C(gm.dl == 2 || gm.dl == 3 ? 0x9aa0a6 : 0x1a9fff)); g.FillRectangle(&fb, RectF(tr.X, tr.Y, tr.Width * std::min(1.0f, gm.dlPct), tr.Height)); }
                } else {   // not installed (grey arrow) or update pending (blue arrow)
                    DWORD ac = gm.dl == 3 ? 0x66c0f4 : (sel || hov ? 0xffffff : COL_DIM);
                    DrawDlArrow(g, (REAL)(w - S(26)), (REAL)(y + h / 2), (REAL)S(5), C(ac), (REAL)std::max(1.0, S(1.5) * 1.0));
                    rightW = (REAL)S(24);
                }
            }
            DrawText(g, gm.name, fItem, C(col), RectF((REAL)tx, (REAL)y, (REAL)(w - tx - S(12)) - rightW, (REAL)h));

        }
        y += h;
    }
    if (g_sideRows.empty())
        DrawText(g, g_filter.empty() ? L"No games yet" : L"No matches", fInfo, C(COL_DIM),
                 RectF((REAL)S(20), (REAL)y0, (REAL)(w - S(40)), (REAL)S(30)));
    if (g_sideMax > 0) {
        REAL th = std::max((REAL)S(30), (REAL)listH * listH / (listH + g_sideMax));
        REAL ty = y0 + (listH - th) * (REAL)g_sidePos / g_sideMax;
        SolidBrush sb(C(0xffffff, 35));
        FillRound(g, &sb, RectF((REAL)(w - S(6)), ty, (REAL)S(4), th), (REAL)S(2));
    }
    g.ResetClip();
}

// The sidebar rarely changes while the grid scrolls or animates: keep it as a picture and redraw it only when something in it changed.
static Bitmap* g_sbCache = nullptr; static unsigned long long g_sbKey = 0; static vector<Hit> g_sbHits; static int g_sbTop = 0;
static bool RawBlit(Graphics& g, Bitmap* b, int x, int y);
static unsigned long long SideKey(int H) {
    unsigned long long h = 1469598103934665603ull;
    auto mix = [&](unsigned long long v) { h ^= v; h *= 1099511628211ull; };
    mix(SW()); mix(H); mix(TB()); mix((long long)g_sidePos); mix(g_sel); mix(g_detail); mix(g_sideRows.size());
    mix(COL_SIDE); mix(COL_ACCENT); mix(COL_TEXT); mix(COL_DIM); mix((uintptr_t)fItem); mix((uintptr_t)fLabel); mix(g_sideCovers); mix(g_sideRowMode); mix(g_filter.empty());
    if (g_hovT == H_SIDE || g_hovT == H_SIDE_HDR) { mix(g_hovT); mix(g_hovI); mix(g_hovSlot); }
    int rh = (int)((g_sideCovers ? S(32) : S(28)) * (g_sideRowMode == 0 ? 0.82 : g_sideRowMode == 2 ? 1.25 : 1.0)), hh = S(32);
    int y = TB() + S(8) - (int)g_sidePos;
    for (auto& r : g_sideRows) {
        mix(r.header); mix(r.gi); mix(r.count); mix(r.label.size()); mix(r.group.size());
        if (!r.header && r.gi >= 0 && r.gi < (int)g_games.size()) {
            const Game& gm = g_games[r.gi];
            mix(gm.running); mix(gm.dl); mix((long long)(gm.dlPct * 1000)); mix(gm.installed); mix(gm.name.size()); mix(gm.steam);
            int rowH = rh;
            if (g_sideCovers && y + rowH >= TB() && y <= H) mix((uintptr_t)gm.thumb);
        }
        y += r.header ? hh : rh;
    }
    return h;
}
static void PaintSidebarCached(Graphics& g, int H) {
    int w = SW();
    if (g_mini || w <= 0 || H <= TB()) { PaintSidebar(g, H); return; }
    unsigned long long k = SideKey(H);
    if (!g_sbCache || k != g_sbKey || (int)g_sbCache->GetWidth() != w || (int)g_sbCache->GetHeight() != H - TB()) {
        if (!g_sbCache || (int)g_sbCache->GetWidth() != w || (int)g_sbCache->GetHeight() != H - TB()) { delete g_sbCache; g_sbCache = new Bitmap(w, H - TB(), PixelFormat32bppPARGB); }
        Graphics cg(g_sbCache);
        cg.SetSmoothingMode(SmoothingModeAntiAlias); cg.SetInterpolationMode(InterpolationModeBilinear);
        cg.SetTextRenderingHint(TextRenderingHintClearTypeGridFit); cg.SetCompositingQuality(CompositingQualityHighSpeed);
        cg.Clear(C(COL_SIDE));
        cg.TranslateTransform(0, (REAL)-TB());
        size_t before = g_hits.size();
        PaintSidebar(cg, H);
        g_sbHits.assign(g_hits.begin() + before, g_hits.end());
        g_sbKey = SideKey(H);   // Thumb() calls inside may have changed nothing; read again so the next frame matches
        g_sbTop = TB();
    } else g_hits.insert(g_hits.end(), g_sbHits.begin(), g_sbHits.end());
    g.ResetClip();
    if (!RawBlit(g, g_sbCache, 0, TB())) g.DrawImage(g_sbCache, 0, TB());
}

// ---- tiles: rounded cover with shadow, hover lift, fade-in, running badge
// ---- direct pixel path into the main back buffer (GDI+ DrawImage is slow even at 1:1)
static uint32_t* g_bbBits = nullptr; static int g_bbBW = 0, g_bbBH = 0;
static Graphics* g_rawG = nullptr;   // the Graphics of the main window paint; raw copies only go there
static bool RawClip(Graphics& g, Rect& out) {   // the clip as one rectangle, or false if it isn't one
    Matrix m; g.GetTransform(&m); if (!m.IsIdentity()) return false;
    Region rg; g.GetClip(&rg);
    if (rg.IsInfinite(&g)) { out = Rect(0, 0, g_bbBW, g_bbBH); return true; }
    Matrix id; if (rg.GetRegionScansCount(&id) > 1) return false;
    g.GetClipBounds(&out); return true;
}
static bool RawBlit(Graphics& g, Bitmap* b, int x, int y) {   // premultiplied source over the back buffer
    if (!g_bbBits || &g != g_rawG || !b) return false;
    Rect cb; if (!RawClip(g, cb)) return false;
    int w = (int)b->GetWidth(), h = (int)b->GetHeight();
    int x0 = std::max({x, cb.X, 0}), y0 = std::max({y, cb.Y, 0});
    int x1 = std::min({x + w, cb.X + cb.Width, g_bbBW}), y1 = std::min({y + h, cb.Y + cb.Height, g_bbBH});
    if (x1 <= x0 || y1 <= y0) return true;
    BitmapData bd; Rect lr(x0 - x, y0 - y, x1 - x0, y1 - y0);
    if (b->LockBits(&lr, ImageLockModeRead, PixelFormat32bppPARGB, &bd) != Ok) return false;
    g.Flush(FlushIntentionSync);
    int n = x1 - x0;
    for (int r = 0; r < y1 - y0; r++) {
        const uint32_t* sp = (const uint32_t*)((const BYTE*)bd.Scan0 + (size_t)r * bd.Stride);
        uint32_t* dp = g_bbBits + (size_t)(y0 + r) * g_bbBW + x0;
        for (int i = 0; i < n; i++) {
            uint32_t p = sp[i], a = p >> 24;
            if (a == 255) dp[i] = p;
            else if (a) {
                uint32_t q = dp[i], ia = 255 - a;
                uint32_t rb = (q & 0x00ff00ffu) * ia, ag = ((q >> 8) & 0x00ff00ffu) * ia;
                rb = ((rb + 0x00800080u + ((rb >> 8) & 0x00ff00ffu)) >> 8) & 0x00ff00ffu;
                ag = (ag + 0x00800080u + ((ag >> 8) & 0x00ff00ffu)) & 0xff00ff00u;
                dp[i] = p + rb + ag;
            }
        }
    }
    b->UnlockBits(&bd);
    return true;
}
static void FastBlit(Graphics& g, Bitmap* b, int x, int y) {   // same-size copy without resampling
    InterpolationMode im = g.GetInterpolationMode(); PixelOffsetMode pm = g.GetPixelOffsetMode();
    g.SetInterpolationMode(InterpolationModeNearestNeighbor); g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(b, Rect(x, y, (INT)b->GetWidth(), (INT)b->GetHeight()));
    g.SetInterpolationMode(im); g.SetPixelOffsetMode(pm);
}
static void OpaqueBlit(Graphics& g, Bitmap* b, int x, int y) {   // for backgrounds we know are opaque: plain copy, no blending
    CompositingMode cm = g.GetCompositingMode(); g.SetCompositingMode(CompositingModeSourceCopy);
    FastBlit(g, b, x, y); g.SetCompositingMode(cm);
}
static void DrawCover(Graphics& g, Bitmap* b, RectF r, REAL) {
    if (fabsf(r.Width - b->GetWidth()) < 0.5f && fabsf(r.Height - b->GetHeight()) < 0.5f) {   // same size: straight copy (rounded to whole pixels)
        int x = (int)roundf(r.X), y = (int)roundf(r.Y);
        if (!RawBlit(g, b, x, y)) FastBlit(g, b, x, y);
    } else g.DrawImage(b, r);
}
// Home rows show covers at other sizes (S / L): scale each once and keep it, instead of resampling every frame
struct ScaledCov { Bitmap* src = nullptr; Bitmap* bmp = nullptr; ULONGLONG use = 0; LONG gen = 0; };
static std::unordered_map<long long, ScaledCov> g_scaled;
static int g_scaledBudget = 0;   // new scaled covers allowed in this paint (the rest follow in the next frames)
static Bitmap* ScaledCover(int gi, Bitmap* src, int w, int h) {
    if (w <= 0 || h <= 0 || ((int)src->GetWidth() == w && (int)src->GetHeight() == h)) return src;
    long long key = ((long long)gi << 32) | ((long long)(w & 0xffff) << 16) | (h & 0xffff);
    ScaledCov& sc = g_scaled[key];
    sc.use = GetTickCount64();
    if (sc.bmp && sc.src == src && sc.gen == g_gen) return sc.bmp;
    if (g_scaledBudget <= 0) { g_fading = true; Animate(); return sc.bmp && sc.gen == g_gen ? sc.bmp : src; }   // keep the old one meanwhile
    g_scaledBudget--;
    delete sc.bmp;
    sc.bmp = new Bitmap(w, h, PixelFormat32bppPARGB);
    { Graphics sg(sc.bmp); sg.SetInterpolationMode(InterpolationModeHighQualityBilinear); sg.SetPixelOffsetMode(PixelOffsetModeHalf); sg.DrawImage(src, Rect(0, 0, w, h)); }
    sc.src = src; sc.gen = g_gen;
    if (g_scaled.size() > 260) {   // forget the least recently shown
        vector<std::pair<ULONGLONG, long long>> v; for (auto& e : g_scaled) v.push_back({e.second.use, e.first});
        std::sort(v.begin(), v.end());
        for (size_t i = 0; i < v.size() - 200; i++) { delete g_scaled[v[i].second].bmp; g_scaled.erase(v[i].second); }
        return g_scaled[key].bmp;
    }
    return sc.bmp;
}
struct HoverLabel { int gi = -1; RectF r; float v = 0; };
static HoverLabel g_label;   // name box under the lifted cover, drawn last so nothing covers it
static void Toast(const wstring& t, int ms);
static bool DarkConfirm(const wstring& text, const wstring& yes, const wchar_t* key = nullptr);
static void OskOpen(HWND target);
static void OskClose();
static bool FindFocusRect(RECT& out);
static void DrawFocusRing(Graphics& g, RECT r);
static HWND g_ibWnd = nullptr;
static void BulkMenu(POINT p);
static void CardMenu(int k, POINT p);
struct OskState { HWND h = nullptr, target = nullptr; int r = 0, c = 0; bool shift = false; int hovR = -1, hovC = -1; };
static OskState g_osk;
static std::unordered_set<int> g_selSet;   // selected games (indices into g_games)
static int g_selAnchor = -1;
static wstring g_pendingCol;               // "new collection" flow: click games to add them
static void SelectClick(int gi, bool range);
static void ClearSelection();
static void SelectAll();
static void OpenCard(int k);
static void BulkAction(int id);
// cover badges: download / update progress, or a "not installed" mark (instead of darkening the cover)
static void DrawStateBadge(Graphics& g, const Game& gm, RectF r, float v) {
    if (!gm.steam || gm.running || !g_badges) return;
    if (DlBusy(gm)) {   // band along the bottom with a progress bar
        REAL bh = std::max((REAL)S(26), std::min((REAL)S(38), r.Height * 0.24f));
        RectF band(r.X, r.Y + r.Height - bh, r.Width, bh);
        LinearGradientBrush lg(PointF(0, band.Y - 1), PointF(0, band.Y + band.Height + 1), C(0x000000, 70), C(0x000000, 225)); lg.SetWrapMode(WrapModeTileFlipXY);
        g.FillRectangle(&lg, band);
        REAL m = (REAL)S(8);
        wstring t = DlWord(gm), pc = DlPct(gm);
        if (!pc.empty()) t += L"  " + pc;
        DrawText(g, t, fLabel, C(0xffffff), RectF(band.X + m, band.Y + S(2), band.Width - 2 * m, bh - S(12)));
        RectF tr(band.X + m, band.Y + band.Height - S(9), band.Width - 2 * m, (REAL)S(4));
        SolidBrush tb(C(0xffffff, 50)); g.FillRectangle(&tb, tr);
        if (gm.dlPct > 0) {
            SolidBrush fb(C(gm.dl == 2 || gm.dl == 3 ? 0x9aa0a6 : 0x1a9fff));
            g.FillRectangle(&fb, RectF(tr.X, tr.Y, tr.Width * std::min(1.0f, gm.dlPct), tr.Height));
        }
        return;
    }
    if (gm.dl == 3) {   // installed, update waiting in Steam
        RectF bd(r.X + S(8), r.Y + S(8), (REAL)S(84), (REAL)S(22));
        SolidBrush bb(C(0x1a9fff, 235)); FillRound(g, &bb, bd, (REAL)S(11));
        DrawDlArrow(g, bd.X + S(14), bd.Y + bd.Height / 2, (REAL)S(5), C(0xffffff), (REAL)std::max(1, S(1.6)));
        DrawText(g, L"UPDATE", fLabel, C(0xffffff), RectF(bd.X + S(24), bd.Y, bd.Width - S(28), bd.Height), StringAlignmentCenter);
        return;
    }
    if (!gm.installed) {   // round download mark in the corner
        REAL d = std::max((REAL)S(22), std::min((REAL)S(30), r.Width * 0.17f));
        RectF c(r.X + r.Width - d - S(7), r.Y + r.Height - d - S(7), d, d);
        SolidBrush cb(C(0x000000, (BYTE)(185 - 40 * v))); g.FillEllipse(&cb, c);
        Pen ring(C(0xffffff, 80), 1); g.DrawEllipse(&ring, c);
        DrawDlArrow(g, c.X + d / 2, c.Y + d / 2, d * 0.26f, C(0xffffff, 235), (REAL)std::max(1.0, S(1.8) * 1.0));
    }
}
static wstring FmtSize(unsigned long long b);
// completion status badge (top-right of a cover)
static void DrawStatusBadge(Graphics& g, const Game& gm, RectF r) {
    if (!g_statusBadges) return;
    if (gm.status <= 0 || gm.status > 4 || r.Width < S(60)) return;
    REAL d = std::max((REAL)S(20), std::min((REAL)S(26), r.Width * 0.15f));
    RectF c(r.X + r.Width - d - S(7), r.Y + S(7), d, d);
    SolidBrush cb(C(STATUS_COL[gm.status], 235)); g.FillEllipse(&cb, c);
    Pen ring(C(0x000000, 90), 1); g.DrawEllipse(&ring, c);
    REAL cx = c.X + d / 2, cy = c.Y + d / 2, k = d * 0.22f;
    Pen p(C(0xffffff), std::max(1.5f, d / 11)); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
    SolidBrush w(C(0xffffff));
    switch (gm.status) {
    case 1: { PointF t[3] = {PointF(cx - k * 0.7f, cy - k), PointF(cx + k, cy), PointF(cx - k * 0.7f, cy + k)}; g.FillPolygon(&w, t, 3); break; }
    case 2: { PointF t[3] = {PointF(cx - k, cy), PointF(cx - k * 0.25f, cy + k * 0.75f), PointF(cx + k, cy - k * 0.7f)}; g.DrawLines(&p, t, 3); break; }
    case 3: { g.DrawEllipse(&p, cx - k * 1.1f, cy - k * 1.1f, k * 2.2f, k * 2.2f); g.DrawLine(&p, cx, cy, cx, cy - k * 0.7f); g.DrawLine(&p, cx, cy, cx + k * 0.6f, cy); break; }
    case 4: { g.DrawLine(&p, cx - k * 0.8f, cy - k * 0.8f, cx + k * 0.8f, cy + k * 0.8f); g.DrawLine(&p, cx - k * 0.8f, cy + k * 0.8f, cx + k * 0.8f, cy - k * 0.8f); break; }
    }
}
static void DrawTile(Graphics& g, int gi, RectF rc, float v) {
    Game& gm = g_games[gi];
    RectF r = rc;
    float lift = g_hoverLift ? v : 0;
    r.Inflate(lift * S(5), lift * S(7.5)); r.Y -= lift * S(5);
    {   // soft shadow, deeper when lifted
        SolidBrush sh(C(0x000000, (BYTE)(45 + 70 * v)));
        RectF s = r; s.Offset(0, S(3) + v * S(8)); s.Inflate(v * S(2), v * S(2));
        g.FillRectangle(&sh, s);
    }
    Bitmap* b = Cover(gi);
    if (b && v <= 0.001f) b = ScaledCover(gi, b, (int)roundf(r.Width), (int)roundf(r.Height));
    if (b) DrawCover(g, b, r, 0);
    else { SolidBrush ph(C(COL_PH)); g.FillRectangle(&ph, r); }
    if (b && gm.loadTick) {   // fade in freshly loaded covers
        ULONGLONG age = GetTickCount64() - gm.loadTick;
        if (age < 260) { SolidBrush ov(C(COL_PH, (BYTE)(255 * (1 - age / 260.0)))); g.FillRectangle(&ov, r); g_fading = true; }
    }
    DrawStateBadge(g, gm, r, v);
    DrawStatusBadge(g, gm, r);
    if (g_sizeOnCovers && gm.installed && gm.size && r.Width > S(70)) {   // size pill, bottom right
        wstring t = FmtSize(gm.size);
        RectF m; StringFormat nf; nf.SetFormatFlags(StringFormatFlagsNoWrap); g.MeasureString(t.c_str(), -1, fLabel, PointF(0, 0), &nf, &m);
        RectF pr(r.X + r.Width - m.Width - S(14), r.Y + r.Height - S(26), m.Width + S(10), (REAL)S(20));
        SolidBrush pb(C(0x000000, 175)); FillRound(g, &pb, pr, (REAL)S(10));
        DrawText(g, t, fLabel, C(0xffffff, 235), pr, StringAlignmentCenter);
    }
    if (v > 0.01f) {
        Pen glow(C(COL_ACCENT, (BYTE)(200 * v)), (REAL)S(2));
        g.DrawRectangle(&glow, r);
        if (v > g_label.v) g_label = {gi, r, v};
    }
    if (g_selSet.count(gi)) {   // selected: accent frame + check mark
        Pen sp(C(COL_ACCENT), (REAL)S(3));
        g.DrawRectangle(&sp, RectF(r.X + S(1.5), r.Y + S(1.5), r.Width - S(3), r.Height - S(3)));
        RectF ck(r.X + r.Width - S(30), r.Y + S(8), (REAL)S(22), (REAL)S(22));
        SolidBrush cb(C(COL_ACCENT)); g.FillEllipse(&cb, ck);
        Pen cp(C(0xffffff), (REAL)S(2.2));
        g.DrawLine(&cp, ck.X + S(6), ck.Y + S(11.5), ck.X + S(9.5), ck.Y + S(15));
        g.DrawLine(&cp, ck.X + S(9.5), ck.Y + S(15), ck.X + S(16), ck.Y + S(7.5));
    }
    if (gm.running) {
        RectF bd(r.X + S(8), r.Y + S(8), (REAL)S(74), (REAL)S(20));
        SolidBrush bb(C(0x5c9e1e, 235));
        FillRound(g, &bb, bd, (REAL)S(10));
        DrawText(g, L"PLAYING", fLabel, C(0xffffff), bd, StringAlignmentCenter);
    }
}
static wstring FmtPlay(long long sec);
static void DrawHoverLabel(Graphics& g, int, int) {
    if (g_label.gi < 0) return;
    Game& gm = g_games[g_label.gi];
    float v = g_label.v;
    RectF r = g_label.r;
    wstring name = (gm.fav ? L"★ " : L"") + gm.name;
    wstring sub = gm.running ? L"Playing now" : !gm.installed ? L"Not installed" : gm.playSec >= 60 ? FmtPlay(gm.playSec) + L" played" : L"";
    // readable text on any accent colour
    int ar = (COL_ACCENT >> 16) & 255, ag = (COL_ACCENT >> 8) & 255, ab = COL_ACCENT & 255;
    bool light = (ar * 299 + ag * 587 + ab * 114) / 1000 > 150;
    DWORD txt = light ? 0x101214 : 0xffffff;
    REAL w = r.Width;
    StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetTrimming(StringTrimmingEllipsisCharacter);
    RectF need;
    g.MeasureString(name.c_str(), -1, fItem, RectF(0, 0, w - S(16), (REAL)S(60)), &sf, &need);
    REAL th = std::min(need.Height, (REAL)S(40));
    REAL h = th + S(14) + (sub.empty() ? 0 : S(17));
    REAL x = r.X;
    REAL y = r.Y + r.Height + S(9) + (1 - v) * S(6);
    BYTE a = (BYTE)(255 * v);
    SolidBrush sh(C(0x000000, (BYTE)(80 * v)));
    g.FillRectangle(&sh, RectF(x, y + S(3), w, h));
    SolidBrush bg(C(COL_ACCENT, (BYTE)(250 * v)));
    PointF tri[3] = {PointF(x + w / 2 - S(7), y + 1), PointF(x + w / 2 + S(7), y + 1), PointF(x + w / 2, y - S(6))};
    g.FillPolygon(&bg, tri, 3);
    g.FillRectangle(&bg, RectF(x, y, w, h));
    SolidBrush tb(C(txt, a));
    g.DrawString(name.c_str(), -1, fItem, RectF(x + S(8), y + S(7), w - S(16), th + S(2)), &sf, &tb);
    if (!sub.empty()) DrawText(g, sub, fInfo, C(txt, (BYTE)(200 * v)), RectF(x, y + S(7) + th, w, (REAL)S(17)), StringAlignmentCenter);
    g_label = HoverLabel();
}

static wstring ViewTitle() {
    if (!g_filter.empty()) return L"SEARCH RESULTS";
    if (g_viewMode == V_FAV) return L"FAVORITES";
    if (g_viewMode == V_HIDDEN) return L"HIDDEN GAMES";
    if (g_viewMode == V_COLLECTIONS) return L"COLLECTIONS";
    if (g_viewMode == V_INSTALLED) return L"INSTALLED";
    if (g_viewMode == V_NOTINST) return L"NOT INSTALLED";
    if (g_viewMode == V_PROBLEMS) return L"PROBLEMS";
    if (g_viewMode == V_ACH) return L"ACHIEVEMENTS";
    if (g_viewMode == V_HOME) return L"HOME";
    if (g_viewMode == V_COL) { wstring t = g_viewCol; CharUpperBuffW(&t[0], (DWORD)t.size()); return t; }
    return L"ALL GAMES";
}
static const wchar_t* SortName() { return g_sort == 1 ? L"Last played" : g_sort == 2 ? L"Play time" : g_sort == 3 ? L"Size" : g_sort == 4 ? L"Date added" : L"Name"; }

// dropdown-style text button: "LABEL ▾"
static int PaintDrop(Graphics& g, int x, int y, int h, const wstring& text, Font* f, DWORD col, HitType t, int idx = -1) {
    RectF m; StringFormat sf; sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.MeasureString(text.c_str(), -1, f, PointF(0, 0), &sf, &m);
    int w = (int)m.Width + S(28);
    bool hov = Hov(t, idx);
    if (hov) { SolidBrush hb(C(0xffffff, 22)); FillRound(g, &hb, RectF((REAL)(x - S(8)), (REAL)y, (REAL)(w + S(4)), (REAL)h), (REAL)S(4)); }
    DrawText(g, text, f, C(hov ? 0xffffff : col), RectF((REAL)x, (REAL)y, (REAL)w, (REAL)h));
    SolidBrush ar(C(hov ? 0xffffff : col));
    REAL ax = x + m.Width + S(10), ay = y + h / 2.0f;
    PointF tri[3] = {PointF(ax - S(4), ay - S(2)), PointF(ax + S(4), ay - S(2)), PointF(ax, ay + S(3))};
    g.FillPolygon(&ar, tri, 3);
    AddHit(x - S(8), y, x + w, y + h, t, idx);
    return x + w;
}
static void PaintRoundBtn(Graphics& g, RectF r, HitType t, int idx, bool enabled, bool left) {
    bool hov = enabled && Hov(t, idx);
    SolidBrush b(C(0xffffff, enabled ? (hov ? 45 : 20) : 8));
    g.FillEllipse(&b, r);
    Pen p(C(0xffffff, enabled ? (hov ? 255 : 190) : 60), (REAL)std::max(1, S(2)));
    REAL cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2, d = (REAL)S(4);
    if (left) { g.DrawLine(&p, cx + d / 2, cy - d, cx - d / 2, cy); g.DrawLine(&p, cx - d / 2, cy, cx + d / 2, cy + d); }
    else { g.DrawLine(&p, cx - d / 2, cy - d, cx + d / 2, cy); g.DrawLine(&p, cx + d / 2, cy, cx - d / 2, cy + d); }
    if (enabled) AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), t, idx);
}

static int HeaderCtlLeft(int W) { return W - S(28) - S(270); }   // left edge of the "per row" control

static int g_lastGap = -1;
static void UpdateTileSize(int areaW) {
    int gap = S(g_gapPx);
    int tw = std::max(S(60), (areaW - gap * (g_perRow - 1)) / g_perRow);
    if (tw == g_tileW && g_lastGap == gap) return;
    g_lastGap = gap;
    if (tw == g_tileW) return;
    g_tileW = tw; g_tileH = g_coverAspect == 1 ? tw : g_coverAspect == 2 ? tw * 215 / 460 : tw * 3 / 2;
    if (g_tileInit) SetTimer(g_hwnd, 1, 250, nullptr);   // rebuild sharp covers once resizing settles
    g_tileInit = true;
}
