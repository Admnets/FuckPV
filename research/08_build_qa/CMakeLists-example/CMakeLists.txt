# CMakeLists.txt — корневой пример сборки mt_fpv (C17 + SDL3 + glad2, CMake 3.28+, Ninja, Emscripten).
# В реальном репозитории лежит в корне; здесь — эталон для Agent 01/08. Престы: ../CMakePresets.json.
cmake_minimum_required(VERSION 3.28)
project(mt_fpv VERSION 0.1.0 LANGUAGES C)

# --- Политики и базовые настройки ---------------------------------------------------------
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)          # LTO запрещено (CONSTRAINTS R2, Agent 02 §6.3)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # /MT: без vcruntime DLL
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(MT_BUILD_TESTS   "Собирать тесты" ON)
option(MT_WERROR        "Предупреждения как ошибки для наших модулей" ON)
option(MT_HEADLESS      "Только headless-бинарь mt_sim (без окна/GL)" OFF)
option(MT_ENABLE_SDL    "Собирать mt_platform/render/app с SDL3" ON)
option(MT_ENABLE_VIEWER "Собирать mt_app (окно+рендер)" ON)
option(MT_ENABLE_WASM   "Web-конфигурация (Emscripten)" OFF)
option(MT_WASM_DEBUG    "WASM debug: ASSERTIONS=2, SAFE_HEAP=1" OFF)
set(MT_FC_BACKEND "betaflight" CACHE STRING "betaflight | stub")
set_property(CACHE MT_FC_BACKEND PROPERTY STRINGS betaflight stub)
set(MT_WASM_ENV "web" CACHE STRING "web | node")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(DeterminismFlags)
include(CheckDeps)
mt_check_deps_configure()
mt_add_deps_check_target()

set(MT_BF_SUBMODULE "${CMAKE_SOURCE_DIR}/third_party/betaflight")
set(MT_BF_EXPECTED_TAG "4.5.1")

# --- Вспомогательная функция для не-детерминированных модулей -----------------------------
function(mt_add_module name)
  cmake_parse_arguments(ARG "" "" "DEPS;SOURCES" ${ARGN})
  mt_assert_module_deps(${name} ${ARG_DEPS})
  add_library(${name} STATIC ${ARG_SOURCES})
  target_include_directories(${name} PUBLIC ${PROJECT_SOURCE_DIR}/include PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PUBLIC ${ARG_DEPS})
  set_target_properties(${name} PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
    INTERPROCEDURAL_OPTIMIZATION OFF POSITION_INDEPENDENT_CODE ON)
  if(MT_WERROR)
    target_compile_options(${name} PRIVATE
      $<$<C_COMPILER_ID:MSVC>:/W4;/WX>
      $<$<NOT:$<C_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>)
  endif()
endfunction()

# --- Математическое ядро и физика (детерминированные цели) --------------------------------
mt_add_deterministic_module(core_math SOURCES
  src/core/math/det_math.c src/core/math/vec.c src/core/math/quat.c
  src/core/math/rng.c src/core/math/xxh64.c)
mt_add_deterministic_module(core_units DEPS core_math SOURCES
  src/core/units/units.c src/core/units/frames.c)
mt_add_deterministic_module(core_body DEPS core_math core_units SOURCES
  src/core/body/body.c src/core/body/aero.c src/core/body/collide.c)
mt_add_deterministic_module(core_powertrain DEPS core_math core_units SOURCES
  src/core/powertrain/battery.c src/core/powertrain/motor.c src/core/powertrain/esc_bluejay.c)
mt_add_deterministic_module(core_physics DEPS core_body core_powertrain core_math core_units SOURCES
  src/core/physics/physics.c src/core/physics/snapshot.c src/core/physics/hash.c)

