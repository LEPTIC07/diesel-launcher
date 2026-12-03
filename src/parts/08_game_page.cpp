// Diesel Launcher - achievements, game page, background, main paint
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- Steam achievements (data shared by UI and fetch thread)
struct Ach { wstring api, name, desc, icon, iconGray; bool done = false, hidden = false; long long when = 0; double pct = -1; Bitmap* bmp = nullptr; };
struct AchSet { int state = 0; wstring err; vector<Ach> list; int done = 0; ULONGLONG fetched = 0; int gen = 0; };   // state: 1 loading, 2 ok, 3 error, 4 no achievements
static std::unordered_map<wstring, AchSet> g_ach;   // by appid, UI thread only
static int g_achGen = 0;
static bool g_achOpen = false; static int g_achScroll = 0, g_achFocus = -1, g_achMax = 0;   // full list overlay
static void RequestAch(const wstring& appid, bool force = false);
static vector<int> AchOrder(const AchSet& s) {   // unlocked (newest first), then locked (most common first)
    vector<int> o;
    for (int i = 0; i < (int)s.list.size(); i++) o.push_back(i);
    std::stable_sort(o.begin(), o.end(), [&](int a, int b) {
        const Ach& x = s.list[a]; const Ach& y = s.list[b];
        if (x.done != y.done) return x.done;
        if (x.done) return x.when > y.when;
        return x.pct > y.pct;
    });
    return o;
}
static wstring FmtDate(long long t);
static void PaintAchIcon(Graphics& g, const Ach& a, RectF r) {
    if (a.bmp) g.DrawImage(a.bmp, r);
    else { SolidBrush ph(C(0xffffff, 20)); g.FillRectangle(&ph, r); }
    if (!a.done && a.bmp) { SolidBrush dim(C(0x000000, 120)); g.FillRectangle(&dim, r); }
}

static void PaintButton(Graphics& g, RectF r, const wchar_t* text, HitType t) {
    SolidBrush b(Hov(t) ? C(COL_BTN_HOV) : C(COL_BTN));
    FillRound(g, &b, r, (REAL)S(3));
    DrawText(g, text, fInfo, Hov(t) ? C(0xffffff) : C(COL_TEXT), r, StringAlignmentCenter);
    AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), t);
}

