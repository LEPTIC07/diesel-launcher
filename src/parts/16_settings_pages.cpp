// Diesel Launcher - style gallery, settings pages and their actions
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---- style gallery: ready-made combinations of theme, look, layout, background and sounds
struct StyleDef {
    const wchar_t* name; const wchar_t* desc;
    int theme; DWORD accent;            // accent 0 = the theme's own
    int corners, aspect, tile, page, play, rows, anim, font;
    int bg, dim, blur, gap; bool lift, box, sideCov; int snd;
    wstring accentStr, bgImg;           // only for the undo snapshot
};
static int ThemeIdx(const wchar_t* id) { for (int i = 0; i < THEME_COUNT; i++) if (!wcscmp(THEMES[i].id, id)) return i; return 0; }
static const StyleDef STYLES[] = {
    {L"Steam Classic",   L"Familiar blue Steam look, portrait covers",       ThemeIdx(L"steam"),    0,        1, 0, 0, 0, 0, 1, 2, 0, 0, 65, 4, 20, true,  true,  true,  0},
    {L"Midnight Minimal",L"Pure black, square corners, quick and quiet",     ThemeIdx(L"midnight"), 0,        0, 0, 0, 2, 1, 0, 1, 0, 0, 65, 4, 12, false, false, false, 0},
    {L"Diesel Garage",   L"Amber on black, last game behind, diesel sounds", ThemeIdx(L"diesel"),   0,        1, 0, 0, 1, 1, 1, 2, 1, 2, 72, 6, 20, true,  true,  true,  2},
    {L"Couch Console",   L"Wide banner art, big rows, slow smooth motion",   ThemeIdx(L"ocean"),    0,        2, 2, 1, 1, 1, 2, 3, 1, 2, 60, 8, 28, true,  true,  true,  0},
    {L"Synthwave Arcade",L"Neon pink, square covers, retro bleeps",          ThemeIdx(L"synthwave"),0,        2, 1, 0, 1, 1, 1, 2, 4, 2, 58, 5, 18, true,  true,  true,  1},
    {L"Nord Clean",      L"Soft arctic colors, covers with names",          ThemeIdx(L"nord"),     0,        2, 0, 1, 0, 1, 1, 2, 0, 0, 65, 4, 22, true,  false, true,  0},
    {L"Power List",      L"Everything as a list, compact, no animations",    ThemeIdx(L"graphite"), 0,        0, 0, 2, 2, 2, 0, 0, 2, 0, 65, 4, 12, false, false, false, 0},
    {L"Forest Calm",     L"Deep greens, round corners, relaxed pace",        ThemeIdx(L"forest"),   0,        2, 0, 0, 1, 0, 1, 3, 3, 2, 70, 7, 24, true,  true,  true,  0},
};
static const int STYLE_COUNT = sizeof(STYLES) / sizeof(STYLES[0]);
static bool g_styleHasUndo = false; static StyleDef g_styleUndo;
static StyleDef CurrentStyle() {
    StyleDef d{}; d.theme = ThemeIndex(); d.accentStr = IniStr(L"Launcher", L"Accent");
    d.corners = g_roundMode; d.aspect = g_coverAspect; d.tile = g_tileStyle; d.page = g_pageStyle; d.play = g_playCol; d.rows = g_sideRowMode; d.anim = g_animMode;
    d.font = 0; for (int i = 0; i < 5; i++) if (g_fontName == FONT_CHOICES[i]) d.font = i;
    d.bg = g_bgMode; d.bgImg = g_bgImage; d.dim = g_bgDim; d.blur = g_bgBlur; d.gap = g_gapPx;
    d.lift = g_hoverLift; d.box = g_hoverBox; d.sideCov = g_sideCovers; d.snd = g_sndPack;
    return d;
}
static void StClick(int id);
static void ApplyStyle(const StyleDef& d, bool keepUndo) {
    if (keepUndo && !g_styleHasUndo) { g_styleUndo = CurrentStyle(); g_styleHasUndo = true; }
    ApplyTheme(THEMES[d.theme].id);   // also clears the colour editor's own colours
    if (d.accent) { wchar_t b[16]; swprintf(b, 16, L"%06X", (unsigned)(d.accent & 0xffffff)); SaveStr(L"Accent", b); }
    else if (!d.accentStr.empty()) SaveStr(L"Accent", d.accentStr);
    ColoursChanged();
    StClick(ST_RND0 + d.corners); StClick(ST_ASP0 + d.aspect); StClick(ST_TILE0 + d.tile); StClick(ST_PAGE0 + d.page);
    StClick(ST_PLC0 + d.play); StClick(ST_SRH0 + d.rows); StClick(ST_ANI0 + d.anim);
    if (g_fontName != FONT_CHOICES[d.font]) StClick(ST_FONT0 + d.font);
    if (d.bg == 1 && !d.bgImg.empty()) { g_bgImage = d.bgImg; g_bgMode = 1; SaveStr(L"BackgroundMode", L"image"); }
    else { g_bgMode = d.bg == 1 ? 0 : d.bg; SaveStr(L"BackgroundMode", g_bgMode == 2 ? L"lastplayed" : L"theme"); }
    g_bgDim = d.dim; SaveInt(L"BackgroundDim", d.dim); g_bgBlur = d.blur; SaveInt(L"BackgroundBlur", d.blur);
    g_gapPx = d.gap; SaveInt(L"CoverSpacing", d.gap);
    g_hoverLift = d.lift; SaveInt(L"HoverLift", d.lift); g_hoverBox = d.box; SaveInt(L"HoverNameBox", d.box);
    g_sideCovers = d.sideCov; SaveInt(L"SidebarCovers", d.sideCov);
    if (g_sndPack != d.snd) { g_sndPack = d.snd; SaveStr(L"SoundStyle", d.snd == 1 ? L"retro" : d.snd == 2 ? L"diesel" : L"soft"); BuildSounds(); }
    g_bgW = 0; g_lastGap = -1; g_gridScroll = 0; g_gridPos = 0;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
// small picture of what a style looks like
static void DrawStylePreview(Graphics& g, RectF r, const StyleDef& d) {
    const ThemeDef& t = THEMES[d.theme];
    DWORD acc = d.accent ? d.accent : t.accent;
    int keepRound = g_roundMode; g_roundMode = d.corners;
    GraphicsPath clip; RoundPath(clip, r, (REAL)S(6));
    GraphicsState st = g.Save(); g.SetClip(&clip, CombineModeIntersect);
    LinearGradientBrush mbg(PointF(0, r.Y), PointF(0, r.Y + r.Height + 1), C(t.mainTop), C(t.mainBot)); g.FillRectangle(&mbg, r); mbg.SetWrapMode(WrapModeTileFlipXY);
    if (d.bg == 2) {   // "last played" background: a soft glow of colour behind the covers
        GraphicsPath gp; RectF e(r.X + r.Width * 0.35f, r.Y - r.Height * 0.3f, r.Width * 0.8f, r.Height * 0.9f); gp.AddEllipse(e);
        PathGradientBrush pb(&gp); pb.SetCenterColor(C(acc, (BYTE)(255 - d.dim * 2.2))); int n = 1; Color tr = C(acc, 0); pb.SetSurroundColors(&tr, &n);
        g.FillPath(&pb, &gp);
    }
    REAL tb = r.Height * 0.09f, sw = r.Width * 0.24f;
    SolidBrush tbb(C(t.title)); g.FillRectangle(&tbb, RectF(r.X, r.Y, r.Width, tb));
    SolidBrush acb(C(acc)); g.FillEllipse(&acb, RectF(r.X + S(5), r.Y + tb / 2 - S(2.5), (REAL)S(5), (REAL)S(5)));
    SolidBrush sb(C(t.side)); g.FillRectangle(&sb, RectF(r.X, r.Y + tb, sw, r.Height - tb));
    REAL rh = r.Height * (d.rows == 0 ? 0.075f : d.rows == 2 ? 0.13f : 0.1f);
    for (int i = 0; i < 8; i++) {
        REAL yy = r.Y + tb + S(6) + i * (rh + S(2)); if (yy + rh > r.Y + r.Height) break;
        if (i == 1) { SolidBrush selb(C(t.sideSel)); g.FillRectangle(&selb, RectF(r.X, yy, sw, rh)); }
        if (d.sideCov) { SolidBrush cb(C(Shade(t.sideSel, 18))); g.FillRectangle(&cb, RectF(r.X + S(5), yy + rh * 0.15f, rh * 0.7f, rh * 0.7f)); }
        SolidBrush lb(C(t.dim, 150)); g.FillRectangle(&lb, RectF(r.X + S(5) + (d.sideCov ? rh : 0), yy + rh * 0.4f, sw * 0.5f, rh * 0.2f));
    }
    REAL mx = r.X + sw + S(8), mw = r.X + r.Width - S(8) - mx, my = r.Y + tb + S(8);
    SolidBrush pill(C(acc)); FillRound(g, &pill, RectF(mx, my, mw * 0.22f, (REAL)S(5)), (REAL)S(2.5));
    my += S(12);
    DWORD cov[5] = {Shade(acc, -40), Shade(t.sideSel, 30), Shade(acc, -70), Shade(t.sideSel, 50), Shade(acc, -20)};
    if (d.tile == 2) {   // list view
        for (int i = 0; i < 6; i++) {
            REAL yy = my + i * S(11); if (yy + S(9) > r.Y + r.Height) break;
            SolidBrush rb(C(i == 0 ? t.sideSel : Shade(t.page, 10))); FillRound(g, &rb, RectF(mx, yy, mw, (REAL)S(9)), (REAL)S(3));
            SolidBrush cb(C(cov[i % 5])); g.FillRectangle(&cb, RectF(mx + S(2), yy + S(1.5), (REAL)S(10), (REAL)S(6)));
            SolidBrush lb(C(t.text, 140)); g.FillRectangle(&lb, RectF(mx + S(16), yy + S(3.5), mw * 0.4f, (REAL)S(2)));
        }
    } else {
        int n = d.aspect == 2 ? 3 : 4; REAL gap = d.gap * 0.18f * (REAL)g_scale + S(2);
        REAL cw = (mw - gap * (n - 1)) / n, ch = cw * (d.aspect == 0 ? 1.5f : d.aspect == 1 ? 1.f : 0.47f);
        for (int i = 0; i < n * 3; i++) {
            REAL cx = mx + (i % n) * (cw + gap), cy = my + (i / n) * (ch + gap + (d.tile == 1 ? S(7) : 0));
            if (cy > r.Y + r.Height) break;
            if (d.lift && i == 1) cy -= S(2);
            LinearGradientBrush cb(PointF(0, cy), PointF(0, cy + ch + 1), C(Shade(cov[i % 5], 25)), C(cov[i % 5])); cb.SetWrapMode(WrapModeTileFlipXY);
            FillRound(g, &cb, RectF(cx, cy, cw, ch), (REAL)S(3));
            if (i == 1) { Pen hp(C(acc), (REAL)S(1.5)); GraphicsPath hpth; RoundPath(hpth, RectF(cx, cy, cw, ch), (REAL)S(3)); g.DrawPath(&hp, &hpth); }
            if (d.tile == 1) { SolidBrush lb(C(t.text, 140)); g.FillRectangle(&lb, RectF(cx, cy + ch + S(2.5), cw * 0.7f, (REAL)S(2))); }
        }
    }
    g.Restore(st);
    g_roundMode = keepRound;
}
static void StPaint(HDC hdc) {
    RECT cr; GetClientRect(g_st.wnd, &cr);
    int W = cr.right, H = cr.bottom;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
    HGDIOBJ old = SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g_st.hits.clear(); g_st.tracks.clear();
        // navigation
        int nw = S(200);
        SolidBrush side(C(COL_SIDE)); g.FillRectangle(&side, 0, 0, nw, H);
        LinearGradientBrush main(PointF(0, 0), PointF(0, (REAL)H + 1), C(COL_MAIN_TOP), C(COL_MAIN_BOT)); main.SetWrapMode(WrapModeTileFlipXY);
        g.FillRectangle(&main, nw, 0, W - nw, H);
        RectF mb; StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.MeasureString(L"DIESEL", -1, fTitle, PointF(0, 0), &nsf, &mb);
        DrawText(g, L"DIESEL", fTitle, C(COL_ACCENT), RectF((REAL)S(20), (REAL)S(18), mb.Width + S(4), (REAL)S(22)));
        DrawText(g, L"SETTINGS", fTitle, C(0xffffff), RectF(S(20) + mb.Width + S(1), (REAL)S(18), (REAL)S(120), (REAL)S(22)));
        {   // search field (the edit control sits on it)
            RectF sr((REAL)S(10), (REAL)S(58), (REAL)(nw - S(20)), (REAL)S(34));
            SolidBrush fb(C(COL_FIELD)); FillRound(g, &fb, sr, (REAL)S(17));
            Pen mp(C(COL_DIM), (REAL)std::max(1.0, S(1.6) * 1.0));
            g.DrawEllipse(&mp, sr.X + S(12), sr.Y + S(10), (REAL)S(9), (REAL)S(9));
            g.DrawLine(&mp, sr.X + S(20), sr.Y + S(18), sr.X + S(24), sr.Y + S(22));
        }
        if (IsThemePage(g_st.page)) g_stThemeSub = g_st.page;
        for (int k = 0; k < ST_NAV_N; k++) {
            const StNav& n = ST_NAVS[k];
            int target = n.first == 12 ? g_stThemeSub : n.first;
            RectF r((REAL)S(10), (REAL)(S(104) + k * S(40)), (REAL)(nw - S(20)), (REAL)S(34));
            bool on = n.first == 12 ? IsThemePage(g_st.page) : g_st.page == n.first, hov = g_st.hov == 1000 + target && !on;
            if (k == 4 || k == 6) { Pen sp(C(0xffffff, 14), 1); g.DrawLine(&sp, r.X + S(8), r.Y - S(4), r.X + r.Width - S(8), r.Y - S(4)); }   // groups
            if (on) {
                SolidBrush b(C(COL_ACCENT, 48)); FillRound(g, &b, r, (REAL)S(5));
                SolidBrush bar(C(COL_ACCENT)); FillRound(g, &bar, RectF(r.X, r.Y + S(8), (REAL)S(3), r.Height - S(16)), (REAL)S(1.5));
            } else if (hov) { SolidBrush b(C(0xffffff, 16)); FillRound(g, &b, r, (REAL)S(5)); }
            DrawText(g, n.name, fItem, C(on || hov ? 0xffffff : COL_TEXT), RectF(r.X + S(16), r.Y, r.Width - S(20), r.Height));
            StHit(r, 1000 + target);
        }
        // page content
        REAL x = (REAL)(nw + S(32)), y = (REAL)S(22), w = (REAL)(W - nw - S(64));
        if (IsThemePage(g_st.page)) {   // Themes: one section, with tabs for its parts
            DrawText(g, L"Appearance", fHead, C(0xffffff), RectF(x, y, w, (REAL)S(30)));
            REAL tx = x, ty = y + S(42);
            StringFormat tsf; tsf.SetFormatFlags(StringFormatFlagsNoWrap);
            for (int k = 0; k < 5; k++) {
                RectF mb2; g.MeasureString(THEME_SUB_NAMES[k], -1, fInfo, PointF(0, 0), &tsf, &mb2);
                RectF r(tx, ty, mb2.Width + S(28), (REAL)S(30));
                bool on = g_st.page == THEME_SUB[k], hv = g_st.hov == 1000 + THEME_SUB[k];
                if (on) { SolidBrush b(C(COL_ACCENT, 230)); FillRound(g, &b, r, r.Height / 2); }
                else if (hv) { SolidBrush b(C(0xffffff, 26)); FillRound(g, &b, r, r.Height / 2); }
                DrawText(g, THEME_SUB_NAMES[k], fInfo, C(on || hv ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
                if (!on) StHit(r, 1000 + THEME_SUB[k]);
                tx += r.Width + S(6);
            }
            y += S(92);
        } else {
            DrawText(g, ST_PAGES[g_st.page], fHead, C(0xffffff), RectF(x, y, w, (REAL)S(30)));
            y += S(48);
        }
        g_st.clipT = (int)y - S(10); g_st.clipB = H - S(66); g_st.clipL = (int)x - S(12);
        g.SetClip(RectF((REAL)g_st.clipL, (REAL)g_st.clipT, (REAL)(W - g_st.clipL), (REAL)(g_st.clipB - g_st.clipT)));
        y -= g_st.scroll;
        float stp = StAnimP(); y += S(16) * (1 - stp);
        int ti = ThemeIndex();
        switch (g_st.page) {
        case 0: {   // Theme
            StLabel(g, L"THEME", x, y); y += S(24);
            REAL cw = (w - S(12) * 3) / 4, chh = (REAL)S(70);
            for (int i = 0; i < THEME_COUNT; i++) {
                const ThemeDef& d = THEMES[i];
                RectF r(x + (i % 4) * (cw + S(12)), y + (i / 4) * (chh + S(12)), cw, chh);
                GraphicsPath p; RoundPath(p, r, (REAL)S(6));
                GraphicsState st = g.Save();
                g.SetClip(&p, CombineModeIntersect);
                LinearGradientBrush mbg(PointF(0, r.Y), PointF(0, r.Y + r.Height + 1), C(d.mainTop), C(d.mainBot)); mbg.SetWrapMode(WrapModeTileFlipXY);
                g.FillRectangle(&mbg, r);
                SolidBrush sb(C(d.side)); g.FillRectangle(&sb, RectF(r.X, r.Y, r.Width * 0.28f, r.Height));
                SolidBrush tb(C(d.title)); g.FillRectangle(&tb, RectF(r.X, r.Y, r.Width, (REAL)S(10)));
                SolidBrush ab(C(d.accent)); FillRound(g, &ab, RectF(r.X + r.Width * 0.36f, r.Y + S(20), r.Width * 0.3f, (REAL)S(6)), (REAL)S(3));
                SolidBrush c1(C(d.sideSel)); g.FillRectangle(&c1, RectF(r.X + r.Width * 0.36f, r.Y + S(32), (REAL)S(14), (REAL)S(20)));
                g.FillRectangle(&c1, RectF(r.X + r.Width * 0.36f + S(18), r.Y + S(32), (REAL)S(14), (REAL)S(20)));
                g.Restore(st);
                DrawText(g, d.name, fLabel, C(d.text), RectF(r.X + r.Width * 0.36f + S(38), r.Y + S(30), r.Width * 0.64f - S(40), (REAL)S(24)));
                bool on = i == ti, hov = g_st.hov == ST_THEME + i;
                Pen frame(on ? C(COL_ACCENT) : C(0xffffff, hov ? 90 : 28), (REAL)(on ? S(2.5) : 1));
                g.DrawPath(&frame, &p);
                StHit(r, ST_THEME + i);
            }
            y += ((THEME_COUNT + 3) / 4) * (chh + S(12)) + S(14);
            StLabel(g, L"ACCENT COLOR", x, y); y += S(26);
            DWORD cur; bool custom = IniColor(L"Accent", cur);
            REAL sw = (REAL)S(28), sx = x;
            auto swatch = [&](int id, DWORD col, bool sel, int kind) {   // kind 0 colour, 1 theme default, 2 custom
                RectF r(sx, y, sw, sw);
                bool hov = g_st.hov == id;
                if (sel || hov) { Pen ring(C(sel ? 0xffffff : 0xffffff, sel ? 230 : 110), (REAL)S(2)); RectF rr = r; rr.Inflate((REAL)S(3), (REAL)S(3)); g.DrawEllipse(&ring, rr); }
                if (kind == 2) {
                    Pen pp(C(COL_TEXT), (REAL)S(1.5)); pp.SetDashStyle(DashStyleDot); g.DrawEllipse(&pp, r);
                    Pen plus(C(COL_TEXT), (REAL)S(2));
                    g.DrawLine(&plus, r.X + sw / 2, r.Y + S(8), r.X + sw / 2, r.Y + sw - S(8));
                    g.DrawLine(&plus, r.X + S(8), r.Y + sw / 2, r.X + sw - S(8), r.Y + sw / 2);
                } else {
                    SolidBrush b(C(col)); g.FillEllipse(&b, r);
                    if (kind == 1) DrawText(g, L"A", fLabel, C(0xffffff), r, StringAlignmentCenter);
                }
                StHit(r, id);
                sx += sw + S(14);
            };
            swatch(ST_ACC_DEF, THEMES[ti].accent, !custom, 1);
            sx += S(10);
            bool anyPreset = false;
            for (int i = 0; i < 10; i++) { bool sel = custom && cur == ACCENTS[i]; anyPreset |= sel; swatch(ST_ACC0 + i, ACCENTS[i], sel, 0); }
            sx += S(10);
            swatch(ST_ACC_CUSTOM, custom && !anyPreset ? cur : 0, custom && !anyPreset, 2);
            y += sw + S(34);
            static const wchar_t* tn[4] = {L"Accent", L"Background", L"Sidebar", L"Text"};
            StLabel(g, L"EDIT THE COLORS", x, y); y += S(26);
            StSeg(g, x, y, ST_CE0, {tn[0], tn[1], tn[2], tn[3]}, g_ceTarget);
            y += S(56);
            double hh, ss, vv; RgbToHsv(CeColor(g_ceTarget), hh, ss, vv);
            StSliderRow(g, x, y, w, L"Hue", L"", ST_SL_HUE, 0, 359, (int)hh, std::to_wstring((int)hh) + L"°");
            StSliderRow(g, x, y, w, L"Saturation", L"", ST_SL_SAT, 0, 100, (int)(ss * 100 + 0.5), std::to_wstring((int)(ss * 100 + 0.5)) + L" %");
            StSliderRow(g, x, y, w, L"Brightness", L"", ST_SL_VAL, 0, 100, (int)(vv * 100 + 0.5), std::to_wstring((int)(vv * 100 + 0.5)) + L" %");
            StLabel(g, L"PREVIEW", x, y); y += S(28);
            for (int k = 0; k < 4; k++) {
                RectF sw(x + k * S(150), y, (REAL)S(136), (REAL)S(56));
                SolidBrush sb(C(CeColor(k))); FillRound(g, &sb, sw, (REAL)S(8));
                if (k == g_ceTarget) { Pen p(C(0xffffff), (REAL)S(2)); GraphicsPath pp; RoundPath(pp, sw, (REAL)S(8)); g.DrawPath(&p, &pp); }
                wchar_t hx[16]; swprintf(hx, 16, L"#%06X", (unsigned)CeColor(k));
                DrawText(g, tn[k], fLabel, C(Lum(CeColor(k)) > 150 ? 0x000000 : 0xffffff, 200), RectF(sw.X + S(10), sw.Y + S(6), sw.Width, (REAL)S(18)));
                DrawText(g, hx, fInfo, C(Lum(CeColor(k)) > 150 ? 0x000000 : 0xffffff, 200), RectF(sw.X + S(10), sw.Y + S(28), sw.Width, (REAL)S(20)));
            }
            y += S(76);
            DrawText(g, L"Changes show right away. Picking a theme above starts fresh.", fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(22)));
            y += S(36);
            StBtn(g, RectF(x, y, (REAL)S(190), (REAL)S(34)), L"Reset to the theme", ST_B_CRESET);
            y += S(44);
            break;
        }
        case 1: {   // Background
            StLabel(g, L"LIBRARY BACKGROUND", x, y); y += S(26);
            StSeg(g, x, y, ST_BG0, {L"Theme colors", L"Own image", L"Last played game"}, g_bgMode);
            y += S(52);
            if (g_bgMode == 1) {
                wstring fn = g_bgImage.empty() ? L"No image chosen" : g_bgImage.substr(g_bgImage.find_last_of(L"\\/") + 1);
                StBtn(g, RectF(x, y, (REAL)S(150), (REAL)S(32)), L"Choose image...", ST_BG_PICK);
                DrawText(g, fn, fInfo, C(COL_DIM), RectF(x + S(166), y, w - S(166), (REAL)S(32)));
                y += S(52);
            } else if (g_bgMode == 2) {
                int lp = LastPlayedGame();
                DrawText(g, lp >= 0 ? L"Now showing: " + g_games[lp].name : wstring(L"No game played yet"), fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(24)));
                y += S(40);
            }
            bool en = g_bgMode != 0;
            StSliderRow(g, x, y, w, L"Darken", L"How dark the picture is behind your games", ST_SL_DIM, 0, 95, g_bgDim, std::to_wstring(g_bgDim) + L" %", en);
            StSliderRow(g, x, y, w, L"Blur", L"Soften the picture", ST_SL_BLUR, 0, 10, g_bgBlur, std::to_wstring(g_bgBlur), en);
            DrawText(g, L"PNG, JPG, BMP or GIF. Wide pictures (16:9) look best.", fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(20)));
            break;
        }
        case 2: {   // Library: covers, sorting, sidebar, top bar
            StLabel(g, L"LIBRARY VIEW", x, y); y += S(26);
            StSeg(g, x, y, ST_TILE0, {L"Covers", L"Covers + names", L"List"}, g_tileStyle);
            y += S(52);
            StSliderRow(g, x, y, w, L"Games per row", L"Covers grow to fill the width", ST_SL_ROW, ROW_MIN, ROW_MAX, g_perRow, std::to_wstring(g_perRow));
            StSliderRow(g, x, y, w, L"Cover spacing", L"Space between covers", ST_SL_GAP, 4, 48, g_gapPx, std::to_wstring(g_gapPx) + L" px");
            StLabel(g, L"DEFAULT SORT", x, y + S(4));
            StSeg(g, x + S(280), y - S(2), ST_SORT0, {L"Name", L"Last played", L"Play time"}, g_sort);
            y += S(50);
            StLabel(g, L"OPEN AT START", x, y); y += S(26);
            { static const int ord[6] = {0, 5, 1, 2, 3, 4}; int sel = 0; for (int k = 0; k < 6; k++) if (ord[k] == g_startView) sel = k;
              StSeg(g, x, y, ST_START0, {L"Last used", L"Home", L"All games", L"Collections", L"Favorites", L"Installed"}, sel); }
            y += S(52);
            StLabel(g, L"CLICK ON A COVER", x, y); y += S(26);
            StSeg(g, x, y, ST_CLK0, {L"Open the game page", L"Start the game"}, g_clickPlay ? 1 : 0); y += S(56);
            StLabel(g, L"COVERS", x, y); y += S(26);
            StToggleRow(g, x, y, w, L"Lift covers on hover", L"Covers rise slightly under the mouse", ST_T_LIFT, g_hoverLift);
            StToggleRow(g, x, y, w, L"Name box on hover", L"Accent-colored box with the game name below the cover", ST_T_BOX, g_hoverBox);
            StToggleRow(g, x, y, w, L"Cover badges", L"Download progress, update and not-installed marks on covers", ST_T_BADGES, g_badges);
            StToggleRow(g, x, y, w, L"Status icons on covers", L"Playing / Completed / Backlog / Abandoned marks", ST_T_STATUSB, g_statusBadges);
            StToggleRow(g, x, y, w, L"Size on covers", L"A small label with the size on every installed game's cover", ST_T_SIZECOV, g_sizeOnCovers);
            y += S(6);
            StLabel(g, L"SIDEBAR", x, y); y += S(26);
            StToggleRow(g, x, y, w, L"Hide sidebar", L"Same as the menu button", ST_T_HIDESIDE, g_collapsed);
            StToggleRow(g, x, y, w, L"Covers in sidebar", L"Small pictures next to the game names", ST_T_SIDECOV, g_sideCovers);
            StSliderRow(g, x, y, w, L"Sidebar width", L"Room for longer game names", ST_SL_SIDEW, 200, 400, g_sideW, std::to_wstring(g_sideW) + L" px");
            StLabel(g, L"SIDEBAR ROWS", x, y); y += S(26);
            StSeg(g, x, y, ST_SRH0, {L"Compact", L"Normal", L"Large"}, g_sideRowMode); y += S(58);
            StLabel(g, L"TOP BAR", x, y); y += S(26);
            StToggleRow(g, x, y, w, L"Compact tabs", L"Show only the selected tab until you point at it", ST_T_COMPACT, g_tabsCompact);
            StToggleRow(g, x, y, w, L"Game count in the title bar", L"\"331 games\" next to the name", ST_T_COUNT, g_titleCount);
            StToggleRow(g, x, y, w, L"Back / forward buttons", L"Arrows in the title bar (mouse buttons 4 / 5 always work)", ST_T_NAVBTN, g_navBtns);
            break;
        }
        case 3: {   // General
            StLabel(g, L"AFTER STARTING A GAME", x, y); y += S(26);
            StSeg(g, x, y, ST_LAUNCH0, {L"Do nothing", L"Minimize", L"Close"}, g_onLaunch);
            y += S(52);
            StToggleRow(g, x, y, w, L"Bring the launcher back", L"Restore the window when the game closes", ST_T_RESTORE, g_restoreAfter);
            StToggleRow(g, x, y, w, L"Launch splash", L"Full-screen banner and logo while a game is starting", ST_T_SPLASH, g_splashOn);
            y += S(6);
            {
                StLabel(g, L"WINDOW SIZE", x, y); y += S(26);
                int ws = 4;
                for (int k = 0; k < 4; k++) if (g_winW == WIN_PRESETS[k][0] && g_winH == WIN_PRESETS[k][1]) ws = k;
                wstring cur = L"Custom (" + std::to_wstring(g_winW) + L" x " + std::to_wstring(g_winH) + L")";
                StSeg(g, x, y, ST_WIN0, {L"1280 x 720", L"1600 x 900", L"1920 x 1080", L"2560 x 1440", ws == 4 ? cur.c_str() : L"Custom..."}, ws);
                y += S(52);
            }
            StToggleRow(g, x, y, w, L"Start maximized", L"Open full-size", ST_T_MAX, IniInt(L"Launcher", L"Maximized", 0) != 0);
            StToggleRow(g, x, y, w, L"Start with Windows", L"Open Diesel Launcher when you sign in", ST_T_AUTO, AutostartOn());
            StToggleRow(g, x, y, w, L"Minimize to tray", L"Minimizing hides the window; the icon next to the clock brings it back", ST_T_TRAYMIN, g_trayMin);
            StToggleRow(g, x, y, w, L"Close to tray", L"The X keeps the launcher running in the tray (Exit in the gear menu quits)", ST_T_TRAYCLOSE, g_trayClose);
            StToggleRow(g, x, y, w, L"Ask before closing, removing or resetting", L"Turn on again to bring back questions you answered with \"don't ask again\"", ST_T_ASK, AskOn());
            break;
        }
        case 4: {   // Sound
            StToggleRow(g, x, y, w, L"Sound effects", L"Short sounds for hovering, clicking and starting games", ST_T_SND, g_sndOn);
            bool en = g_sndOn;
            StSliderRow(g, x, y, w, L"Volume", L"", ST_SL_VOL, 0, 100, g_sndVol, std::to_wstring(g_sndVol) + L" %", en);
            StLabel(g, L"SOUND STYLE", x, y + S(4));
            StSeg(g, x + S(280), y - S(2), ST_PACK0, {L"Soft", L"Retro", L"Diesel"}, g_sndPack);
            y += S(52);
            StToggleRow(g, x, y, w, L"Hover sounds", L"A light tick when moving over covers", ST_T_SNDHOVER, g_sndHover);
            StToggleRow(g, x, y, w, L"Click sounds", L"Buttons, menus and opening game pages", ST_T_SNDCLICK, g_sndClick);
            StToggleRow(g, x, y, w, L"Launch sound", L"Plays when a game starts", ST_T_SNDLAUNCH, g_sndLaunch);
            StBtn(g, RectF(x, y, (REAL)S(150), (REAL)S(34)), L"Play test sound", ST_B_TEST, false, en);
            y += S(56);
            StLabel(g, L"OWN SOUNDS (.WAV) - SAVED WITH YOUR THEME", x, y); y += S(30);
            static const wchar_t* sn[4] = {L"Hover", L"Click", L"Back", L"Game start"};
            for (int k = 0; k < 4; k++) {
                wstring f = IniStr(L"Launcher", SND_KEYS[k]);
                DrawText(g, sn[k], fItem, C(COL_TEXT), RectF(x, y, (REAL)S(110), (REAL)S(34)));
                wstring fn = f.empty() ? L"Built-in (" + wstring(g_sndPack == 1 ? L"Retro" : g_sndPack == 2 ? L"Diesel" : L"Soft") + L")" : f.substr(f.find_last_of(L"\\/") + 1);
                DrawText(g, fn, fInfo, C(f.empty() ? COL_DIM : COL_ACCENT), RectF(x + S(110), y, w - S(110) - S(310), (REAL)S(34)));
                StBtn(g, RectF(x + w - S(300), y, (REAL)S(110), (REAL)S(32)), L"Choose...", ST_SNDF0 + k);
                StBtn(g, RectF(x + w - S(182), y, (REAL)S(86), (REAL)S(32)), L"Built-in", ST_SNDR0 + k, false, !f.empty());
                StBtn(g, RectF(x + w - S(88), y, (REAL)S(88), (REAL)S(32)), L"Play", ST_SNDP0 + k, false, en);
                y += S(42);
            }
            break;
        }
        case 5: {   // Import: Steam, Epic Games, GOG
            StLabel(g, L"STEAM", x, y); y += S(28);
            wstring status = g_steam.empty() ? L"Steam was not found on this PC" :
                     !g_apiKey.empty() && !g_steamErr.empty() ? L"Not working - see below" :
                             g_apiKey.empty() ? L"Not connected - add a Web API key to see games you own but have not installed" :
                             g_ownedCount >= 0 ? L"Connected - " + std::to_wstring(g_ownedCount) + L" games owned" : wstring(L"Connected");
            DrawText(g, status, fItem, C(g_apiKey.empty() ? COL_DIM : g_steamErr.empty() ? 0x8ed629 : 0xe0a030), RectF(x, y, w, (REAL)S(24)));
            y += S(30);
            if (!g_steamErr.empty()) {
                SolidBrush eb(C(0xe0433b, 40));
                RectF er(x, y, w, (REAL)S(52));
                FillRound(g, &eb, er, (REAL)S(6));
                DrawText(g, g_steamErr, fInfo, C(0xffd0cc), RectF(er.X + S(12), er.Y, er.Width - S(24), er.Height), StringAlignmentNear, StringAlignmentCenter, true);
                y += S(62);
            } else y += S(10);
            StBtn(g, RectF(x, y, (REAL)S(190), (REAL)S(34)), g_apiKey.empty() ? L"Enter Web API key..." : L"Change Web API key...", ST_B_KEY, true, !g_steam.empty());
            StBtn(g, RectF(x + S(202), y, (REAL)S(160), (REAL)S(34)), L"Get a key", ST_B_GETKEY);
            StBtn(g, RectF(x + S(374), y, (REAL)S(150), (REAL)S(34)), L"Refresh games", ST_B_REFRESH, false, !g_apiKey.empty());
            StBtn(g, RectF(x + S(536), y, (REAL)S(120), (REAL)S(34)), L"Remove key", ST_B_DELKEY, false, !g_apiKey.empty());
            y += S(60);
            StToggleRow(g, x, y, w, L"Show uninstalled Steam games", L"Owned games appear dimmed with an Install button", ST_T_UNINST, g_showUninstalled);
            StToggleRow(g, x, y, w, L"Show Steam games", L"Takes effect after restarting the launcher", ST_T_STEAM, IniInt(L"Launcher", L"ShowSteamGames", 1) != 0);
            y += S(10);
            {
                int ne = 0, ng = 0; for (auto& gm : g_games) if (!gm.removed) { ne += gm.epic; ng += CustStr(gm.key, L"Source") == L"GOG"; }
                StLabel(g, L"EPIC GAMES", x, y); y += S(28);
                DrawText(g, ne ? std::to_wstring(ne) + L" installed Epic games found" : wstring(L"No installed Epic games found"), fItem, C(ne ? 0x8ed629 : COL_DIM), RectF(x, y, w, (REAL)S(24)));
                y += S(30);
                StToggleRow(g, x, y, w, L"Show Epic Games", L"Installed games from the Epic Games Launcher (takes effect after a restart)", ST_T_EPIC, IniInt(L"Launcher", L"ShowEpicGames", 1) != 0);
                y += S(10);
                StLabel(g, L"GOG", x, y); y += S(28);
                static vector<GogGame> gog; static ULONGLONG gogT = 0;
                if (GetTickCount64() - gogT > 5000) { gog = FindGogGames(); gogT = GetTickCount64(); }
                int fresh = 0; for (auto& gg : gog) if (!InLibraryExe(gg.exe)) fresh++;
                wstring gs = gog.empty() ? L"No GOG games found on this PC (GOG Galaxy or GOG installers)" :
                             std::to_wstring(gog.size()) + L" GOG games installed  \u00b7  " + (fresh ? std::to_wstring(fresh) + L" not in your library yet" : wstring(L"all in your library"));
                DrawText(g, gs, fItem, C(gog.empty() ? COL_DIM : 0x8ed629), RectF(x, y, w, (REAL)S(24)));
                y += S(34);
                StBtn(g, RectF(x, y, (REAL)S(220), (REAL)S(34)), (fresh ? L"Import " + std::to_wstring(fresh) + L" GOG game" + (fresh == 1 ? L"" : L"s") : wstring(L"Import GOG games")).c_str(), ST_B_GOGIMP, true, fresh > 0);
                y += S(42);
                DrawText(g, L"Imported games start their exe directly and get covers from SteamGridDB when you have a key.", fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(20)));
                y += S(40);
                {   // EA app and Ubisoft Connect: same idea as GOG
                    static vector<GogGame> ea, ubi; static ULONGLONG t2 = 0;
                    if (GetTickCount64() - t2 > 5000) { ea = FindEaGames(); ubi = FindUbiGames(); t2 = GetTickCount64(); }
                    auto section = [&](const wchar_t* label, const vector<GogGame>& lst, const wchar_t* store, int btn, const wchar_t* note) {
                        StLabel(g, label, x, y); y += S(28);
                        int fr = 0; for (auto& gg : lst) if (!InLibraryExe(gg.exe)) fr++;
                        wstring st = lst.empty() ? wstring(L"No ") + store + L" games found on this PC" :
                                     std::to_wstring(lst.size()) + L" " + store + L" games installed  \u00b7  " + (fr ? std::to_wstring(fr) + L" not in your library yet" : wstring(L"all in your library"));
                        DrawText(g, st, fItem, C(lst.empty() ? COL_DIM : 0x8ed629), RectF(x, y, w, (REAL)S(24)));
                        y += S(34);
                        wstring bt = fr ? L"Import " + std::to_wstring(fr) + L" " + store + L" game" + (fr == 1 ? L"" : L"s") : wstring(L"Import ") + store + L" games";
                        StBtn(g, RectF(x, y, (REAL)S(240), (REAL)S(34)), bt.c_str(), btn, true, fr > 0);
                        y += S(42);
                        DrawText(g, note, fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(20)));
                        y += S(40);
                    };
                    section(L"EA APP", ea, L"EA", ST_B_EAIMP, L"Found through Windows' list of installed programs (publisher Electronic Arts). The EA app may open when a game starts.");
                    section(L"UBISOFT CONNECT", ubi, L"Ubisoft", ST_B_UBIIMP, L"Found through Ubisoft Connect's install list. Ubisoft Connect may open when a game starts.");
                }
                {
                    StLabel(g, L"VORTEX (MOD MANAGER)", x, y); y += S(28);
                    static wstring vx; static ULONGLONG vxT = 0;
                    if (GetTickCount64() - vxT > 5000) { vx = VortexExe(); vxT = GetTickCount64(); }
                    bool data = Exists(VortexData());
                    DrawText(g, !vx.empty() ? L"Vortex is installed" : data ? L"Vortex data found (the program was not found)" : L"Vortex was not found on this PC", fItem, C(vx.empty() && !data ? COL_DIM : 0x8ed629), RectF(x, y, w, (REAL)S(24)));
                    y += S(34);
                    StBtn(g, RectF(x, y, (REAL)S(240), (REAL)S(34)), g_vxBusy ? L"Reading Vortex..." : L"Import Vortex profiles", ST_B_VORTEX, true, (!vx.empty() || data) && !g_vxBusy);
                    y += S(42);
                    const wchar_t* vt = L"Every Vortex profile becomes a launch profile of its game (it opens Vortex with that profile, which deploys its mods). "
                                        L"A script extender (SKSE, F4SE...) in the game folder becomes a \"Modded\" profile, and Vortex is added to the game's tools.";
                    RectF need; g.MeasureString(vt, -1, fInfo, RectF(0, 0, w, (REAL)S(400)), &need);
                    DrawText(g, vt, fInfo, C(COL_DIM), RectF(x, y, w, need.Height + S(4)), StringAlignmentNear, StringAlignmentNear, true);
                    y += need.Height + S(20);
                }
                {
                    StLabel(g, L"PLAY TIME FROM OTHER LAUNCHERS", x, y); y += S(28);
                    static bool gx = false, ix = false; static ULONGLONG t3 = 0;
                    if (GetTickCount64() - t3 > 5000) { gx = Exists(GalaxyDb()); ix = Exists(ItchDb()); t3 = GetTickCount64(); }
                    wstring st = gx && ix ? L"GOG Galaxy and itch found" : gx ? L"GOG Galaxy found" : ix ? L"itch found" : L"Neither GOG Galaxy nor itch found on this PC";
                    DrawText(g, st, fItem, C(gx || ix ? 0x8ed629 : COL_DIM), RectF(x, y, w, (REAL)S(24)));
                    y += S(34);
                    StBtn(g, RectF(x, y, (REAL)S(240), (REAL)S(34)), L"Import play time now", ST_B_PTIMP, true, gx || ix);
                    y += S(46);
                    StToggleRow(g, x, y, w, L"Import play time at every start", L"Takes the higher value per game, so nothing is counted twice", ST_T_PTAUTO, IniInt(L"Launcher", L"ImportPlaytime", 0) != 0);
                    const wchar_t* pt = L"Read from GOG Galaxy 2.0 (its own games and the ones it tracks from other stores) and the itch app. "
                                        L"Epic, EA app and Ubisoft Connect do not keep play time on this PC. Steam's play time is always used.";
                    RectF need; g.MeasureString(pt, -1, fInfo, RectF(0, 0, w, (REAL)S(400)), &need);
                    DrawText(g, pt, fInfo, C(COL_DIM), RectF(x, y - S(6), w, need.Height + S(4)), StringAlignmentNear, StringAlignmentNear, true);
                    y += need.Height + S(16);
                }
                StLabel(g, L"ARTWORK (STEAMGRIDDB)", x, y); y += S(28);
                bool hasKey = !IniStr(L"Launcher", L"SteamGridDBKey").empty();
                DrawText(g, hasKey ? L"API key saved" : L"No API key yet (free: steamgriddb.com > Preferences > API)", fItem, C(hasKey ? 0x8ed629 : COL_DIM), RectF(x, y, w - S(330), (REAL)S(34)));
                StBtn(g, RectF(x + w - S(320), y, (REAL)S(170), (REAL)S(34)), hasKey ? L"Change key..." : L"Enter key...", ST_B_SGKEY);
                StBtn(g, RectF(x + w - S(140), y, (REAL)S(140), (REAL)S(34)), L"Remove key", ST_B_SGDEL, false, hasKey);
                y += S(46);
                StToggleRow(g, x, y, w, L"Download missing artwork automatically", L"Games without cover, banner or logo get them from SteamGridDB (each game is looked up once)", ST_T_AUTOART, IniInt(L"Launcher", L"AutoArtwork", 0) != 0);
                (void)ng;
            }
            break;
        }
        case 15: {   // Plugins
            {
                const wchar_t* intro = L"Plugins add actions to a game's menu (right-click > Plugins) or run before and after a game - for example a save backup, a mod manager or a fix. "
                                       L"Each plugin is a small .ini file in the plugins folder; README.txt there explains the format.";
                RectF need; g.MeasureString(intro, -1, fInfo, RectF(0, 0, w, (REAL)S(400)), &need);
                DrawText(g, intro, fInfo, C(COL_DIM), RectF(x, y, w, need.Height + S(4)), StringAlignmentNear, StringAlignmentNear, true);
                y += need.Height + S(18);
            }
            StBtn(g, RectF(x, y, (REAL)S(200), (REAL)S(34)), L"Open plugins folder", ST_B_PLUGDIR, true);
            StBtn(g, RectF(x + S(212), y, (REAL)S(170), (REAL)S(34)), L"Reload plugins", ST_B_PLUGLOAD);
            y += S(54);
            StLabel(g, (L"INSTALLED (" + std::to_wstring(g_plugins.size()) + L")").c_str(), x, y); y += S(28);
            if (g_plugins.empty()) { DrawText(g, L"No plugins yet.", fItem, C(COL_DIM), RectF(x, y, w, (REAL)S(24))); y += S(40); }
            for (int i = 0; i < (int)g_plugins.size() && i < 100; i++) {
                const Plugin& pl = g_plugins[i];
                int nm = 0, nb = 0, na = 0; for (auto& a : pl.acts) (a.when == L"menu" ? nm : a.when == L"before" ? nb : na)++;
                wstring title = pl.name + (pl.version.empty() ? L"" : L"  v" + pl.version) + (pl.author.empty() ? L"" : L"  \u00b7  by " + pl.author);
                wstring acts = std::to_wstring(nm) + L" menu \u00b7 " + std::to_wstring(nb) + L" before \u00b7 " + std::to_wstring(na) + L" after";
                wstring sub = pl.desc.empty() ? acts : pl.desc;
                StToggleRow(g, x, y, w, title.c_str(), sub.c_str(), ST_PLUG0 + i, pl.on);
                if (!pl.desc.empty()) { DrawText(g, acts, fLabel, C(COL_DIM), RectF(x, y - S(12), w - S(60), (REAL)S(16))); y += S(10); }
            }
            break;
        }
        case 8: {   // Notifications
            StToggleRow(g, x, y, w, L"Messages in the title bar", L"Short notes like \"Added to Favorites\" (undo messages always show)", ST_T_TOASTS, g_toastsOn);
            StToggleRow(g, x, y, w, L"Bell and message list", L"Keeps every message so you can read it later", ST_T_BELL, g_bellOn);
            StToggleRow(g, x, y, w, L"Download and update messages", L"Tell me when Steam finished installing or updating a game", ST_T_NOTIFDL, g_notifDl);
            StToggleRow(g, x, y, w, L"Sound with messages", L"A short click when a message appears", ST_T_NOTIFSND, g_notifSound);
            y += S(8);
            StLabel(g, L"DISCORD", x, y); y += S(26);
            StToggleRow(g, x, y, w, L"Show what you play on Discord", L"\"Playing <game> via Diesel Launcher\" while a game runs (Discord must be open)", ST_T_DISCORD, g_discordOn);
            {
                wstring id = IniStr(L"Launcher", L"DiscordAppId");
                wstring t = id.empty() ? L"Needs an application ID: discord.com/developers > New Application > copy the Application ID." : L"Application ID: " + id;
                DrawText(g, t, fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(22)));
                y += S(30);
                StBtn(g, RectF(x, y, (REAL)S(230), (REAL)S(34)), L"Set application ID...", ST_B_DCID);
            }
            break;
        }
        case 9: {   // Look
            StLabel(g, L"FONT", x, y); y += S(26);
            {
                int fs = 0; for (int k = 0; k < 5; k++) if (g_fontName == FONT_CHOICES[k]) fs = k;
                StSeg(g, x, y, ST_FONT0, {FONT_CHOICES[0], FONT_CHOICES[1], FONT_CHOICES[2], FONT_CHOICES[3], FONT_CHOICES[4]}, fs);
            }
            y += S(56);
            {
                REAL ry = y;
                StRowText(g, L"UI size", g_uiPending != g_uiScale ? L"Press Apply to use the new size" : L"Text and layout scale", x, ry, (REAL)S(260));
                StSlider(g, x + S(280), ry + S(6), w - S(280) - S(230), ST_SL_UI, 80, 140, g_uiPending, std::to_wstring(g_uiPending) + L" %");
                StBtn(g, RectF(x + w - S(110), ry + S(2), (REAL)S(110), (REAL)S(32)), L"Apply", ST_B_UIAPPLY, true, g_uiPending != g_uiScale);
                y += S(56);
            }
            StSliderRow(g, x, y, w, L"Text size", L"On top of the UI size", ST_SL_TEXT, 85, 130, g_textPct, std::to_wstring(g_textPct) + L" %");
            StLabel(g, L"CORNERS", x, y); y += S(26);
            StSeg(g, x, y, ST_RND0, {L"Square", L"Normal", L"Round"}, g_roundMode); y += S(52);
            StLabel(g, L"COVER SHAPE", x, y); y += S(26);
            StSeg(g, x, y, ST_ASP0, {L"Portrait", L"Square", L"Wide (banner art)"}, g_coverAspect); y += S(52);
            StLabel(g, L"PLAY BUTTON", x, y); y += S(26);
            StSeg(g, x, y, ST_PLC0, {L"Green", L"Accent color", L"Blue"}, g_playCol); y += S(52);
            StLabel(g, L"ANIMATIONS", x, y); y += S(26);
            StToggleRow(g, x, y, w, L"Animations", L"Switch all motion on or off", ST_T_ANIM, g_animMode != 0);
            if (g_animMode) {
                StLabel(g, L"SPEED", x, y); y += S(26);
                StSeg(g, x, y, ST_ANI0 + 1, {L"Fast", L"Normal", L"Slow"}, g_animMode - 1); y += S(52);
                static const struct { int bit; const wchar_t* t; const wchar_t* d; } AN[] = {
                    {AN_PAGE, L"Page changes", L"Library, game pages and tabs fade in"},
                    {AN_COVERS, L"Covers arrive one by one", L"After switching tabs or views"},
                    {AN_HOVER, L"Hover", L"Covers lift and grow under the mouse"},
                    {AN_SCROLL, L"Smooth scrolling", L"Lists, shelves and the sidebar glide"},
                    {AN_TABS, L"Compact tabs", L"The tab bar slides open"},
                    {AN_MSG, L"Messages", L"Notes slide into the title bar"},
                    {AN_EMBLEM, L"Logo spin", L"The title bar logo turns at start and on refresh"},
                    {AN_PANELS, L"Windows and panels", L"Settings, Customize and achievements slide in"},
                    {AN_BP, L"Big Picture", L"Fades, growing covers and sliding rows"}};
                for (auto& a : AN) StToggleRow(g, x, y, w, a.t, a.d, ST_ANB0 + a.bit, !(g_animOff & a.bit));
            }
            y += S(6);
            StSliderRow(g, x, y, w, L"Title bar height", L"", ST_SL_TB, 30, 56, g_tbPx, std::to_wstring(g_tbPx) + L" px");
            StRowText(g, L"Title bar text", g_titleText.empty() ? L"DIESEL LAUNCHER" : g_titleText.c_str(), x, y, w - S(220));
            StBtn(g, RectF(x + w - S(200), y + S(2), (REAL)S(200), (REAL)S(34)), L"Change...", ST_B_TITLE);
            y += S(50);
            break;
        }
        case 10: {   // Game page
            StLabel(g, L"PAGE STYLE", x, y); y += S(26);
            StSeg(g, x, y, ST_PAGE0, {L"Steam", L"Cinema", L"Minimal"}, g_pageStyle); y += S(56);
            StLabel(g, L"SHOW ON THE PAGE", x, y); y += S(26);
            StToggleRow(g, x, y, w, L"Chips under the name", L"Steam / installed / favorite / status / collections", ST_T_PGCHIPS, g_pgChips);
            StToggleRow(g, x, y, w, L"Achievements panel", L"Right column on Steam game pages", ST_T_PGACH, g_pgAch);
            StToggleRow(g, x, y, w, L"Length row", L"Your HowLongToBeat estimate", ST_T_PGLEN, g_pgLength);
            StToggleRow(g, x, y, w, L"Tools row", L"Shortcuts to mod managers, saves, wikis...", ST_T_PGTOOLS, g_pgTools);
            StToggleRow(g, x, y, w, L"Location row", L"The game's folder", ST_T_PGLOC, g_pgLoc);
            StToggleRow(g, x, y, w, L"Size on disk", L"Also in the hover card and the list view (all games, also added ones)", ST_T_SIZE, g_showSize);
            y += S(6);
            StLabel(g, L"DATES", x, y); StLabel(g, L"PLAY TIME", x + S(400), y); y += S(26);
            StSeg(g, x, y, ST_DATE0, {L"Dec 1, 2025", L"01.12.2025", L"2025-12-01"}, g_dateFmt);
            StSeg(g, x + S(400), y, ST_PFMT0, {L"12.3 hours", L"12 h 18 min"}, g_playFmt); y += S(56);
            break;
        }
        case 12: {   // Gallery
            {   // own themes: files in the themes folder
                StLabel(g, L"MY THEMES", x, y); y += S(28);
                StBtn(g, RectF(x, y, (REAL)S(230), (REAL)S(34)), L"Save current look as theme...", ST_B_THSAVE, true);
                StBtn(g, RectF(x + S(242), y, (REAL)S(150), (REAL)S(34)), L"Import theme...", ST_B_THIMP);
                StBtn(g, RectF(x + S(404), y, (REAL)S(170), (REAL)S(34)), L"Open themes folder", ST_B_THDIR);
                y += S(46);
                if (g_themeFiles.empty()) { DrawText(g, L"No own themes yet. Change anything on these pages, then save it as a theme.", fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(22))); y += S(34); }
                else {
                    REAL cw = (w - S(12) * 2) / 3, chh = (REAL)S(58);
                    for (int i = 0; i < (int)g_themeFiles.size(); i++) {
                        const ThemeFile& t = g_themeFiles[i];
                        RectF r(x + (i % 3) * (cw + S(12)), y + (i / 3) * (chh + S(10)), cw, chh);
                        bool on = !_wcsicmp(t.file.c_str(), g_themeApplied.c_str()), hv = g_st.hov == ST_THF0 + i;
                        SolidBrush bg(C(t.bg)); FillRound(g, &bg, r, (REAL)S(8));
                        GraphicsPath cp; RoundPath(cp, r, (REAL)S(8));
                        GraphicsState gs = g.Save(); g.SetClip(&cp, CombineModeIntersect);
                        SolidBrush sb(C(t.side)); g.FillRectangle(&sb, RectF(r.X, r.Y, (REAL)S(26), r.Height));
                        SolidBrush ab(C(t.acc)); g.FillRectangle(&ab, RectF(r.X + S(26), r.Y + r.Height - S(5), r.Width, (REAL)S(5)));
                        g.Restore(gs);
                        DrawText(g, t.name, fItem, C(Lum(t.bg) > 150 ? 0x000000 : 0xffffff), RectF(r.X + S(36), r.Y, r.Width - S(70), r.Height - S(4)));
                        Pen fr(on ? C(t.acc) : C(0xffffff, hv ? 110 : 30), (REAL)(on ? S(2.5) : 1)); g.DrawPath(&fr, &cp);
                        StHit(r, ST_THF0 + i);
                        RectF xb(r.X + r.Width - S(28), r.Y + S(6), (REAL)S(22), (REAL)S(22));   // delete
                        if (hv || g_st.hov == ST_THDEL0 + i) {
                            SolidBrush xbb(C(0x000000, g_st.hov == ST_THDEL0 + i ? 200 : 110)); g.FillEllipse(&xbb, xb);
                            Pen xp(C(0xffffff), (REAL)S(1.6)); REAL cx2 = xb.X + xb.Width / 2, cy2 = xb.Y + xb.Height / 2, kk = (REAL)S(4.5);
                            g.DrawLine(&xp, cx2 - kk, cy2 - kk, cx2 + kk, cy2 + kk); g.DrawLine(&xp, cx2 - kk, cy2 + kk, cx2 + kk, cy2 - kk);
                        }
                        StHit(xb, ST_THDEL0 + i);
                    }
                    y += ((g_themeFiles.size() + 2) / 3) * (chh + S(10)) + S(14);
                }
                StLabel(g, L"READY-MADE STYLES", x, y); y += S(40);
            }
            DrawText(g, L"Ready-made styles: theme, look, layout, background and sounds in one click. Fine-tune anything afterwards on the other pages.", fInfo, C(COL_DIM), RectF(x, y - S(14), w, (REAL)S(36)));
            y += S(26);
            REAL cw = (w - S(16)) / 2, ch = (REAL)S(122);
            for (int i = 0; i < STYLE_COUNT; i++) {
                const StyleDef& d = STYLES[i];
                RectF r(x + (i % 2) * (cw + S(16)), y + (i / 2) * (ch + S(14)), cw, ch);
                bool hov = g_st.hov == ST_GAL0 + i, on = g_styleApplied == i;
                SolidBrush bg(C(0xffffff, hov ? 14 : 7)); FillRound(g, &bg, r, (REAL)S(8));
                RectF pv(r.X + S(8), r.Y + S(8), (REAL)S(170), r.Height - S(16));
                DrawStylePreview(g, pv, d);
                REAL tx = pv.X + pv.Width + S(14), tw = r.X + r.Width - tx - S(10);
                DrawText(g, d.name, fItem, C(0xffffff), RectF(tx, r.Y + S(12), tw, (REAL)S(24)));
                DrawText(g, d.desc, fInfo, C(COL_DIM), RectF(tx, r.Y + S(38), tw, (REAL)S(40)));
                DWORD acc = d.accent ? d.accent : THEMES[d.theme].accent;
                SolidBrush dot(C(acc)); g.FillEllipse(&dot, RectF(tx, r.Y + r.Height - S(26), (REAL)S(12), (REAL)S(12)));
                DrawText(g, on ? L"Applied" : hov ? L"Click to apply" : THEMES[d.theme].name, fLabel, C(on ? acc : COL_DIM), RectF(tx + S(18), r.Y + r.Height - S(30), tw - S(18), (REAL)S(20)));
                GraphicsPath fp; RoundPath(fp, r, (REAL)S(8));
                Pen frame(on ? C(acc) : C(0xffffff, hov ? 80 : 22), (REAL)(on ? S(2) : 1)); g.DrawPath(&frame, &fp);
                StHit(r, ST_GAL0 + i);
            }
            y += ((STYLE_COUNT + 1) / 2) * (ch + S(14)) + S(4);
            if (g_styleHasUndo) StBtn(g, RectF(x, y, (REAL)S(220), (REAL)S(34)), L"Undo - back to my old look", ST_GAL_UNDO);
            break;
        }
        case 14: {   // Big Picture
            StToggleRow(g, x, y, w, L"Start in Big Picture", L"Open full screen with big covers, for the couch and controllers", ST_T_BPSTART, IniInt(L"Launcher", L"StartBigPicture", 0) != 0);
            StToggleRow(g, x, y, w, L"Global shortcut opens Big Picture", L"The shortcut under Controls opens Big Picture; pressing it again hides the launcher", ST_T_HKBP, g_hotkeyBp);
            StLabel(g, L"GAMES IN CONTINUE PLAYING", x, y); y += S(26);
            {
                int n = IniInt(L"Launcher", L"BigPictureCount", 10), cur = n <= 5 ? 0 : n <= 10 ? 1 : n <= 15 ? 2 : 3;
                StSeg(g, x, y, ST_BPN0, {L"5", L"10", L"15", L"20"}, cur);
            }
            y += S(56);
            DrawText(g, L"In Big Picture: A play  \u00b7  B back  \u00b7  X game page  \u00b7  Y favorite  \u00b7  LB / RB filters  \u00b7  Menu options", fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(22)));
            y += S(30);
            break;
        }
        case 13: {   // Controls
            StLabel(g, L"BRING THE LAUNCHER UP FROM ANYWHERE (ALSO IN GAMES)", x, y); y += S(26);
            StSeg(g, x, y, ST_HK0, {HK_NAMES[0], HK_NAMES[1], HK_NAMES[2], HK_NAMES[3], HK_NAMES[4]}, g_hotkey);
            y += S(56);
            StLabel(g, L"KEYBOARD", x, y); y += S(30);
            DrawText(g, g_keyCapture >= 0 ? L"Press the new key (with Ctrl / Shift / Alt if you like). Esc cancels, Backspace removes the key." :
                                            L"Click a key to change it.",
                     fInfo, C(g_keyCapture >= 0 ? COL_ACCENT : COL_DIM), RectF(x, y - S(6), w, (REAL)S(22)));
            y += S(26);
            for (int i = 0; i < KEY_COUNT; i++) {
                RectF row(x, y, w, (REAL)S(40));
                if (i % 2 == 0) { SolidBrush rb(C(0xffffff, 6)); FillRound(g, &rb, row, (REAL)S(6)); }
                DrawText(g, g_keys[i].name, fItem, C(COL_TEXT), RectF(x + S(14), y, w * 0.6f, (REAL)S(40)));
                bool cap = g_keyCapture == i, hv = g_st.hov == ST_KEY0 + i;
                wstring kn = cap ? L"Press a key..." : KeyName(g_keys[i].key, g_keys[i].mods);
                RectF kb(x + w - S(210), y + S(5), (REAL)S(200), (REAL)S(30));
                SolidBrush kbb(cap ? C(COL_ACCENT) : C(0xffffff, hv ? 40 : 18)); FillRound(g, &kbb, kb, (REAL)S(6));
                DrawText(g, kn, fInfo, C(cap || hv ? 0xffffff : g_keys[i].key ? COL_TEXT : COL_DIM), kb, StringAlignmentCenter);
                StHit(kb, ST_KEY0 + i);
                y += S(42);
            }
            y += S(10);
            StBtn(g, RectF(x, y, (REAL)S(200), (REAL)S(34)), L"Reset all to default", ST_B_KEYRST);
            y += S(52);
            StLabel(g, L"CONTROLLER AND MOUSE", x, y); y += S(26);
            StToggleRow(g, x, y, w, L"Controller button hints", L"Show A / B / X / Y hints in the corner when you use a controller", ST_T_PADHINTS, g_padHints);
            StSliderRow(g, x, y, w, L"Scroll speed", L"Mouse wheel", ST_SL_SCROLL, 50, 200, g_scrollPct, std::to_wstring(g_scrollPct) + L" %");
            break;
        }
        case 11: {   // About
            REAL x2 = x; DrawEmblem(g, x, y - S(4), (REAL)S(64)); x += S(78);
            RectF bb; g.MeasureString(L"DIESEL", -1, fBig, PointF(0, 0), &nsf, &bb);
            DrawText(g, L"DIESEL", fBig, C(COL_ACCENT), RectF(x, y, bb.Width + S(6), (REAL)S(56)));
            DrawText(g, L"LAUNCHER", fBig, C(0xffffff), RectF(x + bb.Width + S(2), y, w, (REAL)S(56)));
            x = x2; y += S(64);
            DrawText(g, L"Version " APP_VERSION L"  \u00b7  built " _CRT_WIDE(__DATE__), fItem, C(0xffffff), RectF(x, y, w, (REAL)S(22)));
            y += S(28);
            DrawText(g, L"All your PC games in one place: Steam, Epic, GOG, your own games and modded versions.", fItem, C(COL_DIM), RectF(x, y, w, (REAL)S(22)));
            y += S(30);
            DrawText(g, g_dir, fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(20)));
            y += S(40);
            StBtn(g, RectF(x, y, (REAL)S(170), (REAL)S(34)), L"Open library.ini", ST_B_INI);
            StBtn(g, RectF(x + S(182), y, (REAL)S(200), (REAL)S(34)), L"Open custom artwork", ST_B_CUSTOM);
            StBtn(g, RectF(x + S(394), y, (REAL)S(170), (REAL)S(34)), L"Open launcher folder", ST_B_FOLDER);
            y += S(46);
            StBtn(g, RectF(x, y, (REAL)S(210), (REAL)S(34)), L"Export my settings...", ST_B_EXPORT);
            StBtn(g, RectF(x + S(222), y, (REAL)S(210), (REAL)S(34)), L"Import settings...", ST_B_IMPORT);
            StBtn(g, RectF(x + S(444), y, (REAL)S(150), (REAL)S(34)), L"Open log", ST_B_LOG);
            y += S(44);
            DrawText(g, L"Exports your look and options to share or keep (API keys are left out).", fInfo, C(COL_DIM), RectF(x, y, w, (REAL)S(20)));
            y += S(24);
            break;
        }
        }
        if (stp < 1) { SolidBrush fo(C(COL_PAGE, (BYTE)(255 * (1 - stp)))); g.FillRectangle(&fo, RectF((REAL)g_st.clipL, (REAL)g_st.clipT, (REAL)(W - g_st.clipL), (REAL)(g_st.clipB - g_st.clipT))); }
        g.ResetClip();
        {
            int end = (int)y - (int)(S(16) * (1 - stp)) + g_st.scroll + S(48);   // room below the last row
            g_st.maxScroll = std::max(0, end - g_st.clipB);
            if (g_st.scroll > g_st.maxScroll) { g_st.scroll = g_st.maxScroll; InvalidateRect(g_st.wnd, nullptr, FALSE); }
            if (g_st.maxScroll > 0) {   // thin scroll indicator
                REAL th = (REAL)(g_st.clipB - g_st.clipT), vis = th / (th + g_st.maxScroll);
                REAL bh = std::max((REAL)S(30), th * vis), by = g_st.clipT + (th - bh) * g_st.scroll / g_st.maxScroll;
                SolidBrush sb(C(0xffffff, 60)); FillRound(g, &sb, RectF((REAL)(W - S(12)), by, (REAL)S(4), bh), (REAL)S(2));
                if (g_st.scroll < g_st.maxScroll) {   // fade at the bottom edge: there is more
                    LinearGradientBrush fd(PointF(0, (REAL)g_st.clipB - S(28)), PointF(0, (REAL)g_st.clipB + 1), C(COL_PAGE, 0), C(COL_PAGE, 255)); fd.SetWrapMode(WrapModeTileFlipXY);
                    g.FillRectangle(&fd, RectF((REAL)g_st.clipL, (REAL)g_st.clipB - S(28), (REAL)(W - g_st.clipL - S(16)), (REAL)S(28)));
                }
            }
        }
        StBtn(g, RectF((REAL)(W - S(32) - S(110)), (REAL)(H - S(54)), (REAL)S(110), (REAL)S(34)), L"Close", ST_B_CLOSE, true);
        if (g_padActive && g_st.hov) for (auto& h : g_st.hits) if (h.idx == g_st.hov) { DrawFocusRing(g, h.r); break; }
    }
    BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
}

