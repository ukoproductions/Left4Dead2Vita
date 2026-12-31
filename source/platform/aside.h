// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 A thread for what waits for the memory card: the main thread hands it things to do, it does them one after
// another in that order. (A user's log: a small file written in the middle of the game held the picture for 123 and
// 235 ms; the face of a spoken line, a few KB, for 5 ms as a rule and for up to 120.) [Ours]
#pragma once

#include <deque>
#include <functional>
#include <string>

#include "file.h"
#include "mutex.h"

namespace plat {

class Aside {
public:
    explicit Aside(const char* name) : name_(name) {}
    ~Aside();
    Aside(const Aside&) = delete;
    Aside& operator=(const Aside&) = delete;
    // The thread starts with the first one. If there can be none, it is done right here.
    void post(std::function<void()> what);
    bool idle();
    void drain();  // until all of it is done

private:
    bool start();
    bool step();
    const char* name_;
    Mutex mu_;  // the queue and busy_
    std::deque<std::function<void()>> queue_;
    bool busy_ = false, tried_ = false;
#ifdef __vita__
    static int entry(SceSize, void* self);
    SceUID wake_ = -1;
#else
    PcThread thread_;  // (the last: it ends before the queue does)
#endif
};

// Writes a small file whole (plat::write_file), beside the game; what is written later to the same path comes after. If it
// could not be, the log says so.
void write_file_later(const char* path, std::string data);
void files_written();  // waits for them (the program ends)

// v1.1.0 Whole files that will likely be needed soon, read beside the game: asked for as long as that is so (once in a while),
// then taken. Who takes one that is not there reads it as ever. One is forgotten 20 s after it was last asked for. Main thread.
// (A user's log: a weapon taken in hand for the first time held the picture for 60 to 270 ms, most of it for the card.)
enum class Ahead { None, Coming, There, Missing };
Ahead file_ahead(const char* path);
// Asks for it. False: it was asked for before, or there is no room for it (kMostAhead files, kSpareAhead of the heap). [Ours]
constexpr int kMostAhead = 6;
constexpr size_t kSpareAhead = 6u << 20;
bool ask_file_ahead(const char* path);
bool take_file(const char* path, FileData* out, int* err_code = nullptr);
void forget_files_ahead();

}  // namespace plat