static DWORD PlayC(bool top) {   // play button gradient, from Settings > Look
    bool h = Hov(H_PLAY);
    if (g_playCol == 1) return top ? (h ? Shade(COL_ACCENT, 25) : COL_ACCENT) : (h ? COL_ACCENT : Shade(COL_ACCENT, -30));
    if (g_playCol == 2) return top ? (h ? 0x47bfff : 0x1a9fff) : (h ? 0x2a8fe0 : 0x1a6fd0);
    return top ? (h ? 0x8ed629 : 0x75b022) : (h ? 0x6aa621 : 0x588a1b);
}
static void PaintDetail(Graphics& g, int W, int H) {
    Game& gm = g_games[g_sel];
    int x0 = SW(), top = TB(), mw = W - x0;
    int heroH = std::min((int)(mw / 3.1), (int)((H - top) * 0.55));
    heroH = std::max(heroH, S(220));
    if (g_pageStyle == 1) heroH = std::max(heroH, (int)((H - top) * 0.60));                       // cinema: big banner
    else if (g_pageStyle == 2) heroH = std::max(S(170), std::min(heroH, (int)((H - top) * 0.30)));  // minimal: slim banner
    if (g_heroFor != g_sel || g_heroW != mw || g_heroH != heroH) BuildHero(g_sel, mw, heroH);
    {   // blurred colour wash from the banner behind everything, darkened towards the bottom
        g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
        ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);
        g.DrawImage(g_ambient, Rect(x0, top, mw, H - top), 0, 0, 48, 18, UnitPixel, &ia);
        g.SetInterpolationMode(InterpolationModeBilinear);
        LinearGradientBrush dark(PointF(0, (REAL)top), PointF(0, (REAL)H + 1), C(COL_PAGE, 150), C(COL_PAGE, 245)); dark.SetWrapMode(WrapModeTileFlipXY);
        g.FillRectangle(&dark, x0, top, mw, H - top);
    }
    g.DrawImage(g_heroBmp, x0, top, mw, heroH);

    // logo (or big title) on the banner
    if (g_logoFor != g_sel) { delete g_logoImg; g_logoImg = LoadImg(gm.logo); g_logoFor = g_sel; }
    g_heroBox = Rect(x0, top, mw, heroH);
    if (g_logoEdit && !g_logoImg) g_logoEdit = false;
    if (g_logoImg) {
        double lx, ly, lw;
        if (g_logoEdit && g_ew > 0) { lx = g_ex; ly = g_ey; lw = g_ew; }
        else if (gm.logoAnchor >= 0 && gm.logoAW > 0) {   // anchored: fixed size, fixed distance from a corner / edge / centre
            double Wb = mw, Hb = heroH, asp = (double)g_logoImg->GetHeight() / g_logoImg->GetWidth();
            double Lw = std::min(gm.logoAW * g_scale, Wb * 0.95), Lh = Lw * asp;
            if (Lh > Hb * 0.95) { Lh = Hb * 0.95; Lw = Lh / asp; }
            int col = gm.logoAnchor % 3, row = gm.logoAnchor / 3;
            double Lx = col * Wb / 2 + gm.logoAX * g_scale - col * Lw / 2, Ly = row * Hb / 2 + gm.logoAY * g_scale - row * Lh / 2;
            Lx = std::max(0.0, std::min(Wb - Lw, Lx)); Ly = std::max(0.0, std::min(Hb - Lh, Ly));
            lx = Lx / Wb; ly = Ly / Hb; lw = Lw / Wb;
        }
        else if (gm.logoW > 0) { lx = gm.logoX; ly = gm.logoY; lw = gm.logoW; }
        else {   // default: bottom-left area of the banner
            RectF lbox((REAL)(x0 + S(40)), (REAL)(top + heroH * 0.2f), (REAL)(mw * 0.38f), (REAL)(heroH * 0.58f));
            RectF d = Fit(g_logoImg, lbox); d.Y = lbox.Y + lbox.Height - d.Height;
            lx = (d.X - x0) / mw; ly = (d.Y - top) / heroH; lw = d.Width / mw;
        }
        if (g_logoEdit && g_ew <= 0) { g_ex = lx; g_ey = ly; g_ew = lw; }
        REAL w = (REAL)(lw * mw), h = w * g_logoImg->GetHeight() / g_logoImg->GetWidth();
        g_logoRect = RectF((REAL)(x0 + lx * mw), (REAL)(top + ly * heroH), w, h);
        g.DrawImage(g_logoImg, g_logoRect);
    } else {
        RectF tr((REAL)(x0 + S(40)), (REAL)(top + heroH * 0.35f), (REAL)(mw - S(80)), (REAL)(heroH * 0.5f));
        RectF sh = tr; sh.Offset((REAL)S(2), (REAL)S(2));
        DrawText(g, gm.name, fBig, C(0x000000, 160), sh, StringAlignmentNear, StringAlignmentFar, true);
        DrawText(g, gm.name, fBig, C(0xffffff), tr, StringAlignmentNear, StringAlignmentFar, true);
    }

    // back pill
    RectF back((REAL)(x0 + S(16)), (REAL)(top + S(14)), (REAL)S(104), (REAL)S(30));
    SolidBrush bb(Hov(H_BACK) ? C(0x000000, 190) : C(0x000000, 120));
    FillRound(g, &bb, back, (REAL)S(15));
    DrawText(g, L"\u2039  LIBRARY", fInfo, C(0xffffff), back, StringAlignmentCenter);
    AddHit((int)back.X, (int)back.Y, (int)(back.X + back.Width), (int)(back.Y + back.Height), H_BACK);

    // action bar
    int by = top + heroH;
    SolidBrush bar(C(0x000000, 70));
    FillRound(g, &bar, RectF((REAL)(x0 + S(24)), (REAL)(by + S(4)), (REAL)(mw - S(48)), (REAL)S(76)), (REAL)S(8));
    RectF play((REAL)(x0 + S(40)), (REAL)(by + S(18)), (REAL)S(170), (REAL)S(48));
    bool run = gm.running != 0, inst = gm.installed;
    bool busy = !run && gm.steam && gm.dl != 0;   // Steam is downloading / updating / waiting to update
    if (!inst && !gm.artRequested && gm.steam && (gm.hero.empty() || gm.logo.empty())) {   // fetch banner + logo once
        gm.artRequested = true;
        HANDLE t = CreateThread(nullptr, 0, HeroFetch, new wstring(gm.appid), 0, nullptr);
        if (t) CloseHandle(t);
    }
    if (!run && inst && !busy) {   // soft glow around the play button
        for (int k = 3; k >= 1; k--) {
            SolidBrush gl(C(0x75b022, (BYTE)(Hov(H_PLAY) ? 26 : 16)));
            RectF gr = play; gr.Inflate((REAL)S(2 * k), (REAL)S(2 * k));
            FillRound(g, &gl, gr, (REAL)S(3 + 2 * k));
        }
    }
    DWORD c1 = run ? (Hov(H_PLAY) ? 0x3f8fe0 : 0x2f78c8) : (!inst || busy) ? (Hov(H_PLAY) ? 0x47bfff : 0x1a9fff) : PlayC(true);
    DWORD c2 = run ? (Hov(H_PLAY) ? 0x2f72bf : 0x235aa0) : (!inst || busy) ? (Hov(H_PLAY) ? 0x2a8fe0 : 0x1a6fd0) : PlayC(false);
    LinearGradientBrush pb(PointF(play.X, play.Y), PointF(play.X + play.Width, play.Y), C(c1), C(c2)); pb.SetWrapMode(WrapModeTileFlipXY);
    FillRound(g, &pb, play, (REAL)S(3));
    SolidBrush wht(C(0xffffff));
    bool arrow = !run && inst && !busy && !gm.child;   // the profiles arrow takes the right end of the button
    RectF content(play.X, play.Y, play.Width - (arrow ? S(34) : 0), play.Height);
    if (run) BtnContent(g, content, 1, L"STOP");   // running: the button closes the game, like Steam's STOP
    else if (busy) {   // Steam is busy with this game: progress inside the button
        if (gm.dlPct > 0 && DlBusy(gm)) {
            SolidBrush pf(C(0xffffff, 45));
            FillRound(g, &pf, RectF(play.X, play.Y, play.Width * std::min(1.0f, gm.dlPct), play.Height), (REAL)S(3));
        }
        DrawDlArrow(g, play.X + S(28), play.Y + play.Height / 2, (REAL)S(9), C(0xffffff), (REAL)S(2.5));
        RectF tr(play.X + S(48), play.Y, play.Width - S(52), play.Height);
        if (DlBusy(gm)) {
            wstring pc = DlPct(gm);
            DrawText(g, DlWord(gm), fTitle, C(0xffffff), RectF(tr.X, tr.Y + S(5), tr.Width, (REAL)S(20)));
            DrawText(g, pc.empty() ? wstring(L"Steam downloads") : pc, fInfo, C(0xffffff, 210), RectF(tr.X, tr.Y + S(24), tr.Width, (REAL)S(18)));
        } else BtnContent(g, content, 3, L"UPDATE");
    }
    else if (!inst) BtnContent(g, content, 2, L"INSTALL");
    else {
        auto pv = LoadProfiles(gm.key); int apn = ActiveProfile(gm.key, (int)pv.size());
        BtnContent(g, content, 0, L"PLAY", apn ? pv[apn - 1].name : L"");
    }
    AddHit((int)play.X, (int)play.Y, (int)(play.X + play.Width), (int)(play.Y + play.Height), H_PLAY);
    if (arrow) {   // little arrow on the button: launch profiles
        RectF pm(play.X + play.Width - S(34), play.Y, (REAL)S(34), play.Height);
        if (Hov(H_PLAYMENU)) { SolidBrush hb(C(0xffffff, 40)); FillRound(g, &hb, pm, (REAL)S(3)); }
        Pen sep(C(0xffffff, 80), 1); g.DrawLine(&sep, pm.X, pm.Y + S(10), pm.X, pm.Y + pm.Height - S(10));
        SolidBrush ar(C(0xffffff)); REAL ax = pm.X + pm.Width / 2, ay = pm.Y + pm.Height / 2;
        PointF tri[3] = {PointF(ax - S(5), ay - S(2.5)), PointF(ax + S(5), ay - S(2.5)), PointF(ax, ay + S(3.5))};
        g.FillPolygon(&ar, tri, 3);
        AddHit((int)pm.X, (int)pm.Y, (int)(pm.X + pm.Width), (int)(pm.Y + pm.Height), H_PLAYMENU);
    }

    // favorite star
    RectF fv((REAL)(W - S(40) - S(48) - S(10) - S(48)), play.Y, (REAL)S(48), play.Height);
    SolidBrush fb(Hov(H_FAV) ? C(COL_BTN_HOV) : C(COL_BTN));
    FillRound(g, &fb, fv, (REAL)S(3));
    {
        PointF st[10];
        REAL cx = fv.X + fv.Width / 2, cy2 = fv.Y + fv.Height / 2 + S(1), ro = (REAL)S(11), ri = (REAL)S(4.6);
        for (int k = 0; k < 10; k++) {
            double a = -3.14159265 / 2 + k * 3.14159265 / 5;
            REAL rr = (k % 2) ? ri : ro;
            st[k] = PointF(cx + (REAL)cos(a) * rr, cy2 + (REAL)sin(a) * rr);
        }
        if (gm.fav) { SolidBrush sb(C(0xf5c518)); g.FillPolygon(&sb, st, 10); }
        else { Pen sp(C(Hov(H_FAV) ? 0xffffff : COL_TEXT), (REAL)std::max(1, S(1.5))); g.DrawPolygon(&sp, st, 10); }
    }
    AddHit((int)fv.X, (int)fv.Y, (int)(fv.X + fv.Width), (int)(fv.Y + fv.Height), H_FAV);

    {   // stats right of the play button (download progress first while Steam is busy)
        REAL sx = play.X + play.Width + S(30);
        REAL btnLeft = fv.X - S(20);
        bool prog = gm.steam && !run && DlBusy(gm);
        if (prog && sx + S(200) < btnLeft) {
            REAL sw = std::min((REAL)S(300), btnLeft - sx);
            wstring val = gm.dlTotal > 0 ? FmtSize(gm.dlDone) + L" of " + FmtSize(gm.dlTotal) : wstring(gm.dl == 4 ? L"Checking files..." : L"Waiting for Steam...");
            if (!DlPct(gm).empty()) val += L"  ·  " + DlPct(gm);
            DrawText(g, DlWord(gm), fLabel, C(0x66c0f4), RectF(sx, (REAL)(by + S(20)), sw, (REAL)S(18)));
            DrawText(g, val, fItem, C(COL_TEXT), RectF(sx, (REAL)(by + S(38)), sw, (REAL)S(22)));
            RectF tr(sx, (REAL)(by + S(64)), sw, (REAL)S(4));
            SolidBrush tb(C(0xffffff, 35)); FillRound(g, &tb, tr, (REAL)S(2));
            if (gm.dlPct > 0) {
                SolidBrush fb(C(gm.dl == 2 || gm.dl == 3 ? 0x9aa0a6 : 0x1a9fff));
                FillRound(g, &fb, RectF(tr.X, tr.Y, std::max((REAL)S(4), tr.Width * std::min(1.0f, gm.dlPct)), tr.Height), (REAL)S(2));
            }
            sx += sw + S(30);
        }
        auto stat = [&](const wchar_t* label, const wstring& val, DWORD vc = 0) {
            if (sx + S(150) > btnLeft) return;   // not enough room next to the buttons
            DrawText(g, label, fLabel, C(COL_DIM), RectF(sx, (REAL)(by + S(22)), (REAL)S(200), (REAL)S(18)));
            DrawText(g, val, fItem, C(vc ? vc : COL_TEXT), RectF(sx, (REAL)(by + S(42)), std::min((REAL)S(190), btnLeft - sx - S(10)), (REAL)S(22)));
            sx += S(200);
        };
        stat(L"LAST PLAYED", run ? wstring(L"Now") : FmtDate(gm.lastPlayed), run ? 0x8ed629 : 0);
        stat(L"PLAY TIME", FmtPlay(gm.playSec));
        if (g_showSize && inst && gm.size) stat(L"SIZE ON DISK", FmtSize(gm.size));
        else if (gm.steam && !prog) stat(L"STATUS", L"Not installed", COL_DIM);
        if (gm.steam && gm.dl == 3 && inst) stat(L"STATUS", L"Update pending", 0x66c0f4);
    }

    {   // gear: opens the manage menu (customize, browse files, store page, ...)
        RectF gb((REAL)(W - S(40) - S(48)), play.Y, (REAL)S(48), play.Height);
        bool gh = Hov(H_MANAGE);
        SolidBrush gbb(gh ? C(COL_BTN_HOV) : C(COL_BTN));
        FillRound(g, &gbb, gb, (REAL)S(3));
        Pen gp(C(gh ? 0xffffff : COL_TEXT), (REAL)std::max(1, S(2)));
        REAL cx = gb.X + gb.Width / 2, cy2 = gb.Y + gb.Height / 2;
        for (int k = 0; k < 8; k++) {
            double a = k * 3.14159265 / 4;
            g.DrawLine(&gp, cx + (REAL)(cos(a) * S(6)), cy2 + (REAL)(sin(a) * S(6)), cx + (REAL)(cos(a) * S(10)), cy2 + (REAL)(sin(a) * S(10)));
        }
        g.DrawEllipse(&gp, cx - S(6), cy2 - S(6), (REAL)S(12), (REAL)S(12));
        SolidBrush dot(C(gh ? 0xffffff : COL_TEXT));
        g.FillEllipse(&dot, cx - S(2), cy2 - S(2), (REAL)S(4), (REAL)S(4));
        AddHit((int)gb.X, (int)gb.Y, (int)(gb.X + gb.Width), (int)(gb.Y + gb.Height), H_MANAGE);
    }

    if (g_logoEdit) {   // logo placement editor overlay
        RectF r = g_logoRect;
        SolidBrush tint(C(0xffffff, 25));
        g.FillRectangle(&tint, r);
        Pen dash(C(COL_ACCENT), (REAL)std::max(1, S(2)));
        dash.SetDashStyle(DashStyleDash);
        g.DrawRectangle(&dash, r);
        RectF hd(r.X + r.Width - S(7), r.Y + r.Height - S(7), (REAL)S(14), (REAL)S(14));
        SolidBrush hb(C(COL_ACCENT));
        g.FillRectangle(&hb, hd);
        AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_LOGO);
        AddHit((int)hd.X - S(4), (int)hd.Y - S(4), (int)(hd.X + hd.Width) + S(4), (int)(hd.Y + hd.Height) + S(4), H_LOGO_SIZE);

        if (g_snapX || g_snapY) {   // snap guides
            Pen gl(C(COL_ACCENT, 220), (REAL)std::max(1, S(1))); gl.SetDashStyle(DashStyleDash);
            REAL hx = g_heroBox.X, hy = g_heroBox.Y, hw = g_heroBox.Width, hh = g_heroBox.Height;
            if (g_snapX == 1) g.DrawLine(&gl, hx + hw / 2, hy, hx + hw / 2, hy + hh);
            if (g_snapX == 2) g.DrawLine(&gl, r.X, hy, r.X, hy + hh);
            if (g_snapX == 3) g.DrawLine(&gl, r.X + r.Width, hy, r.X + r.Width, hy + hh);
            if (g_snapY == 1) g.DrawLine(&gl, hx, hy + hh / 2, hx + hw, hy + hh / 2);
            if (g_snapY == 3) g.DrawLine(&gl, hx, r.Y + r.Height, hx + hw, r.Y + r.Height);
        }
        {
            wchar_t info[64]; swprintf(info, 64, L"%d%% wide", (int)lround(g_ew * 100));
            RectF sz(r.X, r.Y + r.Height + S(6), (REAL)S(90), (REAL)S(22));
            SolidBrush sb(C(0x000000, 170)); FillRound(g, &sb, sz, (REAL)S(11));
            DrawText(g, info, fLabel, C(0xffffff), sz, StringAlignmentCenter);
        }
        RectF tip((REAL)(x0 + mw / 2 - S(300)), (REAL)(top + S(14)), (REAL)S(600), (REAL)S(30));
        SolidBrush tb(C(0x000000, 160));
        FillRound(g, &tb, tip, (REAL)S(15));
        DrawText(g, g_padActive ? L"Stick: move  \u2022  LB / RB: size  \u2022  X: next anchor" : L"Drag: move (snaps to center and margins, Alt: free)  \u2022  scroll: size  \u2022  arrows: nudge",
                 fInfo, C(0xffffff), tip, StringAlignmentCenter);
        REAL bx = (REAL)(W - S(24));
        {   // anchor picker: a small banner with 9 points; the logo keeps its distance to the chosen one
            REAL pw = (REAL)S(176), ph = (REAL)S(104);
            RectF pr((REAL)(x0 + S(16)), (REAL)(top + S(54)), pw, ph);
            SolidBrush pb(C(0x000000, 180)); FillRound(g, &pb, pr, (REAL)S(8));
            static const wchar_t* AN[9] = {L"top left", L"top", L"top right", L"left", L"center", L"right", L"bottom left", L"bottom", L"bottom right"};
            wstring lbl = g_eAnchor < 0 ? L"STICKS TO: NOTHING" : L"STICKS TO: " + wstring(AN[g_eAnchor]);
            CharUpperBuffW(&lbl[0], (DWORD)lbl.size());
            DrawText(g, lbl, fLabel, C(0xffffff, 210), RectF(pr.X + S(10), pr.Y + S(4), pw - S(20), (REAL)S(18)));
            RectF mb(pr.X + S(12), pr.Y + S(26), pw - S(24), ph - S(38));   // mini banner
            Pen mbp(C(0xffffff, 60), 1); g.DrawRectangle(&mbp, mb);
            if (g_heroBox.Width > 0) {   // where the logo is now
                RectF lr(mb.X + (r.X - g_heroBox.X) / g_heroBox.Width * mb.Width, mb.Y + (r.Y - g_heroBox.Y) / g_heroBox.Height * mb.Height,
                         r.Width / g_heroBox.Width * mb.Width, r.Height / g_heroBox.Height * mb.Height);
                SolidBrush lb(C(0xffffff, 45)); g.FillRectangle(&lb, lr);
            }
            for (int k = 0; k < 9; k++) {
                REAL cx = mb.X + (k % 3) * mb.Width / 2, cy = mb.Y + (k / 3) * mb.Height / 2;
                bool on = g_eAnchor == k, hv = Hov(H_LOGO_ANCHOR, k);
                REAL d = (REAL)(on ? S(12) : S(9));
                SolidBrush cb(on ? C(COL_ACCENT) : C(0xffffff, hv ? 220 : 110));
                g.FillEllipse(&cb, cx - d / 2, cy - d / 2, d, d);
                AddHit((int)(cx - S(11)), (int)(cy - S(11)), (int)(cx + S(11)), (int)(cy + S(11)), H_LOGO_ANCHOR, k);
            }
        }
        struct { const wchar_t* t; HitType h; } btns[3] = {{L"Done", H_LOGO_DONE}, {L"Cancel", H_LOGO_CANCEL}, {L"Reset", H_LOGO_RESET}};
        for (auto& b : btns) {
            bx -= S(84);
            RectF br(bx, (REAL)(top + S(14)), (REAL)S(78), (REAL)S(30));
            bool done = b.h == H_LOGO_DONE;
            SolidBrush bbr(done ? (Hov(b.h) ? C(Shade(COL_ACCENT, 25)) : C(COL_ACCENT)) : (Hov(b.h) ? C(0x000000, 200) : C(0x000000, 150)));
            FillRound(g, &bbr, br, (REAL)S(3));
            DrawText(g, b.t, fInfo, C(0xffffff), br, StringAlignmentCenter);
            AddHit((int)br.X, (int)br.Y, (int)(br.X + br.Width), (int)(br.Y + br.Height), b.h);
        }
    }

    // details below
    REAL dy = (REAL)(by + S(110));
    RectF cv((REAL)(x0 + S(40)), dy, (REAL)S(150), (REAL)S(225));
    g_pgCoverRect = g_pageStyle == 0 ? cv : RectF();
    if (g_pageStyle == 0) {   // the cover only in the Steam layout
        SolidBrush sh(C(0x000000, 80)); RectF sr = cv; sr.Offset(0, (REAL)S(5)); FillRound(g, &sh, sr, (REAL)S(8));
        if (Bitmap* b = Cover(g_sel)) DrawCover(g, b, cv, (REAL)S(6));
        DrawStateBadge(g, gm, cv, 0);
        DrawStatusBadge(g, gm, cv);
    }
    REAL tx = g_pageStyle == 0 ? cv.X + cv.Width + S(30) : cv.X, tw = (REAL)(W - tx - S(40));
    // ---- achievements panel (right column)
    if (gm.steam && g_pgAch) {
        REAL aw = std::min((REAL)S(470), tw * 0.48f), ax = (REAL)(W - S(40)) - aw, ay = dy;
        tw = ax - tx - S(30);   // the info lines use the remaining width
        auto it = g_ach.find(gm.appid);
        if (!g_apiKey.empty() && (it == g_ach.end() || (it->second.state != 1 && GetTickCount64() - it->second.fetched > 600000))) RequestAch(gm.appid);
        it = g_ach.find(gm.appid);
        DrawText(g, L"ACHIEVEMENTS", fLabel, C(COL_DIM), RectF(ax, ay, aw, (REAL)S(18)));
        REAL cy = ay + S(24);
        if (g_apiKey.empty()) DrawText(g, L"Add a Steam Web API key in Settings > Steam to see achievements.", fInfo, C(COL_DIM), RectF(ax, cy, aw, (REAL)S(40)), StringAlignmentNear, StringAlignmentNear, true);
        else if (it == g_ach.end() || it->second.state == 1) DrawText(g, L"Loading...", fInfo, C(COL_DIM), RectF(ax, cy, aw, (REAL)S(20)));
        else if (it->second.state == 4) DrawText(g, L"This game has no achievements.", fInfo, C(COL_DIM), RectF(ax, cy, aw, (REAL)S(20)));
        else {
            AchSet& as = it->second;
            int total = (int)as.list.size();
            if (as.state == 3) DrawText(g, as.err, fInfo, C(0xe0a030), RectF(ax, cy, aw, (REAL)S(36)), StringAlignmentNear, StringAlignmentNear, true), cy += S(40);
            else {
                wstring t = std::to_wstring(as.done) + L" / " + std::to_wstring(total) + L"   (" + std::to_wstring(total ? as.done * 100 / total : 0) + L"%)";
                DrawText(g, t, fItem, C(0xffffff), RectF(ax, cy, aw, (REAL)S(22)));
                cy += S(28);
                SolidBrush tr(C(0xffffff, 30)); FillRound(g, &tr, RectF(ax, cy, aw, (REAL)S(6)), (REAL)S(3));
                if (total && as.done) { SolidBrush fb(C(COL_ACCENT)); FillRound(g, &fb, RectF(ax, cy, aw * as.done / total, (REAL)S(6)), (REAL)S(3)); }
                cy += S(18);
            }
            // icons: as many rows as fit
            REAL is = (REAL)S(44), ig = (REAL)S(8);
            int perRow = std::max(1, (int)((aw + ig) / (is + ig)));
            int rowsFit = std::max(1, (int)((H - S(70) - cy) / (is + ig)));
            vector<int> order = AchOrder(as);
            int shown = std::min((int)order.size(), perRow * std::min(rowsFit, 4));
            if (shown < (int)order.size()) shown = std::max(0, shown - 1);   // leave room for "+N"
            int hoverIdx = -1; RectF hoverRect;
            for (int k = 0; k < shown; k++) {
                RectF r(ax + (k % perRow) * (is + ig), cy + (k / perRow) * (is + ig), is, is);
                PaintAchIcon(g, as.list[order[k]], r);
                if (Hov(H_ACH, k)) { hoverIdx = order[k]; hoverRect = r; Pen hp(C(COL_ACCENT), (REAL)S(2)); g.DrawRectangle(&hp, r); }
                AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_ACH, k);
            }
            int rowsUsed = (shown + (shown < (int)order.size() ? 1 : 0) + perRow - 1) / perRow;
            if (shown < (int)order.size()) {
                int k = shown;
                RectF r(ax + (k % perRow) * (is + ig), cy + (k / perRow) * (is + ig), is, is);
                SolidBrush mb(C(0xffffff, Hov(H_ACHALL) ? 50 : 25)); g.FillRectangle(&mb, r);
                DrawText(g, L"+" + std::to_wstring(order.size() - shown), fLabel, C(0xffffff), r, StringAlignmentCenter);
                AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_ACHALL);
            }
            REAL by2 = cy + rowsUsed * (is + ig) + S(4);
            if (total) {
                RectF vb(ax, by2, (REAL)S(150), (REAL)S(30));
                SolidBrush b(C(0xffffff, Hov(H_ACHALL, -1) && g_hovI == 1 ? 40 : 20)); FillRound(g, &b, vb, (REAL)S(15));
                DrawText(g, L"View all", fInfo, C(COL_TEXT), vb, StringAlignmentCenter);
                AddHit((int)vb.X, (int)vb.Y, (int)(vb.X + vb.Width), (int)(vb.Y + vb.Height), H_ACHALL, 1);
            }
            if (hoverIdx >= 0) {   // tooltip above the icon
                const Ach& a = as.list[hoverIdx];
                bool secret = a.hidden && !a.done;
                wstring nm = secret ? L"Hidden achievement" : a.name, ds = secret ? L"Keep playing to find out." : a.desc;
                wstring st = a.done ? L"Unlocked " + FmtDate(a.when) : L"Locked";
                if (a.pct >= 0) { wchar_t b[32]; swprintf(b, 32, L"  ·  %.1f%% of players", a.pct); st += b; }
                REAL tw2 = (REAL)S(300), th2 = (REAL)S(86);
                REAL tx2 = std::min(hoverRect.X, (REAL)(W - S(16)) - tw2), ty2 = hoverRect.Y - th2 - S(8);
                SolidBrush tb(C(Shade(COL_TITLE, 8), 248)); FillRound(g, &tb, RectF(tx2, ty2, tw2, th2), (REAL)S(6));
                Pen tp(C(COL_ACCENT, 140), 1); GraphicsPath pp; RoundPath(pp, RectF(tx2, ty2, tw2, th2), (REAL)S(6)); g.DrawPath(&tp, &pp);
                DrawText(g, nm, fItem, C(0xffffff), RectF(tx2 + S(12), ty2 + S(8), tw2 - S(24), (REAL)S(20)));
                DrawText(g, ds, fInfo, C(COL_TEXT), RectF(tx2 + S(12), ty2 + S(29), tw2 - S(24), (REAL)S(34)), StringAlignmentNear, StringAlignmentNear, true);
                DrawText(g, st, fInfo, C(a.done ? COL_ACCENT : COL_DIM), RectF(tx2 + S(12), ty2 + th2 - S(24), tw2 - S(24), (REAL)S(18)));
            }
        }
    }
    // ---- info column: name, chips, stat tiles, details
    DrawText(g, gm.name, fHead, C(0xffffff), RectF(tx, dy - S(4), tw, (REAL)S(30)));
    REAL ly = dy + S(36);
    if (g_pgChips) {   // chips
        REAL cx = tx, chH = (REAL)S(28);
        auto chip = [&](const wstring& t, DWORD col, bool dot, int code = -1) {   // code: what a click shows in the library
            RectF need; g.MeasureString(t.c_str(), -1, fLabel, PointF(0, 0), &need);
            REAL w = need.Width + S(20) + (dot ? S(12) : 0);
            if (cx > tx && cx + w > tx + tw) { cx = tx; ly += chH + S(6); }
            RectF r(cx, ly, w, chH);
            bool hv = code >= 0 && Hov(H_PGCHIP, code);
            SolidBrush b(C(col, hv ? 90 : 40)); FillRound(g, &b, r, chH / 2);
            if (code >= 0) AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_PGCHIP, code);
            Pen p(C(col, 120), 1); GraphicsPath pp; RoundPath(pp, r, chH / 2); g.DrawPath(&p, &pp);
            REAL ix = r.X + S(10);
            if (dot) { SolidBrush d(C(col)); g.FillEllipse(&d, ix, r.Y + chH / 2 - S(3), (REAL)S(6), (REAL)S(6)); ix += S(12); }
            DrawText(g, t, fLabel, C(0xffffff, 235), RectF(ix, r.Y, w, chH));
            cx += w + S(6);
        };
        {
            wstring src = gm.steam || gm.epic ? L"" : CustStr(gm.key, L"Source");   // imported from GOG / EA / Ubisoft
            CharUpperBuffW(src.empty() ? nullptr : &src[0], (DWORD)src.size());
            chip(gm.steam ? L"STEAM" : gm.epic ? L"EPIC GAMES" : src.empty() ? L"ADDED BY YOU" : src, gm.steam ? 0x1a9fff : gm.epic ? 0xcfcfcf : src == L"GOG" ? 0xa66bd6 : src == L"EA" ? 0xff4747 : src == L"UBISOFT" ? 0x2f7de1 : 0x8a8f98, false, gm.steam ? 4 : gm.epic ? 15 : 5);
        }
        if (gm.child) chip(L"LAUNCH PROFILE", 0xe0a030, false);   // shown as its own game (menu > Open the main game)
        if (run) chip(L"PLAYING", 0x75b022, true);
        else if (gm.steam && gm.dl) { wstring pc = DlPct(gm); chip(DlWord(gm) + (pc.empty() ? L"" : L"  " + pc), 0x1a9fff, true, 7); }
        if (!run) {
            if (inst) chip(L"INSTALLED", 0x75b022, true, 0);
            else if (!(gm.steam && gm.dl)) chip(L"NOT INSTALLED", 0x9aa0a6, true, 8);
        }
        if (gm.fav) chip(L"★ FAVORITE", 0xf5c518, false, 6);
        if (gm.hidden) chip(L"HIDDEN", 0xe0a030, false, 200);
        if (gm.status) { wstring u = STATUS_NAMES[gm.status]; CharUpperBuffW(&u[0], (DWORD)u.size()); chip(u, STATUS_COL[gm.status], true, 8 + gm.status); }
        for (int ci = 0; ci < (int)gm.cols.size(); ci++) { wstring u = gm.cols[ci]; CharUpperBuffW(&u[0], (DWORD)u.size()); chip(u, COL_ACCENT, false, 1000 + ci); }
        ly += chH + S(22);
    }
    {   // details
        auto line = [&](const wchar_t* k, const wstring& v, DWORD vc = 0) {
            DrawText(g, k, fLabel, C(COL_DIM), RectF(tx, ly, (REAL)S(110), (REAL)S(24)));
            DrawText(g, v, fInfo, C(vc ? vc : COL_TEXT), RectF(tx + S(110), ly, tw - S(110), (REAL)S(24)));
            ly += S(28);
        };
        if (gm.steam) line(L"APP ID", gm.appid);
        if (inst && g_pgLoc) {   // location: click to open the folder
            wstring loc = gm.steam ? gm.dir : gm.exe;
            RectF row(tx - S(8), ly - S(2), tw + S(8), (REAL)S(28));
            bool h = Hov(H_BROWSE);
            if (h) { SolidBrush hb(C(0xffffff, 16)); FillRound(g, &hb, row, (REAL)S(5)); }
            DrawText(g, L"LOCATION", fLabel, C(COL_DIM), RectF(tx, ly, (REAL)S(110), (REAL)S(24)));
            REAL fx = tx + S(110), fy = ly + S(6);   // small folder icon
            SolidBrush fb(C(h ? COL_ACCENT : COL_DIM));
            g.FillRectangle(&fb, RectF(fx, fy, (REAL)S(7), (REAL)S(3)));
            g.FillRectangle(&fb, RectF(fx, fy + S(2), (REAL)S(16), (REAL)S(11)));
            DrawText(g, loc, fInfo, C(h ? 0xffffff : COL_TEXT), RectF(fx + S(24), ly, tw - S(134), (REAL)S(24)));
            AddHit((int)row.X, (int)row.Y, (int)(row.X + row.Width), (int)(row.Y + row.Height), H_BROWSE);
            ly += S(28);
        }
        if (g_pgLength) {   // length: your own estimate, with a link to HowLongToBeat
            DrawText(g, L"LENGTH", fLabel, C(COL_DIM), RectF(tx, ly + S(2), (REAL)S(110), (REAL)S(24)));
            wstring lt = gm.hltb > 0 ? L"About " + std::to_wstring((int)(gm.hltb + 0.5)) + L" h  (your estimate - click to change)" : L"Add how long it takes";
            StringFormat nw2; nw2.SetFormatFlags(StringFormatFlagsNoWrap);
            RectF m2; g.MeasureString(lt.c_str(), -1, fInfo, PointF(0, 0), &nw2, &m2);
            RectF lr(tx + S(110), ly, m2.Width + S(8), (REAL)S(26));
            bool hv = Hov(H_HLTB);
            DrawText(g, lt, fInfo, C(hv ? 0xffffff : gm.hltb > 0 ? COL_TEXT : COL_DIM), lr);
            AddHit((int)lr.X, (int)lr.Y, (int)(lr.X + lr.Width), (int)(lr.Y + lr.Height), H_HLTB);
            RectF hl(lr.X + lr.Width + S(10), ly, (REAL)S(150), (REAL)S(26));
            if (hl.X + hl.Width < tx + tw) {
                bool hh = Hov(H_HLTBLINK);
                SolidBrush hb(C(hh ? COL_ACCENT : 0xffffff, hh ? 230 : 20)); FillRound(g, &hb, hl, (REAL)S(13));
                DrawText(g, L"HowLongToBeat  \u2197", fLabel, C(0xffffff), hl, StringAlignmentCenter);
                AddHit((int)hl.X, (int)hl.Y, (int)(hl.X + hl.Width), (int)(hl.Y + hl.Height), H_HLTBLINK);
            }
            ly += S(34);
        }
        if (g_pgTools) {   // tools: shortcuts that belong to this game (mod manager, saves, wiki...)
            auto tools = LoadTools(gm.key);
            StringFormat nw; nw.SetFormatFlags(StringFormatFlagsNoWrap);
            DrawText(g, L"TOOLS", fLabel, C(COL_DIM), RectF(tx, ly + S(2), (REAL)S(110), (REAL)S(24)));
            REAL px = tx + S(110), py = ly;
            for (size_t k = 0; k <= tools.size(); k++) {
                bool add = k == tools.size();
                wstring t = add ? L"+  Add tool" : tools[k].name;
                RectF m; g.MeasureString(t.c_str(), -1, fLabel, PointF(0, 0), &nw, &m);
                REAL w = std::min(m.Width + S(28), (REAL)S(220));
                if (px + w > tx + tw && px > tx + S(110)) { px = tx + S(110); py += S(34); }
                RectF r(px, py, w, (REAL)S(28));
                bool hv = add ? Hov(H_TOOLADD) : Hov(H_TOOL, (int)k);
                if (add) { Pen dp(C(0xffffff, hv ? 120 : 60), 1); dp.SetDashStyle(DashStyleDash); GraphicsPath pp; RoundPath(pp, r, (REAL)S(14)); g.DrawPath(&dp, &pp); }
                else { SolidBrush b(C(hv ? COL_ACCENT : 0xffffff, hv ? 230 : 20)); FillRound(g, &b, r, (REAL)S(14)); }
                DrawText(g, t, fLabel, C(hv ? 0xffffff : add ? COL_DIM : COL_TEXT), RectF(r.X + S(14), r.Y, r.Width - S(20), r.Height));
                AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), add ? H_TOOLADD : H_TOOL, add ? -1 : (int)k);
                px += w + S(6);
            }
            ly = py + S(38);
        }
        if (!gm.args.empty()) line(L"ARGUMENTS", gm.args);
        { auto pr = g_problems.find(g_sel); if (pr != g_problems.end()) line(L"PROBLEM", pr->second, 0xe0a030); }
    }
    if (ly + S(44) < H)
        DrawText(g, L"Right-click a game to customize   ·   Enter = play   ·   Esc = back", fInfo, C(COL_DIM),
                 RectF(tx, ly + S(14), tw, (REAL)S(22)));
}

