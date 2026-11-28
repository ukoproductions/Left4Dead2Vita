// vitaGL smoke test: clears the screen to blue every frame; START exits.
// Verifies that vitaGL + its project-local dependencies link and run.
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <vitaGL.h>

int main(void) {
    vglInit(0x800000);
    SceCtrlData pad;
    for (;;) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (pad.buttons & SCE_CTRL_START) break;
        glClearColor(0.2f, 0.3f, 0.5f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        vglSwapBuffers(GL_FALSE);
    }
    // Always exit through the kernel. Returning from main crashed Vita3K v0.2.1 on exit.
    sceKernelExitProcess(0);
    return 0;
}
