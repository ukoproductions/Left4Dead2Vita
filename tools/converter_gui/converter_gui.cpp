// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// L4D2VitaConverter: the converter window for Windows. It runs the converter tools (mapconv, sndconv,
// pcfconv, chrconv, hudconv, gamefile, appconv; v1.0.6 all inside this program, tools.h) over the user's own
// Left 4 Dead 2 install and writes the folder to copy to ux0:data/ on the Vita:
//
//   <output>/l4d2vita/maps, textures, sound, particles, characters, weapons, fonts, scripts, ...
//
// The game folder and the output folder can be typed, picked with Browse, or dragged onto the
// window (or onto the program's icon). The game folder is found through Steam when it can be.
// Win32 only, no other libraries. Nothing is sent or fetched over the network, nothing is written outside the
// output folder, and the registry is only read, for the place of Steam.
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

#include <stdio.h>
#include <stdlib.h>

#include <atomic>
#include <cwctype>
#include <exception>
#include <string>
#include <thread>
#include <vector>

#include "gamefs.h"
#include "tools.h"

namespace {

enum : int {
    kIdGameEdit = 100, kIdGameBrowse, kIdOutEdit, kIdOutBrowse, kIdMaps, kIdAll, kIdNone, kIdConvert, kIdOpen,
    kIdLog, kIdProgress, kIdStatus, kIdRedo, kIdQuiet,
};
constexpr UINT kMsgLog = WM_APP + 1, kMsgStep = WM_APP + 2, kMsgDone = WM_APP + 3;

HWND g_wnd, g_game, g_out, g_maps, g_log, g_progress, g_status, g_convert, g_open, g_all, g_none, g_game_btn, g_out_btn, g_redo, g_quiet;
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

// Text as the tools take it (their arguments and file names are plain chars).
std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_ACP, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_ACP, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

// "--tool NAME ...": this program is a tool now, not a window. What goes wrong is written to the log, not put into a
// message box nobody expects.
int run_tool(const wchar_t* name, int argc, LPWSTR* argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_error_mode(_OUT_TO_STDERR);
    for (const Tool& t : kTools) {
        if (wcscmp(t.name, name) != 0) continue;
        std::vector<std::string> text = {narrow(name)};
        for (int i = 0; i < argc; ++i) text.push_back(narrow(argv[i]));
        std::vector<char*> args;
        for (std::string& a : text) args.push_back(&a[0]);
        args.push_back(nullptr);
        try {
            const int code = t.run(static_cast<int>(text.size()), args.data());
            fflush(stdout);
            return code;
        } catch (const std::exception& e) {
            fflush(stdout);
            fprintf(stderr, "error: %s\n", e.what());
            return 4;
        }
    }
    return 1;
}

// Runs one converter, passing its output to the log line by line. Returns its exit code (-1:
// could not start, -2: cancelled).
int run(const std::wstring& tool, const std::vector<std::wstring>& args) {
    wchar_t self[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 4);
    const std::wstring exe = self;
    std::wstring rest;
    for (const std::wstring& a : args) rest += L" " + quote(a);
    const std::wstring cmd = quote(exe) + L" --tool " + tool + rest;
    post_log(L"> " + tool + rest);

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
    const BOOL ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, BELOW_NORMAL_PRIORITY_CLASS,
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
    bool redo = false;  // run steps already done too
    bool quiet = true;  // v0.66.0 the quiet music between the fights: about 1 GB
};

// v0.43.1: finished steps are remembered in <out>\converter_steps\<step>.done, holding what the
// step was run with (the tool's output version and its arguments). A step whose record matches
// is skipped. When a tool's output changes in a new version, its version here changes too, so
// those steps run again.
constexpr const wchar_t* kAppVersion = L"1.1.0";  // of the app this converter comes with (source/app/main.cpp)

const wchar_t* tool_version(const std::wstring& tool) {
    if (tool == L"mapconv") return L"mapconv 1.1.0";   // bodies, ropes, what stood in the air
    if (tool == L"sndconv") return L"sndconv 0.63.0";
    if (tool == L"chrconv") return L"chrconv 1.1.0";   // bones that swing by themselves
    if (tool == L"pcfconv") return L"pcfconv 1.1.0";
    if (tool == L"hudconv") return L"hudconv 1.1.0";
    if (tool == L"appconv") return L"appconv 1.1.0";
    return L"gamefile 0.53.1";
}

std::string utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

std::string read_small(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return std::string();
    std::string s(65536, '\0');
    DWORD got = 0;
    ReadFile(f, &s[0], static_cast<DWORD>(s.size()), &got, nullptr);
    CloseHandle(f);
    s.resize(got);
    return s;
}

void write_small(const std::wstring& path, const std::string& s) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD put = 0;
    WriteFile(f, s.data(), static_cast<DWORD>(s.size()), &put, nullptr);
    CloseHandle(f);
}

