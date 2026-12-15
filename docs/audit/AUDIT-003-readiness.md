# AUDIT-003 — Stage 0: проверка после установки Emscripten 7.0.5 и WASM-сборки

- **Дата:** 2026-12-15
- **Коммит:** `4db2e46` (рабочее дерево до READINESS-коммита)
- **Аудитор:** независимый аудитор (read-only, T3)
- **Область:** WASM-цель, toolchain Emscripten 7.0.5, ADR-019, готовность к старту Stage 1
- **Метод:** локальная сборка/тесты Windows GCC 16.2.0 и WASM Emscripten 7.0.5 (Node 24.19.0);
  `check_deps/check_flags/check_symbols`; чтение diff и документов.

## Факты проверки
- **WASM build:** `cmake -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/emscripten.cmake` + `ninja` — PASS.
- **WASM ctest:** 5/5 PASS (`det_math_gate`, `core_math_extra`, `replay_v1_v2`, `headers_compile`,
  `determinism_free_fall`), Node 24.19.0.
- **WASM free_fall:** final `0xA7722B724A049FFC` совпал с Windows GCC и golden; 81 строка hash-лога.
- **WASM гейты:** `check_flags.py --wasm` PASS (emcc 7.0.5, 3 файла);
  `check_symbols.py --platform wasm` PASS (с `llvm-nm` и `wasm-objdump`).
- **Windows GCC:** ctest 5/5 PASS, check_deps OK (14 модулей), check_flags OK, check_symbols OK.
- **Исправление Emscripten 7.0.5:** `-sPTHREADS=0` отклоняется как internal setting — убран из
  toolchain (ADR-019); web/GL-флаги отложены до Stage 3–5, не потеряны.
- **CI-матрица:** черновик `ci/stage0.yml` (4 job'а: linux-x64, linux-arm64/QEMU, wasm-node,
  windows-msvc) готов; push в `.github/workflows/` отклонён GitHub из-за отсутствия scope
  `workflow` у токена — активация за владельцем репозитория.

## Статус находок

| ID | Severity | Статус | Подтверждение |
|---|---|---|---|
| A-001 | MAJOR → **частично закрыто** | **open (внешняя часть)** | Windows x64 GCC и wasm32 подтверждены; Linux x64, Linux ARM64, Windows MSVC/clang-cl — не запускались (нет среды/активации workflow). Не блокирует старт Stage 1; закрыть в CI параллельно |
| A-002 | MAJOR | **open (Stage 2 gate)** | SPIKE-W1 не выполнен; план B2-A согласован, риск R-01 принят; нужен до Stage 2 |
| A-003 | MINOR | **open** | golden снят на windows-gcc-local, подтверждён на wasm; linux-gcc 13.x — в CI |
| A-004 | MINOR | fixed-verified | см. AUDIT-002 |
| A-005 | MINOR | fixed-verified | см. AUDIT-002 |
| A-006 | INFO | fixed-verified | см. AUDIT-002 |
| A-007 | MINOR | fixed-verified | см. AUDIT-002 |
| A-008 | INFO | **частично закрыто** | пресеты/toolchain адаптированы для Stage 0 (ADR-019, `cmake/toolchains/emscripten.cmake`); `ci/ci_pipeline.yml` полного продукта остаётся скелетом |
| A-009 | INFO | fixed-verified | добавлены `docs/handoff/{core_physics,fc_sitl,mt_sim}.md` |

## Вывод
**PASS WITH FINDINGS.** Критерии готовности к началу разработки (Stage 1) выполнены на 100%:
контракты заморожены, фундамент собран и проверен на двух разных платформах (x86_64 и wasm32),
детерминизм `free_fall` подтверждён, процессы журнала/моделей/аудита работают, известные риски
имеют согласованные планы. Открытые пункты A-001 (остальные платформы CI), A-002 (SPIKE-W1 до
Stage 2), A-003 — вынесены в параллельные задачи и старт Stage 1 не блокируют.
