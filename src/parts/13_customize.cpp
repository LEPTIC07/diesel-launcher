// Diesel Launcher - Customize window (General, Artwork, Logo position, Launch profiles)
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- customize window (like Steam's game properties)
// Three tabs: General (name, start options), Artwork (cover, banner, logo, generated cover), Logo (position on the banner).
enum { CZ_SAVE = 1, CZ_CANCEL, CZ_BROWSE, CZ_CHG0, CZ_CHG1, CZ_CHG2, CZ_RST0, CZ_RST1, CZ_RST2, CZ_ADJUST, CZ_RESETALL, CZ_SGDB0, CZ_SGDB1, CZ_SGDB2, CZ_AUTO,
       CZ_TAB0 = 20, CZ_GEN = 30, CZ_PHS0 = 40, CZ_PHH0 = 50, CZ_LANCH0 = 70, CZ_LDEF = 80, CZ_LSIZE = 81, CZ_LBANNER = 82,
       CZ_PSEL0 = 600, CZ_PNEW = 620, CZ_PDEL, CZ_PACT, CZ_PSPLIT, CZ_PBROWSE, CZ_PUP, CZ_PDOWN,
       CZ_ART_CLOSE = 950, CZ_ART_TAB0 = 960, CZ_ART_ITEM0 = 1000 };
struct CzState {
    int gi = -1; HWND wnd = nullptr;
    HWND eSort = nullptr;
    HWND eName = nullptr, eExe = nullptr, eDir = nullptr, eArgs = nullptr, eBefore = nullptr, eAfter = nullptr, eClose = nullptr;
    wstring pick[3]; bool reset[3] = {false, false, false};
    Bitmap* prev[3] = {nullptr, nullptr, nullptr};
    vector<Hit> hits; int hov = 0, down = 0;
    int result = 0;          // 0 open, 1 saved, 2 cancelled
    bool adjust = false;
    int artY = 0;
    int tab = 0;             // 0 general, 1 artwork, 2 logo
    int phStyle = 0, phHue = -1;
    // logo position (fractions of the banner), edited on the Logo tab
    Bitmap *lHero = nullptr, *lLogo = nullptr; wstring lHeroFor, lLogoFor;
    double lx = 0, ly = 0, lw = -1; int lAnchor = -1; bool lTouched = false, lDefault = false;
    int ldrag = 0; double ldx = 0, ldy = 0; RectF lBanner, lRect, lTrack;
    // launch profiles tab
    HWND pName = nullptr, pExe = nullptr, pArgs = nullptr, pDir = nullptr, pBefore = nullptr, pAfter = nullptr;
    vector<LProfile> profs; int psel = -1, pActive = 0;   // pActive: 1-based, 0 = normal start
};
static CzState g_cz;
static int g_czPreKind = -1; static wstring g_czPreFile;   // a picture dropped on the main window, to be picked when Customize opens

static int CzW() { return S(820); }
static int CzH() { return S(736); }
static wstring GetText(HWND e) { int n = GetWindowTextLengthW(e); wstring t(n, L'\0'); if (n) GetWindowTextW(e, &t[0], n + 1); return t; }
static int CzTabN() { return g_games[g_cz.gi].child ? 3 : 4; }   // a profile shown as its own game has no profiles of its own
static void CzProfStore() {   // edit fields -> the selected profile
    if (g_cz.psel < 0 || g_cz.psel >= (int)g_cz.profs.size()) return;
    LProfile& p = g_cz.profs[g_cz.psel];
    auto t = [](HWND e) { wstring v = GetText(e); while (!v.empty() && iswspace(v.back())) v.pop_back(); while (!v.empty() && iswspace(v[0])) v.erase(0, 1); return v; };
    wstring nm = t(g_cz.pName); if (!nm.empty()) p.name = nm;
    p.exe = t(g_cz.pExe); while (!p.exe.empty() && p.exe.back() == L'"') p.exe.pop_back(); while (!p.exe.empty() && p.exe[0] == L'"') p.exe.erase(0, 1);
    p.args = t(g_cz.pArgs); p.dir = t(g_cz.pDir); p.before = t(g_cz.pBefore); p.after = t(g_cz.pAfter);
}
static void CzLayoutEdits();
static void CzProfSelect(int k) {
    CzProfStore();
    g_cz.psel = k >= 0 && k < (int)g_cz.profs.size() ? k : -1;
    if (g_cz.psel >= 0) {
        const LProfile& p = g_cz.profs[g_cz.psel];
        SetWindowTextW(g_cz.pName, p.name.c_str()); SetWindowTextW(g_cz.pExe, p.exe.c_str()); SetWindowTextW(g_cz.pArgs, p.args.c_str());
        SetWindowTextW(g_cz.pDir, p.dir.c_str()); SetWindowTextW(g_cz.pBefore, p.before.c_str()); SetWindowTextW(g_cz.pAfter, p.after.c_str());
    }
    CzLayoutEdits();
    InvalidateRect(g_cz.wnd, nullptr, FALSE);
}
static bool CzIsCustom(int k) { return !CustStr(g_games[g_cz.gi].key, ART_KEYS[k]).empty(); }
static wstring CzEffPath(int k) {
    Game& g = g_games[g_cz.gi];
    if (!g_cz.pick[k].empty()) return g_cz.pick[k];
    if (g_cz.reset[k]) return k == 0 ? g.origCover : k == 1 ? g.origHero : g.origLogo;
    return k == 0 ? g.cover : k == 1 ? g.hero : g.logo;
}
// thumbnail copied into memory, so the image file is not kept locked
static Bitmap* ThumbCopy(const wstring& path, int bw, int bh, bool fill) {
    Image* im = LoadImg(path);
    if (!im) return nullptr;
    int w = bw, h = bh;
    if (!fill) {
        double k = std::min((double)bw / im->GetWidth(), (double)bh / im->GetHeight());
        w = std::max(1, (int)(im->GetWidth() * k)); h = std::max(1, (int)(im->GetHeight() * k));
    }
    Bitmap* b = new Bitmap(w, h, PixelFormat32bppPARGB);
    Graphics g(b);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    if (fill) DrawFill(g, im, RectF(0, 0, (REAL)w, (REAL)h)); else g.DrawImage(im, RectF(0, 0, (REAL)w, (REAL)h));
    delete im;
    return b;
}
// preview boxes on the Artwork tab
static const int CZ_BOXW[3] = {150, 220, 220}, CZ_BOXH[3] = {225, 225, 225};
static void CzPreview(int k) {
    delete g_cz.prev[k];
    g_cz.prev[k] = ThumbCopy(CzEffPath(k), S(CZ_BOXW[k]), S(CZ_BOXH[k]), false);
    InvalidateRect(g_cz.wnd, nullptr, FALSE);
}
static void CzButton(Graphics& g, RectF r, const wchar_t* text, int id, int style, bool enabled) {   // style 0 normal, 1 primary, 2 subtle
    bool hov = enabled && g_cz.hov == id;
    if (style == 1) {
        LinearGradientBrush b(PointF(r.X, r.Y), PointF(r.X + r.Width, r.Y), hov ? C(Shade(COL_ACCENT, 25)) : C(COL_ACCENT), hov ? C(COL_ACCENT) : C(Shade(COL_ACCENT, -20))); b.SetWrapMode(WrapModeTileFlipXY);
        FillRound(g, &b, r, (REAL)S(4));
    } else if (style == 0) {
        SolidBrush b(C(0xffffff, !enabled ? 8 : hov ? 40 : 20));
        FillRound(g, &b, r, (REAL)S(4));
    } else if (hov) { SolidBrush b(C(0xffffff, 18)); FillRound(g, &b, r, (REAL)S(4)); }
    DrawText(g, text, FitFont(g, text, fInfo, fLabel, r.Width - S(12)), C(!enabled ? 0x6a6d72 : (hov || style == 1) ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
    if (enabled) g_cz.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, id, 0});
}
static void CzLayoutEdits() {
    Game& g = g_games[g_cz.gi];
    bool show = g_cz.tab == 0 && !g_artCz;   // the text fields only live on the General tab
    bool pshow = g_cz.tab == 3 && !g_artCz && g_cz.psel >= 0;
    for (HWND e : {g_cz.eName, g_cz.eSort, g_cz.eExe, g_cz.eDir, g_cz.eArgs, g_cz.eBefore, g_cz.eAfter, g_cz.eClose}) if (e) ShowWindow(e, show ? SW_SHOWNA : SW_HIDE);
    for (HWND e : {g_cz.pName, g_cz.pExe, g_cz.pArgs, g_cz.pDir, g_cz.pBefore, g_cz.pAfter}) if (e) ShowWindow(e, pshow ? SW_SHOWNA : SW_HIDE);
    if (pshow) {
        int rx = S(28) + S(244), rw = CzW() - rx - S(28), y = S(150) + S(20), eh = S(20);
        auto place = [&](HWND e, int w) { MoveWindow(e, rx + S(10), y + (S(32) - eh) / 2, w - S(20), eh, TRUE); y += S(62); };
        place(g_cz.pName, rw); place(g_cz.pExe, rw - S(110)); place(g_cz.pArgs, rw); place(g_cz.pDir, rw);
        int hw = (rw - S(10)) / 2;
        MoveWindow(g_cz.pBefore, rx + S(10), y + (S(32) - eh) / 2, hw - S(20), eh, TRUE);
        MoveWindow(g_cz.pAfter, rx + hw + S(20), y + (S(32) - eh) / 2, hw - S(20), eh, TRUE);
    }
    if (!show && !pshow) { HWND f = GetFocus(); if (f && GetParent(f) == g_cz.wnd) SetFocus(g_cz.wnd); }
    if (!show) return;
    int fx = S(180), fw = CzW() - fx - S(28), y = S(150), eh = S(20);
    auto place = [&](HWND e, int w) { MoveWindow(e, fx + S(10), y + (S(32) - eh) / 2, w - S(20), eh, TRUE); y += S(44); };
    place(g_cz.eName, fw);
    place(g_cz.eSort, fw);
    if (!(g.steam || g.epic || g.child)) { place(g_cz.eExe, fw - S(110)); place(g_cz.eDir, fw); }
    place(g_cz.eArgs, fw);
    y += S(40);
    int hw = (fw - S(10)) / 2;
    MoveWindow(g_cz.eBefore, fx + S(10), y + (S(32) - eh) / 2, hw - S(20), eh, TRUE);
    MoveWindow(g_cz.eAfter, fx + hw + S(20), y + (S(32) - eh) / 2, hw - S(20), eh, TRUE);
    y += S(44);
    place(g_cz.eClose, fw);
}
static ULONGLONG g_czAnimT = 0;
static float CzAnimP() { double ak = AnimKf(AN_PANELS); if (ak <= 0) return 1.f; double d = (double)(GetTickCount64() - g_czAnimT) / (180.0 * ak); if (d >= 1) return 1.f; float t = (float)d; return 1 - (1 - t) * (1 - t); }
static void CzSetTab(int t) {
    if (t != g_cz.tab) { g_czAnimT = GetTickCount64(); SetTimer(g_cz.wnd, 7, 15, nullptr); }
    g_cz.tab = t; g_cz.hov = 0;
    CzLayoutEdits();
    InvalidateRect(g_cz.wnd, nullptr, FALSE);
}
// ---- logo position: the page banner the launcher shows (reference size), mapped onto the preview
static void CzLogoRef(double& Wb, double& Hb) {
    if (g_heroBox.Width > 0) { Wb = g_heroBox.Width; Hb = g_heroBox.Height; return; }
    RECT r; GetClientRect(g_hwnd, &r); Wb = std::max(800, (int)r.right - S(300)); Hb = Wb / 3.1;
}
static void CzLogoLoad() {   // pictures for the preview + the current placement
    wstring hp = CzEffPath(1), lp = CzEffPath(2);
    if (hp != g_cz.lHeroFor) { delete g_cz.lHero; g_cz.lHero = ThumbCopy(hp, CzW() - S(56), (int)((CzW() - S(56)) / 3.1), true); g_cz.lHeroFor = hp; }
    if (lp != g_cz.lLogoFor) { delete g_cz.lLogo; g_cz.lLogo = ThumbCopy(lp, S(700), S(300), false); g_cz.lLogoFor = lp; }
    if (g_cz.lw > 0 || !g_cz.lLogo) return;
    Game& gm = g_games[g_cz.gi];
    double Wb, Hb; CzLogoRef(Wb, Hb);
    double asp = (double)g_cz.lLogo->GetHeight() / g_cz.lLogo->GetWidth();
    if (!g_cz.lDefault && gm.logoAnchor >= 0 && gm.logoAW > 0) {
        double Lw = std::min(gm.logoAW * g_scale, Wb * 0.95), Lh = Lw * asp;
        int col = gm.logoAnchor % 3, row = gm.logoAnchor / 3;
        double Lx = col * Wb / 2 + gm.logoAX * g_scale - col * Lw / 2, Ly = row * Hb / 2 + gm.logoAY * g_scale - row * Lh / 2;
        g_cz.lx = std::max(0.0, std::min(Wb - Lw, Lx)) / Wb; g_cz.ly = std::max(0.0, std::min(Hb - Lh, Ly)) / Hb; g_cz.lw = Lw / Wb; g_cz.lAnchor = gm.logoAnchor;
    } else if (!g_cz.lDefault && gm.logoW > 0) { g_cz.lx = gm.logoX; g_cz.ly = gm.logoY; g_cz.lw = gm.logoW; g_cz.lAnchor = -1; }
    else {   // the launcher's default: bottom left area
        double bw = Wb * 0.38, bh = Hb * 0.58, k = std::min(bw / g_cz.lLogo->GetWidth(), bh / g_cz.lLogo->GetHeight());
        double w = g_cz.lLogo->GetWidth() * k, h = g_cz.lLogo->GetHeight() * k;
        g_cz.lx = S(40) / Wb; g_cz.ly = (Hb * 0.2 + bh - h) / Hb; g_cz.lw = w / Wb; g_cz.lAnchor = -1;
    }
}
static void CzLogoClamp() {
    if (!g_cz.lLogo || g_cz.lBanner.Width <= 0) return;
    double asp = (double)g_cz.lLogo->GetHeight() / g_cz.lLogo->GetWidth(), Wb = g_cz.lBanner.Width, Hb = g_cz.lBanner.Height;
    g_cz.lw = std::max(0.05, std::min(0.95, g_cz.lw));
    double hf = g_cz.lw * Wb * asp / Hb;
    if (hf > 0.95) { g_cz.lw *= 0.95 / hf; hf = 0.95; }
    g_cz.lx = std::max(0.0, std::min(1 - g_cz.lw, g_cz.lx)); g_cz.ly = std::max(0.0, std::min(1 - hf, g_cz.ly));
}
static void CzLogoPin(int k) {   // put the logo at one of 9 spots, with the launcher's margins
    if (!g_cz.lLogo) return;
    double Wb, Hb; CzLogoRef(Wb, Hb);
    double asp = (double)g_cz.lLogo->GetHeight() / g_cz.lLogo->GetWidth(), Lw = g_cz.lw * Wb, Lh = Lw * asp, mx = S(40), my = S(28);
    int col = k % 3, row = k / 3;
    double Lx = col == 0 ? mx : col == 1 ? (Wb - Lw) / 2 : Wb - Lw - mx;
    double Ly = row == 0 ? my + S(40) : row == 1 ? (Hb - Lh) / 2 : Hb - Lh - my;   // room for the back button at the top
    g_cz.lx = std::max(0.0, Lx / Wb); g_cz.ly = std::max(0.0, Ly / Hb); g_cz.lAnchor = k;
    g_cz.lTouched = true; g_cz.lDefault = false;
    CzLogoClamp();
}
static void CzLogoSave() {
    Game& g = g_games[g_cz.gi];
    if (!g_cz.lTouched) return;
    if (g_cz.lDefault) {
        g.logoW = -1; g.logoAnchor = -1;
        for (const wchar_t* k : {L"LogoX", L"LogoY", L"LogoW", L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");
        return;
    }
    if (g_cz.lw <= 0 || !g_cz.lLogo) return;
    wchar_t b[32];
    g.logoX = g_cz.lx; g.logoY = g_cz.ly; g.logoW = g_cz.lw;
    swprintf(b, 32, L"%.4f", g_cz.lx); CustSet(g.key, L"LogoX", b);
    swprintf(b, 32, L"%.4f", g_cz.ly); CustSet(g.key, L"LogoY", b);
    swprintf(b, 32, L"%.4f", g_cz.lw); CustSet(g.key, L"LogoW", b);
    g.logoAnchor = g_cz.lAnchor;
    if (g_cz.lAnchor >= 0) {   // pinned: keep the distance to that spot when the window size changes
        double Wb, Hb; CzLogoRef(Wb, Hb);
        double asp = (double)g_cz.lLogo->GetHeight() / g_cz.lLogo->GetWidth(), Lw = g_cz.lw * Wb, Lh = Lw * asp;
        int col = g_cz.lAnchor % 3, row = g_cz.lAnchor / 3;
        g.logoAX = (g_cz.lx * Wb + col * Lw / 2 - col * Wb / 2) / g_scale;
        g.logoAY = (g_cz.ly * Hb + row * Lh / 2 - row * Hb / 2) / g_scale;
        g.logoAW = Lw / g_scale;
        CustSet(g.key, L"LogoAnchor", std::to_wstring(g_cz.lAnchor));
        swprintf(b, 32, L"%.1f", g.logoAX); CustSet(g.key, L"LogoAX", b);
        swprintf(b, 32, L"%.1f", g.logoAY); CustSet(g.key, L"LogoAY", b);
        swprintf(b, 32, L"%.1f", g.logoAW); CustSet(g.key, L"LogoAW", b);
    } else for (const wchar_t* k : {L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");
}
// ---- "Generate cover": banner + logo made into a portrait cover (saved as a PNG, used like a picked file)
static bool SavePng(Bitmap* b, const wstring& file) {
    UINT n = 0, sz = 0; GetImageEncodersSize(&n, &sz);
    if (!sz) return false;
    vector<BYTE> buf(sz); ImageCodecInfo* ci = (ImageCodecInfo*)buf.data(); GetImageEncoders(n, sz, ci);
    for (UINT i = 0; i < n; i++) if (!wcscmp(ci[i].MimeType, L"image/png")) return b->Save(file.c_str(), &ci[i].Clsid, nullptr) == Ok;
    return false;
}
static void CzGenerateCover() {
    Game& gm = g_games[g_cz.gi];
    Image* hero = LoadImg(CzEffPath(1));
    Image* logo = LoadImg(CzEffPath(2));
    if (!hero && !logo) { delete hero; delete logo; Toast(L"A banner or a logo is needed to make a cover.", 4000); return; }
    const int W = 600, H = 900;
    Bitmap out(W, H, PixelFormat32bppARGB);
    {
        Graphics g(&out);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic); g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.Clear(C(0x15171c));
        if (hero) {
            DrawFill(g, hero, RectF(0, 0, (REAL)W, (REAL)H));   // the banner fills the cover (centre crop)
            LinearGradientBrush shade(PointF(0, H * 0.35f), PointF(0, (REAL)H + 1), C(0x000000, 0), C(0x000000, 200)); shade.SetWrapMode(WrapModeTileFlipXY);
            g.FillRectangle(&shade, RectF(0, H * 0.35f, (REAL)W, H * 0.65f + 1));
        }
        if (logo) {
            RectF box(W * 0.08f, H * 0.56f, W * 0.84f, H * 0.34f);
            RectF d = Fit(logo, box); d.Y = box.Y + (box.Height - d.Height) / 2;
            g.DrawImage(logo, d);
        } else {
            FontFamily fam(g_fontName.c_str()); Font f(&fam, 64, FontStyleBold, UnitPixel);
            DrawText(g, gm.name, &f, C(0xffffff), RectF(30, H * 0.58f, W - 60.f, H * 0.32f), StringAlignmentCenter, StringAlignmentCenter, true);
        }
    }
    delete hero; delete logo;
    CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
    wstring file = g_dir + L"\\cache\\gen_cover_" + gm.key + L"_" + std::to_wstring(GetTickCount64() % 100000) + L".png";
    if (!SavePng(&out, file)) { Toast(L"The cover could not be saved.", 4000); return; }
    g_cz.pick[0] = file; g_cz.reset[0] = false; CzPreview(0);
    Toast(L"Cover made from the banner and logo - press Save to keep it", 3500);
}
static void CzPaint(HDC hdc) {
    RECT cr; GetClientRect(g_cz.wnd, &cr);
    int W = cr.right, H = cr.bottom;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
        g_cz.hits.clear();
        Game& gm = g_games[g_cz.gi];
        LinearGradientBrush bg(PointF(0, 0), PointF(0, (REAL)H + 1), C(COL_MAIN_TOP), C(COL_MAIN_BOT)); bg.SetWrapMode(WrapModeTileFlipXY);
        g.FillRectangle(&bg, 0, 0, W, H);
        REAL mx = (REAL)S(28);
        DrawText(g, L"CUSTOMIZE", fLabel, C(COL_ACCENT), RectF(mx, (REAL)S(16), (REAL)S(300), (REAL)S(18)));
        DrawText(g, gm.origName, fHead, C(0xffffff), RectF(mx, (REAL)S(34), (REAL)(W - S(56)), (REAL)S(32)));
        {   // tabs
            static const wchar_t* tn[4] = {L"General", L"Artwork", L"Logo position", L"Launch profiles"};
            REAL tx = mx, ty = (REAL)S(84);
            StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
            for (int k = 0; k < CzTabN(); k++) {
                RectF mb; g.MeasureString(tn[k], -1, fItem, PointF(0, 0), &nsf, &mb);
                RectF r(tx, ty, mb.Width + S(32), (REAL)S(34));
                bool on = g_cz.tab == k, hv = g_cz.hov == CZ_TAB0 + k;
                if (on) { SolidBrush b(C(COL_ACCENT, 230)); FillRound(g, &b, r, r.Height / 2); }
                else if (hv) { SolidBrush b(C(0xffffff, 26)); FillRound(g, &b, r, r.Height / 2); }
                DrawText(g, tn[k], fItem, C(on || hv ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
                if (!on && !(k == 2 && !Exists(CzEffPath(2)))) g_cz.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, CZ_TAB0 + k, 0});
                else if (k == 2 && !on) { SolidBrush b(C(0x000000, 80)); FillRound(g, &b, r, r.Height / 2); }   // no logo: nothing to place
                tx += r.Width + S(8);
            }
            Pen line(C(0xffffff, 16), 1);
            g.DrawLine(&line, (int)mx, S(130), W - (int)mx, S(130));
        }
        SolidBrush field(C(COL_FIELD)); SolidBrush& field_ = field;
        if (g_cz.tab == 0) {
            int fx = S(180), fw = W - fx - S(28), y = S(150);
            auto row = [&](const wchar_t* label, int w, int id) {
                DrawText(g, label, fLabel, C(COL_TEXT), RectF(mx, (REAL)y, (REAL)(fx - mx - S(8)), (REAL)S(32)));
                FillRound(g, &field, RectF((REAL)fx, (REAL)y, (REAL)w, (REAL)S(32)), (REAL)S(4));
                g_cz.hits.push_back({{fx, y, fx + w, y + S(32)}, H_NONE, id, 0});
            };
            row(L"NAME", fw, 900); y += S(44);
            row(L"SORT AS", fw, 907); y += S(44);
            if (!(gm.steam || gm.epic || gm.child)) {
                row(L"TARGET", fw - S(110), 901);
                CzButton(g, RectF((REAL)(fx + fw - S(100)), (REAL)y, (REAL)S(100), (REAL)S(32)), L"Browse...", CZ_BROWSE, 0, true);
                y += S(44);
                row(L"START IN", fw, 902); y += S(44);
            }
            row(L"LAUNCH OPTIONS", fw, 903); y += S(44);
            DrawText(g, L"WHILE PLAYING", fLabel, C(COL_DIM), RectF(mx, (REAL)(y + S(10)), (REAL)S(300), (REAL)S(18)));
            y += S(40);
            int hw = (fw - S(10)) / 2;
            DrawText(g, L"RUN BEFORE / AFTER", fLabel, C(COL_TEXT), RectF(mx, (REAL)y, (REAL)(fx - mx - S(8)), (REAL)S(32)));
            FillRound(g, &field, RectF((REAL)fx, (REAL)y, (REAL)hw, (REAL)S(32)), (REAL)S(4));
            FillRound(g, &field, RectF((REAL)(fx + hw + S(10)), (REAL)y, (REAL)hw, (REAL)S(32)), (REAL)S(4));
            g_cz.hits.push_back({{fx, y, fx + hw, y + S(32)}, H_NONE, 904, 0});
            g_cz.hits.push_back({{fx + hw + S(10), y, fx + fw, y + S(32)}, H_NONE, 905, 0});
            y += S(44);
            row(L"CLOSE APPS", fw, 906); y += S(44);
        } else if (g_cz.tab == 1) {
            // three equal columns: title, preview, then the same buttons in the same places
            static const wchar_t* titles[3] = {L"COVER", L"BANNER", L"LOGO"};
            REAL colW = (W - mx * 2 - S(24) * 2) / 3, y0 = (REAL)S(150), boxH = (REAL)S(225);
            for (int k = 0; k < 3; k++) {
                REAL cx = mx + k * (colW + S(24));
                bool custom = !g_cz.pick[k].empty() || (CzIsCustom(k) && !g_cz.reset[k]);
                DrawText(g, titles[k], fLabel, C(COL_TEXT), RectF(cx, y0, colW * 0.5f, (REAL)S(18)));
                DrawText(g, !g_cz.pick[k].empty() ? L"new" : custom ? L"custom" : L"default", fInfo,
                         C(!g_cz.pick[k].empty() ? COL_ACCENT : COL_DIM), RectF(cx + colW * 0.5f, y0, colW * 0.5f, (REAL)S(18)), StringAlignmentFar);
                RectF box(cx, y0 + S(26), colW, boxH);
                SolidBrush pb(C(0x000000, 70)); FillRound(g, &pb, box, (REAL)S(6));
                if (Bitmap* p = g_cz.prev[k]) {
                    RectF d(box.X + (box.Width - p->GetWidth()) / 2, box.Y + (box.Height - p->GetHeight()) / 2, (REAL)p->GetWidth(), (REAL)p->GetHeight());
                    g.DrawImage(p, d);
                } else if (k == 0 && gm.coverBmp && g_cz.pick[0].empty()) {
                    REAL cw = boxH / 1.5f; g.DrawImage(gm.coverBmp, RectF(box.X + (box.Width - cw) / 2, box.Y, cw, boxH));   // generated cover
                } else DrawText(g, L"None", fInfo, C(COL_DIM), box, StringAlignmentCenter);
                GraphicsPath fp; RoundPath(fp, box, (REAL)S(6)); Pen frame(C(0xffffff, 22), 1); g.DrawPath(&frame, &fp);
                g_cz.hits.push_back({{(int)box.X, (int)box.Y, (int)(box.X + box.Width), (int)(box.Y + box.Height)}, H_NONE, 9100 + k, 0});   // drop target
                REAL by = box.Y + box.Height + S(12), hw = (colW - S(8)) / 2;
                CzButton(g, RectF(cx, by, hw, (REAL)S(32)), L"Choose file...", CZ_CHG0 + k, 0, true);
                CzButton(g, RectF(cx + hw + S(8), by, hw, (REAL)S(32)), L"SteamGridDB...", CZ_SGDB0 + k, 0, true);
                CzButton(g, RectF(cx, by + S(40), colW, (REAL)S(32)), L"Reset to default", CZ_RST0 + k, 2, custom);
            }
            REAL y = y0 + S(26) + boxH + S(12) + S(84);
            DrawText(g, L"Drop a picture on a box to use it  ·  PNG, JPG, BMP or GIF  ·  cover 600x900, banner 1920x620, logo as transparent PNG",
                     fInfo, C(COL_DIM), RectF(mx, y, W - mx * 2, (REAL)S(20)));
            y += S(32);
            Pen line(C(0xffffff, 16), 1); g.DrawLine(&line, (int)mx, (int)y, W - (int)mx, (int)y);
            y += S(14);
            DrawText(g, L"COVER WITHOUT A PICTURE", fLabel, C(COL_DIM), RectF(mx, y, (REAL)S(300), (REAL)S(18)));
            y += S(28);
            DrawText(g, L"Style", fInfo, C(COL_TEXT), RectF(mx, y, (REAL)S(120), (REAL)S(28)));
            REAL sx = mx + S(120);
            for (int k = 0; k < 4; k++) {
                RectF r(sx, y, (REAL)S(96), (REAL)S(28));
                bool on = g_cz.phStyle == k, hv = g_cz.hov == CZ_PHS0 + k;
                SolidBrush b(on ? C(COL_ACCENT, 220) : C(0xffffff, hv ? 36 : 16)); FillRound(g, &b, r, (REAL)S(14));
                DrawText(g, PH_STYLES[k], fInfo, C(on || hv ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
                g_cz.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, CZ_PHS0 + k, 0});
                sx += S(102);
            }
            y += S(38);
            DrawText(g, L"Color", fInfo, C(COL_TEXT), RectF(mx, y, (REAL)S(120), (REAL)S(24)));
            sx = mx + S(120);
            for (int k = 0; k < 9; k++) {
                RectF r(sx, y, (REAL)S(24), (REAL)S(24));
                bool on = g_cz.phHue == PH_HUES[k];
                if (k == 0) { Pen ap(C(0xffffff, 160), (REAL)S(1.5)); g.DrawEllipse(&ap, r); DrawText(g, L"A", fLabel, C(0xffffff), r, StringAlignmentCenter); }
                else { SolidBrush hb(C(HsvToRgb(PH_HUES[k], 0.65, 0.8))); g.FillEllipse(&hb, r); }
                if (on || g_cz.hov == CZ_PHH0 + k) { Pen rp(C(0xffffff), (REAL)S(2)); RectF rr = r; rr.Inflate((REAL)S(3), (REAL)S(3)); g.DrawEllipse(&rp, rr); }
                g_cz.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, CZ_PHH0 + k, 0});
                sx += S(32);
            }
        } else if (g_cz.tab == 2) {
            // logo position: the banner as on the game page, the logo on it
            CzLogoLoad();
            REAL bw = W - mx * 2, bh = bw / 3.1f;
            RectF B(mx, (REAL)S(150), bw, bh);
            g_cz.lBanner = B;
            SolidBrush pb(C(0x000000, 90)); g.FillRectangle(&pb, B);
            if (g_cz.lHero) g.DrawImage(g_cz.lHero, B);
            if (g_cz.lLogo && g_cz.lw > 0) {
                CzLogoClamp();
                REAL lw = (REAL)(g_cz.lw * bw), lh = lw * g_cz.lLogo->GetHeight() / g_cz.lLogo->GetWidth();
                g_cz.lRect = RectF(B.X + (REAL)g_cz.lx * bw, B.Y + (REAL)g_cz.ly * bh, lw, lh);
                g.DrawImage(g_cz.lLogo, g_cz.lRect);
                Pen lp(C(0xffffff, g_cz.ldrag ? 200 : 90), 1); lp.SetDashStyle(DashStyleDash); g.DrawRectangle(&lp, g_cz.lRect);
            }
            g_cz.hits.push_back({{(int)B.X, (int)B.Y, (int)(B.X + B.Width), (int)(B.Y + B.Height)}, H_NONE, CZ_LBANNER, 0});
            // 9 spots to pin the logo to (click)
            static const wchar_t* AN[9] = {L"top left", L"top", L"top right", L"left", L"center", L"right", L"bottom left", L"bottom", L"bottom right"};
            for (int k = 0; k < 9; k++) {
                REAL px = B.X + S(18) + (k % 3) * (bw - S(36)) / 2, py = B.Y + S(16) + (k / 3) * (bh - S(32)) / 2;
                bool on = g_cz.lAnchor == k, hv = g_cz.hov == CZ_LANCH0 + k;
                REAL d = (REAL)(on ? S(16) : hv ? S(14) : S(11));
                SolidBrush ring(C(0x000000, 150)); g.FillEllipse(&ring, px - d / 2 - S(2), py - d / 2 - S(2), d + S(4), d + S(4));
                SolidBrush cb(on ? C(COL_ACCENT) : C(0xffffff, hv ? 240 : 150)); g.FillEllipse(&cb, px - d / 2, py - d / 2, d, d);
                g_cz.hits.push_back({{(int)(px - S(14)), (int)(py - S(14)), (int)(px + S(14)), (int)(py + S(14))}, H_NONE, CZ_LANCH0 + k, 0});
            }
            REAL y = B.Y + bh + S(18);
            wstring pin = g_cz.lDefault ? L"Default position" : g_cz.lAnchor >= 0 ? L"Pinned to: " + wstring(AN[g_cz.lAnchor]) : L"Free position";
            DrawText(g, pin, fItem, C(0xffffff), RectF(mx, y, (REAL)S(360), (REAL)S(26)));
            DrawText(g, L"Click a dot to pin the logo there  ·  drag it to fine-tune  ·  scroll or use the slider to resize",
                     fInfo, C(COL_DIM), RectF(mx, y + S(28), W - mx * 2, (REAL)S(20)));
            y += S(66);
            DrawText(g, L"SIZE", fLabel, C(COL_TEXT), RectF(mx, y, (REAL)S(60), (REAL)S(24)));
            RectF tr(mx + S(70), y + S(10), (REAL)S(380), (REAL)S(4));
            g_cz.lTrack = tr;
            SolidBrush tb(C(0xffffff, 40)); FillRound(g, &tb, tr, (REAL)S(2));
            double t = (std::max(0.05, std::min(0.95, g_cz.lw)) - 0.05) / 0.9;
            SolidBrush fb(C(COL_ACCENT)); FillRound(g, &fb, RectF(tr.X, tr.Y, (REAL)(tr.Width * t), tr.Height), (REAL)S(2));
            SolidBrush kb(C(0xffffff)); g.FillEllipse(&kb, (REAL)(tr.X + tr.Width * t - S(8)), tr.Y - S(6), (REAL)S(16), (REAL)S(16));
            g_cz.hits.push_back({{(int)tr.X - S(8), (int)tr.Y - S(12), (int)(tr.X + tr.Width) + S(8), (int)tr.Y + S(16)}, H_NONE, CZ_LSIZE, 0});
            wchar_t pc[16]; swprintf(pc, 16, L"%d%%", (int)lround(g_cz.lw * 100));
            DrawText(g, pc, fInfo, C(COL_TEXT), RectF(tr.X + tr.Width + S(16), y, (REAL)S(60), (REAL)S(24)));
            CzButton(g, RectF(W - mx - S(170), y - S(4), (REAL)S(170), (REAL)S(32)), L"Default position", CZ_LDEF, 0, !g_cz.lDefault || g_cz.lTouched);
        }
        if (g_cz.tab == 3) {   // ---- launch profiles: list on the left, the selected profile on the right
            REAL lx = mx, lw = (REAL)S(220), y = (REAL)S(150);
            DrawText(g, L"PROFILES", fLabel, C(COL_DIM), RectF(lx, y, lw, (REAL)S(18)));
            y += S(24);
            for (int k = 0; k < (int)g_cz.profs.size(); k++) {
                RectF r(lx, y, lw, (REAL)S(40));
                bool on = g_cz.psel == k, hv = g_cz.hov == CZ_PSEL0 + k;
                if (on || hv) { SolidBrush b(on ? C(COL_ACCENT, 200) : C(0xffffff, 20)); FillRound(g, &b, r, (REAL)S(6)); }
                wstring nm = on ? GetText(g_cz.pName) : g_cz.profs[k].name; if (nm.empty()) nm = g_cz.profs[k].name;
                DrawText(g, nm, fItem, C(on || hv ? 0xffffff : COL_TEXT), RectF(r.X + S(12), r.Y + S(2), r.Width - S(24), (REAL)S(22)));
                wstring tags = g_cz.pActive == k + 1 ? L"Play button" : L"";
                if (g_cz.profs[k].split) tags += wstring(tags.empty() ? L"" : L"  \u00b7  ") + L"own game";
                DrawText(g, tags.empty() ? L"Play menu" : tags, fLabel, C(on ? 0xffffff : COL_DIM, on ? 200 : 255), RectF(r.X + S(12), r.Y + S(21), r.Width - S(24), (REAL)S(16)));
                g_cz.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, CZ_PSEL0 + k, 0});
                y += S(44);
            }
            if (g_cz.profs.empty()) { DrawText(g, L"No profiles yet.", fInfo, C(COL_DIM), RectF(lx, y, lw, (REAL)S(24))); y += S(32); }
            CzButton(g, RectF(lx, y + S(6), lw, (REAL)S(32)), L"+  New profile", CZ_PNEW, 0, g_cz.profs.size() < 8);
            y += S(44);
            if (g_cz.psel >= 0) {
                REAL hw = (lw - S(8)) / 2;
                CzButton(g, RectF(lx, y, hw, (REAL)S(32)), L"\u2191  Up", CZ_PUP, 2, g_cz.psel > 0);
                CzButton(g, RectF(lx + hw + S(8), y, hw, (REAL)S(32)), L"\u2193  Down", CZ_PDOWN, 2, g_cz.psel + 1 < (int)g_cz.profs.size());
                CzButton(g, RectF(lx, y + S(40), lw, (REAL)S(32)), L"Delete profile", CZ_PDEL, 2, true);
            }
            REAL rx = (REAL)(S(28) + S(244)), rw = W - rx - mx;
            Pen vl(C(0xffffff, 16), 1); g.DrawLine(&vl, rx - S(12), (REAL)S(150), rx - S(12), (REAL)(H - S(80)));
            if (g_cz.psel < 0) {
                DrawText(g, L"Launch profiles start the same game in another way.", fItem, C(0xffffff), RectF(rx, (REAL)S(160), rw, (REAL)S(26)));
                DrawText(g, L"For example a modded version through a mod loader, a benchmark, windowed mode, or a different set of options. "
                            L"Pick a profile from the arrow next to Play, make one the default for the Play button, or show it in the library as a game of its own "
                            L"(own name, artwork and play time).", fInfo, C(COL_DIM), RectF(rx, (REAL)S(194), rw, (REAL)S(120)), StringAlignmentNear, StringAlignmentNear, true);
            } else {
                bool steamLike = gm.steam || gm.epic;
                REAL fy = (REAL)S(150);
                auto label = [&](const wchar_t* t) { DrawText(g, t, fLabel, C(COL_TEXT), RectF(rx, fy, rw, (REAL)S(18))); };
                auto field = [&](REAL x, REAL w, int id) { FillRound(g, &field_, RectF(x, fy + S(20), w, (REAL)S(32)), (REAL)S(4)); g_cz.hits.push_back({{(int)x, (int)(fy + S(20)), (int)(x + w), (int)(fy + S(52))}, H_NONE, id, 0}); };
                label(L"NAME"); field(rx, rw, 910); fy += S(62);
                label(steamLike ? L"PROGRAM  (empty = start through the store, like the normal game)" : L"PROGRAM  (empty = the game's own exe)");
                field(rx, rw - S(110), 911);
                CzButton(g, RectF(rx + rw - S(100), fy + S(20), (REAL)S(100), (REAL)S(32)), L"Browse...", CZ_PBROWSE, 0, true);
                fy += S(62);
                wstring pexe = GetText(g_cz.pExe);
                label(gm.steam && pexe.empty() ? L"LAUNCH OPTIONS FOR STEAM" : gm.epic && pexe.empty() ? L"ARGUMENTS  (not used by the Epic launcher)" : L"ARGUMENTS");
                field(rx, rw, 912); fy += S(62);
                label(L"START IN  (empty = the program's folder)"); field(rx, rw, 913); fy += S(62);
                REAL hw = (rw - S(10)) / 2;
                DrawText(g, L"RUN BEFORE", fLabel, C(COL_TEXT), RectF(rx, fy, hw, (REAL)S(18)));
                DrawText(g, L"RUN AFTER", fLabel, C(COL_TEXT), RectF(rx + hw + S(10), fy, hw, (REAL)S(18)));
                field(rx, hw, 914); field(rx + hw + S(10), hw, 915); fy += S(66);
                auto toggle = [&](const wchar_t* t, const wchar_t* sub, bool on, int id) {
                    RectF row(rx, fy, rw, (REAL)S(44));
                    bool hv = g_cz.hov == id;
                    if (hv) { SolidBrush b(C(0xffffff, 14)); FillRound(g, &b, row, (REAL)S(6)); }
                    DrawText(g, t, fItem, C(hv ? 0xffffff : COL_TEXT), RectF(row.X + S(10), row.Y + S(2), row.Width - S(80), (REAL)S(22)));
                    DrawText(g, sub, fLabel, C(COL_DIM), RectF(row.X + S(10), row.Y + S(23), row.Width - S(80), (REAL)S(16)));
                    RectF sw(row.X + row.Width - S(56), row.Y + S(12), (REAL)S(40), (REAL)S(20));
                    SolidBrush sb(on ? C(COL_ACCENT) : C(0xffffff, 40)); FillRound(g, &sb, sw, (REAL)S(10));
                    SolidBrush kb(C(0xffffff)); g.FillEllipse(&kb, on ? sw.X + sw.Width - S(18) : sw.X + S(2), sw.Y + S(2), (REAL)S(16), (REAL)S(16));
                    g_cz.hits.push_back({{(int)row.X, (int)row.Y, (int)(row.X + row.Width), (int)(row.Y + row.Height)}, H_NONE, id, 0});
                    fy += S(48);
                };
                toggle(L"Use for the Play button", L"Otherwise it is started from the arrow next to Play", g_cz.pActive == g_cz.psel + 1, CZ_PACT);
                toggle(L"Show as its own game in the library", L"Own tile, name, artwork and play time - e.g. \"Skyrim (Modded)\"", g_cz.profs[g_cz.psel].split, CZ_PSPLIT);
            }
        }
        { float cp = CzAnimP(); if (cp < 1) { LinearGradientBrush fo(PointF(0, 0), PointF(0, (REAL)H + 1), C(COL_MAIN_TOP, (BYTE)(255 * (1 - cp))), C(COL_MAIN_BOT, (BYTE)(255 * (1 - cp)))); fo.SetWrapMode(WrapModeTileFlipXY); g.FillRectangle(&fo, RectF(0, (REAL)S(132), (REAL)W, (REAL)(H - S(196)))); } }   // tab content fades in
        Pen line(C(0xffffff, 16), 1);
        g.DrawLine(&line, 0, H - S(64), W, H - S(64));
        CzButton(g, RectF(mx, (REAL)(H - S(48)), (REAL)S(160), (REAL)S(32)), L"Reset everything", CZ_RESETALL, 2, true);
        CzButton(g, RectF((REAL)(W - mx - S(110)), (REAL)(H - S(48)), (REAL)S(110), (REAL)S(32)), L"Save", CZ_SAVE, 1, true);
        CzButton(g, RectF((REAL)(W - mx - S(230)), (REAL)(H - S(48)), (REAL)S(110), (REAL)S(32)), L"Cancel", CZ_CANCEL, 0, true);
        if (g_artCz) {   // SteamGridDB picker covers the whole window (the text fields are hidden meanwhile)
            g_cz.hits.clear();
            SolidBrush dim(C(0x000000, 200)); g.FillRectangle(&dim, 0, 0, W, H);
            RectF pr((REAL)S(16), (REAL)S(16), (REAL)(W - S(32)), (REAL)(H - S(32)));
            PopoverBg(g, pr);
            static const wchar_t* tn[3] = {L"Covers", L"Banners", L"Logos"};
            DrawText(g, L"SteamGridDB", fHead, C(0xffffff), RectF(pr.X + S(20), pr.Y + S(14), pr.Width - S(100), (REAL)S(30)));
            DrawText(g, L"Pick one; it is used when you press Save.", fInfo, C(COL_DIM), RectF(pr.X + S(20), pr.Y + S(46), pr.Width - S(100), (REAL)S(20)));
            RectF xb(pr.X + pr.Width - S(50), pr.Y + S(14), (REAL)S(34), (REAL)S(34));
            { SolidBrush xbb(C(0xffffff, g_cz.hov == CZ_ART_CLOSE ? 45 : 18)); g.FillEllipse(&xbb, xb);
              Pen xp(C(0xffffff), (REAL)std::max(1, S(2))); REAL cx2 = xb.X + xb.Width / 2, cy2 = xb.Y + xb.Height / 2, k = (REAL)S(6);
              g.DrawLine(&xp, cx2 - k, cy2 - k, cx2 + k, cy2 + k); g.DrawLine(&xp, cx2 - k, cy2 + k, cx2 + k, cy2 - k); }
            g_cz.hits.push_back({{(int)xb.X, (int)xb.Y, (int)(xb.X + xb.Width), (int)(xb.Y + xb.Height)}, H_NONE, CZ_ART_CLOSE, 0});
            REAL tx = pr.X + S(20), ty = pr.Y + S(76);
            for (int k = 0; k < 3; k++) {
                RectF r(tx, ty, (REAL)S(130), (REAL)S(30));
                bool act = g_artKind == k, hv = g_cz.hov == CZ_ART_TAB0 + k;
                if (act || hv) { SolidBrush b(act ? C(COL_ACCENT, 230) : C(0xffffff, 24)); FillRound(g, &b, r, (REAL)S(15)); }
                DrawText(g, wstring(tn[k]) + L"  " + std::to_wstring(g_artOpts[k].size()), fInfo, C(act || hv ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
                g_cz.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, CZ_ART_TAB0 + k, 0});
                tx += S(138);
            }
            REAL gy0 = ty + S(44), gh = pr.Y + pr.Height - gy0 - S(14), px = pr.X, pw = pr.Width;
            if (g_artState == 1) DrawText(g, L"Loading pictures...", fItem, C(COL_DIM), RectF(px, gy0, pw, (REAL)S(60)), StringAlignmentCenter);
            else if (g_artOpts[g_artKind].empty()) DrawText(g, L"Nothing found for this game.", fItem, C(COL_DIM), RectF(px, gy0, pw, (REAL)S(60)), StringAlignmentCenter);
            else {
                auto& v = g_artOpts[g_artKind];
                int cols = g_artKind == 0 ? 4 : g_artKind == 1 ? 2 : 3;
                REAL gap = (REAL)S(12), cw = (pw - S(40) - gap * (cols - 1)) / cols;
                REAL ch = g_artKind == 0 ? cw * 1.5f : g_artKind == 1 ? cw / 3.1f : cw * 0.45f;
                int rows = ((int)v.size() + cols - 1) / cols;
                g_artMax = std::max(0, (int)(rows * (ch + gap) - gh));
                g_artScroll = std::max(0, std::min(g_artScroll, g_artMax));
                GraphicsState gs = g.Save(); g.SetClip(RectF(px, gy0, pw, gh));
                for (int i = 0; i < (int)v.size(); i++) {
                    RectF r(px + S(20) + (i % cols) * (cw + gap), gy0 + (i / cols) * (ch + gap) - g_artScroll, cw, ch);
                    if (r.Y + r.Height < gy0 || r.Y > gy0 + gh) continue;
                    if (!v[i].tried) { v[i].tried = true; if (Image* im = LoadImg(v[i].thumb)) { v[i].bmp = new Bitmap(im->GetWidth(), im->GetHeight(), PixelFormat32bppPARGB); Graphics tg(v[i].bmp); tg.DrawImage(im, 0, 0, im->GetWidth(), im->GetHeight()); delete im; } }
                    bool hv = g_cz.hov == CZ_ART_ITEM0 + i;
                    SolidBrush cb(C(g_artKind == 2 ? 0x2a2b30 : 0x000000, g_artKind == 2 ? 255 : 80)); FillRound(g, &cb, r, (REAL)S(6));
                    if (v[i].bmp) { if (g_artKind == 2) g.DrawImage(v[i].bmp, Fit(v[i].bmp, RectF(r.X + S(8), r.Y + S(8), r.Width - S(16), r.Height - S(16)))); else DrawFill(g, v[i].bmp, r); }
                    if (hv) { Pen p(C(COL_ACCENT), (REAL)S(3)); GraphicsPath pp; RoundPath(pp, r, (REAL)S(6)); g.DrawPath(&p, &pp); }
                    int y0c = std::max((int)r.Y, (int)gy0), y1c = std::min((int)(r.Y + r.Height), (int)(gy0 + gh));
                    if (y1c > y0c) g_cz.hits.push_back({{(int)r.X, y0c, (int)(r.X + r.Width), y1c}, H_NONE, CZ_ART_ITEM0 + i, 0});
                }
                g.Restore(gs);
            }
        }
        if (g_padActive && g_cz.hov) for (auto& h : g_cz.hits) if (h.idx == g_cz.hov) { DrawFocusRing(g, h.r); break; }
    }
    BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
}
static void CzSave() {
    int gi = g_cz.gi;
    Game& g = g_games[gi];
    // name (stored as an override; empty = original)
    wstring v = GetText(g_cz.eName);
    if (!CleanName(v) || v == g.origName) { v = g.origName; CustSet(g.key, L"Name", L""); }
    else CustSet(g.key, L"Name", v);
    if (v != g.name) { EnterCriticalSection(&g_cs); g.name = v; LeaveCriticalSection(&g_cs); ResetCover(g); }
    // target / start in / launch options (non-Steam)
    if (!(g.steam || g.epic || g.child)) {
        wstring exe = GetText(g_cz.eExe), dir = GetText(g_cz.eDir), args = GetText(g_cz.eArgs);
        CleanName(dir);
        while (!exe.empty() && (iswspace(exe.back()) || exe.back() == L'"')) exe.pop_back();
        while (!exe.empty() && (iswspace(exe[0]) || exe[0] == L'"')) exe.erase(0, 1);
        if (!exe.empty() && (exe != g.exe || args != g.args || dir != g.workDir)) {
            WritePrivateProfileStringW(g.sec.c_str(), L"Exe", exe.c_str(), g_ini.c_str());
            WritePrivateProfileStringW(g.sec.c_str(), L"Args", args.empty() ? nullptr : args.c_str(), g_ini.c_str());
            WritePrivateProfileStringW(g.sec.c_str(), L"WorkDir", dir.empty() ? nullptr : dir.c_str(), g_ini.c_str());
            bool exeChanged = exe != g.exe;
            EnterCriticalSection(&g_cs);
            g.exe = exe; g.args = args; g.workDir = dir;
            g.dir = exe.substr(0, exe.find_last_of(L"\\/"));
            LeaveCriticalSection(&g_cs);
            if (exeChanged) ResetCover(g);   // the icon may be different
        }
    }
    // launch extras (all games)
    {
        auto keep = [&](const wchar_t* k, HWND e) { wstring v = GetText(e); while (!v.empty() && iswspace(v.back())) v.pop_back(); while (!v.empty() && iswspace(v[0])) v.erase(0, 1); CustSet(g.key, k, v); };
        if ((g.steam || g.epic || g.child)) keep(L"LaunchArgs", g_cz.eArgs);
        keep(L"RunBefore", g_cz.eBefore); keep(L"RunAfter", g_cz.eAfter); keep(L"CloseApps", g_cz.eClose);
        keep(L"SortAs", g_cz.eSort); g.sortName = CustStr(g.key, L"SortAs");
    }
    // artwork
    for (int k = 0; k < 3; k++) {
        if (!g_cz.pick[k].empty()) ApplyArtFile(gi, k, g_cz.pick[k], g_cz.wnd);
        else if (g_cz.reset[k] && CzIsCustom(k)) ResetArt(gi, k);
    }
    CzLogoSave();
    if (g_cz.phStyle != g.phStyle || g_cz.phHue != g.phHue) {   // the cover the launcher draws when there is no picture
        g.phStyle = g_cz.phStyle; CustSet(g.key, L"PhStyle", g.phStyle ? std::to_wstring(g.phStyle) : L"");
        g.phHue = g_cz.phHue; CustSet(g.key, L"PhHue", g.phHue >= 0 ? std::to_wstring(g.phHue) : L"");
        ResetCover(g);
    }
    if (!g.child) {   // launch profiles (last: new entries may be added to the game list)
        CzProfStore();
        for (auto& pr : g_cz.profs) if (pr.id.empty()) pr.id = NewProfileId(g_cz.profs);
        wstring key = g.key;
        SaveProfiles(key, g_cz.profs);
        CustSet(key, L"ActiveProfile", g_cz.pActive > 0 && g_cz.pActive <= (int)g_cz.profs.size() ? std::to_wstring(g_cz.pActive) : L"");
        BuildProfileGames();
    }
    g_logoFor = -1;
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void CzClose(int result) {
    OskClose();
    g_cz.result = result;
    EnableWindow(g_hwnd, TRUE);
    g_artCz = false; ArtFree();
    delete g_cz.lHero; delete g_cz.lLogo; g_cz.lHero = g_cz.lLogo = nullptr;
    DestroyWindow(g_cz.wnd);
}
static void CzInvalidate() { if (g_cz.wnd) InvalidateRect(g_cz.wnd, nullptr, FALSE); }
static void CzArtGot(int kind, const wstring& file) {
    if (!g_cz.wnd) return;
    g_cz.pick[kind] = file; g_cz.reset[kind] = false;
    CzPreview(kind);
    g_artCz = false; ArtFree(); g_cz.hov = 0;
    if (kind == 2) { g_cz.lw = -1; g_cz.lLogoFor.clear(); }
    CzLayoutEdits();
    CzInvalidate();
}
static void CzSgdbGot(int gi, const wstring* files) {
    if (!g_cz.wnd || gi != g_cz.gi) return;
    for (int k = 0; k < 3; k++) if (!files[k].empty()) { g_cz.pick[k] = files[k]; g_cz.reset[k] = false; if (k == 2) { g_cz.lw = -1; g_cz.lLogoFor.clear(); } CzPreview(k); }
    CzInvalidate();
}
static wstring CzEffPathFor(int k) { return g_cz.wnd ? CzEffPath(k) : L""; }
static void CzClick(int id) {
    if (id >= 900 && id <= 907) {   // text field: keyboard for the controller, caret for the mouse
        HWND e = id == 907 ? g_cz.eSort : id == 900 ? g_cz.eName : id == 901 ? g_cz.eExe : id == 902 ? g_cz.eDir : id == 903 ? g_cz.eArgs : id == 904 ? g_cz.eBefore : id == 905 ? g_cz.eAfter : g_cz.eClose;
        if (!e) return;
        if (g_padActive) OskOpen(e); else { SetFocus(e); SendMessageW(e, EM_SETSEL, 0, -1); }
        return;
    }
    static const wchar_t* pickTitles[] = {L"Choose a cover (portrait, ideal 600x900)", L"Choose a banner (wide, ideal 1920x620)", L"Choose a logo (transparent PNG works best)"};
    if (id >= CZ_CHG0 && id <= CZ_CHG2) {
        int k = id - CZ_CHG0;
        wstring src;
        if (!PickImage(pickTitles[k], src)) return;
        Image* t = LoadImg(src);
        if (!t) { Toast(L"This image can't be read.\nUse PNG, JPG, BMP or GIF (WebP is not supported).", 8000); return; }
        delete t;
        g_cz.pick[k] = src; g_cz.reset[k] = false;
        if (k == 2) { g_cz.lw = -1; g_cz.lLogoFor.clear(); }
        CzPreview(k);
    } else if (id >= CZ_RST0 && id <= CZ_RST2) {
        int k = id - CZ_RST0;
        g_cz.pick[k].clear(); g_cz.reset[k] = true;
        if (k == 2) { g_cz.lw = -1; g_cz.lLogoFor.clear(); }
        CzPreview(k);
    } else if (id == CZ_RESETALL) {
        SetWindowTextW(g_cz.eName, g_games[g_cz.gi].origName.c_str());
        SetWindowTextW(g_cz.eSort, L"");
        for (int k = 0; k < 3; k++) { g_cz.pick[k].clear(); g_cz.reset[k] = true; CzPreview(k); }
        g_cz.phStyle = 0; g_cz.phHue = -1;
        g_cz.lDefault = true; g_cz.lTouched = true; g_cz.lw = -1; g_cz.lLogoFor.clear();
    }
    else if (id >= CZ_TAB0 && id < CZ_TAB0 + 4) CzSetTab(id - CZ_TAB0);
    else if (id >= 910 && id <= 915) {
        HWND e = id == 910 ? g_cz.pName : id == 911 ? g_cz.pExe : id == 912 ? g_cz.pArgs : id == 913 ? g_cz.pDir : id == 914 ? g_cz.pBefore : g_cz.pAfter;
        if (g_padActive) OskOpen(e); else { SetFocus(e); SendMessageW(e, EM_SETSEL, 0, -1); }
    }
    else if (id >= CZ_PSEL0 && id < CZ_PSEL0 + 8) CzProfSelect(id - CZ_PSEL0);
    else if (id == CZ_PNEW && g_cz.profs.size() < 8) {
        CzProfStore();
        LProfile p; p.name = g_cz.profs.empty() ? L"Modded" : L"Profile " + std::to_wstring(g_cz.profs.size() + 1); p.id = NewProfileId(g_cz.profs);
        g_cz.profs.push_back(p);
        g_cz.psel = -1; CzProfSelect((int)g_cz.profs.size() - 1);
        SetFocus(g_cz.pName); SendMessageW(g_cz.pName, EM_SETSEL, 0, -1);
    }
    else if (id == CZ_PDEL && g_cz.psel >= 0) {
        int k = g_cz.psel;
        if (!DarkConfirm(L"Delete the launch profile \"" + g_cz.profs[k].name + L"\"?" + (g_cz.profs[k].split ? L"\n\nIts separate entry in the library goes too (its play time stays saved)." : L""), L"Delete")) return;
        g_cz.profs.erase(g_cz.profs.begin() + k);
        if (g_cz.pActive == k + 1) g_cz.pActive = 0; else if (g_cz.pActive > k + 1) g_cz.pActive--;
        g_cz.psel = -1; CzProfSelect(std::min(k, (int)g_cz.profs.size() - 1));
    }
    else if ((id == CZ_PUP || id == CZ_PDOWN) && g_cz.psel >= 0) {
        CzProfStore();
        int k = g_cz.psel, j = id == CZ_PUP ? k - 1 : k + 1;
        if (j < 0 || j >= (int)g_cz.profs.size()) return;
        std::swap(g_cz.profs[k], g_cz.profs[j]);
        if (g_cz.pActive == k + 1) g_cz.pActive = j + 1; else if (g_cz.pActive == j + 1) g_cz.pActive = k + 1;
        g_cz.psel = j; InvalidateRect(g_cz.wnd, nullptr, FALSE);
    }
    else if (id == CZ_PACT && g_cz.psel >= 0) { g_cz.pActive = g_cz.pActive == g_cz.psel + 1 ? 0 : g_cz.psel + 1; InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    else if (id == CZ_PSPLIT && g_cz.psel >= 0) { g_cz.profs[g_cz.psel].split = !g_cz.profs[g_cz.psel].split; InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    else if (id == CZ_PBROWSE && g_cz.psel >= 0) {
        wstring f;
        if (PickAnyFile(L"Program for this profile (mod loader, launcher, script...)", L"Programs\0*.exe;*.bat;*.cmd;*.lnk\0All files\0*.*\0", f)) { SetWindowTextW(g_cz.pExe, f.c_str()); InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    }
    else if (id == CZ_GEN) CzGenerateCover();
    else if (id >= CZ_PHS0 && id < CZ_PHS0 + 4) { g_cz.phStyle = id - CZ_PHS0; InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    else if (id >= CZ_PHH0 && id < CZ_PHH0 + 9) { g_cz.phHue = PH_HUES[id - CZ_PHH0]; InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    else if (id >= CZ_LANCH0 && id < CZ_LANCH0 + 9) { CzLogoPin(id - CZ_LANCH0); InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    else if (id == CZ_LDEF) { g_cz.lDefault = true; g_cz.lTouched = true; g_cz.lw = -1; CzLogoLoad(); InvalidateRect(g_cz.wnd, nullptr, FALSE); } else if (id == CZ_BROWSE) {
        wchar_t file[MAX_PATH]; wcsncpy(file, GetText(g_cz.eExe).c_str(), MAX_PATH - 1); file[MAX_PATH - 1] = 0;
        OPENFILENAMEW o{sizeof(o)};
        o.hwndOwner = g_cz.wnd;
        o.lpstrFilter = L"Programs\0*.exe;*.bat;*.cmd\0All files\0*.*\0";
        o.lpstrFile = file; o.nMaxFile = MAX_PATH;
        o.lpstrTitle = L"Choose the game's exe";
        o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&o)) SetWindowTextW(g_cz.eExe, file);
    } else if (id >= CZ_SGDB0 && id <= CZ_SGDB2) { ArtPickerOpenCz(g_cz.gi, id - CZ_SGDB0); g_cz.hov = 0; CzLayoutEdits(); }
    else if (id == CZ_AUTO) { SgdbDownload(g_cz.gi, 2); }
    else if (id == CZ_ART_CLOSE) { g_artCz = false; ArtFree(); g_cz.hov = 0; CzLayoutEdits(); InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    else if (id >= CZ_ART_TAB0 && id < CZ_ART_TAB0 + 3) { g_artKind = id - CZ_ART_TAB0; g_artScroll = 0; InvalidateRect(g_cz.wnd, nullptr, FALSE); }
    else if (id >= CZ_ART_ITEM0 && id < 9000 && g_artCz) ArtPick(id - CZ_ART_ITEM0);
    else if (id == CZ_SAVE) { CzSave(); CzClose(1); }
    else if (id == CZ_CANCEL) CzClose(2);
}
static LRESULT CALLBACK CzProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); CzPaint(dc); EndPaint(h, &ps); return 0; }
    case WM_TIMER: if (wp == 7) { InvalidateRect(h, nullptr, FALSE); if (CzAnimP() >= 1) KillTimer(h, 7); } return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, CR(COL_TEXT)); SetBkColor((HDC)wp, CR(COL_FIELD));
        return (LRESULT)g_editBrush;
    case WM_MOUSEMOVE: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; int id = 0;
        if (g_cz.ldrag == 1 && g_cz.lBanner.Width > 0) {   // dragging the logo (snaps to the middle)
            double nx = (p.x - g_cz.ldx - g_cz.lBanner.X) / g_cz.lBanner.Width, ny = (p.y - g_cz.ldy - g_cz.lBanner.Y) / g_cz.lBanner.Height;
            double cx = nx + g_cz.lw / 2; if (fabs(cx - 0.5) < 0.012 && GetKeyState(VK_MENU) >= 0) nx = 0.5 - g_cz.lw / 2;
            g_cz.lx = nx; g_cz.ly = ny; g_cz.lTouched = true; g_cz.lDefault = false;
            CzLogoClamp(); InvalidateRect(h, nullptr, FALSE); return 0;
        }
        if (g_cz.ldrag == 2 && g_cz.lTrack.Width > 0) {   // size slider
            double t = std::max(0.0, std::min(1.0, (double)((p.x - g_cz.lTrack.X) / g_cz.lTrack.Width))), cxF = g_cz.lx + g_cz.lw / 2, cyF = g_cz.ly;
            g_cz.lw = 0.05 + t * 0.9; g_cz.lx = cxF - g_cz.lw / 2; g_cz.ly = cyF; g_cz.lTouched = true; g_cz.lDefault = false;
            CzLogoClamp(); InvalidateRect(h, nullptr, FALSE); return 0;
        }
        for (auto& x : g_cz.hits) if (PtInRect(&x.r, p)) id = x.idx;
        if (id >= 9100 && id < 9103) id = 0;   // drop targets are not buttons
        if (id != g_cz.hov) { g_cz.hov = id; InvalidateRect(h, nullptr, FALSE); }
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: if (g_cz.hov) { g_cz.hov = 0; InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && g_cz.tab == 2 && !g_artCz) {
            POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
            if (g_cz.ldrag || g_cz.lRect.Contains((REAL)p.x, (REAL)p.y)) { SetCursor(LoadCursor(nullptr, IDC_SIZEALL)); return TRUE; }
        }
        if (LOWORD(lp) == HTCLIENT && g_cz.hov && g_cz.hov != CZ_LBANNER) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        break;
    case WM_MOUSEWHEEL:
        if (g_artCz) { g_artScroll = std::max(0, std::min(g_artMax, g_artScroll - GET_WHEEL_DELTA_WPARAM(wp) * S(110) / WHEEL_DELTA)); InvalidateRect(h, nullptr, FALSE); }
        else if (g_cz.tab == 2 && g_cz.lw > 0) {   // resize the logo around its middle
            double f = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1.06 : 1 / 1.06, cxF = g_cz.lx + g_cz.lw / 2;
            g_cz.lw *= f; g_cz.lx = cxF - g_cz.lw / 2; g_cz.lTouched = true; g_cz.lDefault = false;
            CzLogoClamp(); InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_DROPFILES: {   // a picture dropped on the cover / banner / logo box
        HDROP d = (HDROP)wp; wchar_t f[MAX_PATH] = L""; POINT pt; DragQueryPoint(d, &pt);
        DragQueryFileW(d, 0, f, MAX_PATH); DragFinish(d);
        int k = -1;
        for (auto& x : g_cz.hits) if (x.idx >= 9100 && x.idx < 9103 && PtInRect(&x.r, pt)) k = x.idx - 9100;
        if (k < 0 && g_cz.tab == 2 && g_cz.lBanner.Contains((REAL)pt.x, (REAL)pt.y)) k = g_cz.lRect.Contains((REAL)pt.x, (REAL)pt.y) ? 2 : 1;
        if (k < 0) { if (g_cz.tab != 1) CzSetTab(1); Toast(L"Drop the picture on the cover, banner or logo box", 3000); return 0; }
        Image* t = LoadImg(f);
        if (!t) { Toast(L"This image can't be read.\nUse PNG, JPG, BMP or GIF.", 6000); return 0; }
        delete t;
        g_cz.pick[k] = f; g_cz.reset[k] = false; if (k == 2) { g_cz.lw = -1; g_cz.lLogoFor.clear(); } CzPreview(k); InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && g_artCz) { CzClick(CZ_ART_CLOSE); return 0; }
        if (g_cz.tab == 2 && g_cz.lw > 0 && (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN)) {   // nudge the logo
            double st = (GetKeyState(VK_SHIFT) < 0 ? 10.0 : 1.0);
            if (wp == VK_LEFT) g_cz.lx -= st / g_cz.lBanner.Width; if (wp == VK_RIGHT) g_cz.lx += st / g_cz.lBanner.Width;
            if (wp == VK_UP) g_cz.ly -= st / g_cz.lBanner.Height; if (wp == VK_DOWN) g_cz.ly += st / g_cz.lBanner.Height;
            g_cz.lAnchor = -1; g_cz.lTouched = true; g_cz.lDefault = false; CzLogoClamp(); InvalidateRect(h, nullptr, FALSE); return 0;
        }
        break;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (g_cz.tab == 2 && !g_artCz) {
            if (g_cz.hov >= CZ_LANCH0 && g_cz.hov < CZ_LANCH0 + 9) { g_cz.down = g_cz.hov; return 0; }
            if (g_cz.hov == CZ_LSIZE) { g_cz.ldrag = 2; SetCapture(h); SendMessageW(h, WM_MOUSEMOVE, 0, lp); return 0; }
            if (g_cz.lRect.Contains((REAL)p.x, (REAL)p.y)) { g_cz.ldrag = 1; g_cz.ldx = p.x - g_cz.lRect.X; g_cz.ldy = p.y - g_cz.lRect.Y; g_cz.lAnchor = -1; SetCapture(h); return 0; }
        }
        g_cz.down = g_cz.hov; return 0;
    }
    case WM_LBUTTONUP:
        if (g_cz.ldrag) { g_cz.ldrag = 0; ReleaseCapture(); InvalidateRect(h, nullptr, FALSE); return 0; }
        if (g_cz.down && g_cz.down == g_cz.hov) { int id = g_cz.down; g_cz.down = 0; CzClick(id); } return 0;
    case WM_CLOSE: CzClose(2); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void CustomizeWindow(int gi) { CustomizeWindowTab(gi, 0); }
static void CustomizeWindowTab(int gi, int tab) {
    if (gi < 0 || gi >= (int)g_games.size()) return;
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc{}; wc.lpfnWndProc = CzProc; wc.hInstance = hi;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"GLCustomize";
        wc.hIcon = LoadIcon(hi, MAKEINTRESOURCE(1));
        RegisterClassW(&wc); reg = true;
    }
    Game& g = g_games[gi];
    g_cz = CzState();
    g_cz.gi = gi;
    g_cz.phStyle = g.phStyle; g_cz.phHue = g.phHue; g_cz.tab = tab;
    int w = CzW(), h = CzH();
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT rc{0, 0, w, h}; AdjustWindowRectEx(&rc, st, FALSE, WS_EX_DLGMODALFRAME);
    RECT pr; GetWindowRect(g_hwnd, &pr);
    if (IsIconic(g_hwnd) || !IsWindowVisible(g_hwnd)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &pr, 0);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    g_cz.wnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"GLCustomize", (L"Customize - " + g.name).c_str(), st,
                               pr.left + (pr.right - pr.left - ww) / 2, pr.top + (pr.bottom - pr.top - wh) / 2, ww, wh,
                               g_hwnd, nullptr, hi, nullptr);
    DragAcceptFiles(g_cz.wnd, TRUE);   // drop pictures on the artwork boxes
    DarkTitle(g_cz.wnd);
    auto edit = [&](const wstring& text, const wchar_t* cue) {
        HWND e = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 10, 10, g_cz.wnd, nullptr, hi, nullptr);
        SendMessageW(e, WM_SETFONT, (WPARAM)g_editFont, TRUE);
        SendMessageW(e, EM_SETCUEBANNER, TRUE, (LPARAM)cue);
        return e;
    };
    g_cz.eName = edit(g.name, g.origName.c_str());
    g_cz.eSort = edit(CustStr(g.key, L"SortAs"), L"Sort as, e.g. Witcher 3 (empty = by its name)");
    if (!g.steam && !g.child) {
        g_cz.eExe = edit(g.exe, L"Path to the game's exe");
        g_cz.eDir = edit(g.workDir, (L"Default: " + g.dir).c_str());
        g_cz.eArgs = edit(g.args, L"e.g. -windowed -nointro");
    } else g_cz.eArgs = edit(CustStr(g.key, L"LaunchArgs"), g.child ? L"Extra options, added after the profile's" : L"Extra options for Steam, e.g. -novid -fullscreen");
    g_cz.eBefore = edit(CustStr(g.key, L"RunBefore"), L"Before: command or program");
    g_cz.eAfter = edit(CustStr(g.key, L"RunAfter"), L"After: command or program");
    g_cz.eClose = edit(CustStr(g.key, L"CloseApps"), L"e.g. Discord, Spotify - closed while playing, reopened afterwards");
    g_cz.pName = edit(L"", L"e.g. Modded, Benchmark, Windowed");
    g_cz.pExe = edit(L"", (g.steam || g.epic) ? L"Empty = start through the store" : L"Empty = the game's own exe");
    g_cz.pArgs = edit(L"", L"e.g. -windowed -skipintro");
    g_cz.pDir = edit(L"", L"Folder to start in");
    g_cz.pBefore = edit(L"", L"Before: command or program");
    g_cz.pAfter = edit(L"", L"After: command or program");
    if (!g.child) {
        g_cz.profs = LoadProfiles(g.key); g_cz.pActive = ActiveProfile(g.key, (int)g_cz.profs.size());
        if (g_czNewProfile && g_cz.profs.size() < 8) { LProfile p; p.name = L"Modded"; p.id = NewProfileId(g_cz.profs); g_cz.profs.push_back(p); }
        if (!g_cz.profs.empty()) CzProfSelect(g_czNewProfile ? (int)g_cz.profs.size() - 1 : std::max(0, g_cz.pActive - 1));
    } else if (tab == 3) g_cz.tab = 0;
    g_czNewProfile = false;
    if (g_czPreKind >= 0 && g_czPreKind < 3 && !g_czPreFile.empty()) { g_cz.pick[g_czPreKind] = g_czPreFile; g_cz.reset[g_czPreKind] = false; }
    g_czPreKind = -1; g_czPreFile.clear();
    CzLayoutEdits();
    for (int k = 0; k < 3; k++) CzPreview(k);
    EnableWindow(g_hwnd, FALSE);
    ShowWindow(g_cz.wnd, SW_SHOW);
    if (g_cz.tab == 0) { SetFocus(g_cz.eName); SendMessageW(g_cz.eName, EM_SETSEL, 0, -1); }
    else if (g_cz.tab == 3 && g_cz.psel >= 0) { SetFocus(g_cz.pName); SendMessageW(g_cz.pName, EM_SETSEL, 0, -1); }
    else SetFocus(g_cz.wnd);
    MSG msg;
    while (g_cz.result == 0 && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && GetAncestor(msg.hwnd, GA_ROOT) == g_cz.wnd) { CzClose(2); continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && GetAncestor(msg.hwnd, GA_ROOT) == g_cz.wnd) { CzSave(); CzClose(1); continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0 && GetAncestor(msg.hwnd, GA_ROOT) == g_cz.wnd && !g_artCz) {   // Ctrl+Tab: next tab
            int n = CzTabN(), st = GetKeyState(VK_SHIFT) < 0 ? n - 1 : 1;
            int t = (g_cz.tab + st) % n;
            if (t == 2 && !Exists(CzEffPath(2))) t = (t + st) % n;
            CzSetTab(t); continue;
        }
        if (!IsDialogMessageW(g_cz.wnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    for (auto& p : g_cz.prev) { delete p; p = nullptr; }
    SetForegroundWindow(g_hwnd);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void RequestAchSums();
static void SetView(int mode, const wstring& col = L"") {
    if ((mode != g_viewMode || col != g_viewCol) && mode != V_FAV && mode != V_INSTALLED && g_flt) { g_flt = 0; SaveInt(L"Filters", 0); }   // filters belong to the view they were set in
    if (mode == V_FAV || mode == V_INSTALLED) {   // no own tabs any more: Library with that filter
        g_flt = 1 << (mode == V_FAV ? 6 : 0); SaveInt(L"Filters", g_flt); mode = V_ALL;
    }
    g_selSet.clear(); g_selAnchor = -1;
    static std::map<wstring, int> viewScroll;   // each view keeps its scroll position
    viewScroll[std::to_wstring(g_viewMode) + L":" + g_viewCol] = g_gridScroll;
    bool changed = mode != g_viewMode || col != g_viewCol;
    g_viewMode = mode; g_viewCol = col;
    { auto it = viewScroll.find(std::to_wstring(mode) + L":" + col); g_gridScroll = it != viewScroll.end() ? it->second : 0; g_gridPos = g_gridScroll; }
    if (changed) { g_pageAnimT = GetTickCount64(); Animate(); }
    if (mode == V_ACH) RequestAchSums();
    SaveStr(L"LastView", mode == V_HOME ? L"home" : mode == V_COLLECTIONS ? L"collections" : mode == V_FAV ? L"fav" : mode == V_INSTALLED ? L"installed" : mode == V_COL ? L"col:" + col : L"all");
    Refilter();
    ShowLibrary();
}
static void RenameCollection(const wstring& name);
static void DeleteCollection(const wstring& name);
static void ViewMenu(POINT screen) {
    HMENU m = CreatePopupMenu();
    int hiddenCount = 0;
    for (auto& g : g_games) if (!g.removed && g.hidden) hiddenCount++;
    AppendMenuW(m, MF_STRING | (g_viewMode == V_ALL ? MF_CHECKED : 0), M_V_ALL, L"All games");
    AppendMenuW(m, MF_STRING | (g_viewMode == V_COLLECTIONS ? MF_CHECKED : 0), M_V_COLS, L"Collections");
    AppendMenuW(m, MF_STRING | (g_viewMode == V_FAV ? MF_CHECKED : 0), M_V_FAV, L"Favorites");
    AppendMenuW(m, MF_STRING | (g_viewMode == V_INSTALLED ? MF_CHECKED : 0), M_V_INST, L"Installed");
    if (!g_collections.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    for (int i = 0; i < (int)g_collections.size(); i++)
        AppendMenuW(m, MF_STRING | (g_viewMode == V_COL && !_wcsicmp(g_viewCol.c_str(), g_collections[i].c_str()) ? MF_CHECKED : 0),
                    M_VCOL0 + i, g_collections[i].c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_viewMode == V_HIDDEN ? MF_CHECKED : 0), M_V_HIDDEN, (L"Hidden games (" + std::to_wstring(hiddenCount) + L")").c_str());
    if (!g_problems.empty()) AppendMenuW(m, MF_STRING | (g_viewMode == V_PROBLEMS ? MF_CHECKED : 0), M_V_PROBLEMS, (L"Problems (" + std::to_wstring(g_problems.size()) + L")").c_str());
    if (g_viewMode == V_COL) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, M_V_RENAMECOL, L"Rename this collection...");
        AppendMenuW(m, MF_STRING, M_V_DELCOL, L"Delete this collection...");
    }
    int cmd = DarkMenu(m, screen.x, screen.y, false);
    DestroyMenu(m);
    if (cmd == M_V_ALL) SetView(V_ALL);
    else if (cmd == M_V_COLS) SetView(V_COLLECTIONS);
    else if (cmd == M_V_FAV) SetView(V_FAV);
    else if (cmd == M_V_INST) SetView(V_INSTALLED);
    else if (cmd == M_V_NOTINST) SetView(V_NOTINST);
    else if (cmd == M_V_HIDDEN) SetView(V_HIDDEN);
    else if (cmd == M_V_PROBLEMS) SetView(V_PROBLEMS);
    else if (cmd >= M_VCOL0 && cmd < M_VCOL0 + (int)g_collections.size()) SetView(V_COL, g_collections[cmd - M_VCOL0]);
    else if (cmd == M_V_RENAMECOL) RenameCollection(g_viewCol);
    else if (cmd == M_V_DELCOL) DeleteCollection(g_viewCol);
}
static void SetSort(int v) {
    g_sort = v;
    WritePrivateProfileStringW(L"Launcher", L"SortBy", g_sort == 1 ? L"lastplayed" : g_sort == 2 ? L"playtime" : g_sort == 3 ? L"size" : g_sort == 4 ? L"added" : L"name", g_ini.c_str());
    g_gridScroll = 0;
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SortMenu(POINT screen) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (g_sort == 0 ? MF_CHECKED : 0), M_S_NAME, L"Name");
    AppendMenuW(m, MF_STRING | (g_sort == 1 ? MF_CHECKED : 0), M_S_LAST, L"Last played");
    AppendMenuW(m, MF_STRING | (g_sort == 2 ? MF_CHECKED : 0), M_S_TIME, L"Play time");
    int cmd = DarkMenu(m, screen.x, screen.y, false);
    DestroyMenu(m);
    if (cmd < M_S_NAME || cmd > M_S_TIME) return;
    g_sort = cmd - M_S_NAME;
    WritePrivateProfileStringW(L"Launcher", L"SortBy", g_sort == 1 ? L"lastplayed" : g_sort == 2 ? L"playtime" : L"name", g_ini.c_str());
    g_gridScroll = 0;
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// ---- adding games (drag & drop or menu)
static wstring VersionName(const wstring& exe) {
    DWORD dummy, sz = GetFileVersionInfoSizeW(exe.c_str(), &dummy);
    if (!sz) return L"";
    vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(exe.c_str(), 0, sz, buf.data())) return L"";
    struct LangCp { WORD lang, cp; } *tr = nullptr; UINT n = 0;
    if (!VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &n) || n < sizeof(LangCp)) return L"";
    for (const wchar_t* field : {L"FileDescription", L"ProductName"}) {
        wchar_t q[128]; swprintf(q, 128, L"\\StringFileInfo\\%04x%04x\\%ls", tr[0].lang, tr[0].cp, field);
        wchar_t* v = nullptr; UINT len = 0;
        if (VerQueryValueW(buf.data(), q, (void**)&v, &len) && v && len > 1) {
            wstring r(v);
            if (CleanName(r)) return r;
        }
    }
    return L"";
}
static bool ResolveShortcut(const wstring& lnk, wstring& target, wstring& args) {
    IShellLinkW* sl = nullptr; bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
            if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
                wchar_t t[MAX_PATH] = L"", a[1024] = L"";
                if (SUCCEEDED(sl->GetPath(t, MAX_PATH, nullptr, 0)) && t[0]) {
                    sl->GetArguments(a, 1024);
                    target = t; args = a; ok = true;
                }
            }
            pf->Release();
        }
        sl->Release();
    }
    return ok;
}
static void AddGame(wstring path) {
    wstring args, ext = Lower(path.substr(path.find_last_of(L'.') + 1));
    if (ext == L"lnk") {
        if (!ResolveShortcut(path, path, args)) { Toast(L"This shortcut can't be read.", 8000); return; }
        ext = Lower(path.substr(path.find_last_of(L'.') + 1));
    }
    if (ext != L"exe" && ext != L"bat" && ext != L"cmd") {
        Toast((L"Only .exe files and shortcuts to them can be added:\n" + path), 8000);
        return;
    }
    for (int i = 0; i < (int)g_games.size(); i++)
        if (!g_games[i].removed && !_wcsicmp(g_games[i].exe.c_str(), path.c_str()) && g_games[i].args == args) { ShowGame(i); return; }
    if (g_games.size() >= g_games.capacity()) { Toast(L"Please restart the launcher before adding more games.", 8000); return; }
    wchar_t sec[16] = L"";
    for (int i = 1; i <= MAX_CUSTOM; i++) {
        wsprintfW(sec, L"Game%d", i);
        if (IniStr(sec, L"Exe").empty()) break;
        sec[0] = 0;
    }
    if (!sec[0]) { Toast(L"The library is full (200 added games).", 8000); return; }

    wstring name = VersionName(path);
    if (name.empty()) {
        size_t a = path.find_last_of(L"\\/") + 1, b = path.find_last_of(L'.');
        name = path.substr(a, b - a);
    }
    if (!InputBox(L"Add game", L"Name for " + path.substr(path.find_last_of(L"\\/") + 1) + L":", name) || !CleanName(name)) return;
    WritePrivateProfileStringW(sec, L"Name", name.c_str(), g_ini.c_str());
    WritePrivateProfileStringW(sec, L"Exe", path.c_str(), g_ini.c_str());
    if (!args.empty()) WritePrivateProfileStringW(sec, L"Args", args.c_str(), g_ini.c_str());
    Game g;
    if (!LoadCustomSection(sec, g)) return;
    CustDropSection(g.key);   // clear leftovers of an old entry
    CustSet(g.key, L"Added", std::to_wstring((long long)time(nullptr)));
    ApplyCustom(g);
    EnterCriticalSection(&g_cs);
    g_games.push_back(g);   // capacity was reserved, so the loader thread's view stays valid
    LeaveCriticalSection(&g_cs);
    Refilter();
    ShowGame((int)g_games.size() - 1);
}
static int AddGameQuiet(const wstring& exe, const wstring& name, const wstring& args, const wstring& dir) {   // no questions (imports)
    if (g_games.size() >= g_games.capacity()) return -1;
    wchar_t sec[16] = L"";
    for (int i = 1; i <= MAX_CUSTOM; i++) { wsprintfW(sec, L"Game%d", i); if (IniStr(sec, L"Exe").empty()) break; sec[0] = 0; }
    if (!sec[0]) { Toast(L"The library is full (200 added games).", 8000); return -1; }
    wstring nm = name; if (!CleanName(nm)) return -1;
    WritePrivateProfileStringW(sec, L"Name", nm.c_str(), g_ini.c_str());
    WritePrivateProfileStringW(sec, L"Exe", exe.c_str(), g_ini.c_str());
    if (!args.empty()) WritePrivateProfileStringW(sec, L"Args", args.c_str(), g_ini.c_str());
    if (!dir.empty()) WritePrivateProfileStringW(sec, L"WorkDir", dir.c_str(), g_ini.c_str());
    Game g;
    if (!LoadCustomSection(sec, g)) return -1;
    CustDropSection(g.key);
    CustSet(g.key, L"Added", std::to_wstring((long long)time(nullptr)));
    ApplyCustom(g);
    EnterCriticalSection(&g_cs);
    g_games.push_back(g);
    LeaveCriticalSection(&g_cs);
    return (int)g_games.size() - 1;
}
static void AddGameDialog() {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW o{sizeof(o)};
    o.hwndOwner = g_hwnd;
    o.lpstrFilter = L"Programs and shortcuts\0*.exe;*.lnk;*.bat;*.cmd\0All files\0*.*\0";
    o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrTitle = L"Add game";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NODEREFERENCELINKS;
    if (GetOpenFileNameW(&o)) AddGame(file);
}

