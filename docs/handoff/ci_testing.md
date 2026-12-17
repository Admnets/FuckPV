# Handoff: тесты/CI — ускорение level-тестов (T-046)

**Дата:** 2026-12-17. **Задача:** T-046 (P0, CI-001). **Зона:** `tests/tooling/`,
`tools/mtgen/` (только оптимизация без изменения байтов), `CMakeLists.txt`,
`.github/workflows/`, документация.

## 1. Профилирование этапов (до/после)

Машина: Windows, w64devkit GCC, Python 3.13.3, 4 логических CPU, native `mtbake`.
«До» — `main` до T-046; «После» — эта ветка (последовательный запуск этапов, если не
указано иное; один прогон `build_once`: gen-texture/gen-mesh → bake-lightmaps → compile).

### `race_ring` (16 текстур, 22 меша)

| Этап | До, с | После, с | Примечание |
|---|---:|---:|---|
| `gen-texture` (16 спеков, 1 процесс) | 83,23 | 25,08 | −3,3× (pure-Python: `tools/mtgen/texcore.py`) |
| `gen-texture` (4 параллельных subprocess) | — | 10,52 | используется в тесте T-046 |
| `gen-mesh` (22 спека) | 1,50 | 1,50 | |
| `bake-lightmaps` | 40,00 | 40,00 | Python `.mtbs`/отчёты ≈1,2 с; **C `mtbake` 36,8–39,2 с** |
| `compile` (.mtlvl, ассеты+лайтмапы) | 1,73 | 1,73 | |
| `validate --asset-dir` | 0,55 | 0,55 | |
| `info --json` | 0,81 | 0,81 | |
| **Один прогон пайплайна (сумма)** | **127,82** | **~56** (с паралл. gen; 70 без) | |
| **Full-тест (2 прогона + проверки)** | **~260** (CTest) | **109,4** | 352 проверки PASS |
| **Fast-тест (1 прогон + все golden/бюджеты/validate)** | — | **55,9–57,8** | 291 проверка PASS |

### `bando` (T-041, 17 текстур, 59 мешей; замер на scratch-worktree T-041 + оптимизированный `mtgen`)

| Этап | До (CTest, T-041) | После, с |
|---|---:|---:|
| `gen-texture` (17 спеков, 1 процесс) | — | 29,79 (в тесте — параллельно по спекам) |
| `gen-mesh` (59 мешей) | — | 1,26 |
| `bake-lightmaps` | — | 19,73 (`mtbake` C) |
| `compile` | — | 2,48 |
| `validate --asset-dir` / `info` | — | 1,25 / 0,74 |
| Fast generic (`level_bando_fast`, 1 прогон) | — | **34,9** (52 проверки PASS) |
| Full (`level_bando_test`, 2 прогона) | ~115 (локально) | **69,6** (653 проверки PASS) |

### Вывод по узким местам

- `gen-texture` был главным pure-Python узким местом (83 с): ~55 % — `cell_hash`/`mix64`
  на каждый угол value-noise (34 млн вызовов), ~30 % — DXT1-энкодер (158 тыс. блоков).
- После оптимизации `gen-texture` остаётся ~10 с (параллельно по спекам) и **~40 с `mtbake`**
  (C, `tools/mtbake/`) — теперь доминирующий этап одного прогона. `mtbake` в зону T-046 не
  входил (C-бейкер, Dev-H); алгоритм не менялся, байты golden сохранены. Кандидат на
  отдельную оптимизацию (без изменения порядка FP-операций) — задача Dev-H.
- `gen-mesh`, `compile`, `validate`, `info` — секунды/доли секунды, не узкие места.

## 2. Оптимизации без изменения байтовых артефактов

`tools/mtgen/texcore.py` (stdlib, без новых зависимостей; вся арифметика целочисленная,
порядок операций и результаты идентичны):

- memoization `cell_hash(...) & 0xFF` (`_CELL8_CACHE`, сброс на текстуру) + инлайн `mix64`;
- таблица `_FADE_TABLE[0..1023]` вместо `_fade()` в горячем цикле;
- кэш полей `fbm`/`fbm_aniso` (`_FIELD_CACHE`, ключ `(kind, w, h, px, py, octaves, seed, alias)`)
  с построением поля по предвычисленным per-octave сеткам ячеек и весам x/y (`_build_fbm_field`);
  при выходе `(x, y)` за границы — прежний скалярный расчёт;
- DXT1: таблицы квантования `_Q5/_Q6`, развёрнутый `_eval_endpoints`, накопление сумм в
  `_refine_endpoints`/mean-split без списков, прямое индексирование пикселей в `encode_dxt1`;
- `seam_check` — прямое индексирование каналов без функции `val()` (порядок суммирования сохранён).
- `tools/mtgen/textures.py`: `reset_noise_cache()` в начале `generate_texture` (ограничение памяти).

Проверка эквивалентности: все 16 `.mttex` race_ring совпали по SHA-256 с `golden.json`
(`textures ok 16 bad 0`), `test_level_race_ring.py --mode fast/full` — PASS (291/352),
`test_level_bando.py` — PASS (653), `.mtlvl`/лайтмапы совпали с committed/golden.

