// Diesel Launcher - drawing helpers, background cover loader
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

// ---------------------------------------------------------------- drawing helpers
static Color C(DWORD rgb, BYTE a = 255) { return Color(a, (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }
static COLORREF CR(DWORD rgb) { return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }

// Theme colours (set from library.ini: Theme=graphite|steam|midnight, plus optional overrides)
static DWORD COL_TITLE, COL_SIDE, COL_SIDE_HOV, COL_SIDE_SEL, COL_MAIN_TOP, COL_MAIN_BOT, COL_PAGE,
             COL_TEXT, COL_DIM, COL_ACCENT, COL_FIELD, COL_LINE, COL_BTN, COL_BTN_HOV, COL_PH, COL_PH_TOP;

static DWORD Shade(DWORD c, int d) {
    int r = std::max(0, std::min(255, (int)((c >> 16) & 255) + d));
    int g = std::max(0, std::min(255, (int)((c >> 8) & 255) + d));
    int b = std::max(0, std::min(255, (int)(c & 255) + d));
    return (r << 16) | (g << 8) | b;
}
static bool IniColor(const wchar_t* key, DWORD& out) {
    wstring s = IniStr(L"Launcher", key);
    if (s.empty()) return false;
    if (s[0] == L'#') s.erase(0, 1);
    out = wcstoul(s.c_str(), nullptr, 16) & 0xffffff;
    return true;
}
struct ThemeDef {
    const wchar_t* id; const wchar_t* name;
    DWORD title, side, sideHov, sideSel, mainTop, mainBot, page, text, dim, accent, field;
};
static const ThemeDef THEMES[] = {
    {L"graphite", L"Graphite", 0x111214, 0x18191c, 0x232529, 0x31343a, 0x222428, 0x161719, 0x1a1b1e, 0xdcdde0, 0x8b8e94, 0x5aa9e6, 0x27292d},
    {L"midnight", L"Midnight", 0x000000, 0x0b0b0d, 0x18191c, 0x26282d, 0x101113, 0x050506, 0x0a0a0b, 0xe4e4e6, 0x7c7d83, 0x9d8cff, 0x1b1c1f},
    {L"steam",    L"Steam",    0x171a21, 0x1e2329, 0x2a313b, 0x3d4c5e, 0x243447, 0x171d25, 0x1b2838, 0xc7d5e0, 0x8f98a0, 0x66c0f4, 0x2a3039},
    {L"diesel",   L"Diesel",   0x0c0b0a, 0x141210, 0x1f1c19, 0x2c2823, 0x1c1916, 0x0f0d0c, 0x151311, 0xe8e2da, 0x958b80, 0xf5a524, 0x231f1b},
    {L"nord",     L"Nord",     0x242933, 0x2b303b, 0x343a46, 0x3e4554, 0x323846, 0x272c36, 0x2e3440, 0xe5e9f0, 0x9aa3b3, 0x88c0d0, 0x3b4252},
    {L"dracula",  L"Dracula",  0x1e1f29, 0x232430, 0x2d2f3d, 0x393b4d, 0x2a2c39, 0x1c1d26, 0x22232e, 0xf8f8f2, 0x9aa0bd, 0xbd93f9, 0x30323f},
    {L"forest",   L"Forest",   0x0d1410, 0x121b15, 0x1a261e, 0x24352a, 0x18241c, 0x0c120e, 0x131c16, 0xdfe9e1, 0x87998b, 0x5fbf77, 0x1d2a21},
    {L"ember",    L"Ember",    0x140c0b, 0x1b1110, 0x271816, 0x36201d, 0x241614, 0x110a09, 0x1a100f, 0xf0e2df, 0xa08b87, 0xff5a3c, 0x2a1a18},
    {L"ocean",    L"Ocean",    0x08141a, 0x0d1b22, 0x13262f, 0x1b3440, 0x12252e, 0x08121a, 0x0e1c24, 0xdcebf0, 0x7f98a3, 0x2ec4b6, 0x162a33},
    {L"rose",     L"Rose",     0x151012, 0x1c1518, 0x281e22, 0x37292f, 0x241b1f, 0x120d0f, 0x1b1418, 0xf1e4e8, 0xa08d94, 0xff7aa2, 0x2a1f24},
    {L"synthwave",L"Synthwave",0x120b1f, 0x170f28, 0x221638, 0x2f1f4d, 0x22144a, 0x0e0820, 0x170f2c, 0xf2e9ff, 0x9a8fbf, 0xff3cac, 0x261a40},
};
static const int THEME_COUNT = sizeof(THEMES) / sizeof(THEMES[0]);
static int ThemeIndex() {
    wstring t = Lower(IniStr(L"Launcher", L"Theme", L"graphite"));
    for (int i = 0; i < THEME_COUNT; i++) if (t == THEMES[i].id) return i;
    return 0;
}
static void LoadTheme() {
    const ThemeDef& d = THEMES[ThemeIndex()];
    COL_TITLE = d.title; COL_SIDE = d.side; COL_SIDE_HOV = d.sideHov; COL_SIDE_SEL = d.sideSel;
    COL_MAIN_TOP = d.mainTop; COL_MAIN_BOT = d.mainBot; COL_PAGE = d.page;
    COL_TEXT = d.text; COL_DIM = d.dim; COL_ACCENT = d.accent; COL_FIELD = d.field;
    DWORD c;
    if (IniColor(L"Background", c)) { COL_MAIN_TOP = Shade(c, 10); COL_MAIN_BOT = c; COL_PAGE = c; }
    if (IniColor(L"Sidebar", c)) { COL_SIDE = c; COL_SIDE_HOV = Shade(c, 12); COL_SIDE_SEL = Shade(c, 26); COL_TITLE = Shade(c, -8); }
    if (IniColor(L"Accent", c)) COL_ACCENT = c;
    if (IniColor(L"TextColor", c)) COL_TEXT = c;
    COL_LINE = Shade(COL_PAGE, 22); COL_BTN = Shade(COL_PAGE, 32); COL_BTN_HOV = Shade(COL_PAGE, 52);
    COL_PH = Shade(COL_PAGE, 12); COL_PH_TOP = Shade(COL_PAGE, 34);
}

static void RoundPath(GraphicsPath& p, RectF r, REAL rad) {
    static const REAL rk[3] = {0.f, 1.f, 1.8f};
    rad = std::min(rad * rk[std::max(0, std::min(2, g_roundMode))], std::min(r.Width, r.Height) / 2);
    if (rad < 0.75f) { p.AddRectangle(r); return; }
    REAL d = rad * 2;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}
static void FillRound(Graphics& g, Brush* b, RectF r, REAL rad) { GraphicsPath p; RoundPath(p, r, rad); g.FillPath(b, &p); }
// download arrow into a tray, centred at (cx, cy), k = half height
static void DrawDlArrow(Graphics& g, REAL cx, REAL cy, REAL k, Color c, REAL w) {
    Pen p(c, w); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
    g.DrawLine(&p, cx, cy - k, cx, cy + k * 0.4f);
    g.DrawLine(&p, cx - k * 0.55f, cy - k * 0.15f, cx, cy + k * 0.4f);
    g.DrawLine(&p, cx + k * 0.55f, cy - k * 0.15f, cx, cy + k * 0.4f);
    g.DrawLine(&p, cx - k * 0.75f, cy + k, cx + k * 0.75f, cy + k);
}
// what Steam is doing with a game, as a short word
static wstring DlWord(const Game& gm) {
    switch (gm.dl) {
    case 1: return gm.installed ? L"UPDATING" : L"DOWNLOADING";
    case 2: return L"PAUSED";
    case 3: return gm.installed ? L"UPDATE" : L"QUEUED";
    case 4: return L"VERIFYING";
    }
    return L"";
}
static bool DlBusy(const Game& gm) { return gm.dl == 1 || gm.dl == 2 || gm.dl == 4 || (gm.dl == 3 && !gm.installed); }
static wstring DlPct(const Game& gm) { return gm.dlPct >= 0 && gm.dl != 4 ? std::to_wstring((int)(gm.dlPct * 100)) + L"%" : L""; }

static void DrawText(Graphics& g, const wstring& s, Font* f, Color c, RectF r,
                     StringAlignment h = StringAlignmentNear, StringAlignment v = StringAlignmentCenter, bool wrap = false) {
    StringFormat sf;
    sf.SetAlignment(h); sf.SetLineAlignment(v);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    if (!wrap) sf.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);   // a line taller than its box (bigger text size) is not cut off
    SolidBrush b(c);
    g.DrawString(s.c_str(), -1, f, r, &sf, &b);
}
static Font* FitFont(Graphics& g, const wchar_t* t, Font* f, Font* smaller, REAL maxW) {   // button labels: a smaller font instead of "..."
    StringFormat nf; nf.SetFormatFlags(StringFormatFlagsNoWrap); RectF m;
    g.MeasureString(t, -1, f, PointF(0, 0), &nf, &m);
    return m.Width <= maxW ? f : smaller;
}

// Scale image to fill the rect, cropping the overflow (anchorY 0 = top, 0.5 = center)
static void DrawFill(Graphics& g, Image* im, RectF d, REAL anchorY = 0.5f) {
    REAL iw = (REAL)im->GetWidth(), ih = (REAL)im->GetHeight();
    REAL k = std::max(d.Width / iw, d.Height / ih);
    REAL sw = d.Width / k, sh = d.Height / k;
    g.DrawImage(im, d, (iw - sw) / 2, (ih - sh) * anchorY, sw, sh, UnitPixel);
}
static RectF Fit(Image* im, RectF box) {
    REAL iw = (REAL)im->GetWidth(), ih = (REAL)im->GetHeight();
    REAL k = std::min(box.Width / iw, box.Height / ih);
    return RectF(box.X, box.Y + (box.Height - ih * k) / 2, iw * k, ih * k);
}
static Image* LoadImg(const wstring& p) {
    if (!Exists(p)) return nullptr;
    Image* im = Image::FromFile(p.c_str());
    if (im && im->GetLastStatus() == Ok) return im;
    delete im; return nullptr;
}

// ---------------------------------------------------------------- background cover loader
static int g_perRow = 6;              // games per row in the grid (2..12); tile size follows the window width
static int g_tileW, g_tileH;
static bool g_tileInit = false;
static volatile LONG g_gen = 0;      // bumps whenever the cover size changes
static HWND g_hwnd, g_edit;
static CRITICAL_SECTION g_cs;
static HANDLE g_evt;
struct Job { int idx, gen, w, h, kind = 0; };   // kind 0 = cover, 1 = sidebar thumbnail
static vector<Job> g_queue;
static const int ROW_MIN = 2, ROW_MAX = 12;

static Bitmap* MakeCover(Game& src, int w, int h);
// Large (up to 256px) shell icon of a file, with alpha, cropped to its visible pixels
static Bitmap* IconBitmap(const wstring& path) {
    static const GUID kIID_IImageList = {0x46eb5926, 0x582e, 0x4017, {0x9f, 0xdf, 0xe8, 0x99, 0x8d, 0xaa, 0x09, 0x50}};
    SHFILEINFOW sfi{};
    if (!SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX)) return nullptr;
    IImageList* il = nullptr; HICON hi = nullptr;
    if (SUCCEEDED(SHGetImageList(SHIL_JUMBO, kIID_IImageList, (void**)&il)) && il) { il->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hi); il->Release(); }
    if (!hi) return nullptr;
    ICONINFO ii{};
    if (!GetIconInfo(hi, &ii) || !ii.hbmColor) { DestroyIcon(hi); if (ii.hbmMask) DeleteObject(ii.hbmMask); return nullptr; }
    BITMAP bm; GetObject(ii.hbmColor, sizeof(bm), &bm);
    int w = bm.bmWidth, h = bm.bmHeight;
    vector<DWORD> px((size_t)w * h), mk((size_t)w * h);
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    HDC dc = GetDC(nullptr);
    GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS);
    bool alpha = false;
    for (DWORD p : px) if (p >> 24) { alpha = true; break; }
    if (!alpha && ii.hbmMask && GetDIBits(dc, ii.hbmMask, 0, h, mk.data(), &bi, DIB_RGB_COLORS))
        for (size_t k = 0; k < px.size(); k++) px[k] = (px[k] & 0xffffff) | ((mk[k] & 0xffffff) ? 0 : 0xff000000u);
    ReleaseDC(nullptr, dc);
    DeleteObject(ii.hbmColor); if (ii.hbmMask) DeleteObject(ii.hbmMask); DestroyIcon(hi);
    int x0 = w, y0 = h, x1 = -1, y1 = -1;   // jumbo lists pad small icons into the top-left corner
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if ((px[(size_t)y * w + x] >> 24) > 8) {
        x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y);
    }
    if (x1 < 0) return nullptr;
    int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
    Bitmap* out = new Bitmap(cw, ch, PixelFormat32bppARGB);
    BitmapData bd; Rect r(0, 0, cw, ch);
    if (out->LockBits(&r, ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Ok) {
        for (int y = 0; y < ch; y++) memcpy((BYTE*)bd.Scan0 + (size_t)y * bd.Stride, &px[(size_t)(y + y0) * w + x0], (size_t)cw * 4);
        out->UnlockBits(&bd);
    }
    return out;
}
// Fast picture loading through WIC: decodes straight to the needed size (JPEG decoding at reduced size is much faster).
// fill = crop to exactly tw x th; otherwise fit inside. Returns nullptr if the file can't be read.
static Bitmap* WicLoad(const wstring& path, int tw, int th, bool fill, float anchorY = 0.5f) {
    if (path.empty() || tw <= 0 || th <= 0) return nullptr;
    thread_local IWICImagingFactory* fac = nullptr;
    if (!fac && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&fac))) { fac = nullptr; return nullptr; }
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapScaler* sc = nullptr; IWICFormatConverter* cv = nullptr;
    Bitmap* out = nullptr;
    if (SUCCEEDED(fac->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &fr))) {
        UINT iw = 0, ih = 0; fr->GetSize(&iw, &ih);
        if (iw && ih) {
            double k = fill ? std::max((double)tw / iw, (double)th / ih) : std::min((double)tw / iw, (double)th / ih);
            UINT sw = std::max(1u, (UINT)ceil(iw * k)), sh = std::max(1u, (UINT)ceil(ih * k));
            if (!fill) { tw = (int)sw; th = (int)sh; }
            tw = std::min(tw, (int)sw); th = std::min(th, (int)sh);
            if (SUCCEEDED(fac->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, sw, sh, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(fac->CreateFormatConverter(&cv)) &&
                SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                out = new Bitmap(tw, th, PixelFormat32bppPARGB);
                BitmapData bd; Rect r(0, 0, tw, th);
                if (out->LockBits(&r, ImageLockModeWrite, PixelFormat32bppPARGB, &bd) == Ok) {
                    WICRect src{(INT)((sw - tw) / 2), (INT)((sh - th) * anchorY), tw, th};
                    HRESULT hr = cv->CopyPixels(&src, (UINT)bd.Stride, (UINT)(bd.Stride * th), (BYTE*)bd.Scan0);
                    out->UnlockBits(&bd);
                    if (FAILED(hr)) { delete out; out = nullptr; }
                } else { delete out; out = nullptr; }
            }
        }
    }
    if (cv) cv->Release(); if (sc) sc->Release(); if (fr) fr->Release(); if (dec) dec->Release();
    return out;
}

