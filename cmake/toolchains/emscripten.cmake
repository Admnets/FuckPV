# emscripten.cmake — toolchain для Emscripten (WASM32), проверено под CMake 3.28+.
# Использование: cmake --preset wasm-release  (или -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/emscripten.cmake)
# Требует активированный emsdk (переменная окружения EMSDK или emcc в PATH), версия 7.0.5 (пин в CI).

set(CMAKE_SYSTEM_NAME Emscripten)
set(CMAKE_SYSTEM_PROCESSOR wasm32)
set(CMAKE_C_COMPILER emcc)
set(CMAKE_AR emar CACHE FILEPATH "Emscripten archiver")
set(CMAKE_RANLIB emranlib CACHE FILEPATH "Emscripten ranlib")
set(CMAKE_CROSSCOMPILING TRUE)

# Тесты и headless-бинарь (mt_sim.js) запускаются Node; браузерный mt_app.html — через Playwright (nightly).
find_program(MT_NODE_EXECUTABLE node)
if(MT_NODE_EXECUTABLE)
  set(CMAKE_CROSSCOMPILING_EMULATOR "${MT_NODE_EXECUTABLE}")
endif()

# База: строгая IEEE-арифметика. Флаги детерминизма дополнительно приходят из цели mt_deterministic.
# НИЧЕГО из -ffast-math / -Ofast / -msimd128 / -mrelaxed-simd здесь быть не должно (проверяет check_flags.py).
set(CMAKE_C_FLAGS_INIT "-O2 -ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations")
set(CMAKE_C_FLAGS_DEBUG_INIT "-O0 -g")
set(CMAKE_C_FLAGS_RELEASE_INIT "-O2 -DNDEBUG")

# Линкер: без pthread, память растёт от 64 МиБ до 256 МиБ (wasm32), стек 1 МиБ.
# FILESYSTEM и ENVIRONMENT задаются на конкретную цель: mt_app (web, FS=0) и mt_sim (node, FS=1).
set(MT_WASM_COMMON_LINK_FLAGS
  "-sWASM=1 -sPTHREADS=0 -sMALLOC=emmalloc -sSTACK_SIZE=1048576 \
   -sINITIAL_MEMORY=67108864 -sMAXIMUM_MEMORY=268435456 -sALLOW_MEMORY_GROWTH=1 \
   -sABORTING_MALLOC=0 -sMIN_WEBGL_VERSION=1 -sMAX_WEBGL_VERSION=2 -sFULL_ES2=1 \
   -sASSERTIONS=0 -sGL_ENABLE_GET_PROC_ADDRESS=0 \
   -sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','callMain','FS','HEAPU8','HEAPF32','HEAP32']")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${MT_WASM_COMMON_LINK_FLAGS}")
set(CMAKE_C_FLAGS_RELWITHDEBINFO_INIT "-O2 -g -DNDEBUG")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Запрет случайного -ffast-math/-Ofast из окружения или кэша.
foreach(_f IN ITEMS CMAKE_C_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_C_FLAGS_DEBUG CMAKE_C_FLAGS_RELWITHDEBINFO)
  if("${${_f}}" MATCHES "(-ffast-math|-Ofast|-mrelaxed-simd|-msimd128)")
    message(FATAL_ERROR "${_f} содержит запрещённый для детерминизма флаг: ${${_f}}")
  endif()
endforeach()