// The steps, in the order the files depend on nothing else (each tool reads the game only).
void convert(Job job) {
    const std::wstring& G = job.game;
    const std::wstring O = job.out + L"\\l4d2vita";
    // v0.67.0 somebody who deleted the converted files wants them made again: without them no step counts as done.
    const bool nothing_there = !dir_exists(O);
    CreateDirectoryW(job.out.c_str(), nullptr);
    CreateDirectoryW(O.c_str(), nullptr);
    struct Step {
        std::wstring title, tool;
        std::vector<std::wstring> args;
        std::wstring map = std::wstring();  // for a map step: its name
        // v0.65.0 a quick step that a full one also does (its title): done with it when that ran
        // now. `ver` instead of the tool's version, so an old full conversion is not redone.
        std::wstring part_of = std::wstring(), ver = std::wstring();
        Step(std::wstring t, std::wstring tl, std::vector<std::wstring> a, std::wstring m = std::wstring())
            : title(std::move(t)), tool(std::move(tl)), args(std::move(a)), map(std::move(m)) {}
        Step& quick(const wchar_t* full, const wchar_t* version) {
            part_of = full;
            ver = version;
            return *this;
        }
    };
    std::vector<Step> steps;
    // v1.0.0 the app itself: its files are beside this program, its pictures come out of the player's game. It takes
    // less than a second, so it is made every time.
    const std::wstring vpk = job.out + L"\\l4d2vita-" + kAppVersion + L".vpk";
    steps.push_back({L"The app", L"appconv", {L"--app", g_exe_dir + L"\\app\\l4d2vita.app", L"--game-dir", G, L"-o", vpk}});
    for (const std::wstring& m : job.maps) steps.push_back({L"Map " + m, L"mapconv", {m, L"--game-dir", G, L"-o", O}, m});
    std::vector<std::wstring> snd = {L"--game-dir", G, L"-o", O}, pcf = snd;
    for (const std::wstring& m : job.maps) {
        snd.insert(snd.end(), {L"--map", m});
        pcf.insert(pcf.end(), {L"--map", m});
    }
    // v0.43: the maps' animated prop_dynamic models (the rescue helicopter, the tanker, doors).
    std::vector<std::wstring> anims = {L"--game", G, L"--out", O, L"--dir", L"props", L"--variants", L"1"};
    for (const std::wstring& m : job.maps) anims.insert(anims.end(), {L"--map", m});
    // v0.65.0 the maps' footstep surfaces and water: a quick pass (about 10 s a map) for maps
    // converted before it.
    for (const std::wstring& m : job.maps)
        steps.push_back(Step{L"Map " + m + L": surfaces and water", L"mapconv", {L"--surf-only", m, L"--game-dir", G, L"-o", O}}
                            .quick((L"Map " + m).c_str(), L"mapconv surfaces and water 0.65.0"));
    // v1.0.0 the fog's strength, put right in maps converted before it (a second a map).
    for (const std::wstring& m : job.maps)
        steps.push_back(Step{L"Map " + m + L": fog", L"mapconv", {L"--fog-only", m, L"--game-dir", G, L"-o", O}}
                            .quick((L"Map " + m).c_str(), L"mapconv fog 1.0.0"));
    // v1.1.0 the walls that stop the infected alone, for maps converted before it (a second a map).
    for (const std::wstring& m : job.maps)
        steps.push_back(Step{L"Map " + m + L": walls for the infected", L"mapconv", {L"--teams-only", m, L"--game-dir", G, L"-o", O}}
                            .quick((L"Map " + m).c_str(), L"mapconv team walls 1.1.0"));
    steps.push_back({L"Sounds, music and voices", L"sndconv", snd});
    steps.push_back(Step{L"Footsteps", L"sndconv", {L"--footsteps-only", L"--game-dir", G, L"-o", O}}
                        .quick(L"Sounds, music and voices", L"sndconv footsteps, falls, the M60 and the storm's gusts 1.0.6"));
    // v0.66.0 what the survivors and the maps' own scenes say, the voices the banks made before it lack
    // (the pilot, the boatman, the soldiers), and how the pieces of music follow each other.
    std::vector<std::wstring> dlg = {L"--dialogue-only", L"--game-dir", G, L"-o", O};
    for (const std::wstring& m : job.maps) dlg.insert(dlg.end(), {L"--map", m});
    steps.push_back(Step{L"Dialogue and music", L"sndconv", dlg}.quick(L"Sounds, music and voices", L"sndconv dialogue and music 0.66.0"));
    if (job.quiet) {
        steps.push_back({L"Quiet background music", L"sndconv", {L"--atmosphere-only", L"--game-dir", G, L"-o", O}});
        steps.back().ver = L"sndconv quiet music 0.66.0";
    }
    steps.push_back({L"Animated props", L"chrconv", anims});
    steps.back().ver = L"chrconv animated props 0.66.0";  // the cabinets and the bodies; the infected need no redoing
    steps.push_back({L"Particle effects", L"pcfconv", pcf});
    // v0.43: every model scripts/population.txt names (each campaign's own commons).
    // v0.50: every special infected's model with the commons. v0.51: the Tank, the Witch and the
    // Tank's rock.
    steps.push_back({L"Infected", L"chrconv", {L"--game", G, L"--out", O, L"--population", L"models/infected/hunter.mdl", L"models/infected/smoker.mdl",
                                              L"models/infected/boomer.mdl", L"models/infected/spitter.mdl", L"models/infected/jockey.mdl",
                                              L"models/infected/charger.mdl", L"models/infected/hulk.mdl", L"models/infected/witch.mdl",
                                              L"models/props_debris/concrete_chunk01a.mdl",
                                              // v0.51.1: the missions files' variants (TankVariant, ...)
                                              L"models/infected/hulk_l4d1.mdl", L"models/infected/hulk_dlc3.mdl",
                                              L"models/infected/witch_bride.mdl", L"models/infected/hunter_l4d1.mdl",
                                              L"models/infected/smoker_l4d1.mdl", L"models/infected/boomer_l4d1.mdl"}});
    // v0.66.2 the lump the Spitter spits. Its own short step, so the infected are not made again with it.
    // v1.0.1 and what a Boomer leaves when he bursts, of which it is one.
    steps.push_back({L"The Spitter's spit, what a Boomer leaves and a Tank throws", L"chrconv", {L"--game", G, L"--out", O, L"--variants", L"1",
                     L"models/infected/limbs/exploded_boomer.mdl", L"models/infected/limbs/exploded_boomer_head.mdl", L"models/infected/limbs/exploded_boomer_rarm.mdl",
                     L"models/infected/limbs/exploded_boomer_steak1.mdl", L"models/infected/limbs/exploded_boomer_steak2.mdl", L"models/infected/limbs/exploded_boomer_steak3.mdl",
                     L"models/props_foliage/tree_trunk.mdl",  // v1.0.6 what a Tank throws in the green
                     L"models/infected/boomette.mdl", L"models/infected/limbs/exploded_boomette.mdl"}});  // ... and the Boomer that is a woman
    steps.back().ver = L"chrconv the Boomer's pieces and the Tank's trunk 1.1.0";
    // v0.45: the survivors' models and animations, for the bots.
    // v0.65.0 with all their animations (hanging from ledges, ...): its own version, so that the
    // infected and the weapons are not made again with it.
    steps.push_back({L"Survivors", L"chrconv", {L"--game", G, L"--out", O, L"--variants", L"1", L"--survivors"}});
    steps.back().ver = L"chrconv survivors 1.1.0";
    // v0.44: every weapon's and item's viewmodel, the survivors' arms and the weapon scripts
    // (with their index); then the weapons and items lying in the world and the maps' ammo piles.
    steps.push_back({L"Weapons and arms", L"chrconv", {L"--game", G, L"--out", O, L"--dir", L"weapons", L"--variants", L"1", L"--weapons", L"view"}});
    std::vector<std::wstring> world = {L"--game", G, L"--out", O, L"--dir", L"pickups", L"--variants", L"1", L"--weapons", L"world"};
    for (const std::wstring& m : job.maps) world.insert(world.end(), {L"--map", m});
    steps.push_back({L"Weapons and items in the world", L"chrconv", world});
    // v1.1.0 the can that the survivors have on their backs in Hard Rain's storm.
    steps.push_back(Step{L"The can on the survivors' backs", L"chrconv", {L"--game", G, L"--out", O, L"--dir", L"pickups", L"--variants", L"1", L"models/props_junk/dieselcan.mdl"}}
                        .quick(L"Weapons and items in the world", L"chrconv the can on the backs 1.1.0"));
    steps.push_back({L"HUD fonts and icons", L"hudconv", {L"--game-dir", G, L"-o", O}});
    steps.push_back({L"Game text and scripts", L"gamefile",
                     {L"--game-dir", G, L"-o", O, L"--vscripts", L"--map-notes", L"scripts/instructor_lessons.txt", L"resource/left4dead2_english.txt", L"scripts/population.txt",
                      L"scripts/weapon_pistol.txt", L"scripts/damagecutout.txt", L"scripts/damagecutout_l4d1.txt",
                      L"scripts/damagecutout_female.txt", L"scripts/damagecutout_female_l4d1.txt", L"scripts/damagecutout_ceda.txt",
                      L"scripts/damagecutout_laughriot.txt"}});

    const std::wstring done_dir = job.out + L"\\converter_steps";
    CreateDirectoryW(done_dir.c_str(), nullptr);
    const DWORD t0 = GetTickCount();
    int failed = 0, skipped = 0;
    std::vector<std::wstring> ran;  // the steps run now, by title
    for (size_t i = 0; i < steps.size() && !g_cancel; ++i) {
        const Step& st = steps[i];
        PostMessageW(g_wnd, kMsgStep, static_cast<WPARAM>(i), static_cast<LPARAM>(steps.size()));
        // The record: tool version and arguments; the file is named after the step.
        std::wstring rec = (st.ver.empty() ? std::wstring(tool_version(st.tool)) : st.ver) + L"\n";
        for (const std::wstring& a : st.args) rec += a + L"\n";
        std::wstring file;
        for (wchar_t c : st.title) file += (iswalnum(c) || c == L'_' || c == L'-') ? c : L'_';
        const std::wstring done_path = done_dir + L"\\" + file + L".done";
        const std::string rec8 = utf8(rec);
        bool done = !nothing_there && read_small(done_path) == rec8;
        if (st.tool == L"appconv") done = false;
        if (done && st.tool == L"mapconv" && st.title == L"Map " + st.args[0]) done = file_exists(O + L"\\maps\\" + st.args[0] + L".vmap");  // v0.67.0
        if (done && !job.redo) {
            ++skipped;
            post_log(L"[" + std::to_wstring(i + 1) + L"/" + std::to_wstring(steps.size()) + L"] " + st.title + L": already done, skipped");
            continue;
        }
        bool with_full = false;  // v0.65.0 the full step just made it
        for (const std::wstring& t : ran) with_full |= !st.part_of.empty() && t == st.part_of;
        if (with_full) {
            write_small(done_path, rec8);
            ++skipped;
            continue;
        }
        post_log(L"");
        post_log(L"[" + std::to_wstring(i + 1) + L"/" + std::to_wstring(steps.size()) + L"] " + st.title);
        DeleteFileW(done_path.c_str());
        const int code = run(st.tool, st.args);
        if (code == -2) break;
        if (code != 0) {
            ++failed;
            post_log(L"!! " + st.title + L" failed (exit code " + std::to_wstring(code) + L")");
        } else {
            write_small(done_path, rec8);
            ran.push_back(st.title);
        }
    }
    if (skipped) {
        post_log(L"");
        post_log(std::to_wstring(skipped) + L" step(s) were already done and skipped. Tick \"Convert finished steps again\" to redo them.");
    }
    const DWORD secs = (GetTickCount() - t0) / 1000;
    post_log(L"");
    if (g_cancel) post_log(L"Cancelled.");
    else if (failed) post_log(L"Finished with " + std::to_wstring(failed) + L" failed step(s); see the lines marked !! above.");
    else
    {
        post_log(L"Done in " + std::to_wstring(secs / 60) + L" min " + std::to_wstring(secs % 60) + L" s. On your Vita (VitaShell: FTP or USB):");
        post_log(L"1. Copy the folder " + O + L" to ux0:data\\, so that it becomes ux0:data\\l4d2vita.");
        post_log(L"2. Copy " + vpk + L" to the Vita as well, and press X on it there to install the app.");
    }
    PostMessageW(g_wnd, kMsgDone, failed || g_cancel ? 0 : 1, static_cast<LPARAM>(steps.size()));
}

