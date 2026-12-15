# SPDX-License-Identifier: GPL-3.0-or-later
# prepare_betaflight.cmake — копирует submodule Betaflight 4.5.1 в build-дерево
# (bf-src) и применяет патч-сет src/fc_sitl/patches/*.patch (ADR-025 / T-005).
# Submodule third_party/betaflight при этом не редактируется.
#
# Запуск: cmake -DBF_SUBMODULE_DIR=... -DBF_SRC_DIR=... -DBF_PATCH_DIR=... -P ...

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

foreach(p IN LISTS BF_PATCHES)
  execute_process(
    COMMAND patch -p1 --forward --batch -d "${BF_SRC_DIR}" -i "${p}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "Патч не применился (${p}):\n${out}\n${err}")
  endif()
  message(STATUS "bf-src: применён патч ${p}")
endforeach()
