// Register access for the POSIX crash handlers (x86-64 and AArch64 hosts).
#pragma once
#include <cstdint>
#ifdef __APPLE__
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif
// The faulting instruction's address (named for x86's rip; the program counter on AArch64).
inline uintptr_t mac_or_linux_rip(const ucontext_t* uc) {
#if defined(__APPLE__) && defined(__aarch64__)
  return (uintptr_t)__darwin_arm_thread_state64_get_pc(uc->uc_mcontext->__ss);
#elif defined(__APPLE__)
  return uc->uc_mcontext->__ss.__rip;
#elif defined(__aarch64__)
  return uc->uc_mcontext.pc;
#else
  return uc->uc_mcontext.gregs[REG_RIP];
#endif
}
