// Diesel Launcher - a Steam-style game launcher.
// Reads locally installed Steam games (registry -> libraryfolders.vdf -> appmanifest_*.acf),
// uses Steam's own cached artwork, and adds custom games from library.ini.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <tlhelp32.h>
#include <map>
#include <shlobj.h>
#include <commoncontrols.h>
#include <dwmapi.h>
#include <winhttp.h>
#include <mmsystem.h>
#include <wincodec.h>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <algorithm>
#include <string>
#include <vector>
#include <objidl.h>
#include <gdiplus.h>
#include <dbghelp.h>
#include <shlwapi.h>
#define APP_VERSION L"0.43"
#include <exception>
#include <memory>

using namespace Gdiplus;
using std::wstring;
using std::vector;

// ---------------------------------------------------------------- data
struct Game {
    wstring appid, name, dir, exe, args;
    wstring cover, hero, logo, header;
    wstring key;                                   // section name in custom.ini
    wstring origName, origCover, origHero, origLogo;
    double logoX = 0, logoY = 0, logoW = -1;       // custom logo placement (fractions of the banner), -1 = default
    int logoAnchor = -1; double logoAX = 0, logoAY = 0, logoAW = 0;   // anchored logo: 0..8 (3x3), offset + width in unscaled px
    wstring sec;                                   // [GameN] section in library.ini (non-Steam games)
    wstring workDir;                               // "start in" folder; empty = the exe's folder
    bool fav = false, hidden = false, removed = false;
    vector<wstring> cols;                          // collections this game belongs to
    long long playSec = 0;                         // total play time in seconds
    volatile LONG running = 0;                     // a tracked session is active
    long long added = 0;                           // when it was installed / added (unix time)
    bool installed = true;                         // false = owned on Steam but not downloaded
    mutable wstring sFor, sLow, sSq, sIni;         // search helpers, rebuilt when the name changes
    wstring sortName; double hltb = 0;             // custom "sort as" name, your HowLongToBeat estimate (hours)
    bool epic = false; wstring epicNs, epicId;     // Epic Games Store game (appid = Epic AppName)
    int status = 0;                                // 0 none, 1 playing, 2 completed, 3 backlog, 4 abandoned
    int phStyle = 0, phHue = -1;                   // generated cover: style, colour (-1 = from the name)
    int dl = 0;                                    // Steam download state: 0 none, 1 downloading/updating, 2 paused, 3 update pending, 4 verifying
    float dlPct = -1;                              // 0..1, -1 = unknown
    unsigned long long dlDone = 0, dlTotal = 0;    // bytes
    bool artRequested = false;                     // banner/logo download already asked for
    ULONGLONG loadTick = 0;                        // when its cover first appeared (fade-in)
    volatile ULONGLONG lastUse = 0;                // last time the cover was needed on screen (cache eviction)
    Bitmap* volatile thumb = nullptr;              // tiny sidebar picture (never evicted, a few KB)
    volatile LONG thumbQueued = 0;
    unsigned long long size = 0;
    long long lastPlayed = 0;
    bool steam = false;
    bool child = false; wstring parentKey, profId;   // a launch profile shown as its own game (same game, own name, art and play time)
    Bitmap* volatile coverBmp = nullptr;
    volatile LONG bmpGen = -1, queuedGen = -1;   // which cover-size generation the bitmap / request is for
};

static vector<Game> g_games;
static vector<int> g_view;          // filtered + sorted indices into g_games
static wstring g_dir, g_ini, g_steam, g_filter;
static int g_winW = 1280, g_winH = 760, g_onLaunch = 1; // 0 none, 1 minimize, 2 close
static bool g_startMax = false;
static double g_scale = 1.0, g_dpiScale = 1.0;   // g_scale = monitor DPI x the user's "UI size"

// ---------------------------------------------------------------- log.txt + crash reports
// Every message, failed web request, failed start and the start/stop of the launcher goes to log.txt
// in the launcher folder (rotated to log_old.txt at 512 KB). The last lines are also kept in memory
// so a crash report can include what happened just before.
static CRITICAL_SECTION* LogCs() { static CRITICAL_SECTION cs; static bool init = (InitializeCriticalSection(&cs), true); (void)init; return &cs; }
static wstring g_logRing[40]; static int g_logPos = 0;
static std::string Utf8(const wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &r[0], n, nullptr, nullptr); return r;
}
static wstring LogStamp() {
    SYSTEMTIME t; GetLocalTime(&t); wchar_t b[32];
    swprintf(b, 32, L"%04d-%02d-%02d %02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond); return b;
}
static void AppendFile(const wstring& file, const std::string& data) {
    HANDLE h = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr; WriteFile(h, data.data(), (DWORD)data.size(), &wr, nullptr); CloseHandle(h);
}
static void Log(const wstring& msg) {
    if (g_dir.empty()) return;
    wstring m = msg; for (auto& c : m) if (c == L'\n' || c == L'\r') c = L' ';
    wstring line = LogStamp() + L"  " + m;
    EnterCriticalSection(LogCs());
    g_logRing[g_logPos++ % 40] = line;
    AppendFile(g_dir + L"\\log.txt", Utf8(line + L"\r\n"));
    LeaveCriticalSection(LogCs());
}
static void LogRotate() {
    wstring f = g_dir + L"\\log.txt";
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &a) && (a.nFileSizeHigh || a.nFileSizeLow > 512 * 1024))
        MoveFileExW(f.c_str(), (g_dir + L"\\log_old.txt").c_str(), MOVEFILE_REPLACE_EXISTING);
}
static wstring RedactKey(wstring p) {   // never write the Steam Web API key into the log
    size_t k = p.find(L"key=");
    if (k != wstring::npos) { size_t e = p.find(L'&', k); p.replace(k + 4, (e == wstring::npos ? p.size() : e) - k - 4, L"***"); }
    return p;
}
static wstring ModuleAt(DWORD64 addr, DWORD64& off) {
    HMODULE m = nullptr; off = addr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)addr, &m) && m) {
        wchar_t n[MAX_PATH]; GetModuleFileNameW(m, n, MAX_PATH);
        off = addr - (DWORD64)m; wstring s = n; return s.substr(s.find_last_of(L"\\/") + 1);
    }
    return L"?";
}
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
    static volatile LONG once = 0;
    if (InterlockedExchange(&once, 1)) return EXCEPTION_EXECUTE_HANDLER;
    wchar_t buf[160];
    wstring r = L"Diesel Launcher crash report\r\n" + LogStamp() + L"\r\n\r\n";
    DWORD64 off; DWORD code = ep->ExceptionRecord->ExceptionCode;
    swprintf(buf, 160, L"Exception 0x%08lX at ", code); r += buf;
    wstring mod = ModuleAt((DWORD64)ep->ExceptionRecord->ExceptionAddress, off);
    swprintf(buf, 160, L"%ls+0x%llX\r\n", mod.c_str(), (unsigned long long)off); r += buf;
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        swprintf(buf, 160, L"(%ls address 0x%llX)\r\n", ep->ExceptionRecord->ExceptionInformation[0] ? L"writing" : L"reading",
                 (unsigned long long)ep->ExceptionRecord->ExceptionInformation[1]); r += buf;
    }
    r += L"\r\nCall stack:\r\n";
    CONTEXT ctx = *ep->ContextRecord;   // walk the stack with the x64 unwind tables (no symbols needed)
    for (int i = 0; i < 40 && ctx.Rip; i++) {
        wstring m = ModuleAt(ctx.Rip, off);
        swprintf(buf, 160, L"  %2d  %ls+0x%llX\r\n", i, m.c_str(), (unsigned long long)off); r += buf;
        DWORD64 base = 0; PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
        if (!fn) { DWORD64 v = 0; SIZE_T n = 0; if (!ReadProcessMemory(GetCurrentProcess(), (void*)ctx.Rsp, &v, 8, &n) || n != 8) break; ctx.Rip = v; ctx.Rsp += 8; continue; }
        void* hd = nullptr; DWORD64 ef = 0;
        RtlVirtualUnwind(0, base, ctx.Rip, fn, &ctx, &hd, &ef, nullptr);
    }
    r += L"\r\nLast log lines:\r\n";
    for (int i = 0; i < 40; i++) { const wstring& l = g_logRing[(g_logPos + i) % 40]; if (!l.empty()) r += L"  " + l + L"\r\n"; }
    wstring file = g_dir + L"\\crash.txt";
    DeleteFileW(file.c_str()); AppendFile(file, Utf8(r));
    HANDLE dh = CreateFileW((g_dir + L"\\crash.dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (dh != INVALID_HANDLE_VALUE) {   // small minidump, for a closer look
        MINIDUMP_EXCEPTION_INFORMATION mi{GetCurrentThreadId(), ep, FALSE};
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dh, MiniDumpNormal, &mi, nullptr, nullptr);
        CloseHandle(dh);
    }
    Log(L"CRASH in " + mod + L" - report saved to crash.txt");
    MessageBoxW(nullptr, (L"Diesel Launcher has crashed.\n\nA report was saved to:\n" + file + L"\n\nSend this file (and log.txt) to get the bug fixed.").c_str(),
                L"Diesel Launcher", MB_OK | MB_ICONERROR | MB_TOPMOST);
    return EXCEPTION_EXECUTE_HANDLER;
}
static void InstallCrashHandler() {
    SetUnhandledExceptionFilter(CrashFilter);
    std::set_terminate([] { RaiseException(0xE0000DEA, EXCEPTION_NONCONTINUABLE, 0, nullptr); });   // C++ errors land in the report too
}
static int g_uiScale = 100;                       // UI size in percent (settings)
static int S(double v) { return (int)(v * g_scale + 0.5); }
// look & feel options (settings window / library.ini)
static int g_gapPx = 20;                          // space between covers
static bool g_hoverLift = true, g_hoverBox = true;
static int g_bgMode = 0, g_bgDim = 65, g_bgBlur = 4;   // background: 0 theme, 1 own image, 2 last played game
static wstring g_bgImage;