# --- fc_sitl: Betaflight 4.5.1 (копия в build/bf-src + патчи) или заглушка ----------------
if(MT_FC_BACKEND STREQUAL "betaflight")
  if(MSVC AND NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "Betaflight 4.5.1 использует GNU statement expressions и не собирается cl.exe. "
                        "Используйте пресет windows-clangcl или -DMT_FC_BACKEND=stub.")
  endif()
  if(NOT EXISTS "${MT_BF_SUBMODULE}/Makefile")
    message(FATAL_ERROR "Нет сабмодуля third_party/betaflight (тег ${MT_BF_EXPECTED_TAG}). "
                        "Выполните: git submodule update --init --recursive")
  endif()
  set(MT_BF_SRC "${CMAKE_BINARY_DIR}/bf-src")
  set(MT_BF_STAMP "${MT_BF_SRC}/.mt_patched")
  file(GLOB MT_BF_PATCHES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/fc_sitl/patches/*.patch")
  add_custom_command(
    OUTPUT "${MT_BF_STAMP}"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${MT_BF_SRC}"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${MT_BF_SUBMODULE}" "${MT_BF_SRC}"
    COMMAND ${CMAKE_COMMAND} -E chdir "${MT_BF_SRC}" git apply --whitespace=nowarn ${MT_BF_PATCHES}
    COMMAND ${CMAKE_COMMAND} -E touch "${MT_BF_STAMP}"
    DEPENDS ${MT_BF_PATCHES} "${MT_BF_SUBMODULE}/Makefile"
    COMMENT "Betaflight ${MT_BF_EXPECTED_TAG}: копия в build/bf-src + патч-сет"
    VERBATIM)
  add_custom_target(fc_sitl_bf_prepare DEPENDS "${MT_BF_STAMP}")
  include("${CMAKE_SOURCE_DIR}/src/fc_sitl/bf_sources.cmake")  # задаёт MT_BF_SOURCES (пути в bf-src)

  add_library(fc_sitl_bf STATIC ${MT_BF_SOURCES})
  add_dependencies(fc_sitl_bf fc_sitl_bf_prepare)
  target_include_directories(fc_sitl_bf PUBLIC "${MT_BF_SRC}/src/main" PRIVATE "${MT_BF_SRC}/src/main/target/SITL")
  target_link_libraries(fc_sitl_bf PUBLIC mt_deterministic)
  set_target_properties(fc_sitl_bf PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS ON
                                               INTERPROCEDURAL_OPTIMIZATION OFF)
  # clang-cl и gcc/clang принимают GNU-расширения Betaflight; никакого -Ofast/-Werror для upstream.
  target_compile_definitions(fc_sitl_bf PRIVATE FC_SITL_VIRTUAL_CLOCK=1 FC_SITL_SINGLE_THREAD=1)
  if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    target_compile_options(fc_sitl_bf PRIVATE -std=gnu17 -fno-omit-frame-pointer -Wno-unused-parameter -Wno-sign-compare)
  endif()

  mt_add_deterministic_module(fc_sitl_port DEPS core_math core_units fc_sitl_bf SOURCES
    src/fc_sitl/mt_fc_sitl.c src/fc_sitl/mt_fc_clock.c src/fc_sitl/mt_fc_periph.c
    src/fc_sitl/fc_sched_patch.c src/fc_sitl/fc_imu_model.c src/fc_sitl/fc_vspi.c
    src/fc_sitl/dev_icm42688p.c src/fc_sitl/dev_bmi270.c src/fc_sitl/dev_max7456.c
    src/fc_sitl/dev_w25q128.c src/fc_sitl/dev_crsf_rx.c src/fc_sitl/fc_vadc.c
    src/fc_sitl/fc_vuart.c src/fc_sitl/fc_msp_bridge.c src/fc_sitl/fc_osd_capture.c)
  target_include_directories(fc_sitl_port PRIVATE "${MT_BF_SRC}/src/main")
  mt_add_deterministic_module(fc_sitl DEPS fc_sitl_port core_math core_units SOURCES
    src/fc_sitl/fc_abi.c)
  target_include_directories(fc_sitl PRIVATE "${MT_BF_SRC}/src/main")
else()
  message(STATUS "MT_FC_BACKEND=stub: Betaflight не собирается (контрольная сборка MSVC/headless-тесты)")
  mt_add_deterministic_module(fc_sitl DEPS core_math core_units SOURCES src/stubs/fc_stub.c)
endif()

# --- CPU reference renderer (без GL, детерминирован, для golden-тестов и headless) ---------
mt_add_deterministic_module(rr_ref DEPS core_math core_units SOURCES src/render/ref/rr_ref.c)
target_include_directories(rr_ref PRIVATE src/render/include)

# --- Не-детерминированные модули (читают снапшоты, в хеш не входят) -----------------------
if(MT_ENABLE_SDL AND NOT MT_HEADLESS)
  find_package(SDL3 3.4 CONFIG QUIET)
  if(NOT SDL3_FOUND AND EXISTS "${CMAKE_SOURCE_DIR}/third_party/SDL/CMakeLists.txt")
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_GPU OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL)
  endif()
  if(NOT SDL3_FOUND AND NOT TARGET SDL3::SDL3-static)
    message(FATAL_ERROR "SDL3 >= 3.4 не найден: положите сабмодуль third_party/SDL или установите SDL3")
  endif()
  set(MT_SDL_TARGET $<IF:$<TARGET_EXISTS:SDL3::SDL3-static>,SDL3::SDL3-static,SDL3::SDL3>)

  add_library(mt_platform STATIC
    src/platform/sdl/mt_platform_sdl.c src/platform/sdl/mt_window_sdl.c
    src/platform/sdl/mt_gl_sdl.c src/platform/sdl/mt_audio_sdl.c)
  target_include_directories(mt_platform PUBLIC include)
  target_link_libraries(mt_platform PUBLIC ${MT_SDL_TARGET})
  set_target_properties(mt_platform PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)

  mt_add_module(platform_hid DEPS mt_platform SOURCES src/platform/hid/mt_hid_sdl.c src/platform/hid/mt_hid_web.c)
  mt_add_module(platform_fs  DEPS mt_platform SOURCES src/platform/fs/mt_fs_posix.c src/platform/fs/mt_fs_win32.c src/platform/fs/mt_fs_web.c)

  mt_add_module(audio_synth DEPS core_math SOURCES src/audio/as_synth.c src/audio/as_rotor.c src/audio/as_wind.c src/audio/as_mix.c)

  add_library(glad STATIC third_party/glad/src/gl.c)
  target_include_directories(glad PUBLIC third_party/glad/include)
  mt_add_module(render_retro DEPS core_math core_units mt_platform SOURCES
    src/render/rr_init.c src/render/rr_frame.c src/render/rr_batch.c src/render/rr_material.c
    src/render/rr_shader.c src/render/rr_texture.c src/render/rr_mesh.c
    src/render/gl/rr_gl.c src/render/gl/rr_gl_gl21.c src/render/gl/rr_gl_es2.c
    src/render/post/rr_post_fpv.c src/render/post/rr_post_crt.c)
  target_link_libraries(render_retro PRIVATE glad)
  mt_add_module(ui_layer DEPS render_retro core_math SOURCES
    src/ui/ui_main.c src/ui/ui_garage.c src/ui/ui_osd.c src/ui/ui_font.c)
endif()

# --- mt_sim: headless-бинарь (все платформы, в т.ч. WASM/Node) ----------------------------
add_executable(mt_sim
  src/app/mt_sim_main.c src/app/mt_replay.c src/app/mt_config.c src/app/mt_cli.c src/app/mt_hashlog.c)
target_include_directories(mt_sim PRIVATE src/app)
target_link_libraries(mt_sim PRIVATE core_physics fc_sitl rr_ref)
target_compile_features(mt_sim PRIVATE c_std_17)

# --- mt_app: окно + рендер + звук ---------------------------------------------------------
if(MT_ENABLE_VIEWER AND TARGET render_retro AND TARGET ui_layer)
  add_executable(mt_app src/app/main.c src/app/mt_app.c src/app/mt_replay.c src/app/mt_config.c src/app/mt_cli.c)
  target_include_directories(mt_app PRIVATE src/app)
  target_link_libraries(mt_app PRIVATE
    core_physics fc_sitl render_retro audio_synth ui_layer platform_hid platform_fs mt_platform)
  target_compile_features(mt_app PRIVATE c_std_17)
endif()

# --- Emscripten / WASM ---------------------------------------------------------------------
if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
  # mt_sim: Node + NODERAWFS (прямой доступ к ФС Node: --replay/--out работают как на desktop),
  # без ASYNCIFY/pthreads. Web-сборка mt_app использует JS-мост и MEMFS не включает.
  target_link_options(mt_sim PRIVATE
    -sENVIRONMENT=node -sFILESYSTEM=1 -sNODERAWFS=1 -sEXPORTED_FUNCTIONS=['_main'])
  set_target_properties(mt_sim PROPERTIES SUFFIX ".js")
  if(MT_WASM_DEBUG)
    target_link_options(mt_sim PRIVATE -sASSERTIONS=2 -sSAFE_HEAP=1)
  endif()
  if(TARGET mt_app)
    # Браузер: без MEMFS/preload уровней; .mtlvl грузятся JS-мостом fetch -> HEAPU8 -> rr_level_load.
    # -sASYNCIFY не используется; главный цикл — rAF в JS, вызывающий экспортированные mt_frame().
    target_link_options(mt_app PRIVATE
      -sENVIRONMENT=web,worker -sFILESYSTEM=0 -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=MTModule
      -sEXPORTED_FUNCTIONS=['_main','_mt_frame','_mt_wasm_alloc','_mt_wasm_free','_mt_level_submit']
      -sASYNCIFY=0 -sPTHREADS=0)
    set_target_properties(mt_app PROPERTIES SUFFIX ".html")
    if(MT_WASM_DEBUG)
      target_link_options(mt_app PRIVATE -sASSERTIONS=2 -sSAFE_HEAP=1)
    endif()
  endif()
else()
  if(MT_HEADLESS)
    set_target_properties(mt_sim PROPERTIES OUTPUT_NAME "mt_sim")
  endif()
endif()

# --- Тесты и установка --------------------------------------------------------------------
if(MT_BUILD_TESTS)
  enable_testing()
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
  else()
    message(STATUS "tests/CMakeLists.txt отсутствует — тесты будут добавлены Agent 08/01")
  endif()
endif()

install(TARGETS mt_sim RUNTIME DESTINATION .)
if(TARGET mt_app)
  install(TARGETS mt_app RUNTIME DESTINATION . BUNDLE DESTINATION .)
endif()
foreach(_d IN ITEMS levels presets shaders assets/baked LICENSES)
  if(EXISTS "${CMAKE_SOURCE_DIR}/${_d}")
    install(DIRECTORY "${_d}/" DESTINATION "${_d}")
  endif()
endforeach()
