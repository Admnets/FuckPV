# agent_workflow.md — параллельная разработка 6–10 ИИ-агентами

**Agent 01**, 2026-12-14. Процесс для команды из 6–10 агентов (9 ролей), работающих в
одном монорепозитории. Цель — параллелить модули, не ломая контракты и не устраивая
«большой взрыв» интеграции.

## 1. Роли и зоны ответственности

| Агент | Роль | Папка | Публичный заголовок | Может ревьюить |
|---|---|---|---|---|
| 01 | Core Architect & AI-Pipeline Lead | `src/platform/`, `src/app/`, `tools/`, `cmake/`, `ci/` | `mt_types.h`, `mt_platform.h`, `mt_audio_device.h`, `mt_fs.h`, `mt_log.h`, `mt_api.h` | все |
| 02 | FC / Betaflight SITL | `src/fc_sitl/` | `fc_sitl.h` | `core_*`, `render` (FC-часть) |
| 03 | Powertrain / Battery / Bluejay | `src/core/powertrain/` | `core_powertrain.h` | `core_physics`, `core_body` |
| 04 | Aerodynamics / Core Physics | `src/core/math/`, `src/core/units/`, `src/core/body/`, `src/core/physics/` | `core_math.h`, `core_units.h`, `core_body.h`, `core_physics.h` | `core_powertrain`, `fc_sitl` |
| 05 | Graphics / Levels | `src/render/`, `levels/`, `shaders/`, `assets/` | `render_retro.h` | `ui_layer`, `mt_app` (render) |
| 06 | Camera / UI | `src/ui/`, `presets/` | `ui_layer.h` | `render_retro`, `mt_app` |
| 07 | HID / Audio | `src/platform/hid/`, `src/audio/` | `platform_hid.h`, `audio_synth.h` | `mt_platform`, `ui_layer` (input) |
| 08 | Build / QA | `tests/`, `ci/`, `tools/ci/` | — | все (CI/тесты) |
| 09 | AI Tooling / Docs | `docs/`, `tools/mmake/`, `schemas/` | — | `tools/`, `docs/` |

Правило: **агент пишет только в своей папке и в своём заголовке**. Чужие заголовки
(`include/mt_api/*`) — read-only; изменение — только через RFC и approval владельца.

## 2. Артефакты координации

| Артефакт | Кто владеет | Зачем |
|---|---|---|
| `CONSTRAINTS.md` | оркестратор | жёсткие ограничения C1–C10 |
| `INTERFACES_BASELINE.md` | оркестратор | базовые контракты v0.1 |
| `include/mt_api/*.h` | владельцы | единственная публичная поверхность |
| `contracts.lock.json` | Agent 01/08 | SHA-256 публичных заголовков + ABI hash |
| `modules.json` | Agent 01 | DAG и разрешённые зависимости |
| `CODEOWNERS` | Agent 01 | кто владеет папкой |
| `docs/ADR/NNN-*.md` | автор RFC | решения и изменения контрактов |
| `docs/status/<agent>.md` | каждый агент | что сделано, что блокирует, следующий шаг |
| `docs/integration/YYYY-MM-DD.md` | Agent 08 | итоги ежедневной интеграции |
| `tests/replays/*.mtrep` | Agent 08 | эталонные реплеи |
| `tests/golden/` | Agent 05/08 | эталонные кадры/шейдеры |

## 3. Ветки, коммиты, PR

- **Trunk-based.** `main` защищена; прямой push запрещён. Все изменения — через PR.
- Ветка: `agent/<двузначный id>-<role>/<ticket>-<slug>`, например
  `agent/02-fc/det-time-shim`.
- Коммит: `<module>: <imperative summary>`, например
  `fc_sitl: replace micros with deterministic tick shim`.
- Один PR = один модуль = одна логическая задача. Цель ≤ 400 изменённых строк
  (без generated/vendored); больше — дробить.
- **Merge queue** (очередь merge): PR попадает в очередь только после зелёного CI и
  approval; очередь перепроверяет сборку на актуальном `main`.
- Squash merge; ветка удаляется после мержа.
- Запрещено: force-push в `main`, правка чужих файлов «для сборки», рефакторинг
  несвязанного кода, переформатирование (clang-format только своих строк).

## 4. Contract freeze

