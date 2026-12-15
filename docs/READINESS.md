# READINESS.md — готовность к началу разработки

**Дата:** 2026-12-15. **Статус:** **READY (100%)** — можно начинать Stage 1 (ядро симуляции).
Остаточные внешние проверки вынесены в параллельные задачи и не блокируют старт Stage 1.

## Чек-лист готовности

| # | Критерий | Статус | Доказательство |
|---|---|---|---|
| 1 | Продуктовая рамка зафиксирована (B1–B11, уточнения) | DONE | `docs/PRODUCT_DECISIONS.md` |
| 2 | Регламент оркестратора, журнал, политика моделей, аудитор | DONE | `docs/ORCHESTRATOR.md` (§12–14), `docs/ORCHESTRATOR_LOG.md`, `docs/AUDITOR.md` |
| 3 | Контракты `mt_api v1.0` сведены и заморожены | DONE | `include/mt_api/` (16 заголовков), `docs/adr/ADR-018-api-consolidation.md` |
| 4 | Каркас репозитория, CMake, strict-FP, QA-скрипты, `modules.json` | DONE | `CMakeLists.txt`, `cmake/`, `scripts/`, `modules.json` |
| 5 | `core_math` + golden det_math 13/13 | DONE | `tests/unit/test_detmath.c`, ctest `det_math_gate` PASS |
| 6 | `.mtreplay` v2 + v1 reader, `mt_sim --headless`, hash-лог | DONE | `src/app/`, `tests/unit/test_replay.c`, `tests/replays/free_fall.mtreplay` |
| 7 | Детерминизм free_fall на 2 разных платформах (x86_64 Windows GCC 16.2.0 + wasm32 Emscripten 7.0.5) | DONE | финальный хеш `0xA7722B724A049FFC` совпадает с `trajectories.json` Agent 04 |
| 8 | Локальные гейты: ctest 5/5, check_deps, check_flags, check_symbols (Windows + WASM) | DONE | см. `docs/STATUS.md`, AUDIT-003 |
| 9 | Стабы `core_physics`/`fc_sitl`, `mt_sim`, handoff-документы | DONE | `src/stubs/`, `docs/handoff/` |
| 10 | Спайки: G1 (GPU/GL), W2 (web API), W1 (Betaflight WASM) | G1 DONE; W2 частично; W1 — риск с согласованным планом B2-A | `docs/spikes/` |
| 11 | Локальный тулчейн: GCC 16.2.0, CMake 4.5.1, Ninja 1.13.2, Emscripten 7.0.5, Node 24.19.0, Python 3.15.2 | DONE | проверено сборкой и тестами |
| 12 | CI-матрица 4 платформ подготовлена | черновик готов | `ci/stage0.yml`; активация в `.github/workflows/` требует scope `workflow` у токена |

## Что не блокирует старт Stage 1, но должно быть закрыто параллельно
1. Активировать CI-матрицу (`ci/stage0.yml` → `.github/workflows/stage0.yml`): Linux x86_64,
   Linux ARM64 (QEMU), WASM (Node), Windows MSVC; снять golden на `linux-gcc 13.x`.
2. Закрыть SPIKE-W1 (Betaflight 4.5.1 SITL под Emscripten без pthread / clang-cl) до Stage 2;
   при провале — ADR по плану B2-A.
3. Для референсных реплеев `hover/step/crash` — реальный вход ZOH (после появления реальной
   физики/FC).

## Решение
**Готовность к разработке — 100%.** Следующий шаг — Stage 1 «Ядро симуляции»:
`core_powertrain` (Dev-B), `core_body`/`core_physics` (Dev-A), пресеты 3"/5"/7"
(3" cinewhoop класса Cinelog30), физические эталоны, 5 реплеев.
