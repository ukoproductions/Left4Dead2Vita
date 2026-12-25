// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Minimal dependency-free test harness for host tools.
#pragma once

#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace t {

struct Case {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<Case>& registry() {
    static std::vector<Case> r;
    return r;
}
inline int& failures() {
    static int f = 0;
    return f;
}

struct Register {
    Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

// With names on the command line, only the cases whose name contains one of them (so that a long
// suite can be run in parts, side by side).
inline int run_all(int argc = 0, char** argv = nullptr) {
    int failed_cases = 0;
    size_t ran = 0;
    for (const Case& c : registry()) {
        bool wanted = argc < 2;
        for (int k = 1; k < argc; ++k) wanted = wanted || std::string(c.name).find(argv[k]) != std::string::npos;
        if (!wanted) continue;
        ++ran;
        const auto from = std::chrono::steady_clock::now();
        const int before = failures();
        try {
            c.fn();
        } catch (const std::exception& e) {
            std::printf("  exception: %s\n", e.what());
            ++failures();
        }
        const bool ok = failures() == before;
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
        if (secs >= 1) std::printf("[%s] %s (%.1f s)\n", ok ? " OK " : "FAIL", c.name, secs);
        else std::printf("[%s] %s\n", ok ? " OK " : "FAIL", c.name);
        if (!ok) ++failed_cases;
    }
    std::printf("%zu cases, %d failed\n", ran, failed_cases);
    return failed_cases || !ran ? 1 : 0;
}

}  // namespace t

#define T_CAT2(a, b) a##b
#define T_CAT(a, b) T_CAT2(a, b)
#define TEST(name)                                                   \
    static void T_CAT(test_, name)();                                \
    static t::Register T_CAT(reg_, name)(#name, T_CAT(test_, name)); \
    static void T_CAT(test_, name)()

#define CHECK(expr)                                                                   \
    do {                                                                              \
        if (!(expr)) {                                                                \
            std::printf("  %s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #expr);    \
            ++t::failures();                                                          \
        }                                                                             \
    } while (0)

#define CHECK_EQ(a, b)                                                                          \
    do {                                                                                        \
        const auto& va_ = (a);                                                                  \
        const auto& vb_ = (b);                                                                  \
        if (!(va_ == vb_)) {                                                                    \
            std::printf("  %s:%d: CHECK_EQ(%s, %s) failed: %s vs %s\n", __FILE__, __LINE__, #a, \
                        #b, t::str(va_).c_str(), t::str(vb_).c_str());                         \
            ++t::failures();                                                                    \
        }                                                                                       \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

#define CHECK_THROWS(expr)                                                                   \
    do {                                                                                     \
        bool threw_ = false;                                                                 \
        try { (void)(expr); } catch (...) { threw_ = true; }                                 \
        if (!threw_) {                                                                       \
            std::printf("  %s:%d: CHECK_THROWS(%s) did not throw\n", __FILE__, __LINE__, #expr); \
            ++t::failures();                                                                 \
        }                                                                                    \
    } while (0)

namespace t {
inline std::string str(const std::string& s) { return "\"" + s + "\""; }
inline std::string str(std::string_view s) { return "\"" + std::string(s) + "\""; }
inline std::string str(const char* s) { return std::string("\"") + s + "\""; }
template <class T>
std::string str(const T& v) {
    if constexpr (std::is_arithmetic_v<T>) return std::to_string(v);
    else return "<value>";
}
}  // namespace t

#define TEST_MAIN() \
    int main(int argc, char** argv) { return t::run_all(argc, argv); }