1. `contract-v0.1` — baseline (`INTERFACES_BASELINE.md`), тег на `main`.
2. До `contract-v0.2` заголовки можно расширять additive (новые поля в конец, новые
   функции) с approval владельца.
3. `contract-v0.2` ставится после сведения `fc_sitl.h`, `render_retro.h`,
   `platform_hid.h`, `ui_layer.h`. С этого момента — **freeze window**: заголовки
   не меняются, пока идёт интеграционная волна.
4. Изменение в freeze window — только RFC (`docs/ADR/`), `contract-change` label,
   approval Agent 01 + владелец, обновление `contracts.lock.json` и всех stub'ов.
5. CI сравнивает `include/mt_api/*.h` с `contracts.lock.json`; расхождение без метки
   `contract-change` — fail.

## 5. Stub-реализации и контрактные тесты

- `MT_USE_STUBS=ON` заменяет модуль на `src/stubs/<module>_stub.c`.
- Stub обязан:
  - возвращать `MT_OK` и детерминированные данные (фиксированные `cp_state`, `fc_outputs`,
    `rr_caps` с GL 2.1-лимитами, `as_*` — тишина);
  - проходить тот же контрактный тест, что и реальный модуль;
  - не включать OS/GL/third-party.
- `MT_USE_STUBS=OFF` — реальные модули; контрактные тесты гоняются в обоих режимах.
- `mmake smoke --stubs` — smoke-мир на stub'ах; `mmake smoke` — на реальных модулях.
- Stub не является «временным мусором»: он живёт в репо и поддерживается, пока модуль
  не стабилен.

## 6. Smoke-мир

`levels/_smoke/` — минимальный уровень: 100×100 м земля, 4 бокса, рампа, 1 свет,
2 000 треугольников, 1 материал, 1 lightmap 256×256. `presets/_smoke/drone.json` —
5" квадрокоптер 6S, масса 0,68 кг. `tests/replays/smoke_10s.mtrep` — 10 секунд
(80 000 тиков), seed `0x1234`, профиль High.

Команда:
```bash
mmake smoke --headless --replay tests/replays/smoke_10s.mtrep \
  --hash-out build/smoke.hash
```
Ожидание: `build/smoke.hash` совпадает с `tests/smoke/expected_high.hash` на Windows x64,
Linux x64, WASM. Smoke-мир — обязательный gate для каждого PR, затрагивающего
`core_*`, `fc_sitl`, `render_retro`, `mt_app`.

## 7. Пошаговый workflow агента

### Шаг 0. Подготовка (один раз)
1. Прочитать `CONSTRAINTS.md`, `INTERFACES_BASELINE.md`, `AGENTS.md`.
2. Прочитать свой заголовок и `modules.json` (разрешённые deps).
3. Запустить `mmake build --preset linux-gcc` и `mmake test` — убедиться, что база зелёная.
4. Открыть `docs/status/<agent>.md`, найти свой ticket/блокер.

### Шаг 1. Взять задачу
1. Ticket в `docs/status` (или issue) с acceptance criteria.
2. Проверить Definition of Ready (§9).
3. Создать ветку `agent/<id>-<role>/<ticket>-<slug>`.

### Шаг 2. Контрактный тест первым
1. Написать/дополнить `tests/contract/test_<module>.c` под новое поведение (red).
2. Если нужен новый публичный символ — RFC + approval **до** реализации.

### Шаг 3. Stub/реализация
1. Если модуль ещё не готов — stub с детерминированным поведением.
2. Реализация в `src/<module>/`; только разрешённые include.
3. Никаких `malloc/free` в тике, никаких `time/rand/getenv` в core.
4. Комментарии `// thread:`, `// owns:`, `// deterministic:` у публичных функций.

### Шаг 4. Локальные проверки
```bash
cmake --preset linux-gcc && cmake --build --preset linux-gcc -j 8
ctest --preset linux-gcc --output-on-failure
python3 tools/ci/check_deps.py
python3 tools/ci/check_symbols.py --build build/linux-gcc
mmake smoke --headless          # если затронут sim/render
mmake determinism --replay tests/replays/smoke_10s.mtrep --platforms linux
```
Windows/WASM — в CI, но агент обязан прогнать хотя бы `linux-gcc` + `wasm` локально
или в CI до запроса ревью.