static Bitmap* MakeCoverImpl(Game& g, int w, int h);
static volatile LONG g_coverRound = 0;   // > 0: covers get rounded corners baked in (Big Picture: no clipping per frame)
static void RoundCorners(Bitmap* b, int r) {
    if (!b || r <= 0) return;
    int w = (int)b->GetWidth(), h = (int)b->GetHeight();
    r = std::min(r, std::min(w, h) / 2);
    BitmapData bd; Rect rc(0, 0, w, h);
    if (b->LockBits(&rc, ImageLockModeRead | ImageLockModeWrite, PixelFormat32bppPARGB, &bd) != Ok) return;
    for (int y = 0; y < r; y++) for (int x = 0; x < r; x++) {
        double dx = r - x - 0.5, dy = r - y - 0.5, d = sqrt(dx * dx + dy * dy);
        double cov = std::max(0.0, std::min(1.0, r - d + 0.5));
        if (cov >= 1) continue;
        int px[4][2] = {{x, y}, {w - 1 - x, y}, {x, h - 1 - y}, {w - 1 - x, h - 1 - y}};
        for (auto& q : px) {
            BYTE* p = (BYTE*)bd.Scan0 + q[1] * bd.Stride + q[0] * 4;
            for (int c = 0; c < 4; c++) p[c] = (BYTE)(p[c] * cov);
        }
    }
    b->UnlockBits(&bd);
}
static Bitmap* MakeCover(Game& src, int w, int h) {
    Game g;   // snapshot the strings: the UI thread may change name/artwork meanwhile
    EnterCriticalSection(&g_cs);
    g.name = src.name; g.cover = src.cover; g.header = src.header; g.exe = src.exe;
    g.phStyle = src.phStyle; g.phHue = src.phHue;
    LeaveCriticalSection(&g_cs);
    return MakeCoverImpl(g, w, h);
}
static Bitmap* MakeCoverImpl(Game& g, int w, int h) {
    Bitmap* b = new Bitmap(w, h, PixelFormat32bppPARGB);
    Graphics gr(b);
    gr.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    gr.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    gr.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    if (g_coverAspect == 2 && !g.header.empty())   // wide covers: the landscape header art fits best
        if (Bitmap* hb = WicLoad(g.header, w, h, true)) {
            if ((int)hb->GetWidth() == w && (int)hb->GetHeight() == h) { delete b; return hb; }
            gr.DrawImage(hb, RectF(0, 0, (REAL)w, (REAL)h)); delete hb; return b;
        }
    if (Bitmap* fast = WicLoad(g.cover, w, h, true)) {
        if ((int)fast->GetWidth() == w && (int)fast->GetHeight() == h) { delete b; return fast; }
        gr.DrawImage(fast, RectF(0, 0, (REAL)w, (REAL)h)); delete fast; return b;
    }
    if (Image* im = LoadImg(g.cover)) { DrawFill(gr, im, RectF(0, 0, (REAL)w, (REAL)h)); delete im; return b; }

    // No portrait art: build a cover from what we have (header art, exe icon or just the name)
    REAL W = (REAL)w, Hh = (REAL)h, m = W / 13.0f;
    unsigned hsh = 2166136261u; for (wchar_t ch : g.name) { hsh ^= (unsigned)towlower(ch); hsh *= 16777619u; }
    auto hsv = [](double hue, double sat, double val) -> DWORD {
        double c = val * sat, x = c * (1 - fabs(fmod(hue / 60.0, 2) - 1)), mm = val - c, r = 0, gg = 0, bb = 0;
        if (hue < 60) { r = c; gg = x; } else if (hue < 120) { r = x; gg = c; } else if (hue < 180) { gg = c; bb = x; }
        else if (hue < 240) { gg = x; bb = c; } else if (hue < 300) { r = x; bb = c; } else { r = c; bb = x; }
        return ((DWORD)((r + mm) * 255) << 16) | ((DWORD)((gg + mm) * 255) << 8) | (DWORD)((bb + mm) * 255);
    };
    double hue = g.phHue >= 0 ? g.phHue : hsh % 360;
    Image* hd = nullptr;
    if (g.phStyle <= 1) { hd = WicLoad(g.header, w, h, false); if (!hd) hd = LoadImg(g.header); }
    if (hd) {   // blurred, darkened header as the background
        int sw = std::max(4, w / 14), sh = std::max(6, h / 14);
        Bitmap small(sw, sh, PixelFormat32bppPARGB);
        { Graphics sg(&small); sg.SetInterpolationMode(InterpolationModeHighQualityBilinear); DrawFill(sg, hd, RectF(0, 0, (REAL)sw, (REAL)sh)); }
        ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);
        gr.SetInterpolationMode(InterpolationModeHighQualityBilinear);
        gr.DrawImage(&small, Rect(0, 0, w, h), 0, 0, sw, sh, UnitPixel, &ia);
        gr.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        SolidBrush dim(C(0x000000, 120)); gr.FillRectangle(&dim, 0, 0, w, h);
    } else {   // colour from the name, so every game gets its own
        LinearGradientBrush lg(PointF(0, 0), PointF(W * 0.6f, Hh), C(hsv(hue, 0.55, 0.42)), C(hsv(fmod(hue + 35, 360), 0.65, 0.10))); lg.SetWrapMode(WrapModeTileFlipXY);
        gr.FillRectangle(&lg, 0, 0, w, h);
        Pen st(C(0xffffff, 7), std::max(1.0f, W / 90));   // fine diagonal texture
        for (REAL k = -Hh; k < W; k += W / 11) gr.DrawLine(&st, k, Hh, k + Hh, (REAL)0);
    }
    wstring fam = g_fontName;
    FontFamily ff(fam.c_str());
    FontFamily ffb(L"Segoe UI");
    FontFamily& fm = ff.IsAvailable() ? ff : ffb;
    Font f(&fm, (REAL)std::max(11, w / 9), FontStyleBold, UnitPixel);
    if (hd) {   // the header itself, framed
        REAL dh = W * hd->GetHeight() / hd->GetWidth(), y = Hh * 0.17f;
        SolidBrush sh(C(0x000000, 110)); gr.FillRectangle(&sh, RectF(0, y + W / 40, W, dh));
        gr.DrawImage(hd, RectF(0, y, W, dh));
        Pen edge(C(0xffffff, 40), 1); gr.DrawLine(&edge, 0.f, y, W, y); gr.DrawLine(&edge, 0.f, y + dh - 1, W, y + dh - 1);
        delete hd;
    } else if (Bitmap* ic = (g.exe.empty() || g.phStyle == 3) ? nullptr : IconBitmap(g.exe)) {   // non-Steam game: its icon on a glass tile
        REAL ts = W * 0.44f, tx = (W - ts) / 2, ty = Hh * 0.34f - ts / 2;
        GraphicsPath tp; RoundPath(tp, RectF(tx, ty, ts, ts), ts * 0.22f);
        SolidBrush tb(C(0xffffff, 22)); gr.FillPath(&tb, &tp);
        Pen tbo(C(0xffffff, 55), std::max(1.0f, W / 120)); gr.DrawPath(&tbo, &tp);
        REAL is = ts * 0.68f, k = is / std::max(ic->GetWidth(), ic->GetHeight());
        REAL iw = ic->GetWidth() * k, ih = ic->GetHeight() * k;
        gr.DrawImage(ic, RectF(tx + (ts - iw) / 2, ty + (ts - ih) / 2, iw, ih));
        delete ic;
    } else {   // big initial
        wstring ini = g.name.empty() ? L"?" : g.name.substr(0, 1);
        CharUpperBuffW(&ini[0], 1);
        Font big(&fm, W * 0.62f, FontStyleBold, UnitPixel);
        DrawText(gr, ini, &big, C(0xffffff, 34), RectF(0, Hh * 0.08f, W, Hh * 0.55f), StringAlignmentCenter, StringAlignmentCenter);
    }
    // name at the bottom over a dark fade, with a short accent bar
    LinearGradientBrush fade(PointF(0, Hh * 0.52f), PointF(0, Hh + 1), C(0x000000, 0), C(0x000000, 200)); fade.SetWrapMode(WrapModeTileFlipXY);
    gr.FillRectangle(&fade, RectF(0, Hh * 0.52f, W, Hh * 0.48f + 1));
    RectF tr(m, Hh * 0.5f, W - 2 * m, Hh * 0.5f - m);
    StringFormat sf; sf.SetAlignment(StringAlignmentNear); sf.SetLineAlignment(StringAlignmentFar); sf.SetTrimming(StringTrimmingEllipsisWord);
    RectF need; gr.MeasureString(g.name.c_str(), -1, &f, RectF(0, 0, tr.Width, tr.Height), &sf, &need);
    REAL barY = tr.Y + tr.Height - need.Height - W / 22;
    SolidBrush acc(C(COL_ACCENT)); gr.FillRectangle(&acc, RectF(m + 1, barY, W * 0.16f, std::max(2.0f, W / 55)));
    SolidBrush sh2(C(0x000000, 140)); RectF trs = tr; trs.Offset(0, std::max(1.0f, W / 150));
    gr.DrawString(g.name.c_str(), -1, &f, trs, &sf, &sh2);
    SolidBrush tw(C(0xffffff)); gr.DrawString(g.name.c_str(), -1, &f, tr, &sf, &tw);
    return b;
}

