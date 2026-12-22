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
# Флаги предупреждений: MSVC/clang-cl — /W4 /WX; GCC/Clang — -Wall -Wextra -Werror.
# clang-cl трактует -Wall как MSVC /Wall (-Weverything), поэтому ему нужен /W4.
if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
  set(MT_WARN_AS_ERROR_FLAGS /W4 /WX)
  if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    set(MT_TEST_WARN_AS_ERROR_FLAGS /W4 /WX)
  else()
    # MSVC cl: тесты исторически собираются без /W4 /WX (cleanroom CI не менять).
    set(MT_TEST_WARN_AS_ERROR_FLAGS "$<$<BOOL:0>:-Wall>")
  endif()
else()
  set(MT_WARN_AS_ERROR_FLAGS -Wall -Wextra -Werror)
  set(MT_TEST_WARN_AS_ERROR_FLAGS -Wall -Wextra -Werror)
endif()
option(MT_WERROR "Предупреждения как ошибки" ON)
option(MT_HEADLESS "Только headless-бинарь mt_sim" ON)
set(MT_FC_BACKEND "cleanroom" CACHE STRING "betaflight | cleanroom | stub")
set_property(CACHE MT_FC_BACKEND PROPERTY STRINGS betaflight cleanroom stub)
option(BF_PREPARE_FORCE "T-106: принудительная переподготовка bf-src (сброс stamp)" OFF)
# T-109: опциональный внешний кэш компиляции (sccache/ccache). По умолчанию OFF —
# без инструмента сборка идёт как раньше; compile_commands.json не меняется.
option(MT_COMPILER_CACHE "Внешний кэш компиляции sccache/ccache (если инструмент не найден — сборка без кэша)" OFF)
set(MT_COMPILER_CACHE_TOOL "auto" CACHE STRING "Инструмент кэша компиляции: auto | sccache | ccache")
set_property(CACHE MT_COMPILER_CACHE_TOOL PROPERTY STRINGS auto sccache ccache)
set(MT_COMPILER_CACHE_PROGRAM "" CACHE FILEPATH "Явный путь к sccache/ccache (пусто — поиск в PATH)")
if(MT_COMPILER_CACHE)
  if(MT_COMPILER_CACHE_TOOL STREQUAL "auto")
    set(_mt_cache_names sccache ccache)
  elseif(MT_COMPILER_CACHE_TOOL STREQUAL "sccache" OR MT_COMPILER_CACHE_TOOL STREQUAL "ccache")
    set(_mt_cache_names ${MT_COMPILER_CACHE_TOOL})
  else()
    message(FATAL_ERROR "MT_COMPILER_CACHE_TOOL=${MT_COMPILER_CACHE_TOOL} (ожидается auto | sccache | ccache)")
  endif()
  set(_mt_cache_prog "${MT_COMPILER_CACHE_PROGRAM}")
  if(NOT _mt_cache_prog)
    unset(_mt_cache_found CACHE)
    find_program(_mt_cache_found NAMES ${_mt_cache_names})
    set(_mt_cache_prog "${_mt_cache_found}")
  elseif(NOT EXISTS "${_mt_cache_prog}")
    message(WARNING "MT_COMPILER_CACHE_PROGRAM=${_mt_cache_prog} не существует — игнорируется")
    set(_mt_cache_prog "")
  endif()
  if(CMAKE_C_COMPILER_LAUNCHER)
    message(STATUS "MT: внешний кэш компиляции: используется CMAKE_C_COMPILER_LAUNCHER=${CMAKE_C_COMPILER_LAUNCHER}")
  elseif(_mt_cache_prog)
    set(CMAKE_C_COMPILER_LAUNCHER "${_mt_cache_prog}")
    message(STATUS "MT: внешний кэш компиляции: ${_mt_cache_prog} (${MT_COMPILER_CACHE_TOOL})")
  else()
    message(WARNING
      "MT_COMPILER_CACHE=ON, но инструмент (${_mt_cache_names}) не найден: сборка без кэша")
  endif()
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(DeterminismFlags)

# T-066 (ADR-030 §6): реализация строки версии публичного контракта mt_api.
mt_add_deterministic_module(mt_api SOURCES src/app/mt_api_version.c)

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

# T-069: camera core (lens/optics, view/vibration, video link, analog params).
mt_add_deterministic_module(camera DEPS core_math SOURCES
  src/ui/camera/camera.c
  src/ui/camera/camera_profiles.c)

# T-082: прикладной радиотракт/VTX (пресет VTX/антенны -> динамический SNR ->
# analog params для rr_frame_desc.analog).
mt_add_deterministic_module(video_link DEPS core_math camera render_retro SOURCES
  src/app/video_link.c)

