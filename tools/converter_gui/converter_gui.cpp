// L4D2VitaConverter: the converter window for Windows. It runs the converter tools that sit
// beside it (mapconv, sndconv, pcfconv, chrconv, hudconv, gamefile) over the user's own Left 4
// Dead 2 install and writes the folder to copy to ux0:data/ on the Vita:
//
//   <output>/l4d2vita/maps, textures, sound, particles, characters, weapons, fonts, scripts, ...
//
// The game folder and the output folder can be typed, picked with Browse, or dragged onto the
// window (or onto the program's icon). The game folder is found through Steam when it can be.
// Win32 only, no other libraries.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

namespace {

enum : int {
    kIdGameEdit = 100, kIdGameBrowse, kIdOutEdit, kIdOutBrowse, kIdMaps, kIdAll, kIdNone, kIdConvert, kIdOpen,
    kIdLog, kIdProgress, kIdStatus,
};
constexpr UINT kMsgLog = WM_APP + 1, kMsgStep = WM_APP + 2, kMsgDone = WM_APP + 3;

// [Ours] the maps the Vita has been tried with; ticked by default.
const wchar_t* const kTested[] = {L"c1m1_hotel"};

HWND g_wnd, g_game, g_out, g_maps, g_log, g_progress, g_status, g_convert, g_open, g_all, g_none, g_game_btn, g_out_btn;
HFONT g_font;
std::wstring g_exe_dir;
std::thread g_worker;
std::atomic<bool> g_running{false}, g_cancel{false};
std::atomic<HANDLE> g_child{nullptr};

bool file_exists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
bool dir_exists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
std::wstring trim_slash(std::wstring p) {
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    return p;
}
std::wstring get_text(HWND h) {
    std::wstring s(static_cast<size_t>(GetWindowTextLengthW(h)) + 1, L'\0');
    GetWindowTextW(h, &s[0], static_cast<int>(s.size()));
    s.resize(wcslen(s.c_str()));
    return trim_slash(s);
}

// The install root (the folder holding left4dead2\gameinfo.txt) for a folder the user gave:
// the root itself, its left4dead2 folder, or empty if neither.
std::wstring game_root(std::wstring p) {
    p = trim_slash(p);
    if (file_exists(p + L"\\left4dead2\\gameinfo.txt")) return p;
    if (file_exists(p + L"\\gameinfo.txt")) {
        const size_t s = p.find_last_of(L"\\/");
        if (s != std::wstring::npos && file_exists(p.substr(0, s) + L"\\left4dead2\\gameinfo.txt")) return p.substr(0, s);
    }
    return L"";
}

// Steam: HKCU\Software\Valve\Steam SteamPath, then every library in libraryfolders.vdf.
std::wstring find_steam_install() {
    wchar_t buf[MAX_PATH];
    DWORD size = sizeof buf;
    std::vector<std::wstring> libs;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) {
        std::wstring steam = buf;
        for (wchar_t& c : steam) if (c == L'/') c = L'\\';
        libs.push_back(steam);
        HANDLE f = CreateFileW((steam + L"\\steamapps\\libraryfolders.vdf").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            std::string text;
            char chunk[4096];
            DWORD got = 0;
            while (ReadFile(f, chunk, sizeof chunk, &got, nullptr) && got) text.append(chunk, got);
            CloseHandle(f);
            // Lines like:  "path"		"G:\\SteamLibrary"
            for (size_t at = text.find("\"path\""); at != std::string::npos; at = text.find("\"path\"", at + 6)) {
                const size_t q0 = text.find('"', at + 6), q1 = q0 == std::string::npos ? q0 : text.find('"', q0 + 1);
                if (q1 == std::string::npos) break;
                std::string v;
                for (size_t i = q0 + 1; i < q1; ++i) {
                    if (text[i] == '\\' && i + 1 < q1 && text[i + 1] == '\\') ++i;
                    v += text[i];
                }
                const int n = MultiByteToWideChar(CP_UTF8, 0, v.data(), static_cast<int>(v.size()), nullptr, 0);
                std::wstring w(static_cast<size_t>(n), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, v.data(), static_cast<int>(v.size()), &w[0], n);
                libs.push_back(w);
            }
        }
    }
    libs.push_back(L"C:\\Program Files (x86)\\Steam");
    for (const std::wstring& l : libs) {
        const std::wstring g = l + L"\\steamapps\\common\\Left 4 Dead 2";
        if (!game_root(g).empty()) return g;
    }
    return L"";
}