static Bitmap* g_bgBmp = nullptr; static int g_bgW = 0, g_bgH = 0;
static int g_bgGame = -2;   // which game's banner the cached background shows
static int LastPlayedGame() {
    int best = -1;
    for (int i = 0; i < (int)g_games.size(); i++) {
        Game& g = g_games[i];
        if (g.removed || g.hidden || g.lastPlayed <= 0) continue;
        if (best < 0 || g.lastPlayed > g_games[best].lastPlayed) best = i;
    }
    return best;
}
static vector<uint32_t> g_bgPx;
static void PaintBackground(Graphics& g, int W, int H) {
    int x0 = SW(), w = W - x0, h = H - TB();
    if (w <= 0 || h <= 0) return;
    int bgGame = g_bgMode == 2 ? LastPlayedGame() : -1;
    if (!g_bgBmp || g_bgW != w || g_bgH != h || bgGame != g_bgGame) {
        delete g_bgBmp;
        g_bgBmp = new Bitmap(w, h, PixelFormat32bppPARGB);
        g_bgW = w; g_bgH = h; g_bgGame = bgGame;
        Graphics b(g_bgBmp);
        b.SetSmoothingMode(SmoothingModeAntiAlias);
        LinearGradientBrush lg(PointF(0, 0), PointF(0, (REAL)h + 1), C(COL_MAIN_TOP), C(COL_MAIN_BOT)); lg.SetWrapMode(WrapModeTileFlipXY);
        b.FillRectangle(&lg, 0, 0, w, h);
        Image* im = nullptr;
        if (g_bgMode == 1) im = LoadImg(g_bgImage);
        else if (g_bgMode == 2 && bgGame >= 0) {
            Game& gm = g_games[bgGame];
            im = LoadImg(gm.hero);
            if (!im) im = LoadImg(gm.header);
            if (!im) im = LoadImg(gm.cover);
        }
        if (im) {   // blur = draw small, then stretch back up smoothly
            int k = 1 + g_bgBlur * 3;
            int sw = std::max(1, w / k), sh = std::max(1, h / k);
            Bitmap small(sw, sh, PixelFormat32bppPARGB);
            {
                Graphics gs(&small);
                gs.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                gs.SetPixelOffsetMode(PixelOffsetModeHighQuality);
                DrawFill(gs, im, RectF(0, 0, (REAL)sw, (REAL)sh), 0.4f);
            }
            delete im;
            b.SetInterpolationMode(k > 1 ? InterpolationModeHighQualityBilinear : InterpolationModeHighQualityBicubic);
            b.SetPixelOffsetMode(PixelOffsetModeHighQuality);
            ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);
            b.DrawImage(&small, Rect(0, 0, w, h), 0, 0, sw, sh, UnitPixel, &ia);
            int a1 = g_bgDim * 255 / 100, a2 = std::min(255, a1 + 50);   // darker towards the bottom for readability
            LinearGradientBrush dim(PointF(0, 0), PointF(0, (REAL)h + 1), C(COL_MAIN_TOP, (BYTE)a1), C(COL_MAIN_BOT, (BYTE)a2)); dim.SetWrapMode(WrapModeTileFlipXY);
            b.FillRectangle(&dim, 0, 0, w, h);
        } else {
            GraphicsPath p;   // faint accent glow, top left
            p.AddEllipse(RectF(-w * 0.35f, -h * 0.9f, w * 1.1f, h * 1.5f));
            PathGradientBrush pg(&p);
            pg.SetCenterColor(C(COL_ACCENT, 22));
            Color edge = C(COL_ACCENT, 0); int n = 1;
            pg.SetSurroundColors(&edge, &n);
            b.FillPath(&pg, &p);
        }
        g_bgPx.assign((size_t)w * h, 0);   // plain pixels for the per-frame copy
        BitmapData bd; Rect lr(0, 0, w, h);
        if (g_bgBmp->LockBits(&lr, ImageLockModeRead, PixelFormat32bppPARGB, &bd) == Ok) {
            for (int r = 0; r < h; r++) memcpy(&g_bgPx[(size_t)r * w], (BYTE*)bd.Scan0 + (size_t)r * bd.Stride, (size_t)w * 4);
            g_bgBmp->UnlockBits(&bd);
        } else g_bgPx.clear();
    }
    Rect cb;
    if (g_bbBits && &g == g_rawG && g_bgPx.size() == (size_t)w * h && x0 + w <= g_bbBW && TB() + h <= g_bbBH && RawClip(g, cb) && cb.X <= x0 && cb.Y <= TB()) {
        g.Flush(FlushIntentionSync);
        for (int r = 0; r < h; r++) memcpy(g_bbBits + (size_t)(TB() + r) * g_bbBW + x0, &g_bgPx[(size_t)r * w], (size_t)w * 4);
    } else OpaqueBlit(g, g_bgBmp, x0, TB());
}