### Шаг 5. PR
1. Заполнить шаблон (§8), приложить логи/хэши.
2. Добавить `contract-change` label, если трогал `mt_api`.
3. Запросить review: peer-агент + владелец затронутого модуля; для контракта — Agent 01.
4. Ответить на замечания; не форсить чужие ветки.

### Шаг 6. CI и merge
1. Все job'ы зелёные: build (4 цели), unit, contract, determinism (3 платформы),
   size, license, shader, smoke.
2. Merge queue; squash; ветка удаляется.
3. Обновить `docs/status/<agent>.md` и `CHANGELOG.md` (если нужно).

### Шаг 7. Интеграция
1. Agent 08 запускает `mmake integration` (все модули, smoke, 3 платформы).
2. При расхождении хешей — `mt_state_diff`, первый расходящийся тик, owner чинит в своём
   модуле; контракт не меняется без RFC.
3. Ежедневный отчёт `docs/integration/YYYY-MM-DD.md`.

## 8. Шаблон PR

```markdown
## [<module>] <краткое название>

**Agent:** <01..09>  **Module:** <module>  **Ticket:** <id>
**Branch:** `agent/<id>-<role>/<ticket>-<slug>`

### Что и зачем
- ...

### Контракт
- [ ] Публичный заголовок не менялся
- [ ] Менялся: RFC `docs/ADR/NNN-*.md`, label `contract-change`, approval: <names>
- [ ] `contracts.lock.json` обновлён

### Тесты
- [ ] `ctest` (unit + contract) — pass
- [ ] `check_deps.py` — pass
- [ ] `check_symbols.py` — pass
- [ ] `smoke` — hash: `<hash>` (expected: `<hash>`)
- [ ] `determinism` — win/linux/wasm: pass (или N/A, почему)
- [ ] ASan/TSan — pass (если применимо)

### Производительность и размер
- Бюджет: <мкс/тик или мс/кадр>; замер: <до/после>
- Размер: +<КБ> (битарь/пакет); `size-report` — pass
- Аллокации в тике: 0

### Лицензии и зависимости
- [ ] Новых third-party нет
- [ ] Новые: <name>, <license>, запись в `LICENSES/`

### Риски и откат
- Риск: ...
- Откат: revert commit / feature flag <flag>

### Скриншоты/логи (для render/ui)
- ...
```

## 9. Definition of Ready (DoR)

1. Контракт (заголовок) существует и заморожен или согласован RFC.
2. Stub (если модуль ещё не готов) существует.
3. Acceptance criteria измеримы (числа, хеш, бюджет).
4. Указаны зависимости и порядок мержа.
5. Есть тест-план (unit/contract/determinism/smoke).

## 10. Definition of Done (DoD)

1. Код в `src/<module>/`, публичный API в `include/mt_api/`.
2. Только разрешённые зависимости; `check_deps.py` и `check_symbols.py` зелёные.
3. Unit + contract + determinism/smoke тесты; ASan/TSan где применимо.
4. Сборка на 4 целях; `-Wall -Wextra -Werror`; clang-format.
5. Нет `malloc/free` в тике; нет `time/rand/getenv` в core.
6. Бюджет измерен и записан в `docs/perf/<module>.md`.
7. Публичные функции имеют `thread/owns/deterministic`.
8. `api_contracts.md`/`CHANGELOG.md` обновлены, если менялся контракт.
9. License header; новые зависимости — в `LICENSES/`.
10. PR review: peer + owner; contract-change — Agent 01; CI зелёный.
11. Нет `TODO` без issue; нет закомментированного кода.
12. Документация/пример использования (если публичный API).

## 11. Порядок мержа (волны)

| Волна | Модули | Условие входа |
|---|---|---|
| 0 | `mt_types`, `mt_api`, `modules.json`, CI, stubs | Stage 0 |
| 1 | `core_math`, `core_units`, `mt_platform` | волна 0 |
| 2 | `core_body`, `core_powertrain`, `core_physics` (stub), `render_retro` skeleton | волна 1 |
| 3 | `fc_sitl`, `render_retro` (world), `audio_synth`, `ui_layer`, `platform_hid` | волна 2 |
| 4 | `mt_app`, `_smoke`, replay, determinism | волна 3 |
| 5 | perf/size, Betaflight deterministic harness, release | волна 4 |

