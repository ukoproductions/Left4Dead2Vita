// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See text_input.h.
#include "text_input.h"

#include <psp2/ime_dialog.h>
#include <psp2/libime.h>
#include <string.h>

#include "log.h"

namespace plat {

namespace {

constexpr int kMax = 64;
bool s_open = false;
SceWChar16 s_title[kMax + 1], s_initial[kMax + 1], s_buf[kMax + 1];

void to_utf16(const char* s, SceWChar16* out, int cap) {
    // Only what the titles and addresses need: ASCII.
    int n = 0;
    for (; s && *s && n < cap - 1; ++s) out[n++] = static_cast<unsigned char>(*s) < 0x80 ? static_cast<SceWChar16>(*s) : '?';
    out[n] = 0;
}

}  // namespace

bool text_input_open(const char* title, const char* initial, int max_len, TextInputType type) {
    if (s_open) return false;
    if (max_len > kMax) max_len = kMax;
    to_utf16(title, s_title, kMax + 1);
    to_utf16(initial, s_initial, kMax + 1);
    memset(s_buf, 0, sizeof s_buf);
    SceImeDialogParam p;
    sceImeDialogParamInit(&p);
    p.supportedLanguages = 0;
    p.languagesForced = SCE_FALSE;
    p.type = type == TextInputType::Url ? SCE_IME_TYPE_URL : SCE_IME_TYPE_BASIC_LATIN;
    p.option = SCE_IME_OPTION_NO_AUTO_CAPITALIZATION;
    p.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    p.title = s_title;
    p.maxTextLength = static_cast<SceUInt32>(max_len);
    p.initialText = s_initial;
    p.inputTextBuffer = s_buf;
    const int r = sceImeDialogInit(&p);
    if (r < 0) {
        LOGI("text input: the dialog did not open (0x%08X)", static_cast<unsigned>(r));
        return false;
    }
    s_open = true;
    return true;
}

bool text_input_active() { return s_open; }

int text_input_poll(std::string* out) {
    if (!s_open) return -1;
    if (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) return 0;
    SceImeDialogResult r;
    memset(&r, 0, sizeof r);
    sceImeDialogGetResult(&r);
    sceImeDialogTerm();
    s_open = false;
    if (r.button != SCE_IME_DIALOG_BUTTON_ENTER) return -1;
    out->clear();
    for (int i = 0; i < kMax && s_buf[i]; ++i) out->push_back(s_buf[i] < 0x80 ? static_cast<char>(s_buf[i]) : '?');
    return 1;
}

}  // namespace plat
