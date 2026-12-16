# DeterminismFlags.cmake — детерминированные флаги (R2/R3, ADR-12).
# Интерфейсная цель mt_deterministic: strict FP, без LTO, -O2 последним.
add_library(mt_deterministic INTERFACE)

if(MSVC AND NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(mt_deterministic INTERFACE
    /FI${CMAKE_CURRENT_LIST_DIR}/mt_fp_strict.h
    /fp:strict /W4
    $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:/O2>)
elseif(MSVC AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
  # clang-cl (MSVC-подобный frontend): GNU-флаги передаются через /clang:,
  # строгая FP-модель та же (без fast-math/FMA/контракции), strict header — /FI.
  target_compile_options(mt_deterministic INTERFACE
    /FI${CMAKE_CURRENT_LIST_DIR}/mt_fp_strict.h
    /clang:-ffp-contract=off
    /clang:-fno-fast-math
    /clang:-fno-unsafe-math-optimizations
    /clang:-fno-associative-math
    /clang:-fno-reciprocal-math
    /clang:-fno-finite-math-only
    /clang:-fno-math-errno
    /clang:-fno-strict-aliasing
    /clang:-fno-lto
    $<$<NOT:$<CONFIG:Debug>>:/O2>)
else()
  target_compile_options(mt_deterministic INTERFACE
    -include ${CMAKE_CURRENT_LIST_DIR}/mt_fp_strict.h
    -ffp-contract=off
    -fno-fast-math
    -fno-unsafe-math-optimizations
    -fno-associative-math
    -fno-reciprocal-math
    -fno-finite-math-only
    -fno-math-errno
    -fno-strict-aliasing
    -fno-lto
    $<$<NOT:$<CONFIG:Debug>>:-O2>)
endif()
set_property(TARGET mt_deterministic PROPERTY INTERPROCEDURAL_OPTIMIZATION FALSE)

function(mt_add_deterministic_module name)
  cmake_parse_arguments(ARG "" "" "DEPS;SOURCES" ${ARGN})
  add_library(${name} STATIC ${ARG_SOURCES})
  target_include_directories(${name} PUBLIC ${PROJECT_SOURCE_DIR}/include PRIVATE ${PROJECT_SOURCE_DIR}/src/core/math ${PROJECT_SOURCE_DIR}/src/app)
  target_link_libraries(${name} PUBLIC mt_deterministic ${ARG_DEPS})
  set_target_properties(${name} PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    INTERPROCEDURAL_OPTIMIZATION OFF POSITION_INDEPENDENT_CODE ON)
  if(MT_WERROR)
    target_compile_options(${name} PRIVATE
      $<$<C_COMPILER_FRONTEND_VARIANT:MSVC>:/W4;/WX>
      $<$<NOT:$<C_COMPILER_FRONTEND_VARIANT:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
endfunction()