# T-023: generated shader catalog (12 programs / 25 variants / 2 dialects)
# lives in the build tree; artifacts are never committed.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(MT_SHADER_GEN_DIR "${CMAKE_BINARY_DIR}/gen/shaders")
file(GLOB MT_SHADER_SOURCE_FILES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/shaders/src/*.glsl")
add_custom_command(
  OUTPUT "${MT_SHADER_GEN_DIR}/shader_catalog.c"
         "${MT_SHADER_GEN_DIR}/shader_catalog.h"
         "${MT_SHADER_GEN_DIR}/shader_manifest.json"
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/shader_gen.py"
          --shaders "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
          --out "${MT_SHADER_GEN_DIR}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/shader_gen.py"
          "${CMAKE_CURRENT_SOURCE_DIR}/shaders/variants.json"
          ${MT_SHADER_SOURCE_FILES}
  COMMENT "Generating render_retro shader catalog"
  VERBATIM)

# T-032 (ADR-028): minimal platform layer, hidden window + GL context
# (WGL on Windows, dlopen EGL/GLX on Linux, compile-time stub on Emscripten).
mt_add_deterministic_module(mt_platform SOURCES
  src/platform/mt_platform.c)
if(WIN32)
  target_link_libraries(mt_platform PUBLIC opengl32 gdi32 user32)
  target_compile_definitions(mt_platform PRIVATE _CRT_SECURE_NO_WARNINGS)
elseif(NOT EMSCRIPTEN)
  target_link_libraries(mt_platform PUBLIC ${CMAKE_DL_LIBS})
  target_compile_definitions(mt_platform PRIVATE _POSIX_C_SOURCE=200809L)
endif()

# T-073 (ADR-037): platform_hid — SDL3 3.4.22 HIDAPI на desktop, виртуальный/инъекционный
# бэкенд без SDL (-DMT_HID_VIRTUAL_ONLY=1) и web-заглушка на Emscripten.
option(MT_ENABLE_SDL "Собирать SDL3 3.4.22 (third_party/SDL) для desktop HID/платформы" ON)
option(MT_HID_VIRTUAL_ONLY "platform_hid без SDL: виртуальный/инъекционный бэкенд" OFF)

set(MT_HID_SOURCES
  src/platform/hid/platform_hid.c
  src/platform/hid/platform_hid_parse.c
  src/platform/hid/platform_hid_json.c)
set(MT_HID_BACKEND "virtual")
if(EMSCRIPTEN)
  list(APPEND MT_HID_SOURCES src/platform/hid/platform_hid_backend_web.c)
  set(MT_HID_BACKEND "web")
elseif(MT_HID_VIRTUAL_ONLY)
  list(APPEND MT_HID_SOURCES src/platform/hid/platform_hid_backend_virtual.c)
elseif(MT_ENABLE_SDL AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL/CMakeLists.txt")
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
  set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
  set(SDL_HIDAPI_LIBUSB OFF CACHE BOOL "" FORCE)
  # T-110: проект использует только video/events/joystick/hidapi/thread/timer
  # (ADR-037); остальные подсистемы SDL3 не вызываются и отключаются для
  # ускорения configure/сборки.
  set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
  set(SDL_GPU OFF CACHE BOOL "" FORCE)
  set(SDL_RENDER OFF CACHE BOOL "" FORCE)
  set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
  set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
  set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
  set(SDL_POWER OFF CACHE BOOL "" FORCE)
  set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
  set(SDL_TRAY OFF CACHE BOOL "" FORCE)
  add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL)
  list(APPEND MT_HID_SOURCES src/platform/hid/platform_hid_backend_desktop.c)
  set(MT_HID_BACKEND "desktop")
else()
  if(MT_ENABLE_SDL)
    message(WARNING
      "third_party/SDL не найден (submodule не инициализирован): platform_hid "
      "собирается с виртуальным бэкендом. Выполните: git submodule update --init third_party/SDL")
  endif()
  list(APPEND MT_HID_SOURCES src/platform/hid/platform_hid_backend_virtual.c)
endif()

mt_add_deterministic_module(platform_hid DEPS mt_platform SOURCES ${MT_HID_SOURCES})
target_compile_definitions(platform_hid PRIVATE _CRT_SECURE_NO_WARNINGS)
if(MT_HID_BACKEND STREQUAL "desktop")
  if(TARGET SDL3::SDL3-static)
    target_link_libraries(platform_hid PUBLIC SDL3::SDL3-static)
  elseif(TARGET SDL3-static)
    target_link_libraries(platform_hid PUBLIC SDL3-static)
  else()
    message(FATAL_ERROR "SDL3: не найдена статическая цель SDL3-static (ADR-037)")
  endif()
elseif(MT_HID_BACKEND STREQUAL "web")
  target_compile_definitions(platform_hid PRIVATE MT_HID_WEB=1)
else()
  target_compile_definitions(platform_hid PRIVATE MT_HID_VIRTUAL_ONLY=1)
endif()

# T-075: приватный SDL3-модуль окна/GL-контекста/событий для mt_app (ADR-037).
# Без SDL (submodule не инициализирован / MT_HID_VIRTUAL_ONLY=1) собирается
# заглушка; headless-путь mt_app работает, окно возвращает «GL недоступен».
if(NOT EMSCRIPTEN)
  add_library(mt_window_sdl STATIC src/platform/mt_window_sdl.c)
  target_include_directories(mt_window_sdl PUBLIC src/platform)
  target_link_libraries(mt_window_sdl PUBLIC mt_platform)
  target_compile_definitions(mt_window_sdl PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_target_properties(mt_window_sdl PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(mt_window_sdl PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
  endif()
  if(MT_HID_BACKEND STREQUAL "desktop")
    target_compile_definitions(mt_window_sdl PRIVATE
      MT_WINDOW_SDL_HAVE_SDL=1 SDL_MAIN_HANDLED=1)
    if(TARGET SDL3::SDL3-static)
      target_link_libraries(mt_window_sdl PUBLIC SDL3::SDL3-static)
    elseif(TARGET SDL3-static)
      target_link_libraries(mt_window_sdl PUBLIC SDL3-static)
    else()
      message(FATAL_ERROR "mt_window_sdl: не найдена статическая цель SDL3-static (ADR-037)")
    endif()
  else()
    target_compile_definitions(mt_window_sdl PRIVATE MT_WINDOW_SDL_HAVE_SDL=0)
  endif()
endif()

# T-074: UI layer (ui_layer.h v2, ADR-038) — night-crt-osd / Phosphor screens,
# 9 IBM Plex Sans R8 strike metrics; draws only via rr_draw_list_* (RR_PASS_UI).
mt_add_deterministic_module(ui_layer DEPS core_math render_retro core_physics fc_sitl platform_hid SOURCES
  src/ui/ui_hash.c
  src/ui/ui_text.c
  src/ui/ui_font_data.c
  src/ui/ui_core.c
  src/ui/ui_garage.c
  src/ui/ui_gfx.c
  src/ui/ui_calib.c
  src/ui/ui_input.c
  src/ui/ui_keys.c
  src/ui/ui_bf_bridge.c
  src/ui/ui_draw_core.c
  src/ui/ui_draw_screens.c
  src/ui/ui_draw_screens2.c
  src/ui/ui_render.c)
target_include_directories(ui_layer PRIVATE src/ui)

# render_retro: T-009 slice 1 — CPU .mtlvl loader/validator + GL stubs (no GL/glad/SDL).
# T-023 adds the shader runtime + generated catalog (no GL libraries linked).
# T-024 adds the GL core slice 1 (lifecycle/caps/RT/FBO/quality, no GL libraries).
# T-032 adds the desktop GL 2.1 loader (function pointers via mt_platform).
mt_add_deterministic_module(render_retro SOURCES
  src/render/rr_hash.c
  src/render/rr_cpu_api.c
  src/render/rr_core.c
  src/render/rr_draw.c
  src/render/rr_level.c
  src/render/rr_level_validate.c
  src/render/rr_level_sections.c
  src/render/rr_shader.c
  src/render/rr_gl_loader.c
  "${MT_SHADER_GEN_DIR}/shader_catalog.c")
target_include_directories(render_retro PRIVATE "${MT_SHADER_GEN_DIR}")
target_link_libraries(render_retro PUBLIC mt_platform)

if(MT_FC_BACKEND STREQUAL "stub")
  mt_add_deterministic_module(fc_sitl DEPS core_math SOURCES src/stubs/fc_stub.c)
elseif(MT_FC_BACKEND STREQUAL "cleanroom")
  # Web clean-room FC (план B2-A, ADR-021) за тем же include/mt_api/fc_sitl.h.
  mt_add_deterministic_module(fc_sitl DEPS core_math SOURCES
    src/fc_sitl/fc_cleanroom.c src/fc_sitl/fc_parity.c
    src/fc_sitl/fonts/fc_osd_font_data.c)
elseif(MT_FC_BACKEND STREQUAL "betaflight")
  # Desktop Betaflight 4.5.1 host-HAL (ADR-025, T-005/T-017). Первый срез:
  # submodule -> bf-src + патч-сет -> fc_sitl_bf (реальные исходники) + фасад.
  # T-017: Linux x86_64 (GCC) и Windows x86_64 (clang-cl; COFF/lld-link).
  set(MT_BF_PLATFORM "")
  if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND
     CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      set(MT_BF_PLATFORM "linux")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
      if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND
         CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        set(MT_BF_PLATFORM "windows-clang-cl")
      endif()
    endif()
  endif()
  if(MT_BF_PLATFORM STREQUAL "")
    message(FATAL_ERROR
      "MT_FC_BACKEND=betaflight (ADR-025) поддерживается на Linux x86_64 (GCC) "
      "и Windows x86_64 с clang-cl (COFF/MSVC-ABI). Используйте Linux/WSL2, "
      "Windows + clang-cl или -DMT_FC_BACKEND=cleanroom.")
  endif()
  if(MT_BF_PLATFORM STREQUAL "windows-clang-cl" AND
     NOT CMAKE_LINKER MATCHES "lld-link")
    message(FATAL_ERROR
      "MT_FC_BACKEND=betaflight на Windows clang-cl требует lld-link "
      "(CMAKE_LINKER=${CMAKE_LINKER}): MSVC link.exe объединяет секции bf_data/"
      "bf_bss в .data/.bss, и soft-reset BF не находит регионы. Укажите "
      "-DCMAKE_LINKER=<path>/lld-link.exe.")
  endif()
  if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(MT_BF_MSVC_FRONTEND TRUE)
    set(MT_BF_UPSTREAM_WARN_FLAGS "/w")
  else()
    set(MT_BF_MSVC_FRONTEND FALSE)
    set(MT_BF_UPSTREAM_WARN_FLAGS "-w")
  endif()
  set(MT_BF_HOST_WARN_FLAGS "${MT_WARN_AS_ERROR_FLAGS}")
  if(WIN32)
    # clang-cl/MSVC CRT: fopen/strcpy в тестах/CLI не должны давать C4996 при /WX.
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
  endif()
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(MT_BF_PLATFORM STREQUAL "windows-clang-cl" AND NOT Python3_Interpreter_FOUND)
    message(FATAL_ERROR
      "MT_FC_BACKEND=betaflight на Windows требует Python 3 (подготовка патчей и "
      "переименование COFF-секций); укажите -DPython3_EXECUTABLE=...")
  endif()
  set(MT_BF_SUBMODULE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/betaflight")
  if(NOT EXISTS "${MT_BF_SUBMODULE}/src/main/target/SITL/target.h")
    message(FATAL_ERROR
      "Не найден submodule third_party/betaflight (тег 4.5.1). Выполните: "
      "git submodule update --init --recursive")
  endif()
  set(MT_BF_SRC "${CMAKE_BINARY_DIR}/bf-src")
  set(MT_BF_PY_ARG "")
  if(Python3_Interpreter_FOUND)
    set(MT_BF_PY_ARG "-DPython3_EXECUTABLE=${Python3_EXECUTABLE}")
  endif()
  set(MT_BF_FORCE_ARG "-DBF_PREPARE_FORCE=OFF")
  if(BF_PREPARE_FORCE)
    set(MT_BF_FORCE_ARG "-DBF_PREPARE_FORCE=ON")
  endif()
  execute_process(
    COMMAND ${CMAKE_COMMAND}
      "-DBF_SUBMODULE_DIR=${MT_BF_SUBMODULE}"
      "-DBF_SRC_DIR=${MT_BF_SRC}"
      "-DBF_PATCH_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/patches"
      ${MT_BF_PY_ARG}
      ${MT_BF_FORCE_ARG}
      -P "${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/bf_host/prepare_betaflight.cmake"
    RESULT_VARIABLE MT_BF_PREP_RC)
  if(NOT MT_BF_PREP_RC EQUAL 0)
    message(FATAL_ERROR "Подготовка bf-src и патч-сета не удалась (код ${MT_BF_PREP_RC})")
  endif()

  # Реальное ядро Betaflight 4.5.1 (single-thread, без sockets/pthread) +
  # host-HAL шимы (T-008): контрольный цикл, scheduler/PID/mixer,
  # виртуальные gyro/accel, MSP RX, battery host-инъекция.
  set(MT_BF_UPSTREAM_SOURCES
    "${MT_BF_SRC}/src/main/common/maths.c"
    "${MT_BF_SRC}/src/main/common/filter.c"
    "${MT_BF_SRC}/src/main/common/crc.c"
    "${MT_BF_SRC}/src/main/common/printf.c"
    "${MT_BF_SRC}/src/main/common/typeconversion.c"
    "${MT_BF_SRC}/src/main/common/bitarray.c"
    "${MT_BF_SRC}/src/main/common/sensor_alignment.c"
    "${MT_BF_SRC}/src/main/common/streambuf.c"
    "${MT_BF_SRC}/src/main/common/encoding.c"
    "${MT_BF_SRC}/src/main/common/time.c"
    "${MT_BF_SRC}/src/main/build/debug.c"
    "${MT_BF_SRC}/src/main/build/version.c"
    "${MT_BF_SRC}/src/main/config/config.c"
    "${MT_BF_SRC}/src/main/config/feature.c"
    "${MT_BF_SRC}/src/main/fc/core.c"
    "${MT_BF_SRC}/src/main/fc/rc.c"
    "${MT_BF_SRC}/src/main/fc/rc_controls.c"
    "${MT_BF_SRC}/src/main/fc/rc_adjustments.c"
    "${MT_BF_SRC}/src/main/fc/rc_modes.c"
    "${MT_BF_SRC}/src/main/fc/runtime_config.c"
    "${MT_BF_SRC}/src/main/fc/controlrate_profile.c"
    "${MT_BF_SRC}/src/main/fc/dispatch.c"
    "${MT_BF_SRC}/src/main/fc/stats.c"
    "${MT_BF_SRC}/src/main/fc/tasks.c"
    "${MT_BF_SRC}/src/main/flight/imu.c"
    "${MT_BF_SRC}/src/main/flight/pid.c"
    "${MT_BF_SRC}/src/main/flight/pid_init.c"
    "${MT_BF_SRC}/src/main/flight/mixer.c"
    "${MT_BF_SRC}/src/main/flight/mixer_init.c"
    "${MT_BF_SRC}/src/main/flight/failsafe.c"
    "${MT_BF_SRC}/src/main/flight/position.c"
    "${MT_BF_SRC}/src/main/fc/board_info.c"
    "${MT_BF_SRC}/src/main/drivers/accgyro/accgyro_virtual.c"
    "${MT_BF_SRC}/src/main/drivers/accgyro/accgyro_mpu.c"
    "${MT_BF_SRC}/src/main/drivers/accgyro/accgyro_spi_icm426xx.c"
    "${MT_BF_SRC}/src/main/drivers/accgyro/accgyro_spi_bmi270.c"
    "${MT_BF_SRC}/src/main/drivers/accgyro/gyro_sync.c"
    "${MT_BF_SRC}/src/main/drivers/bus.c"
    "${MT_BF_SRC}/lib/main/BoschSensortec/BMI270-Sensor-API/bmi270_maximum_fifo.c"
    "${MT_BF_SRC}/src/main/drivers/adc.c"
    "${MT_BF_SRC}/src/main/drivers/motor.c"
    "${MT_BF_SRC}/src/main/drivers/serial.c"
    "${MT_BF_SRC}/src/main/drivers/display.c"
    "${MT_BF_SRC}/src/main/drivers/display_canvas.c"
    "${MT_BF_SRC}/src/main/drivers/max7456.c"
    "${MT_BF_SRC}/src/main/io/displayport_max7456.c"
    "${MT_BF_SRC}/src/main/io/displayport_msp.c"
    "${MT_BF_SRC}/src/main/osd/osd.c"
    "${MT_BF_SRC}/src/main/osd/osd_elements.c"
    "${MT_BF_SRC}/src/main/osd/osd_warnings.c"
    "${MT_BF_SRC}/src/main/drivers/flash.c"
    "${MT_BF_SRC}/src/main/drivers/flash_m25p16.c"
    "${MT_BF_SRC}/src/main/drivers/flash_w25m.c"
    "${MT_BF_SRC}/src/main/io/flashfs.c"
    "${MT_BF_SRC}/src/main/blackbox/blackbox.c"
    "${MT_BF_SRC}/src/main/blackbox/blackbox_encoding.c"
    "${MT_BF_SRC}/src/main/blackbox/blackbox_io.c"
    "${MT_BF_SRC}/src/main/io/beeper.c"
    "${MT_BF_SRC}/src/main/io/serial.c"
    "${MT_BF_SRC}/src/main/io/statusindicator.c"
    "${MT_BF_SRC}/src/main/io/piniobox.c"
    "${MT_BF_SRC}/src/main/msp/msp_box.c"
    "${MT_BF_SRC}/src/main/pg/pg.c"
    "${MT_BF_SRC}/src/main/pg/board.c"
    "${MT_BF_SRC}/src/main/pg/max7456.c"
    "${MT_BF_SRC}/src/main/pg/flash.c"
    "${MT_BF_SRC}/src/main/pg/vcd.c"
    "${MT_BF_SRC}/src/main/pg/displayport_profiles.c"
    "${MT_BF_SRC}/src/main/pg/gyrodev.c"
    "${MT_BF_SRC}/src/main/pg/rx.c"
    "${MT_BF_SRC}/src/main/pg/motor.c"
    "${MT_BF_SRC}/src/main/pg/scheduler.c"
    "${MT_BF_SRC}/src/main/pg/stats.c"
    "${MT_BF_SRC}/src/main/rx/rx.c"
    "${MT_BF_SRC}/src/main/rx/rx_bind.c"
    "${MT_BF_SRC}/src/main/rx/msp.c"
    "${MT_BF_SRC}/src/main/rx/msp_override.c"
    "${MT_BF_SRC}/src/main/scheduler/scheduler.c"
    "${MT_BF_SRC}/src/main/sensors/gyro.c"
    "${MT_BF_SRC}/src/main/sensors/gyro_init.c"
    "${MT_BF_SRC}/src/main/sensors/acceleration.c"
    "${MT_BF_SRC}/src/main/sensors/acceleration_init.c"
    "${MT_BF_SRC}/src/main/sensors/battery.c"
    "${MT_BF_SRC}/src/main/sensors/voltage.c"
    "${MT_BF_SRC}/src/main/sensors/current.c"
    "${MT_BF_SRC}/src/main/sensors/boardalignment.c"
    "${MT_BF_SRC}/src/main/sensors/initialisation.c"
    # T-013: MSP/CLI, CRSF RX, bidir DShot telemetry / RPM filter.
    "${MT_BF_SRC}/src/main/msp/msp.c"
    "${MT_BF_SRC}/src/main/msp/msp_serial.c"
    "${MT_BF_SRC}/src/main/msp/msp_build_info.c"
    "${MT_BF_SRC}/src/main/cli/cli.c"
    "${MT_BF_SRC}/src/main/cli/settings.c"
    "${MT_BF_SRC}/src/main/drivers/buf_writer.c"
    "${MT_BF_SRC}/src/main/common/strtol.c"
    "${MT_BF_SRC}/src/main/common/string_light.c"
    "${MT_BF_SRC}/src/main/common/printf_serial.c"
    "${MT_BF_SRC}/src/main/common/huffman.c"
    "${MT_BF_SRC}/src/main/common/huffman_table.c"
    "${MT_BF_SRC}/src/main/config/simplified_tuning.c"
    "${MT_BF_SRC}/src/main/pg/msp.c"
    "${MT_BF_SRC}/src/main/drivers/dshot.c"
    "${MT_BF_SRC}/src/main/flight/rpm_filter.c"
    "${MT_BF_SRC}/src/main/pg/rpm_filter.c"
    "${MT_BF_SRC}/src/main/rx/crsf.c"
    "${MT_BF_SRC}/src/main/build/build_config.c")
  # Файлы host-HAL: компилируются с -Wall -Wextra -Werror (upstream — -w).
  set(MT_BF_HOST_SOURCES
    "${MT_BF_SRC}/src/main/target/SITL/fc_host.c"
    "${MT_BF_SRC}/src/main/target/SITL/fc_vspi.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/bf_host/bf_host_clock.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/bf_host/bf_libm_shim.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/bf_host/bf_imu_model.c")
  add_library(fc_sitl_bf STATIC ${MT_BF_UPSTREAM_SOURCES} ${MT_BF_HOST_SOURCES})
  target_include_directories(fc_sitl_bf PRIVATE
    "${MT_BF_SRC}/src/main" "${MT_BF_SRC}/src/main/target/SITL"
    "${MT_BF_SRC}/lib/main/BoschSensortec/BMI270-Sensor-API"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/bf_host")
  target_compile_definitions(fc_sitl_bf PRIVATE
    SIMULATOR_BUILD SITL TARGET_FLASH_SIZE=2048
    __TARGET__="SITL" __REVISION__="4.5.1" __CONFIG_REVISION__="none")
  target_link_libraries(fc_sitl_bf PUBLIC mt_deterministic core_math)
  if(MT_BF_MSVC_FRONTEND)
    target_compile_options(fc_sitl_bf PRIVATE
      "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/bf_host/bf_host_compat.h")
  else()
    target_compile_options(fc_sitl_bf PRIVATE
      "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/fc_sitl/bf_host/bf_host_compat.h")
  endif()
  foreach(src IN LISTS MT_BF_UPSTREAM_SOURCES)
    set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "${MT_BF_UPSTREAM_WARN_FLAGS}")
  endforeach()
  foreach(src IN LISTS MT_BF_HOST_SOURCES)
    set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "${MT_BF_HOST_WARN_FLAGS}")
  endforeach()
  # T-018: MSP DisplayPort — штатный displayport_msp.c + PG-профиль MSP.
  # Макросы включаются точечно для этих файлов (common_pre.h видит USE_OSD
  # только после target.h; не меняем CLI settings/диффы остальных файлов).
  set_source_files_properties(
    "${MT_BF_SRC}/src/main/io/displayport_msp.c"
    "${MT_BF_SRC}/src/main/pg/displayport_profiles.c"
    PROPERTIES COMPILE_DEFINITIONS "USE_MSP_DISPLAYPORT=1;USE_OSD_SD=1")
  set_target_properties(fc_sitl_bf PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS ON
    INTERPROCEDURAL_OPTIMIZATION OFF)
  if(NOT WIN32)
    set_target_properties(fc_sitl_bf PROPERTIES POSITION_INDEPENDENT_CODE ON)
  endif()
  # Детерминированный soft-reset BF (между fc_create/fc_reset): .data/.bss
  # выносятся в секции bf_data/bf_bss (см. fc_host.c / bf_host_get_regions).
  # Linux: GNU objcopy --rename-section (ELF); Windows clang-cl: переименование
  # COFF-секций в .lib (llvm-objcopy не умеет --rename-section для COFF),
  # lld-link сохраняет имена входных секций в PE section table fallback.
  if(MT_BF_PLATFORM STREQUAL "windows-clang-cl")
    add_custom_command(TARGET fc_sitl_bf POST_BUILD
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/coff_rename_sections.py"
        "$<TARGET_FILE:fc_sitl_bf>"
      VERBATIM)
  else()
    find_program(MT_OBJCOPY objcopy REQUIRED)
    add_custom_command(TARGET fc_sitl_bf POST_BUILD
      COMMAND "${MT_OBJCOPY}"
        --rename-section .data=bf_data
        --rename-section .bss=bf_bss
        --rename-section .data.rel.local=bf_data_rl
        --rename-section .data.rel=bf_data_r
        "$<TARGET_FILE:fc_sitl_bf>"
      VERBATIM)
  endif()

  mt_add_deterministic_module(fc_sitl DEPS core_math SOURCES
    src/fc_sitl/fc_betaflight.c src/fc_sitl/fonts/fc_osd_font_data.c)
  target_include_directories(fc_sitl PRIVATE src/fc_sitl)
  target_link_libraries(fc_sitl PUBLIC fc_sitl_bf)
else()
  message(FATAL_ERROR "Неизвестный MT_FC_BACKEND=${MT_FC_BACKEND} (ожидается cleanroom | stub | betaflight)")
endif()

# T-026: deterministic CPU reference rasteriser (no GL/SDL/window) consuming the
# read-only CPU level image through rr_level_internal.h views.
mt_add_deterministic_module(rr_ref DEPS core_math core_physics fc_sitl render_retro
  SOURCES src/render/ref/rr_ref.c)
target_include_directories(rr_ref PRIVATE src/render)

if(NOT EMSCRIPTEN)
  # T-026: CLI wrapper (writes deterministic PNG via own stdlib encoder).
  add_executable(mt_ref_render tools/mt_ref_render.c)
  target_include_directories(mt_ref_render PRIVATE src/render)
  target_link_libraries(mt_ref_render PRIVATE rr_ref render_retro core_math mt_deterministic)
  if(NOT WIN32)
    target_link_libraries(mt_ref_render PRIVATE m)
  endif()
  set_target_properties(mt_ref_render PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(mt_ref_render PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
  endif()

  # T-029: deterministic C11 CPU lightmap baker (host-only, not for Emscripten).
  add_executable(mtbake
    tools/mtbake/mtbake.c
    tools/mtbake/mtb_math.c
    tools/mtbake/mtb_json.c
    tools/mtbake/mtb_scene.c
    tools/mtbake/mtb_bake.c
    tools/mtbake/mtb_report.c)
  target_include_directories(mtbake PRIVATE tools/mtbake src/core/math)
  target_link_libraries(mtbake PRIVATE core_math mt_deterministic)
  target_compile_definitions(mtbake PRIVATE _CRT_SECURE_NO_WARNINGS)
  if(NOT WIN32)
    target_link_libraries(mtbake PRIVATE m)
  endif()
  set_target_properties(mtbake PROPERTIES
    C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(mtbake PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
  endif()

  # T-032: real GL 2.1/headless smoke CLI (host-only, not for Emscripten).
  add_executable(mt_gl_smoke tools/mt_gl_smoke.c)
  target_include_directories(mt_gl_smoke PRIVATE src/render)
  target_link_libraries(mt_gl_smoke PRIVATE render_retro mt_platform rr_ref
    core_math mt_deterministic)
  target_compile_definitions(mt_gl_smoke PRIVATE _CRT_SECURE_NO_WARNINGS)
  if(NOT WIN32)
    target_link_libraries(mt_gl_smoke PRIVATE m)
  endif()
  set_target_properties(mt_gl_smoke PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(mt_gl_smoke PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
  endif()

  # T-072: deterministic test-frame PNG generator (analog channel + OSD on the
  # real render_retro GL post path); host-only, not for Emscripten.
  add_executable(mt_test_frames
    tools/mt_test_frames.c
    src/fc_sitl/fonts/fc_osd_font_data.c)
  target_include_directories(mt_test_frames PRIVATE src/render src/ui/camera
    src/fc_sitl/fonts)
  target_link_libraries(mt_test_frames PRIVATE render_retro mt_platform rr_ref
    camera core_math mt_deterministic)
  target_compile_definitions(mt_test_frames PRIVATE _CRT_SECURE_NO_WARNINGS)
  if(NOT WIN32)
    target_link_libraries(mt_test_frames PRIVATE m)
  endif()
  set_target_properties(mt_test_frames PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(mt_test_frames PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
  endif()

  # T-075: mt_app — первая картинка в видимом окне SDL3 (ADR-037): пресет +
  # уровень .mtlvl, cp_world + fc_ctx 8 кГц, камера, video_link (T-082), OSD
  # (font_rev -> rr_osd_set_font), rr_render_frame + present; --headless smoke.
  add_executable(mt_app
    src/app/mt_app.c
    src/app/mt_preset.c
    src/app/mt_sim_fc.c
    src/app/app_graphics.c
    src/app/app_settings.c
    src/app/app_hid_device.c
    src/app/app_ui_assets.c
    src/app/app_level_colliders.c
    src/app/app_loading.c
    src/app/app_bf_bridge.c)
  target_include_directories(mt_app PRIVATE src/app src/render src/platform src/ui
    src/platform/hid src/core/physics src/fc_sitl/bf_host)
  target_link_libraries(mt_app PRIVATE render_retro video_link camera
    core_physics fc_sitl core_math mt_api mt_window_sdl ui_layer platform_hid)
  target_compile_definitions(mt_app PRIVATE
    _CRT_SECURE_NO_WARNINGS
    MT_DEFAULT_LEVEL="${CMAKE_CURRENT_SOURCE_DIR}/levels/race_ring/race_ring.mtlvl"
    MT_DEFAULT_PRESET="${CMAKE_CURRENT_SOURCE_DIR}/presets/drone_5_freestyle.json"
    MT_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets"
    MT_LEVELS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/levels"
    MT_ASSETS_UI_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets/ui")
  if(MT_FC_BACKEND STREQUAL "cleanroom")
    target_compile_definitions(mt_app PRIVATE MT_FC_BACKEND_CLEANROOM=1)
  elseif(MT_FC_BACKEND STREQUAL "betaflight")
    target_compile_definitions(mt_app PRIVATE MT_FC_BACKEND_BETAFLIGHT=1)
  endif()
  if(MT_FC_BACKEND STREQUAL "betaflight")
    # T-102 (PP5, Q9): горячий TCP/MSP-мост Configurator к живому fc_ctx mt_app.
    target_sources(mt_app PRIVATE src/app/fc_bridge_io.c src/app/fc_bridge_transport.c)
    target_compile_definitions(mt_app PRIVATE FC_BRIDGE_IO_NO_LEGACY=1)
    if(WIN32)
      target_link_libraries(mt_app PRIVATE ws2_32)
    else()
      set_source_files_properties(src/app/fc_bridge_transport.c PROPERTIES
        COMPILE_DEFINITIONS "_POSIX_C_SOURCE=200809L")
    endif()
  endif()
  if(NOT WIN32)
    target_link_libraries(mt_app PRIVATE m)
  endif()
  set_target_properties(mt_app PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(mt_app PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
  endif()
endif()

add_executable(mt_sim
  src/app/mt_sim_main.c
  src/app/mt_sim_fc.c
  src/app/mt_replay.c
  src/app/mt_default_desc.c
  src/app/mt_preset.c)
target_include_directories(mt_sim PRIVATE src/app src/core/math)
target_link_libraries(mt_sim PRIVATE core_math core_physics fc_sitl mt_api)
target_compile_definitions(mt_sim PRIVATE MT_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets")
if(MT_FC_BACKEND STREQUAL "cleanroom")
  target_compile_definitions(mt_sim PRIVATE MT_FC_BACKEND_CLEANROOM=1)
elseif(MT_FC_BACKEND STREQUAL "betaflight")
  target_compile_definitions(mt_sim PRIVATE MT_FC_BACKEND_BETAFLIGHT=1)
endif()
set_target_properties(mt_sim PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(MT_WERROR)
  target_compile_options(mt_sim PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
endif()

if(MT_FC_BACKEND STREQUAL "betaflight")
  # T-019: TCP/serial MSP-мост виртуального VCP Betaflight к Configurator 10.x.
  # Отдельная цель только в betaflight-сборке; headless mt_sim/хеши не меняются.
  add_executable(fc_e2e_bridge
    src/app/fc_e2e_bridge.c
    src/app/fc_bridge_io.c
    src/app/fc_bridge_transport.c
    src/app/fc_msp_bridge.c
    src/app/mt_sim_fc.c
    src/app/mt_default_desc.c)
  target_include_directories(fc_e2e_bridge PRIVATE src/app src/core/math)
  target_link_libraries(fc_e2e_bridge PRIVATE core_math core_physics fc_sitl mt_api)
  set_target_properties(fc_e2e_bridge PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(WIN32)
    target_link_libraries(fc_e2e_bridge PRIVATE ws2_32)
  else()
    target_compile_definitions(fc_e2e_bridge PRIVATE _POSIX_C_SOURCE=200809L)
  endif()
  if(MT_WERROR)
    target_compile_options(fc_e2e_bridge PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
  endif()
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
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME det_math_gate COMMAND test_detmath)

  add_executable(test_core_math_extra tests/unit/test_core_math_extra.c)
  target_link_libraries(test_core_math_extra PRIVATE core_math)
  set_target_properties(test_core_math_extra PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_math_extra PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME core_math_extra COMMAND test_core_math_extra)

  add_executable(test_core_body tests/unit/test_core_body.c)
  target_include_directories(test_core_body PRIVATE src/core/body src/core/math)
  target_link_libraries(test_core_body PRIVATE core_body core_math)
  set_target_properties(test_core_body PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_body PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME core_body_unit COMMAND test_core_body)

  add_executable(test_core_powertrain tests/unit/test_core_powertrain.c)
  target_link_libraries(test_core_powertrain PRIVATE core_powertrain core_math)
  set_target_properties(test_core_powertrain PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_powertrain PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME core_powertrain_unit COMMAND test_core_powertrain)

  add_executable(test_core_physics tests/unit/test_core_physics.c)
  target_include_directories(test_core_physics PRIVATE src/core/math)
  target_link_libraries(test_core_physics PRIVATE core_physics core_body core_powertrain core_math)
  set_target_properties(test_core_physics PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_physics PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME core_physics_unit COMMAND test_core_physics)

  add_executable(test_core_physics_refs tests/unit/test_core_physics_refs.c)
  target_include_directories(test_core_physics_refs PRIVATE src/core/math)
  target_link_libraries(test_core_physics_refs PRIVATE core_physics core_body core_powertrain core_math)
  set_target_properties(test_core_physics_refs PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_core_physics_refs PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME core_physics_refs COMMAND test_core_physics_refs)

  add_executable(test_fc_sitl tests/unit/test_fc_sitl.c)
  target_include_directories(test_fc_sitl PRIVATE src/core/math)
  target_link_libraries(test_fc_sitl PRIVATE fc_sitl core_math)
  set_target_properties(test_fc_sitl PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_fc_sitl PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  if(MT_FC_BACKEND STREQUAL "cleanroom")
    target_compile_definitions(test_fc_sitl PRIVATE MT_FC_SITL_CLEANROOM=1)
  endif()
  add_test(NAME fc_sitl_unit COMMAND test_fc_sitl)

  # T-130/ADR-040: приватный профиль паритета (чистые функции, без fc_ctx).
  add_executable(test_fc_parity
    tests/unit/test_fc_parity.c src/fc_sitl/fc_parity.c)
  target_include_directories(test_fc_parity PRIVATE src/fc_sitl src/core/math)
  target_link_libraries(test_fc_parity PRIVATE core_math)
  set_target_properties(test_fc_parity PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_fc_parity PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME fc_parity_unit COMMAND test_fc_parity)

  # T-128: единый RC-центр и карта газ->мотор для cleanroom и Betaflight.
  # stub не реализует контур управления — тест для него не регистрируется.
  if(NOT MT_FC_BACKEND STREQUAL "stub")
    add_executable(test_rc_center_throttle tests/unit/test_rc_center_throttle.c)
    target_include_directories(test_rc_center_throttle PRIVATE src/fc_sitl/bf_host)
    target_link_libraries(test_rc_center_throttle PRIVATE fc_sitl core_math)
    set_target_properties(test_rc_center_throttle PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_rc_center_throttle PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    if(MT_FC_BACKEND STREQUAL "cleanroom")
      target_compile_definitions(test_rc_center_throttle PRIVATE MT_FC_BACKEND_CLEANROOM=1)
    elseif(MT_FC_BACKEND STREQUAL "betaflight")
      target_compile_definitions(test_rc_center_throttle PRIVATE MT_FC_BACKEND_BETAFLIGHT=1)
    endif()
    add_test(NAME rc_center_throttle COMMAND test_rc_center_throttle)
  endif()

  # T-134: единый профиль ADR-040 и согласованные дефолты приложения
  # (FC/RC/IMU/газ/висение/таймлайн) для cleanroom и Betaflight (вкл. WASM).
  if(NOT MT_FC_BACKEND STREQUAL "stub")
    add_executable(test_app_fc_defaults
      tests/unit/test_app_fc_defaults.c
      src/app/mt_sim_fc.c
      src/app/mt_default_desc.c)
    target_include_directories(test_app_fc_defaults PRIVATE src/app src/core/math)
    target_link_libraries(test_app_fc_defaults PRIVATE fc_sitl core_powertrain core_math mt_api)
    set_target_properties(test_app_fc_defaults PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_app_fc_defaults PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    if(MT_FC_BACKEND STREQUAL "cleanroom")
      target_compile_definitions(test_app_fc_defaults PRIVATE MT_FC_BACKEND_CLEANROOM=1)
    elseif(MT_FC_BACKEND STREQUAL "betaflight")
      target_compile_definitions(test_app_fc_defaults PRIVATE MT_FC_BACKEND_BETAFLIGHT=1)
    endif()
    add_test(NAME app_fc_defaults COMMAND test_app_fc_defaults)
  endif()

  # T-092 / HR-002-PP4: e2e-проверка управления полётом (стики -> рейты/наклон)
  # для обеих сборок: детерминированный прогон cp_step + fc_step с идеальным IMU.
  add_executable(test_flight_control_e2e
    tests/unit/test_flight_control_e2e.c
    src/app/mt_sim_fc.c
    src/app/mt_default_desc.c)
  target_include_directories(test_flight_control_e2e PRIVATE src/app src/core/math src/fc_sitl)
  target_link_libraries(test_flight_control_e2e PRIVATE fc_sitl core_physics core_math)
  set_target_properties(test_flight_control_e2e PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(NOT MSVC)
    target_link_libraries(test_flight_control_e2e PRIVATE m)
  endif()
  if(MT_WERROR)
    target_compile_options(test_flight_control_e2e PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  if(MT_FC_BACKEND STREQUAL "cleanroom")
    target_compile_definitions(test_flight_control_e2e PRIVATE MT_FC_BACKEND_CLEANROOM=1)
  elseif(MT_FC_BACKEND STREQUAL "betaflight")
    target_compile_definitions(test_flight_control_e2e PRIVATE MT_FC_BACKEND_BETAFLIGHT=1)
  endif()
  add_test(NAME flight_control_e2e COMMAND test_flight_control_e2e)

  # T-133: e2e-набор `flight_control_parity`. C-тест гоняет общую матрицу
  # сценариев под текущий бэкенд, считает метрики Level A/B одинаковым кодом
  # и выдаёт их в JSON. Прямое сравнение CR vs BF делает Python-компаратор
  # (--a / --b — пути к двум бинарникам из разных build-деревьев).
  add_executable(test_flight_control_parity
    tests/unit/test_flight_control_parity.c
    src/app/mt_sim_fc.c
    src/app/mt_default_desc.c)
  target_include_directories(test_flight_control_parity PRIVATE
    src/app src/core/math src/fc_sitl)
  target_link_libraries(test_flight_control_parity PRIVATE fc_sitl core_physics core_math)
  set_target_properties(test_flight_control_parity PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(NOT MSVC)
    target_link_libraries(test_flight_control_parity PRIVATE m)
  endif()
  if(MT_WERROR)
    target_compile_options(test_flight_control_parity PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  if(MT_FC_BACKEND STREQUAL "cleanroom")
    target_compile_definitions(test_flight_control_parity PRIVATE MT_FC_BACKEND_CLEANROOM=1)
  elseif(MT_FC_BACKEND STREQUAL "betaflight")
    target_compile_definitions(test_flight_control_parity PRIVATE MT_FC_BACKEND_BETAFLIGHT=1)
  endif()
  # Метки/таймауты по образцу существующих тестов: fast = быстрый срез
  # (~3-5 с/бэкенд) в default `ctest -LE slow`; slow = полная матрица
  # (~12-15 с/бэкенд) в `ctest -L slow`; comparator без peer-бинарника
  # возвращает SKIP (77), чтобы default-ctest с одним бэкендом был зелёным.
  add_test(NAME flight_control_parity_fast
    COMMAND test_flight_control_parity --fast)
  set_tests_properties(flight_control_parity_fast PROPERTIES
    LABELS "fast;parity" TIMEOUT 120)
  add_test(NAME flight_control_parity
    COMMAND test_flight_control_parity)
  set_tests_properties(flight_control_parity PROPERTIES
    LABELS "slow;parity" TIMEOUT 300)
  set(MT_PARITY_PEER_BIN "" CACHE FILEPATH
    "test_flight_control_parity из сборки с другим MT_FC_BACKEND (CR <-> BF)")
  add_test(NAME flight_control_parity_compare_fast
    COMMAND ${Python3_EXECUTABLE}
      "${CMAKE_SOURCE_DIR}/tests/tooling/compare_flight_parity.py"
      --fast
      --a "$<TARGET_FILE:test_flight_control_parity>"
      --b "${MT_PARITY_PEER_BIN}")
  set_tests_properties(flight_control_parity_compare_fast PROPERTIES
    LABELS "fast;parity" SKIP_RETURN_CODE 77 TIMEOUT 180)
  add_test(NAME flight_control_parity_compare
    COMMAND ${Python3_EXECUTABLE}
      "${CMAKE_SOURCE_DIR}/tests/tooling/compare_flight_parity.py"
      --a "$<TARGET_FILE:test_flight_control_parity>"
      --b "${MT_PARITY_PEER_BIN}")
  set_tests_properties(flight_control_parity_compare PROPERTIES
    LABELS "slow;parity" SKIP_RETURN_CODE 77 TIMEOUT 300)

  if(MT_FC_BACKEND STREQUAL "betaflight")
    add_executable(test_fc_sitl_bf_smoke tests/unit/test_fc_sitl_bf_smoke.c)
    target_link_libraries(test_fc_sitl_bf_smoke PRIVATE fc_sitl core_math)
    set_target_properties(test_fc_sitl_bf_smoke PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_smoke PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_smoke COMMAND test_fc_sitl_bf_smoke)

    add_executable(test_fc_sitl_bf_vspi tests/unit/test_fc_sitl_bf_vspi.c)
    target_include_directories(test_fc_sitl_bf_vspi PRIVATE src/fc_sitl/bf_host)
    target_link_libraries(test_fc_sitl_bf_vspi PRIVATE fc_sitl core_math)
    set_target_properties(test_fc_sitl_bf_vspi PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_vspi PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_vspi COMMAND test_fc_sitl_bf_vspi)

    add_executable(test_fc_sitl_bf_osd_bb tests/unit/test_fc_sitl_bf_osd_bb.c)
    target_include_directories(test_fc_sitl_bf_osd_bb PRIVATE src/fc_sitl/bf_host)
    target_link_libraries(test_fc_sitl_bf_osd_bb PRIVATE fc_sitl core_math)
    set_target_properties(test_fc_sitl_bf_osd_bb PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_osd_bb PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_osd_bb COMMAND test_fc_sitl_bf_osd_bb)

    add_executable(test_fc_sitl_bf_msp tests/unit/test_fc_sitl_bf_msp.c)
    target_include_directories(test_fc_sitl_bf_msp PRIVATE src/fc_sitl/bf_host)
    target_link_libraries(test_fc_sitl_bf_msp PRIVATE fc_sitl core_math)
    set_target_properties(test_fc_sitl_bf_msp PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_msp PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_msp COMMAND test_fc_sitl_bf_msp
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/bf_configurator_e2e_transcript.hex")

    add_executable(test_fc_sitl_bf_imu_noise tests/unit/test_fc_sitl_bf_imu_noise.c)
    target_include_directories(test_fc_sitl_bf_imu_noise PRIVATE src/fc_sitl/bf_host)
    target_link_libraries(test_fc_sitl_bf_imu_noise PRIVATE fc_sitl core_math)
    set_target_properties(test_fc_sitl_bf_imu_noise PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_imu_noise PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_imu_noise COMMAND test_fc_sitl_bf_imu_noise)

    # T-127: e2e-сценарии RC smoothing (ранний arm/газ и высокий газ) — только
    # betaflight-бэкенд, где реальный pt3-фильтр BF инициализируется на 1.0 с.
    add_executable(test_fc_sitl_bf_rc_smoothing
      tests/unit/test_fc_sitl_bf_rc_smoothing.c
      src/app/mt_sim_fc.c
      src/app/mt_default_desc.c)
    target_include_directories(test_fc_sitl_bf_rc_smoothing
      PRIVATE src/app src/fc_sitl/bf_host src/core/math)
    target_link_libraries(test_fc_sitl_bf_rc_smoothing
      PRIVATE fc_sitl core_physics core_math)
    if(NOT MSVC)
      # T-127: тест считает наклон через acosf; на Linux/libm линкуется явно,
      # на Windows (clang-cl/MSVC) `acosf` доступен из CRT.
      target_link_libraries(test_fc_sitl_bf_rc_smoothing PRIVATE m)
    endif()
    set_target_properties(test_fc_sitl_bf_rc_smoothing PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_rc_smoothing PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_rc_smoothing COMMAND test_fc_sitl_bf_rc_smoothing)

    # T-016 (AUDIT-006 A-005): информативный bench-harness (строки BENCH ... us/tick),
    # без порогов по времени; методика — docs/perf/fc_sitl.md.
    add_executable(test_fc_sitl_bf_bench tests/unit/test_fc_sitl_bf_bench.c)
    target_link_libraries(test_fc_sitl_bf_bench PRIVATE fc_sitl core_math)
    set_target_properties(test_fc_sitl_bf_bench PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_bench PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_bench COMMAND test_fc_sitl_bf_bench)

    # T-019: автотест MSP-моста (framing/частичные кадры/reconnect и
    # инвариантность fc_state_hash/sim_state_hash к MSP/CLI-трафику).
    add_executable(test_fc_sitl_bf_bridge
      tests/unit/test_fc_sitl_bf_bridge.c
      src/app/fc_msp_bridge.c
      src/app/fc_bridge_transport.c
      src/app/fc_bridge_io.c
      src/app/mt_sim_fc.c
      src/app/mt_default_desc.c)
    target_include_directories(test_fc_sitl_bf_bridge PRIVATE src/app src/core/math)
    target_link_libraries(test_fc_sitl_bf_bridge PRIVATE fc_sitl core_math core_physics)
    set_target_properties(test_fc_sitl_bf_bridge PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(WIN32)
      target_link_libraries(test_fc_sitl_bf_bridge PRIVATE ws2_32)
    else()
      target_compile_definitions(test_fc_sitl_bf_bridge PRIVATE _POSIX_C_SOURCE=200809L)
    endif()
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_bridge PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_bridge COMMAND test_fc_sitl_bf_bridge)

    # T-078: загрузка OSD-шрифтов/стартовых картинок (MSP_OSD_CHAR_WRITE ->
    # MAX7456 NVM -> fc_osd_font/font_rev), логотип 160..255 в кадре.
    add_executable(test_fc_sitl_bf_osd_upload tests/unit/test_fc_sitl_bf_osd_upload.c)
    target_include_directories(test_fc_sitl_bf_osd_upload PRIVATE src/fc_sitl/bf_host)
    target_link_libraries(test_fc_sitl_bf_osd_upload PRIVATE fc_sitl core_math)
    set_target_properties(test_fc_sitl_bf_osd_upload PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_fc_sitl_bf_osd_upload PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME fc_sitl_bf_osd_upload COMMAND test_fc_sitl_bf_osd_upload)
  endif()

  add_executable(test_replay tests/unit/test_replay.c src/app/mt_replay.c src/core/math/mt_xxh64.c)
  target_include_directories(test_replay PRIVATE src/app src/core/math)
  target_link_libraries(test_replay PRIVATE mt_deterministic)
  set_target_properties(test_replay PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_replay PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME replay_v1_v2 COMMAND test_replay "${CMAKE_CURRENT_BINARY_DIR}")

  add_executable(test_headers tests/headers_all.c)
  target_include_directories(test_headers PRIVATE include)
  add_test(NAME headers_compile COMMAND test_headers)

  # T-069: camera core unit test (lens/view/vib/link/analog/post mask).
  add_executable(test_camera tests/unit/test_camera.c)
  target_include_directories(test_camera PRIVATE src/ui/camera)
  target_link_libraries(test_camera PRIVATE camera core_math)
  set_target_properties(test_camera PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_camera PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME camera_unit COMMAND test_camera)

  # T-069: camera profiles P1-P5 (+16:9 variants) golden test.
  add_executable(test_camera_profiles tests/unit/test_camera_profiles.c)
  target_include_directories(test_camera_profiles PRIVATE src/ui/camera)
  target_link_libraries(test_camera_profiles PRIVATE camera core_math)
  set_target_properties(test_camera_profiles PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_camera_profiles PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME camera_profiles_unit COMMAND test_camera_profiles)

  # T-074: ui_layer unit/contract/golden tests (mock rr_draw_list + platform_hid stubs, no GL).
  add_executable(test_ui_layer tests/unit/test_ui_layer.c)
  target_include_directories(test_ui_layer PRIVATE src/ui)
  target_link_libraries(test_ui_layer PRIVATE ui_layer core_math)
  set_target_properties(test_ui_layer PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_ui_layer PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME ui_layer_unit COMMAND test_ui_layer)
  # T-149: таблица этапов и монотонный прогресс реальной загрузки уровня.
  add_executable(test_app_loading
    tests/unit/test_app_loading.c
    src/app/app_loading.c)
  target_include_directories(test_app_loading PRIVATE src/app src/ui)
  set_target_properties(test_app_loading PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_app_loading PRIVATE ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME app_loading_unit COMMAND test_app_loading)
  # T-114: settings_graphics.json (пресеты/Custom/валидация/миграция/GPU).
  add_executable(test_app_graphics
    tests/unit/test_app_graphics.c
    src/app/app_graphics.c)
  target_include_directories(test_app_graphics PRIVATE src/app src/ui
    "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(test_app_graphics PRIVATE ui_layer core_math)
  set_target_properties(test_app_graphics PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_app_graphics PRIVATE ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME app_graphics_unit COMMAND test_app_graphics)
  # T-144: settings_calibration.json v2 по устройствам, миграция v1, ключи и политика.
  add_executable(test_app_calibration
    tests/unit/test_app_calibration.c
    src/app/app_settings.c
    src/app/app_graphics.c)
  target_include_directories(test_app_calibration PRIVATE src/app src/ui src/platform/hid
    src/fc_sitl/bf_host "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(test_app_calibration PRIVATE ui_layer core_math platform_hid)
  set_target_properties(test_app_calibration PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_app_calibration PRIVATE ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME app_calibration_unit COMMAND test_app_calibration)
  # T-102: горячий TCP/MSP-мост Betaflight Configurator (app_bf_bridge):
  # cleanroom/stub — недоступен; betaflight — реальный loopback TCP + MSP.
  add_executable(test_app_bf_bridge
    tests/unit/test_app_bf_bridge.c
    src/app/app_bf_bridge.c)
  target_include_directories(test_app_bf_bridge PRIVATE src/app src/core/math
    src/fc_sitl/bf_host "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(test_app_bf_bridge PRIVATE core_math core_physics fc_sitl mt_api)
  if(MT_FC_BACKEND STREQUAL "betaflight")
    target_sources(test_app_bf_bridge PRIVATE
      src/app/fc_bridge_io.c
      src/app/fc_bridge_transport.c
      src/app/mt_sim_fc.c
      src/app/mt_default_desc.c)
    target_compile_definitions(test_app_bf_bridge PRIVATE
      MT_FC_BACKEND_BETAFLIGHT=1 FC_BRIDGE_IO_NO_LEGACY=1)
    if(WIN32)
      target_link_libraries(test_app_bf_bridge PRIVATE ws2_32)
    else()
      set_source_files_properties(src/app/fc_bridge_transport.c PROPERTIES
        COMPILE_DEFINITIONS "_POSIX_C_SOURCE=200809L")
    endif()
  endif()
  set_target_properties(test_app_bf_bridge PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_app_bf_bridge PRIVATE ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME app_bf_bridge_test COMMAND test_app_bf_bridge)
  # T-073: platform_hid unit test (виртуальный/инъекционный бэкенд; публичный контракт).
  add_executable(test_platform_hid tests/unit/test_platform_hid.c)
  target_include_directories(test_platform_hid PRIVATE src/platform/hid)
  target_link_libraries(test_platform_hid PRIVATE platform_hid)
  set_target_properties(test_platform_hid PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_platform_hid PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  if(MT_HID_BACKEND STREQUAL "virtual")
    target_compile_definitions(test_platform_hid PRIVATE MT_HID_TEST_VIRTUAL=1)
  endif()
  add_test(NAME platform_hid_unit COMMAND test_platform_hid)
  if(MT_HID_BACKEND STREQUAL "desktop")
    add_executable(test_platform_hid_smoke tests/unit/test_platform_hid_smoke.c)
    target_include_directories(test_platform_hid_smoke PRIVATE src/platform/hid)
    target_link_libraries(test_platform_hid_smoke PRIVATE platform_hid)
    set_target_properties(test_platform_hid_smoke PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_platform_hid_smoke PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME platform_hid_smoke COMMAND test_platform_hid_smoke)
  endif()
  if(NOT EMSCRIPTEN)
    add_executable(test_platform_hid_bench tests/unit/test_platform_hid_bench.c)
    target_include_directories(test_platform_hid_bench PRIVATE src/platform/hid)
    target_link_libraries(test_platform_hid_bench PRIVATE platform_hid)
    set_target_properties(test_platform_hid_bench PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_platform_hid_bench PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME platform_hid_bench COMMAND test_platform_hid_bench)
  endif()

  # T-082: радиотракт/VTX — video_link в пресетах, дом пилота = спавн уровня,
  # динамический SNR/окклюзия/Френель, analog-параметры, AGC/freeze, детерминизм.
  add_executable(test_video_link tests/unit/test_video_link.c
    src/app/mt_preset.c)
  target_include_directories(test_video_link PRIVATE src/app src/core/math)
  target_link_libraries(test_video_link PRIVATE video_link render_retro camera
    core_math core_physics core_body core_powertrain)
  set_target_properties(test_video_link PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_video_link PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME video_link_unit COMMAND test_video_link
    "${CMAKE_CURRENT_SOURCE_DIR}/presets/drone_3_cinewhoop.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/presets/drone_5_freestyle.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/presets/drone_7_longrange.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/levels/race_ring/race_ring.mtlvl"
    "${CMAKE_CURRENT_SOURCE_DIR}/levels/bando/bando.mtlvl")

  # T-066 (ADR-030 §6): контракт версии mt_api — строка "1.1" и макросы.
  add_executable(test_api_version tests/unit/test_api_version.c)
  target_link_libraries(test_api_version PRIVATE mt_api)
  set_target_properties(test_api_version PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_api_version PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME api_version_contract COMMAND test_api_version)

  add_executable(test_presets tests/unit/test_presets.c
    src/app/mt_preset.c src/app/mt_default_desc.c)
  target_include_directories(test_presets PRIVATE src/app src/core/math)
  target_link_libraries(test_presets PRIVATE core_physics core_body core_powertrain core_math)
  set_target_properties(test_presets PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_presets PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME preset_loader
    COMMAND test_presets
            "presets/drone_3_cinewhoop.json"
            "presets/drone_5_freestyle.json"
            "presets/drone_7_longrange.json")
  set_tests_properties(preset_loader PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

  add_executable(test_render_retro_level tests/unit/test_render_retro_level.c)
  target_include_directories(test_render_retro_level PRIVATE src/render)
  target_link_libraries(test_render_retro_level PRIVATE render_retro)
  set_target_properties(test_render_retro_level PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_render_retro_level PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME mtlvl_unit COMMAND test_render_retro_level
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl")

  if(NOT EMSCRIPTEN)
    # T-094 (HR-002-2e): перенос COLL .mtlvl в физический мир (OBB/материалы) —
    # дрон садится на верх коллайдера уровня (wall race_ring, convex silo bando),
    # а без коллайдеров проваливается; детерминизм двух прогонов. Host-only:
    # тест читает файлы уровней с диска (в WASM-сборке не регистрируется).
    add_executable(test_level_colliders
      tests/unit/test_level_colliders.c
      src/app/app_level_colliders.c
      src/app/mt_preset.c)
    target_include_directories(test_level_colliders PRIVATE
      src/app src/render src/core/physics src/core/math)
    target_link_libraries(test_level_colliders PRIVATE
      render_retro core_physics core_body core_powertrain core_math mt_api)
    if(NOT WIN32)
      target_link_libraries(test_level_colliders PRIVATE m)
    endif()
    target_compile_definitions(test_level_colliders PRIVATE
      MT_LEVELS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/levels"
      MT_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets")
    set_target_properties(test_level_colliders PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_level_colliders PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME level_colliders_test COMMAND test_level_colliders)

    # T-125: устойчивая контактная опора на земле (4 сферы в точках лучей,
    # дедупликация ground_y_m/OBB-пола, покой на 3"/5"/7" и yaw 0/30/60/90,
    # наклонные/краевые поверхности, посадка, равенство тяг в покое).
    add_executable(test_ground_support
      tests/unit/test_ground_support.c
      src/app/mt_preset.c)
    target_include_directories(test_ground_support PRIVATE
      src/app src/core/body src/core/physics src/core/math)
    target_link_libraries(test_ground_support PRIVATE
      core_physics core_body core_powertrain core_math mt_api)
    if(NOT WIN32)
      target_link_libraries(test_ground_support PRIVATE m)
    endif()
    target_compile_definitions(test_ground_support PRIVATE
      MT_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets")
    set_target_properties(test_ground_support PROPERTIES
      C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MT_WERROR)
      target_compile_options(test_ground_support PRIVATE
        ${MT_TEST_WARN_AS_ERROR_FLAGS})
    endif()
    add_test(NAME ground_support_test COMMAND test_ground_support
      "${CMAKE_CURRENT_SOURCE_DIR}/presets/drone_3_cinewhoop.json"
      "${CMAKE_CURRENT_SOURCE_DIR}/presets/drone_5_freestyle.json"
      "${CMAKE_CURRENT_SOURCE_DIR}/presets/drone_7_longrange.json")
  endif()

  # T-023: mock-GL shader runtime test (render_retro already contains rr_shader.c
  # and the generated catalog; mock table supplies all GL calls, no real GL).
  add_executable(test_rr_shader tests/unit/test_rr_shader.c)
  target_include_directories(test_rr_shader PRIVATE
    src/render "${MT_SHADER_GEN_DIR}")
  target_link_libraries(test_rr_shader PRIVATE render_retro)
  set_target_properties(test_rr_shader PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_rr_shader PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME render_retro_shader_unit COMMAND test_rr_shader)

  # T-024: mock-GL GL-core test (lifecycle/caps/RT/FBO/quality/shader init,
  # mock table supplies all GL calls, no real GL).
  add_executable(test_rr_core tests/unit/test_rr_core.c)
  target_include_directories(test_rr_core PRIVATE
    src/render "${MT_SHADER_GEN_DIR}")
  target_link_libraries(test_rr_core PRIVATE render_retro)
  set_target_properties(test_rr_core PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_rr_core PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME render_retro_core_unit COMMAND test_rr_core)

  # T-026: CPU reference rasteriser unit test (no GL). Uses the existing
  # example fixture (zero geometry) and the synthetic asset fixture.
  add_executable(test_rr_ref tests/unit/test_rr_ref.c)
  target_include_directories(test_rr_ref PRIVATE src/render)
  target_link_libraries(test_rr_ref PRIVATE rr_ref render_retro)
  set_target_properties(test_rr_ref PROPERTIES
    C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  if(MT_WERROR)
    target_compile_options(test_rr_ref PRIVATE
      ${MT_TEST_WARN_AS_ERROR_FLAGS})
  endif()
  add_test(NAME render_retro_ref_unit COMMAND test_rr_ref
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl"
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/synthetic_assets.mtlvl")

  add_test(NAME mtool_mtlvl
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mtlvl_build.py"
            --tool "${CMAKE_SOURCE_DIR}/tools/mtlvl_build.py"
            --json "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.json"
            --mlvl "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl"
            --c-checker "$<TARGET_FILE:test_render_retro_level>")

  add_test(NAME mtool_mtlvl_1_1
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mtlvl_1_1.py"
            --tool "${CMAKE_SOURCE_DIR}/tools/mtlvl_build.py"
            --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
            --json "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.json"
            --mlvl "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl")

  add_test(NAME mtool_mtlvl_t063
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mtlvl_t063.py"
            --tool "${CMAKE_SOURCE_DIR}/tools/mtlvl_build.py"
            --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
            --json "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.json"
            --mlvl "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl")

  add_test(NAME mtool_gen_texture_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_gen_texture.py"
            --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
            --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtool_gen_texture")

  add_test(NAME mtool_gen_mesh_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_gen_mesh.py"
            --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
            --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtool_gen_mesh")

  add_test(NAME props_catalog_test COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_props_catalog.py" --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py" --props-dir "${CMAKE_SOURCE_DIR}/assets/props" --builder "${CMAKE_SOURCE_DIR}/tools/props_catalog_build.py")

  add_test(NAME shader_gen_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_shader_gen.py"
            --tool "${CMAKE_SOURCE_DIR}/tools/shader_gen.py"
            --shaders "${CMAKE_SOURCE_DIR}/shaders")

  # T-077: конвертер OSD-шрифта MAX7456/Betaflight .mcm <-> компактный шрифт.
  add_test(NAME mtool_osd_mcm_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_osd_mcm.py"
            --tool "${CMAKE_SOURCE_DIR}/tools/osd_mcm.py"
            --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtool_osd_mcm")

  # T-078: загрузка OSD-шрифта .mcm по MSP_OSD_CHAR_WRITE в SITL-мост (TCP).
  add_test(NAME mtool_upload_osd_font_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_upload_osd_font.py"
            --tool "${CMAKE_SOURCE_DIR}/tools/upload_osd_font.py"
            --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtool_upload_osd_font")

  if(TARGET mt_ref_render)
    add_test(NAME mtool_preview_test
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mtool_preview.py"
              --tool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
              --json "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.json"
              --mlvl "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl"
              --ref-level "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/synthetic_assets.mtlvl"
              --ref-renderer "$<TARGET_FILE:mt_ref_render>"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtool_preview")
    add_test(NAME mt_ref_render_test
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mt_ref_render.py"
              --tool "$<TARGET_FILE:mt_ref_render>"
              --mlvl "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl"
              --asset-level "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/synthetic_assets.mtlvl"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mt_ref_render_test_work")
    if(TARGET mt_gl_smoke)
      add_test(NAME mt_gl_smoke_test
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mt_gl_smoke.py"
                --tool "$<TARGET_FILE:mt_gl_smoke>"
                --level "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/synthetic_assets.mtlvl"
                --example-level "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl"
                --workdir "${CMAKE_CURRENT_BINARY_DIR}/mt_gl_smoke_test_work")
      set_tests_properties(mt_gl_smoke_test PROPERTIES SKIP_RETURN_CODE 77)
      # T-072: deterministic test-frame PNG generator (analog/SNR + OSD).
      add_test(NAME mt_test_frames_test
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_test_frames.py"
                --tool "$<TARGET_FILE:mt_test_frames>"
                --cameras "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/level_render_cameras.json"
                --repo-root "${CMAKE_SOURCE_DIR}"
                --workdir "${CMAKE_CURRENT_BINARY_DIR}/mt_test_frames_test_work")
      set_tests_properties(mt_test_frames_test PROPERTIES SKIP_RETURN_CODE 77)
      add_test(NAME render_golden_test
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_render_golden.py"
                --ref-tool "$<TARGET_FILE:mt_ref_render>"
                --gl-tool "$<TARGET_FILE:mt_gl_smoke>"
                --level "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/synthetic_assets.mtlvl"
                --cameras "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/golden_cameras.json"
                --hashes "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/golden_hashes.json"
                --ssim-tool "${CMAKE_SOURCE_DIR}/tools/mt_ssim.py"
                --levels-cameras "${CMAKE_SOURCE_DIR}/tests/fixtures/rr_ref/level_render_cameras.json"
                --levels-hashes "${CMAKE_SOURCE_DIR}/tests/fixtures/rr_ref/level_render_hashes.json"
                --repo-root "${CMAKE_SOURCE_DIR}"
                --workdir "${CMAKE_CURRENT_BINARY_DIR}/render_golden_test_work")
      set_tests_properties(render_golden_test PROPERTIES SKIP_RETURN_CODE 77)
      # T-050: synthetic dense-prop stress scene (AUDIT-007a A-004) — budgets
      # close to the Stage 3 limits (210 DC / 131 270 tris), determinism,
      # CPU golden, GL/CPU SSIM and the 1280x720 --bench FPS gate.
      add_test(NAME render_stress_scene_test
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_stress_scene.py"
                --gl-tool "$<TARGET_FILE:mt_gl_smoke>"
                --ref-tool "$<TARGET_FILE:mt_ref_render>"
                --fixture "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/stress/stress_scene.mtlvl"
                --golden "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/stress/stress_scene_golden.json"
                --generator "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/stress/make_stress_scene.py"
                --mtlvl-tool "${CMAKE_SOURCE_DIR}/tools/mtlvl_build.py"
                --ssim-tool "${CMAKE_SOURCE_DIR}/tools/mt_ssim.py"
                --workdir "${CMAKE_CURRENT_BINARY_DIR}/render_stress_scene_test_work")
      set_tests_properties(render_stress_scene_test PROPERTIES SKIP_RETURN_CODE 77)
      # T-070: real-GL post/analog/draw-list/capture-after-post smoke test.
      add_executable(test_rr_post_gl tests/unit/test_rr_post_gl.c)
      target_include_directories(test_rr_post_gl PRIVATE src/render)
      target_link_libraries(test_rr_post_gl PRIVATE render_retro mt_platform rr_ref
        core_math mt_deterministic)
      target_compile_definitions(test_rr_post_gl PRIVATE _CRT_SECURE_NO_WARNINGS)
      if(NOT WIN32)
        target_link_libraries(test_rr_post_gl PRIVATE m)
      endif()
      set_target_properties(test_rr_post_gl PROPERTIES
        C_STANDARD 17 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
      if(MT_WERROR)
        target_compile_options(test_rr_post_gl PRIVATE ${MT_WARN_AS_ERROR_FLAGS})
      endif()
      add_test(NAME render_retro_post_gl_test
        COMMAND $<TARGET_FILE:test_rr_post_gl>
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rr_ref/synthetic_assets.mtlvl")
      set_tests_properties(render_retro_post_gl_test PROPERTIES SKIP_RETURN_CODE 77)
    endif()
  else()
    add_test(NAME mtool_preview_test
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mtool_preview.py"
              --tool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
              --json "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.json"
              --mlvl "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtool_preview")
  endif()

  if(TARGET mtbake)
    add_test(NAME mtbake_core_test
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mtbake.py"
              --tool "$<TARGET_FILE:mtbake>"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtbake_test_work")
    add_test(NAME mtool_lightmap_test
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_lightmap_pipeline.py"
              --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
              --mtlvl-build "${CMAKE_SOURCE_DIR}/tools/mtlvl_build.py"
              --mtbake "$<TARGET_FILE:mtbake>"
              --c-checker "$<TARGET_FILE:test_render_retro_level>"
              --fixture-json "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.json"
              --fixture-mlvl "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mtlvl/example_level.mtlvl"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mtool_lightmap")
    add_test(NAME level_bando_test
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_level_bando.py"
              --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
              --mtbake "$<TARGET_FILE:mtbake>"
              --c-checker "$<TARGET_FILE:test_render_retro_level>"
              --level-dir "${CMAKE_SOURCE_DIR}/levels/bando"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/level_bando_test")
    # T-046: fast single-run gate stays in the default CTest set; the full
    # deterministic double-run rebuild carries the `slow` label and is run by
    # `ctest -L slow` (dedicated job / nightly / local, never every PR job).
    add_test(NAME level_race_ring_test
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_level_race_ring.py"
              --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
              --mtbake "$<TARGET_FILE:mtbake>"
              --level-dir "${CMAKE_SOURCE_DIR}/levels/race_ring"
              --layout-plan "${CMAKE_SOURCE_DIR}/docs/current_research/02_level_race_ring/layout_plan.json"
              --c-checker "$<TARGET_FILE:test_render_retro_level>"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/level_race_ring"
              --mode fast)
    set_tests_properties(level_race_ring_test PROPERTIES LABELS "level")
    add_test(NAME level_race_ring_test_slow
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_level_race_ring.py"
              --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
              --mtbake "$<TARGET_FILE:mtbake>"
              --level-dir "${CMAKE_SOURCE_DIR}/levels/race_ring"
              --layout-plan "${CMAKE_SOURCE_DIR}/docs/current_research/02_level_race_ring/layout_plan.json"
              --c-checker "$<TARGET_FILE:test_render_retro_level>"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/level_race_ring_test_slow"
              --mode full)
    set_tests_properties(level_race_ring_test_slow PROPERTIES LABELS "slow;level")
    # T-046: level-agnostic fast gate for any additional level directory
    # present in the tree (e.g. levels/bando once T-041 lands).  Per-level full
    # double-run tests keep their own coverage under the `slow` label.
    if(EXISTS "${CMAKE_SOURCE_DIR}/levels/bando/level.json")
      add_test(NAME level_bando_fast
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_level_fast.py"
                --mtool "${CMAKE_SOURCE_DIR}/tools/mtool.py"
                --mtbake "$<TARGET_FILE:mtbake>"
                --c-checker "$<TARGET_FILE:test_render_retro_level>"
                --level-dir "${CMAKE_SOURCE_DIR}/levels/bando"
                --workdir "${CMAKE_CURRENT_BINARY_DIR}/level_bando_fast")
      set_tests_properties(level_bando_fast PROPERTIES LABELS "level")
    endif()
    if(TEST level_bando_test)
      set_tests_properties(level_bando_test PROPERTIES LABELS "slow;level")
    endif()
  endif()

  if(TARGET mt_app)
    # T-075: headless-smoke mt_app (без окна/GL) и опциональный реальный GL
    # smoke/скриншот (нет SDL/дисплея -> SKIP 77, если не MT_APP_REQUIRE_GL=1).
    add_test(NAME mt_app_smoke
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mt_app.py"
              --mode headless
              --app "$<TARGET_FILE:mt_app>"
              --level "${CMAKE_CURRENT_SOURCE_DIR}/levels/race_ring/race_ring.mtlvl"
              --level-bando "${CMAKE_CURRENT_SOURCE_DIR}/levels/bando/bando.mtlvl"
              --presets-dir "${CMAKE_CURRENT_SOURCE_DIR}/presets"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mt_app_smoke_work"
              --fc-backend "${MT_FC_BACKEND}")
    add_test(NAME mt_app_gl_smoke
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mt_app.py"
              --mode gl
              --app "$<TARGET_FILE:mt_app>"
              --level "${CMAKE_CURRENT_SOURCE_DIR}/levels/race_ring/race_ring.mtlvl"
              --level-bando "${CMAKE_CURRENT_SOURCE_DIR}/levels/bando/bando.mtlvl"
              --presets-dir "${CMAKE_CURRENT_SOURCE_DIR}/presets"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mt_app_gl_smoke_work"
              --fc-backend "${MT_FC_BACKEND}")
    set_tests_properties(mt_app_gl_smoke PROPERTIES SKIP_RETURN_CODE 77)
    # T-076: e2e headless сценарии Stage 4 (UI/HID/настройки/калибровка).
    add_test(NAME mt_app_e2e
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_mt_app.py"
              --mode e2e
              --app "$<TARGET_FILE:mt_app>"
              --level "${CMAKE_CURRENT_SOURCE_DIR}/levels/race_ring/race_ring.mtlvl"
              --level-bando "${CMAKE_CURRENT_SOURCE_DIR}/levels/bando/bando.mtlvl"
              --presets-dir "${CMAKE_CURRENT_SOURCE_DIR}/presets"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/mt_app_e2e_work"
              --fc-backend "${MT_FC_BACKEND}")
  endif()

  add_test(NAME check_symbols_selftest
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_check_symbols.py"
            --script "${CMAKE_SOURCE_DIR}/scripts/check_symbols.py")

  # T-106: идемпотентность prepare_betaflight (stamp/инвалидация/force, лёгкий тест
  # на фиктивном submodule, без сборки Betaflight).
  add_test(NAME betaflight_prepare_idempotency_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_betaflight_prepare_idempotent.py"
            --prepare "${CMAKE_SOURCE_DIR}/src/fc_sitl/bf_host/prepare_betaflight.cmake"
            --patchset "${CMAKE_SOURCE_DIR}/scripts/betaflight_patchset.py"
            --cmake "${CMAKE_COMMAND}"
            --workdir "${CMAKE_CURRENT_BINARY_DIR}/betaflight_prepare_test_work")

  # T-079: гигиена кодировки — mojibake/UTF-8 во всех текстовых файлах репозитория.
  add_test(NAME encoding_hygiene_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_encoding_hygiene.py"
            --script "${CMAKE_SOURCE_DIR}/scripts/check_mojibake.py"
            --root "${CMAKE_SOURCE_DIR}")

  # T-137: офлайн-бенчмарк настроек графики (stdlib): план/покрытие, парсер
  # вывода mt_app, timestamp мс, метаданные в заголовке, ошибки/таймауты,
  # форматы JSONL/CSV, AST-проверка импортов, упаковка комплекта.
  add_test(NAME gfx_bench_unit_test
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tests/tooling/test_gfx_benchmark.py"
            --tool "${CMAKE_SOURCE_DIR}/tools/gfx_bench/mt_gfx_bench.py"
            --core "${CMAKE_SOURCE_DIR}/tools/gfx_bench/bench_core.py"
            --package "${CMAKE_SOURCE_DIR}/tools/gfx_bench/package_bundle.py"
            --repo "${CMAKE_SOURCE_DIR}"
            --workdir "${CMAKE_CURRENT_BINARY_DIR}/gfx_bench_unit_work")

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

  if(MT_FC_BACKEND STREQUAL "betaflight")
    add_test(NAME det_hover_bf
      COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/scripts/run_determinism.py"
              --sim "$<TARGET_FILE:mt_sim>"
              --replay "${CMAKE_SOURCE_DIR}/tests/replays/hover_bf.mtreplay"
              --golden "${CMAKE_SOURCE_DIR}/tests/determinism/golden/hover_bf.hashes"
              --workdir "${CMAKE_CURRENT_BINARY_DIR}/det_hover_bf"
              --scenario hover_bf)
  endif()

  # T-046: cost hints for parallel `ctest -j` (CTest launches the highest COST
  # tests first, so long level/tooling tests overlap instead of forming a tail;
  # estimated seconds per test, measured on the dev machine).
  foreach(_cost IN ITEMS
      "level_race_ring_test_slow=120" "level_bando_test=120"
      "level_race_ring_test=60" "level_bando_fast=60"
      "mtool_mtlvl=30" "mtool_mtlvl_1_1=20" "mtool_mtlvl_t063=15" "mtool_gen_texture_test=20"
      "mtool_lightmap_test=20" "render_golden_test=35" "mt_gl_smoke_test=15"
      "mt_test_frames_test=25"
      "mt_app_smoke=20" "mt_app_gl_smoke=25" "mt_app_e2e=30"
      "mtool_preview_test=12" "mtool_gen_mesh_test=10"
      "render_stress_scene_test=6")
    string(REPLACE "=" ";" _kv "${_cost}")
    list(GET _kv 0 _tn)
    list(GET _kv 1 _tc)
    if(TEST ${_tn})
      set_tests_properties(${_tn} PROPERTIES COST ${_tc})
    endif()
  endforeach()
endif()

if(EMSCRIPTEN)
  set(MT_WASM_NODE_FLAGS -sENVIRONMENT=node -sEXIT_RUNTIME=1)
  foreach(tgt mt_sim test_replay test_presets test_render_retro_level test_rr_ref
          test_video_link)
    target_link_options(${tgt} PRIVATE ${MT_WASM_NODE_FLAGS}
      -sFILESYSTEM=1 -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1
      -sINITIAL_MEMORY=67108864 -sMAXIMUM_MEMORY=268435456
      -sSTACK_SIZE=1048576 -sMALLOC=emmalloc -sABORTING_MALLOC=0)
  endforeach()
  foreach(tgt test_detmath test_core_math_extra test_headers test_api_version
          test_rr_shader test_rr_core test_camera test_camera_profiles
          test_platform_hid)
    target_link_options(${tgt} PRIVATE ${MT_WASM_NODE_FLAGS})
  endforeach()
  foreach(tgt test_core_body test_core_powertrain test_core_physics test_core_physics_refs)
    target_link_options(${tgt} PRIVATE ${MT_WASM_NODE_FLAGS})
  endforeach()
endif()
