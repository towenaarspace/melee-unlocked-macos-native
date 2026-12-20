// The arm64 game is an AArch64 Linux library; the Mac host is an Apple arm64 program. Both follow
// AAPCS64 for ordinary calls, with two differences that reach the game's C library imports:
//
//  - Variadic arguments. A Linux caller passes them like named ones (x0-x7, v0-v7, then the stack);
//    Apple's callee reads every variadic argument from the stack. printf and friends therefore cannot
//    be bound straight to Apple's libc.
//  - va_list. Linux's is a 32-byte record (stack, gr_top, vr_top, gr_offs, vr_offs) passed by
//    reference; Apple's is a plain stack pointer. vsprintf and vsnprintf get the Linux record.
//
// Each variadic import gets a small trampoline that saves x0-x7 and q0-q7 and the caller's stack
// pointer, and rebuilds a Linux va_list from them. One formatter then walks the format string, takes
// each argument the Linux way, and formats it with Apple's snprintf one conversion at a time, so the
// text is exactly what Apple's printf makes of the same values. sscanf collects its pointers the same
// way and calls Apple's sscanf with them.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "linux_abi_arm64.h"
#if defined(__aarch64__)
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
// AAPCS64's va_list, as GCC on Linux lays it out.
struct LinuxVaList {
  const uint8_t* stack;    // next stacked argument
  const uint8_t* gr_top;   // end of the saved general registers
  const uint8_t* vr_top;   // end of the saved vector registers
  int32_t gr_offs;         // negative while general registers remain
  int32_t vr_offs;         // negative while vector registers remain
};
static_assert(sizeof(LinuxVaList) == 32, "AAPCS64 va_list");

uint64_t next_int(LinuxVaList& ap) {
  if (ap.gr_offs < 0) {
    uint64_t v; std::memcpy(&v, ap.gr_top + ap.gr_offs, 8);
    ap.gr_offs += 8;
    return v;
  }
  uint64_t v; std::memcpy(&v, ap.stack, 8);
  ap.stack += 8;
  return v;
}
double next_double(LinuxVaList& ap) {
  if (ap.vr_offs < 0) {
    double v; std::memcpy(&v, ap.vr_top + ap.vr_offs, 8);   // the low half of the q register
    ap.vr_offs += 16;
    return v;
  }
  double v; std::memcpy(&v, ap.stack, 8);
  ap.stack += 8;
  return v;
}

// Appends one conversion of `spec` (from % through the conversion letter, without the length
// modifier) applied to `value`.
template <typename T>
void append_one(std::string& out, const std::string& spec, T value) {
  char small[128];
  int n = std::snprintf(small, sizeof small, spec.c_str(), value);
  if (n < 0) return;
  if ((size_t)n < sizeof small) { out.append(small, (size_t)n); return; }
  std::string big((size_t)n + 1, '\0');
  std::snprintf(big.data(), big.size(), spec.c_str(), value);
  out.append(big.data(), (size_t)n);
}