## 3. Разделение тестов fast/slow (CTest-метки)

`tests/tooling/test_level_race_ring.py`:

- `--mode fast` — один прогон пайплайна в temp-каталоге (gen-texture по спекам параллельно
  через subprocess-пул, gen-mesh, bake-lightmaps, compile) + все статические проверки
  `level.json`, golden SHA-256 ассетов/страниц/`.mtlvl`, равенство committed `.mtlvl`, `info`
  бюджеты/хеши, `validate --asset-dir` 0 ошибок, `check-source`, C-loader, `preview map`;
- `--mode full` (по умолчанию для ручного запуска) — то же + два свежих прогона и сравнение
  байт-в-байт (ассеты, bake-выходы, `.mtbs`, `.mtlvl`) — метка `slow`.

`CMakeLists.txt`:

- `level_race_ring_test` — `--mode fast`, `LABELS "level"`, `COST 60` (default CTest);
- `level_race_ring_test_slow` — `--mode full`, `LABELS "slow;level"`, `COST 120` (`ctest -L slow`);
- `level_bando_fast` — при наличии `levels/bando/level.json` (после T-041), generic-скрипт
  `tests/tooling/test_level_fast.py` (тот же fast-набор для любого уровня), `LABELS "level"`;
- `if(TEST level_bando_test)` → `LABELS "slow;level"` (полный тест T-041 остаётся в `slow`);
- `COST` для тяжёлых tooling-тестов, чтобы `ctest -j` запускал их первыми (снижение хвоста).

Команды:

```powershell
# default (fast) набор — без slow, параллельно
ctest --test-dir <build> --output-on-failure -LE slow -j 4
# полный double-run детерминизма level-тестов
ctest --test-dir <build> -L slow -j 2
```

Важно: голый `ctest` без `-LE slow` исполнит и `slow`-тесты (это стандартное поведение CTest);
каноническая «default»-команда — `ctest -LE slow -j <N>`, она же используется в CI.

## 4. CI

- `ci.yml`: `linux-x64` и `windows-msvc` — `ctest -LE slow -j <N>` (быстрый default-набор);
  `linux-arm64` (QEMU) — `ctest -LE "slow|level"` (исключены все level-тесты: `mtbake` под
  QEMU ~6–7×, T-045 заменён на меточную схему); `wasm-node` — `ctest -LE slow` (в WASM нет
  `mtbake`/level-тестов); новый job `linux-x64-slow` (`if:` push в `main` / `schedule` /
  `workflow_dispatch`, НЕ на PR) — `ctest -L slow -j 2`, timeout 30 мин, ночной `schedule`.
- `betaflight.yml`: оба job'а — `ctest -LE "slow|level" -j ...` (level-тесты не зависят от
  FC-бэкенда и покрыты в `ci.yml` — дублирование тяжёлых прогонов убрано).

## 5. Целевые бюджеты времени (T-046)