void post_log(const std::wstring& line) { PostMessageW(g_wnd, kMsgLog, 0, reinterpret_cast<LPARAM>(new std::wstring(line))); }

void append_log(const std::wstring& line) {
    const int n = GetWindowTextLengthW(g_log);
    if (n > 4000000) {  // keep the box small: drop the older half
        SendMessageW(g_log, EM_SETSEL, 0, n / 2);
        SendMessageW(g_log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
    }
    const int end = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, end, end);
    const std::wstring s = line + L"\r\n";
    SendMessageW(g_log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(s.c_str()));
}

std::wstring quote(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring q = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++slashes; q += c; continue; }
        if (c == L'"') q.append(slashes + 1, L'\\');
        slashes = 0;
        q += c;
    }
    q.append(slashes, L'\\');
    return q + L"\"";
}

// Runs one converter, passing its output to the log line by line. Returns its exit code (-1:
// could not start, -2: cancelled).
int run(const std::wstring& tool, const std::vector<std::wstring>& args) {
    const std::wstring exe = g_exe_dir + L"\\" + tool + L".exe";
    if (!file_exists(exe)) {
        post_log(L"error: " + exe + L" is missing. Keep the converter programs in the same folder as this one.");
        return -1;
    }
    std::wstring cmd = quote(exe);
    for (const std::wstring& a : args) cmd += L" " + quote(a);
    post_log(L"> " + tool + (cmd.size() > exe.size() + 2 ? cmd.substr(quote(exe).size()) : L""));

    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> line(cmd.begin(), cmd.end());
    line.push_back(0);
    const BOOL ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                                   nullptr, g_exe_dir.c_str(), &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        post_log(L"error: could not start " + exe);
        return -1;
    }
    g_child = pi.hProcess;
    std::string pending;
    char buf[4096];
    DWORD got = 0;
    auto flush = [&](bool all) {
        if (all && !pending.empty() && pending.back() != '\n') pending += '\n';
        size_t start = 0;
        for (size_t nl; (nl = pending.find('\n', start)) != std::string::npos; start = nl + 1) {
            std::string l = pending.substr(start, nl - start);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            const int n = MultiByteToWideChar(CP_ACP, 0, l.data(), static_cast<int>(l.size()), nullptr, 0);
            std::wstring w(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_ACP, 0, l.data(), static_cast<int>(l.size()), &w[0], n);
            post_log(L"  " + w);
        }
        pending.erase(0, start);
    };
    while (ReadFile(rd, buf, sizeof buf, &got, nullptr) && got) {
        pending.append(buf, got);
        flush(false);
    }
    flush(true);
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    g_child = nullptr;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (g_cancel) return -2;
    return static_cast<int>(code);
}

struct Job {
    std::wstring game, out;
    std::vector<std::wstring> maps;
};

