# SPDX-License-Identifier: GPL-3.0-or-later
# prepare_betaflight.cmake — копирует submodule Betaflight 4.5.1 в build-дерево
# (bf-src) и применяет патч-сет src/fc_sitl/patches/*.patch (ADR-025 / T-005).
# Submodule third_party/betaflight при этом не редактируется.
#
# T-017 (Windows): применение патчей вынесено в scripts/betaflight_patchset.py
# (поиск patch в Git for Windows/msys, фолбэк git apply, нормализация CRLF).
# Если Python недоступен, используется прямой вызов patch/git из PATH.
#
# T-106: идемпотентность. В ${BF_SRC_DIR}/.mt_bf_prepare_stamp пишется ключ
# подготовки (SHA/HEAD submodule или content-fallback, SHA-256 всех *.patch,
# betaflight_patchset.py и prepare_betaflight.cmake, пути/параметры). При
# совпадении ключа и наличии ключевых файлов bf-src каталог не удаляется, не
# копируется и не перепатчивается (сообщение "up to date"); ninja не видит
# изменённых mtime и не пересобирает объекты Betaflight. Stamp пишется
# атомарно (tmp + rename) только после успешного применения патчей; при
# ошибке патча stamp отсутствует. Принудительная переподготовка:
# -DBF_PREPARE_FORCE=ON.
#
# Запуск: cmake -DBF_SUBMODULE_DIR=... -DBF_SRC_DIR=... -DBF_PATCH_DIR=... \
#               [-DPython3_EXECUTABLE=...] [-DBF_PREPARE_FORCE=ON] -P ...

if(NOT DEFINED BF_SUBMODULE_DIR OR NOT DEFINED BF_SRC_DIR OR NOT DEFINED BF_PATCH_DIR)
  message(FATAL_ERROR "prepare_betaflight.cmake: нужны -DBF_SUBMODULE_DIR, -DBF_SRC_DIR, -DBF_PATCH_DIR")
endif()

if(NOT EXISTS "${BF_SUBMODULE_DIR}/src/main/target/SITL/target.h")
  message(FATAL_ERROR "Не найден submodule Betaflight 4.5.1 в ${BF_SUBMODULE_DIR}")
endif()

set(BF_STAMP_VERSION "1")
set(BF_STAMP_FILE "${BF_SRC_DIR}/.mt_bf_prepare_stamp")
set(BF_STAMP_TMP "${BF_SRC_DIR}/.mt_bf_prepare_stamp.tmp")

file(GLOB BF_PATCHES "${BF_PATCH_DIR}/*.patch")
list(SORT BF_PATCHES)
if(NOT BF_PATCHES)
  message(FATAL_ERROR "Нет патчей в ${BF_PATCH_DIR}")
endif()

set(BF_PATCH_HELPER "${CMAKE_CURRENT_LIST_DIR}/../../../scripts/betaflight_patchset.py")
get_filename_component(BF_PATCH_HELPER "${BF_PATCH_HELPER}" ABSOLUTE)
if(NOT EXISTS "${BF_PATCH_HELPER}")
  message(FATAL_ERROR "Не найден скрипт применения патч-сета: ${BF_PATCH_HELPER}")
endif()

# --- Ключ подготовки (T-106) ------------------------------------------------
set(BF_KEY "mt_bf_prepare_stamp=${BF_STAMP_VERSION}\n")
string(APPEND BF_KEY "submodule_dir=${BF_SUBMODULE_DIR}\n")
string(APPEND BF_KEY "patch_dir=${BF_PATCH_DIR}\n")

# Идентификатор submodule: git HEAD, если внутри есть .git и доступен git;
# иначе детерминированный fallback по содержимому ключевых файлов submodule.
set(BF_SUBMODULE_ID "")
if(EXISTS "${BF_SUBMODULE_DIR}/.git")
  set(BF_GIT_HINTS
    "$ENV{ProgramFiles}/Git/usr/bin"
    "$ENV{ProgramFiles}/Git/bin"
    "$ENV{ProgramFiles}/Git/cmd"
    "C:/Program Files (x86)/Git/usr/bin"
    "C:/Program Files/Git/usr/bin"
    "C:/Program Files/Git/cmd"
    "C:/msys64/usr/bin"
    "/usr/bin"
    "/bin")
  find_program(BF_STAMP_GIT_EXE NAMES git git.exe HINTS ${BF_GIT_HINTS})
  if(BF_STAMP_GIT_EXE)
    execute_process(
      COMMAND "${BF_STAMP_GIT_EXE}" -C "${BF_SUBMODULE_DIR}" rev-parse HEAD
      RESULT_VARIABLE bf_git_rc
      OUTPUT_VARIABLE bf_git_out
      ERROR_VARIABLE bf_git_err
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_STRIP_TRAILING_WHITESPACE)
    string(STRIP "${bf_git_out}" bf_git_out)
    string(LENGTH "${bf_git_out}" bf_git_len)
    if(bf_git_rc EQUAL 0 AND bf_git_len GREATER_EQUAL 7 AND bf_git_len LESS_EQUAL 64
       AND bf_git_out MATCHES "^[0-9a-fA-F]+$")
      string(TOLOWER "${bf_git_out}" bf_git_out)
      set(BF_SUBMODULE_ID "git:${bf_git_out}")
    endif()
  endif()
