// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] See message.h.
#include "message.h"

#include <psp2/message_dialog.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include "log.h"

namespace plat {

bool message_box(const char* text) {
    static SceChar8 s_text[SCE_MSG_DIALOG_USER_MSG_SIZE];
    snprintf(reinterpret_cast<char*>(s_text), sizeof s_text, "%s", text);
    SceMsgDialogUserMessageParam user;
    memset(&user, 0, sizeof user);
    user.buttonType = SCE_MSG_DIALOG_BUTTON_TYPE_OK;
    user.msg = s_text;
    SceMsgDialogParam p;
    sceMsgDialogParamInit(&p);
    p.mode = SCE_MSG_DIALOG_MODE_USER_MSG;
    p.userMsgParam = &user;
    const int r = sceMsgDialogInit(&p);
    if (r < 0) {
        LOGI("message: not shown (0x%08X): %s", static_cast<unsigned>(r), text);
        return false;
    }
    LOGI("message: %s", text);
    while (sceMsgDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING) {
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        vglSwapBuffers(GL_TRUE);  // vitaGL draws the system's windows over the frame
    }
    sceMsgDialogTerm();
    return true;
}

}  // namespace plat