// The install's maps.
void fill_maps() {
    ListView_DeleteAllItems(g_maps);
    const std::wstring root = game_root(get_text(g_game));
    if (root.empty()) {
        SetWindowTextW(g_status, L"Pick the Left 4 Dead 2 folder (the one holding left4dead2.exe).");
        return;
    }
    std::vector<std::string> names;
    try {
        gamefs::GameFS fs;
        std::string err;
        if (fs.mount_gameinfo(narrow(root), "left4dead2", &err)) names = fs.map_names();
    } catch (const std::exception&) {  // (a folder whose name the tools can't take)
    }
    int row = 0;
    for (const std::string& n : names) {
        if (n.empty() || n.find(' ') != std::string::npos) continue;
        std::wstring w(n.begin(), n.end());
        LVITEMW it = {};
        it.mask = LVIF_TEXT;
        it.iItem = row;
        it.pszText = &w[0];
        ListView_InsertItem(g_maps, &it);
        ListView_SetCheckState(g_maps, row, TRUE);  // v1.0.0 all of them to begin with: a campaign needs its chapters in a row
        ++row;
    }
    SetWindowTextW(g_status, row ? (std::to_wstring(row) + L" maps found. All of them together take about 8.5 GB. Untick the campaigns you don't want.").c_str()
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
    for (HWND h : {g_game, g_out, g_maps, g_all, g_none, g_game_btn, g_out_btn, g_redo, g_quiet}) EnableWindow(h, !busy);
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
    job.redo = SendMessageW(g_redo, BM_GETCHECK, 0, 0) == BST_CHECKED;
    job.quiet = SendMessageW(g_quiet, BM_GETCHECK, 0, 0) == BST_CHECKED;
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
    MoveWindow(g_maps, m, y, list_w, bottom - y - 86, TRUE);
    MoveWindow(g_quiet, m, bottom - 80, list_w, 24, TRUE);
    MoveWindow(g_redo, m, bottom - 56, list_w, 24, TRUE);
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
        g_quiet = child(L"BUTTON", L"Quiet background music (1 GB)", WS_TABSTOP | BS_AUTOCHECKBOX, kIdQuiet);
        SendMessageW(g_quiet, BM_SETCHECK, BST_CHECKED, 0);
        g_redo = child(L"BUTTON", L"Convert finished steps again", WS_TABSTOP | BS_AUTOCHECKBOX, kIdRedo);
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
        SetWindowTextW(g_status, wp ? L"Finished. The end of the log says what to copy to your Vita."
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
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && wcscmp(argv[1], L"--tool") == 0) return run_tool(argv[2], argc - 3, argv + 3);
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
    if (argv) {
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
