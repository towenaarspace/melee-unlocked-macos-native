# M2: arm64 address space probe (MacBook Pro M1 Pro, macOS 26.6.2, 2026-12-11)

Question: can a native arm64 process put MEM1 at 0x80000000 and the game image at 0x82800000, as the
x86_64 host does?

## Console addresses below 4 GB: no

| Build | Result |
|---|---|
| Default arm64 link (4 GB `__PAGEZERO`) | `mmap(0x80000000, MAP_FIXED)` fails with ENOMEM |
| `-Wl,-pagezero_size,0x10000` | links, then the kernel kills the process at exec (SIGKILL, exit 137) |

## High base with the console's low 32 bits

`mach_vm_allocate(VM_FLAGS_FIXED)` of the window `base|0x7f000000 .. base|0x84000000`, which fails instead of
replacing anything, with AppKit, an OpenGL 4.1 context and 2 GB of malloc already in the process, 21 launches:

| base | result |
|---|---|
| 0x2_0000_0000 | always taken |
| 0x3 to 0xF (x 2^32) | taken at random from launch to launch (system libraries, heaps); the dyld shared cache sits at 0x1_8000_0000 |
| 0x10 to 0x6F (x 2^32) | always refused (KERN_NO_SPACE) |
| 0x70 (x 2^32) and above | always free; large hinted `mmap` calls land at exactly 0x70_0000_0000 |

A plain `mmap` hint without MAP_FIXED is not reliable here: the 0xC_8000_0000 window was free in 6 of 20 launches.

## Chosen layout

Base **1 << 40** (0x100_0000_0000): far above 0x70_0000_0000, and a single bit, so widening a console address is
one `orr`. MEM1 at 0x100_8000_0000, game image at 0x100_8280_0000. The owned window is reserved in the earliest
constructor with `mach_vm_allocate(VM_FLAGS_FIXED)`; segments are then mapped with MAP_FIXED only inside it.
On x86_64 the base stays 0 and nothing changes.

`arm64_layout_probe.mm` (this folder): page size 16384; reservation OK; OpenGL "4.1 Metal - 90.5"; a page in the
window written, `mprotect` to R-X, `sys_icache_invalidate`, called: returned 42; MEM1 low 32 bits 0x80000000.
**50 of 50 launches passed.** No MAP_JIT was needed without the hardened runtime; a notarized build needs the
`com.apple.security.cs.allow-unsigned-executable-memory` entitlement (to be checked when signing).
