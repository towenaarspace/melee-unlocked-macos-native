# Native Linux game toolchain: GCC 14+ is required for scalar_storage_order and
# the simulation's fp-contract behavior. Run inside Linux/WSL, never MinGW.
# cmake -S sourceport/game -B build-linux-game -G Ninja \
#   -DCMAKE_TOOLCHAIN_FILE=../cmake/linux-x86_64.cmake
# On a Mac (the Intel slice of the Mac app), name a cross GCC folder whose bin/ holds
# x86_64-unknown-linux-gnu-gcc: -DMU_X86_64_TOOLCHAIN=<folder> or the same environment variable.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(MU_X86_64_TOOLCHAIN "$ENV{MU_X86_64_TOOLCHAIN}" CACHE PATH "Cross GCC folder (empty: the Linux machine's own GCC)")
if(MU_X86_64_TOOLCHAIN)
  find_program(MU_LINUX_GCC NAMES x86_64-unknown-linux-gnu-gcc x86_64-linux-gnu-gcc
               HINTS "${MU_X86_64_TOOLCHAIN}/bin" NO_DEFAULT_PATH REQUIRED)
  find_program(MU_LINUX_GXX NAMES x86_64-unknown-linux-gnu-g++ x86_64-linux-gnu-g++
               HINTS "${MU_X86_64_TOOLCHAIN}/bin" NO_DEFAULT_PATH REQUIRED)
  set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
else()
  find_program(MU_LINUX_GCC NAMES gcc-15 gcc-14 gcc REQUIRED)
  find_program(MU_LINUX_GXX NAMES g++-15 g++-14 g++ REQUIRED)
endif()
set(CMAKE_C_COMPILER "${MU_LINUX_GCC}")
set(CMAKE_CXX_COMPILER "${MU_LINUX_GXX}")
