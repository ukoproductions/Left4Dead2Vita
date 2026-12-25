// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

/* Placeholder kernel module used ONLY to generate taiHEN user/kernel import stubs.
 * vita-elf-export derives NIDs from the symbol names listed in taiHEN's exports.yml,
 * so these empty bodies are never executed; the real taiHEN.skprx on the console
 * provides the implementations. Upstream taiHEN (MIT) no longer compiles against
 * current vita-headers + GCC 15, which is why we do not build the real module. */
#define F(n) int n(void) { return 0; }
F(module_start) F(module_stop) F(module_exit)
F(taiHookFunctionExportForUser) F(taiHookFunctionImportForUser) F(taiHookFunctionOffsetForUser)
F(taiGetModuleInfo) F(taiHookRelease) F(taiInjectAbs) F(taiInjectDataForUser) F(taiInjectRelease)
F(taiGetModuleExportFunc)
F(taiLoadKernelModule) F(taiStartKernelModuleForUser) F(taiLoadStartKernelModuleForUser)
F(taiLoadStartModuleForPidForUser) F(taiStopKernelModuleForUser) F(taiUnloadKernelModule)
F(taiStopUnloadKernelModuleForUser) F(taiStopModuleForPidForUser) F(taiUnloadModuleForPid)
F(taiStopUnloadModuleForPidForUser) F(taiMemcpyUserToKernel) F(taiMemcpyKernelToUser) F(taiReloadConfig)
F(taiHookFunctionAbs) F(taiHookFunctionExportForKernel) F(taiHookFunctionImportForKernel)
F(taiHookFunctionOffsetForKernel) F(taiGetModuleInfoForKernel) F(taiHookReleaseForKernel)
F(taiInjectAbsForKernel) F(taiInjectDataForKernel) F(taiInjectReleaseForKernel)
F(taiLoadPluginsForTitleForKernel) F(taiReloadConfigForKernel)
F(module_get_by_name_nid) F(module_get_offset) F(module_get_export_func) F(module_get_import_func)
