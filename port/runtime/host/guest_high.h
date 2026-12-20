// Where the console's addresses live in this process.
//
// Windows, Linux and the Intel Mac map MEM1, the game image and the locked cache at the console's own
// addresses (0x80000000 and up). Apple silicon cannot map anything below 4 GB, so the native Mac host
// puts them at 1<<40 plus the console address (port/mac/M2-arm64-probe.md). The low 32 bits stay the
// console's, so a 32-bit slot, a GX register or a digest sees the same numbers on every build; only a
// host pointer made from a console address needs the high part. The game library does the same with
// MU_HI (sourceport/game/include/mu_disc.h).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace host {
#if defined(__APPLE__) && defined(__aarch64__)
inline constexpr uintptr_t kGuestHigh = uintptr_t(1) << 40;
#else
inline constexpr uintptr_t kGuestHigh = 0;
#endif
}  // namespace host