Внутри волны модули можно делать параллельно; мерж — по готовности и зелёному CI.
Зависимый PR не мержится раньше, чем его зависимость в `main` (или используется stub).

## 12. Правила ревью

- Ревьюер: один peer-агент (не автор) + владелец затронутого модуля. Для `mt_api` —
  Agent 01. Для CI/тестов — Agent 08.
- Проверять: контракт, владение, потоки, аллокации, детерминизм, бюджет, тесты,
  отсутствие чужих include, лицензии.
- Не проверять стиль, который делает clang-format; не требовать переписывания
  несвязанного кода.
- Замечания — по существу; блокирующие помечать `blocking:`, остальные — `nit:`.
- Автор отвечает на все `blocking:` до мержа; `nit:` — по желанию.

## 13. CI-gates и SLA

| Gate | Что проверяет | SLA |
|---|---|---|
| `build` | 4 цели, warnings=errors | ≤ 8 мин |
| `unit` | ctest unit | ≤ 2 мин |
| `contract` | header/ABI/ownership/threads/symbols | ≤ 3 мин |
| `determinism` | smoke + matrix, 3 платформы | ≤ 10 мин |
| `size` | пакет ≤ 100 МБ, отчёт по компонентам | ≤ 2 мин |
| `license` | SPDX, `LICENSES/`, GPL source offer | ≤ 1 мин |
| `shader` | glslang + headless Chrome, 20 вариантов | ≤ 4 мин |
| `smoke` | `_smoke` + реплей | ≤ 3 мин |

PR с красным gate не попадает в merge queue. Flaky-тест — issue + quarantine (не
игнорировать); повторный flaky за 7 дней — блокировка мержей до фикса.

## 14. Коммуникация и эскалация

- Ежедневно: каждый агент обновляет `docs/status/<agent>.md` (сделано/блокер/next).
- Agent 08 — ежедневный `docs/integration/YYYY-MM-DD.md`: что смержено, что упало,
  какие хеши разошлись.
- Блокер > 4 часов: label `blocked`, комментарий в PR с описанием и вариантами.
- Спор о контракте: Agent 01 решает в течение 24 часов; решение — в `docs/ADR/`.
- Нельзя «обходить» контракт локальной копией заголовка или `extern`-объявлением.

## 15. Метрики и антипаттерны

Метрики:
- PR size ≤ 400 LOC (90-й перцентиль).
- Cycle time ≤ 48 часов от ветки до мержа.
- Incremental build ≤ 60 с на модуль; полная ≤ 8 мин.
- Flaky rate < 1%.
- Доля PR с контрактными изменениями ≤ 10% (иначе контракты слишком часто ломаются).

Антипаттерны:
- «Большой взрыв»: 2000 строк в одном PR, 5 модулей.
- Правка чужого заголовка «чтобы собралось».
- Новый третий-party без лицензии/ADR.
- `#include "../other_module/private.h"`.
- `malloc` в `cp_step/fc_step`.
- Изменение `dt`/`MT_TICK_HZ` без RFC.
- Игнорирование предупреждений `-Werror`.
- Ручная правка `build/gen`, `assets/baked`, `third_party`.
- «Временный» `TODO` без issue.
- Смена профиля/seed в реплее без обновления expected hash.

## 16. Пример двухнедельного спринта (8 агентов)

| День | 01 | 02 | 03 | 04 | 05 | 06 | 07 | 08 |
|---|---|---|---|---|---|---|---|---|
| 1–2 | Stage 0, CI | SITL spike | core_powertrain stub | core_math | shader_gen | ui stub | HID stub | tests |
| 3–5 | platform GL | deterministic time | battery/motor | units/body | material/batch | ui main | HID/audio | determinism |
| 6–8 | app loop | FC SITL port | ESC Bluejay | physics facade | world/lightmap | garage/OSD | audio rotor | smoke |
| 9–10 | integration | MSP/BB | hash/tests | hash/tests | post/FPV | input | WebHID | perf/size |

Критический путь — `platform → render → assets → smoke`; FC идёт параллельно, но его
WASM-spike должен быть завершён к дню 5, иначе включается fallback (clean-room FC для web).