// The steps, in the order the files depend on nothing else (each tool reads the game only).
void convert(Job job) {
    const std::wstring& G = job.game;
    const std::wstring O = job.out + L"\\l4d2vita";
    CreateDirectoryW(job.out.c_str(), nullptr);
    CreateDirectoryW(O.c_str(), nullptr);
    struct Step {
        std::wstring title, tool;
        std::vector<std::wstring> args;
    };
    std::vector<Step> steps;
    for (const std::wstring& m : job.maps) steps.push_back({L"Map " + m, L"mapconv", {m, L"--game-dir", G, L"-o", O}});
    std::vector<std::wstring> snd = {L"--game-dir", G, L"-o", O}, pcf = snd;
    for (const std::wstring& m : job.maps) {
        snd.insert(snd.end(), {L"--map", m});
        pcf.insert(pcf.end(), {L"--map", m});
    }
    steps.push_back({L"Sounds and music", L"sndconv", snd});
    steps.push_back({L"Particle effects", L"pcfconv", pcf});
    steps.push_back({L"Infected", L"chrconv",
                     {L"--game", G, L"--out", O, L"models/infected/common_male_tshirt_cargos.mdl",
                      L"models/infected/common_female_tshirt_skirt.mdl", L"models/infected/hunter.mdl"}});
    steps.push_back({L"Pistol and arms", L"chrconv",
                     {L"--game", G, L"--out", O, L"--dir", L"weapons", L"models/v_models/v_pistolA.mdl",
                      L"models/weapons/arms/v_arms_gambler_new.mdl"}});
    steps.push_back({L"HUD fonts and icons", L"hudconv", {L"--game-dir", G, L"-o", O}});
    steps.push_back({L"Game text and scripts", L"gamefile",
                     {L"--game-dir", G, L"-o", O, L"scripts/instructor_lessons.txt", L"resource/left4dead2_english.txt",
                      L"scripts/weapon_pistol.txt"}});

    const DWORD t0 = GetTickCount();
    int failed = 0;
    for (size_t i = 0; i < steps.size() && !g_cancel; ++i) {
        PostMessageW(g_wnd, kMsgStep, static_cast<WPARAM>(i), static_cast<LPARAM>(steps.size()));
        post_log(L"");
        post_log(L"[" + std::to_wstring(i + 1) + L"/" + std::to_wstring(steps.size()) + L"] " + steps[i].title);
        const int code = run(steps[i].tool, steps[i].args);
        if (code == -2) break;
        if (code != 0) {
            ++failed;
            post_log(L"!! " + steps[i].title + L" failed (exit code " + std::to_wstring(code) + L")");
        }
    }
    const DWORD secs = (GetTickCount() - t0) / 1000;
    post_log(L"");
    if (g_cancel) post_log(L"Cancelled.");
    else if (failed) post_log(L"Finished with " + std::to_wstring(failed) + L" failed step(s); see the lines marked !! above.");
    else
        post_log(L"Done in " + std::to_wstring(secs / 60) + L" min " + std::to_wstring(secs % 60) + L" s. Copy the folder " + O +
                 L" to ux0:data\\ on your Vita (VitaShell: FTP or USB), so it becomes ux0:data\\l4d2vita.");
    PostMessageW(g_wnd, kMsgDone, failed || g_cancel ? 0 : 1, static_cast<LPARAM>(steps.size()));
}

// The install's maps (mapconv --list-maps), ticking the tested ones.
void fill_maps() {
    ListView_DeleteAllItems(g_maps);
    const std::wstring root = game_root(get_text(g_game));
    if (root.empty()) {
        SetWindowTextW(g_status, L"Pick the Left 4 Dead 2 folder (the one holding left4dead2.exe).");
        return;
    }
    const std::wstring exe = g_exe_dir + L"\\mapconv.exe";
    std::wstring cmd = quote(exe) + L" --list-maps --game-dir " + quote(root);
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!file_exists(exe) || !CreatePipe(&rd, &wr, &sa, 0)) {
        SetWindowTextW(g_status, L"mapconv.exe is missing next to this program.");
        return;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> line(cmd.begin(), cmd.end());
    line.push_back(0);
    const BOOL ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, g_exe_dir.c_str(), &si, &pi);
    CloseHandle(wr);
    std::string text;
    if (ok) {
        char buf[4096];
        DWORD got = 0;
        while (ReadFile(rd, buf, sizeof buf, &got, nullptr) && got) text.append(buf, got);
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(rd);
    int row = 0;
    size_t start = 0;
    for (size_t nl; (nl = text.find('\n', start)) != std::string::npos; start = nl + 1) {
        std::string n = text.substr(start, nl - start);
        if (!n.empty() && n.back() == '\r') n.pop_back();
        if (n.empty() || n.find(' ') != std::string::npos) continue;
        std::wstring w(n.begin(), n.end());
        LVITEMW it = {};
        it.mask = LVIF_TEXT;
        it.iItem = row;
        it.pszText = &w[0];
        ListView_InsertItem(g_maps, &it);
        for (const wchar_t* t : kTested)
            if (w == t) ListView_SetCheckState(g_maps, row, TRUE);
        ++row;
    }
    SetWindowTextW(g_status, row ? (std::to_wstring(row) + L" maps found. c1m1_hotel is the map the Vita build is tested with; others may not fit in memory yet.").c_str()
                                 : L"No maps found in that folder.");
}