| Показатель | Целевой бюджет | Замер T-046 |
|---|---|---|
| Default `ctest -LE slow -j 4` (native, 4 CPU) | ≤ 60–90 с | **79,5 с** (level_race_ring_test 57,8–79,4 с под нагрузкой; остальные 32 теста перекрываются) |
| PR CI `linux-x64` (configure+build+fast ctest+gates) | ≤ 8 мин | локально сборка ~40 с; CI-прогон ожидается ~2–3 мин (было 5м38с с тяжёлыми тестами на PR #48) |
| Slow-набор `ctest -L slow` (native) | отдельный ограниченный запуск | race_ring full **109,4 с**; bando full **69,6 с**; job timeout 30 мин, `-j 2` |
| QEMU ARM64 job | без level-тестов | `-LE "slow|level"`; уровень-тесты не исполняются |

## 6. Отклонения / открытые вопросы

- `tests/tooling/test_level_bando.py` и `levels/bando/` отсутствуют в `main` (открытый PR #48,
  T-041). В этой ветке: generic `test_level_fast.py`, условная регистрация `level_bando_fast`
  и авто-метка `slow;level` для `level_bando_test` при слиянии T-041. Возможен текстовый
  конфликт в `CMakeLists.txt` рядом с `add_test(NAME level_race_ring_test ...)` — при
  rebase/merge сохранить обе регистрации.
- `mtbake` (C, `tools/mtbake/`) — доминирующий этап (~37–40 с race_ring, ~20 с bando); не
  входил в разрешённую зону T-046 и не изменялся (детерминизм/байты важнее); рекомендуется
  отдельная задача Dev-H на профилирование/ускорение без изменения FP-порядка.
- QEMU ARM64: даже fast-вариант (один bake) на эмулируемом `mtbake` занимает минуты,
  поэтому в `linux-arm64` исключаются все level-тесты по метке `level` (а не только `slow`).
- Правки workflow T-046 применяются в `.github/workflows/ci.yml` и `betaflight.yml`
  (коммит с scope `workflow`): `-LE slow`/`-LE "slow|level"` в PR/ARM64 job'ах, отдельный
  `linux-x64-slow` job (schedule/push main/workflow_dispatch) для `-L slow`. Имя slow-теста
  `level_race_ring_test_slow` выбрано так, чтобы старый `-E "level_(race_ring|bando)_test"`
  в `ci.yml` также исключал его в QEMU ARM64. Временный `ci/T-046-workflows.patch` удалён
  после применения.

## 7. Job `llvmpipe-smoke` (T-047): Linux EGL/GLX + Mesa llvmpipe

**Назначение:** exit-критерий Stage 3 «llvmpipe smoke» (AUDIT-007a/007b A-001) — реальный
headless GL-smoke и SSIM golden на Mesa llvmpipe, а не SKIP 77. Запускается на каждом PR и
push в `main` (`ubuntu-latest`, timeout 30 мин); длится ~50 с (CI run `49991134097`, job
`154094795894`: setup/apt 17 с, configure 2 с, build 7 с, probe 1 с, ctest 11 с, bench <1 с).

**Шаги:**
1. apt: `ninja-build cmake gcc binutils mesa-utils libegl1 libegl-mesa0 libgl1
   libgl1-mesa-dri libglx-mesa0 libx11-6 xvfb` (на `ubuntu-26.04`: Mesa 26.2.4,
   `libegl1/libgl1 1.7.0-3`); печатаются версии пакетов и путь `swrast_dri.so`.
2. Configure default cleanroom (`gcc`, Release, Ninja) и build только `mt_gl_smoke
   mt_ref_render`.
3. Probe **без X-сервера** (EGL surfaceless, `EGL_PLATFORM_SURFACELESS_MESA` через
   `mt_platform.c`): `mt_gl_smoke` на synthetic-фикстуре 640×360; шаг падает, если нет
   `GL_RENDERER=.*llvmpipe`, `GL_VERSION` или `mt_gl_smoke: OK`.
4. `xvfb-run -a ctest --test-dir build/llvmpipe -R '^(mt_gl_smoke_test|render_golden_test)$'
   -V --no-tests=error` с `MT_GL_REQUIRE_RENDERER=llvmpipe`. Шаг падает при `Skipped`/`SKIP: no
   GL`, если нет фаз golden (`INFO: render golden comparison: frames=9`, `INFO: real-level
   golden comparison: frames=14`), не «100% tests passed ... out of 2» (поддерживаются оба
   формата ctest: CMake 3/4) или меньше двух `checks=... fails=0`.
5. Bench **без X-сервера** (EGL surfaceless): synthetic 640×360 (`--bench 30`), 1280×720
   (`--bench 10`), `race_ring/start_spawn` 640×360 (`--bench 5`), `bando/yard_overview`
   1280×720 (`--bench 3`); требуется строка `mt_gl_smoke: BENCH`.
6. Артефакт `llvmpipe-smoke-logs` (`gl_llvmpipe_probe.log`, `gl_llvmpipe_ctest.log`,
   `gl_llvmpipe_bench.log`, retention 14 дней; выгружается и при падении).

**Окружение:** `LIBGL_ALWAYS_SOFTWARE=1`, `GALLIUM_DRIVER=llvmpipe`, `MT_GL_REQUIRE_RENDERER=llvmpipe`
(strict-режим `tests/tooling/test_mt_gl_smoke.py`: отсутствие GL → FAIL вместо SKIP 77 +
проверка подстроки в `GL_RENDERER`). Без переменной поведение локально/на Windows прежнее.

**Результат T-047 (факт):** `GL_VENDOR=Mesa`, `GL_RENDERER=llvmpipe (LLVM 22.1.2, 256 bits)`,
`GL_VERSION=4.6 (Compatibility Profile) Mesa 26.2.4-1ubuntu1~26.04.1`, `GLSL=4.60`;
`mt_gl_smoke_test` 98/0 (0,64 с), `render_golden_test` 569/0 (10,44 с; synthetic mean SSIM
0,999992, race_ring 0,998454, bando 0,993512, min 0,984758, max outlier 0,004019 — пороги не
менялись); bench: synthetic 640 0,7864 мс/кадр (1 271,62 FPS), 720p 3,0411 мс/кадр
(328,82 FPS), race_ring spawn 640 3,1638 мс/кадр (316,07 FPS), bando/yard_overview 720p
11,9655 мс/кадр (83,57 FPS). Подробно — `docs/perf/render_retro.md` §18.

**CI-история отладки:** run `49988710619` и `49989251930` — grep `GL_RENDERER` в ctest-логе
(строки префиксуются `N: `, а на успехе GL-строки не печатаются); `49989918370` — CMake 4
печатает «100% tests passed out of 2» без «, 0 tests failed»; `49990530441` — выявлен дефект
Linux surfaceless-пути (`mt_platform.c` искал только `eglGetPlatformDisplayEXT`; исправлено на
core EGL 1.5 `eglGetPlatformDisplay` + EXT/eglGetProcAddress); `49991134097` — success.

**Локальный аналог (Linux):** команды — `docs/DEV_SETUP.md` §6 (подраздел «EGL/GLX +
llvmpipe smoke»); для Windows-машины без Linux — только CI job (WSL/Docker отсутствуют).
