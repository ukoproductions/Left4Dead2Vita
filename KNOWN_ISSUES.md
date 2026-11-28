# Known issues

## Vita dependencies
- **The taiHEN stubs are generated from a placeholder ELF.** The real taiHEN module no longer
  compiles against current vita-headers with GCC 15. `tools/vita-deps/taihen_stub_dummy.c`
  defines the exported names so that `vita-elf-export` and `vita-libs-gen` can produce
  `libtaihen_stub.a`. **Verified in Vita3K v0.2.1 (2026-11-28):** it resolved the app's
  `taiGetModuleInfo` and `taiHookFunctionOffsetForUser` imports. Not yet verified on real hardware.
- **Dependency C code is built with `-std=gnu17`.** GCC 15 defaults to C23, where `f()` means
  `f(void)`, and that breaks taiHEN's `TAI_CONTINUE` macro.
- **Dependency submodules build in-tree.** Their `.o`/`.a` files make the submodules dirty;
  `.gitmodules` sets `ignore = dirty` for them.
- **Exit through `sceKernelExitProcess(0)`.** In Vita3K v0.2.1, a vitaGL app that returned from
  `main` exited and then crashed the emulator (`EXCEPTION_ACCESS_VIOLATION`). With
  `sceKernelExitProcess(0)` the exit is clean.
- **vitaGL smoke test** (`tests/vita/smoketest`, title ID `LFDV00001`):
  - Vita3K v0.2.1 (OpenGL backend): renders the blue clear screen at ~41 FPS with the 4800×2720
    internal resolution, and START exits cleanly.
  - **Not yet run on the PS Vita 1000.**

## Converter
- Region selection uses the average of each brush's plane points, not its true geometric centre.
  Brushes that straddle the box edge can be included or excluded somewhat arbitrarily.
- Region boxes for the prototypes have only been checked numerically, not visually.