std::wstring browse(const wchar_t* title, const std::wstring& start) {
    std::wstring result;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return result;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(title);
    IShellItem* folder = nullptr;
    if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dlg->SetFolder(folder);
        folder->Release();
    }
    if (SUCCEEDED(dlg->Show(g_wnd))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                result = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
    return result;
}

// A folder dropped on the window or given on the command line: the game if it is one, else
// the output folder.
void take_folder(const std::wstring& p) {
    if (!dir_exists(p)) return;
    const std::wstring root = game_root(p);
    if (!root.empty()) {
        SetWindowTextW(g_game, root.c_str());
        fill_maps();
    } else {
        SetWindowTextW(g_out, trim_slash(p).c_str());
    }
}

void set_busy(bool busy) {
    for (HWND h : {g_game, g_out, g_maps, g_all, g_none, g_game_btn, g_out_btn}) EnableWindow(h, !busy);
    SetWindowTextW(g_convert, busy ? L"Cancel" : L"Convert");
}

void start() {
    Job job;
    job.game = game_root(get_text(g_game));
    job.out = get_text(g_out);
    if (job.game.empty()) {
        MessageBoxW(g_wnd, L"That is not a Left 4 Dead 2 folder: it should hold left4dead2\\gameinfo.txt.", L"Left 4 Dead 2 Vita Converter", MB_ICONWARNING);
        return;
    }
    if (job.out.empty()) {
        MessageBoxW(g_wnd, L"Pick an output folder.", L"Left 4 Dead 2 Vita Converter", MB_ICONWARNING);
        return;
    }
    const int n = ListView_GetItemCount(g_maps);
    for (int i = 0; i < n; ++i)
        if (ListView_GetCheckState(g_maps, i)) {
            wchar_t name[128];
            ListView_GetItemText(g_maps, i, 0, name, 128);
            job.maps.push_back(name);
        }
    if (job.maps.empty()) {
        MessageBoxW(g_wnd, L"Tick at least one map.", L"Left 4 Dead 2 Vita Converter", MB_ICONWARNING);
        return;
    }
    if (g_worker.joinable()) g_worker.join();
    g_cancel = false;
    g_running = true;
    set_busy(true);
    EnableWindow(g_open, FALSE);
    SetWindowTextW(g_log, L"");
    g_worker = std::thread(convert, job);
}

HWND child(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_wnd,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    return h;
}

HWND g_label_game, g_label_out, g_label_maps, g_label_drop;

