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
