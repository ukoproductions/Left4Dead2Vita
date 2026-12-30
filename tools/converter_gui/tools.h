// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6: the converter tools inside the converter window's program. Each is a program of its own as well
// (tools/l4d2conv, one *_main.cpp each); here their main() has the tool's name (CMakeLists.txt). The window starts its own
// program again for a step ("L4D2VitaConverter.exe --tool mapconv ..."), so that a step can be stopped, and takes
// nothing else with it if it fails.
// Until 1.0.5 they lay beside the window as seven programs without a name or a version, which virus scanners took for
// something they are not.
#pragma once

int mapconv_main(int argc, char** argv);
int sndconv_main(int argc, char** argv);
int pcfconv_main(int argc, char** argv);
int chrconv_main(int argc, char** argv);
int hudconv_main(int argc, char** argv);
int gamefile_main(int argc, char** argv);
int appconv_main(int argc, char** argv);

struct Tool {
    const wchar_t* name;
    int (*run)(int argc, char** argv);
};
constexpr Tool kTools[] = {{L"mapconv", mapconv_main}, {L"sndconv", sndconv_main},   {L"pcfconv", pcfconv_main}, {L"chrconv", chrconv_main},
                           {L"hudconv", hudconv_main}, {L"gamefile", gamefile_main}, {L"appconv", appconv_main}};
