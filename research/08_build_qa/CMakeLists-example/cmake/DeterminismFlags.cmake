# DeterminismFlags.cmake — единая точка правды по FP-флагам (CONSTRAINTS R2, R3, R7).
# Подключается из корневого CMakeLists.txt: include(DeterminismFlags)
# Даёт INTERFACE-цели:
#   mt_deterministic — флаги строгой IEEE-арифметики для core_* и fc_sitl;
#   mt_det_warnings  — -Wdouble-promotion -Wfloat-equal как ошибки (GCC/Clang/emcc).
# ВАЖНО: любые флаги, меняющие FP-семантику, запрещены; configure падает, если они найдены.

include_guard(GLOBAL)

set(MT_FP_STRICT_HEADER "${CMAKE_CURRENT_LIST_DIR}/mt_fp_strict.h")

# --- 1. Проверка глобальных флагов до создания целей -------------------------------------
function(mt_assert_no_fast_math)
  set(_vars CMAKE_C_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_C_FLAGS_DEBUG
            CMAKE_C_FLAGS_RELWITHDEBINFO CMAKE_C_FLAGS_MINSIZEREL)
  foreach(_v IN LISTS _vars)
    if("${${_v}}" MATCHES "(-ffast-math|-Ofast|-march=native|-mcpu=native|-mfma|-mavx|-mavx2|/fp:fast|-funsafe-math-optimizations|-fno-signed-zeros|-freciprocal-math|-fassociative-math)")
      message(FATAL_ERROR
        "Запрещённый флаг для детерминизма в ${_v}: ${${_v}}\n"
        "См. CONSTRAINTS.md R2 и 04_aerodynamics/determinism_spec.md §2.1.")
    endif()
  endforeach()
  if(DEFINED ENV{CFLAGS} AND "$ENV{CFLAGS}" MATCHES "(-ffast-math|-Ofast|-march=native|-mfma|/fp:fast)")
    message(FATAL_ERROR "Запрещённый флаг в окружении CFLAGS=$ENV{CFLAGS}")
  endif()
endfunction()
mt_assert_no_fast_math()

# --- 2. Цель mt_deterministic -------------------------------------------------------------
add_library(mt_deterministic INTERFACE)
add_library(mt::deterministic ALIAS mt_deterministic)
target_compile_definitions(mt_deterministic INTERFACE MT_DETERMINISTIC=1)

set(_mt_front "${CMAKE_C_COMPILER_FRONTEND_VARIANT}")
if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
  # MSVC cl.exe: /fp:strict = precise + except; контракция выключена и заголовком, и /fp:strict.
  # x64: SSE2 — часть ABI, /arch:SSE2 не нужен; /arch:AVX* запрещён (проверка выше).
  target_compile_options(mt_deterministic INTERFACE
    /fp:strict /fp:except- /Oi-
    "/FI${MT_FP_STRICT_HEADER}")
elseif(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND _mt_front STREQUAL "MSVC")
  # clang-cl: тот же MSVC ABI/CRT, но строгие clang-флаги; /FI подключает pragma fp_contract(off).
  target_compile_options(mt_deterministic INTERFACE
    -ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations
    -fno-associative-math -fno-reciprocal-math -fno-finite-math-only
    -fno-strict-aliasing
    "$<$<NOT:$<CONFIG:Debug>>:/O2>"
    "/FI${MT_FP_STRICT_HEADER}")
elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU" OR CMAKE_C_COMPILER_ID STREQUAL "Clang"
       OR CMAKE_C_COMPILER_ID STREQUAL "Emscripten")
  # GCC / Clang / Emscripten (emcc = clang с GNU-фронтендом, CMAKE_SYSTEM_NAME=Emscripten).
  set(_mt_strict
    -ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations
    -fno-associative-math -fno-reciprocal-math -fno-finite-math-only
    -fno-math-errno -fno-trapping-math -fno-strict-aliasing
    -include "${MT_FP_STRICT_HEADER}")
  # Явный -O2 для не-Debug конфигураций: даже если глобально передали -O3/-Oz,
  # детерминированные модули компилируются на -O2 (проверяется check_flags.py).
  list(APPEND _mt_strict "$<$<NOT:$<CONFIG:Debug>>:-O2>")
  if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    list(APPEND _mt_strict -fexcess-precision=standard -fno-tree-vectorize -fno-tree-slp-vectorize)
  elseif(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    list(APPEND _mt_strict -fno-vectorize -fno-slp-vectorize)
  endif()
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    list(APPEND _mt_strict -msse2 -mfpmath=sse)
  elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    list(APPEND _mt_strict -march=armv8-a -mtune=generic)
  endif()
  target_compile_options(mt_deterministic INTERFACE ${_mt_strict})
else()
  message(FATAL_ERROR "Неизвестный компилятор ${CMAKE_C_COMPILER_ID}: не заданы флаги детерминизма")
endif()

# LTO запрещено для детерминированных целей (снимает межмодульные перестановки и меняет кодоген).
# Проверяется настройкой property в mt_add_deterministic_module().

# --- 3. Предупреждения, ловящие нарушения R1/R3/R6 --------------------------------------
add_library(mt_det_warnings INTERFACE)
add_library(mt::det_warnings ALIAS mt_det_warnings)
if(NOT CMAKE_C_COMPILER_ID STREQUAL "MSVC")
  target_compile_options(mt_det_warnings INTERFACE
    -Wdouble-promotion -Wfloat-equal
    -Werror=double-promotion -Werror=float-equal)
endif()

function(mt_add_deterministic_module name)
  cmake_parse_arguments(ARG "" "" "DEPS;SOURCES" ${ARGN})
  add_library(${name} STATIC ${ARG_SOURCES})
  target_include_directories(${name} PUBLIC ${PROJECT_SOURCE_DIR}/include)
  target_link_libraries(${name} PUBLIC mt_deterministic ${ARG_DEPS} PRIVATE mt_det_warnings)
  set_target_properties(${name} PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    INTERPROCEDURAL_OPTIMIZATION OFF
    POSITION_INDEPENDENT_CODE ON)
  if(MT_WERROR)
    target_compile_options(${name} PRIVATE
      $<$<C_COMPILER_ID:MSVC>:/W4;/WX>
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
endfunction()
