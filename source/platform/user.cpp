// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "user.h"

#include <psp2/apputil.h>
#include <psp2/system_param.h>

#include <cstring>

namespace plat {

std::string user_name() {
    static bool inited = false;
    static std::string name;
    if (inited) return name;
    inited = true;
    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    std::memset(&init, 0, sizeof init);
    std::memset(&boot, 0, sizeof boot);
    sceAppUtilInit(&init, &boot);  // already set up is fine: only the parameter read matters
    char buf[SCE_SYSTEM_PARAM_USERNAME_MAXSIZE + 1] = {};
    if (sceAppUtilSystemParamGetString(SCE_SYSTEM_PARAM_ID_USERNAME, reinterpret_cast<SceChar8*>(buf), sizeof buf - 1) >= 0) name = buf;
    return name;
}

}  // namespace plat
