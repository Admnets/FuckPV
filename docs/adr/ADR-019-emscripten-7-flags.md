# ADR-019 — Флаги Emscripten 7.0.5 и WASM-цель mt_sim (Stage 0)

**Дата:** 2026-12-15. **Статус:** принято оркестратором.

## Контекст
Фактическая проверка Emscripten 7.0.5 показала: настройка `-sPTHREADS=0` из чернового
`cmake/toolchains/emscripten.cmake` отклоняется компилятором:
`emcc: error: PTHREADS is an internal setting and cannot be set from command line`.
Однопоточность в Emscripten 7.x задаётся отсутствием `-pthread`/`-sPROXY_TO_PTHREAD`.

## Решение
1. Из `cmake/toolchains/emscripten.cmake` убраны `-sPTHREADS=0`, а также web/GL-флаги
   (`-sMIN_WEBGL_VERSION`, `-sMAX_WEBGL_VERSION`, `-sFULL_ES2`, `-sGL_ENABLE_GET_PROC_ADDRESS`,
   `-sEXPORTED_RUNTIME_METHODS`), не нужные для headless Node-цели `mt_sim` этапа 0; общие флаги:
   `-sWASM=1 -sMALLOC=emmalloc -sSTACK_SIZE=1048576 -sINITIAL_MEMORY=67108864
   -sMAXIMUM_MEMORY=268435456 -sALLOW_MEMORY_GROWTH=1 -sABORTING_MALLOC=0 -sASSERTIONS=0`.
2. Для Node-целей (`mt_sim`, `test_replay`) в `CMakeLists.txt` добавлены
   `-sENVIRONMENT=node -sEXIT_RUNTIME=1 -sFILESYSTEM=1 -sNODERAWFS=1`; для остальных тестов —
   `-sENVIRONMENT=node -sEXIT_RUNTIME=1`.
3. `scripts/run_determinism.py` автоматически запускает `.js` через `node`; добавлен
   `MT_RUN_PREFIX` для кросс-запуска (QEMU ARM64).
4. Web/GL-флаги (WebGL1/2, FULL_ES2, EXPORTED_RUNTIME_METHODS) будут возвращены при сборке
   `mt_app` на Stage 3–5 — отдельным изменением с проверкой на реальном браузере.

## Влияние
- WASM-сборка этапа 0: `ctest` 5/5 PASS (Node 24.19.0), `check_flags.py --wasm` PASS,
  `free_fall` final hash `0xA7722B724A049FFC` совпадает с Windows GCC и golden.
- Пин версии Emscripten 7.0.5 из исследования подтверждён (релиз существует).
- Ветка web-рендера — не затронута (Stage 3+).