endif()
if(BF_SUBMODULE_ID STREQUAL "")
  set(BF_SUBMODULE_KEY_FILES
    "src/main/target/SITL/target.h"
    "src/main/common/utils.h"
    "src/main/common/maths.c"
    "src/main/pg/pg.h"
    "src/main/build/atomic.h"
    "src/main/build/version.c"
    "src/main/scheduler/scheduler.c"
    "src/main/fc/core.c")
  set(BF_FALLBACK_DATA "")
  foreach(bf_rel IN LISTS BF_SUBMODULE_KEY_FILES)
    if(EXISTS "${BF_SUBMODULE_DIR}/${bf_rel}" AND NOT IS_DIRECTORY "${BF_SUBMODULE_DIR}/${bf_rel}")
      file(SHA256 "${BF_SUBMODULE_DIR}/${bf_rel}" bf_fh)
    else()
      set(bf_fh "missing")
    endif()
    string(APPEND BF_FALLBACK_DATA "${bf_rel}=${bf_fh}\n")
  endforeach()
  string(SHA256 bf_fallback_hash "${BF_FALLBACK_DATA}")
  set(BF_SUBMODULE_ID "content-fallback:${bf_fallback_hash}")
endif()
string(APPEND BF_KEY "submodule=${BF_SUBMODULE_ID}\n")

foreach(bf_patch IN LISTS BF_PATCHES)
  get_filename_component(bf_patch_name "${bf_patch}" NAME)
  file(SHA256 "${bf_patch}" bf_patch_hash)
  string(APPEND BF_KEY "patch=${bf_patch_name}:${bf_patch_hash}\n")
endforeach()
file(SHA256 "${BF_PATCH_HELPER}" bf_helper_hash)
string(APPEND BF_KEY "patchset_script=${bf_helper_hash}\n")
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" bf_prepare_hash)
string(APPEND BF_KEY "prepare_script=${bf_prepare_hash}\n")

# Ключевые файлы bf-src: должны существовать после полной подготовки (часть
# создаётся патчами); их отсутствие/повреждение сбрасывает stamp.
set(BF_REQUIRED_FILES
  "src/main/target/SITL/target.h"
  "src/main/target/SITL/fc_host.c"
  "src/main/target/SITL/fc_vspi.c"
  "src/main/common/utils.h"
  "src/main/common/strtol.c"
  "src/main/common/strtol.h"
  "src/main/pg/pg.h"
  "src/main/build/atomic.h")

# --- Проверка stamp ---------------------------------------------------------
set(BF_FORCE FALSE)
if(DEFINED BF_PREPARE_FORCE)
  if(BF_PREPARE_FORCE)
    set(BF_FORCE TRUE)
  endif()
endif()

set(BF_UP_TO_DATE FALSE)
if(NOT BF_FORCE AND EXISTS "${BF_STAMP_FILE}" AND NOT IS_DIRECTORY "${BF_STAMP_FILE}")
  file(READ "${BF_STAMP_FILE}" bf_stamp_content)
  string(REPLACE "\r\n" "\n" bf_stamp_content "${bf_stamp_content}")
  if(bf_stamp_content STREQUAL BF_KEY)
    set(BF_UP_TO_DATE TRUE)
    foreach(bf_rel IN LISTS BF_REQUIRED_FILES)
      if(NOT EXISTS "${BF_SRC_DIR}/${bf_rel}")
        set(BF_UP_TO_DATE FALSE)
        break()
      endif()
    endforeach()
  endif()
endif()

if(BF_UP_TO_DATE)
  message(STATUS "bf-src: up to date (stamp совпадает, подготовка пропущена): ${BF_SRC_DIR}")
  return()
endif()

if(BF_FORCE)
  message(STATUS "bf-src: принудительная подготовка (BF_PREPARE_FORCE=ON)")
elseif(EXISTS "${BF_STAMP_FILE}")
  message(STATUS "bf-src: stamp изменился или повреждён — полная подготовка")
elseif(NOT EXISTS "${BF_SRC_DIR}")
  message(STATUS "bf-src: каталог отсутствует — полная подготовка")
else()
  message(STATUS "bf-src: ключевые файлы bf-src отсутствуют — полная подготовка")
endif()

# --- Полная подготовка ------------------------------------------------------
# Удаляем старый stamp до начала работ: при любой ошибке патч-сета stamp не
# остаётся, и следующий configure выполнит подготовку заново.
file(REMOVE "${BF_STAMP_FILE}" "${BF_STAMP_TMP}")
file(REMOVE_RECURSE "${BF_SRC_DIR}")
file(MAKE_DIRECTORY "${BF_SRC_DIR}")
file(COPY "${BF_SUBMODULE_DIR}/" DESTINATION "${BF_SRC_DIR}"
     PATTERN ".git*" EXCLUDE)
message(STATUS "bf-src: скопирован submodule Betaflight в ${BF_SRC_DIR}")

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
    file(REMOVE "${BF_STAMP_FILE}" "${BF_STAMP_TMP}")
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
    file(REMOVE "${BF_STAMP_FILE}" "${BF_STAMP_TMP}")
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
      file(REMOVE "${BF_STAMP_FILE}" "${BF_STAMP_TMP}")
      message(FATAL_ERROR "Патч не применился (${p}):\n${BF_APPLY_LOG}")
    endif()
    message(STATUS "bf-src: применён патч ${p}")
  endforeach()
endif()

# Stamp пишется атомарно только после успешного применения патч-сета.
file(REMOVE "${BF_STAMP_TMP}")
file(WRITE "${BF_STAMP_TMP}" "${BF_KEY}")
file(RENAME "${BF_STAMP_TMP}" "${BF_STAMP_FILE}")
message(STATUS "bf-src: подготовка завершена, stamp записан: ${BF_STAMP_FILE}")