// Xbox button hints in the bottom right corner (only while a controller is being used)
// full achievement list on top of the game page
static int g_achFilter = 0, g_achSort = 0; static ULONGLONG g_achOpenT = 0;   // filter: all / unlocked / locked; sort: default / rarest / newest / name
static const wchar_t* ACH_SORTS[4] = {L"Default", L"Rarest first", L"Newest first", L"Name"};
static vector<int> AchView(const AchSet& as) {   // the list as shown: filtered and sorted
    vector<int> o = AchOrder(as), r;
    for (int i : o) { const Ach& a = as.list[i]; if (g_achFilter == 0 || (g_achFilter == 1 && a.done) || (g_achFilter == 2 && !a.done)) r.push_back(i); }
    if (g_achSort == 1) std::stable_sort(r.begin(), r.end(), [&](int a, int b) { double x = as.list[a].pct, y = as.list[b].pct; return (x < 0 ? 101 : x) < (y < 0 ? 101 : y); });
    else if (g_achSort == 2) std::stable_sort(r.begin(), r.end(), [&](int a, int b) { return as.list[a].when > as.list[b].when; });
    else if (g_achSort == 3) std::stable_sort(r.begin(), r.end(), [&](int a, int b) { return _wcsicmp(as.list[a].name.c_str(), as.list[b].name.c_str()) < 0; });
    return r;
}
static void RarityTag(double pct, wstring& name, DWORD& col) {
    if (pct < 0) { name.clear(); col = COL_DIM; }
    else if (pct < 5) { name = L"Ultra rare"; col = 0xf5c518; }
    else if (pct < 15) { name = L"Very rare"; col = 0xbd93f9; }
    else if (pct < 35) { name = L"Rare"; col = 0x5aa9e6; }
    else { name = L"Common"; col = 0x8a8f98; }
}
static void PaintAchOverlay(Graphics& g, int W, int H) {
    if (!g_achOpen || !g_detail || g_sel < 0) { g_achOpen = false; return; }
    Game& gm = g_games[g_sel];
    auto it = g_ach.find(gm.appid);
    if (it == g_ach.end() || it->second.list.empty()) { g_achOpen = false; return; }
    AchSet& as = it->second;
    double ak = AnimKf(AN_PANELS);
    float q = ak <= 0 ? 1.f : (float)std::min(1.0, (GetTickCount64() - g_achOpenT) / (220.0 * ak)); q = 1 - (1 - q) * (1 - q);
    if (q < 1) Animate();
    SolidBrush veil(C(0x000000, (BYTE)(170 * q))); g.FillRectangle(&veil, 0, 0, W, H);
    AddHit(0, 0, W, H, H_ACHBG);
    REAL pw = std::min((REAL)S(860), W * 0.86f), ph = H * 0.86f, px = (W - pw) / 2, py = (H - ph) / 2 + (1 - q) * S(30);
    SolidBrush pb(C(Shade(COL_PAGE, 6))); FillRound(g, &pb, RectF(px, py, pw, ph), (REAL)S(12));
    { Pen pe(C(0xffffff, 18), 1); GraphicsPath pp; RoundPath(pp, RectF(px, py, pw, ph), (REAL)S(12)); g.DrawPath(&pe, &pp); }
    AddHit((int)px, (int)py, (int)(px + pw), (int)(py + ph), H_ACHPANEL);
    // header: name, progress
    DrawText(g, L"ACHIEVEMENTS", fLabel, C(COL_ACCENT), RectF(px + S(24), py + S(18), pw, (REAL)S(18)));
    DrawText(g, gm.name, fHead, C(0xffffff), RectF(px + S(24), py + S(38), pw - S(260), (REAL)S(30)));
    int total = (int)as.list.size(); double frac = total ? (double)as.done / total : 0;
    {
        wchar_t b[64]; swprintf(b, 64, L"%d of %d  ·  %d%%", as.done, total, (int)lround(frac * 100));
        DrawText(g, b, fItem, C(as.done == total ? 0xf5c518 : COL_TEXT), RectF(px + pw - S(300), py + S(40), (REAL)S(230), (REAL)S(26)), StringAlignmentFar);
        RectF bar(px + S(24), py + S(78), pw - S(48), (REAL)S(6));
        SolidBrush bb(C(0xffffff, 22)); FillRound(g, &bb, bar, (REAL)S(3));
        LinearGradientBrush fb(PointF(bar.X, 0), PointF(bar.X + bar.Width + 1, 0), C(COL_ACCENT), C(as.done == total ? 0xf5c518 : Shade(COL_ACCENT, 30))); fb.SetWrapMode(WrapModeTileFlipXY);
        if (frac > 0) FillRound(g, &fb, RectF(bar.X, bar.Y, (REAL)(bar.Width * frac * q), bar.Height), (REAL)S(3));
    }
    RectF xb(px + pw - S(52), py + S(18), (REAL)S(32), (REAL)S(32));
    SolidBrush xbb(C(0xffffff, Hov(H_ACHCLOSE) ? 45 : 18)); g.FillEllipse(&xbb, xb);
    {
        Pen xp(C(0xffffff), (REAL)std::max(1, S(2)));
        REAL cxx = xb.X + xb.Width / 2, cyy = xb.Y + xb.Height / 2, k = (REAL)S(6);
        g.DrawLine(&xp, cxx - k, cyy - k, cxx + k, cyy + k);
        g.DrawLine(&xp, cxx - k, cyy + k, cxx + k, cyy - k);
    }
    AddHit((int)xb.X, (int)xb.Y, (int)(xb.X + xb.Width), (int)(xb.Y + xb.Height), H_ACHCLOSE);
    // filter chips + sort
    {
        StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
        int cnt[3] = {total, as.done, total - as.done};
        static const wchar_t* fn[3] = {L"All", L"Unlocked", L"Locked"};
        REAL cx = px + S(24), cy = py + S(98);
        for (int k = 0; k < 3; k++) {
            wstring t = wstring(fn[k]) + L"  " + std::to_wstring(cnt[k]);
            RectF mb; g.MeasureString(t.c_str(), -1, fInfo, PointF(0, 0), &nsf, &mb);
            RectF r(cx, cy, mb.Width + S(26), (REAL)S(30));
            bool on = g_achFilter == k, hv = Hov(H_ACHFILT, k);
            SolidBrush b(on ? C(COL_ACCENT, 230) : C(0xffffff, hv ? 34 : 14)); FillRound(g, &b, r, r.Height / 2);
            DrawText(g, t, fInfo, C(on || hv ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_ACHFILT, k);
            cx += r.Width + S(8);
        }
        wstring st = wstring(L"Sort: ") + ACH_SORTS[g_achSort];
        RectF mb; g.MeasureString(st.c_str(), -1, fInfo, PointF(0, 0), &nsf, &mb);
        RectF r(px + pw - S(24) - mb.Width - S(30), cy, mb.Width + S(30), (REAL)S(30));
        SolidBrush b(C(0xffffff, Hov(H_ACHSORT) ? 34 : 14)); FillRound(g, &b, r, r.Height / 2);
        DrawText(g, st, fInfo, C(Hov(H_ACHSORT) ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
        AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_ACHSORT);
    }
    REAL ly = py + S(142), lh = ph - S(156), rh = (REAL)S(72);
    vector<int> order = AchView(as);
    g_achMax = std::max(0, (int)(order.size() * rh - lh));
    g_achScroll = std::max(0, std::min(g_achScroll, g_achMax));
    if (g_achFocus >= (int)order.size()) g_achFocus = (int)order.size() - 1;
    GraphicsState st = g.Save();
    g.SetClip(RectF(px, ly, pw, lh), CombineModeIntersect);
    if (order.empty()) DrawText(g, g_achFilter == 1 ? L"Nothing unlocked yet." : L"Everything unlocked - well done.", fItem, C(COL_DIM), RectF(px, ly + S(20), pw, (REAL)S(40)), StringAlignmentCenter);
    for (int k = 0; k < (int)order.size(); k++) {
        REAL y = ly + k * rh - g_achScroll;
        if (y + rh < ly || y > ly + lh) continue;
        const Ach& a = as.list[order[k]];
        bool secret = a.hidden && !a.done;
        RectF row(px + S(14), y, pw - S(28), rh - S(6));
        if (k == g_achFocus) { SolidBrush fb(C(COL_ACCENT, 40)); FillRound(g, &fb, row, (REAL)S(8)); }
        else if (a.done) { SolidBrush zb(C(0xffffff, 9)); FillRound(g, &zb, row, (REAL)S(8)); }
        RectF ic(row.X + S(10), row.Y + S(8), (REAL)S(50), (REAL)S(50));
        PaintAchIcon(g, a, ic);
        if (a.done) { Pen ip(C(0xf5c518, 200), (REAL)S(1.5)); g.DrawRectangle(&ip, ic); }
        REAL tx = row.X + S(76), tw = row.Width - S(76) - S(210);
        DrawText(g, secret ? L"Hidden achievement" : a.name, fItem, C(a.done ? 0xffffff : COL_TEXT), RectF(tx, row.Y + S(10), tw, (REAL)S(22)));
        DrawText(g, secret ? L"Keep playing to find out." : a.desc, fInfo, C(COL_DIM), RectF(tx, row.Y + S(34), tw, (REAL)S(22)));
        // right side: date (or locked) and rarity with a small bar
        REAL rx = row.X + row.Width - S(200);
        DrawText(g, a.done ? L"Unlocked " + FmtDate(a.when) : L"Locked", fInfo, C(a.done ? COL_ACCENT : COL_DIM), RectF(rx, row.Y + S(8), (REAL)S(190), (REAL)S(20)), StringAlignmentFar);
        if (a.pct >= 0) {
            wstring rn; DWORD rc; RarityTag(a.pct, rn, rc);
            wchar_t b[48]; swprintf(b, 48, L"%s  %.1f%%", rn.c_str(), a.pct);
            DrawText(g, b, fLabel, C(rc), RectF(rx, row.Y + S(30), (REAL)S(190), (REAL)S(18)), StringAlignmentFar);
            RectF pbar(rx + S(90), row.Y + S(52), (REAL)S(100), (REAL)S(4));
            SolidBrush pbg(C(0xffffff, 20)); FillRound(g, &pbg, pbar, (REAL)S(2));
            SolidBrush pfg(C(rc)); FillRound(g, &pfg, RectF(pbar.X, pbar.Y, (REAL)(pbar.Width * std::min(1.0, a.pct / 100)), pbar.Height), (REAL)S(2));
        }
    }
    g.Restore(st);
}
static void AchFocusMove(int d) {
    auto it = g_ach.find(g_games[g_sel].appid);
    if (it == g_ach.end()) return;
    int n = (int)AchView(it->second).size();
    if (!n) return;
    g_achFocus = std::max(0, std::min(n - 1, (g_achFocus < 0 ? 0 : g_achFocus + d)));
    RECT cr; GetClientRect(g_hwnd, &cr);
    int rh = S(72), lh = (int)(cr.bottom * 0.86f) - S(156);
    if (g_achFocus * rh < g_achScroll) g_achScroll = g_achFocus * rh;
    else if ((g_achFocus + 1) * rh > g_achScroll + lh) g_achScroll = (g_achFocus + 1) * rh - lh;
    Snd(SND_HOVER);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void PaintPadHints(Graphics& g, int W, int H) {
    if (!g_padHints || !g_padConnected || !g_padActive) return;
    struct Item { int btn; wstring text; };   // btn: 0 A, 1 B, 2 X, 3 Y, 4 LB/RB, 5 Menu
    vector<Item> items;
    if (g_osk.h) items = {{0, L"Type"}, {1, L"Delete"}, {5, L"Done"}};
    else if (!g_menuDone) items = {{0, L"Select"}, {1, L"Close"}};
    else if (g_achOpen) items = {{1, L"Close"}};
    else if (g_homeEdit) items = {{0, L"Select"}, {4, L"Move row"}, {1, L"Done"}};
    else if (g_fltOpen) items = {{0, L"Toggle"}, {1, L"Close"}};
    else if (g_viewOpen) items = {{0, L"Open"}, {1, L"Close"}};
    else if (g_sortOpen) items = {{0, L"Sort"}, {1, L"Close"}};
    else if (g_artOpen) items = {{0, L"Use this picture"}, {1, L"Close"}};
    else if (g_logoEdit) items = {{0, L"Done"}, {1, L"Cancel"}};
    else if (!g_pendingCol.empty()) items = {{0, L"Pick"}, {3, L"Add"}, {1, L"Cancel"}};
    else if (g_detail && g_sel >= 0) {
        Game& gm = g_games[g_sel];
        items = {{0, L"Select"}, {3, gm.fav ? L"Unfavorite" : L"Favorite"}, {2, L"Menu"}, {4, L"Prev / Next"}, {1, L"Back"}};
    } else {
        items = {{0, L"Select"}};
        if (g_hovT == H_TILE || g_hovT == H_SIDE) { items.push_back({3, g_games[g_hovI].fav ? L"Unfavorite" : L"Favorite"}); items.push_back({2, L"Menu"}); }
        items.push_back({4, L"Views"});
        items.push_back({5, L"Options"});
    }
    static const DWORD col[4] = {0x5dbb2f, 0xe0433b, 0x3a8ee8, 0xf2c12e};
    static const wchar_t* let[4] = {L"A", L"B", L"X", L"Y"};
    REAL bh = (REAL)S(24), gapI = (REAL)S(18), pad = (REAL)S(14);
    vector<REAL> wid; REAL total = pad * 2 - gapI;
    for (auto& it : items) {
        RectF m; g.MeasureString(it.text.c_str(), -1, fInfo, PointF(0, 0), &m);
        REAL iw = (it.btn == 4 ? S(46) : bh) + S(8) + m.Width;
        wid.push_back(iw); total += iw + gapI;
    }
    REAL h = (REAL)S(40), x = W - S(24) - total, y = H - S(20) - h;
    SolidBrush bg(C(0x000000, 170));
    FillRound(g, &bg, RectF(x, y, total, h), h / 2);
    REAL cx = x + pad, cy = y + (h - bh) / 2;
    for (size_t i = 0; i < items.size(); i++) {
        auto& it = items[i];
        if (it.btn <= 3) {
            SolidBrush b(C(col[it.btn])); g.FillEllipse(&b, cx, cy, bh, bh);
            DrawText(g, let[it.btn], fLabel, C(0xffffff), RectF(cx, cy, bh, bh), StringAlignmentCenter);
            cx += bh;
        } else if (it.btn == 4) {
            SolidBrush b(C(0xffffff, 55)); FillRound(g, &b, RectF(cx, cy, (REAL)S(46), bh), (REAL)S(6));
            DrawText(g, L"LB RB", fLabel, C(0xffffff), RectF(cx, cy, (REAL)S(46), bh), StringAlignmentCenter);
            cx += S(46);
        } else {
            SolidBrush b(C(0xffffff, 55)); g.FillEllipse(&b, cx, cy, bh, bh);
            Pen p(C(0xffffff), (REAL)S(1.5));
            for (int k = -1; k <= 1; k++) g.DrawLine(&p, cx + S(7), cy + bh / 2 + k * S(4), cx + bh - S(7), cy + bh / 2 + k * S(4));
            cx += bh;
        }
        DrawText(g, it.text, fInfo, C(0xffffff), RectF(cx + S(8), y, wid[i], h));
        cx += wid[i] - (it.btn == 4 ? S(46) : bh) + gapI;
    }
}

static HDC g_bbDC = nullptr; static HBITMAP g_bbBmp = nullptr; static HGDIOBJ g_bbOld = nullptr;
static Bitmap* g_bbGp = nullptr; static int g_bbW = 0, g_bbH = 0;
static void EnsureBackBuffer(HDC hdc, int W, int H) {
    if (g_bbGp && g_bbW == W && g_bbH == H) return;
    if (g_bbDC) { delete g_bbGp; SelectObject(g_bbDC, g_bbOld); DeleteObject(g_bbBmp); DeleteDC(g_bbDC); }
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    g_bbBmp = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    g_bbDC = CreateCompatibleDC(hdc);
    g_bbOld = SelectObject(g_bbDC, g_bbBmp);
    g_bbGp = new Bitmap(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)bits);
    g_bbW = W; g_bbH = H;
    g_bbBits = (uint32_t*)bits; g_bbBW = W; g_bbBH = H;
}
static void PaintBulkBar(Graphics& g, int W, int H);
static void Paint(HDC hdc) {
    RECT cr; GetClientRect(g_hwnd, &cr);
    int W = cr.right, H = cr.bottom;
    if (W <= 0 || H <= 0) return;
    EnsureBackBuffer(hdc, W, H);
    {
        Graphics g(g_bbGp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetInterpolationMode(InterpolationModeBilinear);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g.SetCompositingQuality(CompositingQualityHighSpeed);
        g_hits.clear();
        g_rawG = &g; g_scaledBudget = 6;
        if (g_bp) PaintBP(g, W, H); else {
        PaintBackground(g, W, H);
        if (g_mini) {} else if (g_detail && g_sel >= 0) { PaintDetail(g, W, H); PageFade(g, W, H, true); } else { PaintGrid(g, W, H); PageFade(g, W, H, false); PaintFilterPanel(g); PaintViewPanel(g, H); PaintSortPanel(g); PaintHomeEdit(g, W, H); }
        PaintTileDrag(g);
        PaintAutoMark(g);
        TrackHover(); if (!(g_detail && g_sel >= 0)) PaintHoverCard(g, W, H); PaintTooltip(g, W, H);
        if (!g_collapsed || g_mini) PaintSidebarCached(g, H);
        PaintBulkBar(g, W, H);
        if (g_mini) PaintMiniTitle(g, W); else PaintTitle(g, W);
        PaintAchOverlay(g, W, H);
        PaintArtPicker(g, W, H);
        if (g_padActive && g_hovT != H_TILE && g_hovT != H_COLCARD && g_hovT != H_NONE) { RECT fr; if (FindFocusRect(fr)) DrawFocusRing(g, fr); }
        PaintPadHints(g, W, H);
        }
        g_rawG = nullptr;
    }
    GdiFlush();
    BitBlt(hdc, 0, 0, W, H, g_bbDC, 0, 0, SRCCOPY);
}
