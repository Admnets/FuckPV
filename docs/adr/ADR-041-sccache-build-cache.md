# ADR-041 — Внешний кэш компиляции sccache (T-109)

**Дата:** 2026-12-21. **Статус:** принято в рамках волны ускорения сборки T-109…T-112 (Queue 2).

## Контекст

Полная Windows-сборка с SDL3 и Betaflight дорогая по CPU: по отчёту T-103
(`docs/current_research/07_build_speedup/report.md`, §3.2/§4.2) свежие CI-job'ы каждый раз
компилируют ~110–150 объектов, а локальные прогоны агентов — сотни объектов SDL3. T-103
рекомендовал пилот внешнего кэша компиляции (ccache/sccache) после ADR. `AGENTS.md` п.9
требует ADR на внешний инструмент.

Пилот T-109 (фактические замеры на ветке `task/T-109-build-cache`):

- **ccache 4.14.4**: GCC кэширует (107/113 hits), но на clang-cl 20.1.8 с флагами strict-FP
  (`/clang:-ffp-contract=off` и др.) — 113/113 uncacheable (`unsupported_compiler_option`).
  Обход через `ignore_options` исключает флаги из ключа и отклонён (риск ложных хитов).
- **sccache v0.22.0**: кэширует GCC и clang-cl 20.1.8. GCC cleanroom headless (113
  компиляций): build 15,10 с без кэша → 7,17 с с кэшем, 107/113 hits (94,69 %), 0 ошибок.
  clang-cl 20.1.8 cleanroom: без кэша configure+build 16,21 с → холодный 11,14 с, тёплый
  5,64 с (107/113 hits), пресет `windows-clangcl-cleanroom-cache`: 10,17 с. Смена
  компилятора (GCC → clang-cl) или флага даёт miss; `SCCACHE_BASEDIRS` нормализует пути.

## Решение

1. **Инструмент:** принять **sccache v0.22.0** как опциональный внешний кэш компиляции.
   `ccache` остаётся только как допустимый fallback для GCC, не для clang-cl.
2. **CMake:** опция `MT_COMPILER_CACHE=OFF` (по умолчанию — сборка как раньше);
   `MT_COMPILER_CACHE_TOOL=auto|sccache|ccache` (auto: sccache, затем ccache);
   `MT_COMPILER_CACHE_PROGRAM` — явный путь. При `ON` задаётся `CMAKE_C_COMPILER_LAUNCHER`
   (если он уже задан — используется он); отсутствие инструмента не ошибка (warning,
   сборка без кэша). Пресет `windows-clangcl-cleanroom-cache` наследует
   `windows-clangcl-cleanroom` с `MT_COMPILER_CACHE=ON`. Генерация `compile_commands.json`,
   strict-FP-флаги и детерминизм R1–R15/M8 не меняются.
3. **Ключи кэша:** sccache хеширует версию/бинарь компилятора, флаги и препроцессированный
   вход; `SCCACHE_GHA_VERSION` — пространство имён на job: ОС + архитектура + компилятор
   (gcc / clang-cl 20.1.8) + strict-FP + бэкенд (`cleanroom`/`betaflight`).
   `SCCACHE_BASEDIRS=${github.workspace}` нормализует пути checkout. Сброс GHA-кэша —
   увеличением суффикса версии. Лимит GitHub Actions cache — 10 ГБ на репозиторий.
4. **CI и fork PR:** включено в `linux-x64`, `windows-clangcl-cleanroom` (`ci.yml`) и
   `betaflight-desktop`, `betaflight-windows` (`betaflight.yml`); `mozilla-actions/sccache-action`
   закреплён на SHA `fc920bf0ec8de6ee65d409111f7ec508035751ba` (v0.0.11), `version: v0.22.0`.
   GHA cache backend (`SCCACHE_GHA_ENABLED=true`) — для push/schedule/workflow_dispatch и
   PR из этого же репозитория; `SCCACHE_GHA_RW_MODE=READ_ONLY` на `pull_request`,
   `READ_WRITE` на доверенных событиях; для PR из форков `SCCACHE_GHA_ENABLED=false` и
   `SCCACHE_GHA_VERSION` пуст (sccache включает GHA-бэкенд и по наличию VERSION; без
   обоих — локальный диск, без токенов). Секреты не используются.

## Последствия и риски

- Без инструмента или при `MT_COMPILER_CACHE=OFF` поведение сборки прежнее — инструмент
  необязателен.
- Ложные хиты: ключи включают компилятор/флаги/вход (проверено сменой флага и
  компилятора); `ccache` для clang-cl отклонён.
- Раздувание GHA-кэша: namespace на job, лимит 10 ГБ, purge через `SCCACHE_GHA_VERSION`.
- Основное время CI-job'ов — тесты (Build 13–20 с), поэтому эффект ограничен шагом Build и
  стабильностью; кэш не подменяет `compile_commands.json` и гейты.
- **Откат:** убрать шаг action/env и `-DMT_COMPILER_CACHE=ON` (или локально
  `-DMT_COMPILER_CACHE=OFF`); инкремент `SCCACHE_GHA_VERSION` очищает GHA-кэш.
