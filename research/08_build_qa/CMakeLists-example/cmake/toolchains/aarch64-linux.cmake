# aarch64-linux.cmake — кросс-компиляция Linux ARM64 (aarch64-linux-gnu) из x86_64.
# Требования: gcc-aarch64-linux-gnu (GCC 13+), qemu-user-static (для запуска тестов).
# Запуск тестов: QEMU_LD_PREFIX=/usr/aarch64-linux-gnu ctest --preset linux-arm64
# (или MT_USE_QEMU=ON — CMake сам подставит qemu-aarch64 как CROSSCOMPILING_EMULATOR).

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(MT_AARCH64_PREFIX "aarch64-linux-gnu-" CACHE STRING "Cross tool prefix")
set(MT_AARCH64_SYSROOT "/usr/aarch64-linux-gnu" CACHE PATH "Sysroot (multiarch путь Debian/Ubuntu)")

set(CMAKE_C_COMPILER   "${MT_AARCH64_PREFIX}gcc")
set(CMAKE_AR           "${MT_AARCH64_PREFIX}ar" CACHE FILEPATH "")
set(CMAKE_RANLIB       "${MT_AARCH64_PREFIX}ranlib" CACHE FILEPATH "")
set(CMAKE_STRIP        "${MT_AARCH64_PREFIX}strip" CACHE FILEPATH "")

if(EXISTS "${MT_AARCH64_SYSROOT}")
  set(CMAKE_FIND_ROOT_PATH "${MT_AARCH64_SYSROOT}")
endif()
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Baseline ARMv8-A: без -mcpu=native, без +crc/+sve/+fp16. FMA-контракция запрещена флагами цели mt_deterministic.
set(CMAKE_C_FLAGS_INIT "-march=armv8-a -mtune=generic -O2")

option(MT_USE_QEMU "Run ARM64 tests under qemu-aarch64" ON)
find_program(MT_QEMU_EXECUTABLE qemu-aarch64)
if(MT_USE_QEMU AND MT_QEMU_EXECUTABLE)
  set(CMAKE_CROSSCOMPILING_EMULATOR "${MT_QEMU_EXECUTABLE};-L;${MT_AARCH64_SYSROOT}")
  set(ENV{QEMU_LD_PREFIX} "${MT_AARCH64_SYSROOT}")
endif()

# Запрет флагов, ломающих детерминизм (в т.ч. приходящих из окружения).
foreach(_f IN ITEMS CMAKE_C_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_C_FLAGS_DEBUG CMAKE_C_FLAGS_RELWITHDEBINFO)
  if("${${_f}}" MATCHES "(-ffast-math|-Ofast|-march=native|-mcpu=native|-mfma)")
    message(FATAL_ERROR "${_f} содержит запрещённый для детерминизма флаг: ${${_f}}")
  endif()
endforeach()
