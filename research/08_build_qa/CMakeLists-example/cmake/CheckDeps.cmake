# CheckDeps.cmake — configure-time и target-хук для ci/check_deps.py.
# Подключается после DeterminismFlags.cmake: include(CheckDeps)
# Гарантирует, что граф зависимостей проверяется до сборки (C8) и доступен как цель mt_check_deps.

include_guard(GLOBAL)

set(MT_CHECK_DEPS_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/../ci/check_deps.py"
    CACHE INTERNAL "Path to ci/check_deps.py")
set(MT_MODULES_JSON "${PROJECT_SOURCE_DIR}/modules.json"
    CACHE INTERNAL "Path to modules.json")

function(mt_check_deps_configure)
  if(NOT EXISTS "${MT_MODULES_JSON}")
    message(WARNING "modules.json не найден (${MT_MODULES_JSON}) — configure-проверка графа пропущена")
    return()
  endif()
  find_package(Python3 3.11 COMPONENTS Interpreter QUIET)
  if(NOT Python3_Interpreter_FOUND)
    message(WARNING "Python3 >= 3.11 не найден — configure-проверка графа пропущена (CI выполнит её отдельно)")
    return()
  endif()
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${MT_CHECK_DEPS_SCRIPT}"
            --root "${PROJECT_SOURCE_DIR}" --modules "${MT_MODULES_JSON}"
            --json-out "${CMAKE_BINARY_DIR}/check_deps.json"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    RESULT_VARIABLE _mt_deps_rc
    OUTPUT_VARIABLE _mt_deps_out
    ERROR_VARIABLE _mt_deps_err)
  if(NOT _mt_deps_rc EQUAL 0)
    message(FATAL_ERROR "check_deps провален (C8):\n${_mt_deps_out}\n${_mt_deps_err}")
  endif()
  message(STATUS "check_deps: ${_mt_deps_out}")
endfunction()

function(mt_add_deps_check_target)
  if(NOT EXISTS "${MT_MODULES_JSON}")
    return()
  endif()
  find_package(Python3 3.11 COMPONENTS Interpreter REQUIRED)
  add_custom_target(mt_check_deps
    COMMAND "${Python3_EXECUTABLE}" "${MT_CHECK_DEPS_SCRIPT}"
            --root "${PROJECT_SOURCE_DIR}" --modules "${MT_MODULES_JSON}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    COMMENT "check_deps: include-граф, циклы, запрещённые рёбра и системные заголовки"
    VERBATIM)
endfunction()

# Явная сверка объявленных зависимостей цели с modules.json (ловит расхождение CMake <-> JSON).
function(mt_assert_module_deps name)
  if(NOT EXISTS "${MT_MODULES_JSON}")
    return()
  endif()
  find_package(Python3 3.11 COMPONENTS Interpreter REQUIRED)
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" -c
      "import json,sys; m=json.load(open(sys.argv[1],encoding='utf-8'))['modules']; n=sys.argv[2]; want=set(m.get(n,{}).get('deps',[])); got=set(sys.argv[3:]); print(','.join(sorted(want-got))); sys.exit(0 if want<=got else 3)"
      "${MT_MODULES_JSON}" "${name}" ${ARGN}
    RESULT_VARIABLE _rc OUTPUT_VARIABLE _missing ERROR_VARIABLE _err)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "mt_add_module(${name}): в CMake не объявлены зависимости из modules.json: ${_missing} ${_err}")
  endif()
endfunction()
