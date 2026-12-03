// Diesel Launcher - Vortex import
// Part of the unity build in ../DieselLauncher.cpp (not compiled on its own).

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
