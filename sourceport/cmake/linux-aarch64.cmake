# Native arm64 game for the Apple silicon Mac host (port/mac): an AArch64 Linux ELF that
# port/mac/elf_loader.cpp maps at 1<<40. GCC 14+ is required for scalar_storage_order and the
# simulation's fp-contract behaviour, as on x86-64.
# cmake -S sourceport/game -B build-mac-arm64-game -G Ninja \
#   -DCMAKE_TOOLCHAIN_FILE=../cmake/linux-aarch64.cmake [-DMU_AARCH64_TOOLCHAIN=<folder with bin/>]
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(MU_AARCH64_TOOLCHAIN "$ENV{MU_AARCH64_TOOLCHAIN}" CACHE PATH "Cross GCC folder (its bin/ holds aarch64-linux-gnu-gcc)")
set(_mu_hints)
if(MU_AARCH64_TOOLCHAIN)
  list(APPEND _mu_hints "${MU_AARCH64_TOOLCHAIN}/bin")
endif()
find_program(MU_AARCH64_GCC NAMES aarch64-linux-gnu-gcc-15 aarch64-linux-gnu-gcc-14 aarch64-linux-gnu-gcc
             aarch64-unknown-linux-gnu-gcc HINTS ${_mu_hints} REQUIRED)
find_program(MU_AARCH64_GXX NAMES aarch64-linux-gnu-g++-15 aarch64-linux-gnu-g++-14 aarch64-linux-gnu-g++
             aarch64-unknown-linux-gnu-g++ HINTS ${_mu_hints} REQUIRED)
set(CMAKE_C_COMPILER "${MU_AARCH64_GCC}")
set(CMAKE_CXX_COMPILER "${MU_AARCH64_GXX}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
