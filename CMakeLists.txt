cmake_minimum_required(VERSION 3.28)
project(mt_fpv VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(MT_BUILD_TESTS "Собирать тесты" ON)
option(MT_WERROR "Предупреждения как ошибки" ON)
option(MT_HEADLESS "Только headless-бинарь mt_sim" ON)
set(MT_FC_BACKEND "cleanroom" CACHE STRING "betaflight | cleanroom | stub")
set_property(CACHE MT_FC_BACKEND PROPERTY STRINGS betaflight cleanroom stub)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(DeterminismFlags)

mt_add_deterministic_module(core_math SOURCES
  src/core/math/core_math.c src/core/math/mt_xxh64.c)

mt_add_deterministic_module(core_body SOURCES
  src/core/body/cb_world.c
  src/core/body/cb_aero.c
  src/core/body/cb_collide.c
  src/core/body/cb_integrator.c)

mt_add_deterministic_module(core_powertrain SOURCES
  src/core/powertrain/pt_battery.c
  src/core/powertrain/pt_codec.c
  src/core/powertrain/pt_esc.c
  src/core/powertrain/pt_motor.c
  src/core/powertrain/pt_prop.c
  src/core/powertrain/pt_world.c)

mt_add_deterministic_module(core_physics DEPS core_math core_body core_powertrain
  SOURCES src/core/physics/cp_world.c)

if(MT_FC_BACKEND STREQUAL "stub")
  mt_add_deterministic_module(fc_sitl DEPS core_math SOURCES src/stubs/fc_stub.c)
elseif(MT_FC_BACKEND STREQUAL "cleanroom")
  # Web clean-room FC (план B2-A, ADR-021) за тем же include/mt_api/fc_sitl.h.
  mt_add_deterministic_module(fc_sitl DEPS core_math SOURCES src/fc_sitl/fc_cleanroom.c)
else()
  message(FATAL_ERROR "MT_FC_BACKEND=betaflight требует submodule third_party/betaflight 4.5.1 (Stage 2, SPIKE-W1)")
endif()

add_executable(mt_sim
  src/app/mt_sim_main.c
  src/app/mt_sim_fc.c
  src/app/mt_replay.c
  src/app/mt_default_desc.c
  src/app/mt_preset.c)
target_include_directories(mt_sim PRIVATE src/app src/core/math)
target_link_libraries(mt_sim PRIVATE core_math core_physics fc_sitl)
target_compile_definitions(mt_sim PRIVATE MT_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets")
if(MT_FC_BACKEND STREQUAL "cleanroom")
  target_compile_definitions(mt_sim PRIVATE MT_FC_BACKEND_CLEANROOM=1)
endif()
set_target_properties(mt_sim PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(MT_WERROR)
  target_compile_options(mt_sim PRIVATE
    $<$<C_COMPILER_ID:MSVC>:/W4;/WX>
    $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
endif()

if(MT_BUILD_TESTS)
  enable_testing()

  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  set(VECTORS_H "${CMAKE_CURRENT_BINARY_DIR}/generated/vectors.h")
  add_custom_command(
    OUTPUT "${VECTORS_H}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/gen_c_vectors.py"
            --vectors "${CMAKE_SOURCE_DIR}/research/04_aerodynamics/test_vectors"
            --out "${VECTORS_H}"
    DEPENDS "${CMAKE_SOURCE_DIR}/tools/gen_c_vectors.py"
    COMMENT "Generating det_math vectors.h")

  add_executable(test_detmath tests/unit/test_detmath.c "${VECTORS_H}")
  target_include_directories(test_detmath PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" src/core/math)
  target_link_libraries(test_detmath PRIVATE core_math)
  set_target_properties(test_detmath PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_detmath PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME det_math_gate COMMAND test_detmath)

  add_executable(test_core_math_extra tests/unit/test_core_math_extra.c)
  target_link_libraries(test_core_math_extra PRIVATE core_math)
  set_target_properties(test_core_math_extra PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_math_extra PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME core_math_extra COMMAND test_core_math_extra)

  add_executable(test_core_body tests/unit/test_core_body.c)
  target_include_directories(test_core_body PRIVATE src/core/math)
  target_link_libraries(test_core_body PRIVATE core_body core_math)
  set_target_properties(test_core_body PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_body PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME core_body_unit COMMAND test_core_body)

  add_executable(test_core_powertrain tests/unit/test_core_powertrain.c)
  target_link_libraries(test_core_powertrain PRIVATE core_powertrain core_math)
  set_target_properties(test_core_powertrain PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_powertrain PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME core_powertrain_unit COMMAND test_core_powertrain)

  add_executable(test_core_physics tests/unit/test_core_physics.c)
  target_include_directories(test_core_physics PRIVATE src/core/math)
  target_link_libraries(test_core_physics PRIVATE core_physics core_body core_powertrain core_math)
  set_target_properties(test_core_physics PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_physics PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME core_physics_unit COMMAND test_core_physics)

  add_executable(test_core_physics_refs tests/unit/test_core_physics_refs.c)
  target_include_directories(test_core_physics_refs PRIVATE src/core/math)
  target_link_libraries(test_core_physics_refs PRIVATE core_physics core_body core_powertrain core_math)
  set_target_properties(test_core_physics_refs PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_physics_refs PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME core_physics_refs COMMAND test_core_physics_refs)

  add_executable(test_fc_sitl tests/unit/test_fc_sitl.c)
  target_include_directories(test_fc_sitl PRIVATE src/core/math)
  target_link_libraries(test_fc_sitl PRIVATE fc_sitl core_math)
  set_target_properties(test_fc_sitl PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_fc_sitl PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  if(MT_FC_BACKEND STREQUAL "cleanroom")
    target_compile_definitions(test_fc_sitl PRIVATE MT_FC_SITL_CLEANROOM=1)
  endif()
  add_test(NAME fc_sitl_unit COMMAND test_fc_sitl)

  add_executable(test_replay tests/unit/test_replay.c src/app/mt_replay.c src/core/math/mt_xxh64.c)
  target_include_directories(test_replay PRIVATE src/app src/core/math)
  target_link_libraries(test_replay PRIVATE mt_deterministic)
  set_target_properties(test_replay PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_replay PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME replay_v1_v2 COMMAND test_replay "${CMAKE_CURRENT_BINARY_DIR}")

  add_executable(test_headers tests/headers_all.c)
  target_include_directories(test_headers PRIVATE include)
  add_test(NAME headers_compile COMMAND test_headers)

  add_executable(test_presets tests/unit/test_presets.c
    src/app/mt_preset.c src/app/mt_default_desc.c)
  target_include_directories(test_presets PRIVATE src/app src/core/math)
  target_link_libraries(test_presets PRIVATE core_physics core_body core_powertrain core_math)
  set_target_properties(test_presets PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_presets PRIVATE
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
  add_test(NAME preset_loader
    COMMAND test_presets
            "presets/drone_3_cinewhoop.json"
            "presets/drone_5_freestyle.json"
            "presets/drone_7_longrange.json")
  set_tests_properties(preset_loader PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

  add_test(NAME determinism_free_fall
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/run_determinism.py"
            --sim "$<TARGET_FILE:mt_sim>"
            --replay "${CMAKE_SOURCE_DIR}/tests/replays/free_fall.mtreplay"
            --golden "${CMAKE_SOURCE_DIR}/tests/determinism/golden/free_fall.hashes"
            --workdir "${CMAKE_CURRENT_BINARY_DIR}")

  foreach(scen hover step terminal crash)
    add_test(NAME det_${scen}
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/run_determinism.py"
              --sim "$<TARGET_FILE:mt_sim>"
              --replay "${CMAKE_SOURCE_DIR}/tests/replays/${scen}.mtreplay"
              --golden "${CMAKE_SOURCE_DIR}/tests/determinism/golden/${scen}.hashes"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/det_${scen}"
              --scenario ${scen})
  endforeach()

  if(MT_FC_BACKEND STREQUAL "cleanroom")
    add_test(NAME det_hover_fc
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/run_determinism.py"
              --sim "$<TARGET_FILE:mt_sim>"
              --replay "${CMAKE_SOURCE_DIR}/tests/replays/hover_fc.mtreplay"
              --golden "${CMAKE_SOURCE_DIR}/tests/determinism/golden/hover_fc.hashes"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/det_hover_fc"
              --scenario hover_fc)
  endif()
endif()

if(EMSCRIPTEN)
  set(MT_WASM_NODE_FLAGS -sENVIRONMENT=node -sEXIT_RUNTIME=1)
  foreach(tgt mt_sim test_replay test_presets)
    target_link_options(${tgt} PRIVATE ${MT_WASM_NODE_FLAGS}
      -sFILESYSTEM=1 -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1
      -sINITIAL_MEMORY=67108864 -sMAXIMUM_MEMORY=268435456
      -sSTACK_SIZE=1048576 -sMALLOC=emmalloc -sABORTING_MALLOC=0)
  endforeach()
  foreach(tgt test_detmath test_core_math_extra test_headers)
    target_link_options(${tgt} PRIVATE ${MT_WASM_NODE_FLAGS})
  endforeach()
  foreach(tgt test_core_body test_core_powertrain test_core_physics test_core_physics_refs)
    target_link_options(${tgt} PRIVATE ${MT_WASM_NODE_FLAGS})
  endforeach()
endif()