std::string format(const char* fmt, LinuxVaList ap) {
  std::string out;
  if (!fmt) return out;
  for (const char* p = fmt; *p;) {
    if (*p != '%') { out.push_back(*p++); continue; }
    if (p[1] == '%') { out.push_back('%'); p += 2; continue; }
    std::string spec = "%";
    ++p;
    while (*p && std::strchr("-+ #0'", *p)) spec.push_back(*p++);
    if (*p == '*') { spec += std::to_string((int)(int32_t)next_int(ap)); ++p; }
    else while (*p >= '0' && *p <= '9') spec.push_back(*p++);
    if (*p == '.') {
      spec.push_back(*p++);
      if (*p == '*') { spec += std::to_string((int)(int32_t)next_int(ap)); ++p; }
      else while (*p >= '0' && *p <= '9') spec.push_back(*p++);
    }
    // Length: hh h l ll q j z t L. Only the width of the argument matters here; Apple's snprintf
    // gets the value already widened, with a matching modifier.
    int length = 0;   // 0 int, 1 char, 2 short, 3 long/64-bit, 4 long double
    if (p[0] == 'h' && p[1] == 'h') { length = 1; p += 2; }
    else if (*p == 'h') { length = 2; ++p; }
    else if (p[0] == 'l' && p[1] == 'l') { length = 3; p += 2; }
    else if (*p == 'l' || *p == 'q' || *p == 'j' || *p == 'z' || *p == 't') { length = 3; ++p; }
    else if (*p == 'L') { length = 4; ++p; }
    const char conversion = *p;
    if (!conversion) break;
    ++p;
    switch (conversion) {
      case 'd': case 'i': {
        const uint64_t raw = next_int(ap);
        const long long v = length == 3 ? (long long)(int64_t)raw : length == 1 ? (long long)(signed char)raw
                          : length == 2 ? (long long)(short)raw : (long long)(int32_t)raw;
        append_one(out, spec + "ll" + conversion, v);
        break;
      }
      case 'u': case 'o': case 'x': case 'X': {
        const uint64_t raw = next_int(ap);
        const unsigned long long v = length == 3 ? (unsigned long long)raw : length == 1 ? (unsigned long long)(uint8_t)raw
                                   : length == 2 ? (unsigned long long)(uint16_t)raw : (unsigned long long)(uint32_t)raw;
        append_one(out, spec + "ll" + conversion, v);
        break;
      }
      case 'c': append_one(out, spec + 'c', (int)(int32_t)next_int(ap)); break;
      case 's': {
        const char* s = (const char*)(uintptr_t)next_int(ap);
        append_one(out, spec + 's', s ? s : "(null)");
        break;
      }
      case 'p': append_one(out, spec + 'p', (void*)(uintptr_t)next_int(ap)); break;
      case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': {
        if (length == 4) {
          // Linux AArch64 long double is IEEE quad in a q register; the game never prints one.
          if (ap.vr_offs < 0) ap.vr_offs += 16; else ap.stack = (const uint8_t*)(((uintptr_t)ap.stack + 15) & ~(uintptr_t)15) + 16;
          out += "?";
          break;
        }
        append_one(out, spec + conversion, next_double(ap));
        break;
      }
      case 'n': {
        void* target = (void*)(uintptr_t)next_int(ap);
        if (!target) break;
        if (length == 3) *(long long*)target = (long long)out.size();
        else if (length == 1) *(signed char*)target = (signed char)out.size();
        else if (length == 2) *(short*)target = (short)out.size();
        else *(int*)target = (int)out.size();
        break;
      }
      default:
        // Unknown conversion: copy it through, as glibc prints an invalid specifier.
        out += spec; out.push_back(conversion);
        break;
    }
  }
  return out;
}

int copy_out(char* buffer, size_t capacity, const std::string& text) {
  if (buffer && capacity) {
    const size_t n = text.size() < capacity - 1 ? text.size() : capacity - 1;
    std::memcpy(buffer, text.data(), n);
    buffer[n] = 0;
  }
  return (int)text.size();
}

// The saved registers a trampoline hands over: x0-x7, then q0-q7.
struct Saved {
  uint64_t x[8];
  uint8_t q[8][16];
};
LinuxVaList varargs_after(const Saved* saved, const uint8_t* stack, int named_ints) {
  LinuxVaList ap;
  ap.stack = stack;
  ap.gr_top = (const uint8_t*)&saved->x[8];
  ap.vr_top = (const uint8_t*)&saved->q[8][0];
  ap.gr_offs = -(8 - named_ints) * 8;
  ap.vr_offs = -8 * 16;   // no import has a named floating-point argument
  return ap;
}

int scan(const char* input, const char* fmt, LinuxVaList ap) {
  // Each conversion that stores (not %%, not %*...) takes one pointer, %n included.
  void* targets[16] = {};
  int count = 0;
  for (const char* p = fmt; p && *p; ++p) {
    if (*p != '%') continue;
    ++p;
    if (*p == '%') continue;
    const bool suppressed = *p == '*';
    if (suppressed) ++p;
    while (*p >= '0' && *p <= '9') ++p;
    while (*p && std::strchr("hlLqjzt", *p)) ++p;
    if (*p == '[') {   // a set may start with ] or ^]
      ++p;
      if (*p == '^') ++p;
      if (*p == ']') ++p;
      while (*p && *p != ']') ++p;
    }
    if (!*p) break;
    if (!suppressed) {
      if (count == 16) return -1;
      targets[count++] = (void*)(uintptr_t)next_int(ap);
    }
  }
  // Extra arguments are ignored by sscanf; every one goes on Apple's stack as variadic arguments do.
  return std::sscanf(input, fmt, targets[0], targets[1], targets[2], targets[3], targets[4], targets[5],
                     targets[6], targets[7], targets[8], targets[9], targets[10], targets[11], targets[12],
                     targets[13], targets[14], targets[15]);
}
}  // namespace