void layout(int w, int h) {
    const int m = 10, lh = 22, bw = 90, lw = 150;
    int y = m;
    MoveWindow(g_label_drop, m, y, w - 2 * m, lh, TRUE);
    y += lh + 6;
    MoveWindow(g_label_game, m, y + 3, lw, lh, TRUE);
    MoveWindow(g_game, m + lw, y, w - 3 * m - lw - bw, lh + 2, TRUE);
    MoveWindow(g_game_btn, w - m - bw, y - 1, bw, lh + 4, TRUE);
    y += lh + 10;
    MoveWindow(g_label_out, m, y + 3, lw, lh, TRUE);
    MoveWindow(g_out, m + lw, y, w - 3 * m - lw - bw, lh + 2, TRUE);
    MoveWindow(g_out_btn, w - m - bw, y - 1, bw, lh + 4, TRUE);
    y += lh + 14;
    const int list_w = 260;
    MoveWindow(g_label_maps, m, y, list_w, lh, TRUE);
    MoveWindow(g_status, m + list_w + m, y, w - 3 * m - list_w, lh * 2, TRUE);
    y += lh;
    const int bottom = h - m - 30;
    MoveWindow(g_maps, m, y, list_w, bottom - y - 34, TRUE);
    MoveWindow(g_all, m, bottom - 28, 80, 26, TRUE);
    MoveWindow(g_none, m + 86, bottom - 28, 80, 26, TRUE);
    MoveWindow(g_log, m + list_w + m, y + lh, w - 3 * m - list_w, bottom - y - lh - 6, TRUE);
    MoveWindow(g_progress, m, h - m - 24, w - 3 * m - 2 * 130, 22, TRUE);
    MoveWindow(g_open, w - 2 * m - 2 * 130 + m, h - m - 26, 130, 26, TRUE);
    MoveWindow(g_convert, w - m - 130, h - m - 26, 130, 26, TRUE);
}

LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_wnd = hwnd;
        g_label_drop = child(L"STATIC", L"Browse for the folders, or drag a folder onto this window: the game folder or the output folder.", 0, 0);
        g_label_game = child(L"STATIC", L"Left 4 Dead 2 folder:", 0, 0);
        g_game = child(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdGameEdit, WS_EX_CLIENTEDGE);
        g_game_btn = child(L"BUTTON", L"Browse...", WS_TABSTOP | BS_PUSHBUTTON, kIdGameBrowse);
        g_label_out = child(L"STATIC", L"Output folder:", 0, 0);
        g_out = child(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kIdOutEdit, WS_EX_CLIENTEDGE);
        g_out_btn = child(L"BUTTON", L"Browse...", WS_TABSTOP | BS_PUSHBUTTON, kIdOutBrowse);
        g_label_maps = child(L"STATIC", L"Maps to convert:", 0, 0);
        g_maps = child(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS, kIdMaps,
                       WS_EX_CLIENTEDGE);
        ListView_SetExtendedListViewStyle(g_maps, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
        LVCOLUMNW col = {};
        col.mask = LVCF_WIDTH;
        col.cx = 220;
        ListView_InsertColumn(g_maps, 0, &col);
        g_all = child(L"BUTTON", L"All", WS_TABSTOP | BS_PUSHBUTTON, kIdAll);
        g_none = child(L"BUTTON", L"None", WS_TABSTOP | BS_PUSHBUTTON, kIdNone);
        g_status = child(L"STATIC", L"", 0, kIdStatus);
        g_log = child(L"EDIT", L"", WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL, kIdLog,
                      WS_EX_CLIENTEDGE);
        SendMessageW(g_log, EM_SETLIMITTEXT, 0, 0);
        g_progress = child(PROGRESS_CLASSW, L"", 0, kIdProgress);
        g_open = child(L"BUTTON", L"Open output folder", WS_TABSTOP | BS_PUSHBUTTON, kIdOpen);
        g_convert = child(L"BUTTON", L"Convert", WS_TABSTOP | BS_DEFPUSHBUTTON, kIdConvert);
        EnableWindow(g_open, FALSE);
        DragAcceptFiles(hwnd, TRUE);
        return 0;
    }
    case WM_SIZE:
        layout(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {700, 480};
        return 0;
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(wp);
        const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n && !g_running; ++i) {
            wchar_t p[MAX_PATH * 4];
            if (DragQueryFileW(drop, i, p, MAX_PATH * 4)) take_folder(p);
        }
        DragFinish(drop);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kIdGameBrowse: {
            const std::wstring p = browse(L"The Left 4 Dead 2 folder (holding left4dead2.exe)", get_text(g_game));
            if (!p.empty()) {
                if (game_root(p).empty())
                    MessageBoxW(hwnd, L"That folder has no left4dead2\\gameinfo.txt. Pick the folder that holds left4dead2.exe.",
                                L"Left 4 Dead 2 Vita Converter", MB_ICONWARNING);
                else take_folder(p);
            }
            return 0;
        }
        case kIdOutBrowse: {
            const std::wstring p = browse(L"Where to write the l4d2vita folder", get_text(g_out));
            if (!p.empty()) SetWindowTextW(g_out, p.c_str());
            return 0;
        }
        case kIdGameEdit:
            if (HIWORD(wp) == EN_KILLFOCUS) fill_maps();
            return 0;
        case kIdAll:
        case kIdNone: {
            const int n = ListView_GetItemCount(g_maps);
            for (int i = 0; i < n; ++i) ListView_SetCheckState(g_maps, i, LOWORD(wp) == kIdAll);
            return 0;
        }
        case kIdConvert:
            if (g_running) {
                g_cancel = true;
                if (HANDLE c = g_child.load()) TerminateProcess(c, 1);
            } else {
                start();
            }
            return 0;
        case kIdOpen: {
            const std::wstring p = get_text(g_out) + L"\\l4d2vita";
            ShellExecuteW(hwnd, L"explore", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        }
        break;
    case kMsgLog: {
        std::wstring* s = reinterpret_cast<std::wstring*>(lp);
        append_log(*s);
        delete s;
        return 0;
    }
    case kMsgStep:
        SendMessageW(g_progress, PBM_SETRANGE32, 0, lp);
        SendMessageW(g_progress, PBM_SETPOS, wp, 0);
        return 0;
    case kMsgDone:
        SendMessageW(g_progress, PBM_SETPOS, wp ? lp : 0, 0);
        if (g_worker.joinable()) g_worker.join();
        g_running = false;
        set_busy(false);
        EnableWindow(g_open, dir_exists(get_text(g_out) + L"\\l4d2vita"));
        SetWindowTextW(g_status, wp ? L"Finished. Copy the l4d2vita folder in the output folder to ux0:data on your Vita."
                                    : L"Stopped. See the log for the step that failed.");
        {
            FLASHWINFO fi = {sizeof fi, hwnd, FLASHW_ALL | FLASHW_TIMERNOFG, 5, 0};
            FlashWindowEx(&fi);
        }
        return 0;
    case WM_CLOSE:
        if (g_running) {
            if (MessageBoxW(hwnd, L"A conversion is running. Stop it and quit?", L"Left 4 Dead 2 Vita Converter", MB_YESNO | MB_ICONQUESTION) != IDYES)
                return 0;
            g_cancel = true;
            if (HANDLE c = g_child.load()) TerminateProcess(c, 1);
            if (g_worker.joinable()) g_worker.join();
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    wchar_t self[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 4);
    g_exe_dir = self;
    g_exe_dir.resize(g_exe_dir.find_last_of(L"\\/"));

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof ncm;
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"L4D2VitaConverter";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Left 4 Dead 2 Vita Converter", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                900, 620, nullptr, nullptr, inst, nullptr);

    // Defaults: the Steam install, and an output folder beside this program. A folder given
    // on the command line (dragged onto the program's icon) overrides them.
    const std::wstring steam = find_steam_install();
    if (!steam.empty()) SetWindowTextW(g_game, steam.c_str());
    SetWindowTextW(g_out, (g_exe_dir + L"\\output").c_str());
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) take_folder(argv[i]);
        LocalFree(argv);
    }
    fill_maps();
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (IsDialogMessageW(hwnd, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    CoUninitialize();
    return 0;
}
