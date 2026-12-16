# SPDX-License-Identifier: GPL-3.0-or-later
# prepare_betaflight.cmake — копирует submodule Betaflight 4.5.1 в build-дерево
# (bf-src) и применяет патч-сет src/fc_sitl/patches/*.patch (ADR-025 / T-005).
# Submodule third_party/betaflight при этом не редактируется.
#
# T-017 (Windows): применение патчей вынесено в scripts/betaflight_patchset.py
# (поиск patch в Git for Windows/msys, фолбэк git apply, нормализация CRLF).
# Если Python недоступен, используется прямой вызов patch/git из PATH.
#
# Запуск: cmake -DBF_SUBMODULE_DIR=... -DBF_SRC_DIR=... -DBF_PATCH_DIR=... \
#               [-DPython3_EXECUTABLE=...] -P ...

if(NOT DEFINED BF_SUBMODULE_DIR OR NOT DEFINED BF_SRC_DIR OR NOT DEFINED BF_PATCH_DIR)
  message(FATAL_ERROR "prepare_betaflight.cmake: нужны -DBF_SUBMODULE_DIR, -DBF_SRC_DIR, -DBF_PATCH_DIR")
endif()

if(NOT EXISTS "${BF_SUBMODULE_DIR}/src/main/target/SITL/target.h")
  message(FATAL_ERROR "Не найден submodule Betaflight 4.5.1 в ${BF_SUBMODULE_DIR}")
endif()

file(REMOVE_RECURSE "${BF_SRC_DIR}")
file(MAKE_DIRECTORY "${BF_SRC_DIR}")
file(COPY "${BF_SUBMODULE_DIR}/" DESTINATION "${BF_SRC_DIR}"
     PATTERN ".git*" EXCLUDE)
message(STATUS "bf-src: скопирован submodule Betaflight в ${BF_SRC_DIR}")

file(GLOB BF_PATCHES "${BF_PATCH_DIR}/*.patch")
list(SORT BF_PATCHES)
if(NOT BF_PATCHES)
  message(FATAL_ERROR "Нет патчей в ${BF_PATCH_DIR}")
endif()

set(BF_PATCH_HELPER "${CMAKE_CURRENT_LIST_DIR}/../../../scripts/betaflight_patchset.py")
get_filename_component(BF_PATCH_HELPER "${BF_PATCH_HELPER}" ABSOLUTE)

if(DEFINED Python3_EXECUTABLE AND EXISTS "${Python3_EXECUTABLE}" AND EXISTS "${BF_PATCH_HELPER}")
  message(STATUS "bf-src: применение патч-сета ${BF_PATCH_DIR} (${Python3_EXECUTABLE})")
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${BF_PATCH_HELPER}"
      --src-dir "${BF_SRC_DIR}" --patch-dir "${BF_PATCH_DIR}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    ECHO_OUTPUT_VARIABLE
    ECHO_ERROR_VARIABLE)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "Применение патч-сета не удалось:\n${out}\n${err}")
  endif()
else()
  set(BF_TOOL_HINTS
    "$ENV{ProgramFiles}/Git/usr/bin"
    "$ENV{ProgramFiles}/Git/bin"
    "$ENV{ProgramFiles}/Git/cmd"
    "C:/Program Files (x86)/Git/usr/bin"
    "C:/Program Files/Git/usr/bin"
    "C:/msys64/usr/bin"
    "/usr/bin"
    "/bin")
  find_program(BF_PATCH_EXE NAMES patch patch.exe HINTS ${BF_TOOL_HINTS})
  find_program(BF_GIT_EXE NAMES git git.exe HINTS ${BF_TOOL_HINTS})
  if(NOT BF_PATCH_EXE AND NOT BF_GIT_EXE)
    message(FATAL_ERROR "Не найдены ни patch, ни git для применения патч-сета")
  endif()
  foreach(p IN LISTS BF_PATCHES)
    set(BF_APPLIED FALSE)
    set(BF_APPLY_LOG "")
    if(BF_PATCH_EXE)
      execute_process(
        COMMAND "${BF_PATCH_EXE}" -p1 --forward --batch --dry-run
          -d "${BF_SRC_DIR}" -i "${p}"
        RESULT_VARIABLE rc_check OUTPUT_VARIABLE out_check ERROR_VARIABLE err_check)
      if(rc_check EQUAL 0)
        execute_process(
          COMMAND "${BF_PATCH_EXE}" -p1 --forward --batch
            -d "${BF_SRC_DIR}" -i "${p}"
          RESULT_VARIABLE rc_apply OUTPUT_VARIABLE out_apply ERROR_VARIABLE err_apply)
        if(rc_apply EQUAL 0)
          set(BF_APPLIED TRUE)
        else()
          string(APPEND BF_APPLY_LOG "patch: ${out_apply}\n${err_apply}\n")
        endif()
      else()
        string(APPEND BF_APPLY_LOG "patch --dry-run: ${out_check}\n${err_check}\n")
      endif()
    endif()
    if(NOT BF_APPLIED AND BF_GIT_EXE)
      execute_process(
        COMMAND "${BF_GIT_EXE}" -C "${BF_SRC_DIR}" apply --check
          --ignore-whitespace --whitespace=nowarn -p1 "${p}"
        RESULT_VARIABLE rc_check OUTPUT_VARIABLE out_check ERROR_VARIABLE err_check)
      if(rc_check EQUAL 0)
        execute_process(
          COMMAND "${BF_GIT_EXE}" -C "${BF_SRC_DIR}" apply
            --ignore-whitespace --whitespace=nowarn -p1 "${p}"
          RESULT_VARIABLE rc_apply OUTPUT_VARIABLE out_apply ERROR_VARIABLE err_apply)
        if(rc_apply EQUAL 0)
          set(BF_APPLIED TRUE)
        else()
          string(APPEND BF_APPLY_LOG "git apply: ${out_apply}\n${err_apply}\n")
        endif()
      else()
        string(APPEND BF_APPLY_LOG "git apply --check: ${out_check}\n${err_check}\n")
      endif()
    endif()
    if(NOT BF_APPLIED)
      message(FATAL_ERROR "Патч не применился (${p}):\n${BF_APPLY_LOG}")
    endif()
    message(STATUS "bf-src: применён патч ${p}")
  endforeach()
endif()
