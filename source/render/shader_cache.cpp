// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "shader_cache.h"

#include <psp2/io/fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vitaGL.h>

#include "../platform/file.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "shader_store.h"

namespace render {

namespace {

// third_party/vitaGL 86a0c90 wrote the programs' wrapping (custom_shaders.c serialize_shader).
// To change with it, and with the compiler settings (vglSetupRuntimeShaderCompiler: vitaGL's own
// are used).
constexpr uint32_t kStamp = 0x86a0c901u;

shaderstore::Store g_store;
std::string g_path;
uint32_t g_loaded = 0, g_compiled = 0;
double g_loaded_ms = 0, g_compiled_ms = 0;

bool shader_ok(GLuint s) {
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok != 0;
}

}  // namespace

void shader_cache_open(const char* data_dir) {
    g_path = std::string(data_dir) + "/shaders.bin";
    plat::FileData f;
    if (!plat::read_file(g_path.c_str(), &f)) {
        LOGI("shaders: none kept from earlier runs (%s): this start compiles them all", g_path.c_str());
        return;
    }
    const bool ok = g_store.parse(f.data, f.size, kStamp);
    LOGI("shaders: %u kept from earlier runs, %u KB%s", static_cast<unsigned>(g_store.size()), static_cast<unsigned>(f.size / 1024),
         ok ? "" : " (the file is damaged or from another version: compiled again)");
    f.release();
}

unsigned compile_shader(unsigned stage, const char* text, const char* what) {
    const uint64_t t0 = plat::now_us();
    const uint64_t k = shaderstore::key(stage == GL_CG_VERTEX_SHADER_EXT ? 0 : 1, text);
    GLuint s = glCreateShader(stage);
    if (const shaderstore::Entry* e = g_store.find(k)) {
        glShaderBinary(1, &s, 0, e->bytes.data(), static_cast<GLsizei>(e->bytes.size()));
        if (shader_ok(s)) {
            ++g_loaded;
            g_loaded_ms += (plat::now_us() - t0) / 1000.0;
            return s;
        }
        LOGI("%s: the kept program did not load, compiling it", what);
        glDeleteShader(s);
        g_store.drop(k);
        s = glCreateShader(stage);
    }
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    if (!shader_ok(s)) {
        char msg[512] = {};
        glGetShaderInfoLog(s, sizeof msg, nullptr, msg);
        LOGI("%s shader compile failed: %s", what, msg);
        glDeleteShader(s);
        return 0;
    }
    // vglGetShaderBinary does not say how much room it needs before it writes; a program of ours
    // is a few KB.
    static uint8_t* room = static_cast<uint8_t*>(malloc(shaderstore::kMaxProgram));
    if (room) {
        GLsizei n = 0;
        vglGetShaderBinary(s, static_cast<GLsizei>(shaderstore::kMaxProgram), &n, room);
        if (n > 0) g_store.add(k, room, static_cast<size_t>(n));
    }
    ++g_compiled;
    g_compiled_ms += (plat::now_us() - t0) / 1000.0;
    return s;
}

#ifdef L4D2VITA_ONLINE_TEST
void shader_lab(const char* data_dir) {
    for (int i = 1; i < 100; ++i) {
        char path[256];
        snprintf(path, sizeof path, "%s/lab/%02d.cg", data_dir, i);
        plat::FileData f;
        if (!plat::read_file(path, &f)) continue;
        const std::string text(reinterpret_cast<const char*>(f.data), f.size);
        f.release();
        const char* p = text.c_str();
        GLuint s = glCreateShader(GL_CG_FRAGMENT_SHADER_EXT);
        glShaderSource(s, 1, &p, nullptr);
        glCompileShader(s);
        if (!shader_ok(s)) {
            char msg[512] = {};
            glGetShaderInfoLog(s, sizeof msg, nullptr, msg);
            LOGI("lab %02d: failed: %s", i, msg);
        } else {
            std::vector<uint8_t> out(shaderstore::kMaxProgram);
            GLsizei n = 0;
            vglGetShaderBinary(s, static_cast<GLsizei>(out.size()), &n, out.data());
            snprintf(path, sizeof path, "%s/lab/%02d.gxp", data_dir, i);
            plat::write_file(path, out.data(), static_cast<size_t>(n > 0 ? n : 0));
            LOGI("lab %02d: %d bytes", i, static_cast<int>(n));
        }
        glDeleteShader(s);
    }
}
#endif

void shader_cache_save() {
    if (g_loaded || g_compiled) {
        LOGI("shaders: %u loaded in %.0f ms, %u compiled in %.0f ms", g_loaded, g_loaded_ms, g_compiled, g_compiled_ms);
        g_loaded = g_compiled = 0;
        g_loaded_ms = g_compiled_ms = 0;
    }
    if (!g_store.changed() || g_path.empty()) return;
    const std::vector<uint8_t> out = g_store.pack(kStamp);
    // Written beside the old file and renamed, so that a power loss leaves one of the two whole.
    const std::string tmp = g_path + ".new";
    if (!plat::write_file(tmp.c_str(), out.data(), out.size())) {
        LOGI("shaders: could not write %s", tmp.c_str());
        sceIoRemove(tmp.c_str());
        return;
    }
    sceIoRemove(g_path.c_str());
    const int r = sceIoRename(tmp.c_str(), g_path.c_str());
    if (r < 0) LOGI("shaders: could not rename %s: 0x%08X", tmp.c_str(), r);
    else LOGI("shaders: kept for the next start (%u KB)", static_cast<unsigned>(out.size() / 1024));
    g_store.saved();
}

}  // namespace render