// ---------------------------------------------------------------- sound effects (generated at startup, played from memory)
enum { SND_HOVER, SND_CLICK, SND_BACK, SND_LAUNCH, SND_COUNT };
static bool g_sndOn = true, g_sndHover = true, g_sndClick = true, g_sndLaunch = true;
static int g_sndVol = 60, g_sndPack = 0;   // pack: 0 soft, 1 retro, 2 diesel
static vector<BYTE> g_wav[SND_COUNT];
static const int SR = 22050;
static void MixTone(vector<float>& s, double at, double dur, double f0, double f1, double amp, int wave, double decay = 5.0) {
    // wave: 0 sine, 1 square, 2 saw, 3 noise
    size_t start = (size_t)(at * SR), n = (size_t)(dur * SR);
    if (s.size() < start + n) s.resize(start + n, 0.f);
    double ph = 0; unsigned seed = 12345u + (unsigned)(f0 * 7);
    for (size_t i = 0; i < n; i++) {
        double t = (double)i / SR, f = f0 + (f1 - f0) * (t / dur);
        ph += 2 * 3.14159265358979 * f / SR;
        double v;
        if (wave == 0) v = sin(ph);
        else if (wave == 1) v = sin(ph) >= 0 ? 0.6 : -0.6;
        else if (wave == 2) v = fmod(ph / (2 * 3.14159265358979), 1.0) * 2 - 1;
        else { seed = seed * 1103515245u + 12345u; v = ((seed >> 16) & 0x7fff) / 16383.5 - 1.0; }
        double env = std::min(1.0, t / 0.002) * exp(-t * decay / dur);
        s[start + i] += (float)(v * amp * env);
    }
}
static void Lowpass(vector<float>& s, double a) { float y = 0; for (auto& x : s) { y += (float)(a * (x - y)); x = y; } }
static void MakeWav(vector<BYTE>& out, vector<float> s, float target) {
    float peak = 0; for (float v : s) peak = std::max(peak, fabsf(v));
    float vol = g_sndVol / 100.f * (peak > 0 ? target / peak : 1.f);   // every style equally loud
    size_t n = s.size();
    out.assign(44 + n * 2, 0);
    auto u32 = [&](size_t o, uint32_t v) { memcpy(&out[o], &v, 4); };
    auto u16 = [&](size_t o, uint16_t v) { memcpy(&out[o], &v, 2); };
    memcpy(&out[0], "RIFF", 4); u32(4, (uint32_t)(36 + n * 2)); memcpy(&out[8], "WAVEfmt ", 8);
    u32(16, 16); u16(20, 1); u16(22, 1); u32(24, SR); u32(28, SR * 2); u16(32, 2); u16(34, 16);
    memcpy(&out[36], "data", 4); u32(40, (uint32_t)(n * 2));
    for (size_t i = 0; i < n; i++) {
        float v = std::max(-1.f, std::min(1.f, s[i] * vol));
        int16_t q = (int16_t)(v * 32000);
        memcpy(&out[44 + i * 2], &q, 2);
    }
}
static const wchar_t* SND_KEYS[4] = {L"SoundFileHover", L"SoundFileClick", L"SoundFileBack", L"SoundFileLaunch"};
static wstring IniStr(const wchar_t* sec, const wchar_t* key, const wchar_t* def);
static wstring Resolve(const wstring& p);
// own .wav files replace single sounds (16-bit PCM gets the volume applied; other formats play as they are)
static void LoadCustomSounds() {
    for (int k = 0; k < 4; k++) {
        wstring f = Resolve(IniStr(L"Launcher", SND_KEYS[k], L""));
        if (f.empty()) continue;
        HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        DWORD sz = GetFileSize(h, nullptr), rd = 0;
        vector<BYTE> d;
        if (sz > 44 && sz < 4 * 1024 * 1024) { d.resize(sz); if (!ReadFile(h, d.data(), sz, &rd, nullptr) || rd != sz) d.clear(); }
        CloseHandle(h);
        if (d.size() < 44 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "WAVE", 4)) continue;
        // find "fmt " and "data"; scale 16-bit PCM by the volume
        size_t o = 12; int fmt = 0, bits = 0; size_t dataOff = 0, dataLen = 0;
        while (o + 8 <= d.size()) {
            uint32_t len; memcpy(&len, &d[o + 4], 4);
            if (!memcmp(&d[o], "fmt ", 4) && o + 24 <= d.size()) { fmt = d[o + 8] | (d[o + 9] << 8); bits = d[o + 22] | (d[o + 23] << 8); }
            if (!memcmp(&d[o], "data", 4)) { dataOff = o + 8; dataLen = std::min((size_t)len, d.size() - dataOff); break; }
            o += 8 + len + (len & 1);
        }
        if (fmt == 1 && bits == 16 && dataOff) {
            float vol = g_sndVol / 100.f;
            for (size_t i = dataOff; i + 1 < dataOff + dataLen; i += 2) {
                int16_t q; memcpy(&q, &d[i], 2); q = (int16_t)std::max(-32768.f, std::min(32767.f, q * vol)); memcpy(&d[i], &q, 2);
            }
        }
        g_wav[k] = std::move(d);
    }
}
static void BuildSounds() {
    PlaySoundW(nullptr, nullptr, 0);   // stop anything using the old buffers
    vector<float> h, c, b, l;
    if (g_sndPack == 1) {          // retro: square waves, 8-bit style
        MixTone(h, 0, 0.025, 1760, 1760, 0.10, 1, 3);
        MixTone(c, 0, 0.045, 660, 660, 0.14, 1, 2); MixTone(c, 0.045, 0.06, 990, 990, 0.14, 1, 3);
        MixTone(b, 0, 0.09, 660, 330, 0.16, 1, 3);
        double f[4] = {523.25, 659.25, 783.99, 1046.5};
        for (int i = 0; i < 4; i++) MixTone(l, i * 0.065, 0.07, f[i], f[i], 0.14, 1, 2);
        MixTone(l, 0.26, 0.28, 1046.5, 1046.5, 0.14, 1, 4);
    } else if (g_sndPack == 2) {   // diesel: mechanical clicks and an engine rev on launch
        MixTone(h, 0, 0.012, 0, 0, 0.35, 3, 4); Lowpass(h, 0.35);
        MixTone(c, 0, 0.025, 0, 0, 0.5, 3, 5); Lowpass(c, 0.25); MixTone(c, 0, 0.06, 140, 90, 0.5, 0, 4);
        MixTone(b, 0, 0.09, 180, 80, 0.55, 0, 4); MixTone(b, 0, 0.02, 0, 0, 0.3, 3, 5);
        MixTone(l, 0, 1.1, 42, 118, 0.42, 2, 1.6); MixTone(l, 0, 1.1, 0, 0, 0.35, 3, 1.4);
        Lowpass(l, 0.12);
        MixTone(l, 0, 0.03, 0, 0, 0.5, 3, 5);
    } else {                       // soft: gentle sine tones
        MixTone(h, 0, 0.03, 2600, 2600, 0.10, 0, 6);
        MixTone(c, 0, 0.07, 700, 1100, 0.32, 0, 5); MixTone(c, 0, 0.05, 1400, 2200, 0.08, 0, 5);
        MixTone(b, 0, 0.08, 900, 520, 0.30, 0, 5);
        double f[4] = {523.25, 659.25, 783.99, 1046.5};
        for (int i = 0; i < 4; i++) MixTone(l, i * 0.07, 0.32, f[i], f[i], 0.22, 0, 4);
    }
    MakeWav(g_wav[SND_HOVER], h, 0.22f); MakeWav(g_wav[SND_CLICK], c, 0.45f); MakeWav(g_wav[SND_BACK], b, 0.45f); MakeWav(g_wav[SND_LAUNCH], l, 0.6f);
    LoadCustomSounds();
}
static void Snd(int kind) {
    if (!g_sndOn || g_sndVol <= 0 || g_wav[kind].empty()) return;
    if (kind == SND_HOVER && !g_sndHover) return;
    if ((kind == SND_CLICK || kind == SND_BACK) && !g_sndClick) return;
    if (kind == SND_LAUNCH && !g_sndLaunch) return;
    static ULONGLONG lastHover = 0;
    if (kind == SND_HOVER) { if (GetTickCount64() - lastHover < 40) return; lastHover = GetTickCount64(); }
    PlaySoundW((LPCWSTR)g_wav[kind].data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

// ---------------------------------------------------------------- ini helpers
static wstring IniStr(const wchar_t* sec, const wchar_t* key, const wchar_t* def = L"") {
    wchar_t b[2048];
    GetPrivateProfileStringW(sec, key, def, b, 2048, g_ini.c_str());
    return b;
}
static void SaveInt(const wchar_t* key, int v) {
    wchar_t b[16]; wsprintfW(b, L"%d", v);
    WritePrivateProfileStringW(L"Launcher", key, b, g_ini.c_str());
}
static void SaveStr(const wchar_t* key, const wstring& v) { WritePrivateProfileStringW(L"Launcher", key, v.empty() ? nullptr : v.c_str(), g_ini.c_str()); }
static int IniInt(const wchar_t* sec, const wchar_t* key, int def) {
    return GetPrivateProfileIntW(sec, key, def, g_ini.c_str());
}
static bool Exists(const wstring& p) { return !p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static wstring Resolve(const wstring& p) {
    if (p.empty()) return p;
    if (p.size() > 1 && (p[1] == L':' || (p[0] == L'\\' && p[1] == L'\\'))) return p;
    return g_dir + L"\\" + p;
}
static wstring Lower(wstring s) { CharLowerBuffW(&s[0], (DWORD)s.size()); return s; }

static void WriteDefaultIni() {
    const char* t =
        "; Diesel Launcher settings\r\n"
        "\r\n"
        "[Launcher]\r\n"
        "; Window size when it opens (centered on screen)\r\n"
        "Width=1280\r\n"
        "Height=760\r\n"
        "; 1 = open maximized\r\n"
        "Maximized=0\r\n"
        "; After starting a game: none / minimize / close\r\n"
        "OnLaunch=minimize\r\n"
        "; Look: graphite (neutral grey), midnight (near black), steam (classic blue)\r\n"
        "Theme=graphite\r\n"
        "; Optional colour overrides, hex RRGGBB, e.g. Background=1E1E1E\r\n"
        "Background=\r\n"
        "Sidebar=\r\n"
        "Accent=\r\n"
        "; Games per row in the grid, 2-12 (also: slider, Ctrl+mouse wheel)\r\n"
        "GamesPerRow=6\r\n"
        "; Shelves on the home page, separated by | : recent, fav, added, most, steam, nonsteam, col:<name>\r\n"
        "; (easier: use + ADD SHELF and the shelf title menus in the app; none = no shelves)\r\n"
        "Shelves=recent|fav\r\n"
        "; 1 = start with the sidebar hidden (toggle: menu button or Ctrl+B)\r\n"
        "SidebarCollapsed=0\r\n"
        "; 1 = small cover pictures in the sidebar list, 0 = names only\r\n"
        "SidebarCovers=1\r\n"
        "; Custom names, artwork and logo positions are set in the app (right-click a game)\r\n"
        "; and stored in custom.ini + the custom folder.\r\n"
        "; Bring the launcher back when a game you started from it closes\r\n"
        "RestoreAfterGame=1\r\n"
        "; Sort order of the grid: name / lastplayed / playtime\r\n"
        "SortBy=name\r\n"
        "; Steam games you own but have not installed (needs a Steam Web API key, see the gear menu)\r\n"
        "ShowUninstalled=1\r\n"
        "SteamApiKey=\r\n"
        "; 1 = show installed Steam games\r\n"
        "ShowSteamGames=1\r\n"
        "; Leave empty to detect Steam automatically, or e.g. D:\\Steam\r\n"
        "SteamPath=\r\n"
        "; Steam app IDs to hide, comma separated (e.g. 228980,1070560)\r\n"
        "Exclude=\r\n"
        "\r\n"
        "; ---- Non-Steam games ----\r\n"
        "; Easiest: drag an .exe or a shortcut onto the launcher window.\r\n"
        "; Or add sections [Game1] ... [Game200] by hand:\r\n"
        "; Name  = title shown in the library\r\n"
        "; Exe   = path to the game exe\r\n"
        "; Args  = optional command line arguments\r\n"
        "; Cover = portrait picture (ideal 600x900)\r\n"
        "; Hero  = wide banner for the game page (ideal 1920x620), optional\r\n"
        "; Logo  = transparent PNG logo shown on the banner, optional\r\n"
        "; Paths may be absolute or relative to this folder.\r\n"
        ";\r\n"
        ";[Game1]\r\n"
        ";Name=Hitman: Codename 47 (Recomp)\r\n"
        ";Exe=C:\\Games\\HitmanRecomp\\hitman.exe\r\n"
        ";Args=\r\n"
        ";Cover=covers\\hitman.png\r\n"
        ";Hero=\r\n"
        ";Logo=\r\n";
    HANDLE f = CreateFileW(g_ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w; WriteFile(f, t, (DWORD)strlen(t), &w, nullptr);
    CloseHandle(f);
}

// ---------------------------------------------------------------- Steam
static wstring ReadUtf8(const wstring& p) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    DWORD sz = GetFileSize(f, nullptr), rd = 0;
    std::string s(sz, '\0');
    ReadFile(f, &s[0], sz, &rd, nullptr);
    CloseHandle(f);
    s.resize(rd);
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

struct KV { wstring k, v; int depth; wstring parent, grand; };
// Minimal Valve KeyValues (VDF/ACF) reader: returns flat key/value pairs with nesting depth.
static vector<KV> ParseVdf(const wstring& t) {
    vector<wstring> tok; vector<int> kind; // 0 string, 1 '{', 2 '}'
    size_t i = 0;
    while (i < t.size()) {
        wchar_t c = t[i];
        if (c == L'"') {
            wstring s; i++;
            while (i < t.size() && t[i] != L'"') {
                if (t[i] == L'\\' && i + 1 < t.size()) { i++; s += t[i] == L'n' ? L'\n' : t[i] == L't' ? L'\t' : t[i]; }
                else s += t[i];
                i++;
            }
            i++; tok.push_back(s); kind.push_back(0);
        } else if (c == L'{') { tok.push_back(L""); kind.push_back(1); i++; }
        else if (c == L'}') { tok.push_back(L""); kind.push_back(2); i++; }
        else if (c == L'/' && i + 1 < t.size() && t[i + 1] == L'/') { while (i < t.size() && t[i] != L'\n') i++; }
        else i++;
    }
    vector<KV> out; vector<wstring> stack; wstring pending;
    for (size_t j = 0; j < tok.size(); j++) {
        if (kind[j] == 1) stack.push_back(pending);
        else if (kind[j] == 2) { if (!stack.empty()) stack.pop_back(); }
        else if (j + 1 < tok.size() && kind[j + 1] == 0) {
            KV kv{tok[j], tok[j + 1], (int)stack.size(), L"", L""};
            if (stack.size() >= 1) kv.parent = stack.back();
            if (stack.size() >= 2) kv.grand = stack[stack.size() - 2];
            out.push_back(kv); j++;
        } else pending = tok[j];
    }
    return out;
}

static wstring RegStr(HKEY root, const wchar_t* sub, const wchar_t* val) {
    wchar_t b[MAX_PATH * 2]; DWORD sz = sizeof(b);
    if (RegGetValueW(root, sub, val, RRF_RT_REG_SZ, nullptr, b, &sz) == ERROR_SUCCESS) return b;
    return L"";
}

static wstring FindSteam() {
    wstring p = IniStr(L"Launcher", L"SteamPath");
    if (p.empty()) p = RegStr(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (p.empty()) p = RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    if (p.empty()) p = RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath");
    std::replace(p.begin(), p.end(), L'/', L'\\');
    while (!p.empty() && p.back() == L'\\') p.pop_back();
    return Exists(p) ? p : L"";
}

static vector<wstring> g_gridDirs;   // userdata\<id>\config\grid (user-chosen custom artwork)

static wstring FirstExisting(std::initializer_list<wstring> list) {
    for (auto& s : list) if (Exists(s)) return s;
    return L"";
}
// Steam artwork lives in appcache\librarycache, either flat ("<id>_library_600x900.jpg")
// or, in newer clients, in a per-game folder (possibly with one extra hashed subfolder).
static std::unordered_map<wstring, vector<wstring>> g_artIndex;   // appid -> files in Steam's librarycache
static std::unordered_map<wstring, wstring> g_gridIndex;            // lower-case file name -> path (custom Steam artwork)
static bool g_artIndexed = false;
static void BuildArtIndex() {
    g_artIndexed = true;
    if (g_steam.empty()) return;
    wstring cache = g_steam + L"\\appcache\\librarycache\\";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((cache + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        size_t d = 0; while (d < n.size() && iswdigit(n[d])) d++;
        if (d == 0) continue;
        wstring id = n.substr(0, d);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (d != n.size()) continue;
            wstring sub = cache + n + L"\\";
            WIN32_FIND_DATAW f2;
            HANDLE h2 = FindFirstFileW((sub + L"*").c_str(), &f2);
            if (h2 == INVALID_HANDLE_VALUE) continue;
            do {
                wstring m = f2.cFileName;
                if (m == L"." || m == L"..") continue;
                if (f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {   // newer clients: one hashed subfolder
                    WIN32_FIND_DATAW f3;
                    HANDLE h3 = FindFirstFileW((sub + m + L"\\*").c_str(), &f3);
                    if (h3 == INVALID_HANDLE_VALUE) continue;
                    do { if (!(f3.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) g_artIndex[id].push_back(sub + m + L"\\" + f3.cFileName); } while (FindNextFileW(h3, &f3));
                    FindClose(h3);
                } else g_artIndex[id].push_back(sub + m);
            } while (FindNextFileW(h2, &f2));
            FindClose(h2);
        } else if (d < n.size() && n[d] == L'_') g_artIndex[id].push_back(cache + n);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (auto& gd : g_gridDirs) {
        HANDLE hg = FindFirstFileW((gd + L"\\*").c_str(), &fd);
        if (hg == INVALID_HANDLE_VALUE) continue;
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) g_gridIndex.emplace(Lower(fd.cFileName), gd + L"\\" + fd.cFileName); } while (FindNextFileW(hg, &fd));
        FindClose(hg);
    }
}
static wstring FindArt(const wstring& appid, const wchar_t* name, const wchar_t* ext) {
    if (g_artIndexed) {
        auto it = g_artIndex.find(appid);
        if (it == g_artIndex.end()) return L"";
        wstring flat = Lower(appid + L"_" + name + ext), inDir = Lower(wstring(name) + ext);
        wstring best;
        for (auto& p : it->second) {
            wstring fn = Lower(p.substr(p.find_last_of(L'\\') + 1));
            if (fn == flat) return p;
            if (fn == inDir && best.empty()) best = p;
        }
        return best;
    }
    wstring cache = g_steam + L"\\appcache\\librarycache\\";
    wstring f = cache + appid + L"_" + name + ext;
    if (Exists(f)) return f;
    wstring d = cache + appid + L"\\";
    f = d + name + ext;
    if (Exists(f)) return f;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((d + L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') {
                f = d + fd.cFileName + L"\\" + name + ext;
                if (Exists(f)) { FindClose(h); return f; }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return L"";
}
static wstring FindGrid(const wstring& appid, const wchar_t* suffix) {
    if (g_artIndexed) {
        for (const wchar_t* e : {L".png", L".jpg", L".jpeg", L".webp"}) {
            auto it = g_gridIndex.find(Lower(appid + suffix + e));
            if (it != g_gridIndex.end()) return it->second;
        }
        return L"";
    }
    for (auto& g : g_gridDirs)
        for (const wchar_t* e : {L".png", L".jpg", L".jpeg", L".webp"}) {
            wstring f = g + L"\\" + appid + suffix + e;
            if (Exists(f)) return f;
        }
    return L"";
}

static wstring g_dirForCache;   // set in LoadAll (g_dir is declared later than these helpers need)
static wstring CachedArt(const wstring& appid, const wchar_t* name) {   // pictures downloaded for games Steam has no local art for
    for (const wchar_t* e : {L".jpg", L".png"}) {
        wstring f = g_dirForCache + L"\\cache\\" + appid + L"_" + name + e;
        if (Exists(f)) return f;
    }
    return L"";
}
static void FillSteamArt(Game& g) {
    g.cover = FindGrid(g.appid, L"p");
    if (g.cover.empty()) g.cover = FindArt(g.appid, L"library_600x900", L".jpg");
    if (g.cover.empty()) g.cover = CachedArt(g.appid, L"cover");
    g.hero = FindGrid(g.appid, L"_hero");
    if (g.hero.empty()) g.hero = FindArt(g.appid, L"library_hero", L".jpg");
    if (g.hero.empty()) g.hero = CachedArt(g.appid, L"hero");
    g.logo = FindGrid(g.appid, L"_logo");
    if (g.logo.empty()) g.logo = FindArt(g.appid, L"logo", L".png");
    if (g.logo.empty()) g.logo = CachedArt(g.appid, L"logo");
    g.header = FindGrid(g.appid, L"");
    if (g.header.empty()) g.header = FindArt(g.appid, L"header", L".jpg");
    if (g.header.empty()) g.header = CachedArt(g.appid, L"header");
}
static bool IsTool(const wstring& id, const wstring& name, const wstring& exclude) {
    static const wchar_t* ids[] = {L"228980", L"1070560", L"1391110", L"1628350", L"1493710", L"1826330", L"250820", L"1007"};
    for (auto x : ids) if (id == x) return true;
    if (name.rfind(L"Proton", 0) == 0 || name.rfind(L"Steam Linux Runtime", 0) == 0 ||
        name.rfind(L"Steamworks Common", 0) == 0) return true;
    wstring e = L"," + exclude + L",";
    e.erase(std::remove(e.begin(), e.end(), L' '), e.end());
    return e.find(L"," + id + L",") != wstring::npos;
}

static vector<wstring> g_steamLibs;
static void ScanSteam() {
    g_steam = FindSteam();
    if (g_steam.empty()) return;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_steam + L"\\userdata\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') {
                wstring gd = g_steam + L"\\userdata\\" + fd.cFileName + L"\\config\\grid";
                if (Exists(gd)) g_gridDirs.push_back(gd);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    vector<wstring> libs{g_steam};
    for (auto& kv : ParseVdf(ReadUtf8(g_steam + L"\\steamapps\\libraryfolders.vdf")))
        if (_wcsicmp(kv.k.c_str(), L"path") == 0) {
            wstring p = kv.v;
            std::replace(p.begin(), p.end(), L'/', L'\\');
            bool dup = false;
            for (auto& l : libs) if (_wcsicmp(l.c_str(), p.c_str()) == 0) dup = true;
            if (!dup) libs.push_back(p);
        }

    g_steamLibs = libs;
    BuildArtIndex();
    wstring exclude = IniStr(L"Launcher", L"Exclude");
    vector<wstring> seen;
    for (auto& lib : libs) {
        wstring apps = lib + L"\\steamapps\\";
        h = FindFirstFileW((apps + L"appmanifest_*.acf").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            Game g; g.steam = true;
            int flags = 0;
            for (auto& kv : ParseVdf(ReadUtf8(apps + fd.cFileName))) {
                if (kv.depth != 1) continue;
                const wchar_t* k = kv.k.c_str();
                if (!_wcsicmp(k, L"appid")) g.appid = kv.v;
                else if (!_wcsicmp(k, L"name")) g.name = kv.v;
                else if (!_wcsicmp(k, L"installdir")) g.dir = apps + L"common\\" + kv.v;
                else if (!_wcsicmp(k, L"SizeOnDisk")) g.size = _wcstoui64(kv.v.c_str(), nullptr, 10);
                else if (!_wcsicmp(k, L"LastPlayed")) g.lastPlayed = _wcstoi64(kv.v.c_str(), nullptr, 10);
                else if (!_wcsicmp(k, L"StateFlags")) flags = _wtoi(kv.v.c_str());
            }
            if (g.appid.empty() || g.name.empty() || !(flags & 4)) continue;     // 4 = fully installed
            if (IsTool(g.appid, g.name, exclude)) continue;
            if (std::find(seen.begin(), seen.end(), g.appid) != seen.end()) continue;
            seen.push_back(g.appid);
            FillSteamArt(g);
            g.key = L"steam_" + g.appid;
            {   // the app manifest is created at install time
                ULARGE_INTEGER u; u.LowPart = fd.ftCreationTime.dwLowDateTime; u.HighPart = fd.ftCreationTime.dwHighDateTime;
                if (u.QuadPart > 116444736000000000ULL) g.added = (long long)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
            }
            g_games.push_back(g);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

// Steam keeps per-account play time in userdata\<id>\config\localconfig.vdf (...\apps\<appid>\Playtime, minutes)
static void RebuildSteamIndex();
static Game* FindSteamGame(const wstring& appid);
static void LoadSteamPlaytime() {
    if (g_steam.empty()) return;
    RebuildSteamIndex();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_steam + L"\\userdata\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        wstring f = g_steam + L"\\userdata\\" + fd.cFileName + L"\\config\\localconfig.vdf";
        if (!Exists(f)) continue;
        for (auto& kv : ParseVdf(ReadUtf8(f))) {
            if (_wcsicmp(kv.grand.c_str(), L"apps") != 0) continue;
            bool pt = !_wcsicmp(kv.k.c_str(), L"Playtime"), lp = !_wcsicmp(kv.k.c_str(), L"LastPlayed");
            if (!pt && !lp) continue;
            if (Game* g = FindSteamGame(kv.parent)) {
                long long v = _wcstoi64(kv.v.c_str(), nullptr, 10);
                if (pt) g->playSec = std::max(g->playSec, v * 60);
                else g->lastPlayed = std::max(g->lastPlayed, v);
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static const int MAX_CUSTOM = 200;
static bool LoadCustomSection(const wchar_t* sec, Game& g) {
    wstring exe = IniStr(sec, L"Exe");
    if (exe.empty()) return false;
    {
        g.exe = Resolve(exe);
        g.name = IniStr(sec, L"Name");
        if (g.name.empty()) g.name = IniStr(sec, L"Title", sec);
        g.args = IniStr(sec, L"Args");
        g.cover = Resolve(IniStr(sec, L"Cover"));
        if (g.cover.empty()) g.cover = Resolve(IniStr(sec, L"Image"));
        g.hero = Resolve(IniStr(sec, L"Hero"));
        g.logo = Resolve(IniStr(sec, L"Logo"));
        g.dir = g.exe.substr(0, g.exe.find_last_of(L"\\/"));
        g.workDir = IniStr(sec, L"WorkDir");
        g.key = wstring(L"custom_") + sec;
        g.sec = sec;
    }
    return true;
}
static void LoadCustom() {
    for (int i = 1; i <= MAX_CUSTOM; i++) {
        wchar_t sec[16]; wsprintfW(sec, L"Game%d", i);
        Game g;
        if (LoadCustomSection(sec, g)) g_games.push_back(g);
    }
}

// ---------------------------------------------------------------- per-game customisation (custom.ini + custom\ folder)
static wstring g_custIni, g_custDir;
// custom.ini is read once into memory (reading the file per value was slow with big libraries)
static std::unordered_map<wstring, std::unordered_map<wstring, wstring>> g_custCache;
static bool g_custLoaded = false;
static void LoadCustCache() {
    g_custLoaded = true;
    g_custCache.clear();
    vector<wchar_t> names(8192);
    DWORD n;
    while ((n = GetPrivateProfileSectionNamesW(names.data(), (DWORD)names.size(), g_custIni.c_str())) >= names.size() - 2) names.resize(names.size() * 2);
    vector<wchar_t> sec(8192);
    for (const wchar_t* p = names.data(); *p; p += wcslen(p) + 1) {
        DWORD m;
        while ((m = GetPrivateProfileSectionW(p, sec.data(), (DWORD)sec.size(), g_custIni.c_str())) >= sec.size() - 2) sec.resize(sec.size() * 2);
        auto& map = g_custCache[Lower(p)];
        for (const wchar_t* q = sec.data(); *q; q += wcslen(q) + 1) {
            const wchar_t* eq = wcschr(q, L'=');
            if (eq) map[Lower(wstring(q, eq - q))] = eq + 1;
        }
    }
}
static wstring CustStr(const wstring& key, const wchar_t* k) {
    if (!g_custLoaded) LoadCustCache();
    auto s = g_custCache.find(Lower(key));
    if (s == g_custCache.end()) return L"";
    auto v = s->second.find(Lower(k));
    return v == s->second.end() ? L"" : v->second;
}
static void CustSet(const wstring& key, const wchar_t* k, const wstring& v) {   // empty = remove
    WritePrivateProfileStringW(key.c_str(), k, v.empty() ? nullptr : v.c_str(), g_custIni.c_str());
    if (!g_custLoaded) return;
    auto& map = g_custCache[Lower(key)];
    if (v.empty()) map.erase(Lower(k)); else map[Lower(k)] = v;
}
static void CustDropSection(const wstring& key) {
    WritePrivateProfileStringW(key.c_str(), nullptr, nullptr, g_custIni.c_str());
    g_custCache.erase(Lower(key));
}
static void ApplyCustom(Game& g) {
    g.origName = g.name; g.origCover = g.cover; g.origHero = g.hero; g.origLogo = g.logo;
    wstring v;
    if (!(v = CustStr(g.key, L"Name")).empty()) g.name = v;
    if (!(v = CustStr(g.key, L"Cover")).empty() && Exists(Resolve(v))) g.cover = Resolve(v);
    if (!(v = CustStr(g.key, L"Hero")).empty() && Exists(Resolve(v))) g.hero = Resolve(v);
    if (!(v = CustStr(g.key, L"Logo")).empty() && Exists(Resolve(v))) g.logo = Resolve(v);
    if (!(v = CustStr(g.key, L"LogoW")).empty()) {
        g.logoW = _wtof(v.c_str());
        g.logoX = _wtof(CustStr(g.key, L"LogoX").c_str());
        g.logoY = _wtof(CustStr(g.key, L"LogoY").c_str());
    }
    if (!(v = CustStr(g.key, L"LogoAnchor")).empty()) {
        g.logoAnchor = std::max(0, std::min(8, _wtoi(v.c_str())));
        g.logoAX = _wtof(CustStr(g.key, L"LogoAX").c_str());
        g.logoAY = _wtof(CustStr(g.key, L"LogoAY").c_str());
        g.logoAW = _wtof(CustStr(g.key, L"LogoAW").c_str());
    }
    g.fav = CustStr(g.key, L"Favorite") == L"1";
    g.hidden = CustStr(g.key, L"Hidden") == L"1";
    g.status = std::max(0, std::min(4, _wtoi(CustStr(g.key, L"Status").c_str())));
    g.sortName = CustStr(g.key, L"SortAs");
    g.hltb = _wtof(CustStr(g.key, L"Hltb").c_str());
    g.phStyle = std::max(0, std::min(3, _wtoi(CustStr(g.key, L"PhStyle").c_str())));
    { wstring ph = CustStr(g.key, L"PhHue"); g.phHue = ph.empty() ? -1 : _wtoi(ph.c_str()) % 360; }
    g.cols.clear();
    wstring cs = CustStr(g.key, L"Collections"), cur;
    for (wchar_t c : cs + L";") {
        if (c == L';') { if (!cur.empty()) g.cols.push_back(cur); cur.clear(); } else cur += c;
    }
    if (!g.steam || g.child) g.playSec = _wtoi64(CustStr(g.key, L"Playtime").c_str());
    g.lastPlayed = std::max(g.lastPlayed, (long long)_wtoi64(CustStr(g.key, L"LastPlayed").c_str()));
    if (!g.steam) {
        g.added = _wtoi64(CustStr(g.key, L"Added").c_str());
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (!g.added && GetFileAttributesExW(g.exe.c_str(), GetFileExInfoStandard, &fa)) {
            ULARGE_INTEGER u; u.LowPart = fa.ftCreationTime.dwLowDateTime; u.HighPart = fa.ftCreationTime.dwHighDateTime;
            if (u.QuadPart > 116444736000000000ULL) g.added = (long long)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
        }
    }
}
static void SaveCols(Game& g) {
    wstring v;
    for (auto& c : g.cols) { if (!v.empty()) v += L";"; v += c; }
    CustSet(g.key, L"Collections", v);
}

// ---- owned Steam games that are not installed (Steam Web API, cached in steam_owned.txt)
static wstring g_apiKey, g_steamId;
static wstring g_steamErr;   // last Web API problem, shown on the Steam settings page
static bool KeyLooksValid(const wstring& k) {   // Steam Web API keys are 32 hexadecimal characters
    if (k.size() != 32) return false;
    for (wchar_t c : k) if (!iswxdigit(c)) return false;
    return true;
}
static bool g_showUninstalled = true;
static int g_ownedCount = -1;   // -1 = never fetched
static wstring FindSteamId() {
    wstring id = IniStr(L"Launcher", L"SteamId");
    if (!id.empty() || g_steam.empty()) return id;
    wstring first;
    for (auto& kv : ParseVdf(ReadUtf8(g_steam + L"\\config\\loginusers.vdf"))) {
        if (_wcsicmp(kv.grand.c_str(), L"users") != 0) continue;
        if (first.empty()) first = kv.parent;
        if (!_wcsicmp(kv.k.c_str(), L"MostRecent") && kv.v == L"1") return kv.parent;
    }
    return first;
}
static std::unordered_map<wstring, int> g_steamIdx;   // appid -> index into g_games
static void RebuildSteamIndex() {
    g_steamIdx.clear();
    for (int i = 0; i < (int)g_games.size(); i++) if (g_games[i].steam && !g_games[i].child) g_steamIdx[g_games[i].appid] = i;
}
static Game* FindSteamGame(const wstring& appid) {
    auto it = g_steamIdx.find(appid);
    if (it == g_steamIdx.end() || it->second >= (int)g_games.size()) return nullptr;
    Game& g = g_games[it->second];
    return g.steam && g.appid == appid ? &g : nullptr;
}
static void LoadOwnedCache() {
    RebuildSteamIndex();
    wstring t = ReadUtf8(g_dir + L"\\steam_owned.txt");
    if (t.empty()) return;
    wstring exclude = IniStr(L"Launcher", L"Exclude");
    size_t p = 0; int n = 0;
    while (p < t.size()) {
        size_t e = t.find(L'\n', p); if (e == wstring::npos) e = t.size();
        wstring line = t.substr(p, e - p); p = e + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        vector<wstring> f; size_t a = 0;
        for (int k = 0; k < 3; k++) { size_t b = line.find(L'\t', a); if (b == wstring::npos) break; f.push_back(line.substr(a, b - a)); a = b + 1; }
        if (f.size() < 3) continue;
        wstring appid = f[0], name = line.substr(a);
        long long mins = _wtoi64(f[1].c_str()), last = _wtoi64(f[2].c_str());
        n++;
        if (Game* g = FindSteamGame(appid)) { g->playSec = std::max(g->playSec, mins * 60); g->lastPlayed = std::max(g->lastPlayed, last); continue; }
        if (name.empty() || IsTool(appid, name, exclude)) continue;
        Game g; g.steam = true; g.installed = false; g.appid = appid; g.name = name;
        g.key = L"steam_" + appid; g.playSec = mins * 60; g.lastPlayed = last;
        FillSteamArt(g);
        g_games.push_back(g);
        g_steamIdx[appid] = (int)g_games.size() - 1;
    }
    g_ownedCount = n;
}

static void BackupInis();
static void BuildProfileGames();
static void ScanEpic();
static void LoadTheme();
static void LoadAll() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    g_dir = p; g_dir = g_dir.substr(0, g_dir.find_last_of(L"\\/"));
    BackupInis();
    g_ini = g_dir + L"\\library.ini";
    if (!Exists(g_ini)) WriteDefaultIni();
    g_winW = IniInt(L"Launcher", L"Width", 1280);
    g_winH = IniInt(L"Launcher", L"Height", 760);
    g_startMax = IniInt(L"Launcher", L"Maximized", 0) != 0;
    wstring ol = Lower(IniStr(L"Launcher", L"OnLaunch", L"minimize"));
    g_onLaunch = ol == L"none" ? 0 : ol == L"close" ? 2 : 1;
    LoadTheme();
    g_dirForCache = g_dir;
    g_apiKey = IniStr(L"Launcher", L"SteamApiKey");
    g_showUninstalled = IniInt(L"Launcher", L"ShowUninstalled", 1) != 0;
    if (IniInt(L"Launcher", L"ShowSteamGames", 1)) { ScanSteam(); LoadOwnedCache(); g_steamId = FindSteamId(); }
    if (IniInt(L"Launcher", L"ShowEpicGames", 1)) ScanEpic();
    LoadCustom();
    g_custIni = g_dir + L"\\custom.ini";
    g_custDir = g_dir + L"\\custom";
    LoadSteamPlaytime();
    for (auto& g : g_games) ApplyCustom(g);
    BuildProfileGames();
    std::sort(g_games.begin(), g_games.end(), [](const Game& a, const Game& b) {
        return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, a.name.c_str(), -1, b.name.c_str(), -1) == CSTR_LESS_THAN;
    });
    g_games.reserve(g_games.size() + 256);   // room for games added at runtime without reallocating (loader thread)
    RebuildSteamIndex();                     // indices changed by the sort
}

// ---------------------------------------------------------------- views, sorting, groups
enum ViewMode { V_ALL, V_FAV, V_COL, V_HIDDEN, V_COLLECTIONS, V_INSTALLED, V_NOTINST, V_PROBLEMS, V_ACH, V_HOME };
static int g_viewMode = V_ALL; static wstring g_viewCol;
static int g_sort = 0;                      // 0 name, 1 last played, 2 play time
static vector<wstring> g_shelves;           // shelf sources on the home page, e.g. "recent", "fav", "col:Retro"
static vector<vector<int>> g_shelfData;
static vector<double> g_shelfPos, g_shelfTgt;  // horizontal scroll per shelf (current / target)
static const wchar_t* STATUS_NAMES[5] = {L"No status", L"Playing", L"Completed", L"Backlog", L"Abandoned"};
static const DWORD STATUS_COL[5] = {0x8a8f98, 0x1a9fff, 0x4caf50, 0xf0a030, 0xc0605a};
static const wchar_t* SHELF_SOURCES[] = {L"recent", L"added", L"fav", L"unplayed", L"most", L"installed", L"steam", L"nonsteam", L"status1", L"status2", L"status3", L"status4"};
static const int SHELF_SOURCE_N = 12;
static bool g_homeHero = true, g_homeEdit = false;   // "Jump back in" banner; Edit Home panel
// shelf entries are "source" or "source@size" (0 small, 1 normal, 2 large)
static wstring ShelfBase(const wstring& s) { size_t a = s.find(L'@'); return a == wstring::npos ? s : s.substr(0, a); }
static int ShelfSize(const wstring& s) { size_t a = s.find(L'@'); if (a == wstring::npos) return ShelfBase(s) == L"recent" ? 2 : 1; return std::max(0, std::min(2, _wtoi(s.c_str() + a + 1))); }
static double ShelfScaleOf(const wstring& s) { static const double f[3] = {0.78, 1.0, 1.32}; return f[ShelfSize(s)]; }
static wstring ShelfTitle(const wstring& src) {
    if (src == L"recent") return L"CONTINUE PLAYING";
    if (src == L"unplayed") return L"NOT PLAYED YET";
    if (src == L"fav") return L"FAVORITES";
    if (src == L"added") return L"RECENTLY ADDED";
    if (src == L"most") return L"MOST PLAYED";
    if (src == L"steam") return L"STEAM GAMES";
    if (src == L"nonsteam") return L"OTHER GAMES";
    if (src == L"installed") return L"INSTALLED";
    if (src.size() == 7 && src.rfind(L"status", 0) == 0) { wstring u = STATUS_NAMES[(src[6] - L'0') % 5]; CharUpperBuffW(&u[0], (DWORD)u.size()); return u; }
    if (src == L"notinst") return L"NOT INSTALLED";
    if (src.rfind(L"col:", 0) == 0) { wstring t = src.substr(4); CharUpperBuffW(&t[0], (DWORD)t.size()); return t; }
    return src;
}
static const wchar_t* ShelfMenuName(const wstring& src) {
    if (src == L"recent") return L"Continue playing";
    if (src == L"unplayed") return L"Not played yet";
    if (src == L"fav") return L"Favorites";
    if (src == L"added") return L"Recently added";
    if (src == L"most") return L"Most played";
    if (src == L"steam") return L"Steam games";
    if (src == L"nonsteam") return L"Other games (not Steam)";
    if (src == L"installed") return L"Installed";
    if (src.size() == 7 && src.rfind(L"status", 0) == 0) return STATUS_NAMES[(src[6] - L'0') % 5];
    if (src == L"notinst") return L"Not installed";
    return L"";
}
static vector<wstring> g_collections;
struct SideRow { bool header; wstring group, label; int gi; int count; };
static vector<SideRow> g_sideRows;
static vector<wstring> g_closedGroups;

static const wstring& SortKey(const Game& g) { return g.sortName.empty() ? g.name : g.sortName; }
static bool ByName(int a, int b) {
    return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE, SortKey(g_games[a]).c_str(), -1,
                          SortKey(g_games[b]).c_str(), -1) == CSTR_LESS_THAN;
}
static bool HasCol(const Game& g, const wstring& c) {
    for (auto& x : g.cols) if (!_wcsicmp(x.c_str(), c.c_str())) return true;
    return false;
}
static bool GroupClosed(const wstring& k) { return std::find(g_closedGroups.begin(), g_closedGroups.end(), k) != g_closedGroups.end(); }

static float g_tabExp = 0.f;                 // compact tabs: 0 collapsed .. 1 expanded
static bool g_tabsCompact = true, g_homeShelves = true, g_badges = true, g_titleCount = true, g_navBtns = true;
static int g_sideW = 270;
static wstring g_fontName = L"Segoe UI";
static const wchar_t* FONT_CHOICES[5] = {L"Segoe UI", L"Bahnschrift", L"Verdana", L"Trebuchet MS", L"Calibri"};
// ---- look & feel options (Settings > Look / Details)
static int g_roundMode = 1, g_coverAspect = 0, g_playCol = 0, g_textPct = 100, g_tbPx = 36, g_sideRowMode = 1, g_animMode = 2;
static int g_dateFmt = 0, g_playFmt = 0, g_scrollPct = 100;
static bool g_showSize = true, g_sizeOnCovers = false;   // size on disk: game page / hover card / list, and on the covers
static bool g_pgChips = true, g_pgAch = true, g_pgTools = true, g_pgLength = true, g_pgLoc = true, g_clickPlay = false;
static wstring g_titleText;
static double AnimK() { static const double k[4] = {0, 0.55, 1, 1.7}; return k[std::max(0, std::min(3, g_animMode))]; }
// each animation can be switched off on its own (Settings > Appearance > Look)
enum { AN_PAGE = 1, AN_COVERS = 2, AN_SCROLL = 4, AN_HOVER = 8, AN_TABS = 16, AN_MSG = 32, AN_EMBLEM = 64, AN_PANELS = 128, AN_BP = 256 };
static int g_animOff = 0;
static double AnimKf(int bit) { return (g_animOff & bit) ? 0 : AnimK(); }
static int g_tileStyle = 0, g_pageStyle = 0;   // library: covers / covers + names / list;  game page: Steam / cinema / minimal
struct XVib { WORD l, r; }; typedef DWORD(WINAPI* XSet_t)(DWORD, XVib*);
static XSet_t g_xset = nullptr; static int g_padIdx = -1;
static bool g_trayMin = false, g_trayClose = false, g_inTray = false, g_quitting = false;
static void FromTray();
static ULONGLONG g_embSpinStart = 0;          // title bar emblem spins once at start and on refresh
static RECT g_fltBtn{};
static bool g_fltOpen = false, g_viewOpen = false, g_sortOpen = false, g_mini = false;
static RECT g_sortBtn{};
static bool g_artOpen = false;
static void DiscordSet(int gi);
static bool g_statusBadges = true, g_toastsOn = true, g_bellOn = true, g_notifDl = true, g_notifSound = false, g_forceToast = false;
static ULONGLONG g_pageAnimT = 0, g_toastT = 0;   // page / view change and message animations
static float TileEnterP(int slot) {   // covers arrive one after another after a view change
    double ak = AnimKf(AN_COVERS);
    if (ak <= 0) return 1.f;
    double d = (double)(GetTickCount64() - g_pageAnimT) - std::min(slot, 24) * 13.0 * ak, dur = 260 * ak;
    if (d >= dur) return 1.f; if (d <= 0) return 0.f;
    float t = (float)(d / dur); return 1 - (1 - t) * (1 - t) * (1 - t);
}
static float PageAnimP() { double dur = 240 * AnimKf(AN_PAGE); ULONGLONG d = GetTickCount64() - g_pageAnimT; if (dur <= 0 || d >= dur) return 1.f; float t = (float)(d / dur); return 1 - (1 - t) * (1 - t) * (1 - t); }
static bool g_auto = false, g_autoMoved = false, g_autoSide = false; static POINT g_autoAt{};   // middle-mouse auto-scroll
static bool g_tileDrag = false; static int g_dragGi = -1; static POINT g_dragPt{}, g_downPt{};
// ---- launch profiles and tool shortcuts (stored per game in custom.ini)
struct LProfile { wstring name, exe, args, before, after, dir, id; bool split = false; };   // split: also shown as its own game
struct GTool { wstring name, target; };
static vector<wstring> SplitBar(const wstring& s) { vector<wstring> v; size_t a = 0; for (;;) { size_t b = s.find(L'|', a); v.push_back(s.substr(a, b == wstring::npos ? wstring::npos : b - a)); if (b == wstring::npos) break; a = b + 1; } return v; }
static wstring NoBar(wstring s) { s.erase(std::remove(s.begin(), s.end(), L'|'), s.end()); return s; }
static vector<LProfile> LoadProfiles(const wstring& key) {
    vector<LProfile> v;
    for (int i = 1; i <= 8; i++) {
        wstring s = CustStr(key, (L"Profile" + std::to_wstring(i)).c_str());
        if (s.empty()) continue;
        auto f = SplitBar(s); f.resize(8);
        if (f[0].empty()) continue;
        LProfile p{f[0], f[1], f[2], f[3], f[4], f[5], f[7]}; p.split = f[6] == L"1";
        if (p.id.empty()) p.id = std::to_wstring(i);   // older entries: the slot number
        v.push_back(p);
    }
    return v;
}
static void SaveProfiles(const wstring& key, const vector<LProfile>& v) {
    for (int i = 1; i <= 8; i++) {
        wstring val;
        if (i <= (int)v.size()) { const LProfile& p = v[i - 1]; val = NoBar(p.name) + L"|" + NoBar(p.exe) + L"|" + NoBar(p.args) + L"|" + NoBar(p.before) + L"|" + NoBar(p.after) + L"|" + NoBar(p.dir) + L"|" + (p.split ? L"1" : L"") + L"|" + NoBar(p.id); }
        CustSet(key, (L"Profile" + std::to_wstring(i)).c_str(), val);
    }
}
static wstring NewProfileId(const vector<LProfile>& v) {   // unique within the game, never reused by a later profile
    for (unsigned long long n = (unsigned long long)time(nullptr) % 46656ull * 7 + GetTickCount64() % 7;; n++) {
        wstring id; unsigned long long x = n; do { id += L"0123456789abcdefghijklmnopqrstuvwxyz"[x % 36]; x /= 36; } while (x);
        bool used = false; for (auto& p : v) if (p.id == id) used = true;
        if (!used) return id;
    }
}
static int ActiveProfile(const wstring& key, int count) { int a = _wtoi(CustStr(key, L"ActiveProfile").c_str()); return a >= 1 && a <= count ? a : 0; }
// ---- launch profiles shown as their own game: a copy of the game that always starts with that profile
static void ResetCover(Game& g);
static wstring OwnerStr(const Game& g, const wchar_t* k) { wstring v = CustStr(g.key, k); if (v.empty() && g.child) v = CustStr(g.parentKey, k); return v; }
static int GameByKey(const wstring& key) { for (int i = 0; i < (int)g_games.size(); i++) if (!g_games[i].removed && !_wcsicmp(g_games[i].key.c_str(), key.c_str())) return i; return -1; }
static vector<GTool> LoadTools(const wstring& key) {
    vector<GTool> v;
    for (int i = 1; i <= 12; i++) {
        wstring s = CustStr(key, (L"Tool" + std::to_wstring(i)).c_str());
        if (s.empty()) continue;
        auto f = SplitBar(s); f.resize(2);
        if (!f[1].empty()) v.push_back({f[0].empty() ? f[1] : f[0], f[1]});
    }
    return v;
}
static void SaveTools(const wstring& key, const vector<GTool>& v) {
    for (int i = 1; i <= 12; i++)
        CustSet(key, (L"Tool" + std::to_wstring(i)).c_str(), i <= (int)v.size() ? NoBar(v[i - 1].name) + L"|" + NoBar(v[i - 1].target) : L"");
}
// ---- achievement progress for the "Achievements" view (counts only, cached in cache\achsum.txt)
struct AchSum { int total = 0, done = 0; long long when = 0; };
static std::unordered_map<wstring, AchSum> g_achSum;
static volatile LONG g_achSumBusy = 0;
static const AchSum* AchOf(const Game& g) { if (!g.steam) return nullptr; auto it = g_achSum.find(g.appid); return it == g_achSum.end() || it->second.total <= 0 ? nullptr : &it->second; }
// ---- undo (Ctrl+Z or the button in the message): favourites, hidden, collections, status
struct UndoStep { wstring label; vector<std::function<void()>> fns; ULONGLONG t = 0; };
static UndoStep g_undo; static bool g_undoing = false, g_toastUndo = false;
static void Toast(const wstring& t, int ms);
static void PushUndo(const wstring& label, std::function<void()> fn) {
    if (g_undoing) return;
    ULONGLONG now = GetTickCount64();
    if (now - g_undo.t > 250) g_undo.fns.clear();   // a bulk action in one go = one undo step
    g_undo.fns.push_back(fn); g_undo.t = now;
    g_undo.label = g_undo.fns.size() > 1 ? std::to_wstring(g_undo.fns.size()) + L" games: " + label : label;
    g_forceToast = true; Toast(g_undo.label, 6000); g_forceToast = false;
    g_toastUndo = true;
}
static void DoUndo() {
    if (g_undo.fns.empty()) return;
    g_undoing = true;
    for (auto it = g_undo.fns.rbegin(); it != g_undo.fns.rend(); ++it) (*it)();
    g_undoing = false;
    g_undo.fns.clear();
    Toast(L"Undone", 2000);
}
// ---- notification centre: everything the launcher said in its messages
struct Note { time_t t; wstring text; };
static vector<Note> g_notes; static int g_notesUnseen = 0;
// ---- smart search
static wstring Squash(const wstring& s) { wstring o; for (wchar_t c : s) if (iswalnum(c)) o += (wchar_t)towlower(c); return o; }
static wstring Initials(const wstring& s) {
    wstring o; bool start = true;
    for (wchar_t c : s) {
        if (iswdigit(c)) { o += c; start = false; }
        else if (iswalnum(c)) { if (start) o += (wchar_t)towlower(c); start = false; }
        else start = true;
    }
    return o;
}
static const wchar_t* STATUS_NAMES_L[5] = {L"no status", L"playing", L"completed", L"backlog", L"abandoned"};
static bool SearchMatch(const Game& g, const wstring& f) {   // f is lower case
    if (g.sFor != g.name) { g.sFor = g.name; g.sLow = Lower(g.name); g.sSq = Squash(g.name); g.sIni = Initials(g.name); }
    if (g.sLow.find(f) != wstring::npos) return true;
    wstring sf = Squash(f);
    if (sf.empty()) return false;
    if (g.sSq.find(sf) != wstring::npos) return true;             // "gtav", "halflife"
    if (sf.size() >= 2 && g.sIni.compare(0, sf.size(), sf) == 0) return true;   // "rdr2"
    for (auto& c : g.cols) if (Lower(c).find(f) != wstring::npos) return true;          // collection names
    if (f.size() >= 3 && g.status && wstring(STATUS_NAMES_L[g.status]).compare(0, f.size(), f) == 0) return true;
    return false;
}
// ---- filters (header "Filters" panel): OR inside a group, AND between groups
static int g_flt = 0;
static const int FLT_N = 17;
static const wchar_t* FLT_NAMES[FLT_N] = {L"Installed", L"Never played", L"Last 2 weeks", L"10+ hours", L"Steam", L"Other stores", L"Favorites",
                                         L"Downloads & updates", L"Not installed", L"Playing", L"Completed", L"Backlog", L"Abandoned", L"No status", L"Problems", L"Epic Games", L"Short (under 10 h)"};
static const vector<vector<int>> FLT_GROUPS = {{0, 8}, {4, 5, 15}, {1, 2, 3, 16}, {9, 10, 11, 12, 13}, {6}, {7}, {14}};
static std::unordered_map<int, wstring> g_problems;   // game -> what's wrong (missing exe, listed twice)
static bool FltBit(const Game& g, int gi, int b) {
    long long now = (long long)time(nullptr);
    switch (b) {
    case 0: return g.installed;
    case 1: return g.playSec < 60;
    case 2: return g.lastPlayed > 0 && now - g.lastPlayed <= 14 * 86400;
    case 3: return g.playSec >= 36000;
    case 4: return g.steam;
    case 5: return !g.steam && !g.epic;
    case 15: return g.epic;
    case 16: return g.hltb > 0 && g.hltb < 10;
    case 6: return g.fav;
    case 7: return g.dl != 0;
    case 8: return !g.installed;
    case 9: case 10: case 11: case 12: return g.status == b - 8;
    case 13: return g.status == 0;
    case 14: return g_problems.count(gi) > 0;
    }
    return true;
}
static bool PassFlt(const Game& g, int gi) {
    if (!g_flt) return true;
    for (auto& grp : FLT_GROUPS) {
        bool any = false, ok = false;
        for (int b : grp) if (g_flt & (1 << b)) { any = true; if (FltBit(g, gi, b)) { ok = true; break; } }
        if (any && !ok) return false;
    }
    return true;
}
static bool ExistsCached(const wstring& p) {   // file checks while typing in search cost time: keep them 20 s
    static std::unordered_map<wstring, std::pair<bool, ULONGLONG>> cache;
    ULONGLONG now = GetTickCount64();
    auto it = cache.find(p);
    if (it != cache.end() && now - it->second.second < 20000) return it->second.first;
    bool e = GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
    cache[p] = {e, now};
    return e;
}
static void ComputeProblems() {
    g_problems.clear();
    std::unordered_map<wstring, int> byName;
    vector<std::pair<wstring, int>> steamDirs;
    for (int i = 0; i < (int)g_games.size(); i++) {
        const Game& g = g_games[i];
        if (g.removed) continue;
        if (!g.steam && !g.epic && !g.exe.empty() && !ExistsCached(g.exe)) g_problems[i] = L"Exe not found: " + g.exe;
        if (g.steam && g.installed && g.dir.size() > 3) steamDirs.push_back({Lower(g.dir) + L"\\", i});
        wstring k; for (wchar_t ch : Lower(g.name)) if (iswalnum(ch)) k += ch;
        if (k.empty()) continue;
        auto it = byName.find(k);
        if (it == byName.end()) { byName[k] = i; continue; }
        int j = it->second;
        auto src = [](const Game& x) { if (x.steam) return wstring(L"Steam"); if (x.epic) return wstring(L"Epic Games"); wstring s = CustStr(x.key, L"Source"); return s.empty() ? wstring(L"Other") : s == L"Ubisoft" ? wstring(L"Ubisoft Connect") : s == L"EA" ? wstring(L"EA app") : s; };
        if (!g_problems.count(i)) g_problems[i] = L"Listed twice - also as \"" + g_games[j].name + L"\" (" + src(g_games[j]) + L")";
        if (!g_problems.count(j)) g_problems[j] = L"Listed twice - also as \"" + g.name + L"\" (" + src(g) + L")";
    }
    for (int i = 0; i < (int)g_games.size(); i++) {
        const Game& g = g_games[i];
        if (g.removed || g.steam || g.exe.empty() || g_problems.count(i)) continue;
        wstring le = Lower(g.exe);
        for (auto& sd : steamDirs) if (le.compare(0, sd.first.size(), sd.first) == 0) { g_problems[i] = L"Already in your Steam library as \"" + g_games[sd.second].name + L"\""; break; }
    }
}
static void Refilter() {
    ComputeProblems();
    // g_games itself is never reordered (the cover loader thread holds indices into it)
    wstring f = Lower(g_filter);
    g_collections.clear();
    for (auto& g : g_games) if (!g.removed) for (auto& c : g.cols) {
        bool have = false;
        for (auto& x : g_collections) if (!_wcsicmp(x.c_str(), c.c_str())) have = true;
        if (!have) g_collections.push_back(c);
    }
    std::sort(g_collections.begin(), g_collections.end(), [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    if (g_viewMode == V_COL) {
        bool ok = false;
        for (auto& c : g_collections) if (!_wcsicmp(c.c_str(), g_viewCol.c_str())) ok = true;
        if (!ok) g_viewMode = V_ALL;
    }

    vector<int> visible, byName;
    for (int i = 0; i < (int)g_games.size(); i++) {
        Game& g = g_games[i];
        if (g.removed) continue;
        if (!g.installed && !g_showUninstalled && g_viewMode != V_NOTINST) continue;
        if (!f.empty() && !SearchMatch(g, f)) continue;
        if (!PassFlt(g, i)) continue;
        if (!g.hidden) byName.push_back(i);
        if (g_viewMode == V_HIDDEN ? !g.hidden : g.hidden) continue;
        if (g_viewMode == V_FAV && !g.fav) continue;
        if (g_viewMode == V_COL && !HasCol(g, g_viewCol)) continue;
        if (g_viewMode == V_INSTALLED && !g.installed) continue;
        if (g_viewMode == V_NOTINST && g.installed) continue;
        if (g_viewMode == V_PROBLEMS && !g_problems.count(i)) continue;
        if (g_viewMode == V_ACH && !AchOf(g)) continue;
        visible.push_back(i);
    }
    std::stable_sort(byName.begin(), byName.end(), ByName);
    std::stable_sort(visible.begin(), visible.end(), ByName);
    if (g_sort == 1) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    if (g_sort == 2) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].playSec > g_games[b].playSec; });
    if (g_sort == 3) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].size > g_games[b].size; });
    if (g_sort == 4) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) { return g_games[a].added > g_games[b].added; });
    if (g_viewMode == V_ACH) std::stable_sort(visible.begin(), visible.end(), [](int a, int b) {   // closest to 100 % first, finished ones last
        const AchSum* x = AchOf(g_games[a]); const AchSum* y = AchOf(g_games[b]);
        double px = x ? (double)x->done / x->total : 0, py = y ? (double)y->done / y->total : 0;
        bool fx = px >= 1, fy = py >= 1;
        if (fx != fy) return !fx;
        return px > py;
    });
    g_view = visible;
    if (g_viewMode == V_COLLECTIONS) g_view.clear();

    // shelves on the home page (all games, no search)
    g_shelfData.assign(g_shelves.size(), {});
    g_shelfPos.resize(g_shelves.size(), 0); g_shelfTgt.resize(g_shelves.size(), 0);
    if (g_viewMode == V_HOME && f.empty() && !g_flt) {
        for (size_t k = 0; k < g_shelves.size(); k++) {
            wstring src = ShelfBase(g_shelves[k]);
            vector<int>& l = g_shelfData[k];
            for (int i : byName) {
                Game& g = g_games[i];
                bool in = src == L"recent" ? g.lastPlayed > 0 : src == L"fav" ? g.fav : src == L"added" ? g.added > 0 : src == L"unplayed" ? (g.installed && g.lastPlayed <= 0 && g.playSec <= 0) :
                          src == L"most" ? g.playSec > 0 : src == L"steam" ? g.steam : src == L"nonsteam" ? !g.steam : src == L"installed" ? g.installed : src == L"notinst" ? !g.installed : (src.size() == 7 && src.rfind(L"status", 0) == 0) ? g.status == src[6] - L'0' :
                          src.rfind(L"col:", 0) == 0 ? HasCol(g, src.substr(4)) : false;
                if (in) l.push_back(i);
            }
            if (src == L"recent") std::stable_sort(l.begin(), l.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
            if (src == L"added") std::stable_sort(l.begin(), l.end(), [](int a, int b) { return g_games[a].added > g_games[b].added; });
            if (src == L"most") std::stable_sort(l.begin(), l.end(), [](int a, int b) { return g_games[a].playSec > g_games[b].playSec; });
            if (l.size() > 40) l.resize(40);
        }
        g_view.clear();   // Home shows only shelves
    }

    // sidebar: grouped like Steam (favorites, collections, all), flat while searching
    g_sideRows.clear();
    auto group = [&](const wstring& key, const wstring& label, const vector<int>& list) {
        if (list.empty()) return;
        g_sideRows.push_back({true, key, label, -1, (int)list.size()});
        if (!GroupClosed(key)) for (int i : list) g_sideRows.push_back({false, key, L"", i, 0});
    };
    if (!f.empty()) { group(L"*search", L"RESULTS", byName); return; }
    vector<int> favs;
    for (int i : byName) if (g_games[i].fav) favs.push_back(i);
    group(L"*fav", L"FAVORITES", favs);
    for (auto& c : g_collections) {
        vector<int> l;
        for (int i : byName) if (HasCol(g_games[i], c)) l.push_back(i);
        group(L"c:" + c, c, l);
    }
    group(L"*all", L"ALL GAMES", byName);
}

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

// ---------------------------------------------------------------- actions
static void LayoutEdit();
// ---- back / forward history (title bar arrows, mouse buttons 4 / 5, Alt+Left / Alt+Right)
struct NavState { bool detail; int gi; int mode; wstring col; };
static vector<NavState> g_hist; static int g_histPos = -1; static bool g_navBusy = false;
static void NavRecord() {
    if (g_navBusy) return;
    NavState s{g_detail, g_detail ? g_sel : -1, (int)g_viewMode, g_viewCol};
    if (g_histPos >= 0 && g_histPos < (int)g_hist.size()) {
        auto& c = g_hist[g_histPos];
        if (c.detail == s.detail && c.gi == s.gi && c.mode == s.mode && c.col == s.col) return;
    }
    g_hist.resize(g_histPos + 1);
    g_hist.push_back(s);
    if (g_hist.size() > 60) g_hist.erase(g_hist.begin());
    g_histPos = (int)g_hist.size() - 1;
}
static bool NavCan(int d) { int p = g_histPos + d; return p >= 0 && p < (int)g_hist.size(); }
static void ShowGame(int gi); static void ShowLibrary();
static void NavGo(int d) {
    if (!NavCan(d)) return;
    g_histPos += d;
    NavState s = g_hist[g_histPos];
    g_navBusy = true;
    if (s.mode != (int)g_viewMode || s.col != g_viewCol) {
        g_viewMode = (decltype(g_viewMode))s.mode; g_viewCol = s.col; g_gridScroll = 0;
        g_selSet.clear(); g_selAnchor = -1;
        Refilter();
    }
    if (s.detail && s.gi >= 0 && s.gi < (int)g_games.size() && !g_games[s.gi].removed) ShowGame(s.gi);
    else ShowLibrary();
    g_navBusy = false;
}
static void ShowGame(int gi) { Snd(SND_CLICK); if (g_padActive) { g_hovT = H_PLAY; g_hovI = -1; g_hovSlot = 0; } if (gi != g_sel) { g_logoEdit = false; g_achOpen = false; } if (!g_detail || gi != g_sel) { g_pageAnimT = GetTickCount64(); Animate(); } g_sel = gi; g_detail = true; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); NavRecord(); }
static void ShowLibrary() { if (g_detail) { Snd(SND_BACK); g_pageAnimT = GetTickCount64(); Animate(); } g_detail = false; g_achOpen = false; g_logoEdit = false; LayoutEdit(); InvalidateRect(g_hwnd, nullptr, FALSE); NavRecord(); }

// ---- play sessions: a game counts as running while any process from its folder is alive
static volatile LONG g_sessions = 0;
static bool g_restoreAfter = true, g_closeAfterSessions = false;
struct Session { int gi; wstring dir; HANDLE proc; };

static bool AnyProcessIn(const wstring& dirLower) {
    if (dirLower.size() < 4) return false;   // never track a whole drive
    bool found = false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof(pe)};
    DWORD self = GetCurrentProcessId();
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
        if (pe.th32ProcessID == self || pe.th32ProcessID == 0) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t path[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) {
            wstring lp = Lower(wstring(path, n));
            if (lp.compare(0, dirLower.size(), dirLower) == 0) found = true;
        }
        CloseHandle(p);
    }
    CloseHandle(snap);
    return found;
}
static DWORD WINAPI Tracker(LPVOID param) {
    Session* s = (Session*)param;
    ULONGLONG start = GetTickCount64(), last = start;
    bool seen = false;
    if (s->proc) { WaitForSingleObject(s->proc, INFINITE); CloseHandle(s->proc); last = GetTickCount64(); seen = true; }
    int misses = 0;
    for (;;) {   // launcher stubs often start the real game exe and quit, so keep watching the folder
        if (AnyProcessIn(s->dir)) { last = GetTickCount64(); seen = true; misses = 0; }
        else if (seen) { if (++misses >= 2) break; }
        else if (GetTickCount64() - start > 120000) break;   // never started (e.g. Steam update dialog)
        Sleep(3000);
    }
    LONG secs = seen ? (LONG)((last - start) / 1000) : 0;
    PostMessageW(g_hwnd, WM_APP + 1, (WPARAM)s->gi, (LPARAM)secs);
    delete s;
    return 0;
}
static void LaunchExtrasAfter(int gi);
static void SessionEnded(int gi, long long secs) {
    Game& g = g_games[gi];
    LaunchExtrasAfter(gi);
    DiscordSet(-1);
    InterlockedExchange(&g.running, 0);
    LONG left = InterlockedDecrement(&g_sessions);
    if ((!g.steam || g.child) && secs > 0) {   // Steam tracks its own games; we read that on startup (profiles as own games: we count)
        g.playSec += secs;
        CustSet(g.key, L"Playtime", std::to_wstring(g.playSec));
    }
    if (g_sort == 2) Refilter();
    if (left == 0) {
        if (g_closeAfterSessions) { DestroyWindow(g_hwnd); return; }
        if (g_restoreAfter && (IsIconic(g_hwnd) || g_inTray)) FromTray();
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------- launch splash
// Full-screen banner + logo while a game starts; closes when the game's window comes to the front.
struct SplashState {
    HWND h = nullptr; int gi = -1; ULONGLONG start = 0; int alpha = 0; bool closing = false, sawRunning = false;
    HDC bgDC = nullptr; HBITMAP bgBmp = nullptr; HGDIOBJ bgOld = nullptr; int w = 0, hgt = 0; wstring dirLower;
};
static SplashState g_spl;
static void SplashClose() { if (g_spl.h) g_spl.closing = true; }
static void SplashDestroy() {
    if (g_spl.h) { KillTimer(g_spl.h, 1); DestroyWindow(g_spl.h); }
    if (g_spl.bgDC) { SelectObject(g_spl.bgDC, g_spl.bgOld); DeleteObject(g_spl.bgBmp); DeleteDC(g_spl.bgDC); }
    g_spl = SplashState();
}
static void SplashBuild(Game& gm) {
    int w = g_spl.w, h = g_spl.hgt;
    HDC sdc = GetDC(nullptr);
    g_spl.bgDC = CreateCompatibleDC(sdc);
    g_spl.bgBmp = CreateCompatibleBitmap(sdc, w, h);
    ReleaseDC(nullptr, sdc);
    g_spl.bgOld = SelectObject(g_spl.bgDC, g_spl.bgBmp);
    Graphics g(g_spl.bgDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.Clear(C(COL_PAGE));
    bool blur = false;
    Image* im = LoadImg(gm.hero);
    if (!im) { im = LoadImg(gm.header); blur = true; }
    if (!im) { im = LoadImg(gm.cover); blur = true; }
    if (im) {
        if (!blur) DrawFill(g, im, RectF(0, 0, (REAL)w, (REAL)h), 0.35f);
        else {   // small pictures: use them as a soft blurred backdrop
            Bitmap small(48, 27, PixelFormat32bppPARGB);
            { Graphics gs(&small); gs.SetInterpolationMode(InterpolationModeHighQualityBicubic); DrawFill(gs, im, RectF(0, 0, 48, 27)); }
            g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
            ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);
            g.DrawImage(&small, Rect(0, 0, w, h), 0, 0, 48, 27, UnitPixel, &ia);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        }
        delete im;
    }
    SolidBrush veil(C(0x000000, blur ? 110 : 60));
    g.FillRectangle(&veil, 0, 0, w, h);
    LinearGradientBrush fade(PointF(0, h * 0.35f), PointF(0, (REAL)h + 1), C(COL_PAGE, 0), C(COL_PAGE, 240)); fade.SetWrapMode(WrapModeTileFlipXY);
    g.FillRectangle(&fade, RectF(0, h * 0.35f, (REAL)w, h * 0.65f + 1));
    // logo, or the name in big letters
    RectF box(w * 0.29f, h * 0.22f, w * 0.42f, h * 0.30f);
    if (Image* lg = LoadImg(gm.logo)) {
        RectF d = Fit(lg, box);
        SolidBrush glow(C(0x000000, 0));
        g.DrawImage(lg, d);
        delete lg;
    } else {
        FontFamily ff(L"Segoe UI");
        Font big(&ff, (REAL)std::max(S(36), w / 26), FontStyleBold, UnitPixel);
        RectF sh = box; sh.Offset((REAL)S(3), (REAL)S(3));
        DrawText(g, gm.name, &big, C(0x000000, 150), sh, StringAlignmentCenter, StringAlignmentCenter, true);
        DrawText(g, gm.name, &big, C(0xffffff), box, StringAlignmentCenter, StringAlignmentCenter, true);
    }
    FontFamily ff(L"Segoe UI");
    Font lab(&ff, (REAL)S(15), FontStyleBold, UnitPixel);
    DrawText(g, L"STARTING", &lab, C(COL_ACCENT), RectF(0, h * 0.62f, (REAL)w, (REAL)S(24)), StringAlignmentCenter);
    DrawText(g, gm.name, fItem, C(COL_TEXT), RectF(0, h * 0.62f + S(26), (REAL)w, (REAL)S(24)), StringAlignmentCenter);
    DrawText(g, L"Esc or click to hide", fInfo, C(0xffffff, 110), RectF(0, h - S(48), (REAL)w, (REAL)S(24)), StringAlignmentCenter);
}
static void SplashPaint(HDC hdc) {
    int w = g_spl.w, h = g_spl.hgt;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, g_spl.bgDC, 0, 0, SRCCOPY);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        REAL tw = (REAL)S(300), tx = (w - tw) / 2, ty = h * 0.62f + S(62);
        SolidBrush track(C(0xffffff, 40));
        FillRound(g, &track, RectF(tx, ty, tw, (REAL)S(4)), (REAL)S(2));
        double t = (GetTickCount64() - g_spl.start) / 1000.0;
        double p = fmod(t / 1.3, 1.0);
        double seg = 0.32, a = (p * (1 + seg)) - seg, b2 = a + seg;   // sliding segment
        a = std::max(0.0, a); b2 = std::min(1.0, b2);
        if (b2 > a) { SolidBrush bar(C(COL_ACCENT)); FillRound(g, &bar, RectF(tx + tw * (REAL)a, ty, tw * (REAL)(b2 - a), (REAL)S(4)), (REAL)S(2)); }
        {   // the emblem's pistons spin up while the game starts
            double T = 1.5, ang = t < T ? 120 * t + 200 * t * t : 120 * T + 200 * T * T + 720 * (t - T);
            REAL es = (REAL)S(64); DrawEmblemSpin(g, (w - es) / 2, h * 0.62f - S(86), es, (REAL)fmod(ang, 360.0));
        }
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
}
static void FromTray();
static bool ProcessInDir(DWORD pid, const wstring& dirLower) {
    if (dirLower.size() < 4) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    wchar_t path[MAX_PATH * 2]; DWORD n = MAX_PATH * 2; bool in = false;
    if (QueryFullProcessImageNameW(p, 0, path, &n)) in = Lower(wstring(path, n)).compare(0, dirLower.size(), dirLower) == 0;
    CloseHandle(p);
    return in;
}
static LRESULT CALLBACK SplashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); if (g_spl.bgDC) SplashPaint(dc); EndPaint(h, &ps); return 0; }
    case WM_TIMER: {
        ULONGLONG t = GetTickCount64() - g_spl.start;
        if (!g_spl.closing) {
            g_spl.alpha = std::min(255, g_spl.alpha + 32);
            HWND fg = GetForegroundWindow();
            DWORD pid = 0;
            if (fg && fg != h && fg != g_hwnd && GetWindowThreadProcessId(fg, &pid) && ProcessInDir(pid, g_spl.dirLower)) SplashClose();   // the game is in front
            if (g_spl.gi >= 0) {
                if (g_games[g_spl.gi].running) g_spl.sawRunning = true;
                else if (g_spl.sawRunning) SplashClose();   // game already ended
            }
            if (t > 45000) SplashClose();
        } else {
            g_spl.alpha -= 40;
            if (g_spl.alpha <= 0) { SplashDestroy(); return 0; }
        }
        SetLayeredWindowAttributes(h, 0, (BYTE)std::max(0, g_spl.alpha), LWA_ALPHA);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN: if (wp == VK_ESCAPE || wp == VK_RETURN || wp == VK_SPACE) SplashClose(); return 0;
    case WM_LBUTTONUP: case WM_RBUTTONUP: SplashClose(); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void ShowSplash(int gi) {
    if (!g_splashOn) return;
    SplashDestroy();
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc{}; wc.lpfnWndProc = SplashProc; wc.hInstance = hi;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"DieselSplash";
        RegisterClassW(&wc); reg = true;
    }
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    RECT r = mi.rcMonitor;
    Game& gm = g_games[gi];
    g_spl.gi = gi; g_spl.w = r.right - r.left; g_spl.hgt = r.bottom - r.top;
    g_spl.start = GetTickCount64();
    g_spl.dirLower = Lower(gm.dir) + L"\\";
    SplashBuild(gm);
    // not topmost: Steam's own dialogs (updates, cloud sync) can still come in front of it
    g_spl.h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, L"DieselSplash", L"", WS_POPUP,
                              r.left, r.top, g_spl.w, g_spl.hgt, nullptr, nullptr, hi, nullptr);
    SetLayeredWindowAttributes(g_spl.h, 0, 0, LWA_ALPHA);
    ShowWindow(g_spl.h, SW_SHOW);
    SetForegroundWindow(g_spl.h);
    SetTimer(g_spl.h, 1, 33, nullptr);
}

static void Toast(const wstring& t, int ms = 5000);
// ---- closing a running game by hand: ask its windows to close, offer to force it after a few seconds
static vector<DWORD> GamePids(const wstring& dirLower) {
    vector<DWORD> pids;
    if (dirLower.size() < 4) return pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{sizeof(pe)};
    DWORD self = GetCurrentProcessId();
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (pe.th32ProcessID != self && pe.th32ProcessID != 0 && ProcessInDir(pe.th32ProcessID, dirLower)) pids.push_back(pe.th32ProcessID);
    CloseHandle(snap);
    return pids;
}
static int g_closingGi = -1; static ULONGLONG g_closingStart = 0;
static BOOL CALLBACK CloseWindowsOf(HWND w, LPARAM lp) {
    auto* pids = (vector<DWORD>*)lp;
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid);
    if (IsWindowVisible(w) && std::find(pids->begin(), pids->end(), pid) != pids->end()) PostMessageW(w, WM_CLOSE, 0, 0);
    return TRUE;
}
static void CloseGame(int gi) {
    if (gi < 0) return;
    Game& g = g_games[gi];
    wstring dir = Lower(g.dir) + L"\\";
    vector<DWORD> pids = GamePids(dir);
    if (pids.empty()) { Toast(g.name + L" is not running anymore"); InterlockedExchange(&g.running, 0); InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (!DarkConfirm((L"Close " + g.name + L"?\nUnsaved progress may be lost."), L"Yes", L"CloseGame")) return;
    EnumWindows(CloseWindowsOf, (LPARAM)&pids);   // polite first, like clicking the window's X
    g_closingGi = gi; g_closingStart = GetTickCount64();
    SetTimer(g_hwnd, 5, 500, nullptr);
    Toast(L"Closing " + g.name + L"...", 8000);
}
static void CloseGameTick() {
    if (g_closingGi < 0) { KillTimer(g_hwnd, 5); return; }
    Game& g = g_games[g_closingGi];
    vector<DWORD> pids = GamePids(Lower(g.dir) + L"\\");
    if (pids.empty()) { KillTimer(g_hwnd, 5); Toast(g.name + L" was closed"); g_closingGi = -1; return; }
    if (GetTickCount64() - g_closingStart < 6000) return;
    KillTimer(g_hwnd, 5);
    int gi = g_closingGi; g_closingGi = -1;
    if (!DarkConfirm((g_games[gi].name + L" is not closing.\nForce it to close?"), L"Yes")) return;
    int failed = 0;
    for (DWORD pid : GamePids(Lower(g_games[gi].dir) + L"\\")) {
        HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (!p || !TerminateProcess(p, 1)) failed++;
        if (p) CloseHandle(p);
    }
    Toast(failed ? L"Could not close every process (the game may run as administrator)" : g_games[gi].name + L" was closed", 7000);
}

// ---- per-game launch extras (custom.ini): run before / after, apps to close while playing
static std::map<int, vector<wstring>> g_reopen;   // game -> exe paths closed for it, started again afterwards
static void RunCmd(const wstring& cmd, DWORD waitMs) {
    if (cmd.empty()) return;
    wstring line = L"cmd.exe /c " + cmd;
    STARTUPINFOW si{sizeof(si)}; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &line[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        if (waitMs) WaitForSingleObject(pi.hProcess, waitMs);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    } else Toast(L"Could not run: " + cmd, 5000);
}
// ---------------------------------------------------------------- plugins
// A plugin is an .ini file in the "plugins" folder (or plugins\<name>\plugin.ini, next to its scripts).
// It adds actions to the game menu, or runs them before / after a game. See plugins\README.txt.
static wstring BaseName(const wstring& p);
struct PlugAction { wstring name, when, run, args, games; bool wait = false, hidden = false; };
struct Plugin { wstring id, name, desc, author, version, file, folder; bool on = true; vector<PlugAction> acts; };
static vector<Plugin> g_plugins;
static wstring PluginsDir() { return g_dir + L"\\plugins"; }
static wstring PlugIni(const wstring& f, const wchar_t* sec, const wchar_t* k) {   // value without a trailing "  ; comment"
    wchar_t b[2048]; GetPrivateProfileStringW(sec, k, L"", b, 2048, f.c_str());
    wstring v = b;
    for (size_t i = 1; i < v.size(); i++) if (v[i] == L';' && iswspace(v[i - 1])) { v.resize(i); break; }
    while (!v.empty() && iswspace(v.back())) v.pop_back();
    return v;
}
static bool PluginOff(const wstring& id) { wstring l = L";" + Lower(IniStr(L"Launcher", L"PluginsOff")) + L";"; return l.find(L";" + Lower(id) + L";") != wstring::npos; }
static void SetPluginOff(const wstring& id, bool off) {
    wstring l = IniStr(L"Launcher", L"PluginsOff"), out;
    for (size_t a = 0; a <= l.size();) { size_t b = l.find(L';', a); if (b == wstring::npos) b = l.size(); wstring x = l.substr(a, b - a); if (!x.empty() && _wcsicmp(x.c_str(), id.c_str())) out += (out.empty() ? L"" : L";") + x; a = b + 1; }
    if (off) out += (out.empty() ? L"" : L";") + id;
    SaveStr(L"PluginsOff", out);
}
static void LoadPlugin(const wstring& file, const wstring& id) {
    Plugin pl; pl.file = file; pl.id = id; pl.folder = file.substr(0, file.find_last_of(L"\\"));
    pl.name = PlugIni(file, L"Plugin", L"Name"); if (pl.name.empty()) pl.name = id;
    pl.desc = PlugIni(file, L"Plugin", L"Description"); pl.author = PlugIni(file, L"Plugin", L"Author"); pl.version = PlugIni(file, L"Plugin", L"Version");
    for (int i = 1; i <= 20; i++) {
        wstring sec = L"Action" + std::to_wstring(i);
        PlugAction a; a.run = PlugIni(file, sec.c_str(), L"Run");
        if (a.run.empty()) continue;
        a.name = PlugIni(file, sec.c_str(), L"Name"); if (a.name.empty()) a.name = BaseName(a.run);
        a.when = Lower(PlugIni(file, sec.c_str(), L"When")); if (a.when != L"before" && a.when != L"after") a.when = L"menu";
        a.args = PlugIni(file, sec.c_str(), L"Args"); a.games = PlugIni(file, sec.c_str(), L"Games");
        a.wait = PlugIni(file, sec.c_str(), L"Wait") == L"1"; a.hidden = PlugIni(file, sec.c_str(), L"Hidden") == L"1";
        pl.acts.push_back(a);
    }
    pl.on = !PluginOff(id);
    g_plugins.push_back(pl);
}
static void LoadPlugins() {
    g_plugins.clear();
    wstring dir = PluginsDir();
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { wstring f = dir + L"\\" + n + L"\\plugin.ini"; if (Exists(f)) LoadPlugin(f, n); }
        else if (n.size() > 4 && !_wcsicmp(n.c_str() + n.size() - 4, L".ini")) LoadPlugin(dir + L"\\" + n, n.substr(0, n.size() - 4));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_plugins.begin(), g_plugins.end(), [](const Plugin& a, const Plugin& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    Log(L"Plugins: " + std::to_wstring(g_plugins.size()) + L" loaded");
}
static bool PlugMatches(const PlugAction& a, const Game& g) {
    wstring list = Lower(a.games);
    if (list.empty() || list == L"*") return true;
    wstring store = g.steam ? L"steam" : g.epic ? L"epic" : Lower(CustStr(g.key, L"Source"));
    for (size_t p = 0; p <= list.size();) {
        size_t e = list.find_first_of(L";,", p); if (e == wstring::npos) e = list.size();
        wstring t = list.substr(p, e - p); p = e + 1;
        while (!t.empty() && iswspace(t.back())) t.pop_back(); while (!t.empty() && iswspace(t[0])) t.erase(0, 1);
        if (t.empty()) continue;
        if (t == L"*") return true;
        if (t == L"steam" || t == L"epic" || t == L"gog" || t == L"ea" || t == L"ubisoft") { if (store == t) return true; continue; }
        if (t == L"nonsteam") { if (!g.steam) return true; continue; }
        if (t.rfind(L"key:", 0) == 0) { if (Lower(g.key) == t.substr(4)) return true; continue; }
        if (std::all_of(t.begin(), t.end(), iswdigit)) { if (g.appid == t) return true; continue; }
        if (PathMatchSpecW(Lower(g.name).c_str(), t.c_str()) || PathMatchSpecW(Lower(g.origName).c_str(), t.c_str())) return true;
    }
    return false;
}
static wstring PlugExpand(wstring s, const Game& g, const Plugin& pl, const wstring& profile) {
    const std::pair<const wchar_t*, wstring> vars[] = {{L"{name}", g.name}, {L"{dir}", g.dir}, {L"{exe}", g.exe}, {L"{appid}", g.appid}, {L"{key}", g.key},
        {L"{store}", g.steam ? L"steam" : g.epic ? L"epic" : CustStr(g.key, L"Source")}, {L"{profile}", profile}, {L"{launcher}", g_dir}, {L"{plugin}", pl.folder}};
    for (auto& v : vars) for (size_t p = 0; (p = s.find(v.first, p)) != wstring::npos; p += v.second.size()) s.replace(p, wcslen(v.first), v.second);
    return s;
}
static void PlugRun(const Plugin& pl, const PlugAction& a, const Game& g, const wstring& profile, DWORD waitMs) {
    wstring run = PlugExpand(a.run, g, pl, profile), args = PlugExpand(a.args, g, pl, profile);
    if (run.find(L':') == wstring::npos && run.rfind(L"\\\\", 0) != 0) run = pl.folder + L"\\" + run;   // relative to the plugin
    wstring ext = Lower(run.size() > 4 ? run.substr(run.size() - 4) : L"");
    wstring file = run, par = args;
    if (ext == L".ps1") { file = L"powershell.exe"; par = L"-NoProfile -ExecutionPolicy Bypass -File \"" + run + L"\" " + args; }
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI; sei.hwnd = g_hwnd; sei.lpVerb = L"open"; sei.lpFile = file.c_str();
    sei.lpParameters = par.empty() ? nullptr : par.c_str(); sei.lpDirectory = pl.folder.c_str(); sei.nShow = a.hidden ? SW_HIDE : SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) { Log(L"Plugin " + pl.name + L": could not run " + run); Toast(L"Plugin \"" + pl.name + L"\": could not run " + BaseName(run), 6000); return; }
    Log(L"Plugin " + pl.name + L": " + a.name + L" (" + g.name + L")");
    if (sei.hProcess) { if (waitMs) WaitForSingleObject(sei.hProcess, waitMs); CloseHandle(sei.hProcess); }
}
static void PlugHooks(int gi, const wchar_t* when, const wstring& profile) {   // "before" / "after" actions of all switched-on plugins
    const Game& g = g_games[gi];
    for (auto& pl : g_plugins) if (pl.on) for (auto& a : pl.acts)
        if (a.when == when && PlugMatches(a, g)) { if (a.wait && !wcscmp(when, L"before")) SetCursor(LoadCursor(nullptr, IDC_WAIT)); PlugRun(pl, a, g, profile, a.wait && !wcscmp(when, L"before") ? 60000 : 0); }
}
static void PluginsReadme() {
    wstring dir = PluginsDir(); CreateDirectoryW(dir.c_str(), nullptr);
    wstring f = dir + L"\\README.txt";
    if (Exists(f)) return;
    std::string t =
        "Diesel Launcher plugins\r\n=======================\r\n\r\n"
        "A plugin is a small .ini file in this folder - or a folder with a plugin.ini inside, next to its scripts.\r\n"
        "It can add actions to a game's menu (right-click > Plugins) and run things before or after a game starts.\r\n"
        "Switch plugins on or off in Settings > Plugins. After editing a file, press \"Reload plugins\" there.\r\n\r\n"
        "[Plugin]\r\nName=Save backup\r\nDescription=Copies the save folder before each start\r\nAuthor=you\r\nVersion=1.0\r\n\r\n"
        "[Action1]                     ; up to Action20\r\nName=Back up saves now\r\n"
        "When=menu                     ; menu (game menu > Plugins), before (game start), after (game closed)\r\n"
        "Run=backup.bat                ; .exe .bat .cmd .ps1 .lnk - relative to the plugin's folder, or a full path\r\n"
        "Args=\"{dir}\" \"{name}\"\r\n"
        "Games=*                       ; * = all, or a list: steam; epic; gog; ea; ubisoft; nonsteam; 489830 (Steam app id); Skyrim* (name); key:steam_489830\r\n"
        "Wait=1                        ; before: wait until it has finished (at most 60 s) before the game starts\r\n"
        "Hidden=1                      ; no window\r\n\r\n"
        "Placeholders in Run and Args: {name} {dir} {exe} {appid} {key} {store} {profile} (launch profile name) {launcher} {plugin} (the plugin's folder)\r\n";
    AppendFile(f, t);
}
static BOOL CALLBACK CloseWndProc(HWND h, LPARAM pid) {
    DWORD p = 0; GetWindowThreadProcessId(h, &p);
    if (p == (DWORD)pid) PostMessageW(h, WM_CLOSE, 0, 0);
    return TRUE;
}
static void CloseAppsFor(int gi, const wstring& list) {
    vector<wstring> names;
    for (size_t a = 0; a <= list.size();) {
        size_t b = list.find_first_of(L",;", a); if (b == wstring::npos) b = list.size();
        wstring n = list.substr(a, b - a);
        while (!n.empty() && iswspace(n.back())) n.pop_back();
        while (!n.empty() && iswspace(n[0])) n.erase(0, 1);
        if (!n.empty()) { if (Lower(n).find(L".exe") == wstring::npos) n += L".exe"; names.push_back(Lower(n)); }
        a = b + 1;
    }
    if (names.empty()) return;
    vector<HANDLE> procs; vector<wstring> paths;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    if (snap != INVALID_HANDLE_VALUE && Process32FirstW(snap, &pe)) do {
        if (std::find(names.begin(), names.end(), Lower(pe.szExeFile)) == names.end()) continue;
        HANDLE ph = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!ph) continue;
        wchar_t p[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(ph, 0, p, &n)) {
            wstring s = p;
            if (std::find(paths.begin(), paths.end(), s) == paths.end()) paths.push_back(s);
        }
        EnumWindows(CloseWndProc, (LPARAM)pe.th32ProcessID);
        procs.push_back(ph);
    } while (Process32NextW(snap, &pe));
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    if (!procs.empty()) {
        WaitForMultipleObjects((DWORD)std::min<size_t>(procs.size(), MAXIMUM_WAIT_OBJECTS), procs.data(), TRUE, 1500);
        for (HANDLE ph : procs) { if (WaitForSingleObject(ph, 0) == WAIT_TIMEOUT) TerminateProcess(ph, 0); CloseHandle(ph); }   // tray apps ignore WM_CLOSE
    }
    if (!paths.empty()) g_reopen[gi] = paths;
}
// before the game starts
static std::map<int, wstring> g_afterCmd;   // game -> command to run when it closes
static std::map<int, wstring> g_lastProfName;   // profile a running game was started with (for plugins)
static void LaunchExtrasBefore(int gi, const LProfile* pr) {
    const Game& g = g_games[gi];
    wstring close = OwnerStr(g, L"CloseApps"), before = pr && !pr->before.empty() ? pr->before : OwnerStr(g, L"RunBefore");
    g_afterCmd[gi] = pr && !pr->after.empty() ? pr->after : OwnerStr(g, L"RunAfter");
    if (!close.empty()) CloseAppsFor(gi, close);
    if (!before.empty()) { SetCursor(LoadCursor(nullptr, IDC_WAIT)); RunCmd(before, 15000); }
    g_lastProfName[gi] = pr ? pr->name : L"";
    PlugHooks(gi, L"before", g_lastProfName[gi]);
}
// after the game has closed
static void LaunchExtrasAfter(int gi) {
    if (gi < 0 || gi >= (int)g_games.size()) return;
    { auto ac = g_afterCmd.find(gi); RunCmd(ac != g_afterCmd.end() ? ac->second : OwnerStr(g_games[gi], L"RunAfter"), 0); if (ac != g_afterCmd.end()) g_afterCmd.erase(ac); }
    PlugHooks(gi, L"after", g_lastProfName[gi]);
    auto it = g_reopen.find(gi);
    if (it != g_reopen.end()) {
        for (auto& p : it->second) {
            wstring d = p.substr(0, p.find_last_of(L"\\/"));
            ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, d.c_str(), SW_SHOWMINNOACTIVE);
        }
        g_reopen.erase(it);
    }
}
// ---- Discord status ("Playing <game> via Diesel Launcher"), through Discord's local IPC pipe
static bool g_discordOn = false;
static HANDLE g_dcPipe = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_dcCs; static bool g_dcInit = false;
static std::string JEsc(const wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(n > 0 ? n - 1 : 0, '\0'); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &u[0], n, nullptr, nullptr);
    std::string o;
    for (char c : u) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if ((unsigned char)c < 32) o += ' '; else o += c; }
    return o;
}
static bool DcFrame(int op, const std::string& js) {
    if (g_dcPipe == INVALID_HANDLE_VALUE) return false;
    std::string b(8, '\0'); int len = (int)js.size();
    memcpy(&b[0], &op, 4); memcpy(&b[4], &len, 4); b += js;
    DWORD w = 0;
    if (!WriteFile(g_dcPipe, b.data(), (DWORD)b.size(), &w, nullptr)) { CloseHandle(g_dcPipe); g_dcPipe = INVALID_HANDLE_VALUE; return false; }
    char hdr[8]; DWORD r = 0;   // read (and ignore) Discord's answer
    if (ReadFile(g_dcPipe, hdr, 8, &r, nullptr) && r == 8) { int l = 0; memcpy(&l, hdr + 4, 4); if (l > 0 && l < 65536) { std::string body(l, '\0'); ReadFile(g_dcPipe, &body[0], l, &r, nullptr); } }
    return true;
}
static bool DcConnect(const wstring& appId) {
    if (g_dcPipe != INVALID_HANDLE_VALUE) return true;
    for (int i = 0; i < 10 && g_dcPipe == INVALID_HANDLE_VALUE; i++)
        g_dcPipe = CreateFileW((L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i)).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (g_dcPipe == INVALID_HANDLE_VALUE) return false;
    return DcFrame(0, "{\"v\":1,\"client_id\":\"" + JEsc(appId) + "\"}");
}
struct DcJob { wstring app, name, image; long long start; bool clear; };
static DWORD WINAPI DcWork(LPVOID p) {
    DcJob* j = (DcJob*)p;
    EnterCriticalSection(&g_dcCs);
    if (DcConnect(j->app)) {
        std::string act = j->clear ? "null" :
            "{\"details\":\"" + JEsc(j->name) + "\",\"state\":\"via Diesel Launcher\",\"timestamps\":{\"start\":" + std::to_string(j->start) + "}" +
            (j->image.empty() ? std::string() : ",\"assets\":{\"large_image\":\"" + JEsc(j->image) + "\",\"large_text\":\"" + JEsc(j->name) + "\"}") + "}";
        static int nonce = 0;
        DcFrame(1, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) + ",\"activity\":" + act + "},\"nonce\":\"" + std::to_string(++nonce) + "\"}");
    }
    LeaveCriticalSection(&g_dcCs);
    delete j;
    return 0;
}
static void DiscordSet(int gi) {   // gi < 0: clear
    if (!g_discordOn) return;
    wstring app = IniStr(L"Launcher", L"DiscordAppId");
    if (app.empty()) return;
    if (!g_dcInit) { InitializeCriticalSection(&g_dcCs); g_dcInit = true; }
    DcJob* j = new DcJob{app, L"", L"", (long long)time(nullptr), gi < 0};
    if (gi >= 0) {
        const Game& g = g_games[gi];
        j->name = g.name;
        if (g.steam) j->image = L"https://cdn.cloudflare.steamstatic.com/steam/apps/" + g.appid + L"/library_600x900.jpg";
    }
    HANDLE t = CreateThread(nullptr, 0, DcWork, j, 0, nullptr);
    if (t) CloseHandle(t); else delete j;
}
static void Rumble(int ms) {   // short controller buzz
    if (!g_xset || g_padIdx < 0) return;
    XVib v{26000, 30000}; g_xset((DWORD)g_padIdx, &v);
    SetTimer(g_hwnd, 9, ms, nullptr);
}
static void Launch(int gi) {
    Game& g = g_games[gi];
    if (g.steam && g.dl && !(g.dl == 3 && g.installed)) {   // downloading / paused / verifying: show Steam's downloads page
        Snd(SND_CLICK);
        ShellExecuteW(g_hwnd, L"open", L"steam://open/downloads", nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (g.steam && g.dl == 3 && g.installed) {   // update pending: Steam's downloads page, where it can be started right away
        Snd(SND_CLICK);
        ShellExecuteW(g_hwnd, L"open", L"steam://open/downloads", nullptr, nullptr, SW_SHOWNORMAL);
        Toast(L"Update pending - start it in Steam's downloads", 4000);
        return;
    }
    if (g.steam && !g.installed) {   // Steam's install dialog
        Snd(SND_CLICK);
        wstring url = L"steam://install/" + g.appid;
        ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    BOOL ok;
    HANDLE proc = nullptr;
    vector<LProfile> profs = LoadProfiles(g.child ? g.parentKey : g.key);
    const LProfile* pr = nullptr;
    if (g.child) {   // a profile shown as its own game always starts with that profile
        for (auto& x : profs) if (x.id == g.profId) pr = &x;
        if (!pr) { Toast(L"The launch profile behind this entry no longer exists.", 6000); return; }
        wstring own = CustStr(g.key, L"LaunchArgs");   // this entry's own extra options go after the profile's
        if (!own.empty()) { static LProfile prc; prc = *pr; prc.args += (prc.args.empty() ? L"" : L" ") + own; pr = &prc; }
    } else { int apn = ActiveProfile(g.key, (int)profs.size()); pr = apn ? &profs[apn - 1] : nullptr; }
    if (pr && !pr->exe.empty() && !Exists(pr->exe)) { Toast(L"Program of the profile not found: " + pr->exe, 8000); return; }
    if (!g.running) LaunchExtrasBefore(gi, pr);
    if (pr && !pr->exe.empty()) {   // a profile with its own program (mod loader, launcher...)
        wstring pd = !pr->dir.empty() ? pr->dir : pr->exe.substr(0, pr->exe.find_last_of(L"\\/"));
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS; sei.hwnd = g_hwnd; sei.lpVerb = L"open"; sei.lpFile = pr->exe.c_str();
        sei.lpParameters = pr->args.empty() ? nullptr : pr->args.c_str(); sei.lpDirectory = pd.c_str(); sei.nShow = SW_SHOWNORMAL;
        ok = ShellExecuteExW(&sei); proc = sei.hProcess;
    } else if (g.epic) {   // through the Epic Games launcher
        wstring url = L"com.epicgames.launcher://apps/" + g.epicNs + L"%3A" + g.epicId + L"%3A" + g.appid + L"?action=launch&silent=true";
        ok = (INT_PTR)ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
    } else if (g.steam) {
        wstring extra = pr ? pr->args : CustStr(g.key, L"LaunchArgs");
        if (!extra.empty() && Exists(g_steam + L"\\steam.exe")) {   // extra options: steam.exe -applaunch <id> <options>
            wstring par = L"-applaunch " + g.appid + L" " + extra;
            ok = (INT_PTR)ShellExecuteW(g_hwnd, L"open", (g_steam + L"\\steam.exe").c_str(), par.c_str(), g_steam.c_str(), SW_SHOWNORMAL) > 32;
        } else {
            wstring url = L"steam://rungameid/" + g.appid;
            ok = (INT_PTR)ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
        }
    } else {
        if (!Exists(g.exe)) {
            Toast((L"Exe not found:\n" + g.exe + L"\n\nCheck the entry in library.ini"), 8000);
            return;
        }
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = g_hwnd; sei.lpVerb = L"open"; sei.lpFile = g.exe.c_str();
        sei.lpParameters = (pr && !pr->args.empty()) ? pr->args.c_str() : (g.args.empty() ? nullptr : g.args.c_str());
        sei.lpDirectory = pr && !pr->dir.empty() ? pr->dir.c_str() : g.workDir.empty() ? g.dir.c_str() : g.workDir.c_str();   // run from the game's own folder
        sei.nShow = SW_SHOWNORMAL;
        ok = ShellExecuteExW(&sei);
        proc = sei.hProcess;
    }
    if (!ok) { Log(L"Start failed: " + g.name + L" (error " + std::to_wstring(GetLastError()) + L")"); Toast((L"Could not start " + g.name), 8000); return; }
    Log(L"Started: " + g.name + (pr ? L" [profile " + pr->name + L"]" : L"") + (g.steam ? L" (Steam " + g.appid + L")" : g.epic ? L" (Epic)" : L" (" + g.exe + L")"));
    Snd(SND_LAUNCH);
    if (g_padActive) Rumble(180);
    DiscordSet(gi);

    g.lastPlayed = (long long)time(nullptr);
    CustSet(g.key, L"LastPlayed", std::to_wstring(g.lastPlayed));
    if (InterlockedExchange(&g.running, 1) == 0 && Exists(g.dir)) {
        InterlockedIncrement(&g_sessions);
        Session* s = new Session{gi, Lower(g.dir) + L"\\", proc};
        HANDLE t = CreateThread(nullptr, 0, Tracker, s, 0, nullptr);
        if (t) CloseHandle(t); else { delete s; InterlockedDecrement(&g_sessions); InterlockedExchange(&g.running, 0); }
    } else if (proc) CloseHandle(proc);
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);

    if (g_onLaunch == 2) {   // "close": hide now, quit once the game has ended (so play time still gets saved)
        if (g_sessions > 0) { g_closeAfterSessions = true; ShowWindow(g_hwnd, SW_HIDE); }
        else PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    } else if (g_onLaunch == 1) ShowWindow(g_hwnd, SW_MINIMIZE);
    ShowSplash(gi);   // after minimizing, so nothing else gets pulled in front of it
}

static Hit* HitAt(int x, int y) {
    POINT p{x, y};
    for (int i = (int)g_hits.size() - 1; i >= 0; i--) if (PtInRect(&g_hits[i].r, p)) return &g_hits[i];
    return nullptr;
}

// ---------------------------------------------------------------- Steam Web API + artwork downloads (background)
static void ResetCover(Game& g);
static void ReleaseLogo();
static bool HttpGet(const wchar_t* host, const wstring& path, std::string& out, DWORD& status, const wchar_t* hdr = nullptr) {
    out.clear(); status = 0;
    bool ok = false;
    HINTERNET ses = WinHttpOpen(L"DieselLauncher/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 8000, 8000, 15000, 20000);
    HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (req && WinHttpSendRequest(req, hdr ? hdr : WINHTTP_NO_ADDITIONAL_HEADERS, hdr ? (DWORD)-1L : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
        DWORD len = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail) {
            size_t old = out.size(); out.resize(old + avail);
            DWORD rd = 0;
            if (!WinHttpReadData(req, &out[old], avail, &rd)) break;
            out.resize(old + rd);
            if (out.size() > 32u * 1024 * 1024) break;
        }
        ok = true;
    }
    if (!ok) { wchar_t eb[16]; swprintf(eb, 16, L"%lu", GetLastError()); Log(L"Web: no connection to " + wstring(host) + L" (error " + eb + L") " + RedactKey(path)); }
    else if (status >= 400) Log(L"Web: HTTP " + std::to_wstring(status) + L" from " + wstring(host) + RedactKey(path));
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}
static bool DownloadTo(const wchar_t* host, const wstring& path, const wstring& file) {
    std::string data; DWORD st;
    if (!HttpGet(host, path, data, st) || st != 200 || data.size() < 512) return false;
    CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
    HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD w; WriteFile(f, data.data(), (DWORD)data.size(), &w, nullptr);
    CloseHandle(f);
    return w == data.size();
}

// minimal JSON reading for GetOwnedGames: {"response":{"game_count":N,"games":[{"appid":..,"name":"..",...},...]}}
struct OwnedEntry { wstring appid, name; long long mins = 0, last = 0; };
static wstring JsonStr(const wstring& t, size_t& i) {   // i at opening quote
    wstring r; i++;
    while (i < t.size() && t[i] != L'"') {
        if (t[i] == L'\\' && i + 1 < t.size()) {
            wchar_t c = t[++i];
            if (c == L'n') r += L'\n'; else if (c == L't') r += L'\t'; else if (c == L'r') {}
            else if (c == L'u' && i + 4 < t.size()) { r += (wchar_t)wcstoul(t.substr(i + 1, 4).c_str(), nullptr, 16); i += 4; }
            else r += c;
        } else r += t[i];
        i++;
    }
    i++;
    return r;
}
static void JsonSkip(const wstring& t, size_t& i) {   // skip any value
    while (i < t.size() && iswspace(t[i])) i++;
    if (i >= t.size()) return;
    if (t[i] == L'"') { JsonStr(t, i); return; }
    if (t[i] == L'{' || t[i] == L'[') {
        int d = 0;
        while (i < t.size()) {
            if (t[i] == L'"') { JsonStr(t, i); continue; }
            if (t[i] == L'{' || t[i] == L'[') d++;
            else if (t[i] == L'}' || t[i] == L']') { d--; if (d == 0) { i++; return; } }
            i++;
        }
        return;
    }
    while (i < t.size() && t[i] != L',' && t[i] != L'}' && t[i] != L']') i++;
}
static bool ParseOwned(const wstring& t, vector<OwnedEntry>& out) {
    size_t i = t.find(L"\"games\"");
    if (i == wstring::npos) return false;
    i = t.find(L'[', i);
    if (i == wstring::npos) return false;
    i++;
    for (;;) {
        while (i < t.size() && (iswspace(t[i]) || t[i] == L',')) i++;
        if (i >= t.size() || t[i] != L'{') break;
        i++;
        OwnedEntry e;
        for (;;) {
            while (i < t.size() && (iswspace(t[i]) || t[i] == L',')) i++;
            if (i >= t.size() || t[i] == L'}') { i++; break; }
            if (t[i] != L'"') return false;
            wstring k = JsonStr(t, i);
            while (i < t.size() && (iswspace(t[i]) || t[i] == L':')) i++;
            if (k == L"name" && i < t.size() && t[i] == L'"') e.name = JsonStr(t, i);
            else if (k == L"appid" || k == L"playtime_forever" || k == L"rtime_last_played") {
                size_t st = i; JsonSkip(t, i);
                wstring num = t.substr(st, i - st);
                if (k == L"appid") e.appid = std::to_wstring(_wtoi64(num.c_str()));
                else if (k == L"playtime_forever") e.mins = _wtoi64(num.c_str());
                else e.last = _wtoi64(num.c_str());
            } else JsonSkip(t, i);
        }
        if (!e.appid.empty() && e.appid != L"0") out.push_back(e);
    }
    return true;
}

static volatile LONG g_fetching = 0;
static bool ManifestInstalled(const wstring& appid, wstring* dir, unsigned long long* size);
static DWORD WINAPI OwnedFetch(LPVOID) {
    wstring path = L"/IPlayerService/GetOwnedGames/v1/?key=" + g_apiKey + L"&steamid=" + g_steamId +
                   L"&include_appinfo=1&include_played_free_games=1&format=json";
    std::string raw; DWORD st = 0;
    bool ok = HttpGet(L"api.steampowered.com", path, raw, st);
    int err = !ok ? 1 : (st == 401 || st == 403) ? 2 : st != 200 ? 3 : 0;
    auto* list = new vector<OwnedEntry>();
    if (!err) {
        int n = MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0);
        wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), &w[0], n);
        if (!ParseOwned(w, *list)) err = 4;   // {"response":{}} = no game details visible
    }
    if (err) { delete list; PostMessageW(g_hwnd, WM_APP + 4, err, (LPARAM)st); InterlockedExchange(&g_fetching, 0); return 0; }
    // offline cache
    std::string out;
    for (auto& e : *list) {
        wstring line = e.appid + L"\t" + std::to_wstring(e.mins) + L"\t" + std::to_wstring(e.last) + L"\t" + e.name + L"\r\n";
        int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
        std::string u(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), &u[0], n, nullptr, nullptr);
        out += u;
    }
    HANDLE f = CreateFileW((g_dir + L"\\steam_owned.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, out.data(), (DWORD)out.size(), &w, nullptr); CloseHandle(f); }
    vector<wstring> needArt;
    for (auto& e : *list) {
        if (ManifestInstalled(e.appid, nullptr, nullptr)) continue;
        if (FindGrid(e.appid, L"p").empty() && FindArt(e.appid, L"library_600x900", L".jpg").empty() &&
            CachedArt(e.appid, L"cover").empty() && CachedArt(e.appid, L"header").empty()) needArt.push_back(e.appid);
    }
    PostMessageW(g_hwnd, WM_APP + 2, 0, (LPARAM)list);   // UI thread merges and frees the list
    // covers for games Steam has no local pictures of (newer games may use other file names, then we keep the placeholder)
    for (auto& id : needArt) {
        wstring base = L"/steam/apps/" + id + L"/";
        bool got = DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"library_600x900.jpg", g_dir + L"\\cache\\" + id + L"_cover.jpg");
        if (!got) DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"header.jpg", g_dir + L"\\cache\\" + id + L"_header.jpg");
        PostMessageW(g_hwnd, WM_APP + 3, (WPARAM)_wtoi(id.c_str()), 0);
    }
    InterlockedExchange(&g_fetching, 0);
    return 0;
}
static void StartOwnedFetch() {
    if (g_apiKey.empty() || g_steamId.empty() || g_steam.empty()) return;
    if (InterlockedExchange(&g_fetching, 1)) return;
    HANDLE t = CreateThread(nullptr, 0, OwnedFetch, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else InterlockedExchange(&g_fetching, 0);
}
static DWORD WINAPI HeroFetch(LPVOID p) {   // banner + logo for a game page of an uninstalled game
    wstring id = *(wstring*)p; delete (wstring*)p;
    wstring base = L"/steam/apps/" + id + L"/";
    DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"library_hero.jpg", g_dir + L"\\cache\\" + id + L"_hero.jpg");
    DownloadTo(L"cdn.cloudflare.steamstatic.com", base + L"logo.png", g_dir + L"\\cache\\" + id + L"_logo.png");
    PostMessageW(g_hwnd, WM_APP + 3, (WPARAM)_wtoi(id.c_str()), 1);
    return 0;
}

