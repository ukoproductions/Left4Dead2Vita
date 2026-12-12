# Thread audit and the fourth core (0.49, phase 10)

## Threads the game creates

| Thread | Created in | Priority | Affinity | Work |
|---|---|---|---|---|
| main | (process) | default | pinned to core 0 (`SCE_KERNEL_CPU_MASK_USER_0`) by `Jobs::init` | everything not listed below |
| jobs_worker ×2 | source/platform/jobs.cpp | 0x10000100 (the main thread's) | core 1 and core 2, one each | infected posing and skinning (`parallel_for`) |
| jobs_worker (CPU3) | source/platform/jobs.cpp | 0x10000100 | `SCE_KERNEL_CPU_MASK_SYSTEM` (0x80000) | as above; **only with cpu3.txt, after validation** |
| audio_out | source/platform/audio.cpp | 0x10000100 − 20 (higher) | default (any user core) | the mixer, which feeds the audio port |
| audio_load | source/platform/audio.cpp | 0x10000100 | default | decoding sounds on demand |
| log_writer | source/platform/log.cpp | 0x10000100 + 40 (lower) | default | log file writes |
| vitaGL Garbage Collector | third_party/vitaGL/source/gxm.c | 0x10000100 | 0 (default) | frees purged GPU memory |

## Signatures checked against the installed SDK

These are from ~/vitasdk/arm-vita-eabi/include:

- `int sceKernelChangeThreadCpuAffinityMask(SceUID thid, int mask)` and `int sceKernelGetThreadCpuAffinityMask(SceUID thid)`, in psp2/kernel/threadmgr/thread.h.
- `int sceKernelGetCpuId(void)`, in psp2/kernel/cpu.h.
- `SCE_KERNEL_CPU_MASK_SYSTEM`, which is 0x00080000.
- `sceKernelGetThreadInfo`. Its `SceKernelThreadInfo` has:
  - `runClocks` (a 64-bit `SceKernelSysClock`);
  - `currentCpuAffinityMask`;
  - `lastExecutedCpuId`;
  - `currentPriority`.

## CPU3

CapUnlocker is a kernel plugin that hooks the system's check on the CPU mask, so game-mode apps may use CPU3. The game doesn't assume it is installed.

### When the worker is created

- **Only on request.** `ux0:data/l4d2vita/cpu3.txt` exists and doesn't start with `off`.
- **The creation result is checked.** A refused mask is logged.
- **The mask is read back.** `sceKernelGetThreadCpuAffinityMask` must return 0x80000.
- **The CPU is confirmed.** The worker records `sceKernelGetCpuId()` when it starts, and must report CPU 3 within 100 ms.
- **On any failure it is removed** and the work stays on the three normal workers. The log line `infected: posing on N thread(s); CPU3 worker: <reason>; workers seen on CPUs a b c` says which case happened.

### The benchmark decides whether it is used

The posing benchmark (posebench, run once at the first map that has a CPU3 worker) times 2, 3 and 4 threads. CPU3 is used in play only if 4 threads are at least 5% faster on average and no more than 10% slower at their worst.

**History [Obs]:** in 0.23.0, a core-3 worker made the whole system slow for minutes: 400–1000 ms frames and 1.5 s log writes. That's why CPU3 is off without the file.

## Diagnostics (every periodic stats block)

- **`threads over N s`:** each game thread's share of wall time (from `runClocks`), its affinity mask, last CPU and priority.
- **`cores (pinned game threads)`:** per-core load. It counts only our pinned threads, not other processes or the system.
- **`jobs`:**
  - calls and items;
  - largest call (queue depth);
  - items and busy time per worker;
  - how long the main thread waited for the workers after finishing its own share (sync wait, total and worst);
  - active worker count.

## First Vita log (CapUnlocker installed, cpu3.txt present)

- **The worker was validated.** The log said "CPU3 worker: running on CPU 3; workers seen on CPUs 1 2 3", and the thread reports showed jobs3 with mask 0x80000.
- **The main thread is the limit:**
  - it took 91–97% of core 0 in play;
  - the posing workers together did about 30–130 ms of work per 5 s;
  - the main thread waited 66–205 ms per 5 s for them, more than they worked. With 1–19 items per call, waking the workers costs about as much as the work.
- **That run measured no gain from CPU3.** It needs the main thread's own work to be split into jobs (bot thinking, infected behaviour), not more posing workers.
- **The benchmark didn't run in that build** (population maps skipped it). It runs now.

## Work moved off the main thread (0.49)

- **Infected behaviour and ragdoll steps** run through the job system, one infected per item. The main thread chooses targets before and applies hits and deaths after.
- **The structures they share are made thread-safe:**
  - collision trace stamps and the nav mesh's A* scratch are kept per thread slot (`game/thread_slot.h`);
  - `Jobs::current_worker()` maps the calling thread to its slot.
- **Still on the main thread:**
  - bot thinking: shared events and the human's state; its line-of-sight cost is capped instead;
  - entity logic;
  - draw submission.

## The comparison to run (not yet done)

1. **CapUnlocker not installed:** with cpu3.txt present, the log should show the worker refused or seen on another CPU.
2. **CapUnlocker installed, no cpu3.txt:** the CPU3 worker stays unused (the baseline).
3. **CapUnlocker installed and cpu3.txt present:** the posebench lines, the `cores` line and the frame times show whether CPU3 helps.

Audio was not moved: nothing measured shows the mixer short of time.