extern "C" {
// Called by the trampolines below with the import's number, the saved registers and the caller's
// stacked arguments. Returns the import's int result.
int64_t mu_linux_variadic(int which, const Saved* saved, const uint8_t* stack) {
  const auto* x = saved->x;
  switch (which) {
    case 0: {   // printf(fmt, ...)
      const std::string text = format((const char*)(uintptr_t)x[0], varargs_after(saved, stack, 1));
      return (int64_t)std::fwrite(text.data(), 1, text.size(), stdout);
    }
    case 1: {   // sprintf(buffer, fmt, ...)
      const std::string text = format((const char*)(uintptr_t)x[1], varargs_after(saved, stack, 2));
      char* buffer = (char*)(uintptr_t)x[0];
      std::memcpy(buffer, text.c_str(), text.size() + 1);
      return (int64_t)text.size();
    }
    case 2: {   // fprintf(file, fmt, ...)
      const std::string text = format((const char*)(uintptr_t)x[1], varargs_after(saved, stack, 2));
      std::fwrite(text.data(), 1, text.size(), (FILE*)(uintptr_t)x[0]);
      return (int64_t)text.size();
    }
    case 3: {   // snprintf(buffer, size, fmt, ...)
      const std::string text = format((const char*)(uintptr_t)x[2], varargs_after(saved, stack, 3));
      return copy_out((char*)(uintptr_t)x[0], (size_t)x[1], text);
    }
    case 4:     // sscanf(input, fmt, ...)
      return scan((const char*)(uintptr_t)x[0], (const char*)(uintptr_t)x[1], varargs_after(saved, stack, 2));
  }
  return -1;
}
}

// One trampoline per variadic import: save the argument registers, pass them and the caller's stack
// pointer on. x9 carries the import number (x16 and x17 may hold the PLT's own values; x18 is never
// touched).
__asm__(R"(
  .text
  .p2align 2
mu_linux_variadic_common:
  sub sp, sp, #208
  stp x29, x30, [sp, #192]
  add x29, sp, #192
  stp x0, x1, [sp, #0]
  stp x2, x3, [sp, #16]
  stp x4, x5, [sp, #32]
  stp x6, x7, [sp, #48]
  stp q0, q1, [sp, #64]
  stp q2, q3, [sp, #96]
  stp q4, q5, [sp, #128]
  stp q6, q7, [sp, #160]
  mov x0, x9
  mov x1, sp
  add x2, sp, #208
  bl _mu_linux_variadic
  ldp x29, x30, [sp, #192]
  add sp, sp, #208
  ret

  .globl _mu_linux_printf
  .p2align 2
_mu_linux_printf:
  mov x9, #0
  b mu_linux_variadic_common
  .globl _mu_linux_sprintf
  .p2align 2
_mu_linux_sprintf:
  mov x9, #1
  b mu_linux_variadic_common
  .globl _mu_linux_fprintf
  .p2align 2
_mu_linux_fprintf:
  mov x9, #2
  b mu_linux_variadic_common
  .globl _mu_linux_snprintf
  .p2align 2
_mu_linux_snprintf:
  mov x9, #3
  b mu_linux_variadic_common
  .globl _mu_linux_sscanf
  .p2align 2
_mu_linux_sscanf:
  mov x9, #4
  b mu_linux_variadic_common
)");

extern "C" {
// vsprintf / vsnprintf take a Linux va_list by reference (AAPCS64 passes the 32-byte record by address).
int mu_linux_vsprintf(char* buffer, const char* fmt, const void* va) {
  const std::string text = format(fmt, *(const LinuxVaList*)va);
  std::memcpy(buffer, text.c_str(), text.size() + 1);
  return (int)text.size();
}
int mu_linux_vsnprintf(char* buffer, size_t capacity, const char* fmt, const void* va) {
  return copy_out(buffer, capacity, format(fmt, *(const LinuxVaList*)va));
}
}

namespace mac_elf {
std::string linux_format_for_test(const char* fmt, const uint64_t* ints, int int_count, const double* doubles, int double_count) {
  Saved saved{};
  for (int i = 0; i < int_count && i < 8; ++i) saved.x[i] = ints[i];
  for (int i = 0; i < double_count && i < 8; ++i) std::memcpy(saved.q[i], &doubles[i], 8);
  return format(fmt, varargs_after(&saved, nullptr, 0));
}
}  // namespace mac_elf
#endif
