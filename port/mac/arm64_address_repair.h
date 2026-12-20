// A diagnostic and safety net for the native Apple silicon game (port/mac/M2-arm64-probe.md).
//
// Console addresses live at 1<<40 on Apple silicon. A game path that narrows a pointer to 32 bits
// and widens it again without MU_Z drops that bit; the access then lands below 4 GB, which macOS
// never maps, and faults. Here the faulting load or store is decoded: if its base register (or its
// index register, in the register-offset form) holds a console address without the high bit, the
// bit is put back and the instruction runs again. Each such code address is logged once, so a run
// lists every site still to fix in the source. Only loads and stores are touched.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#if defined(__APPLE__) && defined(__aarch64__)
#include "guest_high.h"
#include <atomic>
#include <cstdint>
#include <sys/ucontext.h>

namespace mac_arm64 {
// The console windows the game addresses: MEM1 and the image (with the guard below MEM1), the
// Melee Maker and arena blocks above them, and the locked cache.
inline bool console_low(uint64_t v) {
  return (v >= 0x7F000000u && v < 0x8A000000u) || (v >= 0xE0000000u && v < 0xE0004000u);
}
inline uint64_t& reg(__darwin_arm_thread_state64& ss, int r) {
  return r == 29 ? ss.__fp : ss.__x[r];
}
// Returns the register number repaired, or -1. `first` is set when this code address is new.
inline int repair_truncated_address(ucontext_t* uc, uint64_t image_lo, uint64_t image_hi, uint64_t fault, bool* first) {
  if (!uc || !console_low(fault)) return -1;
  auto& ss = uc->uc_mcontext->__ss;
  const uint64_t pc = (uint64_t)__darwin_arm_thread_state64_get_pc(ss);
  // Inside the game image, or in host or system code it called with such an address (memcpy, fread).
  // The console window is never mapped below 4 GB on Apple silicon, so no other access can mean it.
  (void)image_lo; (void)image_hi;
  const uint32_t insn = *reinterpret_cast<const uint32_t*>(pc);
  if ((insn & 0x0A000000u) != 0x08000000u) return -1;   // not a load or store
  const int rn = (insn >> 5) & 31;
  int fixed = -1;
  if (rn != 31 && rn != 30 && console_low(reg(ss, rn))) { reg(ss, rn) |= host::kGuestHigh; fixed = rn; }
  // Register offset: LDR/STR Xt, [Xn, Xm{, extend}].
  if (fixed < 0 && (insn & 0x3B200C00u) == 0x38200800u) {
    const int rm = (insn >> 16) & 31;
    if (rm != 31 && rm != 30 && console_low(reg(ss, rm))) { reg(ss, rm) |= host::kGuestHigh; fixed = rm; }
  }
  if (fixed >= 0 && first) {
    static std::atomic<uint64_t> seen[256];
    *first = true;
    for (auto& slot : seen) {
      uint64_t v = slot.load(std::memory_order_relaxed);
      if (v == pc) { *first = false; break; }
      if (!v && slot.compare_exchange_strong(v, pc)) break;
      if (v == pc) { *first = false; break; }
    }
  }
  return fixed;
}
}  // namespace mac_arm64
#endif