// ---- small JSON reader (for the achievement APIs)
struct JVal {
    int t = 0;   // 0 null, 1 bool, 2 number, 3 string, 4 array, 5 object
    double n = 0; bool b = false; wstring s; vector<JVal> a; vector<std::pair<wstring, JVal>> o;
    const JVal* get(const wchar_t* k) const { for (auto& p : o) if (p.first == k) return &p.second; return nullptr; }
    double num() const { return t == 2 ? n : t == 3 ? _wtof(s.c_str()) : t == 1 ? (b ? 1 : 0) : 0; }
    wstring str() const { return t == 3 ? s : L""; }
};
static bool JParse(const wstring& t, size_t& i, JVal& v, int depth = 0) {
    while (i < t.size() && iswspace(t[i])) i++;
    if (i >= t.size() || depth > 64) return false;
    wchar_t c = t[i];
    if (c == L'"') { v.t = 3; v.s = JsonStr(t, i); return true; }
    if (c == L'{' || c == L'[') {
        bool obj = c == L'{'; v.t = obj ? 5 : 4; i++;
        for (;;) {
            while (i < t.size() && (iswspace(t[i]) || t[i] == L',')) i++;
            if (i >= t.size()) return false;
            if (t[i] == (obj ? L'}' : L']')) { i++; return true; }
            wstring key;
            if (obj) {
                if (t[i] != L'"') return false;
                key = JsonStr(t, i);
                while (i < t.size() && (iswspace(t[i]) || t[i] == L':')) i++;
            }
            JVal child;
            if (!JParse(t, i, child, depth + 1)) return false;
            if (obj) v.o.push_back({key, std::move(child)}); else v.a.push_back(std::move(child));
        }
    }
    if (t.compare(i, 4, L"true") == 0) { v.t = 1; v.b = true; i += 4; return true; }
    if (t.compare(i, 5, L"false") == 0) { v.t = 1; i += 5; return true; }
    if (t.compare(i, 4, L"null") == 0) { v.t = 0; i += 4; return true; }
    size_t st = i;
    while (i < t.size() && (iswdigit(t[i]) || t[i] == L'-' || t[i] == L'+' || t[i] == L'.' || t[i] == L'e' || t[i] == L'E')) i++;
    if (i == st) return false;
    v.t = 2; v.n = _wtof(t.substr(st, i - st).c_str());
    return true;
}
static bool GetJson(const wstring& path, JVal& out, DWORD& status) {
    std::string raw;
    if (!HttpGet(L"api.steampowered.com", path, raw, status)) return false;
    int n = MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), nullptr, 0);
    wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, raw.data(), (int)raw.size(), &w[0], n);
    size_t i = 0;
    return JParse(w, i, out);
}
static bool DownloadUrl(const wstring& url, const wstring& file) {   // https://host/path
    size_t a = url.find(L"://");
    if (a == wstring::npos) return false;
    size_t b = url.find(L'/', a + 3);
    if (b == wstring::npos) return false;
    wstring host = url.substr(a + 3, b - a - 3);
    return DownloadTo(host.c_str(), url.substr(b), file);
}
struct AchIcons { wstring appid; int gen; vector<std::pair<int, Bitmap*>> icons; };
struct AchReq { wstring appid; int gen; };
static DWORD WINAPI AchFetch(LPVOID p) {
    AchReq rq = *(AchReq*)p; delete (AchReq*)p;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const wstring& id = rq.appid;
    auto* res = new AchSet(); res->gen = rq.gen; res->state = 2;
    DWORD st = 0; JVal schema;
    if (!GetJson(L"/ISteamUserStats/GetSchemaForGame/v2/?key=" + g_apiKey + L"&appid=" + id + L"&l=english", schema, st) || st != 200) {
        res->state = 3; res->err = st ? L"Steam could not load the achievement list (HTTP " + std::to_wstring(st) + L")." : L"No connection to Steam.";
        PostMessageW(g_hwnd, WM_APP + 6, 0, (LPARAM)res); CoUninitialize(); return 0;
    }
    const JVal* game = schema.get(L"game");
    const JVal* stats = game ? game->get(L"availableGameStats") : nullptr;
    const JVal* achs = stats ? stats->get(L"achievements") : nullptr;
    if (!achs || achs->a.empty()) { res->state = 4; PostMessageW(g_hwnd, WM_APP + 6, 0, (LPARAM)res); CoUninitialize(); return 0; }
    for (auto& a : achs->a) {
        Ach x;
        if (auto v = a.get(L"name")) x.api = v->str();
        if (auto v = a.get(L"displayName")) x.name = v->str();
        if (auto v = a.get(L"description")) x.desc = v->str();
        if (auto v = a.get(L"icon")) x.icon = v->str();
        if (auto v = a.get(L"icongray")) x.iconGray = v->str();
        if (auto v = a.get(L"hidden")) x.hidden = v->num() != 0;
        if (x.name.empty()) x.name = x.api;
        res->list.push_back(x);
    }
    std::unordered_map<wstring, int> byApi;
    for (int i = 0; i < (int)res->list.size(); i++) byApi[res->list[i].api] = i;
    JVal pl;
    if (GetJson(L"/ISteamUserStats/GetPlayerAchievements/v1/?key=" + g_apiKey + L"&steamid=" + g_steamId + L"&appid=" + id, pl, st)) {
        const JVal* ps = pl.get(L"playerstats");
        const JVal* list = ps ? ps->get(L"achievements") : nullptr;
        if (list) {
            for (auto& a : list->a) {
                const JVal* n = a.get(L"apiname");
                if (!n) continue;
                auto f = byApi.find(n->str());
                if (f == byApi.end()) continue;
                Ach& x = res->list[f->second];
                if (auto v = a.get(L"achieved")) x.done = v->num() != 0;
                if (auto v = a.get(L"unlocktime")) x.when = (long long)v->num();
                if (x.done) res->done++;
            }
        } else {
            const JVal* e = ps ? ps->get(L"error") : nullptr;
            res->state = 3;
            res->err = e && !e->str().empty() ? L"Steam: " + e->str() + L" (set 'Game details' to Public in your Steam privacy settings)."
                                              : L"Your unlocked achievements could not be read.";
        }
    }
    JVal gl;
    if (GetJson(L"/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v2/?gameid=" + id, gl, st)) {
        const JVal* ap = gl.get(L"achievementpercentages");
        const JVal* list = ap ? ap->get(L"achievements") : nullptr;
        if (list) for (auto& a : list->a) {
            const JVal* n = a.get(L"name"); const JVal* pc = a.get(L"percent");
            if (!n || !pc) continue;
            auto f = byApi.find(n->str());
            if (f != byApi.end()) res->list[f->second].pct = pc->num();
        }
    }
    vector<Ach> copy = res->list;   // the UI owns res after posting
    PostMessageW(g_hwnd, WM_APP + 6, 0, (LPARAM)res);
    // icons, in batches so they appear while loading
    wstring dir = g_dir + L"\\cache\\ach";
    CreateDirectoryW((g_dir + L"\\cache").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\" + id;
    CreateDirectoryW(dir.c_str(), nullptr);
    auto* batch = new AchIcons{id, rq.gen, {}};
    for (int i = 0; i < (int)copy.size(); i++) {
        const Ach& a = copy[i];
        wstring url = a.done || a.iconGray.empty() ? a.icon : a.iconGray;
        if (url.empty()) continue;
        wstring safe;
        for (wchar_t c : a.api) safe += iswalnum(c) ? c : L'_';
        wstring file = dir + L"\\" + safe + (a.done ? L"" : L"_g") + L".jpg";
        if (!Exists(file)) DownloadUrl(url, file);
        if (Bitmap* b = WicLoad(file, S(64), S(64), true)) batch->icons.push_back({i, b});
        if (batch->icons.size() >= 12) { PostMessageW(g_hwnd, WM_APP + 7, 0, (LPARAM)batch); batch = new AchIcons{id, rq.gen, {}}; }
    }
    PostMessageW(g_hwnd, WM_APP + 7, 0, (LPARAM)batch);
    CoUninitialize();
    return 0;
}
static void RequestAch(const wstring& appid, bool) {
    if (g_apiKey.empty() || g_steamId.empty()) return;
    AchSet& s = g_ach[appid];
    if (s.state == 1) return;
    s.state = 1; s.gen = ++g_achGen;
    HANDLE t = CreateThread(nullptr, 0, AchFetch, new AchReq{appid, s.gen}, 0, nullptr);
    if (t) CloseHandle(t);
}
static void AchArrived(AchSet* r) {
    for (auto& kv : g_ach) {
        if (kv.second.gen != r->gen) continue;
        for (auto& a : kv.second.list) delete a.bmp;
        kv.second = std::move(*r);
        kv.second.fetched = GetTickCount64();
        break;
    }
    delete r;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void AchIconsArrived(AchIcons* b) {
    auto it = g_ach.find(b->appid);
    for (auto& p : b->icons) {
        if (it != g_ach.end() && it->second.gen == b->gen && p.first < (int)it->second.list.size()) {
            delete it->second.list[p.first].bmp;
            it->second.list[p.first].bmp = p.second;
        } else delete p.second;
    }
    delete b;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// toast message in the title bar
static bool NoteWorthy(const wstring& t) {   // problems, updates, downloads, imports: kept in the bell list; everything else is just a short message
    wstring l = t; CharLowerBuffW(&l[0], (DWORD)l.size());
    for (auto k : {L"could not", L"couldn't", L"can't", L"cannot", L"failed", L"error", L"rejected", L"crash", L"problem", L"not found", L"missing",
                   L"update", L"download", L"installed", L"uninstalled", L"import", L"no longer", L"is full"})
        if (l.find(k) != wstring::npos) return true;
    return false;
}
static void Toast(const wstring& t, int ms) {
    Log(L"Message: " + t);
    g_toastUndo = g_toastUndo && GetTickCount64() - g_undo.t < 250;   // same action as the undo step: keep its button
    if (NoteWorthy(t)) { g_notes.push_back({time(nullptr), t}); if (g_notes.size() > 60) g_notes.erase(g_notes.begin()); g_notesUnseen++; }
    if (!g_toastsOn && !g_forceToast) { InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (g_notifSound && !g_forceToast) Snd(SND_CLICK);
    if (GetTickCount64() >= g_toastUntil) g_toastT = GetTickCount64();   // a new message slides in
    g_toast = t;
    for (auto& ch : g_toast) if (ch == L'\n') ch = L' '; g_toastUntil = GetTickCount64() + ms;
    SetTimer(g_hwnd, 3, ms + 50, nullptr);
    Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void MergeOwned(vector<OwnedEntry>* list) {
    wstring exclude = IniStr(L"Launcher", L"Exclude");
    int added = 0, skipped = 0;
    for (auto& e : *list) {
        if (Game* g = FindSteamGame(e.appid)) {
            g->playSec = std::max(g->playSec, e.mins * 60);
            g->lastPlayed = std::max(g->lastPlayed, e.last);
            continue;
        }
        if (e.name.empty() || IsTool(e.appid, e.name, exclude)) continue;
        if (g_games.size() >= g_games.capacity()) { skipped++; continue; }
        Game g; g.steam = true; g.installed = false; g.appid = e.appid; g.name = e.name;
        g.key = L"steam_" + e.appid; g.playSec = e.mins * 60; g.lastPlayed = e.last;
        FillSteamArt(g);
        ApplyCustom(g);
        EnterCriticalSection(&g_cs);
        g_games.push_back(g);   // capacity reserved: the loader thread's view stays valid
        LeaveCriticalSection(&g_cs);
        g_steamIdx[e.appid] = (int)g_games.size() - 1;
        added++;
    }
    g_ownedCount = (int)list->size();
    delete list;
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    if (skipped) Toast(L"Steam: " + std::to_wstring(skipped) + L" more games appear after a restart");
    else if (added) Toast(L"Steam: " + std::to_wstring(added) + L" games added from your account");
}
static void ArtArrived(int appidNum, int kind) {
    Game* g = FindSteamGame(std::to_wstring(appidNum));
    if (!g) return;
    Game tmp; tmp.appid = g->appid; FillSteamArt(tmp);
    bool custom[3] = {!CustStr(g->key, L"Cover").empty(), !CustStr(g->key, L"Hero").empty(), !CustStr(g->key, L"Logo").empty()};
    EnterCriticalSection(&g_cs);
    if (!custom[0]) { g->cover = tmp.cover; g->origCover = tmp.cover; }
    g->header = tmp.header;
    if (!custom[1]) { g->hero = tmp.hero; g->origHero = tmp.hero; }
    if (!custom[2]) { g->logo = tmp.logo; g->origLogo = tmp.logo; }
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(*g);
    else {
        int gi = (int)(g - &g_games[0]);
        if (g_heroFor == gi) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
        if (g_logoFor == gi) ReleaseLogo();
        ResetCover(*g);
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

// is a Steam app fully installed in any library? (also fills folder and size)
static bool ManifestInstalled(const wstring& appid, wstring* dir, unsigned long long* size) {
    for (auto& lib : g_steamLibs) {
        wstring apps = lib + L"\\steamapps\\";
        wstring f = apps + L"appmanifest_" + appid + L".acf";
        if (!Exists(f)) continue;
        int flags = 0; wstring inst; unsigned long long sz = 0;
        for (auto& kv : ParseVdf(ReadUtf8(f))) {
            if (kv.depth != 1) continue;
            if (!_wcsicmp(kv.k.c_str(), L"StateFlags")) flags = _wtoi(kv.v.c_str());
            else if (!_wcsicmp(kv.k.c_str(), L"installdir")) inst = kv.v;
            else if (!_wcsicmp(kv.k.c_str(), L"SizeOnDisk")) sz = _wcstoui64(kv.v.c_str(), nullptr, 10);
        }
        wstring d = apps + L"common\\" + inst;
        if (!(flags & 4) && !(sz > 0 && !inst.empty() && Exists(d))) continue;   // updating games may lack the "installed" flag
        if (dir) *dir = d;
        if (size) *size = sz;
        return true;
    }
    return false;
}
// notice games installed or uninstalled through Steam while the launcher is open
// ---- Steam install / download / update state, read from the app manifests (only re-parsed when they change)
struct MfInfo { int flags = 0; unsigned long long size = 0, toDl = 0, dl = 0, toSt = 0, st = 0; wstring dir; bool inst = false; };
static std::unordered_map<wstring, std::pair<ULONGLONG, MfInfo>> g_mf;   // manifest path -> (write stamp, parsed)
static void PollSteam() {
    if (g_steamLibs.empty() || !g_hwnd) return;
    std::unordered_map<wstring, const MfInfo*> byApp;
    std::unordered_set<wstring> seen;
    for (auto& lib : g_steamLibs) {
        wstring apps = lib + L"\\steamapps\\";
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((apps + L"appmanifest_*.acf").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            wstring n = fd.cFileName;   // appmanifest_<id>.acf
            if (n.size() <= 16) continue;
            wstring id = n.substr(12, n.size() - 16), path = apps + n;
            ULONGLONG stamp = (((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime) ^ ((ULONGLONG)fd.nFileSizeLow << 7);
            seen.insert(path);
            auto it = g_mf.find(path);
            if (it == g_mf.end() || it->second.first != stamp) {
                MfInfo m; wstring inst; bool ok = false;
                for (auto& kv : ParseVdf(ReadUtf8(path))) {
                    if (kv.depth != 1) continue;
                    const wchar_t* k = kv.k.c_str();
                    unsigned long long num = _wcstoui64(kv.v.c_str(), nullptr, 10);
                    if (!_wcsicmp(k, L"StateFlags")) { m.flags = (int)num; ok = true; }
                    else if (!_wcsicmp(k, L"installdir")) inst = kv.v;
                    else if (!_wcsicmp(k, L"SizeOnDisk")) m.size = num;
                    else if (!_wcsicmp(k, L"BytesToDownload")) m.toDl = num;
                    else if (!_wcsicmp(k, L"BytesDownloaded")) m.dl = num;
                    else if (!_wcsicmp(k, L"BytesToStage")) m.toSt = num;
                    else if (!_wcsicmp(k, L"BytesStaged")) m.st = num;
                }
                if (!ok && it != g_mf.end()) { byApp[id] = &it->second.second; continue; }   // caught mid-write: keep the old state
                m.dir = apps + L"common\\" + inst;
                m.inst = (m.flags & 4) || (m.size > 0 && !inst.empty() && Exists(m.dir));
                it = g_mf.insert_or_assign(path, std::make_pair(stamp, m)).first;
            }
            byApp[id] = &it->second.second;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (auto it = g_mf.begin(); it != g_mf.end();) { if (seen.count(it->first)) ++it; else it = g_mf.erase(it); }

    bool changed = false, refilter = false;
    for (auto& g : g_games) {
        if (!g.steam || g.removed) continue;
        auto f = byApp.find(g.appid);
        const MfInfo* m = f == byApp.end() ? nullptr : f->second;
        int dl = 0; float pct = -1; unsigned long long done = 0, tot = 0;
        bool inst = m && m->inst;
        if (m) {
            int fl = m->flags;
            if (fl & 16384) dl = 4;                                           // validating
            else if (fl & 512) dl = 2;                                        // paused
            else if (fl & (256 | 65536 | 131072 | 262144 | 524288)) dl = 1;   // running / preallocating / downloading / staging / committing
            else if (fl & (2 | 1024)) dl = 3;                                 // update required / queued
            tot = m->toDl + m->toSt; done = m->dl + m->st;
            if (tot > 0) pct = (float)((double)std::min(done, tot) / (double)tot);
        }
        if (g.running && !inst) inst = g.installed;   // never flip a running game
        int old = g.dl;
        if (dl != g.dl || done != g.dlDone || tot != g.dlTotal) { g.dl = dl; g.dlPct = pct; g.dlDone = done; g.dlTotal = tot; changed = true; }
        if (inst != g.installed) {
            g.installed = inst;
            if (inst) { EnterCriticalSection(&g_cs); g.dir = m->dir; LeaveCriticalSection(&g_cs); g.size = m->size; }
            else g.size = 0;
            ResetCover(g);
            refilter = true;
        } else if (inst && m && m->size && m->size != g.size) { g.size = m->size; changed = true; }
        if (old == 1 && dl == 0 && inst && g_notifDl) Toast(g.name + (g.playSec > 0 ? L" is up to date" : L" is ready to play"), 5000);
    }
    if (refilter) Refilter();
    if (changed || refilter) InvalidateRect(g_hwnd, nullptr, FALSE);
}
// notice games installed or uninstalled through Steam while the launcher was in the background
static void CheckInstalls() { PollSteam(); }

// ---------------------------------------------------------------- customisation UI
static void ResetCover(Game& g) {
    InterlockedExchange(&g.bmpGen, -1); InterlockedExchange(&g.queuedGen, -1);
    delete (Bitmap*)InterlockedExchangePointer((PVOID*)&g.thumb, nullptr);
    InterlockedExchange(&g.thumbQueued, 0);
}
static void ReleaseLogo() { delete g_logoImg; g_logoImg = nullptr; g_logoFor = -1; }   // GDI+ keeps image files locked

// Small modal text prompt (rename)
static HWND g_ibEdit; static wstring g_ibPrompt, g_ibResult; static int g_ibState;
static LRESULT CALLBACK InputProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_SETCURSOR && g_padActive && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }   // controller in use: no mouse pointer
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            if (LOWORD(wp) == IDOK) { wchar_t b[512]; GetWindowTextW(g_ibEdit, b, 512); g_ibResult = b; g_ibState = 1; }
            else g_ibState = 2;
            EnableWindow(g_hwnd, TRUE);
            DestroyWindow(h);
            return 0;
        }
        break;
    case WM_CLOSE: g_ibState = 2; EnableWindow(g_hwnd, TRUE); DestroyWindow(h); return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, CR(COL_TEXT)); SetBkColor((HDC)wp, CR(COL_FIELD));
        return (LRESULT)g_editBrush;
    case WM_ERASEBKGND: {
        RECT r; GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(CR(COL_SIDE)); FillRect((HDC)wp, &r, b); DeleteObject(b);
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, CR(COL_TEXT));
        HGDIOBJ o = SelectObject(dc, g_editFont);
        RECT r; GetClientRect(h, &r); r.left = S(16); r.top = S(14); r.right -= S(16); r.bottom = S(38);
        DrawTextW(dc, g_ibPrompt.c_str(), -1, &r, DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, o);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void DarkTitle(HWND h) {
    BOOL on = TRUE;
    if (FAILED(DwmSetWindowAttribute(h, 20, &on, sizeof(on)))) DwmSetWindowAttribute(h, 19, &on, sizeof(on));
    COLORREF border = CR(COL_TITLE);   // Windows 11 draws a 1px border; match the theme instead of white/grey
    DwmSetWindowAttribute(h, 34, &border, sizeof(border));
}
static bool InputBox(const wstring& title, const wstring& prompt, wstring& val) {
    static bool reg = false;
    HINSTANCE hi = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc{}; wc.lpfnWndProc = InputProc; wc.hInstance = hi;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = L"GLInputBox";
        RegisterClassW(&wc); reg = true;
    }
    int w = S(440), h = S(140);
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT rc{0, 0, w, h}; AdjustWindowRectEx(&rc, st, FALSE, WS_EX_DLGMODALFRAME);
    RECT pr; GetWindowRect(g_hwnd, &pr);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    g_ibPrompt = prompt; g_ibState = 0;
    HWND d = CreateWindowExW(WS_EX_DLGMODALFRAME, L"GLInputBox", title.c_str(), st,
                             pr.left + (pr.right - pr.left - ww) / 2, pr.top + (pr.bottom - pr.top - wh) / 2, ww, wh,
                             g_hwnd, nullptr, hi, nullptr);
    g_ibEdit = CreateWindowExW(0, L"EDIT", val.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                               S(16), S(44), w - S(32), S(28), d, (HMENU)100, hi, nullptr);
    HWND ok = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                              w - S(16) - S(196), h - S(46), S(94), S(30), d, (HMENU)IDOK, hi, nullptr);
    HWND ca = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                              w - S(16) - S(94), h - S(46), S(94), S(30), d, (HMENU)IDCANCEL, hi, nullptr);
    for (HWND c : {g_ibEdit, ok, ca}) SendMessageW(c, WM_SETFONT, (WPARAM)g_editFont, TRUE);
    DarkTitle(d);
    g_ibWnd = d;
    EnableWindow(g_hwnd, FALSE);
    ShowWindow(d, SW_SHOW);
    SetFocus(g_ibEdit);
    SendMessageW(g_ibEdit, EM_SETSEL, 0, -1);
    if (g_padActive) OskOpen(g_ibEdit);   // controller: type with the on-screen keyboard
    MSG m;
    while (g_ibState == 0 && GetMessageW(&m, nullptr, 0, 0)) {
        if (!IsDialogMessageW(d, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    OskClose();
    g_ibWnd = nullptr;
    SetForegroundWindow(g_hwnd);
    if (g_ibState == 1) { val = g_ibResult; return true; }
    return false;
}

static bool PickImage(const wchar_t* title, wstring& out) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW o{sizeof(o)};
    o.hwndOwner = g_hwnd;
    o.lpstrFilter = L"Images (PNG, JPG, BMP, GIF)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0All files\0*.*\0";
    o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrTitle = title;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return false;
    out = file;
    return true;
}

static void RemoveArtFiles(const wstring& base) {
    for (const wchar_t* e : {L".png", L".jpg", L".jpeg", L".bmp", L".gif"}) DeleteFileW((g_custDir + L"\\" + base + e).c_str());
}

// kind: 0 cover, 1 banner (hero), 2 logo
static const wchar_t* ART_NAMES[] = {L"cover", L"hero", L"logo"};
static const wchar_t* ART_KEYS[] = {L"Cover", L"Hero", L"Logo"};
// copy an image into custom\ and use it as cover (0), banner (1) or logo (2)
static bool ApplyArtFile(int gi, int kind, const wstring& src, HWND owner) {
    Game& g = g_games[gi];
    if (kind == 2) ReleaseLogo();
    if (kind == 1) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
    CreateDirectoryW(g_custDir.c_str(), nullptr);
    wstring ext = Lower(src.substr(src.find_last_of(L'.')));
    wstring base = g.key + L"_" + ART_NAMES[kind];
    wstring rel = L"custom\\" + base + ext, full = g_dir + L"\\" + rel;
    if (_wcsicmp(src.c_str(), full.c_str()) != 0) {
        RemoveArtFiles(base);
        if (!CopyFileW(src.c_str(), full.c_str(), FALSE)) { Toast((L"Could not copy the image to\n" + full), 8000); return false; }
    }
    CustSet(g.key, ART_KEYS[kind], rel);
    EnterCriticalSection(&g_cs);
    if (kind == 0) g.cover = full; else if (kind == 1) g.hero = full; else g.logo = full;
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(g);
    return true;
}
static void ResetArt(int gi, int kind) {
    Game& g = g_games[gi];
    if (kind == 2) ReleaseLogo();
    if (kind == 1) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
    CustSet(g.key, ART_KEYS[kind], L"");
    RemoveArtFiles(g.key + L"_" + ART_NAMES[kind]);
    EnterCriticalSection(&g_cs);
    if (kind == 0) g.cover = g.origCover; else if (kind == 1) g.hero = g.origHero; else g.logo = g.origLogo;
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(g);
}
static void SetArtFile(int gi, int kind, const wstring& src);
static void SetArt(int gi, int kind) {
    static const wchar_t* titles[] = {L"Choose a cover (portrait, ideal 600x900)", L"Choose a banner (wide, ideal 1920x620)", L"Choose a logo (transparent PNG works best)"};
    static const wchar_t* names[] = {L"cover", L"hero", L"logo"};
    static const wchar_t* keys[] = {L"Cover", L"Hero", L"Logo"};
    wstring src;
    if (!PickImage(titles[kind], src)) return;
    SetArtFile(gi, kind, src);
}
static void SetArtFile(int gi, int kind, const wstring& src) {
    static const wchar_t* names[] = {L"cover", L"hero", L"logo"};
    static const wchar_t* keys[] = {L"Cover", L"Hero", L"Logo"};
    Game& g = g_games[gi];
    Image* test = LoadImg(src);
    if (!test) { Toast(L"This image can't be read.\nUse PNG, JPG, BMP or GIF (WebP is not supported).", 8000); return; }
    delete test;
    if (kind == 2) ReleaseLogo();
    if (kind == 1) { delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1; }
    CreateDirectoryW(g_custDir.c_str(), nullptr);
    wstring ext = Lower(src.substr(src.find_last_of(L'.')));
    wstring base = g.key + L"_" + names[kind];
    wstring rel = L"custom\\" + base + ext, full = g_dir + L"\\" + rel;
    if (_wcsicmp(src.c_str(), full.c_str()) != 0) {
        RemoveArtFiles(base);
        if (!CopyFileW(src.c_str(), full.c_str(), FALSE)) { Toast((L"Could not copy the image to\n" + full), 8000); return; }
    }
    CustSet(g.key, keys[kind], rel);
    EnterCriticalSection(&g_cs);
    if (kind == 0) g.cover = full; else if (kind == 1) g.hero = full; else g.logo = full;
    LeaveCriticalSection(&g_cs);
    if (kind == 0) ResetCover(g);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void Rename(int gi) {
    Game& g = g_games[gi];
    wstring v = g.name;
    if (!InputBox(L"Rename", L"Name for \"" + g.origName + L"\" (leave empty to restore):", v)) return;
    while (!v.empty() && iswspace(v.back())) v.pop_back();
    while (!v.empty() && iswspace(v[0])) v.erase(0, 1);
    if (v.empty() || v == g.origName) { v = g.origName; CustSet(g.key, L"Name", L""); }
    else CustSet(g.key, L"Name", v);
    EnterCriticalSection(&g_cs); g.name = v; LeaveCriticalSection(&g_cs);
    ResetCover(g);   // placeholder covers show the name
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void ResetCustom(int gi) {
    Game& g = g_games[gi];
    if (!DarkConfirm((L"Remove the custom name, artwork and logo position of\n" + g.name + L"?"), L"Yes", L"ResetCustom")) return;
    ReleaseLogo();
    delete g_heroBmp; g_heroBmp = nullptr; g_heroFor = -1;
    for (const wchar_t* k : {L"Name", L"Cover", L"Hero", L"Logo", L"LogoX", L"LogoY", L"LogoW", L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");   // keeps favorites, collections, play time
    for (const wchar_t* n : {L"_cover", L"_hero", L"_logo"}) RemoveArtFiles(g.key + n);
    EnterCriticalSection(&g_cs);
    g.name = g.origName; g.cover = g.origCover; g.hero = g.origHero; g.logo = g.origLogo;
    LeaveCriticalSection(&g_cs);
    g.logoW = -1; g.logoAnchor = -1;
    ResetCover(g);
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void StartLogoEdit(int gi) {
    ShowGame(gi);
    g_logoEdit = true; g_ew = -1; g_logoDrag = 0;   // initialised from the current placement on next paint
    g_eAnchor = g_games[gi].logoAnchor;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void EndLogoEdit(int how) {   // 0 cancel, 1 save, 2 reset to default
    Game& g = g_games[g_sel];
    if (how == 1 && g_ew > 0) {
        g.logoX = g_ex; g.logoY = g_ey; g.logoW = g_ew;
        wchar_t b[32];
        swprintf(b, 32, L"%.4f", g_ex); CustSet(g.key, L"LogoX", b);
        swprintf(b, 32, L"%.4f", g_ey); CustSet(g.key, L"LogoY", b);
        swprintf(b, 32, L"%.4f", g_ew); CustSet(g.key, L"LogoW", b);
        g.logoAnchor = g_eAnchor;
        if (g_eAnchor >= 0 && g_heroBox.Width > 0) {   // remember the distance to the anchor point in unscaled pixels
            int col = g_eAnchor % 3, row = g_eAnchor / 3;
            double Wb = g_heroBox.Width, Hb = g_heroBox.Height, Lw = g_ew * Wb, Lh = g_logoRect.Height;
            g.logoAX = (g_ex * Wb + col * Lw / 2 - col * Wb / 2) / g_scale;
            g.logoAY = (g_ey * Hb + row * Lh / 2 - row * Hb / 2) / g_scale;
            g.logoAW = Lw / g_scale;
            CustSet(g.key, L"LogoAnchor", std::to_wstring(g_eAnchor));
            swprintf(b, 32, L"%.1f", g.logoAX); CustSet(g.key, L"LogoAX", b);
            swprintf(b, 32, L"%.1f", g.logoAY); CustSet(g.key, L"LogoAY", b);
            swprintf(b, 32, L"%.1f", g.logoAW); CustSet(g.key, L"LogoAW", b);
        } else for (const wchar_t* k : {L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");
    } else if (how == 2) {
        g.logoW = -1; g.logoAnchor = -1;
        for (const wchar_t* k : {L"LogoX", L"LogoY", L"LogoW", L"LogoAnchor", L"LogoAX", L"LogoAY", L"LogoAW"}) CustSet(g.key, k, L"");
    }
    g_logoEdit = false; g_logoDrag = 0;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
// pick an anchor: the logo jumps to that spot and keeps its distance to it when the window size changes
static void SetLogoAnchor(int k) {
    if (k < 0 || k == g_eAnchor) { g_eAnchor = -1; InvalidateRect(g_hwnd, nullptr, FALSE); return; }   // click again: free placement
    g_eAnchor = k;
    if (g_ew > 0 && g_heroBox.Width > 0) {
        double Wb = g_heroBox.Width, Hb = g_heroBox.Height, Lw = g_ew * Wb, Lh = g_logoRect.Height, mx = S(40), my = S(28);
        int col = k % 3, row = k / 3;
        double Lx = col == 0 ? mx : col == 1 ? (Wb - Lw) / 2 : Wb - Lw - mx;
        double Ly = row == 0 ? my + S(40) : row == 1 ? (Hb - Lh) / 2 : Hb - Lh - my;   // leave room for the back button at the top
        g_ex = std::max(0.0, Lx / Wb); g_ey = std::max(0.0, Ly / Hb);
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ClampLogo();
static void LogoNudge(int dx, int dy, double scale) {   // keyboard / controller fine-tuning
    if (g_ew <= 0 || g_heroBox.Width <= 0) return;
    if (scale != 1) {
        double cxF = g_ex + g_ew / 2, hOld = g_logoRect.Height / g_heroBox.Height, cyF = g_ey + hOld / 2;
        g_ew *= scale; g_ex = cxF - g_ew / 2; g_ey = cyF - hOld * scale / 2;
    }
    g_ex += dx / (double)g_heroBox.Width; g_ey += dy / (double)g_heroBox.Height;
    ClampLogo(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
// keep the logo inside the banner
static void ClampLogo() {
    if (!g_logoImg || g_heroBox.Width <= 0) return;
    double aspect = (double)g_logoImg->GetHeight() / g_logoImg->GetWidth();
    double minW = (double)S(40) / g_heroBox.Width;
    double maxW = std::min(1.0, (double)g_heroBox.Height / (aspect * g_heroBox.Width));
    g_ew = std::max(minW, std::min(maxW, g_ew));
    double hFrac = g_ew * g_heroBox.Width * aspect / g_heroBox.Height;
    g_ex = std::max(0.0, std::min(1.0 - g_ew, g_ex));
    g_ey = std::max(0.0, std::min(1.0 - hFrac, g_ey));
}

enum { M_PLAY = 1, M_RENAME, M_COVER, M_HERO, M_LOGO, M_LOGOPOS, M_RESET, M_BROWSE, M_STORE,
       M_FAV, M_HIDE, M_REMOVE, M_NEWCOL,
       M_ST_LIBRARY, M_ST_PROPS, M_ST_VERIFY, M_ST_BACKUP, M_ST_UNINSTALL,
       M_SIDECOVERS = 50, M_THEME_GRAPHITE, M_THEME_MIDNIGHT, M_THEME_STEAM, M_OPEN_INI, M_OPEN_CUSTOM, M_ADDGAME,
       M_UNINST, M_STEAMKEY, M_GETKEY, M_REFRESH,
       M_V_ALL = 100, M_V_FAV, M_V_HIDDEN, M_V_RENAMECOL, M_V_DELCOL, M_V_COLS, M_V_INST, M_V_NOTINST, M_V_PROBLEMS,
       M_S_NAME = 150, M_S_LAST, M_S_TIME,
       M_COL0 = 1000, M_VCOL0 = 2000 };

// ---- favorites / collections / hiding / removing
static void SetFav(int gi, bool on) {
    Game& g = g_games[gi];
    { bool was = g.fav; if (was != on) PushUndo(on ? L"Added to Favorites" : L"Removed from Favorites", [gi, was]() { SetFav(gi, was); }); }
    g.fav = on;
    CustSet(g.key, L"Favorite", on ? L"1" : L"");
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ToggleCol(int gi, const wstring& c) {
    Game& g = g_games[gi];
    auto it = std::find_if(g.cols.begin(), g.cols.end(), [&](const wstring& x) { return !_wcsicmp(x.c_str(), c.c_str()); });
    PushUndo((it != g.cols.end() ? L"Removed from " : L"Added to ") + c, [gi, c]() { ToggleCol(gi, c); });
    if (it != g.cols.end()) g.cols.erase(it); else g.cols.push_back(c);
    SaveCols(g);
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static bool CleanName(wstring& v) {
    while (!v.empty() && iswspace(v.back())) v.pop_back();
    while (!v.empty() && iswspace(v[0])) v.erase(0, 1);
    v.erase(std::remove(v.begin(), v.end(), L';'), v.end());   // ';' separates collections in custom.ini
    return !v.empty();
}
static void NewCol(int gi) {
    wstring v;
    if (!InputBox(L"New collection", L"Collection name:", v) || !CleanName(v)) return;
    Game& g = g_games[gi];
    if (!HasCol(g, v)) { g.cols.push_back(v); SaveCols(g); }
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void SetHidden(int gi, bool on) {
    Game& g = g_games[gi];
    { bool was = g.hidden; if (was != on) PushUndo(on ? L"Game hidden" : L"Game shown again", [gi, was]() { SetHidden(gi, was); }); }
    g.hidden = on;
    CustSet(g.key, L"Hidden", on ? L"1" : L"");
    if (on && g_detail && g_sel == gi && g_viewMode != V_HIDDEN) { g_detail = false; g_logoEdit = false; }
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ShowLibrary();
static void RemoveGame(int gi) {
    Game& g = g_games[gi];
    if (g.child) {   // only the separate entry goes; the profile stays on the game
        if (!DarkConfirm(L"Remove \"" + g.name + L"\" from the library?\n\nThe launch profile stays on the game and can be shown again in Customize > Launch profiles.", L"Remove")) return;
        auto v = LoadProfiles(g.parentKey);
        for (auto& x : v) if (x.id == g.profId) x.split = false;
        SaveProfiles(g.parentKey, v);
        BuildProfileGames();
        if (g_sel == gi) { g_sel = -1; ShowLibrary(); }
        Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (g.steam || g.sec.empty()) return;
    if (!DarkConfirm((L"Remove " + g.name + L" from the library?\n\nThe game files are not touched."), L"Yes", L"RemoveGame")) return;
    WritePrivateProfileStringW(g.sec.c_str(), nullptr, nullptr, g_ini.c_str());
    CustDropSection(g.key);
    if (g_logoFor == gi) ReleaseLogo();
    for (const wchar_t* n : {L"_cover", L"_hero", L"_logo"}) RemoveArtFiles(g.key + n);
    g.removed = true;
    if (g_sel == gi) { g_sel = -1; ShowLibrary(); }
    Refilter();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void BrowseFiles(int gi) {
    wstring d = g_games[gi].dir;
    if (Exists(d)) ShellExecuteW(g_hwnd, L"explore", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
static void Launch(int gi);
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

// ---------------------------------------------------------------- Vortex (Nexus Mods) import
// Vortex keeps one folder per managed game and profile (%APPDATA%\Vortex\<game>\profiles\<id>). The names and game folders
// live in its database (state.v2, LevelDB); we read them from the raw files, or ask Vortex itself ("--get") as a fallback.
struct VxProfile { wstring game, id, name; };
struct VxScan { wstring exe; vector<VxProfile> profs; std::map<wstring, wstring> paths; wstring err; };
static wstring VortexExe() {
    for (HKEY hive : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER})
        for (const wchar_t* root : {L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"}) {
            HKEY r; if (RegOpenKeyExW(hive, root, 0, KEY_READ, &r) != ERROR_SUCCESS) continue;
            wchar_t sub[256]; wstring found;
            for (DWORD i = 0; found.empty() && RegEnumKeyW(r, i, sub, 256) == ERROR_SUCCESS; i++) {
                HKEY k; if (RegOpenKeyExW(r, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
                wchar_t b[1024]; DWORD sz = sizeof(b), t = 0;
                if (RegQueryValueExW(k, L"DisplayName", nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS && !_wcsnicmp(b, L"Vortex", 6)) {
                    sz = sizeof(b);
                    if (RegQueryValueExW(k, L"InstallLocation", nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS) { wstring d = b; while (!d.empty() && (d.back() == L'\\' || d.back() == L'"')) d.pop_back(); if (!d.empty() && d[0] == L'"') d.erase(0, 1); if (Exists(d + L"\\Vortex.exe")) found = d + L"\\Vortex.exe"; }
                }
                RegCloseKey(k);
            }
            RegCloseKey(r);
            if (!found.empty()) return found;
        }
    wchar_t pf[MAX_PATH]; ExpandEnvironmentStringsW(L"%ProgramFiles%\\Black Tree Gaming Ltd\\Vortex\\Vortex.exe", pf, MAX_PATH);
    return Exists(pf) ? wstring(pf) : wstring();
}
static wstring VortexData() { wchar_t b[MAX_PATH]; ExpandEnvironmentStringsW(L"%APPDATA%\\Vortex", b, MAX_PATH); return b; }
static std::string ReadShared(const wstring& f, size_t cap) {   // read even while Vortex has the file open
    HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
    std::string d((size_t)std::min<LONGLONG>(sz.QuadPart, (LONGLONG)cap), '\0'); DWORD rd = 0;
    if (!d.empty()) ReadFile(h, &d[0], (DWORD)d.size(), &rd, nullptr);
    CloseHandle(h); d.resize(rd); return d;
}
static std::string VxJsonStr(const std::string& d, size_t p) {   // a "..." JSON string starting at or shortly after p
    size_t q = d.find('"', p); if (q == std::string::npos || q - p > 12) return {};
    std::string o;
    for (size_t i = q + 1; i < d.size() && i < q + 600; i++) {
        char c = d[i];
        if (c == '"') return o;
        if (c == '\\' && i + 1 < d.size()) { char n = d[++i]; o += n == 'n' ? '\n' : n == 't' ? '\t' : n; continue; }
        if ((unsigned char)c < 32) return {};
        o += c;
    }
    return {};
}
static wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); return w;
}
static DWORD WINAPI VortexScanThread(LPVOID) {
    VxScan* r = new VxScan; r->exe = VortexExe();
    wstring data = VortexData();
    // 1) profiles: the folders
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((data + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            wstring gname = fd.cFileName;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || gname == L"." || gname == L"..") continue;
            WIN32_FIND_DATAW pd; HANDLE h2 = FindFirstFileW((data + L"\\" + gname + L"\\profiles\\*").c_str(), &pd);
            if (h2 == INVALID_HANDLE_VALUE) continue;
            do { wstring id = pd.cFileName; if ((pd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && id != L"." && id != L"..") r->profs.push_back({Lower(gname), id, L""}); } while (FindNextFileW(h2, &pd));
            FindClose(h2);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (r->profs.empty()) { r->err = r->exe.empty() && !Exists(data) ? L"Vortex was not found on this PC." : L"No Vortex profiles were found."; PostMessageW(g_hwnd, WM_APP + 16, 0, (LPARAM)r); return 0; }
    // 2) names and game folders from the database files (newest value wins)
    auto scanDb = [&](const std::string& d) {
        for (auto& pr : r->profs) {
            std::string key = "profiles###" + Utf8(pr.id) + "###name";
            for (size_t p = d.find(key); p != std::string::npos; p = d.find(key, p + 1)) { std::string v = VxJsonStr(d, p + key.size()); if (!v.empty()) pr.name = FromUtf8(v); }
        }
        std::string dk = "gameMode###discovered###";
        for (size_t p = d.find(dk); p != std::string::npos; p = d.find(dk, p + 1)) {
            size_t a = p + dk.size(), b = d.find("###", a);
            if (b == std::string::npos || b - a > 60) continue;
            if (d.compare(b, 7, "###path") != 0) continue;
            std::string v = VxJsonStr(d, b + 7);
            if (!v.empty()) r->paths[Lower(FromUtf8(d.substr(a, b - a)))] = FromUtf8(v);
        }
    };
    {
        vector<std::pair<FILETIME, wstring>> files;
        HANDLE h3 = FindFirstFileW((data + L"\\state.v2\\*").c_str(), &fd);
        if (h3 != INVALID_HANDLE_VALUE) {
            do { wstring n = Lower(fd.cFileName); if (n.size() > 4 && (n.substr(n.size() - 4) == L".ldb" || n.substr(n.size() - 4) == L".log")) files.push_back({fd.ftLastWriteTime, fd.cFileName}); } while (FindNextFileW(h3, &fd));
            FindClose(h3);
        }
        std::sort(files.begin(), files.end(), [](const std::pair<FILETIME, wstring>& a, const std::pair<FILETIME, wstring>& b) { return CompareFileTime(&a.first, &b.first) < 0; });   // oldest first
        for (auto& f : files) scanDb(ReadShared(data + L"\\state.v2\\" + f.second, 64u << 20));
    }
    // 3) still nameless and Vortex is closed: ask it (prints the value as JSON)
    bool missing = false; for (auto& pr : r->profs) if (pr.name.empty()) missing = true;
    if (missing && !r->exe.empty() && !FindWindowW(nullptr, L"Vortex")) {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE}; HANDLE rd = nullptr, wr = nullptr;
        if (CreatePipe(&rd, &wr, &sa, 0)) {
            SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
            STARTUPINFOW si{sizeof(si)}; si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.hStdOutput = wr; si.hStdError = wr; si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi{};
            wstring cmd = L"\"" + r->exe + L"\" --get persistent.profiles";
            if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                CloseHandle(wr); wr = nullptr;
                std::string out; char buf[4096]; DWORD n = 0; ULONGLONG t0 = GetTickCount64();
                for (;;) {
                    DWORD avail = 0;
                    if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr)) break;
                    if (avail) { if (!ReadFile(rd, buf, std::min<DWORD>(avail, sizeof(buf)), &n, nullptr) || !n) break; out.append(buf, n); if (out.size() > (8u << 20)) break; continue; }
                    if (WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0) { while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail && ReadFile(rd, buf, std::min<DWORD>(avail, sizeof(buf)), &n, nullptr) && n) out.append(buf, n); break; }
                    if (GetTickCount64() - t0 > 25000) { TerminateProcess(pi.hProcess, 1); break; }
                }
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
                for (auto& pr : r->profs) if (pr.name.empty()) {   // "<id>": { ... "name": "..." }
                    size_t p = out.find("\"" + Utf8(pr.id) + "\""); if (p == std::string::npos) continue;
                    size_t nm = out.find("\"name\"", p); size_t nx = out.find("\"gameId\"", p);
                    if (nm != std::string::npos && nm - p < 2000) { size_t c = out.find(':', nm); std::string v = c != std::string::npos ? VxJsonStr(out, c + 1) : ""; if (!v.empty()) pr.name = FromUtf8(v); }
                    (void)nx;
                }
            }
            if (wr) CloseHandle(wr);
            CloseHandle(rd);
        }
    }
    int k = 0; for (auto& pr : r->profs) { k++; if (pr.name.empty()) pr.name = L"Profile " + pr.id.substr(0, 6); }
    PostMessageW(g_hwnd, WM_APP + 16, 0, (LPARAM)r);
    return 0;
}
static bool g_vxBusy = false;
static void VortexImport() {
    if (g_vxBusy) return;
    g_vxBusy = true;
    Toast(L"Reading Vortex profiles...", 3000);
    HANDLE t = CreateThread(nullptr, 0, VortexScanThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else g_vxBusy = false;
}
static const wchar_t* VX_STEAM[][2] = {
    {L"skyrimse", L"489830"}, {L"skyrim", L"72850"}, {L"skyrimvr", L"611670"}, {L"fallout4", L"377160"}, {L"fallout4vr", L"611660"},
    {L"falloutnv", L"22380"}, {L"fallout3", L"22370"}, {L"fallout3", L"22300"}, {L"oblivion", L"22330"}, {L"morrowind", L"22320"},
    {L"starfield", L"1716740"}, {L"enderal", L"933480"}, {L"enderalspecialedition", L"976620"}, {L"stardewvalley", L"413150"},
    {L"witcher3", L"292030"}, {L"cyberpunk2077", L"1091500"}, {L"baldursgate3", L"1086940"}, {L"mountandblade2bannerlord", L"261550"},
    {L"kingdomcomedeliverance", L"379430"}, {L"kingdomcomedeliverance2", L"1771300"}, {L"valheim", L"892970"}, {L"darksouls3", L"374320"},
    {L"eldenring", L"1245620"}, {L"monsterhunterworld", L"582010"}, {L"nomanssky", L"275850"}, {L"subnautica", L"264710"},
    {L"dragonage", L"47810"}, {L"dragonage2", L"1238040"}, {L"dragonageinquisition", L"1222690"}, {L"masseffectlegendaryedition", L"1328670"},
    {L"hogwartslegacy", L"990080"}, {L"sekiro", L"814380"}, {L"oblivionremastered", L"2623190"}, {L"x4foundations", L"392160"}};
static int VxMatch(const wstring& gameId, const wstring& path) {
    wstring lp = Lower(path); while (!lp.empty() && (lp.back() == L'\\' || lp.back() == L'/')) lp.pop_back();
    for (int i = 0; i < (int)g_games.size(); i++) {   // the folder Vortex manages
        const Game& g = g_games[i]; if (g.removed || g.child || lp.empty()) continue;
        wstring d = Lower(g.dir); while (!d.empty() && d.back() == L'\\') d.pop_back();
        if (!d.empty() && (d == lp || d.rfind(lp + L"\\", 0) == 0)) return i;
    }
    for (auto& e : VX_STEAM) if (gameId == e[0]) if (Game* g = FindSteamGame(e[1])) if (!g->removed) return (int)(g - &g_games[0]);
    for (int i = 0; i < (int)g_games.size(); i++) { const Game& g = g_games[i]; if (!g.removed && !g.child && (Squash(g.name) == gameId || Squash(g.origName) == gameId)) return i; }
    return -1;
}
static void VortexArrived(VxScan* r) {
    g_vxBusy = false;
    std::unique_ptr<VxScan> keep(r);
    if (!r->err.empty()) { Toast(r->err, 6000); return; }
    std::map<int, vector<VxProfile>> per; vector<wstring> unmatched;
    for (auto& pr : r->profs) {
        auto it = r->paths.find(pr.game);
        int gi = VxMatch(pr.game, it != r->paths.end() ? it->second : L"");
        if (gi >= 0) per[gi].push_back(pr); else if (std::find(unmatched.begin(), unmatched.end(), pr.game) == unmatched.end()) unmatched.push_back(pr.game);
    }
    Log(L"Vortex: " + std::to_wstring(r->profs.size()) + L" profiles, " + std::to_wstring(per.size()) + L" games matched" + (unmatched.empty() ? L"" : L", not in the library: " + [&]() { wstring s; for (auto& u : unmatched) s += (s.empty() ? L"" : L", ") + u; return s; }()));
    if (per.empty()) { Toast(L"Vortex manages " + std::to_wstring(unmatched.size()) + L" game(s), but none of them is in your library yet.", 7000); return; }
    HMENU m = CreatePopupMenu();
    wstring head = L"Vortex: " + std::to_wstring(r->profs.size()) + L" profiles for " + std::to_wstring(per.size()) + L" of your games";
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, head.c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 1, L"Add them as launch profiles");
    AppendMenuW(m, MF_STRING, 2, L"Add them as launch profiles, each also as its own game");
    POINT pt; GetCursorPos(&pt);
    int cmd = DarkMenu(m, pt.x, pt.y, false); DestroyMenu(m);
    if (cmd != 1 && cmd != 2) return;
    static const wchar_t* LOADERS[] = {L"skse64_loader.exe", L"skse_loader.exe", L"sksevr_loader.exe", L"f4se_loader.exe", L"f4sevr_loader.exe", L"sfse_loader.exe", L"nvse_loader.exe", L"fose_loader.exe", L"obse_loader.exe"};
    int added = 0, games = 0;
    for (auto& e : per) {
        Game& g = g_games[e.first];
        auto v = LoadProfiles(g.key); size_t before = v.size();
        auto has = [&](const wstring& n) { for (auto& x : v) if (!_wcsicmp(x.name.c_str(), n.c_str())) return true; return false; };
        for (auto l : LOADERS) {   // script extender: the usual way to start a modded Bethesda game
            wstring f = g.dir + L"\\" + l;
            if (Exists(f) && v.size() < 8) {
                wstring nm = L"Modded (" + wstring(l).substr(0, wstring(l).find(L"_loader")) + L")"; CharUpperBuffW(&nm[8], (DWORD)(nm.size() - 9));
                if (!has(nm)) { LProfile p; p.name = nm; p.exe = f; p.dir = g.dir; p.id = NewProfileId(v); p.split = cmd == 2; v.push_back(p); }
                break;
            }
        }
        for (auto& vp : e.second) {
            wstring nm = L"Vortex: " + vp.name;
            if (has(nm) || v.size() >= 8 || r->exe.empty()) continue;
            LProfile p; p.name = nm; p.exe = r->exe; p.args = L"--game " + vp.game + L" --profile " + vp.id; p.id = NewProfileId(v); p.split = cmd == 2;
            v.push_back(p);
        }
        if (v.size() > before) { SaveProfiles(g.key, v); added += (int)(v.size() - before); games++; }
        if (!r->exe.empty()) {   // Vortex as a tool on the game page
            auto tl = LoadTools(g.key); bool there = false;
            for (auto& t : tl) if (!_wcsicmp(t.target.c_str(), r->exe.c_str())) there = true;
            if (!there && tl.size() < 12) { tl.push_back({L"Vortex", r->exe}); SaveTools(g.key, tl); }
        }
    }
    BuildProfileGames();
    Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE);
    Toast(added ? L"Vortex: " + std::to_wstring(added) + L" launch profiles added to " + std::to_wstring(games) + L" games" : wstring(L"Vortex: everything was already imported"), 6000);
}
static DWORD HsvToRgb(double h, double s, double v);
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

// ---------------------------------------------------------------- settings window
static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool AutostartOn() {
    wchar_t b[MAX_PATH * 2]; DWORD sz = sizeof(b);
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, L"DieselLauncher", RRF_RT_REG_SZ, nullptr, b, &sz) == ERROR_SUCCESS;
}
static void SetAutostart(bool on) {
    if (on) {
        wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
        wstring v = L"\"" + wstring(p) + L"\"";
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"DieselLauncher", REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"DieselLauncher");
}


static void ToTray();
static const wchar_t* HK_NAMES[5] = {L"Off", L"Ctrl+Alt+D", L"Ctrl+Shift+Space", L"Ctrl+Alt+Home", L"Win+Shift+D"};
static const UINT HK_MOD[5] = {0, MOD_CONTROL | MOD_ALT, MOD_CONTROL | MOD_SHIFT, MOD_CONTROL | MOD_ALT, MOD_WIN | MOD_SHIFT};
static const UINT HK_VK[5] = {0, 'D', VK_SPACE, VK_HOME, 'D'};
static int g_hotkey = 1; static bool g_hotkeyBp = false;
static void RegisterLauncherHotkey(bool tell) {
    UnregisterHotKey(g_hwnd, 1);
    if (g_hotkey <= 0 || g_hotkey > 4) return;
    if (!RegisterHotKey(g_hwnd, 1, HK_MOD[g_hotkey] | 0x4000 /* MOD_NOREPEAT */, HK_VK[g_hotkey])) {
        Log(wstring(L"Shortcut ") + HK_NAMES[g_hotkey] + L" could not be registered (used by another program)");
        if (tell) Toast(wstring(HK_NAMES[g_hotkey]) + L" is already used by another program - pick another shortcut", 6000);
    }
}
static const int ST_B_CLOSE_ID = 707;   // = ST_B_CLOSE (checked below)
struct StState {
    HWND wnd = nullptr;
    int page = 0, hov = 0, down = 0, drag = 0;
    vector<Hit> hits;
    vector<std::pair<int, RECT>> tracks;   // slider id -> track rect
    int scroll = 0, maxScroll = 0, clipT = 0, clipB = 0, clipL = 0;   // long pages scroll
};
static StState g_st;
static ULONGLONG g_stAnimT = 0;   // page change: the content slides in
static float StAnimP() { double ak = AnimKf(AN_PANELS); if (ak <= 0) return 1.f; double d = (double)(GetTickCount64() - g_stAnimT) / (200.0 * ak); if (d >= 1) return 1.f; float t = (float)d; return 1 - (1 - t) * (1 - t) * (1 - t); }
static void StAnimStart() { g_stAnimT = GetTickCount64(); if (g_st.wnd) SetTimer(g_st.wnd, 7, 15, nullptr); }
static bool StHitVisible(const Hit& x) {   // page content scrolled out of view can't be clicked
    if (x.idx == ST_B_CLOSE_ID || (x.idx >= 1000 && x.idx < 1100) || x.r.left < g_st.clipL || g_st.clipB <= g_st.clipT) return true;
    return x.r.bottom > g_st.clipT && x.r.top < g_st.clipB;
}
static void StInvalidate() { if (g_st.wnd) InvalidateRect(g_st.wnd, nullptr, FALSE); }
static void SetPerRow(int v);
static const DWORD ACCENTS[] = {0x5aa9e6, 0x2ec4b6, 0x5fbf77, 0xa3d65c, 0xf5c518, 0xf5a524, 0xff5a3c, 0xff7aa2, 0xbd93f9, 0x9d8cff};
static const int WIN_PRESETS[4][2] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}};
static void SetWindowSize(int w, int h);
static bool AskOn() { for (auto k : {L"NoAsk_CloseGame", L"NoAsk_ResetCustom", L"NoAsk_RemoveGame", L"NoAsk_DeleteCollection"}) if (IniInt(L"Launcher", k, 0)) return false; return true; }
static int g_startView = 1;   // 0 last used, 1 all games, 2 collections, 3 favorites, 4 installed
enum { ST_NAV = 1, ST_THEME = 100, ST_ACC_DEF = 200, ST_ACC0 = 201, ST_ACC_CUSTOM = 211,
       ST_BG0 = 300, ST_BG_PICK = 303,
       ST_SL_DIM = 400, ST_SL_BLUR, ST_SL_UI, ST_SL_ROW, ST_SL_GAP, ST_SL_VOL, ST_SL_SIDEW, ST_SL_HUE, ST_SL_SAT, ST_SL_VAL, ST_SL_TEXT, ST_SL_TB, ST_SL_SCROLL,
       ST_T_SIDECOV = 500, ST_T_HIDESIDE, ST_T_UNINST, ST_T_LIFT, ST_T_BOX, ST_T_RESTORE, ST_T_MAX, ST_T_AUTO, ST_T_STEAM,
       ST_T_SND, ST_T_SNDHOVER, ST_T_SNDCLICK, ST_T_SNDLAUNCH, ST_T_SPLASH, ST_T_PADHINTS, ST_T_COMPACT, ST_T_SHELVES, ST_T_BADGES, ST_T_COUNT, ST_T_NAVBTN, ST_T_TRAYMIN, ST_T_TRAYCLOSE, ST_T_ASK, ST_T_TOASTS, ST_T_BELL, ST_T_NOTIFDL, ST_T_NOTIFSND, ST_T_DISCORD, ST_T_STATUSB, ST_T_PGCHIPS, ST_T_PGACH, ST_T_PGLEN, ST_T_PGTOOLS, ST_T_PGLOC, ST_T_BPSTART, ST_T_HKBP, ST_T_SIZE, ST_T_SIZECOV, ST_T_ANIM,
       ST_SORT0 = 600, ST_LAUNCH0 = 610, ST_PACK0 = 620, ST_START0 = 630, ST_WIN0 = 640, ST_FONT0 = 650, ST_CE0 = 660, ST_TILE0 = 670, ST_PAGE0 = 680,
       ST_B_KEY = 700, ST_B_GETKEY, ST_B_REFRESH, ST_B_DELKEY, ST_B_INI, ST_B_CUSTOM, ST_B_FOLDER, ST_B_CLOSE, ST_B_TEST, ST_B_UIAPPLY, ST_B_CRESET, ST_B_DCID, ST_B_TITLE, ST_B_EXPORT, ST_B_IMPORT, ST_B_LOG,
       ST_B_THSAVE, ST_B_THIMP, ST_B_THDIR, ST_B_KEYRST, ST_B_GOGIMP, ST_T_EPIC, ST_B_SNDDIR, ST_B_SGKEY, ST_B_SGDEL, ST_T_AUTOART, ST_B_EAIMP, ST_B_UBIIMP, ST_B_PLUGDIR, ST_B_PLUGLOAD, ST_B_VORTEX, ST_B_PTIMP, ST_T_PTAUTO,
       ST_HK0 = 1280, ST_BPN0 = 1290,
       ST_RND0 = 1200, ST_ASP0 = 1210, ST_PLC0 = 1220, ST_SRH0 = 1230, ST_ANI0 = 1240, ST_DATE0 = 1250, ST_PFMT0 = 1260, ST_CLK0 = 1270, ST_GAL0 = 1300, ST_GAL_UNDO = 1399,
       ST_THF0 = 1400, ST_THDEL0 = 1500, ST_ANB0 = 1800, ST_SNDF0 = 1600, ST_SNDR0 = 1610, ST_SNDP0 = 1620, ST_KEY0 = 1700, ST_PLUG0 = 1900 };
static const wchar_t* ST_PAGES[] = {L"Theme & colors", L"Background", L"Library", L"General", L"Sounds", L"Games & stores", L"Layout", L"Colors", L"Notifications", L"Look", L"Game page", L"About", L"Gallery", L"Controls", L"Big Picture", L"Plugins"};
static const int ST_PAGE_COUNT = 16;   // pages 6 and 7 are no longer shown (their parts moved)
static const int NAV_N = 14;
static const int NAV_ORD[NAV_N] = {3, 2, 10, 12, 0, 9, 1, 4, 14, 13, 5, 15, 8, 11};   // order for LB / RB and search
static const int THEME_SUB[5] = {12, 0, 9, 1, 4};                                // the pages inside "Appearance"
static const wchar_t* THEME_SUB_NAMES[5] = {L"Gallery", L"Theme & colors", L"Look", L"Background", L"Sounds"};
struct StNav { const wchar_t* name; int first; };
static const int ST_NAV_N = 10;
static const StNav ST_NAVS[ST_NAV_N] = {{L"General", 3}, {L"Library", 2}, {L"Game page", 10}, {L"Appearance", 12}, {L"Big Picture", 14}, {L"Controls", 13}, {L"Games & stores", 5}, {L"Plugins", 15}, {L"Notifications", 8}, {L"About", 11}};
static bool IsThemePage(int p) { for (int k : THEME_SUB) if (k == p) return true; return false; }
static int g_stThemeSub = 12;   // last visited page inside Themes
static int g_uiPending = 100;   // UI size chosen in settings, applied with the Apply button

static void StHit(RectF r, int id) { g_st.hits.push_back({{(int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height)}, H_NONE, id, 0}); }
// settings search: the field above the page list, matches highlighted on the page
static HWND g_stSearch = nullptr; static wstring g_stFind;
static bool StFound(const wchar_t* t) { return !g_stFind.empty() && t && Lower(t).find(g_stFind) != wstring::npos; }
static const wchar_t* ST_WORDS[16] = {
    L"theme colors colours accent dark background sidebar text hue saturation brightness reset edit",
    L"background wallpaper image picture dim blur",
    L"library view covers names list games per row cover spacing sort order open at start tab hover lift name box badges status icons size sidebar width rows compact tabs title bar count back forward click cover",
    L"general behavior after starting minimize close window size restore bring back maximized windows autostart start with windows splash tray ask confirm questions",
    L"sounds sound effects volume hover click launch pack custom wav own",
    L"import steam epic games gog galaxy ea app origin electronic arts ubisoft connect uplay web api key owned games account refresh uninstalled",
    L"layout font sidebar width tabs compact shelves home badges count title bar back forward library view list names game page cinema minimal",
    L"colors colors accent background sidebar text hue saturation brightness reset",
    L"notifications messages toast bell sound download update discord status rich presence",
    L"look font ui size scale text size corners round square cover shape portrait wide banner play button color green animations title bar height text",
    L"game page style steam cinema minimal chips achievements length tools location size on disk dates date format play time",
    L"about version folder library.ini custom artwork export import share settings log crash report",
    L"gallery styles presets ready made themes one click look undo my themes save share file folder",
    L"controls shortcuts keyboard keys hotkeys f2 f5 f11 ctrl customize rename refresh search favorite random global controller hints scroll speed wheel",
    L"big picture full screen tv couch controller continue playing start",
    L"plugins extensions tools scripts actions before after hooks save backup mod manager vortex"};
static void StSearchChanged() {
    wchar_t b[128]; GetWindowTextW(g_stSearch, b, 128);
    g_stFind = Lower(b);
    while (!g_stFind.empty() && iswspace(g_stFind.back())) g_stFind.pop_back();
    if (!g_stFind.empty())
        for (int k = 0; k < NAV_N; k++) {
            int i = NAV_ORD[k];
            if (Lower(ST_PAGES[i]).find(g_stFind) != wstring::npos || wstring(ST_WORDS[i]).find(g_stFind) != wstring::npos) { if (g_st.page != i) g_st.scroll = 0; g_st.page = i; break; }
        }
    InvalidateRect(g_st.wnd, nullptr, FALSE);
}
static void StLabel(Graphics& g, const wchar_t* t, REAL x, REAL y) {
    if (StFound(t)) { SolidBrush hb(C(COL_ACCENT, 60)); FillRound(g, &hb, RectF(x - S(6), y - S(3), (REAL)S(300), (REAL)S(24)), (REAL)S(4)); }
    DrawText(g, t, fLabel, C(COL_DIM), RectF(x, y, (REAL)S(400), (REAL)S(18)));
}
static void StRowText(Graphics& g, const wchar_t* t, const wchar_t* sub, REAL x, REAL y, REAL w) {
    if (StFound(t) || StFound(sub)) { SolidBrush hb(C(COL_ACCENT, 55)); FillRound(g, &hb, RectF(x - S(8), y - S(5), w + S(16), (REAL)S(48)), (REAL)S(6)); }
    DrawText(g, t, fItem, C(COL_TEXT), RectF(x, y, w, (REAL)S(20)));
    if (sub && *sub) DrawText(g, sub, fInfo, C(COL_DIM), RectF(x, y + S(20), w, (REAL)S(18)));
}
static void StToggle(Graphics& g, REAL x, REAL y, int id, bool on) {
    RectF r(x, y, (REAL)S(42), (REAL)S(24));
    bool hov = g_st.hov == id;
    SolidBrush b(on ? C(hov ? Shade(COL_ACCENT, 20) : COL_ACCENT) : C(0xffffff, hov ? 60 : 38));
    FillRound(g, &b, r, r.Height / 2);
    SolidBrush k(C(0xffffff));
    REAL d = (REAL)S(18);
    g.FillEllipse(&k, on ? r.X + r.Width - d - S(3) : r.X + S(3), r.Y + S(3), d, d);
    StHit(r, id);
}
static void StToggleRow(Graphics& g, REAL x, REAL& y, REAL w, const wchar_t* t, const wchar_t* sub, int id, bool on) {
    StRowText(g, t, sub, x, y, w - S(60));
    StToggle(g, x + w - S(42), y + S(6), id, on);
    y += S(52);
}
static void StSeg(Graphics& g, REAL x, REAL y, int id0, const vector<const wchar_t*>& opts, int sel) {
    REAL h = (REAL)S(32), cx = x;
    vector<REAL> ws;
    for (auto o : opts) { RectF m; g.MeasureString(o, -1, fInfo, PointF(0, 0), &m); ws.push_back(m.Width + S(28)); }
    REAL total = 0; for (REAL w : ws) total += w;
    SolidBrush bg(C(0xffffff, 18));
    FillRound(g, &bg, RectF(x, y, total + S(6), h), (REAL)S(6));
    cx += S(3);
    for (size_t i = 0; i < opts.size(); i++) {
        RectF r(cx, y + S(3), ws[i], h - S(6));
        bool on = (int)i == sel, hov = g_st.hov == id0 + (int)i;
        if (on) { SolidBrush a(C(COL_ACCENT)); FillRound(g, &a, r, (REAL)S(4)); }
        else if (hov) { SolidBrush a(C(0xffffff, 22)); FillRound(g, &a, r, (REAL)S(4)); }
        int ar = (COL_ACCENT >> 16) & 255, ag = (COL_ACCENT >> 8) & 255, ab = COL_ACCENT & 255;
        DWORD onText = (ar * 299 + ag * 587 + ab * 114) / 1000 > 150 ? 0x101214 : 0xffffff;
        DrawText(g, opts[i], fInfo, C(on ? onText : COL_TEXT), r, StringAlignmentCenter);
        StHit(r, id0 + (int)i);
        cx += ws[i];
    }
}
static void StSlider(Graphics& g, REAL x, REAL y, REAL w, int id, int mn, int mx, int val, const wstring& valText, bool enabled = true) {
    REAL cy = y + S(12);
    RectF track(x, cy - S(2), w, (REAL)S(4));
    SolidBrush t(C(0xffffff, enabled ? 30 : 12));
    FillRound(g, &t, track, (REAL)S(2));
    REAL kx = x + w * (REAL)(val - mn) / (mx - mn);
    SolidBrush f(C(COL_ACCENT, enabled ? 255 : 80));
    FillRound(g, &f, RectF(x, cy - S(2), std::max((REAL)S(4), kx - x), (REAL)S(4)), (REAL)S(2));
    bool hov = enabled && (g_st.hov == id || g_st.drag == id);
    REAL kr = (REAL)(hov ? S(9) : S(8));
    SolidBrush ks(C(0x000000, 70)); g.FillEllipse(&ks, kx - kr, cy - kr + S(1.5), kr * 2, kr * 2);
    SolidBrush k(C(enabled ? 0xffffff : 0x777777)); g.FillEllipse(&k, kx - kr, cy - kr, kr * 2, kr * 2);
    DrawText(g, valText, fInfo, C(COL_TEXT), RectF(x + w + S(16), y, (REAL)S(90), (REAL)S(24)));
    if (enabled) {
        g_st.tracks.push_back({id, {(int)x, (int)y, (int)(x + w), (int)(y + S(24))}});
        StHit(RectF(x - S(10), y - S(4), w + S(20), (REAL)S(32)), id);
    }
}
static void StSliderRow(Graphics& g, REAL x, REAL& y, REAL w, const wchar_t* t, const wchar_t* sub, int id, int mn, int mx, int val, const wstring& vt, bool en = true) {
    StRowText(g, t, sub, x, y, (REAL)S(260));
    StSlider(g, x + S(280), y + S(6), w - S(280) - S(100), id, mn, mx, val, vt, en);
    y += S(56);
}
static void StBtn(Graphics& g, RectF r, const wchar_t* t, int id, bool primary = false, bool enabled = true) {
    bool hov = enabled && g_st.hov == id;
    if (primary) {
        LinearGradientBrush b(PointF(r.X, r.Y), PointF(r.X + r.Width, r.Y), C(hov ? Shade(COL_ACCENT, 25) : COL_ACCENT), C(hov ? COL_ACCENT : Shade(COL_ACCENT, -20))); b.SetWrapMode(WrapModeTileFlipXY);
        FillRound(g, &b, r, (REAL)S(4));
    } else { SolidBrush b(C(0xffffff, !enabled ? 8 : hov ? 42 : 22)); FillRound(g, &b, r, (REAL)S(4)); }
    int ar = (COL_ACCENT >> 16) & 255, ag = (COL_ACCENT >> 8) & 255, ab = COL_ACCENT & 255;
    DWORD pt = (ar * 299 + ag * 587 + ab * 114) / 1000 > 150 ? 0x101214 : 0xffffff;
    DrawText(g, t, FitFont(g, t, fInfo, fLabel, r.Width - S(12)), C(!enabled ? 0x6a6d72 : primary ? pt : hov ? 0xffffff : COL_TEXT), r, StringAlignmentCenter);
    if (enabled) StHit(r, id);
}


// ---------------------------------------------------------------- own themes: one .ini file per theme in the themes folder
static const wchar_t* THEME_KEYS[] = {L"Theme", L"Accent", L"Background", L"Sidebar", L"TextColor", L"Corners", L"CoverShape", L"PlayButton", L"SidebarRows",
    L"Animations", L"Font", L"TileStyle", L"PageStyle", L"BackgroundMode", L"BackgroundImage", L"BackgroundDim", L"BackgroundBlur", L"CoverSpacing", L"HoverLift",
    L"HoverNameBox", L"SidebarCovers", L"SoundStyle", L"SoundFileHover", L"SoundFileClick", L"SoundFileBack", L"SoundFileLaunch", L"TextSize", L"TitleBarHeight"};
static int g_styleApplied = -1;
struct ThemeFile { wstring file, name; DWORD bg, side, acc; };
static vector<ThemeFile> g_themeFiles;
static wstring g_themeApplied;
static wstring ThemesDir() { return g_dir + L"\\themes"; }
static bool ParseHex(const wstring& v, DWORD& c) { if (v.size() < 6) return false; wchar_t* e; unsigned long x = wcstoul(v.c_str() + (v[0] == L'#'), &e, 16); c = x & 0xffffff; return true; }
static void ScanThemeFiles() {
    g_themeFiles.clear();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((ThemesDir() + L"\\*.ini").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        wstring f = ThemesDir() + L"\\" + fd.cFileName;
        wchar_t b[256];
        GetPrivateProfileStringW(L"Theme", L"Name", L"", b, 256, f.c_str());
        ThemeFile t; t.file = f; t.name = b[0] ? b : wstring(fd.cFileName).substr(0, wcslen(fd.cFileName) - 4);
        GetPrivateProfileStringW(L"Theme", L"Theme", L"", b, 256, f.c_str());
        int ti = 0; for (int i = 0; i < THEME_COUNT; i++) if (!_wcsicmp(THEMES[i].id, b)) ti = i;
        t.bg = THEMES[ti].mainBot; t.side = THEMES[ti].side; t.acc = THEMES[ti].accent;
        DWORD c;
        GetPrivateProfileStringW(L"Theme", L"Background", L"", b, 256, f.c_str()); if (ParseHex(b, c)) t.bg = c;
        GetPrivateProfileStringW(L"Theme", L"Sidebar", L"", b, 256, f.c_str()); if (ParseHex(b, c)) t.side = c;
        GetPrivateProfileStringW(L"Theme", L"Accent", L"", b, 256, f.c_str()); if (ParseHex(b, c)) t.acc = c;
        g_themeFiles.push_back(t);
        if (g_themeFiles.size() >= 60) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_themeFiles.begin(), g_themeFiles.end(), [](const ThemeFile& a, const ThemeFile& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
}
static wstring SafeName(wstring n) {
    for (auto& c : n) if (wcschr(L"\\/:*?\"<>|", c)) c = L'_';
    while (!n.empty() && (n.back() == L' ' || n.back() == L'.')) n.pop_back();
    return n.substr(0, 60);
}
static void SaveThemeFile() {
    wstring name = L"My theme";
    if (!InputBox(L"Save theme", L"Name for your theme (saved in the themes folder, ready to share):", name)) return;
    wstring safe = SafeName(name);
    if (safe.empty()) return;
    CreateDirectoryW(ThemesDir().c_str(), nullptr);
    wstring file = ThemesDir() + L"\\" + safe + L".ini", assets = ThemesDir() + L"\\" + safe;
    if (Exists(file) && !DarkConfirm(L"A theme called \"" + name + L"\" exists already. Replace it?", L"Replace")) return;
    DeleteFileW(file.c_str());
    WritePrivateProfileStringW(L"Theme", L"Name", name.c_str(), file.c_str());
    for (auto k : THEME_KEYS) {
        wstring v = IniStr(L"Launcher", k);
        bool asset = !wcscmp(k, L"BackgroundImage") || !wcsncmp(k, L"SoundFile", 9);
        if (asset && !v.empty()) {   // pictures and sounds travel with the theme
            wstring src = Resolve(v);
            if (!Exists(src)) continue;
            CreateDirectoryW(assets.c_str(), nullptr);
            wstring fn = src.substr(src.find_last_of(L"\\/") + 1), dst = assets + L"\\" + fn;
            if (_wcsicmp(src.c_str(), dst.c_str())) CopyFileW(src.c_str(), dst.c_str(), FALSE);
            v = L"themes\\" + safe + L"\\" + fn;
        }
        if (!v.empty()) WritePrivateProfileStringW(L"Theme", k, v.c_str(), file.c_str());
    }
    g_themeApplied = file; SaveStr(L"ThemeFile", L"themes\\" + safe + L".ini");
    ScanThemeFiles();
    Toast(L"Theme \"" + name + L"\" saved", 3000);
}
static void ReloadLook() {   // after a theme file was applied: read the look again and redraw everything
    g_gapPx = std::max(4, std::min(48, IniInt(L"Launcher", L"CoverSpacing", 20)));
    g_hoverLift = IniInt(L"Launcher", L"HoverLift", 1) != 0;
    g_hoverBox = IniInt(L"Launcher", L"HoverNameBox", 1) != 0;
    g_tileStyle = std::max(0, std::min(2, IniInt(L"Launcher", L"TileStyle", 0)));
    g_pageStyle = std::max(0, std::min(2, IniInt(L"Launcher", L"PageStyle", 0)));
    g_roundMode = std::max(0, std::min(2, IniInt(L"Launcher", L"Corners", 1)));
    g_coverAspect = std::max(0, std::min(2, IniInt(L"Launcher", L"CoverShape", 0)));
    g_playCol = std::max(0, std::min(2, IniInt(L"Launcher", L"PlayButton", 0)));
    g_textPct = std::max(85, std::min(130, IniInt(L"Launcher", L"TextSize", 100)));
    g_tbPx = std::max(30, std::min(56, IniInt(L"Launcher", L"TitleBarHeight", 36)));
    g_sideRowMode = std::max(0, std::min(2, IniInt(L"Launcher", L"SidebarRows", 1)));
    g_animMode = std::max(0, std::min(3, IniInt(L"Launcher", L"Animations", 2)));
    g_sideCovers = IniInt(L"Launcher", L"SidebarCovers", 1) != 0;
    { wstring fn = IniStr(L"Launcher", L"Font", L"Segoe UI"); g_fontName = FONT_CHOICES[0]; for (auto c : FONT_CHOICES) if (fn == c) g_fontName = c; }
    { wstring sp = Lower(IniStr(L"Launcher", L"SoundStyle", L"soft")); g_sndPack = sp == L"retro" ? 1 : sp == L"diesel" ? 2 : 0; }
    {
        wstring bm = Lower(IniStr(L"Launcher", L"BackgroundMode", L"theme"));
        g_bgMode = bm == L"image" ? 1 : bm == L"lastplayed" ? 2 : 0;
        g_bgImage = Resolve(IniStr(L"Launcher", L"BackgroundImage"));
        if (g_bgMode == 1 && !Exists(g_bgImage)) g_bgMode = 0;
        g_bgDim = std::max(0, std::min(95, IniInt(L"Launcher", L"BackgroundDim", 65)));
        g_bgBlur = std::max(0, std::min(10, IniInt(L"Launcher", L"BackgroundBlur", 4)));
    }
    BuildSounds();
    ColoursChanged();
    CreateFonts();
    g_bgW = 0; g_lastGap = -1; g_searchRc = {}; g_styleApplied = -1; SaveInt(L"StylePreset", 0);
    EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen);
    LayoutEdit();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void ApplyThemeFile(const wstring& file) {
    if (!Exists(file)) { ScanThemeFiles(); return; }
    for (auto k : THEME_KEYS) {
        wchar_t b[1024];
        GetPrivateProfileStringW(L"Theme", k, L"\x01", b, 1024, file.c_str());
        WritePrivateProfileStringW(L"Launcher", k, (b[0] == 1 || !b[0]) ? nullptr : b, g_ini.c_str());   // keys the theme leaves out go back to default
    }
    g_themeApplied = file;
    wstring rel = file.rfind(g_dir + L"\\", 0) == 0 ? file.substr(g_dir.size() + 1) : file;
    SaveStr(L"ThemeFile", rel);
    ReloadLook();
}
static void ImportThemeFile() {
    wchar_t f[MAX_PATH] = L"";
    OPENFILENAMEW o{sizeof(o)}; o.hwndOwner = g_st.wnd ? g_st.wnd : g_hwnd;
    o.lpstrFilter = L"Diesel themes (*.ini)\0*.ini\0"; o.lpstrFile = f; o.nMaxFile = MAX_PATH; o.lpstrTitle = L"Import a theme";
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    wchar_t b[16]; GetPrivateProfileSectionNamesW(b, 16, f);
    if (_wcsicmp(b, L"Theme")) { Toast(L"This file is not a Diesel theme (no [Theme] section).", 5000); return; }
    CreateDirectoryW(ThemesDir().c_str(), nullptr);
    wstring src = f, dst = ThemesDir() + L"\\" + src.substr(src.find_last_of(L"\\/") + 1);
    if (_wcsicmp(src.c_str(), dst.c_str())) CopyFileW(src.c_str(), dst.c_str(), FALSE);
    ScanThemeFiles();
    ApplyThemeFile(dst);
    Toast(L"Theme imported", 3000);
}
// ---------------------------------------------------------------- keyboard shortcuts (Settings > Shortcuts)
struct KeyAct { const wchar_t* id; const wchar_t* name; WORD defKey; BYTE defMods; WORD key; BYTE mods; };   // mods: 1 Ctrl, 2 Shift, 4 Alt
static KeyAct g_keys[] = {
    {L"BigPicture", L"Big Picture on / off", VK_F11, 0},
    {L"Refresh", L"Refresh the library", VK_F5, 0},
    {L"Search", L"Search", 'F', 1},
    {L"Settings", L"Settings", VK_OEM_COMMA, 1},
    {L"Customize", L"Customize the selected game", VK_F2, 0},
    {L"Favorite", L"Favorite on / off", 'D', 1},
    {L"Hide", L"Hide / show the selected game", VK_DELETE, 0},
    {L"AddGame", L"Add game", 'N', 1},
    {L"Random", L"Random game", 'R', 1},
    {L"Undo", L"Undo", 'Z', 1},
    {L"Sidebar", L"Sidebar on / off", 'B', 1},
    {L"Bigger", L"Bigger covers", VK_OEM_PLUS, 1},
    {L"Smaller", L"Smaller covers", VK_OEM_MINUS, 1},
};
static const int KEY_COUNT = sizeof(g_keys) / sizeof(g_keys[0]);
static int g_keyCapture = -1;   // settings: waiting for a key for this action
static void LoadKeys() {
    for (auto& k : g_keys) {
        k.key = k.defKey; k.mods = k.defMods;
        wstring v = IniStr(L"Shortcuts", k.id);
        if (!v.empty()) { int a = 0, b = 0; if (swscanf(v.c_str(), L"%d,%d", &a, &b) >= 1) { k.key = (WORD)a; k.mods = (BYTE)b; } }
    }
}
static wstring KeyName(WORD vk, BYTE mods) {
    if (!vk) return L"-";
    wstring r;
    if (mods & 1) r += L"Ctrl+"; if (mods & 2) r += L"Shift+"; if (mods & 4) r += L"Alt+";
    switch (vk) {
    case VK_OEM_PLUS: return r + L"+"; case VK_OEM_MINUS: return r + L"-"; case VK_OEM_COMMA: return r + L","; case VK_OEM_PERIOD: return r + L".";
    case VK_DELETE: return r + L"Delete"; case VK_INSERT: return r + L"Insert"; case VK_HOME: return r + L"Home"; case VK_END: return r + L"End";
    case VK_PRIOR: return r + L"Page Up"; case VK_NEXT: return r + L"Page Down"; case VK_SPACE: return r + L"Space"; case VK_RETURN: return r + L"Enter";
    case VK_TAB: return r + L"Tab"; case VK_BACK: return r + L"Backspace";
    }
    if (vk >= VK_F1 && vk <= VK_F24) return r + L"F" + std::to_wstring(vk - VK_F1 + 1);
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t b[64] = L""; GetKeyNameTextW((LONG)(sc << 16), b, 64);
    return r + (b[0] ? b : L"?");
}
static wstring KeyHint(const wchar_t* id) {
    for (auto& k : g_keys) if (!wcscmp(k.id, id)) return k.key ? L"\t" + KeyName(k.key, k.mods) : L"";
    return L"";
}
static const wchar_t* KeyTip(const wchar_t* text, const wchar_t* id) {
    static wstring buf[4]; static int n = 0;
    wstring& b = buf[n++ % 4];
    wstring k = KeyHint(id);
    b = text; if (!k.empty()) b += L"  (" + k.substr(1) + L")";
    return b.c_str();
}
static void SetKey(int i, WORD vk, BYTE mods) {
    for (int j = 0; j < KEY_COUNT; j++) if (j != i && vk && g_keys[j].key == vk && g_keys[j].mods == mods) {   // a key does one thing
        g_keys[j].key = 0; WritePrivateProfileStringW(L"Shortcuts", g_keys[j].id, L"0,0", g_ini.c_str());
        Toast(KeyName(vk, mods) + L" was used for \"" + g_keys[j].name + L"\" - that one has no key now", 5000);
    }
    g_keys[i].key = vk; g_keys[i].mods = mods;
    bool def = vk == g_keys[i].defKey && mods == g_keys[i].defMods;
    WritePrivateProfileStringW(L"Shortcuts", g_keys[i].id, def ? nullptr : (std::to_wstring(vk) + L"," + std::to_wstring(mods)).c_str(), g_ini.c_str());
}
// ---------------------------------------------------------------- GOG Galaxy games (registry), imported as added games
struct GogGame { wstring id, name, exe, dir, args; };
static vector<GogGame> FindGogGames() {
    vector<GogGame> out;
    HKEY root;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\GOG.com\\Games", 0, KEY_READ, &root) != ERROR_SUCCESS &&
        RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games", 0, KEY_READ, &root) != ERROR_SUCCESS) return out;
    wchar_t sub[256];
    for (DWORD i = 0; RegEnumKeyW(root, i, sub, 256) == ERROR_SUCCESS; i++) {
        HKEY k; if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        auto val = [&](const wchar_t* n) { wchar_t b[1024]; DWORD sz = sizeof(b), t = 0; if (RegQueryValueExW(k, n, nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS && t == REG_SZ) return wstring(b); return wstring(); };
        GogGame g{sub, val(L"gameName"), val(L"exe"), val(L"workingDir"), val(L"launchParam")};
        if (g.dir.empty()) g.dir = val(L"path");
        if (!g.name.empty() && !g.exe.empty() && Exists(g.exe)) out.push_back(g);
        RegCloseKey(k);
    }
    RegCloseKey(root);
    std::sort(out.begin(), out.end(), [](const GogGame& a, const GogGame& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
// the game's own exe inside an install folder: the biggest .exe in the folder or one level down (no setup / crash / redist tools)
static wstring MainExeIn(const wstring& dir) {
    wstring best; unsigned long long bestSz = 0;
    std::function<void(const wstring&, int)> scan = [&](const wstring& d, int depth) {
        WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            wstring n = fd.cFileName; if (n == L"." || n == L"..") continue;
            wstring l = Lower(n);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (depth < 1 && l.find(L"redist") == wstring::npos && l.find(L"support") == wstring::npos && l.find(L"__installer") == wstring::npos && l != L"cleanup") scan(d + L"\\" + n, depth + 1);
                continue;
            }
            if (l.size() < 5 || l.substr(l.size() - 4) != L".exe") continue;
            bool skip = false;
            for (auto k : {L"unins", L"setup", L"crash", L"report", L"redist", L"vc_", L"dxsetup", L"easyanticheat", L"battleye", L"touchup", L"cleanup", L"activation", L"helper", L"updater"}) if (l.find(k) != wstring::npos) skip = true;
            if (skip) continue;
            unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (sz > bestSz) { bestSz = sz; best = d + L"\\" + n; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    };
    scan(dir, 0);
    return best;
}
// EA app (and older Origin) games: Windows' list of installed programs, publisher Electronic Arts
static vector<GogGame> FindEaGames() {
    vector<GogGame> out;
    for (const wchar_t* root : {L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"}) {
        HKEY r; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, root, 0, KEY_READ, &r) != ERROR_SUCCESS) continue;
        wchar_t sub[256];
        for (DWORD i = 0; RegEnumKeyW(r, i, sub, 256) == ERROR_SUCCESS; i++) {
            HKEY k; if (RegOpenKeyExW(r, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
            auto val = [&](const wchar_t* n) { wchar_t b[1024]; DWORD sz = sizeof(b), t = 0; if (RegQueryValueExW(k, n, nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS && (t == REG_SZ || t == REG_EXPAND_SZ)) return wstring(b); return wstring(); };
            wstring pub = Lower(val(L"Publisher")), name = val(L"DisplayName"), dir = val(L"InstallLocation");
            RegCloseKey(k);
            if (pub.find(L"electronic arts") == wstring::npos || name.empty() || dir.empty()) continue;
            wstring ln = Lower(name);
            if (ln == L"ea app" || ln.find(L"origin") == 0 || ln.find(L"ea desktop") != wstring::npos) continue;   // the store itself
            while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'"')) dir.pop_back();
            if (!dir.empty() && dir[0] == L'"') dir.erase(0, 1);
            wstring exe = MainExeIn(dir);
            if (exe.empty()) continue;
            bool dup = false; for (auto& o : out) if (!_wcsicmp(o.exe.c_str(), exe.c_str())) dup = true;
            if (!dup) out.push_back({sub, name, exe, dir, L""});
        }
        RegCloseKey(r);
    }
    std::sort(out.begin(), out.end(), [](const GogGame& a, const GogGame& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
// Ubisoft Connect games: its own install list (folder per game id), names from Windows' list of installed programs
static vector<GogGame> FindUbiGames() {
    vector<GogGame> out;
    HKEY r;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Ubisoft\\Launcher\\Installs", 0, KEY_READ, &r) != ERROR_SUCCESS) return out;
    wchar_t sub[64];
    for (DWORD i = 0; RegEnumKeyW(r, i, sub, 64) == ERROR_SUCCESS; i++) {
        HKEY k; if (RegOpenKeyExW(r, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        wchar_t b[1024]; DWORD sz = sizeof(b), t = 0; wstring dir;
        if (RegQueryValueExW(k, L"InstallDir", nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS) dir = b;
        RegCloseKey(k);
        for (auto& c : dir) if (c == L'/') c = L'\\';
        while (!dir.empty() && dir.back() == L'\\') dir.pop_back();
        if (dir.empty()) continue;
        wstring name;
        HKEY u;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Uplay Install " + wstring(sub)).c_str(), 0, KEY_READ, &u) == ERROR_SUCCESS) {
            sz = sizeof(b); if (RegQueryValueExW(u, L"DisplayName", nullptr, &t, (BYTE*)b, &sz) == ERROR_SUCCESS) name = b;
            RegCloseKey(u);
        }
        if (name.empty()) name = dir.substr(dir.find_last_of(L'\\') + 1);
        wstring exe = MainExeIn(dir);
        if (!exe.empty()) out.push_back({sub, name, exe, dir, L""});
    }
    RegCloseKey(r);
    std::sort(out.begin(), out.end(), [](const GogGame& a, const GogGame& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
static bool InLibraryExe(const wstring& exe) {
    for (auto& g : g_games) if (!g.removed && !_wcsicmp(g.exe.c_str(), exe.c_str())) return true;
    return false;
}
static int AddGameQuiet(const wstring& exe, const wstring& name, const wstring& args, const wstring& dir);
static void ImportStore(int store);
static void ImportGog() { ImportStore(0); }
static void ImportStore(int store) {   // 0 GOG, 1 EA app, 2 Ubisoft Connect
    static const wchar_t* SN[3] = {L"GOG", L"EA", L"Ubisoft"};
    auto list = store == 0 ? FindGogGames() : store == 1 ? FindEaGames() : FindUbiGames();
    int added = 0;
    vector<int> fresh;
    for (auto& gg : list) {
        if (InLibraryExe(gg.exe)) continue;
        int gi = AddGameQuiet(gg.exe, gg.name, gg.args, gg.dir);
        if (gi < 0) break;
        CustSet(g_games[gi].key, L"Source", SN[store]);
        if (store == 0) CustSet(g_games[gi].key, L"GogId", gg.id);
        fresh.push_back(gi); added++;
    }
    Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE);
    if (!added) { Toast(list.empty() ? L"No " + wstring(SN[store]) + L" games found on this PC" : L"All " + wstring(SN[store]) + L" games are in your library already", 4000); return; }
    Toast(L"Imported " + std::to_wstring(added) + L" " + SN[store] + L" game" + (added == 1 ? L"" : L"s"), 4000);
    Log(L"Imported " + std::to_wstring(added) + L" " + SN[store] + L" games");
    if (!IniStr(L"Launcher", L"SteamGridDBKey").empty()) { for (int gi : fresh) g_sgdbQueue.push_back(gi); if (!g_sgdbBusy) SgdbAutoNext(); }   // covers and banners for them
}
// ---------------------------------------------------------------- play time from other launchers
// GOG Galaxy 2.0 and the itch app keep play time in SQLite databases on this PC. A small read-only SQLite reader
// (tables only, WAL included) gets it out without any library. Epic, EA app and Ubisoft Connect keep none locally.
struct SqlVal { int t = 0; long long i = 0; double f = 0; std::string s; };   // t: 0 null, 1 int, 2 float, 3 text/blob
struct SqlDb {
    std::string d; uint32_t ps = 0, us = 0; std::unordered_map<uint32_t, std::string> wal;
    static uint32_t BE(const unsigned char* p, int n) { uint32_t v = 0; for (int i = 0; i < n; i++) v = (v << 8) | p[i]; return v; }
    bool Open(const wstring& file) {
        d = ReadShared(file, 512u << 20);
        if (d.size() < 512 || d.compare(0, 16, std::string("SQLite format 3\0", 16)) != 0) return false;
        const unsigned char* h = (const unsigned char*)d.data();
        ps = BE(h + 16, 2); if (ps == 1) ps = 65536;
        us = ps - h[20];
        std::string w = ReadShared(file + L"-wal", 512u << 20);   // committed pages not yet written back
        if (w.size() >= 32) {
            const unsigned char* wh = (const unsigned char*)w.data();
            uint32_t wps = BE(wh + 8, 4), s1 = BE(wh + 16, 4), s2 = BE(wh + 20, 4);
            if ((BE(wh, 4) & 0xfffffffe) == 0x377f0682 && wps == ps) {
                std::unordered_map<uint32_t, std::string> pend;
                for (size_t off = 32; off + 24 + ps <= w.size(); off += 24 + ps) {
                    const unsigned char* f = wh + off;
                    if (BE(f + 8, 4) != s1 || BE(f + 12, 4) != s2) break;
                    pend[BE(f, 4)] = w.substr(off + 24, ps);
                    if (BE(f + 4, 4)) { for (auto& e : pend) wal[e.first] = e.second; pend.clear(); }   // commit frame
                }
            }
        }
        return ps >= 512;
    }
    const unsigned char* Page(uint32_t n) {
        auto it = wal.find(n); if (it != wal.end()) return (const unsigned char*)it->second.data();
        if (n == 0 || (size_t)n * ps > d.size()) return nullptr;
        return (const unsigned char*)d.data() + (size_t)(n - 1) * ps;
    }
    static long long Var(const unsigned char*& p, const unsigned char* end) {
        long long v = 0;
        for (int i = 0; i < 9 && p < end; i++) { unsigned char c = *p++; if (i == 8) return (v << 8) | c; v = (v << 7) | (c & 0x7f); if (!(c & 0x80)) return v; }
        return v;
    }
    std::string Payload(const unsigned char* pg, const unsigned char* cell, long long P) {   // cell content incl. overflow pages
        long long M = ((long long)(us - 12) * 32 / 255) - 23, X = us - 35, local = P;
        if (P > X) { long long K = M + ((P - M) % (us - 4)); local = K <= X ? K : M; }
        if (cell + local > pg + ps) return {};
        std::string out((const char*)cell, (size_t)local);
        uint32_t next = local < P ? BE(cell + local, 4) : 0; int guard = 0;
        while (next && (long long)out.size() < P && guard++ < 100000) {
            const unsigned char* op = Page(next); if (!op) break;
            size_t take = (size_t)std::min<long long>(us - 4, P - (long long)out.size());
            out.append((const char*)op + 4, take); next = BE(op, 4);
        }
        return out;
    }
    static vector<SqlVal> Record(const std::string& r) {
        vector<SqlVal> v; const unsigned char* b = (const unsigned char*)r.data(), *e = b + r.size(), *p = b;
        long long hs = Var(p, e); const unsigned char* he = b + hs, *body = he;
        vector<long long> types; while (p < he && p < e) types.push_back(Var(p, e));
        for (long long t : types) {
            SqlVal x;
            static const int isz[10] = {0, 1, 2, 3, 4, 6, 8, 8, 0, 0};
            if (t >= 1 && t <= 6) { int n = isz[t]; if (body + n > e) break; long long q = (signed char)body[0]; for (int i = 1; i < n; i++) q = (q << 8) | body[i]; x.t = 1; x.i = q; body += n; }
            else if (t == 7) { if (body + 8 > e) break; uint64_t q = 0; for (int i = 0; i < 8; i++) q = (q << 8) | body[i]; memcpy(&x.f, &q, 8); x.t = 2; body += 8; }
            else if (t == 8 || t == 9) { x.t = 1; x.i = t - 8; }
            else if (t >= 12) { size_t n = (size_t)((t - (t & 1 ? 13 : 12)) / 2); if (body + n > e) break; x.t = 3; x.s.assign((const char*)body, n); body += n; }
            v.push_back(x);
        }
        return v;
    }
    void Walk(uint32_t pgno, const std::function<void(long long, vector<SqlVal>&)>& fn, int depth = 0) {
        const unsigned char* pg = Page(pgno); if (!pg || depth > 40) return;
        const unsigned char* h = pg + (pgno == 1 ? 100 : 0);
        int type = h[0], n = (int)BE(h + 3, 2), hl = type == 0x05 ? 12 : 8;
        for (int i = 0; i < n; i++) {
            uint32_t off = BE(h + hl + i * 2, 2); if (off >= ps) continue;
            const unsigned char* c = pg + off, *end = pg + ps;
            if (type == 0x05) { Walk(BE(c, 4), fn, depth + 1); continue; }
            if (type != 0x0d) return;
            long long P = Var(c, end), rowid = Var(c, end);
            std::string pl = Payload(pg, c, P); auto rec = Record(pl);
            fn(rowid, rec);
        }
        if (type == 0x05) Walk(BE(h + 8, 4), fn, depth + 1);
    }
    // rows of a table, as name -> value maps (an INTEGER PRIMARY KEY column is the rowid)
    vector<std::map<std::string, SqlVal>> Table(const std::string& name) {
        vector<std::map<std::string, SqlVal>> rows; uint32_t root = 0; std::string sql;
        Walk(1, [&](long long, vector<SqlVal>& r) { if (r.size() >= 5 && r[0].s == "table" && !_stricmp(r[1].s.c_str(), name.c_str())) { root = (uint32_t)r[3].i; sql = r[4].s; } });
        if (!root) return rows;
        vector<std::string> cols; int rowidCol = -1;
        size_t a = sql.find('('), z = sql.rfind(')');
        if (a == std::string::npos || z == std::string::npos) return rows;
        std::string body = sql.substr(a + 1, z - a - 1), cur; int depth = 0;
        auto add = [&](std::string c) {
            size_t i = 0; while (i < c.size() && isspace((unsigned char)c[i])) i++;
            c = c.substr(i); std::string up; for (char ch : c) up += (char)toupper((unsigned char)ch);
            for (const char* k : {"PRIMARY", "UNIQUE", "FOREIGN", "CHECK", "CONSTRAINT"}) if (up.rfind(k, 0) == 0) return;
            std::string nm; size_t j = 0;
            if (j < c.size() && (c[j] == '"' || c[j] == '`' || c[j] == '[')) { char q = c[j] == '[' ? ']' : c[j]; j++; while (j < c.size() && c[j] != q) nm += c[j++]; }
            else while (j < c.size() && !isspace((unsigned char)c[j])) nm += c[j++];
            if (up.find("INTEGER PRIMARY KEY") != std::string::npos) rowidCol = (int)cols.size();
            cols.push_back(nm);
        };
        for (char ch : body) { if (ch == '(') depth++; if (ch == ')') depth--; if (ch == ',' && depth == 0) { add(cur); cur.clear(); } else cur += ch; }
        add(cur);
        Walk(root, [&](long long rowid, vector<SqlVal>& r) {
            std::map<std::string, SqlVal> m;
            for (size_t i = 0; i < cols.size(); i++) {
                SqlVal v = i < r.size() ? r[i] : SqlVal();
                if ((int)i == rowidCol && v.t == 0) { v.t = 1; v.i = rowid; }
                m[cols[i]] = v;
            }
            rows.push_back(m);
        });
        return rows;
    }
};
static long long ParseUtc(const std::string& t) {   // "2024-05-01 18:22:10" or "2024-05-01T18:22:10..." -> unix time (UTC)
    int Y, Mo, D, h = 0, mi = 0, se = 0;
    if (sscanf(t.c_str(), "%d-%d-%d%*c%d:%d:%d", &Y, &Mo, &D, &h, &mi, &se) < 3) return 0;
    Y -= Mo <= 2; long long era = (Y >= 0 ? Y : Y - 399) / 400; unsigned yoe = (unsigned)(Y - era * 400);
    unsigned doy = (153 * (Mo + (Mo > 2 ? -3 : 9)) + 2) / 5 + D - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + (long long)doe - 719468) * 86400 + h * 3600 + mi * 60 + se;
}
static wstring GalaxyDb() { wchar_t b[MAX_PATH]; ExpandEnvironmentStringsW(L"%ProgramData%\\GOG.com\\Galaxy\\storage\\galaxy-2.0.db", b, MAX_PATH); return b; }
static wstring ItchDb() { wchar_t b[MAX_PATH]; ExpandEnvironmentStringsW(L"%APPDATA%\\itch\\db\\butler.db", b, MAX_PATH); return b; }
struct ExtTime { wstring title, key; long long secs = 0, last = 0; };
static int ExtMatch(const ExtTime& e, const std::unordered_map<wstring, wstring>& gogExe) {
    if (e.key.rfind(L"gog_", 0) == 0) {
        auto it = gogExe.find(e.key.substr(4));
        if (it != gogExe.end()) for (int i = 0; i < (int)g_games.size(); i++) if (!g_games[i].removed && !g_games[i].child && !_wcsicmp(g_games[i].exe.c_str(), it->second.c_str())) return i;
        for (int i = 0; i < (int)g_games.size(); i++) if (!g_games[i].removed && !g_games[i].child && CustStr(g_games[i].key, L"GogId") == e.key.substr(4)) return i;
    }
    if (e.key.rfind(L"epic_", 0) == 0) for (int i = 0; i < (int)g_games.size(); i++) if (g_games[i].epic && !g_games[i].removed && !_wcsicmp(g_games[i].appid.c_str(), e.key.substr(5).c_str())) return i;
    wstring t = Squash(e.title); if (t.empty()) return -1;
    for (int i = 0; i < (int)g_games.size(); i++) { const Game& g = g_games[i]; if (!g.removed && !g.steam && !g.child && (Squash(g.origName) == t || Squash(g.name) == t)) return i; }
    return -1;
}
static void ImportPlaytime(bool quiet) {
    vector<ExtTime> found; int sources = 0;
    SqlDb db;
    if (db.Open(GalaxyDb())) {   // GOG Galaxy: GameTimes (minutes), LastPlayedDates, titles from GamePieces
        sources++;
        std::map<wstring, ExtTime> byKey;
        for (auto& r : db.Table("GameTimes")) {
            wstring k = FromUtf8(r["releaseKey"].s); long long m = r["minutesInGame"].i;
            if (k.empty() || k.rfind(L"steam_", 0) == 0) continue;
            ExtTime& e = byKey[k]; e.key = k; e.secs = std::max(e.secs, m * 60);
        }
        for (auto& r : db.Table("LastPlayedDates")) {
            wstring k = FromUtf8(r["gameReleaseKey"].s); auto it = byKey.find(k);
            if (it != byKey.end()) it->second.last = std::max(it->second.last, ParseUtc(r["lastPlayedDate"].s));
        }
        long long titleType = -1;
        for (auto& r : db.Table("GamePieceTypes")) if (r["type"].s == "title") titleType = r["id"].i;
        if (titleType >= 0) for (auto& r : db.Table("GamePieces")) {
            if (r["gamePieceTypeId"].i != titleType) continue;
            auto it = byKey.find(FromUtf8(r["releaseKey"].s)); if (it == byKey.end()) continue;
            const std::string& v = r["value"].s; size_t a = v.find("\"title\":\"");
            if (a != std::string::npos) { size_t b = v.find('"', a + 9); if (b != std::string::npos) it->second.title = FromUtf8(v.substr(a + 9, b - a - 9)); }
        }
        for (auto& e : byKey) if (e.second.secs > 0) found.push_back(e.second);
    }
    SqlDb it;
    if (it.Open(ItchDb())) {   // itch app: caves (installs) with seconds_run, games with titles
        sources++;
        std::map<long long, wstring> titles;
        for (auto& r : it.Table("games")) titles[r["id"].i] = FromUtf8(r["title"].s);
        for (auto& r : it.Table("caves")) {
            ExtTime e; e.title = titles[r["game_id"].i]; e.secs = r["seconds_run"].i; e.last = ParseUtc(r["last_touched_at"].s);
            if (e.secs > 0) found.push_back(e);
        }
    }
    std::unordered_map<wstring, wstring> gogExe;
    for (auto& gg : FindGogGames()) gogExe[gg.id] = gg.exe;
    int updated = 0, matched = 0;
    for (auto& e : found) {
        int gi = ExtMatch(e, gogExe); if (gi < 0) continue;
        matched++;
        Game& g = g_games[gi]; bool ch = false;
        if (e.secs > g.playSec) { g.playSec = e.secs; CustSet(g.key, L"Playtime", std::to_wstring(g.playSec)); ch = true; }   // the higher value wins, nothing is added twice
        if (e.last > g.lastPlayed && e.last < (long long)time(nullptr) + 86400) { g.lastPlayed = e.last; CustSet(g.key, L"LastPlayed", std::to_wstring(g.lastPlayed)); ch = true; }
        if (ch) updated++;
    }
    Log(L"Play time import: " + std::to_wstring(found.size()) + L" entries from " + std::to_wstring(sources) + L" launcher(s), " + std::to_wstring(matched) + L" matched, " + std::to_wstring(updated) + L" updated");
    if (updated) { Refilter(); InvalidateRect(g_hwnd, nullptr, FALSE); }
    if (!quiet || updated) Toast(!sources ? wstring(L"No GOG Galaxy or itch data found on this PC") : updated ? L"Play time updated for " + std::to_wstring(updated) + L" game" + (updated == 1 ? L"" : L"s") : wstring(L"Play time is already up to date"), 4000);
}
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

// ---------------------------------------------------------------- Big Picture mode
// Full-screen, controller-first view.
//  Home: the focused game's banner, logo and Play button, one row "Continue playing" (BigPictureCount games)
//        and a "Library" tile at the end.
//  Library: console-style grid of all games with filter tabs (LB / RB) and sorting (View button).
static int g_bpScreen = 0;                     // 0 home, 1 library
static vector<int> g_bpHome; static int g_bpHomeSel = 0; static float g_bpHomeScroll = 0, g_bpHomeScrollTgt = 0;
struct BpTab { wstring label; int kind; wstring col; };   // kind: 0 all 1 installed 2 favorites 3 steam 4 epic 5 non-steam 6 collection
static vector<BpTab> g_bpTabs; static int g_bpTab = 0, g_bpSort = 0;
static vector<int> g_bpLib; static int g_bpLibSel = 0, g_bpCols = 6; static float g_bpLibY = 0, g_bpLibYTgt = 0;
static ULONGLONG g_bpLastStep = 0, g_bpFocusT = 0, g_bpEnterT = 0, g_bpScreenT = 0;
static WINDOWPLACEMENT g_bpPlace{sizeof(WINDOWPLACEMENT)};
static int g_bpTileW0 = 0, g_bpTileH0 = 0;
static Bitmap *g_bpBg = nullptr, *g_bpBgOld = nullptr; static int g_bpBgFor = -2; static ULONGLONG g_bpBgT = 0;
static HBITMAP g_bpBgH = nullptr, g_bpBgOldH = nullptr;   // the same pictures as GDI bitmaps: copied / faded by Windows (fast)
static void BpBgFree(Bitmap*& b, HBITMAP& h) { delete b; b = nullptr; if (h) DeleteObject(h); h = nullptr; }
struct BpArt { Bitmap* hero = nullptr; Bitmap* logo = nullptr; Bitmap* big = nullptr; bool done = false; };
static std::unordered_map<int, BpArt> g_bpArt;   // banner, logo and sharp big cover per game (home games kept, others few)
static vector<int> g_bpArtOrder;
static Font *fBpName = nullptr, *fBpRow = nullptr, *fBpMeta = nullptr, *fBpBtn = nullptr, *fBpClock = nullptr, *fBpHint = nullptr;
static REAL g_bpU = 1;                         // 1 unit = 1 px at 1080p
static int g_bpHovIdx = -1; static HitType g_bpHovT = H_NONE;
static size_t g_bpBuiltN = 0;
static int g_bpCount = 10;                     // games in Continue playing
static REAL BU(double v) { return (REAL)(v * g_bpU); }
static const wchar_t* BP_SORTS[3] = {L"Name", L"Last played", L"Play time"};
static int BpFocused() {
    if (g_bpScreen == 1) return g_bpLib.empty() ? -1 : g_bpLib[std::max(0, std::min((int)g_bpLib.size() - 1, g_bpLibSel))];
    return g_bpHomeSel >= 0 && g_bpHomeSel < (int)g_bpHome.size() ? g_bpHome[g_bpHomeSel] : -1;   // -1 also = the Library tile
}
static void BpTileSize(REAL& tw, REAL& th) {
    if (g_coverAspect == 1) { tw = BU(240); th = BU(240); }
    else if (g_coverAspect == 2) { tw = BU(400); th = BU(188); }
    else { tw = BU(210); th = BU(315); }
}
static bool BpVisible(const Game& g) { return !g.removed && !g.hidden && (g.installed || g_showUninstalled); }
static void BpBuildHome() {
    g_bpBuiltN = g_games.size();
    int keep = g_bpHomeSel < (int)g_bpHome.size() ? g_bpHome[g_bpHomeSel] : -2;
    g_bpHome.clear();
    for (int i = 0; i < (int)g_games.size(); i++) if (BpVisible(g_games[i]) && g_games[i].lastPlayed > 0) g_bpHome.push_back(i);
    std::stable_sort(g_bpHome.begin(), g_bpHome.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    if ((int)g_bpHome.size() > g_bpCount) g_bpHome.resize(g_bpCount);
    if (g_bpHome.empty()) {   // nothing played yet: favorites, then installed games
        for (int i = 0; i < (int)g_games.size() && (int)g_bpHome.size() < g_bpCount; i++) if (BpVisible(g_games[i]) && g_games[i].fav) g_bpHome.push_back(i);
        for (int i = 0; i < (int)g_games.size() && (int)g_bpHome.size() < g_bpCount; i++)
            if (BpVisible(g_games[i]) && g_games[i].installed && std::find(g_bpHome.begin(), g_bpHome.end(), i) == g_bpHome.end()) g_bpHome.push_back(i);
    }
    g_bpHomeSel = 0;
    for (int k = 0; k < (int)g_bpHome.size(); k++) if (g_bpHome[k] == keep) g_bpHomeSel = k;
    if (keep == -1) g_bpHomeSel = (int)g_bpHome.size();   // was on the Library tile
}
static void BpBuildTabs() {
    wstring cur = g_bpTab < (int)g_bpTabs.size() ? g_bpTabs[g_bpTab].label : L"";
    g_bpTabs.clear();
    int n[6] = {0};
    vector<wstring> cols;
    for (auto& g : g_games) if (BpVisible(g)) {
        n[1] += g.installed; n[2] += g.fav; n[3] += g.steam; n[4] += g.epic; n[5] += !g.steam && !g.epic;
        for (auto& c : g.cols) if (std::find_if(cols.begin(), cols.end(), [&](const wstring& x) { return !_wcsicmp(x.c_str(), c.c_str()); }) == cols.end()) cols.push_back(c);
    }
    g_bpTabs.push_back({L"All games", 0, L""});
    if (g_showUninstalled && n[1]) g_bpTabs.push_back({L"Installed", 1, L""});
    if (n[2]) g_bpTabs.push_back({L"Favorites", 2, L""});
    int src = (n[3] > 0) + (n[4] > 0) + (n[5] > 0);
    if (src > 1) {
        if (n[3]) g_bpTabs.push_back({L"Steam", 3, L""});
        if (n[4]) g_bpTabs.push_back({L"Epic Games", 4, L""});
        if (n[5]) g_bpTabs.push_back({L"Other games", 5, L""});
    }
    std::sort(cols.begin(), cols.end(), [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    for (auto& c : cols) g_bpTabs.push_back({c, 6, c});
    g_bpTab = 0;
    for (int i = 0; i < (int)g_bpTabs.size(); i++) if (g_bpTabs[i].label == cur) g_bpTab = i;
}
static void BpBuildLib() {
    int keep = BpFocused();
    g_bpLib.clear();
    const BpTab& t = g_bpTabs[std::min(g_bpTab, (int)g_bpTabs.size() - 1)];
    for (int i = 0; i < (int)g_games.size(); i++) {
        const Game& g = g_games[i];
        if (!BpVisible(g)) continue;
        bool ok = t.kind == 0 || (t.kind == 1 && g.installed) || (t.kind == 2 && g.fav) || (t.kind == 3 && g.steam) || (t.kind == 4 && g.epic) ||
                  (t.kind == 5 && !g.steam && !g.epic) || (t.kind == 6 && HasCol(g, t.col));
        if (ok) g_bpLib.push_back(i);
    }
    if (g_bpSort == 0) std::stable_sort(g_bpLib.begin(), g_bpLib.end(), ByName);
    else if (g_bpSort == 1) std::stable_sort(g_bpLib.begin(), g_bpLib.end(), [](int a, int b) { return g_games[a].lastPlayed > g_games[b].lastPlayed; });
    else std::stable_sort(g_bpLib.begin(), g_bpLib.end(), [](int a, int b) { return g_games[a].playSec > g_games[b].playSec; });
    g_bpLibSel = 0;
    for (int k = 0; k < (int)g_bpLib.size(); k++) if (g_bpLib[k] == keep) g_bpLibSel = k;
}
static void BpFonts(bool make) {
    for (Font* f : {fBpName, fBpRow, fBpMeta, fBpBtn, fBpClock, fBpHint}) delete f;
    fBpName = fBpRow = fBpMeta = fBpBtn = fBpClock = fBpHint = nullptr;
    if (!make) return;
    FontFamily fam(g_fontName.c_str());
    fBpName  = new Font(&fam, BU(60), FontStyleBold, UnitPixel);
    fBpRow   = new Font(&fam, BU(24), FontStyleBold, UnitPixel);
    fBpMeta  = new Font(&fam, BU(22), FontStyleRegular, UnitPixel);
    fBpBtn   = new Font(&fam, BU(26), FontStyleBold, UnitPixel);
    fBpClock = new Font(&fam, BU(26), FontStyleBold, UnitPixel);
    fBpHint  = new Font(&fam, BU(19), FontStyleRegular, UnitPixel);
}
// ---- artwork: banner (kept at up to 1920 px wide), logo, and a sharp big cover, per game
static void BpArtFree(BpArt& a) { delete a.hero; delete a.logo; delete a.big; a = BpArt(); }
static BpArt& BpArtFor(int gi) {   // loads (synchronously) if needed
    BpArt& a = g_bpArt[gi];
    if (a.done) return a;
    a.done = true;
    const Game& g = g_games[gi];
    RECT cr; GetClientRect(g_hwnd, &cr);
    int bw = std::min((int)cr.right, 1920), bh = (int)(bw * cr.bottom * 0.68 / std::max(1L, cr.right));
    a.hero = WicLoad(g.hero, bw, bh, true, 0.3f);
    if (!a.hero) a.hero = WicLoad(g.header, bw / 3, bh / 3, true, 0.5f);   // drawn soft and stretched
    a.logo = WicLoad(g.logo, (int)BU(620), (int)BU(190), false);
    REAL tw, th; BpTileSize(tw, th);
    a.big = MakeCover(g_games[gi], (int)roundf(tw * 1.1f), (int)roundf(th * 1.1f));
    RoundCorners(a.big, (int)BU(8));
    g_bpArtOrder.push_back(gi);
    // keep the home games; forget the oldest others beyond a few
    int others = 0;
    for (int k = (int)g_bpArtOrder.size() - 1; k >= 0; k--) {
        int x = g_bpArtOrder[k];
        if (std::find(g_bpHome.begin(), g_bpHome.end(), x) != g_bpHome.end()) continue;
        if (++others > 8 && x != gi) { BpArtFree(g_bpArt[x]); g_bpArt.erase(x); g_bpArtOrder.erase(g_bpArtOrder.begin() + k); }
    }
    return a;
}
static void BpArtClear() { for (auto& kv : g_bpArt) BpArtFree(kv.second); g_bpArt.clear(); g_bpArtOrder.clear(); }
// the whole backdrop (theme colour + banner + shading) is composed per focused game, then copied each frame
static Bitmap* BpCompose(Bitmap* art, int W, int H, bool library, HBITMAP& hb) {
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    hb = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    Bitmap* b = hb ? new Bitmap(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)bits) : new Bitmap(W, H, PixelFormat32bppPARGB);
    Graphics g(b);
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear); g.SetPixelOffsetMode(PixelOffsetModeHalf);
    SolidBrush base(C(COL_MAIN_BOT)); g.FillRectangle(&base, 0, 0, W, H);
    REAL bgH = H * (library ? 0.5f : 0.8f);
    if (art) {
        DrawFill(g, art, RectF(0, 0, (REAL)W, bgH), 0.3f);   // cropped to fill, never stretched
        if (library) { SolidBrush veil(C(COL_MAIN_BOT, 165)); g.FillRectangle(&veil, RectF(0, 0, (REAL)W, bgH)); }   // only a tint behind the grid
    } else {   // no art: a soft accent glow
        GraphicsPath gp; RectF e(W * 0.45f, -H * 0.35f, W * 0.8f, H * 0.9f); gp.AddEllipse(e);
        PathGradientBrush pb(&gp); pb.SetCenterColor(C(COL_ACCENT, 60)); int n = 1; Color tr = C(COL_ACCENT, 0); pb.SetSurroundColors(&tr, &n);
        g.FillPath(&pb, &gp);
    }
    if (!library) {
        LinearGradientBrush lft(PointF(0, 0), PointF(W * 0.62f, 0), C(COL_MAIN_BOT, 235), C(COL_MAIN_BOT, 0)); lft.SetWrapMode(WrapModeTileFlipXY);
        g.FillRectangle(&lft, RectF(0, 0, W * 0.62f, bgH));
    }
    {   // long, soft fade into the background (ease-in curve, no visible edge)
        LinearGradientBrush bot(PointF(0, bgH * 0.3f), PointF(0, bgH + 1), C(COL_MAIN_BOT, 0), C(COL_MAIN_BOT, 255)); bot.SetWrapMode(WrapModeTileFlipXY);
        REAL f[5] = {0, 0.08f, 0.3f, 0.65f, 1}, pos[5] = {0, 0.3f, 0.6f, 0.85f, 1};
        bot.SetBlend(f, pos, 5);
        g.FillRectangle(&bot, RectF(0, bgH * 0.3f, (REAL)W, bgH * 0.7f + 1));
    }
    LinearGradientBrush top(PointF(0, 0), PointF(0, BU(130)), C(0x000000, 140), C(0x000000, 0)); top.SetWrapMode(WrapModeTileFlipXY);
    g.FillRectangle(&top, RectF(0, 0, (REAL)W, BU(130)));
    return b;
}
static void BpSetBackdrop(bool fade) {
    int gi = BpFocused();
    int key = gi + (g_bpScreen == 1 ? 1000000 : 0);
    if (key == g_bpBgFor) return;
    g_bpBgFor = key;
    RECT cr; GetClientRect(g_hwnd, &cr);
    Bitmap* art = gi >= 0 ? BpArtFor(gi).hero : nullptr;
    HBITMAP hb = nullptr;
    Bitmap* comp = BpCompose(art, cr.right, cr.bottom, g_bpScreen == 1, hb);
    BpBgFree(g_bpBgOld, g_bpBgOldH);
    if (fade) { g_bpBgOld = g_bpBg; g_bpBgOldH = g_bpBgH; } else BpBgFree(g_bpBg, g_bpBgH);
    g_bpBg = comp; g_bpBgH = hb; g_bpBgT = fade ? GetTickCount64() : 0;
    Animate(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpFocusChanged() {
    g_bpFocusT = GetTickCount64();
    int gi = BpFocused();
    bool ready = gi < 0 || (g_bpArt.count(gi) && g_bpArt[gi].done);
    SetTimer(g_hwnd, 11, ready ? 90 : 160, nullptr);   // the banner changes once the focus rests, so moving stays smooth
    Snd(SND_HOVER);
    Animate(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpOpenScreen(int scr) {
    if (scr == 1) { BpBuildTabs(); BpBuildLib(); g_bpLibY = g_bpLibYTgt = 0; }
    g_bpScreen = scr; g_bpScreenT = GetTickCount64();
    g_bpHovT = H_NONE;
    BpFocusChanged();
}
static void ToggleBigPicture() {
    if (!g_bp) {
        HCURSOR oldCur = SetCursor(LoadCursor(nullptr, IDC_WAIT));
        MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        RECT m = mi.rcMonitor;
        g_bpU = (REAL)(std::max(0.55, (m.bottom - m.top) / 1080.0));
        g_bpCount = std::max(3, std::min(30, IniInt(L"Launcher", L"BigPictureCount", 10)));
        g_bp = true; g_bpEnterT = GetTickCount64(); g_bpScreen = 0;
        g_bpPlace.length = sizeof(g_bpPlace); GetWindowPlacement(g_hwnd, &g_bpPlace);
        if (IsIconic(g_hwnd) || IsZoomed(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
        SetWindowPos(g_hwnd, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        ShowWindow(g_edit, SW_HIDE); if (GetFocus() == g_edit) SetFocus(g_hwnd);
        g_fltOpen = g_viewOpen = g_sortOpen = false;
        BpFonts(true);
        g_bpHomeSel = 0; g_bpHome.clear(); BpBuildHome();
        g_bpHomeScroll = g_bpHomeScrollTgt = 0;
        REAL tw, th; BpTileSize(tw, th);
        g_bpTileW0 = g_tileW; g_bpTileH0 = g_tileH;
        g_tileW = (int)tw; g_tileH = (int)th;   // covers are built at the exact tile size (copied, not scaled)
        InterlockedExchange(&g_coverRound, (LONG)BU(6));
        EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen);
        // load everything the home screen shows before it appears: covers, banners, logos
        for (int gi : g_bpHome) {
            Game& gm = g_games[gi];
            Bitmap* b = MakeCover(gm, g_tileW, g_tileH);
            RoundCorners(b, (int)g_coverRound);
            Bitmap* old = (Bitmap*)InterlockedExchangePointer((PVOID*)&gm.coverBmp, b);
            InterlockedExchange(&gm.bmpGen, g_gen); gm.lastUse = GetTickCount64();
            delete old;
            BpArtFor(gi);
        }
        g_bpBgFor = -2; BpSetBackdrop(false);
        SetTimer(g_hwnd, 12, 10000, nullptr);   // clock
        SetCursor(oldCur);
        Log(L"Big Picture on");
    } else {
        int gi = BpFocused();
        g_bp = false;
        KillTimer(g_hwnd, 11); KillTimer(g_hwnd, 12);
        BpBgFree(g_bpBg, g_bpBgH); BpBgFree(g_bpBgOld, g_bpBgOldH); g_bpBgFor = -2;
        BpArtClear();
        BpFonts(false);
        g_tileW = g_bpTileW0; g_tileH = g_bpTileH0; g_lastGap = -1;
        InterlockedExchange(&g_coverRound, 0);
        EnterCriticalSection(&g_cs); g_queue.clear(); LeaveCriticalSection(&g_cs); InterlockedIncrement(&g_gen);
        SetWindowPlacement(g_hwnd, &g_bpPlace);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        if (gi >= 0) g_sel = gi;
        LayoutEdit();
        Log(L"Big Picture off");
    }
    g_hovT = H_NONE; g_hovI = -1; g_bpHovT = H_NONE;
    g_pageAnimT = GetTickCount64(); Animate();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpMove(int dx, int dy) {
    if (g_bpScreen == 0) {
        if (dy) return;
        int n = (int)g_bpHome.size() + 1;   // + the Library tile
        int ns = std::max(0, std::min(n - 1, g_bpHomeSel + dx));
        if (ns == g_bpHomeSel) return;
        g_bpHomeSel = ns;
    } else {
        int n = (int)g_bpLib.size(); if (!n) return;
        int ns = g_bpLibSel;
        if (dx) ns = std::max(0, std::min(n - 1, ns + dx));
        if (dy) { int t = ns + dy * g_bpCols; if (t < 0) t = ns % g_bpCols; if (t >= n) t = (ns / g_bpCols == (n - 1) / g_bpCols) ? ns : n - 1; ns = t; }
        if (ns == g_bpLibSel) return;
        g_bpLibSel = ns;
    }
    BpFocusChanged();
}
static void BpTabStep(int d) {
    if (g_bpScreen != 1 || g_bpTabs.empty()) return;
    g_bpTab = (g_bpTab + d + (int)g_bpTabs.size()) % (int)g_bpTabs.size();
    g_bpLibSel = 0; BpBuildLib(); g_bpLibSel = 0; g_bpLibY = g_bpLibYTgt = 0; g_bpScreenT = GetTickCount64();
    BpFocusChanged();
}
static void BpSortStep() {
    if (g_bpScreen != 1) return;
    g_bpSort = (g_bpSort + 1) % 3;
    BpBuildLib(); BpFocusChanged();
    Toast(wstring(L"Sorted by ") + BP_SORTS[g_bpSort], 1500);
}
static void BpPlay() {
    int gi = BpFocused();
    if (g_bpScreen == 0 && gi < 0) { Snd(SND_CLICK); BpOpenScreen(1); return; }   // the Library tile
    if (gi < 0) return;
    if (g_games[gi].running) CloseGame(gi); else Launch(gi);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpBack() {
    Snd(SND_BACK);
    if (g_bpScreen == 1) { g_bpHomeSel = (int)g_bpHome.size(); BpOpenScreen(0); }   // back onto the Library tile
    else ToggleBigPicture();
}
static void BpFav() {
    int gi = BpFocused(); if (gi < 0) return;
    SetFav(gi, !g_games[gi].fav);
    Toast(g_games[gi].fav ? g_games[gi].name + L" added to Favorites" : g_games[gi].name + L" removed from Favorites", 2500);
    if (g_bpScreen == 1 && g_bpTabs[g_bpTab].kind == 2) BpBuildLib();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpGamePage() {
    int gi = BpFocused();
    ToggleBigPicture();
    if (gi >= 0) ShowGame(gi);
}
// options menu drawn in Big Picture style (centred panel, big rows, controller first)
struct BpMenuItem { wstring label; int id; bool checked; };
static vector<BpMenuItem> g_bpMenu; static int g_bpMenuSel = 0; static bool g_bpMenuOpen = false; static ULONGLONG g_bpMenuT = 0;
static void BpMenu() {
    g_bpMenu.clear();
    int gi = BpFocused();
    if (gi >= 0) {
        g_bpMenu.push_back({g_games[gi].running ? L"Stop game" : g_games[gi].installed ? L"Play" : L"Install", 1, false});
        g_bpMenu.push_back({g_games[gi].fav ? L"Remove from Favorites" : L"Add to Favorites", 2, false});
        g_bpMenu.push_back({L"Game page (leave Big Picture)", 3, false});
    }
    if (g_bpScreen == 1) for (int i = 0; i < 3; i++) g_bpMenu.push_back({wstring(L"Sort by ") + BP_SORTS[i], 20 + i, g_bpSort == i});
    else g_bpMenu.push_back({L"Library", 7, false});
    g_bpMenu.push_back({L"Refresh library", 4, false});
    g_bpMenu.push_back({L"Exit Big Picture", 5, false});
    g_bpMenu.push_back({L"Quit Diesel Launcher", 6, false});
    g_bpMenuSel = 0; g_bpMenuOpen = true; g_bpMenuT = GetTickCount64();
    Snd(SND_CLICK); Animate(); InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpMenuDo(int cmd) {
    g_bpMenuOpen = false;
    switch (cmd) {
    case 1: BpPlay(); break;
    case 2: BpFav(); break;
    case 3: BpGamePage(); return;
    case 4: RefreshLibrary(); BpBuildHome(); if (g_bpScreen == 1) { BpBuildTabs(); BpBuildLib(); } break;
    case 5: ToggleBigPicture(); return;
    case 6: g_quitting = true; PostMessageW(g_hwnd, WM_CLOSE, 0, 0); break;
    case 7: BpOpenScreen(1); break;
    case 20: case 21: case 22: g_bpSort = cmd - 20; BpBuildLib(); BpFocusChanged(); break;
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
static void BpMenuPaint(Graphics& g, int W, int H, ULONGLONG now, double ak) {
    float q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpMenuT) / (180.0 * ak)); q = 1 - (1 - q) * (1 - q);
    SolidBrush dim(C(0x000000, (BYTE)(150 * q))); g.FillRectangle(&dim, 0, 0, W, H);
    REAL rowH = BU(58), pw = BU(520), ph = BU(36) + rowH * g_bpMenu.size();
    RectF pr((W - pw) / 2, (H - ph) / 2 + (1 - q) * BU(24), pw, ph);
    SolidBrush pb(C(Shade(COL_MAIN_BOT, 14), (BYTE)(245 * q))); FillRound(g, &pb, pr, BU(18));
    Pen pe(C(0xffffff, (BYTE)(30 * q)), 1); GraphicsPath pp; RoundPath(pp, pr, BU(18)); g.DrawPath(&pe, &pp);
    for (int i = 0; i < (int)g_bpMenu.size(); i++) {
        RectF r(pr.X + BU(14), pr.Y + BU(18) + i * rowH, pr.Width - BU(28), rowH - BU(6));
        bool sel = i == g_bpMenuSel;
        if (sel) { SolidBrush sb(C(0xffffff, (BYTE)(235 * q))); FillRound(g, &sb, r, BU(12)); }
        DrawText(g, g_bpMenu[i].label, fBpBtn, sel ? C(COL_MAIN_BOT) : C(0xffffff, (BYTE)(220 * q)), RectF(r.X + BU(24), r.Y, r.Width - BU(80), r.Height));
        if (g_bpMenu[i].checked) {
            Pen cp(sel ? C(COL_MAIN_BOT) : C(COL_ACCENT), BU(3)); cp.SetStartCap(LineCapRound); cp.SetEndCap(LineCapRound);
            REAL cx = r.X + r.Width - BU(36), cy = r.Y + r.Height / 2;
            g.DrawLine(&cp, cx - BU(8), cy, cx - BU(2), cy + BU(6)); g.DrawLine(&cp, cx - BU(2), cy + BU(6), cx + BU(9), cy - BU(6));
        }
        AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_MENU, i);
    }
}
static bool BpStep() {   // smooth movement; true while still moving
    ULONGLONG now = GetTickCount64();
    double dt = g_bpLastStep ? std::min(0.05, (now - g_bpLastStep) / 1000.0) : 0.016; g_bpLastStep = now;
    double ak = AnimKf(AN_BP); double k = ak <= 0 ? 1 : 1 - exp(-dt / (0.075 * ak));
    bool moving = false;
    auto ease = [&](float& v, float t) { if (fabsf(t - v) < 0.5f) { v = t; return; } v += (float)((t - v) * k); moving = true; };
    ease(g_bpHomeScroll, g_bpHomeScrollTgt);
    ease(g_bpLibY, g_bpLibYTgt);
    if (now - g_bpFocusT < 220 * ak + 20 || now - g_bpBgT < 420 * ak + 20 || now - g_bpEnterT < 350 * ak + 20 || now - g_bpScreenT < 300 * ak + 20 || (g_bpMenuOpen && now - g_bpMenuT < 200 * ak + 20)) moving = true;
    return moving;
}
static void BpPill(Graphics& g, RectF r, DWORD c1, DWORD c2) {
    LinearGradientBrush pb(PointF(r.X, r.Y), PointF(r.X + r.Width, r.Y), C(c1), C(c2)); pb.SetWrapMode(WrapModeTileFlipXY);
    FillRound(g, &pb, r, r.Height / 2);
}
static void BpButtonGlyph(Graphics& g, int btn, REAL x, REAL y, REAL d) {   // A B X Y circles, 4 = menu, 5 = view, 6 LB, 7 RB
    if (btn <= 3) {
        static const DWORD col[4] = {0x5dbb2f, 0xe0433b, 0x3a8ee8, 0xf2c12e};
        static const wchar_t* let[4] = {L"A", L"B", L"X", L"Y"};
        SolidBrush b(C(col[btn])); g.FillEllipse(&b, x, y, d, d);
        DrawText(g, let[btn], fBpHint, C(0xffffff), RectF(x, y, d, d), StringAlignmentCenter);
    } else if (btn == 4 || btn == 5) {
        SolidBrush b(C(0xffffff, 55)); g.FillEllipse(&b, x, y, d, d);
        Pen lp(C(0xffffff), BU(2));
        if (btn == 4) for (int k = -1; k <= 1; k++) g.DrawLine(&lp, x + d * 0.3f, y + d / 2 + k * BU(5), x + d * 0.7f, y + d / 2 + k * BU(5));
        else { g.DrawRectangle(&lp, x + d * 0.28f, y + d * 0.3f, d * 0.3f, d * 0.26f); g.DrawRectangle(&lp, x + d * 0.42f, y + d * 0.44f, d * 0.3f, d * 0.26f); }
    } else {
        RectF r(x, y + d * 0.1f, d * 1.4f, d * 0.8f);
        SolidBrush b(C(0xffffff, 55)); FillRound(g, &b, r, BU(5));
        DrawText(g, btn == 6 ? L"LB" : L"RB", fBpHint, C(0xffffff), r, StringAlignmentCenter);
    }
}
static REAL BpGlyphW(int btn, REAL d) { return btn >= 6 ? d * 1.4f : d; }
static void BpHints(Graphics& g, int W, int H, const vector<std::tuple<int, wstring, wstring>>& items) {
    REAL x = W - BU(80), y = H - BU(62), d = BU(28);
    StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
    for (int i = (int)items.size() - 1; i >= 0; i--) {
        int btn = std::get<0>(items[i]);
        const wstring& t = g_padConnected ? std::get<1>(items[i]) : std::get<2>(items[i]);
        RectF mb; g.MeasureString(t.c_str(), -1, fBpHint, PointF(0, 0), &nsf, &mb);
        x -= mb.Width;
        DrawText(g, t, fBpHint, C(0xffffff, 190), RectF(x, y, mb.Width + BU(4), d));
        if (g_padConnected) { x -= BpGlyphW(btn, d) + BU(8); BpButtonGlyph(g, btn, x, y, d); }
        x -= BU(30);
    }
}
static void BpExitButton(Graphics& g, int W) {   // top right: a calm "leave" icon (arrow out of a frame)
    RectF ex(W - BU(124), BU(26), BU(48), BU(48));
    bool hv = g_bpHovT == H_CLOSE;
    if (hv) { SolidBrush eb(C(0xffffff, 34)); FillRound(g, &eb, ex, BU(12)); }
    Pen p(C(0xffffff, hv ? 255 : 170), BU(2.2)); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
    REAL cx = ex.X + ex.Width / 2, cy = ex.Y + ex.Height / 2;
    PointF fr[4] = {PointF(cx + BU(2), cy - BU(11)), PointF(cx - BU(11), cy - BU(11)), PointF(cx - BU(11), cy + BU(11)), PointF(cx + BU(2), cy + BU(11))};
    g.DrawLines(&p, fr, 4);
    g.DrawLine(&p, cx - BU(4), cy, cx + BU(12), cy);
    g.DrawLine(&p, cx + BU(7), cy - BU(5), cx + BU(12), cy); g.DrawLine(&p, cx + BU(7), cy + BU(5), cx + BU(12), cy);
    AddHit((int)ex.X, (int)ex.Y, (int)(ex.X + ex.Width), (int)(ex.Y + ex.Height), H_CLOSE);
}
static void BpDrawTile(Graphics& g, int gi, RectF r, float shade, bool hov) {
    r.X = roundf(r.X); r.Y = roundf(r.Y);
    Bitmap* b = Cover(gi);
    if (b) DrawCover(g, b, r, 0);   // exact size: straight copy (corners are baked in)
    else { SolidBrush ph(C(COL_PH)); FillRound(g, &ph, r, BU(6)); DrawText(g, g_games[gi].name, fBpMeta, C(COL_DIM), RectF(r.X + BU(10), r.Y, r.Width - BU(20), r.Height), StringAlignmentCenter, StringAlignmentCenter, true); }
    DrawStateBadge(g, g_games[gi], r, 0);
    DrawStatusBadge(g, g_games[gi], r);
    if (shade < 1) { SolidBrush ov(C(0x000000, (BYTE)((1 - shade) * 255))); FillRound(g, &ov, r, BU(6)); }
    if (hov) { SolidBrush hv(C(0xffffff, 30)); FillRound(g, &hv, r, BU(6)); }
}
static void BpDrawFocus(Graphics& g, int gi, RectF r, ULONGLONG now, double ak) {   // grows a little, accent frame and glow
    float q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpFocusT) / (200.0 * ak)); q = 1 - (1 - q) * (1 - q);
    REAL gw = r.Width * 0.1f * q, gh = r.Height * 0.1f * q;
    r.Inflate(gw / 2, gh / 2);
    for (int k = 4; k >= 1; k--) { SolidBrush gl(C(COL_ACCENT, (BYTE)(18 * q))); RectF gr = r; gr.Inflate(BU(3 * k), BU(3 * k)); FillRound(g, &gl, gr, BU(8 + 3 * k)); }
    SolidBrush sh(C(0x000000, 120)); RectF sr = r; sr.Offset(0, BU(10)); FillRound(g, &sh, sr, BU(8));
    auto it = g_bpArt.find(gi);
    Bitmap* b = (it != g_bpArt.end() && it->second.big) ? it->second.big : Cover(gi);
    if (it != g_bpArt.end() && b == it->second.big && q >= 1) { r.X = roundf(r.X); r.Y = roundf(r.Y); r.Width = (REAL)b->GetWidth(); r.Height = (REAL)b->GetHeight(); }
    GraphicsPath p; RoundPath(p, r, BU(8));
    if (b) { g.SetInterpolationMode(InterpolationModeBilinear); DrawCover(g, b, r, 0); }
    else { SolidBrush ph(C(COL_PH)); g.FillPath(&ph, &p); DrawText(g, g_games[gi].name, fBpMeta, C(COL_TEXT), RectF(r.X + BU(10), r.Y, r.Width - BU(20), r.Height), StringAlignmentCenter, StringAlignmentCenter, true); }
    DrawStateBadge(g, g_games[gi], r, 1);
    DrawStatusBadge(g, g_games[gi], r);
    if (g_games[gi].running) {
        RectF bd(r.X + BU(10), r.Y + BU(10), BU(100), BU(28));
        SolidBrush bb(C(0x5c9e1e, 235)); FillRound(g, &bb, bd, BU(14));
        DrawText(g, L"RUNNING", fBpHint, C(0xffffff), bd, StringAlignmentCenter);
    }
    Pen fr(C(COL_ACCENT), BU(3)); g.DrawPath(&fr, &p);
}
static void BpLibraryTile(Graphics& g, RectF r, bool focus, ULONGLONG now, double ak) {
    float q = 0;
    if (focus) { q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpFocusT) / (200.0 * ak)); q = 1 - (1 - q) * (1 - q); r.Inflate(r.Width * 0.05f * q, r.Height * 0.05f * q); }
    SolidBrush bg(C(0xffffff, focus ? 34 : 16)); FillRound(g, &bg, r, BU(8));
    GraphicsPath p; RoundPath(p, r, BU(8));
    Pen fr(focus ? C(COL_ACCENT) : C(0xffffff, 40), focus ? BU(3) : BU(1.2)); g.DrawPath(&fr, &p);
    REAL cx = r.X + r.Width / 2, cy = r.Y + r.Height * 0.42f, s = BU(14), gap = BU(6);
    SolidBrush sq(C(0xffffff, focus ? 240 : 180));
    for (int yy = 0; yy < 3; yy++) for (int xx = 0; xx < 3; xx++)
        FillRound(g, &sq, RectF(cx - s * 1.5f - gap + xx * (s + gap), cy - s * 1.5f - gap + yy * (s + gap), s, s), BU(3));
    DrawText(g, L"Library", fBpRow, C(0xffffff), RectF(r.X, cy + BU(46), r.Width, BU(34)), StringAlignmentCenter);
    int n = 0; for (auto& gm : g_games) if (BpVisible(gm)) n++;
    DrawText(g, std::to_wstring(n) + L" games", fBpHint, C(0xffffff, 150), RectF(r.X, cy + BU(80), r.Width, BU(28)), StringAlignmentCenter);
}
static void BpGameInfo(Graphics& g, int gi, REAL mx, REAL y, int W, bool buttons) {
    Game& gm = g_games[gi];
    auto it = g_bpArt.find(gi);
    Bitmap* logo = it != g_bpArt.end() ? it->second.logo : nullptr;
    if (logo) {
        REAL lw = (REAL)logo->GetWidth(), lh = (REAL)logo->GetHeight();
        REAL k = std::min(BU(560) / lw, BU(150) / lh);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.DrawImage(logo, RectF(mx, y + BU(150) - lh * k, lw * k, lh * k));
        g.SetInterpolationMode(InterpolationModeBilinear);
    } else DrawText(g, gm.name, fBpName, C(0xffffff), RectF(mx, y + BU(70), W * 0.6f, BU(80)));
    y += BU(166);
    wstring meta;
    if (gm.running) meta = L"Running now";
    else if (gm.playSec > 0) meta = FmtPlay(gm.playSec) + L" played";
    else meta = L"Never played";
    if (gm.lastPlayed > 0 && !gm.running) meta += L"   ·   Last played " + FmtDate(gm.lastPlayed);
    if (!gm.installed) meta += L"   ·   Not installed";
    if (DlBusy(gm)) meta += L"   ·   " + DlWord(gm) + (DlPct(gm).empty() ? L"" : L" " + DlPct(gm));
    DrawText(g, meta, fBpMeta, C(0xffffff, 210), RectF(mx, y, W * 0.6f, BU(34)));
    if (!buttons) return;
    y += BU(56);
    RectF pb(mx, y, BU(240), BU(62));
    bool hp = g_bpHovT == H_PLAY;
    DWORD c1, c2; const wchar_t* lbl;
    if (gm.running) { c1 = hp ? 0x3f8fe0 : 0x2f78c8; c2 = hp ? 0x2f72bf : 0x235aa0; lbl = L"STOP"; }
    else if (!gm.installed) { c1 = hp ? 0x47bfff : 0x1a9fff; c2 = hp ? 0x2a8fe0 : 0x1a6fd0; lbl = L"INSTALL"; }
    else if (g_playCol == 1) { c1 = hp ? Shade(COL_ACCENT, 25) : COL_ACCENT; c2 = hp ? COL_ACCENT : Shade(COL_ACCENT, -30); lbl = L"PLAY"; }
    else if (g_playCol == 2) { c1 = hp ? 0x47bfff : 0x1a9fff; c2 = hp ? 0x2a8fe0 : 0x1a6fd0; lbl = L"PLAY"; }
    else { c1 = hp ? 0x8ed629 : 0x75b022; c2 = hp ? 0x6aa621 : 0x588a1b; lbl = L"PLAY"; }
    BpPill(g, pb, c1, c2);
    SolidBrush wht(C(0xffffff));
    if (gm.running) g.FillRectangle(&wht, RectF(pb.X + BU(36), pb.Y + BU(23), BU(16), BU(16)));
    else if (!gm.installed) DrawDlArrow(g, pb.X + BU(44), pb.Y + pb.Height / 2, BU(11), C(0xffffff), BU(3));
    else { PointF tri[3] = {PointF(pb.X + BU(36), pb.Y + BU(19)), PointF(pb.X + BU(36), pb.Y + BU(43)), PointF(pb.X + BU(56), pb.Y + BU(31))}; g.FillPolygon(&wht, tri, 3); }
    DrawText(g, lbl, fBpBtn, C(0xffffff), RectF(pb.X + BU(70), pb.Y, pb.Width - BU(80), pb.Height));
    AddHit((int)pb.X, (int)pb.Y, (int)(pb.X + pb.Width), (int)(pb.Y + pb.Height), H_PLAY);
}
static void PaintBP(Graphics& g, int W, int H) {
    ULONGLONG now = GetTickCount64();
    double ak = AnimKf(AN_BP);
    if (g_bpBuiltN != g_games.size()) { BpBuildHome(); if (g_bpScreen == 1) { BpBuildTabs(); BpBuildLib(); } }   // library changed
    BpStep();
    // ---- backdrop, cross-faded
    float fq = ak <= 0 || !g_bpBgT ? 1.f : (float)std::min(1.0, (now - g_bpBgT) / (380.0 * ak));
    if (g_bpBg && ((int)g_bpBg->GetWidth() != W || (int)g_bpBg->GetHeight() != H)) { g_bpBgFor = -2; BpSetBackdrop(false); fq = 1; }
    if (fq >= 1 && g_bpBgOld) BpBgFree(g_bpBgOld, g_bpBgOldH);
    if (!g_bpBg) { SolidBrush base(C(COL_MAIN_BOT)); g.FillRectangle(&base, 0, 0, W, H); }
    else if (g_bpBgH && (!g_bpBgOld || g_bpBgOldH)) {   // GDI: plain copy, and a fast constant-alpha blend while changing games
        HDC dc = g.GetHDC(); HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, g_bpBgOld ? g_bpBgOldH : g_bpBgH);
        BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
        if (g_bpBgOld) {
            SelectObject(m, g_bpBgH);
            BLENDFUNCTION bf{AC_SRC_OVER, 0, (BYTE)(fq * 255), 0};
            AlphaBlend(dc, 0, 0, W, H, m, 0, 0, W, H, bf);
        }
        SelectObject(m, o); DeleteDC(m); g.ReleaseHDC(dc);
    } else OpaqueBlit(g, g_bpBg, 0, 0);
    // ---- top bar: small emblem, clock, exit
    REAL mx = BU(80);
    DrawEmblem(g, mx, BU(32), BU(34));
    {
        SYSTEMTIME t; GetLocalTime(&t); wchar_t b[16]; swprintf(b, 16, L"%02d:%02d", t.wHour, t.wMinute);
        DrawText(g, b, fBpClock, C(0xffffff, 230), RectF(W - BU(330), BU(28), BU(186), BU(44)), StringAlignmentFar);
        BpExitButton(g, W);
    }
    if (!g_toast.empty() && now < g_toastUntil) {
        RectF m; StringFormat nf; nf.SetFormatFlags(StringFormatFlagsNoWrap);
        g.MeasureString(g_toast.c_str(), -1, fBpMeta, PointF(0, 0), &nf, &m);
        RectF tr((W - m.Width - BU(48)) / 2, BU(28), m.Width + BU(48), BU(44));
        SolidBrush tb(C(COL_ACCENT, 200)); FillRound(g, &tb, tr, tr.Height / 2);
        DrawText(g, g_toast, fBpMeta, C(0xffffff), tr, StringAlignmentCenter);
    }
    REAL tw, th; BpTileSize(tw, th);
    REAL gap = BU(26), px = tw + gap;
    float sq = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpScreenT) / (300.0 * ak)); sq = 1 - (1 - sq) * (1 - sq);
    REAL slide = (1 - sq) * BU(40);
    int gi = BpFocused();
    if (g_bpScreen == 0) {
        // ---- home: focused game, then one row
        if (gi >= 0) BpGameInfo(g, gi, mx, BU(150), W, true);
        else {   // Library tile focused
            DrawText(g, L"Library", fBpName, C(0xffffff), RectF(mx, BU(220), W * 0.6f, BU(80)));
            int n = 0; for (auto& gm : g_games) if (BpVisible(gm)) n++;
            DrawText(g, std::to_wstring(n) + L" games  ·  filters, collections and sorting", fBpMeta, C(0xffffff, 200), RectF(mx, BU(316), W * 0.6f, BU(34)));
        }
        REAL rowY = std::max(BU(600), H * 0.56f);
        if (rowY + th + BU(110) > H) rowY = H - th - BU(110);
        int n = (int)g_bpHome.size() + 1;
        REAL availW = W - mx * 2;
        float maxS = std::max(0.f, n * px - gap - availW);
        g_bpHomeScrollTgt = std::max(0.f, std::min(maxS, (float)((g_bpHomeSel - 1) * px)));
        DrawText(g, g_bpHome.empty() ? L"" : (g_bpHome.size() && g_games[g_bpHome[0]].lastPlayed > 0 ? L"Continue playing" : L"Your games"), fBpRow, C(0xffffff, 200),
                 RectF(mx, rowY - BU(64) + slide, W * 0.5f, BU(36)), StringAlignmentNear, StringAlignmentNear);
        RectF focusR; bool haveFocus = false;
        for (int k = 0; k < n; k++) {
            RectF r(mx + k * px - g_bpHomeScroll, rowY + slide, tw, th);
            if (r.X > W || r.X + r.Width < 0) continue;
            bool f = k == g_bpHomeSel;
            if (k == n - 1) { BpLibraryTile(g, r, f, now, ak); AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_TILE, k); continue; }
            if (f) { focusR = r; haveFocus = true; }
            else BpDrawTile(g, g_bpHome[k], r, 0.8f, g_bpHovT == H_TILE && g_bpHovIdx == k);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_TILE, k);
        }
        if (haveFocus) BpDrawFocus(g, g_bpHome[g_bpHomeSel], focusR, now, ak);
        bool run = gi >= 0 && g_games[gi].running;
        BpHints(g, W, H, {{0, gi < 0 ? L"Open" : run ? L"Stop" : L"Play", gi < 0 ? L"Enter  Open" : run ? L"Enter  Stop" : L"Enter  Play"},
                          {4, L"Options", L"M  Options"}, {1, L"Exit", L"Esc  Exit"}});
    } else {
        // ---- library: tabs, focused game line, grid
        REAL ty = BU(30);   // the filter tabs sit in the top bar, next to the emblem (compact)
        StringFormat nsf; nsf.SetFormatFlags(StringFormatFlagsNoWrap);
        REAL x = mx + BU(60);
        if (g_padConnected) { BpButtonGlyph(g, 6, x, ty + BU(6), BU(28)); x += BU(50); }
        for (int i = 0; i < (int)g_bpTabs.size(); i++) {
            RectF mb; g.MeasureString(g_bpTabs[i].label.c_str(), -1, fBpMeta, PointF(0, 0), &nsf, &mb);
            RectF r(x, ty, mb.Width + BU(32), BU(40));
            if (r.X + r.Width > W - BU(400)) break;
            bool on = i == g_bpTab, hv = g_bpHovT == H_TAB && g_bpHovIdx == i;
            if (on) { SolidBrush b(C(0xffffff, 235)); FillRound(g, &b, r, r.Height / 2); }
            else if (hv) { SolidBrush b(C(0xffffff, 30)); FillRound(g, &b, r, r.Height / 2); }
            DrawText(g, g_bpTabs[i].label, fBpMeta, on ? C(COL_MAIN_BOT) : C(0xffffff, 200), r, StringAlignmentCenter);
            AddHit((int)r.X, (int)r.Y, (int)(r.X + r.Width), (int)(r.Y + r.Height), H_TAB, i);
            x += r.Width + BU(8);
        }
        if (g_padConnected) BpButtonGlyph(g, 7, x + BU(6), ty + BU(6), BU(28));
        // focused game: name and facts
        if (gi >= 0) {
            Game& gm = g_games[gi];
            wstring meta = gm.running ? L"Running now" : gm.playSec > 0 ? FmtPlay(gm.playSec) + L" played" : L"Never played";
            if (gm.lastPlayed > 0 && !gm.running) meta += L"   ·   Last played " + FmtDate(gm.lastPlayed);
            if (!gm.installed) meta += L"   ·   Not installed";
            RectF nb; g.MeasureString(gm.name.c_str(), -1, fBpRow, PointF(0, 0), &nsf, &nb);   // one line: name, then the facts
            REAL nw = std::min(nb.Width + BU(4), W * 0.55f);
            DrawText(g, gm.name, fBpRow, C(0xffffff), RectF(mx, BU(92), nw, BU(34)));
            DrawText(g, L"   " + meta, fBpHint, C(0xffffff, 170), RectF(mx + nw, BU(95), W - mx * 2 - nw, BU(30)));
        } else DrawText(g, L"No games here", fBpRow, C(0xffffff, 180), RectF(mx, BU(92), W - mx * 2, BU(34)));
        // grid
        REAL gridTop = BU(160), gridBot = H - BU(90);
        g_bpCols = std::max(1, (int)((W - mx * 2 + gap) / px));
        REAL gx = (W - (g_bpCols * px - gap)) / 2;
        REAL rowH = th + BU(34);
        int n = (int)g_bpLib.size(), rows = (n + g_bpCols - 1) / g_bpCols;
        int fr = g_bpLibSel / g_bpCols;
        REAL viewH = gridBot - gridTop;
        float maxY = std::max(0.f, rows * rowH - viewH + BU(90));   // room under the last row: the focused cover grows and the fade sits there
        float want = g_bpLibYTgt;
        if (fr * rowH < want + BU(20)) want = fr * rowH - BU(20);
        if (fr * rowH + th + BU(90) > want + viewH) want = fr * rowH + th + BU(90) - viewH;
        g_bpLibYTgt = std::max(0.f, std::min(maxY, want));
        g.SetClip(RectF(0, gridTop - BU(26), (REAL)W, gridBot - gridTop + BU(26)));
        RectF focusR; bool haveFocus = false;
        int r0 = std::max(0, (int)((g_bpLibY - BU(40)) / rowH)), r1 = std::min(rows - 1, (int)((g_bpLibY + viewH) / rowH) + 1);
        for (int rr = r0; rr <= r1; rr++) for (int c = 0; c < g_bpCols; c++) {
            int k = rr * g_bpCols + c; if (k >= n) break;
            RectF r(gx + c * px, gridTop + BU(16) + rr * rowH - g_bpLibY + slide, tw, th);
            if (k == g_bpLibSel) { focusR = r; haveFocus = true; }
            else BpDrawTile(g, g_bpLib[k], r, 0.86f, g_bpHovT == H_TILE && g_bpHovIdx == k);
            if (r.Y + r.Height > gridTop - BU(20) && r.Y < gridBot) AddHit((int)r.X, (int)std::max(r.Y, gridTop - BU(20)), (int)(r.X + r.Width), (int)std::min(r.Y + r.Height, gridBot), H_TILE, k);
        }
        if (haveFocus) BpDrawFocus(g, g_bpLib[g_bpLibSel], focusR, now, ak);
        g.ResetClip();
        {   // fade at the edges of the grid
            LinearGradientBrush tf(PointF(0, gridTop - BU(26)), PointF(0, gridTop + BU(4)), C(COL_MAIN_BOT, 255), C(COL_MAIN_BOT, 0)); tf.SetWrapMode(WrapModeTileFlipXY);
            if (g_bpLibY > 1) g.FillRectangle(&tf, RectF(0, gridTop - BU(26), (REAL)W, BU(30)));
            LinearGradientBrush bf(PointF(0, gridBot - BU(70)), PointF(0, gridBot + 1), C(COL_MAIN_BOT, 0), C(COL_MAIN_BOT, 170)); bf.SetWrapMode(WrapModeTileFlipXY);
            if (g_bpLibY < maxY - 1) g.FillRectangle(&bf, RectF(0, gridBot - BU(70), (REAL)W, BU(71)));
        }
        bool run = gi >= 0 && g_games[gi].running;
        wstring srt = wstring(L"Sort: ") + BP_SORTS[g_bpSort];
        BpHints(g, W, H, {{5, srt, L"S  " + srt}, {0, run ? L"Stop" : L"Play", run ? L"Enter  Stop" : L"Enter  Play"}, {3, L"Favorite", L"F  Favorite"},
                          {4, L"Options", L"M  Options"}, {1, L"Back", L"Esc  Back"}});
        if (!g_padConnected) DrawText(g, L"Tab  switch filter", fBpHint, C(0xffffff, 120), RectF(mx, H - BU(62), W * 0.3f, BU(28)));
    }
    if (g_bpMenuOpen) BpMenuPaint(g, W, H, now, ak);
    {   // fade in when entering
        float q = ak <= 0 ? 1.f : (float)std::min(1.0, (now - g_bpEnterT) / (350.0 * ak));
        if (q < 1) { SolidBrush f(C(0x000000, (BYTE)(255 * (1 - q)))); g.FillRectangle(&f, 0, 0, W, H); }
    }
    if (BpStep()) { g_fading = true; Animate(); }
}
static void BpPad(int fdir, WORD pressed, bool lt, bool rt) {
    if (g_bpMenuOpen) {
        int n = (int)g_bpMenu.size();
        if (fdir == 1) { g_bpMenuSel = (g_bpMenuSel + n - 1) % n; Snd(SND_HOVER); }
        if (fdir == 2) { g_bpMenuSel = (g_bpMenuSel + 1) % n; Snd(SND_HOVER); }
        if (pressed & 0x1000) { Snd(SND_CLICK); BpMenuDo(g_bpMenu[g_bpMenuSel].id); return; }
        if (pressed & (0x2000 | 0x0010)) { g_bpMenuOpen = false; Snd(SND_BACK); }
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (fdir == 1) BpMove(0, -1); else if (fdir == 2) BpMove(0, 1); else if (fdir == 3) BpMove(-1, 0); else if (fdir == 4) BpMove(1, 0);
    if (pressed & 0x1000) { BpPlay(); return; }
    if (pressed & 0x2000) { BpBack(); return; }
    if (pressed & 0x4000) { BpGamePage(); return; }
    if (pressed & 0x8000) BpFav();
    if (g_bpScreen == 1) {
        if (pressed & 0x0100) BpTabStep(-1);
        if (pressed & 0x0200) BpTabStep(1);
        if (pressed & 0x0020) BpSortStep();
        if (lt) BpMove(0, -3);
        if (rt) BpMove(0, 3);
    } else {
        if (pressed & 0x0100) BpMove(-5, 0);
        if (pressed & 0x0200) BpMove(5, 0);
    }
    if (pressed & 0x0010) BpMenu();
}
static void BpClickTile(int k, bool dbl) {
    if (g_bpScreen == 0) {
        if (k == g_bpHomeSel || dbl) { g_bpHomeSel = k; BpPlay(); }
        else { g_bpHomeSel = k; BpFocusChanged(); }
    } else {
        if (k < 0 || k >= (int)g_bpLib.size()) return;
        if (k == g_bpLibSel || dbl) { g_bpLibSel = k; BpPlay(); }
        else { g_bpLibSel = k; BpFocusChanged(); }
    }
}
// mouse / keyboard while Big Picture is on; returns true when handled
static bool BpMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT& res) {
    res = 0;
    switch (msg) {
    case WM_NCHITTEST: res = HTCLIENT; return true;
    case WM_SETCURSOR:
        if (LOWORD(lp) != HTCLIENT) return false;
        SetCursor(g_padActive ? nullptr : LoadCursor(nullptr, g_bpHovT != H_NONE ? IDC_HAND : IDC_ARROW)); res = TRUE; return true;
    case WM_MOUSEMOVE: {
        POINT mp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (mp.x == g_lastMouse.x && mp.y == g_lastMouse.y) return true;
        if (g_padActive && g_lastMouse.x >= 0) g_padActive = false;
        g_lastMouse = mp;
        Hit* h = HitAt(mp.x, mp.y);
        HitType t = h ? h->t : H_NONE; int i = h ? h->idx : -1;
        if (g_bpMenuOpen && t == H_MENU && i != g_bpMenuSel) { g_bpMenuSel = i; InvalidateRect(hwnd, nullptr, FALSE); }
        if (t != g_bpHovT || i != g_bpHovIdx) { g_bpHovT = t; g_bpHovIdx = i; InvalidateRect(hwnd, nullptr, FALSE); }
        TRACKMOUSEEVENT tm{sizeof(tm), TME_LEAVE, hwnd, 0}; TrackMouseEvent(&tm);
        return true;
    }
    case WM_MOUSELEAVE: g_bpHovT = H_NONE; g_bpHovIdx = -1; InvalidateRect(hwnd, nullptr, FALSE); return true;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        SetFocus(hwnd);
        Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (g_bpMenuOpen) {   // click a row, or outside to close
            if (h && h->t == H_MENU && h->idx >= 0 && h->idx < (int)g_bpMenu.size()) { Snd(SND_CLICK); BpMenuDo(g_bpMenu[h->idx].id); }
            else { g_bpMenuOpen = false; InvalidateRect(hwnd, nullptr, FALSE); }
            return true;
        }
        if (!h) return true;
        switch (h->t) {
        case H_CLOSE: ToggleBigPicture(); break;
        case H_PLAY: BpPlay(); break;
        case H_BROWSE: BpMenu(); break;
        case H_TAB: if (h->idx != g_bpTab) BpTabStep(h->idx - g_bpTab); break;
        case H_SORT: BpSortStep(); break;
        case H_TILE: BpClickTile(h->idx, msg == WM_LBUTTONDBLCLK); break;
        default: break;
        }
        return true;
    }
    case WM_RBUTTONUP: {
        if (g_bpMenuOpen) { g_bpMenuOpen = false; InvalidateRect(hwnd, nullptr, FALSE); return true; }
        Hit* h = HitAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (h && h->t == H_TILE) {
            if (g_bpScreen == 0 && h->idx != g_bpHomeSel) { g_bpHomeSel = h->idx; BpFocusChanged(); }
            if (g_bpScreen == 1 && h->idx != g_bpLibSel) { g_bpLibSel = h->idx; BpFocusChanged(); }
        }
        BpMenu(); return true;
    }
    case WM_XBUTTONUP: if (GET_XBUTTON_WPARAM(wp) == XBUTTON1) BpBack(); res = TRUE; return true;
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1;
        if (g_bpMenuOpen) { int n = (int)g_bpMenu.size(); g_bpMenuSel = (g_bpMenuSel + n + d) % n; InvalidateRect(hwnd, nullptr, FALSE); return true; }
        if (g_bpScreen == 0) BpMove(d, 0); else BpMove(0, d);
        return true;
    }
    case WM_MOUSEHWHEEL: BpMove(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1 : -1, 0); return true;
    case WM_KEYDOWN:
        if (g_bpMenuOpen) {
            int n = (int)g_bpMenu.size();
            if (wp == VK_UP) g_bpMenuSel = (g_bpMenuSel + n - 1) % n;
            else if (wp == VK_DOWN) g_bpMenuSel = (g_bpMenuSel + 1) % n;
            else if (wp == VK_RETURN || wp == VK_SPACE) { BpMenuDo(g_bpMenu[g_bpMenuSel].id); return true; }
            else if (wp == VK_ESCAPE || wp == VK_BACK || wp == 'M' || wp == VK_APPS) g_bpMenuOpen = false;
            InvalidateRect(hwnd, nullptr, FALSE); return true;
        }
        switch (wp) {
        case VK_LEFT: BpMove(-1, 0); break; case VK_RIGHT: BpMove(1, 0); break;
        case VK_UP: BpMove(0, -1); break; case VK_DOWN: BpMove(0, 1); break;
        case VK_PRIOR: if (g_bpScreen == 1) BpMove(0, -3); else BpMove(-5, 0); break;
        case VK_NEXT: if (g_bpScreen == 1) BpMove(0, 3); else BpMove(5, 0); break;
        case VK_HOME: if (g_bpScreen == 1) g_bpLibSel = 0; else g_bpHomeSel = 0; BpFocusChanged(); break;
        case VK_END: if (g_bpScreen == 1) g_bpLibSel = std::max(0, (int)g_bpLib.size() - 1); else g_bpHomeSel = (int)g_bpHome.size(); BpFocusChanged(); break;
        case VK_RETURN: case VK_SPACE: BpPlay(); break;
        case VK_TAB: BpTabStep(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); break;
        case 'S': BpSortStep(); break;
        case 'L': if (g_bpScreen == 0) BpOpenScreen(1); break;
        case 'F': BpFav(); break;
        case 'I': BpGamePage(); break;
        case 'M': case VK_APPS: BpMenu(); break;
        case VK_ESCAPE: case VK_BACK: BpBack(); break;
        case VK_F11: Snd(SND_BACK); ToggleBigPicture(); break;
        case VK_F5: RefreshLibrary(); BpBuildHome(); if (g_bpScreen == 1) { BpBuildTabs(); BpBuildLib(); } InvalidateRect(hwnd, nullptr, FALSE); break;
        }
        return true;
    case WM_CHAR: case WM_SYSCHAR: return true;
    case WM_SIZE: InvalidateRect(hwnd, nullptr, FALSE); return true;   // no search box layout
    case WM_TIMER:
        if (wp == 11) { KillTimer(hwnd, 11); BpSetBackdrop(true); return true; }
        if (wp == 12) { InvalidateRect(hwnd, nullptr, FALSE); return true; }
        return false;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_XBUTTONDOWN: res = TRUE; return true;
    }
    return false;
}
// ---- global shortcut that brings the launcher up from anywhere (also over a running game)
static void HotkeyPressed() {
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    bool front = pid == GetCurrentProcessId() && IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
    if (front && !(g_hotkeyBp && !g_bp)) {   // already in front: the shortcut hides it again
        if (g_trayMin) ToTray(); else ShowWindow(g_hwnd, SW_MINIMIZE);
        return;
    }
    FromTray();
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    // a full-screen game owns the foreground: briefly go topmost so Windows lets us in front
    SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(g_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(g_hwnd); SetFocus(g_hwnd);
    if (g_hotkeyBp && !g_bp) ToggleBigPicture();
}
static int KeyGame() {   // the game a shortcut acts on: open page, cover under the mouse / controller focus, or the one selected
    if (g_detail && g_sel >= 0) return g_sel;
    if ((g_hovT == H_TILE || g_hovT == H_SIDE) && g_hovI >= 0 && g_hovI < (int)g_games.size()) return g_hovI;
    if (g_selSet.size() == 1) return *g_selSet.begin();
    return -1;
}
static bool RunShortcut(WPARAM wp) {
    BYTE mods = (GetKeyState(VK_CONTROL) < 0 ? 1 : 0) | (GetKeyState(VK_SHIFT) < 0 ? 2 : 0) | (GetKeyState(VK_MENU) < 0 ? 4 : 0);
    WORD vk = (WORD)wp;
    if (vk == VK_ADD) vk = VK_OEM_PLUS; else if (vk == VK_SUBTRACT) vk = VK_OEM_MINUS;   // number pad + / - count too
    int a = -1;
    for (int i = 0; i < KEY_COUNT; i++) if (g_keys[i].key && g_keys[i].key == vk && g_keys[i].mods == mods) { a = i; break; }
    if (a < 0) return false;
    wstring id = g_keys[a].id; int gi = KeyGame();
    if (id == L"BigPicture") ToggleBigPicture();
    else if (id == L"Refresh") RefreshLibrary();
    else if (id == L"Search") { if (g_detail) ShowLibrary(); SetFocus(g_edit); SendMessageW(g_edit, EM_SETSEL, 0, -1); }
    else if (id == L"Settings") SettingsWindow(-1);
    else if (id == L"Customize") { if (gi >= 0) CustomizeWindow(gi); else return false; }
    else if (id == L"Favorite") { if (gi >= 0) { SetFav(gi, !g_games[gi].fav); Toast(g_games[gi].name + (g_games[gi].fav ? L" added to Favorites" : L" removed from Favorites"), 2500); } else return false; }
    else if (id == L"Hide") HideKey();
    else if (id == L"AddGame") AddGameDialog();
    else if (id == L"Random") {
        vector<int> v; for (int i : g_view) if (g_games[i].installed) v.push_back(i);
        if (v.empty()) v = g_view;
        if (!v.empty()) ShowGame(v[GetTickCount64() % v.size()]);
    }
    else if (id == L"Undo") DoUndo();
    else if (id == L"Sidebar") ToggleSidebar();
    else if (id == L"Bigger") SetPerRow(g_perRow - 1);
    else if (id == L"Smaller") SetPerRow(g_perRow + 1);
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return true;
}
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