static void ApplyTheme(const wchar_t* name);
static void StRefreshAll() {
    g_bgW = 0;
    InvalidateRect(g_hwnd, nullptr, FALSE);
    if (g_st.wnd) InvalidateRect(g_st.wnd, nullptr, FALSE);
}
static void StSizeWindow() {
    int w = S(900), h = S(800);
    RECT rc{0, 0, w, h}; AdjustWindowRectEx(&rc, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    SetWindowPos(g_st.wnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
}
// windowed size: resize now (centred on the current monitor) and remember it
static void SetWindowSize(int w, int h) {
    HMONITOR mon = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;
    w = std::max(800, std::min(w, (int)(wa.right - wa.left))); h = std::max(500, std::min(h, (int)(wa.bottom - wa.top)));
    g_winW = w; g_winH = h;
    SaveInt(L"Width", w); SaveInt(L"Height", h);
    if (IsZoomed(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    SetWindowPos(g_hwnd, nullptr, wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    if (g_st.wnd) InvalidateRect(g_st.wnd, nullptr, FALSE);
}
static void SaveMonPrefs();
static void ApplyUiScale(int pct) {
    pct = std::max(80, std::min(140, pct));
    if (pct == g_uiScale) return;
    g_uiScale = pct;
    SaveInt(L"UiSize", pct);
    g_scale = g_dpiScale * pct / 100.0;
    CreateFonts();
    HFONT nf = CreateFontW(-S(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, g_fontName.c_str());
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)nf, TRUE);
    DeleteObject(g_editFont); g_editFont = nf;
    delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1;
    g_lastGap = -1;
    LayoutEdit();
    SaveMonPrefs();
    if (g_st.wnd) StSizeWindow();
    StRefreshAll();
}
static void StSlide(int id, int x) {
    for (auto& t : g_st.tracks) if (t.first == id) {
        double f = std::max(0.0, std::min(1.0, (double)(x - t.second.left) / std::max(1, (int)(t.second.right - t.second.left))));
        auto val = [&](int mn, int mx, int step) { int v = mn + (int)(f * (mx - mn) + 0.5); return (v / step) * step; };
        switch (id) {
        case ST_SL_DIM: { int v = val(0, 95, 5); if (v != g_bgDim) { g_bgDim = v; SaveInt(L"BackgroundDim", v); StRefreshAll(); } break; }
        case ST_SL_BLUR: { int v = val(0, 10, 1); if (v != g_bgBlur) { g_bgBlur = v; SaveInt(L"BackgroundBlur", v); StRefreshAll(); } break; }
        case ST_SL_UI: { int v = val(80, 140, 5); if (v != g_uiPending) { g_uiPending = v; InvalidateRect(g_st.wnd, nullptr, FALSE); } break; }
        case ST_SL_SIDEW: { int v = val(200, 400, 10); if (v != g_sideW) { g_sideW = v; SaveInt(L"SidebarWidth", v); g_searchRc = {}; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); InvalidateRect(g_st.wnd, nullptr, FALSE); } break; }
        case ST_SL_TEXT: { int v = val(85, 130, 5); if (v != g_textPct) { g_textPct = v; SaveInt(L"TextSize", v); CreateFonts(); g_searchRc = {}; InvalidateRect(g_hwnd, nullptr, FALSE); InvalidateRect(g_st.wnd, nullptr, FALSE); } break; }
        case ST_SL_TB: { int v = val(30, 56, 2); if (v != g_tbPx) { g_tbPx = v; SaveInt(L"TitleBarHeight", v); g_searchRc = {}; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); InvalidateRect(g_st.wnd, nullptr, FALSE); } break; }
        case ST_SL_SCROLL: { int v = val(50, 200, 10); if (v != g_scrollPct) { g_scrollPct = v; SaveInt(L"ScrollSpeed", v); InvalidateRect(g_st.wnd, nullptr, FALSE); } break; }
        case ST_SL_HUE: { int v = val(0, 359, 1); CeSet(0, v); break; }
        case ST_SL_SAT: { int v = val(0, 100, 1); CeSet(1, v / 100.0); break; }
        case ST_SL_VAL: { int v = val(0, 100, 1); CeSet(2, v / 100.0); break; }
        case ST_SL_VOL: { int v = val(0, 100, 5); if (v != g_sndVol) { g_sndVol = v; SaveInt(L"SoundVolume", v); BuildSounds(); InvalidateRect(g_st.wnd, nullptr, FALSE); } break; }
        case ST_SL_ROW: SetPerRow(val(ROW_MIN, ROW_MAX, 1)); StRefreshAll(); break;
        case ST_SL_GAP: { int v = val(4, 48, 2); if (v != g_gapPx) { g_gapPx = v; SaveInt(L"CoverSpacing", v); StRefreshAll(); } break; }
        }
        break;
    }
}

static void StClick(int id) {
    if (id != ST_B_TEST && !(id >= ST_PACK0 && id < ST_PACK0 + 3)) Snd(SND_CLICK);
    if (id >= 1000 && id < 1000 + ST_PAGE_COUNT) { g_st.page = id - 1000; g_st.scroll = 0; StAnimStart(); InvalidateRect(g_st.wnd, nullptr, FALSE); return; }
    if (id >= ST_THEME && id < ST_THEME + THEME_COUNT) {
        SaveStr(L"Accent", L"");   // a theme brings its own accent colour
        ApplyTheme(THEMES[id - ST_THEME].id);
        StRefreshAll();
        return;
    }
    auto setAccent = [&](DWORD c) {
        wchar_t b[16]; swprintf(b, 16, L"%06X", (unsigned)(c & 0xffffff));
        SaveStr(L"Accent", b);
        ColoursChanged();   // (ApplyTheme would reset the accent to the theme's own)
        StRefreshAll();
    };
    if (id == ST_ACC_DEF) { SaveStr(L"Accent", L""); ColoursChanged(); StRefreshAll(); return; }
    if (id >= ST_PLUG0 && id < ST_PLUG0 + (int)g_plugins.size()) { Plugin& pl = g_plugins[id - ST_PLUG0]; pl.on = !pl.on; SetPluginOff(pl.id, !pl.on); StRefreshAll(); return; }
    if (id > ST_ANB0 && id <= ST_ANB0 + 256) { g_animOff ^= id - ST_ANB0; SaveInt(L"AnimOff", g_animOff); InvalidateRect(g_hwnd, nullptr, FALSE); StRefreshAll(); return; }
    if (id >= ST_THF0 && id < ST_THF0 + (int)g_themeFiles.size()) { ApplyThemeFile(g_themeFiles[id - ST_THF0].file); Toast(L"Theme \"" + g_themeFiles[id - ST_THF0].name + L"\" applied", 2500); StRefreshAll(); return; }
    if (id >= ST_THDEL0 && id < ST_THDEL0 + (int)g_themeFiles.size()) {
        ThemeFile t = g_themeFiles[id - ST_THDEL0];
        if (DarkConfirm(L"Delete the theme \"" + t.name + L"\"?\n(Its pictures and sounds in the themes folder stay.)", L"Delete")) { DeleteFileW(t.file.c_str()); ScanThemeFiles(); }
        StRefreshAll(); return;
    }
    if (id >= ST_SNDF0 && id < ST_SNDF0 + 4) {
        wchar_t f[MAX_PATH] = L"";
        OPENFILENAMEW o{sizeof(o)}; o.hwndOwner = g_st.wnd;
        o.lpstrFilter = L"Sounds (*.wav)\0*.wav\0"; o.lpstrFile = f; o.nMaxFile = MAX_PATH; o.lpstrTitle = L"Choose a sound";
        o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&o)) {
            CreateDirectoryW((g_dir + L"\\sounds").c_str(), nullptr);   // keep a copy next to the launcher
            wstring src = f, fn = src.substr(src.find_last_of(L"\\/") + 1), dst = g_dir + L"\\sounds\\" + fn;
            if (_wcsicmp(src.c_str(), dst.c_str())) CopyFileW(src.c_str(), dst.c_str(), FALSE);
            SaveStr(SND_KEYS[id - ST_SNDF0], L"sounds\\" + fn); BuildSounds();
            bool keep = g_sndOn; g_sndOn = true; Snd(id - ST_SNDF0); g_sndOn = keep;
        }
        StRefreshAll(); return;
    }
    if (id >= ST_SNDR0 && id < ST_SNDR0 + 4) { SaveStr(SND_KEYS[id - ST_SNDR0], L""); BuildSounds(); StRefreshAll(); return; }
    if (id >= ST_SNDP0 && id < ST_SNDP0 + 4) {
        int k = id - ST_SNDP0; bool a = g_sndHover, b = g_sndClick, c = g_sndLaunch; g_sndHover = g_sndClick = g_sndLaunch = true;
        PlaySoundW(nullptr, nullptr, 0); Snd(k); g_sndHover = a; g_sndClick = b; g_sndLaunch = c; return;
    }
    if (id >= ST_KEY0 && id < ST_KEY0 + KEY_COUNT) { g_keyCapture = g_keyCapture == id - ST_KEY0 ? -1 : id - ST_KEY0; SetFocus(g_st.wnd); StInvalidate(); return; }
    if (id >= ST_GAL0 && id < ST_GAL0 + STYLE_COUNT) { ApplyStyle(STYLES[id - ST_GAL0], true); g_styleApplied = id - ST_GAL0; SaveInt(L"StylePreset", g_styleApplied + 1); StRefreshAll(); Toast(wstring(L"Style applied: ") + STYLES[id - ST_GAL0].name, 4000); return; }
    if (id == ST_GAL_UNDO && g_styleHasUndo) { ApplyStyle(g_styleUndo, false); g_styleHasUndo = false; g_styleApplied = -1; SaveInt(L"StylePreset", 0); StRefreshAll(); Toast(L"Your previous look is back", 4000); return; }
    if (id >= ST_ACC0 && id < ST_ACC0 + 10) { setAccent(ACCENTS[id - ST_ACC0]); return; }
    if (id == ST_ACC_CUSTOM) {
        static COLORREF customs[16];
        CHOOSECOLORW cc{sizeof(cc)};
        cc.hwndOwner = g_st.wnd; cc.lpCustColors = customs; cc.rgbResult = CR(COL_ACCENT);
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) setAccent((GetRValue(cc.rgbResult) << 16) | (GetGValue(cc.rgbResult) << 8) | GetBValue(cc.rgbResult));
        return;
    }
    if (id >= ST_BG0 && id < ST_BG0 + 3) {
        g_bgMode = id - ST_BG0;
        SaveStr(L"BackgroundMode", g_bgMode == 1 ? L"image" : g_bgMode == 2 ? L"lastplayed" : L"theme");
        if (g_bgMode == 1 && g_bgImage.empty()) { StRefreshAll(); StClick(ST_BG_PICK); return; }
        StRefreshAll();
        return;
    }
    if (id == ST_BG_PICK) {
        wstring src;
        if (!PickImage(L"Choose a background picture", src)) return;
        Image* t = LoadImg(src);
        if (!t) { Toast(L"This image can't be read.\nUse PNG, JPG, BMP or GIF.", 8000); return; }
        delete t;
        CreateDirectoryW(g_custDir.c_str(), nullptr);
        wstring ext = Lower(src.substr(src.find_last_of(L'.')));
        RemoveArtFiles(L"background");
        wstring rel = L"custom\\background" + ext;
        if (!CopyFileW(src.c_str(), (g_dir + L"\\" + rel).c_str(), FALSE)) { Toast(L"Could not copy the picture.", 8000); return; }
        g_bgImage = g_dir + L"\\" + rel;
        SaveStr(L"BackgroundImage", rel);
        g_bgMode = 1; SaveStr(L"BackgroundMode", L"image");
        StRefreshAll();
        return;
    }
    switch (id) {
    case ST_T_SIDECOV: g_sideCovers = !g_sideCovers; SaveInt(L"SidebarCovers", g_sideCovers); break;
    case ST_T_HIDESIDE: ToggleSidebar(); break;
    case ST_T_UNINST: g_showUninstalled = !g_showUninstalled; SaveInt(L"ShowUninstalled", g_showUninstalled); Refilter(); break;
    case ST_T_LIFT: g_hoverLift = !g_hoverLift; SaveInt(L"HoverLift", g_hoverLift); break;
    case ST_T_BOX: g_hoverBox = !g_hoverBox; SaveInt(L"HoverNameBox", g_hoverBox); break;
    case ST_T_RESTORE: g_restoreAfter = !g_restoreAfter; SaveInt(L"RestoreAfterGame", g_restoreAfter); break;
    case ST_T_MAX: SaveInt(L"Maximized", IniInt(L"Launcher", L"Maximized", 0) ? 0 : 1); break;
    case ST_T_AUTO: SetAutostart(!AutostartOn()); break;
    case ST_T_STEAM: SaveInt(L"ShowSteamGames", IniInt(L"Launcher", L"ShowSteamGames", 1) ? 0 : 1); break;
    case ST_T_SPLASH: g_splashOn = !g_splashOn; SaveInt(L"LaunchSplash", g_splashOn); break;
    case ST_BPN0: case ST_BPN0 + 1: case ST_BPN0 + 2: case ST_BPN0 + 3:
        SaveInt(L"BigPictureCount", (id - ST_BPN0 + 1) * 5); break;
    case ST_HK0: case ST_HK0 + 1: case ST_HK0 + 2: case ST_HK0 + 3: case ST_HK0 + 4:
        g_hotkey = id - ST_HK0; SaveInt(L"Hotkey", g_hotkey); RegisterLauncherHotkey(true); break;
    case ST_T_HKBP: g_hotkeyBp = !g_hotkeyBp; SaveInt(L"HotkeyBigPicture", g_hotkeyBp); break;
    case ST_T_BPSTART: SaveInt(L"StartBigPicture", IniInt(L"Launcher", L"StartBigPicture", 0) ? 0 : 1); break;
    case ST_T_PADHINTS: g_padHints = !g_padHints; SaveInt(L"ControllerHints", g_padHints); break;
    case ST_T_COMPACT: g_tabsCompact = !g_tabsCompact; SaveInt(L"CompactTabs", g_tabsCompact); g_tabExp = g_tabsCompact ? 0.f : 1.f; g_searchRc = {}; break;
    case ST_T_SHELVES: g_homeShelves = !g_homeShelves; SaveInt(L"HomeShelves", g_homeShelves); Refilter(); break;
    case ST_T_BADGES: g_badges = !g_badges; SaveInt(L"CoverBadges", g_badges); break;
    case ST_T_COUNT: g_titleCount = !g_titleCount; SaveInt(L"TitleCount", g_titleCount); break;
    case ST_T_NAVBTN: g_navBtns = !g_navBtns; SaveInt(L"NavButtons", g_navBtns); break;
    case ST_T_ASK: { bool on = AskOn(); for (auto k : {L"NoAsk_CloseGame", L"NoAsk_ResetCustom", L"NoAsk_RemoveGame", L"NoAsk_DeleteCollection"}) WritePrivateProfileStringW(L"Launcher", k, on ? L"1" : nullptr, g_ini.c_str()); break; }
    case ST_RND0: case ST_RND0 + 1: case ST_RND0 + 2: g_roundMode = id - ST_RND0; SaveInt(L"Corners", g_roundMode); g_bgW = 0; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_ASP0: case ST_ASP0 + 1: case ST_ASP0 + 2:
        g_coverAspect = id - ST_ASP0; SaveInt(L"CoverShape", g_coverAspect);
        EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen); g_lastGap = -1;
        InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_PLC0: case ST_PLC0 + 1: case ST_PLC0 + 2: g_playCol = id - ST_PLC0; SaveInt(L"PlayButton", g_playCol); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_SRH0: case ST_SRH0 + 1: case ST_SRH0 + 2: g_sideRowMode = id - ST_SRH0; SaveInt(L"SidebarRows", g_sideRowMode); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_ANI0: case ST_ANI0 + 1: case ST_ANI0 + 2: case ST_ANI0 + 3: g_animMode = id - ST_ANI0; SaveInt(L"Animations", g_animMode); break;
    case ST_DATE0: case ST_DATE0 + 1: case ST_DATE0 + 2: g_dateFmt = id - ST_DATE0; SaveInt(L"DateFormat", g_dateFmt); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_PFMT0: case ST_PFMT0 + 1: g_playFmt = id - ST_PFMT0; SaveInt(L"PlayTimeFormat", g_playFmt); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_CLK0: case ST_CLK0 + 1: g_clickPlay = id == ST_CLK0 + 1; SaveInt(L"ClickToPlay", g_clickPlay); break;
    case ST_T_PGCHIPS: g_pgChips = !g_pgChips; SaveInt(L"PageChips", g_pgChips); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_T_PGACH: g_pgAch = !g_pgAch; SaveInt(L"PageAchievements", g_pgAch); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_T_PGLEN: g_pgLength = !g_pgLength; SaveInt(L"PageLength", g_pgLength); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_T_PGTOOLS: g_pgTools = !g_pgTools; SaveInt(L"PageTools", g_pgTools); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_T_PGLOC: g_pgLoc = !g_pgLoc; SaveInt(L"PageLocation", g_pgLoc); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_T_ANIM:
        if (g_animMode) { SaveInt(L"AnimSpeed", g_animMode); g_animMode = 0; } else g_animMode = std::max(1, std::min(3, IniInt(L"Launcher", L"AnimSpeed", 2)));
        SaveInt(L"Animations", g_animMode); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_T_SIZE: g_showSize = !g_showSize; SaveInt(L"ShowSize", g_showSize); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_T_SIZECOV: g_sizeOnCovers = !g_sizeOnCovers; SaveInt(L"SizeOnCovers", g_sizeOnCovers); InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_B_TITLE: {
        wstring v = g_titleText;
        if (InputBox(L"Title bar text", L"Text next to the logo (empty = DIESEL LAUNCHER):", v)) { g_titleText = v; SaveStr(L"TitleText", v); InvalidateRect(g_hwnd, nullptr, FALSE); }
        break;
    }
    case ST_B_EXPORT: ExportSettings(); break;
    case ST_B_IMPORT: ImportSettings(); break;
    case ST_T_TOASTS: g_toastsOn = !g_toastsOn; SaveInt(L"Toasts", g_toastsOn); break;
    case ST_T_BELL: g_bellOn = !g_bellOn; SaveInt(L"BellButton", g_bellOn); break;
    case ST_T_NOTIFDL: g_notifDl = !g_notifDl; SaveInt(L"DownloadMessages", g_notifDl); break;
    case ST_T_NOTIFSND: g_notifSound = !g_notifSound; SaveInt(L"MessageSound", g_notifSound); break;
    case ST_T_STATUSB: g_statusBadges = !g_statusBadges; SaveInt(L"StatusIcons", g_statusBadges); break;
    case ST_T_DISCORD:
        if (g_discordOn) { DiscordSet(-1); g_discordOn = false; }
        else { g_discordOn = true; if (IniStr(L"Launcher", L"DiscordAppId").empty()) StClick(ST_B_DCID); }
        SaveInt(L"Discord", g_discordOn); break;
    case ST_B_DCID: { wstring v = IniStr(L"Launcher", L"DiscordAppId");
        if (InputBox(L"Discord", L"Application ID of your Discord app (discord.com/developers > New Application, name it Diesel Launcher):", v)) {
            v.erase(std::remove_if(v.begin(), v.end(), [](wchar_t c) { return !iswdigit(c); }), v.end());
            WritePrivateProfileStringW(L"Launcher", L"DiscordAppId", v.empty() ? nullptr : v.c_str(), g_ini.c_str()); }
        break; }
    case ST_T_TRAYMIN: g_trayMin = !g_trayMin; SaveInt(L"TrayMinimize", g_trayMin); break;
    case ST_T_TRAYCLOSE: g_trayClose = !g_trayClose; SaveInt(L"TrayClose", g_trayClose); break;
    case ST_CE0: case ST_CE0 + 1: case ST_CE0 + 2: case ST_CE0 + 3: g_ceTarget = id - ST_CE0; break;
    case ST_B_CRESET: CeReset(); break;
    case ST_TILE0: case ST_TILE0 + 1: case ST_TILE0 + 2: g_tileStyle = id - ST_TILE0; SaveInt(L"TileStyle", g_tileStyle); g_gridScroll = 0; g_gridPos = 0; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_PAGE0: case ST_PAGE0 + 1: case ST_PAGE0 + 2: g_pageStyle = id - ST_PAGE0; SaveInt(L"PageStyle", g_pageStyle); delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; InvalidateRect(g_hwnd, nullptr, FALSE); break;
    case ST_FONT0: case ST_FONT0 + 1: case ST_FONT0 + 2: case ST_FONT0 + 3: case ST_FONT0 + 4: {
        g_fontName = FONT_CHOICES[id - ST_FONT0]; SaveStr(L"Font", g_fontName);
        CreateFonts();
        HFONT nf = CreateFontW(-S(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, g_fontName.c_str());
        SendMessageW(g_edit, WM_SETFONT, (WPARAM)nf, TRUE); DeleteObject(g_editFont); g_editFont = nf;
        g_searchRc = {}; LayoutEdit();
        break;
    }
    case ST_T_SND: g_sndOn = !g_sndOn; SaveInt(L"Sounds", g_sndOn); if (g_sndOn) Snd(SND_CLICK); break;
    case ST_T_SNDHOVER: g_sndHover = !g_sndHover; SaveInt(L"SoundHover", g_sndHover); break;
    case ST_T_SNDCLICK: g_sndClick = !g_sndClick; SaveInt(L"SoundClick", g_sndClick); break;
    case ST_T_SNDLAUNCH: g_sndLaunch = !g_sndLaunch; SaveInt(L"SoundLaunch", g_sndLaunch); break;
    case ST_PACK0: case ST_PACK0 + 1: case ST_PACK0 + 2:
        g_sndPack = id - ST_PACK0;
        SaveStr(L"SoundStyle", g_sndPack == 1 ? L"retro" : g_sndPack == 2 ? L"diesel" : L"soft");
        BuildSounds();
        { bool keep = g_sndLaunch; g_sndLaunch = true; Snd(SND_LAUNCH); g_sndLaunch = keep; }   // preview
        break;
    case ST_B_TEST: { bool keep = g_sndLaunch; g_sndLaunch = true; Snd(SND_LAUNCH); g_sndLaunch = keep; break; }
    case ST_B_UIAPPLY: ApplyUiScale(g_uiPending); break;
    case ST_SORT0: case ST_SORT0 + 1: case ST_SORT0 + 2:
        g_sort = id - ST_SORT0;
        SaveStr(L"SortBy", g_sort == 1 ? L"lastplayed" : g_sort == 2 ? L"playtime" : L"name");
        Refilter();
        break;
    case ST_START0: case ST_START0 + 1: case ST_START0 + 2: case ST_START0 + 3: case ST_START0 + 4: case ST_START0 + 5:
        { static const int ord[6] = {0, 5, 1, 2, 3, 4}; g_startView = ord[id - ST_START0]; } SaveInt(L"StartView", g_startView); break;
    case ST_WIN0: case ST_WIN0 + 1: case ST_WIN0 + 2: case ST_WIN0 + 3:
        SetWindowSize(WIN_PRESETS[id - ST_WIN0][0], WIN_PRESETS[id - ST_WIN0][1]); break;
    case ST_WIN0 + 4: {
        wstring v = std::to_wstring(g_winW) + L" x " + std::to_wstring(g_winH);
        if (!InputBox(L"Window size", L"Width x height in pixels, e.g. 1440 x 900:", v)) break;
        int a = 0, b = 0; if (swscanf(v.c_str(), L"%d%*[^0-9]%d", &a, &b) == 2) SetWindowSize(a, b);
        else Toast(L"Use the form 1440 x 900", 3000);
        break;
    }
    case ST_LAUNCH0: case ST_LAUNCH0 + 1: case ST_LAUNCH0 + 2:
        g_onLaunch = id - ST_LAUNCH0;
        SaveStr(L"OnLaunch", g_onLaunch == 0 ? L"none" : g_onLaunch == 2 ? L"close" : L"minimize");
        break;
    case ST_B_KEY: {
        wstring k = g_apiKey;
        if (!InputBox(L"Steam account", L"Paste your Steam Web API key:", k)) break;
        k.erase(std::remove_if(k.begin(), k.end(), [](wchar_t c) { return !iswalnum(c); }), k.end());
        if (!k.empty() && !KeyLooksValid(k) &&
            !DarkConfirm((L"This doesn't look like a Steam Web API key.\nA key has exactly 32 characters (0-9, A-F); this one has " +
                         std::to_wstring(k.size()) + L".\n\nSave it anyway?"), L"Yes")) break;
        g_steamErr.clear();
        g_apiKey = k; SaveStr(L"SteamApiKey", k);
        if (!k.empty()) { Toast(L"Steam: loading your games..."); StartOwnedFetch(); }
        break;
    }
    case ST_B_GETKEY: ShellExecuteW(g_hwnd, L"open", L"https://steamcommunity.com/dev/apikey", nullptr, nullptr, SW_SHOWNORMAL); break;
    case ST_B_REFRESH: Toast(L"Steam: loading your games..."); StartOwnedFetch(); break;
    case ST_B_DELKEY:
        if (DarkConfirm(L"Remove the Steam Web API key from the launcher?\n(To disable it completely, also revoke it on steamcommunity.com/dev/apikey.)", L"Yes")) { g_apiKey.clear(); SaveStr(L"SteamApiKey", L""); }
        break;
    case ST_B_INI: ShellExecuteW(g_hwnd, L"open", g_ini.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case ST_B_CUSTOM: CreateDirectoryW(g_custDir.c_str(), nullptr); ShellExecuteW(g_hwnd, L"explore", g_custDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case ST_B_FOLDER: ShellExecuteW(g_hwnd, L"explore", g_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case ST_B_LOG: { wstring f = g_dir + L"\\log.txt"; if (!Exists(f)) Log(L"Log opened"); ShellExecuteW(g_hwnd, L"open", f.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break; }
    case ST_B_CLOSE: DestroyWindow(g_st.wnd); return;
    case ST_B_THSAVE: SaveThemeFile(); break;
    case ST_B_THIMP: ImportThemeFile(); break;
    case ST_B_THDIR: CreateDirectoryW(ThemesDir().c_str(), nullptr); ShellExecuteW(g_hwnd, L"explore", ThemesDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case ST_B_KEYRST: for (int i = 0; i < KEY_COUNT; i++) WritePrivateProfileStringW(L"Shortcuts", g_keys[i].id, nullptr, g_ini.c_str()); LoadKeys(); Toast(L"Shortcuts reset", 2000); break;
    case ST_B_GOGIMP: ImportGog(); break;
    case ST_B_EAIMP: ImportStore(1); break;
    case ST_B_UBIIMP: ImportStore(2); break;
    case ST_B_PLUGDIR: PluginsReadme(); ShellExecuteW(nullptr, L"explore", PluginsDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case ST_B_PLUGLOAD: LoadPlugins(); Toast(std::to_wstring(g_plugins.size()) + L" plugins loaded", 2500); StRefreshAll(); break;
    case ST_B_VORTEX: VortexImport(); StRefreshAll(); break;
    case ST_B_PTIMP: ImportPlaytime(false); StRefreshAll(); break;
    case ST_T_PTAUTO: SaveInt(L"ImportPlaytime", IniInt(L"Launcher", L"ImportPlaytime", 0) ? 0 : 1); StRefreshAll(); break;
    case ST_B_SGKEY: {
        wstring key = IniStr(L"Launcher", L"SteamGridDBKey");
        if (InputBox(L"SteamGridDB", L"Paste your SteamGridDB API key (free: steamgriddb.com > Preferences > API):", key)) {
            while (!key.empty() && iswspace(key.back())) key.pop_back();
            while (!key.empty() && iswspace(key[0])) key.erase(0, 1);
            WritePrivateProfileStringW(L"Launcher", L"SteamGridDBKey", key.empty() ? nullptr : key.c_str(), g_ini.c_str());
            SgdbAutoScan();
        }
        break;
    }
    case ST_B_SGDEL: WritePrivateProfileStringW(L"Launcher", L"SteamGridDBKey", nullptr, g_ini.c_str()); break;
    case ST_T_AUTOART: SaveInt(L"AutoArtwork", IniInt(L"Launcher", L"AutoArtwork", 0) ? 0 : 1); SgdbAutoScan(); break;
    case ST_T_EPIC: SaveInt(L"ShowEpicGames", IniInt(L"Launcher", L"ShowEpicGames", 1) ? 0 : 1); break;
    }
    StRefreshAll();
}
static LRESULT CALLBACK StProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); StPaint(dc); EndPaint(h, &ps); return 0; }
    case WM_TIMER: if (wp == 7) { InvalidateRect(h, nullptr, FALSE); if (StAnimP() >= 1) KillTimer(h, 7); } return 0;
    case WM_MOUSEMOVE: {
        if (g_st.drag) { StSlide(g_st.drag, GET_X_LPARAM(lp)); return 0; }
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; int id = 0;
        for (auto& x : g_st.hits) if (PtInRect(&x.r, p) && StHitVisible(x) && (x.r.left < g_st.clipL || x.idx == ST_B_CLOSE_ID || (x.idx >= 1000 && x.idx < 1100) || (p.y >= g_st.clipT && p.y < g_st.clipB))) id = x.idx;
        if (id != g_st.hov) { g_st.hov = id; InvalidateRect(h, nullptr, FALSE); }
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: if (g_st.hov && !g_st.drag) { g_st.hov = 0; InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_SETCURSOR: if (LOWORD(lp) == HTCLIENT && g_st.hov) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; } break;
    case WM_LBUTTONDOWN:
        g_st.down = g_st.hov;
        if (g_st.hov >= ST_SL_DIM && g_st.hov <= ST_SL_SCROLL) { g_st.drag = g_st.hov; SetCapture(h); StSlide(g_st.drag, GET_X_LPARAM(lp)); }
        return 0;
    case WM_LBUTTONUP:
        if (g_st.drag) {
            if (g_st.drag >= ST_SL_HUE && g_st.drag <= ST_SL_SCROLL) ColoursChanged(true);
            if (g_st.drag == ST_SL_VOL) { bool keep = g_sndClick; g_sndClick = true; Snd(SND_CLICK); g_sndClick = keep; }   // hear the new volume
            g_st.drag = 0; ReleaseCapture(); InvalidateRect(h, nullptr, FALSE); return 0;
        }
        if (g_st.down && g_st.down == g_st.hov) { int id = g_st.down; g_st.down = 0; StClick(id); }
        return 0;
    case WM_MOUSEWHEEL: {
        int ns = std::max(0, std::min(g_st.maxScroll, g_st.scroll - GET_WHEEL_DELTA_WPARAM(wp) * S(70) / WHEEL_DELTA));
        if (ns != g_st.scroll) { g_st.scroll = ns; g_st.hov = 0; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (g_keyCapture >= 0) {   // Settings > Shortcuts: this key becomes the shortcut
            if (wp == VK_CONTROL || wp == VK_SHIFT || wp == VK_MENU || wp == VK_LWIN || wp == VK_RWIN) return 0;
            if (wp == VK_ESCAPE) { g_keyCapture = -1; InvalidateRect(h, nullptr, FALSE); return 0; }
            BYTE mods = (GetKeyState(VK_CONTROL) < 0 ? 1 : 0) | (GetKeyState(VK_SHIFT) < 0 ? 2 : 0) | (GetKeyState(VK_MENU) < 0 ? 4 : 0);
            if (wp == VK_BACK && !mods) SetKey(g_keyCapture, 0, 0); else SetKey(g_keyCapture, (WORD)wp, mods);
            g_keyCapture = -1; InvalidateRect(h, nullptr, FALSE); return 0;
        }
        if (m == WM_KEYDOWN && wp == VK_ESCAPE) DestroyWindow(h);
        return m == WM_SYSKEYDOWN ? DefWindowProcW(h, m, wp, lp) : 0;
    case WM_DESTROY: g_keyCapture = -1; g_st.wnd = nullptr; g_stSearch = nullptr; g_stFind.clear(); OskClose(); return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, CR(COL_TEXT)); SetBkColor((HDC)wp, CR(COL_FIELD));
        return (LRESULT)g_editBrush;
    case WM_COMMAND:
        if ((HWND)lp == g_stSearch && g_stSearch && HIWORD(wp) == EN_CHANGE) { StSearchChanged(); return 0; }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void SettingsWindow(int page = -1) {
    if (g_st.wnd) { if (page >= 0) g_st.page = page; SetForegroundWindow(g_st.wnd); InvalidateRect(g_st.wnd, nullptr, FALSE); return; }
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc{}; wc.lpfnWndProc = StProc; wc.hInstance = hi;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"DieselSettings";
        wc.hIcon = LoadIcon(hi, MAKEINTRESOURCE(1));
        RegisterClassW(&wc); reg = true;
    }
    static bool first = true;
    int keepPage = first ? 3 : g_st.page; first = false;   // the first time: General
    if (keepPage == 6 || keepPage == 7) keepPage = 3;
    g_st = StState();
    g_uiPending = g_uiScale;
    g_st.page = page >= 0 ? page : keepPage;
    int w = S(900), h = S(800);
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;   // the search box is not painted over (no flicker)
    RECT rc{0, 0, w, h}; AdjustWindowRectEx(&rc, st, FALSE, WS_EX_DLGMODALFRAME);
    RECT pr; GetWindowRect(g_hwnd, &pr);
    if (IsIconic(g_hwnd)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &pr, 0);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    g_st.wnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"DieselSettings", L"Diesel Launcher - Settings", st,
                               pr.left + (pr.right - pr.left - ww) / 2, pr.top + (pr.bottom - pr.top - wh) / 2, ww, wh,
                               g_hwnd, nullptr, hi, nullptr);
    DarkTitle(g_st.wnd);
    g_stFind.clear();
    g_stSearch = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, S(44), S(58) + (S(34) - S(20)) / 2, S(200) - S(66), S(20), g_st.wnd, nullptr, hi, nullptr);
    SendMessageW(g_stSearch, WM_SETFONT, (WPARAM)g_editFont, TRUE);
    SendMessageW(g_stSearch, EM_SETCUEBANNER, TRUE, (LPARAM)L"Search settings");
    ShowWindow(g_st.wnd, SW_SHOW);
}
