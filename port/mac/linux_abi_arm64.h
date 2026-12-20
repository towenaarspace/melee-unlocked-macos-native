// Linux AArch64 calling-convention shims for the arm64 game's C library imports (linux_abi_arm64.cpp).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#if defined(__aarch64__)
extern "C" {
// Trampolines with the Linux variadic convention; their signatures are only nominal.
int mu_linux_printf(const char* fmt, ...);
int mu_linux_sprintf(char* buffer, const char* fmt, ...);
int mu_linux_fprintf(void* file, const char* fmt, ...);
int mu_linux_snprintf(char* buffer, size_t capacity, const char* fmt, ...);
int mu_linux_sscanf(const char* input, const char* fmt, ...);
// Take a Linux va_list record by reference.
int mu_linux_vsprintf(char* buffer, const char* fmt, const void* va);
int mu_linux_vsnprintf(char* buffer, size_t capacity, const char* fmt, const void* va);
}
namespace mac_elf {
// Formats as the game's printf would with these register arguments (unit tests only).
std::string linux_format_for_test(const char* fmt, const uint64_t* ints, int int_count, const double* doubles, int double_count);
}
#endif