static void DarkTitle(HWND h);
static void ApplyTheme(const wchar_t* name) {
    if (!name) return;
    WritePrivateProfileStringW(L"Launcher", L"Theme", name, g_ini.c_str());
    for (const wchar_t* k : {L"Accent", L"Background", L"Sidebar", L"TextColor"}) WritePrivateProfileStringW(L"Launcher", k, nullptr, g_ini.c_str());   // a theme starts fresh
    LoadTheme();
    DeleteObject(g_editBrush); g_editBrush = CreateSolidBrush(CR(COL_FIELD));
    EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs);
    InterlockedIncrement(&g_gen);                       // placeholder covers use theme colours
    delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1;
    g_bgW = 0;
    DarkTitle(g_hwnd);
    InvalidateRect(g_edit, nullptr, TRUE);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SettingsWindow(int page);
static void StInvalidate();
// ---- export / import of the [Launcher] options (without keys and per-PC values)
static bool SettingPrivate(const wstring& k) {
    for (const wchar_t* p : {L"SteamApiKey", L"SteamGridDBKey", L"DiscordAppId", L"LastGame", L"LastScroll", L"LastView", L"RecentSearches", L"Width", L"Height", L"Maximized"})
        if (!_wcsicmp(k.c_str(), p)) return true;
    return k.rfind(L"Monitor_", 0) == 0 || k.rfind(L"NoAsk_", 0) == 0;
}
static void CopySettings(const wstring& from, const wstring& to) {
    vector<wchar_t> buf(1 << 16);
    DWORD n = GetPrivateProfileSectionW(L"Launcher", buf.data(), (DWORD)buf.size(), from.c_str());
    for (DWORD a = 0; a < n;) {
        wstring line = buf.data() + a; a += (DWORD)line.size() + 1;
        size_t eq = line.find(L'='); if (eq == wstring::npos) continue;
        wstring k = line.substr(0, eq), v = line.substr(eq + 1);
        if (!SettingPrivate(k)) WritePrivateProfileStringW(L"Launcher", k.c_str(), v.c_str(), to.c_str());
    }
}
static void ExportSettings() {
    wchar_t file[MAX_PATH] = L"DieselLauncher-settings.ini";
    OPENFILENAMEW o{sizeof(o)}; o.hwndOwner = GetForegroundWindow(); o.lpstrFilter = L"Settings (*.ini)\0*.ini\0"; o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrDefExt = L"ini"; o.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&o)) return;
    DeleteFileW(file);
    CopySettings(g_ini, file);
    Toast(L"Settings exported", 3000);
}
static void ImportSettings() {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW o{sizeof(o)}; o.hwndOwner = GetForegroundWindow(); o.lpstrFilter = L"Settings (*.ini)\0*.ini\0"; o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    CopySettings(file, g_ini);
    Toast(L"Settings imported - restart the launcher to apply all of them", 6000);
}
// ---- colour editor helpers
static int g_ceTarget = 0;   // 0 accent, 1 background, 2 sidebar, 3 text
static const wchar_t* CE_KEYS[4] = {L"Accent", L"Background", L"Sidebar", L"TextColor"};
static int Lum(DWORD c) { return (int)(0.299 * ((c >> 16) & 255) + 0.587 * ((c >> 8) & 255) + 0.114 * (c & 255)); }
static DWORD CeColor(int k) { return k == 0 ? COL_ACCENT : k == 1 ? COL_PAGE : k == 2 ? COL_SIDE : COL_TEXT; }
static void RgbToHsv(DWORD c, double& h, double& s, double& v) {
    double r = ((c >> 16) & 255) / 255.0, g = ((c >> 8) & 255) / 255.0, b = (c & 255) / 255.0;
    double mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b)), d = mx - mn;
    v = mx; s = mx > 0 ? d / mx : 0; h = 0;
    if (d > 0) { if (mx == r) h = 60 * fmod((g - b) / d, 6.0); else if (mx == g) h = 60 * ((b - r) / d + 2); else h = 60 * ((r - g) / d + 4); }
    if (h < 0) h += 360;
}
static DWORD HsvToRgb(double h, double s, double v) {
    double c = v * s, x = c * (1 - fabs(fmod(h / 60.0, 2) - 1)), m = v - c, r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; } else if (h < 120) { r = x; g = c; } else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; } else if (h < 300) { r = x; b = c; } else { r = c; b = x; }
    auto q = [](double t) { return (DWORD)std::max(0.0, std::min(255.0, t * 255 + 0.5)); };
    return (q(r + m) << 16) | (q(g + m) << 8) | q(b + m);
}
static void ColoursChanged(bool covers = true) {
    LoadTheme();
    DeleteObject(g_editBrush); g_editBrush = CreateSolidBrush(CR(COL_FIELD));
    if (covers) { EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen); }
    delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1;
    g_bgW = 0;
    InvalidateRect(g_edit, nullptr, TRUE);
    InvalidateRect(g_hwnd, nullptr, FALSE);
    StInvalidate();
}
static void CeSet(int part, double val) {   // part 0 hue (0..359), 1 saturation, 2 brightness (0..1)
    double h, s, v; RgbToHsv(CeColor(g_ceTarget), h, s, v);
    if (part == 0) h = val; else if (part == 1) s = val; else v = val;
    wchar_t hx[16]; swprintf(hx, 16, L"#%06X", (unsigned)HsvToRgb(h, s, v));
    WritePrivateProfileStringW(L"Launcher", CE_KEYS[g_ceTarget], hx, g_ini.c_str());
    ColoursChanged(false);   // covers catch up when you let go
}
static void CeReset() {
    for (auto k : CE_KEYS) WritePrivateProfileStringW(L"Launcher", k, nullptr, g_ini.c_str());
    ColoursChanged();
}
// re-read everything that can change outside the launcher: installs, downloads, play time, owned games, covers, achievements
static void RefreshLibrary() {
    g_mf.clear();               // re-parse every app manifest
    PollSteam();
    LoadSteamPlaytime();
    StartOwnedFetch();          // newly bought games (needs the Web API key)
    for (auto& kv : g_ach) if (kv.second.state != 1) kv.second.fetched = 0;   // achievements reload when a game page is opened
    EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs);
    InterlockedIncrement(&g_gen);   // reload covers from disk (new artwork)
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    Snd(SND_CLICK);
    Toast(L"Library refreshed", 2500);
    if (!(g_animOff & AN_EMBLEM) && g_animMode) { g_embSpinStart = GetTickCount64(); Animate(); }
}
static void SettingsMenu(POINT screen) {   // everything else lives in the Settings window
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, M_OPEN_INI + 100, (L"Settings..." + KeyHint(L"Settings")).c_str());
    AppendMenuW(m, MF_STRING, M_ADDGAME, (L"Add game..." + KeyHint(L"AddGame")).c_str());
    AppendMenuW(m, MF_STRING, M_REFRESH + 300, (L"Refresh library" + KeyHint(L"Refresh")).c_str());
    AppendMenuW(m, MF_STRING, M_REFRESH + 301, ((g_collapsed ? L"Show sidebar" : L"Hide sidebar") + KeyHint(L"Sidebar")).c_str());
    AppendMenuW(m, MF_STRING, M_REFRESH + 303, (L"Big Picture" + KeyHint(L"BigPicture")).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, M_OPEN_INI + 101, L"Exit");
    int cmd = DarkMenu(m, screen.x, screen.y, true);
    DestroyMenu(m);
    if (cmd == M_OPEN_INI + 100) SettingsWindow(-1);
    else if (cmd == M_ADDGAME) AddGameDialog();
    else if (cmd == M_REFRESH + 300) RefreshLibrary();
    else if (cmd == M_REFRESH + 301) ToggleSidebar();
    else if (cmd == M_REFRESH + 302) ToggleMini();
    else if (cmd == M_REFRESH + 303) ToggleBigPicture();
    else if (cmd == M_OPEN_INI + 101) { g_quitting = true; PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
}