static DWORD WINAPI Loader(LPVOID) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // for the shell icon list
    for (;;) {
        WaitForSingleObject(g_evt, INFINITE);
        for (;;) {
            Job j{-1, 0, 0, 0, 0};
            EnterCriticalSection(&g_cs);
            if (!g_queue.empty()) { j = g_queue.back(); g_queue.pop_back(); }   // newest first = what's on screen
            LeaveCriticalSection(&g_cs);
            if (j.idx < 0) break;
            if (j.kind == 1) {   // sidebar thumbnail: decode the cover straight at tiny size
                Game& g = g_games[j.idx];
                wstring path, header;
                EnterCriticalSection(&g_cs); path = g.cover; header = g.header; LeaveCriticalSection(&g_cs);
                Bitmap* t = WicLoad(path, j.w, j.h, true);
                if (!t) t = WicLoad(header, j.w, j.h, true);
                if (!t) { t = new Bitmap(j.w, j.h, PixelFormat32bppPARGB); Graphics tg(t); tg.Clear(C(COL_PH_TOP)); }
                Bitmap* old = (Bitmap*)InterlockedExchangePointer((PVOID*)&g.thumb, t);
                PostMessageW(g_hwnd, WM_APP + 5, (WPARAM)j.idx, (LPARAM)old);
                continue;
            }
            if (j.gen != g_gen) continue;                  // size changed meanwhile; will be re-requested
            Game& g = g_games[j.idx];
            if (GetTickCount64() - g.lastUse > 1500) { InterlockedExchange(&g.queuedGen, -1); continue; }   // no longer on screen
            Bitmap* b = MakeCover(g, j.w, j.h);
            if (g_coverRound > 0) RoundCorners(b, (int)g_coverRound);
            Bitmap* old = (Bitmap*)InterlockedExchangePointer((PVOID*)&g.coverBmp, b);
            InterlockedExchange(&g.bmpGen, j.gen);
            PostMessageW(g_hwnd, WM_APP, (WPARAM)j.idx, (LPARAM)old);   // UI thread frees the old bitmap
        }
    }
}
// keep memory flat with big libraries: free covers that have not been on screen for a while
static void EvictCovers() {
    const int MAXC = 180, KEEP = 130;
    vector<int> loaded;
    for (int i = 0; i < (int)g_games.size(); i++) if (g_games[i].coverBmp) loaded.push_back(i);
    if ((int)loaded.size() <= MAXC) return;
    std::sort(loaded.begin(), loaded.end(), [](int a, int b) { return g_games[a].lastUse < g_games[b].lastUse; });
    ULONGLONG now = GetTickCount64();
    int count = (int)loaded.size();
    for (int i : loaded) {
        if (count <= KEEP) break;
        Game& g = g_games[i];
        if (now - g.lastUse < 3000) break;   // recently visible: keep
        delete (Bitmap*)InterlockedExchangePointer((PVOID*)&g.coverBmp, nullptr);
        InterlockedExchange(&g.bmpGen, -1); InterlockedExchange(&g.queuedGen, -1);
        count--;
    }
}
static void BuildProfileGames() {
    std::unordered_map<wstring, int> have;
    for (int i = 0; i < (int)g_games.size(); i++) if (g_games[i].child && !g_games[i].removed) have[Lower(g_games[i].key)] = i;
    std::unordered_set<wstring> keep;
    size_t n = g_games.size();
    for (size_t i = 0; i < n; i++) {
        if (g_games[i].child || g_games[i].removed) continue;
        Game p; { const Game& src = g_games[i];   // copy what a child needs (push_back below may move the vector)
            p.key = src.key; p.name = src.name; p.appid = src.appid; p.dir = src.dir; p.exe = src.exe; p.args = src.args; p.workDir = src.workDir;
            p.cover = src.cover; p.hero = src.hero; p.logo = src.logo; p.header = src.header; p.installed = src.installed; p.steam = src.steam;
            p.epic = src.epic; p.epicNs = src.epicNs; p.epicId = src.epicId; p.size = src.size; p.added = src.added;
            p.logoX = src.logoX; p.logoY = src.logoY; p.logoW = src.logoW; p.logoAnchor = src.logoAnchor; p.logoAX = src.logoAX; p.logoAY = src.logoAY; p.logoAW = src.logoAW; }
        for (auto& pr : LoadProfiles(p.key)) {
            if (!pr.split) continue;
            Game c = p;
            c.key = p.key + L"@" + pr.id; c.child = true; c.parentKey = p.key; c.profId = pr.id;
            c.name = p.name + L" (" + pr.name + L")";
            keep.insert(Lower(c.key));
            ApplyCustom(c);
            auto it = have.find(Lower(c.key));
            if (it == have.end()) { g_games.push_back(c); continue; }
            Game& e = g_games[it->second];   // already there: refresh what may have changed
            bool art = e.name != c.name || e.cover != c.cover;
            EnterCriticalSection(&g_cs);
            e.name = c.name; e.origName = c.origName; e.cover = c.cover; e.hero = c.hero; e.logo = c.logo; e.header = c.header;
            e.origCover = c.origCover; e.origHero = c.origHero; e.origLogo = c.origLogo; e.installed = c.installed; e.dir = c.dir; e.exe = c.exe;
            LeaveCriticalSection(&g_cs);
            if (art) ResetCover(e);
        }
    }
    for (auto& kv : have) if (!keep.count(kv.first)) g_games[kv.second].removed = true;   // profile deleted or no longer separate
}
static Bitmap* Thumb(int i) {   // tiny sidebar picture; queued separately so the sidebar never loads full covers
    Game& g = g_games[i];
    if (!g.thumb && InterlockedExchange(&g.thumbQueued, 1) == 0) {
        EnterCriticalSection(&g_cs); g_queue.insert(g_queue.begin(), Job{i, 0, S(16) * 2, S(24) * 2, 1}); LeaveCriticalSection(&g_cs);   // after the covers
        SetEvent(g_evt);
    }
    return g.thumb;
}
// Returns the best bitmap available right now (maybe an older size, drawn scaled) and
// queues a rebuild at the current size if needed.
static Bitmap* Cover(int i) {
    Game& g = g_games[i];
    g.lastUse = GetTickCount64();
    LONG gen = g_gen;
    if ((!g.coverBmp || g.bmpGen != gen) && g.queuedGen != gen) {
        g.queuedGen = gen;
        EnterCriticalSection(&g_cs); g_queue.push_back({i, (int)gen, g_tileW, g_tileH}); LeaveCriticalSection(&g_cs);
        SetEvent(g_evt);
    }
    return g.coverBmp;
}
