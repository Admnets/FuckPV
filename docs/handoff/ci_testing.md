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

## 8. T-049: возврат default `ctest` в бюджет (оптимизация `mtbake` + кэш `gen-texture`)

**Дата:** 2026-12-17. **Задача:** T-049 (AUDIT-007a A-002, MINOR). **Зона:** `tools/mtbake/`,
`tests/tooling/`, `docs/handoff/ci_testing.md`, `docs/DEV_SETUP.md`. Цель — вернуть default
`ctest -LE slow -j 4` в целевой бюджет (≤60–90 с, в `DEV_SETUP.md` ≤ 90 с) без изменения
golden/байтовых артефактов, детерминизма и покрытия.

### 8.1 Профилирование fast-пайплайна (ДО, `main` `88c613b`, GCC 16.2.0, 4 логических CPU)

Машина: Windows, w64devkit, Python 3.13.3; один прогон пайплайна (этапы, без конкуренции).

| Этап | race_ring, с | bando, с |
|---|---:|---:|
| `gen-texture` (параллельно, 4 воркера) | 10,94 (сумма CPU 34,1) | 10,03 (сумма CPU 38,7) |
| `gen-mesh` | 1,18 | 0,69 |
| `bake-lightmaps` | 40,23 | 19,53 |
| `compile` | 1,70 | 2,50 |
| `validate` / `info` / `check-source` / `preview` | 0,56 / 0,83 / 0,16 / 0,19 | 1,26 / 0,74 / 0,17 / 0,26 |
| **один прогон (сумма)** | **55,8** | **35,2** |
| `ctest -LE slow -j 4` ДО | **96,4–119,6** (доминирует `level_race_ring_test` 83–95 с под нагрузкой) | |

Внутри `mtbake` (инструментированная сборка, `clock()`):

| Фаза | race_ring ДО, с | bando ДО, с | race_ring ПОСЛЕ, с | bando ПОСЛЕ, с |
|---|---:|---:|---:|---:|
| `bvh_build` | 0,003 | 0,014 | 0,003 | 0,029 |
| `rasterize+direct` (солнце 16 + AO 32 лучей/люксель) | 1,516 | 2,400 | 1,436 | 2,234 |
| `build_patches` | 0,016 | 0,008 | 0,015 | 0,006 |
| `patch_initial` | 0,244 | 0,269 | 0,229 | 0,257 |
| `patch_bounce_pass` | 4,408 | 1,226 | 2,028 | 0,786 |
| `transfer_3nn` (O(luxels×patches)) | **28,632** | **12,443** | 0 (all-zero shortcut) | 0 |
| `hero_select`+`hero_exact_sum` | 3,168 | 1,285 | 0,440 | 0,313 |
| `encode` | 0,008 | 0,007 | 0,007 | 0,005 |
| **mtbake всего (wall)** | **39,0** | **17,3** | **4,06** | **3,60** |

Причина: `patches=36864` (race_ring, сетка 1 м по 192×192 м) и `19200` (bando), при этом
плоские копланарные патчи террейна/земли дают `cos_i = 0` — фактических лучей bounce/hero
**0** (`bounce_patch_pairs=0`, `bounce_hero_rays=0` в `bake_report.json`), но исходный код
всё равно проходил все `patches²` (пары) и `luxels×patches` (≈8,5 млрд итераций для race_ring)
с `sqrtf` на каждой.

### 8.2 Оптимизации `tools/mtbake/mtb_bake.c` (без изменения байтов/FP-порядка)

- **2D-грид патчей** (`MtbPatchGrid`, CSR по XZ, ячейка `bounce_radius_m/4`): кандидаты
  запроса с радиусом `bounce_radius_m` (30 м) перечисляются только из ячеек, пересекающих
  XZ-квадрат `pos ± (rb + 1e-3)`; любой патч с `d <= rb` гарантированно попадает в этот
  квадрат (|dx|,|dz| <= d <= rb). Все прошедшие кандидаты идут по прежнему точному пути.
- **Безопасный префильтр до `sqrtf`**: `(double)d2 > rb*rb*(1+1e-6)` ⇒ `sqrtf(d2) > rb`
  гарантированно (с запасом больше ошибки округления), поэтому пара отбрасывается до
  `sqrtf`; вблизи границы считается точный `sqrtf` и прежнее сравнение `d > rb`.
- **Сохранение порядка суммирования**: `patch_bounce_pass` по-прежнему суммирует пары в
  строго возрастающем `j` (грид лишь помечает кандидатов `stamp`, затем скан `j=0..N-1`);
  `transfer_3nn` переведён на полный порядок `(weight desc, patch index asc)` — это в
  точности эквивалент исходной вставки top-3 при `j` по возрастанию со строгим `w > bw[k]`,
  включая равенства; `hero_select` сохраняет top-k по `(score desc, index asc)` и сортировку
  выбранных id. Сумма по k (рангам) и формулы весов не менялись.
- **Точный all-zero shortcut**: если весь буфер косвенной радиации `e_total` побитово
  равен `+0.0f`, `transfer_3nn` для любого люкселя даёт `+0` (веса строго положительны),
  поэтому цикл `luxels×patches` пропускается; при любом ненулевом байте работает полный путь.
- `mtbake` остаётся однопоточным (`--jobs` не влияет на байты), новых зависимостей нет.

Проверка эквивалентности: `pages_hash` race_ring `0x060b953199f1b286` и bando
`0xe26be25163da7b23` совпали до/после; `mtbake_core_test` PASS (1,07 с), `mtool_lightmap_test`
PASS; `level_race_ring_test` 291/0, `level_bando_fast` 52/0; full double-run — PASS.

### 8.3 Кэш `gen-texture` для fast-режима (`tests/tooling/mtgen_cache.py`)

- Ключ SHA-256: `CACHE_VERSION`, `python major.minor`/`sys.platform`, SHA-256 всех
  `tools/*.py` и `tools/mtgen/*.py`, а также **байтов всех** `*.tex.gen.json` уровня —
  изменение любого спека/генератора/версии Python автоматически даёт промах (нет «залипания»).
- Запись: приватный temp-каталог → `manifest.json` (per-file SHA-256/size + статус по спекам)
  → атомарный `os.replace` каталога в `%TEMP%/fpv_mtgen_cache/<key>`. Попадание
  перепроверяет SHA-256 всех файлов манифеста перед копированием в workdir; повреждённая
  запись (проверено ручным порчей `.mttex`) обнаруживается и перегенерируется.
- Используется **только** fast-режимом (`level_race_ring_test`, `level_bando_fast`);
  полный double-run (`--mode full`, метка `slow`) передаёт `use_cache=False` и всегда
  генерирует ассеты заново — детерминизм double-run не ослаблен. Проверки golden SHA-256
  `.mttex` и счётчики проверок сохранены (291 и 52).

### 8.4 Замеры ПОСЛЕ (та же машина, 4 логических CPU)

| Показатель | ДО | ПОСЛЕ |
|---|---:|---:|
| default `ctest -LE slow -j 4`, холодный кэш | 96,4–119,6 с | **73,1 с** |
| default `ctest -LE slow -j 4`, тёплый кэш (3 прогона) | — | **49,55 / 52,47 / 50,81 с** (среднее 50,94, min 49,55, max 52,47) |
| `ctest -LE slow -j 4` результат | 34/34 | **34/34 PASS** (все 3 тёплых + холодный) |
| `ctest -L slow -j 2` (double-run, cache-free) | race_ring ~109 с, bando ~70 с | **2/2 PASS, 59,84 с** (race_ring_slow 56,53; bando 59,84) |
| `render_golden_test` / `mt_gl_smoke_test` | PASS | PASS (569/0; 97–98/0) |
| `check_deps` / `check_flags` / `check_symbols` | PASS | PASS (14 модулей; 25 файлов gcc; 7 библиотек/47 876 инструкций) |

Бюджет `≤ 90 с` (и цель ≤60–90 с) выполнен в обоих режимах; тёплый прогон укладывается и в
60 с. `mtool_mtlvl`/`render_golden_test` остаются заметными single-thread CPU-тестами, но
после ускорения `mtbake` и кэша не формируют хвост > бюджета. Изменённые файлы:
`tools/mtbake/mtb_bake.c`, `tests/tooling/mtgen_cache.py` (новый), `tests/tooling/test_level_race_ring.py`,
`tests/tooling/test_level_fast.py`, `docs/handoff/ci_testing.md`, `docs/DEV_SETUP.md`.

## 9. T-050: ctest стресс-сцены `render_stress_scene_test`

**Дата:** 2026-12-17. **Задача:** T-050 (AUDIT-007a A-004, MINOR). **Зона:** `tests/fixtures/`,
`tests/tooling/`, `CMakeLists.txt` (регистрация теста/COST). Новых зависимостей и меток
`slow`/`level` нет.

- `CMakeLists.txt` (внутри `if(TARGET mt_gl_smoke)` и `if(TARGET mt_ref_render)`, host-only):
  `add_test(NAME render_stress_scene_test ...)` → `tests/tooling/test_stress_scene.py`
  (`--gl-tool mt_gl_smoke`, `--ref-tool mt_ref_render`, фикстура/генератор golden в
  `tests/fixtures/stress/`, `tools/mtlvl_build.py`, `tools/mt_ssim.py`,
  `--workdir ${CMAKE_CURRENT_BINARY_DIR}/render_stress_scene_test_work`);
  `SKIP_RETURN_CODE 77`, `COST 6`. В WASM-сборке не регистрируется (нет `mt_ref_render`).
- Тест: 145 проверок в обычном прогоне (+1 strict-проверка рендерера при `--require-renderer`/`MT_GL_REQUIRE_RENDERER`), ~2,8–3,1 с локально (ctest, Python 3.15); полный прогон включает
  генерацию фикстуры (повтор для сверки байт-в-байт, ~0,3 с), `mtlvl_build.py info --json`,
  2× `mt_ref_render` (640×360, ~0,3 с), 4× `mt_gl_smoke --bench 1` (640×360 ×2, 1280×720 ×2) и
  `--bench 60` 1280×720 (на аппаратном GL ~0,2–0,3 с; на software рендерере N=3), `mt_ssim.py`.
- Без GL 2.1 (CI `linux-x64`, `linux-arm64`, `wasm-node` не регистрирует, `windows-msvc` —
  как у `mt_gl_smoke_test`/`render_golden_test`): после быстрых CPU-проверок возвращает 77
  (SKIP). Strict-режим `--require-renderer`/`MT_GL_REQUIRE_RENDERER` поддерживается (как в
  `test_mt_gl_smoke.py`); job `llvmpipe-smoke` запускает только `mt_gl_smoke_test` и
  `render_golden_test` по regex — новый тест в него не входит.
- Локально (`C:\Temp\fpv-build-t050`, cleanroom GCC 16.2.0): default
  `ctest -LE slow -j 4` — **35/35 PASS, 50,4 с** (было 34 теста T-049; `render_golden_test`
  50,34 с, `mt_gl_smoke_test` 13,63 с, `render_stress_scene_test` 3,09 с); `check_deps` OK
  (14), `check_flags` OK (25, gcc), `check_symbols` OK (7 библиотек / 47 876 инструкций).
  `render_stress_scene_test` добавляет ~3 с к default-набору и укладывается в бюджет
  ≤60–90 с; slow-набор (`level_race_ring_test_slow`, `level_bando_test`) не менялся. Подробно
  о сцене/бюджетах — `docs/perf/render_retro.md` §19, `docs/handoff/render_retro.md`.

## 10. T-079: гейт гигиены кодировки encoding_hygiene_test

**Дата:** 2026-12-18. **Задача:** T-079 (внеплановый техдолг). **Зона:** текстовые файлы
репозитория (кроме `research/`, `third_party/`, `.git/`, `build/`, `output/`,
`.multitool/`, `.gigatool/`), `CMakeLists.txt`, `scripts/check_mojibake.py`,
`tests/tooling/`, `docs/handoff/ci_testing.md`.

- **Исправлено:** mojibake (UTF-8, прочитанный как Windows-1251) в 6 файлах — только символы
  комментариев/докстрингов, код и данные не менялись: `tools/gen_osd_font.py` (32 строки),
  `src/fc_sitl/fonts/fc_osd_font_data.c` (4), `src/fc_sitl/fonts/fc_osd_font_data.h` (4),
  `shaders/src/alpha_test.glsl` (2), `shaders/src/world_lightmap.glsl` (1),
  `src/render/rr_cpu_api.c` (1). `tools/gen_osd_font.py --out <tmp>` воспроизводит
  `fc_osd_font_data.{c,h}` байт-в-байт; байты шрифта не изменены.
- **Гейт:** `scripts/check_mojibake.py` (stdlib) сканирует отслеживаемые файлы
  (`git ls-files -z`, фолбэк — обход дерева с теми же исключениями). Пропускает бинарные
  расширения и файлы с NUL; текстовый файл с невалидным UTF-8 — ошибка. Детектирует:
  CP1251-as-UTF8 (пары Р/С + символы cp1251 0x80..0xBF, трёхсимвольные последовательности
  пунктуации, round-trip cp1251 -> UTF-8), Latin1/CP1252-as-UTF8 (Ð/Ñ/Ã + продолжение,
  пунктуационные последовательности, round-trip latin1/cp1252 -> UTF-8), U+FEFF не в начале
  файла и U+FFFD. Паттерн засчитывается только при полном покрытии не-ASCII-сегмента, поэтому
  обычная кириллица и типографика («—», ««»», «°», «№», «ё», «µ», «±», «€», буквы «Р»/«С» в
  кавычках) не дают ложных срабатываний. Узкое исключение: цитата-образец в строке T-079
  `docs/STATUS.md` (файл ведёт оркестратор). Вывод — `файл:строка: mojibake [тип] фрагмент`;
  код возврата 1 при находках, `--json-out` для отчёта.
- **Тест:** `tests/tooling/test_encoding_hygiene.py` — самотест детектора (16 проверок:
  образец T-079, CP1251/Latin1 mojibake, BOM в середине, U+FFFD, невалидный UTF-8; чистая
  русская/английская речь и типографика) + полный скан репозитория. Зарегистрирован в
  `CMakeLists.txt` как `encoding_hygiene_test` в default-наборе (без меток slow/level,
  работает на всех платформах, включая WASM и ARM64).
- **Совместимость теста шейдеров:** `tests/tooling/test_shader_gen.py` сравнивает
  `shaders/src/world_lightmap.glsl`/`alpha_test.glsl` с архивом `research/`; архив не
  редактируется и содержит mojibake в комментариях, поэтому обе стороны нормализуются
  (cp1251 -> UTF-8) перед сравнением. Логика проверок не менялась.
- **Проверки:** `python scripts/check_mojibake.py` → OK (532 текстовых файла, 82 бинарных
  пропущено); `ctest -LE slow -j 4` → 45/45 PASS; `check_deps.py`/`check_flags.py`/
  `check_symbols.py` → OK.

## 11. T-138: детекторы артефактов генерации LLM в check_mojibake

**Дата:** 2026-12-20. **Задача:** T-138 (запрос PO). **Зона:** `scripts/check_mojibake.py`,
`tests/tooling/test_encoding_hygiene.py`, `docs/handoff/ci_testing.md`.

### 11.1 Категории находок

Гейт `scripts/check_mojibake.py` сохранён и расширен: прежние виды (`cp1251-as-utf8`,
`latin1-as-utf8`, `cp1252-as-utf8`, `utf8-bom-midfile`, `replacement-char`, невалидный
UTF-8) работают без регресса. Добавлены четыре детерминированных вида:

| Вид | Что ловит |
|---|---|
| `llm-cjk` | CJK-иероглифы, хирагана, катакана, хангыль, бопомофо и полноширинные формы: диапазоны U+1100..U+11FF, U+3000..U+303F, U+3040..U+30FF, U+3100..U+318F, U+3400..U+4DBF, U+4E00..U+9FFF, U+A960..U+A97F, U+AC00..U+D7FF, U+F900..U+FAFF, U+FF00..U+FFEF; серия подряд идёт одной находкой |
| `llm-mixed-script` | слово из букв, в котором одновременно есть кириллица и латиница; греческие технические обозначения (`Δ`, `Σ`, `μ`, `φ`) не считаются смешением, потому что греческий алфавит — не кириллица и не латиница |
| `llm-homoglyph` | латинский гомоглиф (`a`, `o`, `c`, `y`, `x`, `e`, `p`, `i`, `m`, `t`, `k`, `n`, `b`, `h`, `s` в обоих регистрах) внутри иначе кириллического слова (кириллицы не меньше, чем латиницы) |
| `llm-zero-width` | невидимые формат-символы U+200B, U+200C, U+200D, U+2060, U+00AD, U+200E, U+200F |

Типографика «—», ««»», «°», «№», «ё», «µ», «±», «€», обычная кириллица/латиница,
пути и дефисные термины вида `API-ключ` / `JSON-файл` / `Wi-Fi`, а также греческие
обозначения `Δpos`, `μS`, `ΣT`, `Δmouse`, `cosφ`, `Σthrust` не дают срабатываний.

### 11.2 Запуск

```powershell
# полный скан репозитория (коды возврата 0 — чисто, 1 — находки, 2 — ошибка входа)
python scripts/check_mojibake.py
# отчёт JSON: схема version 2, поля checked/skipped_binary/ok/errors/counts_by_kind
python scripts/check_mojibake.py --json-out build/hygiene.json
# самотест + полный скан (он же ctest encoding_hygiene_test)
python tests/tooling/test_encoding_hygiene.py --script scripts/check_mojibake.py --root .
ctest --test-dir <build> -R '^encoding_hygiene_test$'
```

`--json-out` сохраняет прежние поля и добавляет `counts_by_kind` (словарь вид → число
находок); `version` поднят с 1 до 2. Вывод ошибок: `файл:строка: mojibake|llm-artifact [вид]
фрагмент`; `mojibake` — для старых видов, `llm-artifact` — для новых.

### 11.3 Исключения и узкие KNOWN_ALLOWED

- Каталоги и расширения: без изменений — `research/`, `third_party/`, `.git/`, `build/`,
  `output/`, `.multitool/`, `.gigatool/`, бинарные расширения и файлы с NUL-байтом.
- `KNOWN_ALLOWED` в `scripts/check_mojibake.py`: словарь «относительный путь → точные
  подстроки». Подстроки маскируются только в указанном файле и только в точном виде;
  широких исключений по каталогам или «все mixed-script в docs» нет. Все подстроки
  записаны через `\uXXXX`-экранирование, чтобы сам скрипт не нарушал гейт.
- Уже существующие артефакты в файлах других зон (гейт их не правит) — точные записи в
  `KNOWN_ALLOWED`, вынесены владельцам на отдельную уборку:
  - `docs/STATUS.md:1005` — одно смешанное слово;
  - `docs/ORCHESTRATOR_LOG.md:1514` — пять смешанных слов в записи L-163 (baseline-цитата);
  - `docs/audit/AUDIT-007b-stage3-final.md:27` — одно смешанное слово;
  - `docs/current_research/02_level_race_ring/report.md:103` — одно смешанное слово;
  - `docs/current_research/08_flight_control_parity/report.md:249` — одно смешанное слово;
  - `docs/current_research/09_9600gt_perf/frames_visibility/FRAMES.md:51` — одно смешанное слово;
  - `docs/handoff/render_retro.md:3167,3169` — два смешанных слова;
  - `src/core/body/cb_integrator.c:232` — одно смешанное слово в комментарии;
  - `tests/unit/test_core_powertrain.c:653` — одно смешанное слово в комментарии.
- CJK-символов и невидимых формат-символов в отслеживаемом дереве на момент T-138 нет.

### 11.4 Стоимость прогона и тесты

- Полный скан 668 отслеживаемых файлов (Windows, Python 3.12): 1,7–1,9 с (скрипт),
  весь `encoding_hygiene_test` 2,4–3,5 с; микробенчмарк 10 000 синтетических строк —
  0,7–0,9 с при пороге 2 с (порог с запасом, без привязки к железу).
- `tests/tooling/test_encoding_hygiene.py` (71 проверка): синтетические позитивы/негативы
  для всех видов (образцы собираются через `\uXXXX`/`chr()`, без литеральных артефактов в
  исходнике), негативы на типографику и греческие обозначения, проверка `KNOWN_ALLOWED`,
  невалидный UTF-8/бинарник, AST-проверка «только stdlib и без сети/LLM; subprocess —
  только `git ls-files`», микробенчмарк, схема JSON `version 2` + `counts_by_kind`, полный
  скан репозитория (`checked > 100`). Новых зависимостей, ИИ и сетевых вызовов нет.
- Регистрация в `CMakeLists.txt` не менялась: тот же `encoding_hygiene_test` в
  default-наборе (без меток `slow`/`level`), без новых CMake-целей.

### 11.5 Порядок добавления нового исключения

1. Убедиться, что находка — не новый баг, а задокументированный существующий артефакт
   в чужой зоне (свой файл лучше просто исправить).
2. Добавить в `KNOWN_ALLOWED` запись только для точного относительного пути и только
   точную подстроку-фрагмент (через `\uXXXX`-экранирование) с комментарием-причиной
   (почему исключение и кто владелец файла).
3. Не добавлять исключения по каталогам, маскам или целым видам находок.
4. Добавить `file:line` в список на уборку (этот раздел / отчёт задачи) и передать
   владельцу зоны; после исправления владельцем — удалить запись из `KNOWN_ALLOWED`.
5. Прогнать `python scripts/check_mojibake.py` (OK) и
   `python tests/tooling/test_encoding_hygiene.py --script scripts/check_mojibake.py --root .`
   (ALL TESTS PASSED) перед коммитом.
- **Проверки:** python scripts/check_mojibake.py → OK (532 текстовых файла, 82 бинарных
  пропущено); ctest -LE slow -j 4 → 45/45 PASS; check_deps.py/check_flags.py/
  check_symbols.py → OK.

## 12. T-111: опциональный кэш submodule Betaflight 4.5.1 в `betaflight.yml`

**Дата:** 2026-12-21. **Задача:** T-111 (P3 из `docs/current_research/07_build_speedup/report.md`
§3.2/§10.1). **Зона:** `.github/workflows/betaflight.yml`, `docs/handoff/ci_testing.md`.

### 11.1 Устройство

- В оба job'а (`betaflight-desktop` Linux, `betaflight-windows` Windows) добавлены
  `actions/cache/restore` и `actions/cache/save` (commit SHA
  `0057852bfaa89a56745cba8c7296529d2fc39830`, v4.3.0) перед шагом инициализации submodule.
- Кэшируется содержимое `third_party/betaflight` (публичные исходники Betaflight 4.5.1) и
  минимальный gitdir: только `.git/modules/third_party/betaflight/HEAD` и
  `.git/modules/third_party/betaflight/config` (без `.git/objects`/`refs`; версия раскладки v2;
  в v1 `7fd145d` кэшировался gitdir целиком с исключением `objects`, ключ был `-v1`).
- Ключ: `${{ runner.os }}-betaflight-4.5.1-77d01ba3b76a22909d5f09cb0628820141f95eaa-v2` — ОС,
  версия Betaflight, pinned SHA, версия раскладки; без `restore-keys` и изменчивых ref.
- Шаг Init: если `third_party/betaflight/.git` есть — создаются пустые
  `.git/modules/third_party/betaflight/{objects,refs}`, читается `rev-parse HEAD`; при совпадении
  с `expected = 77d01ba3…` срабатывает попадание кэша; иначе (промах/повреждение) — прежний
  `git submodule update --init --depth 1` с `--init`-fallback. **Финальная жёсткая проверка SHA
  выполняется всегда** (`::error::… SHA mismatch` + `exit 1` при несовпадении).
- `Save` выполняется только при `steps.bf-cache.outputs.cache-hit != 'true'` и не для fork PR
  (`github.event_name != 'pull_request' || head.repo.full_name == github.repository`); секреты не
  используются (`permissions: contents: read`).

### 11.2 Фактические прогоны и замеры (GitHub Actions, 2026-12-21)

Базовое значение до T-111 (research 07 §4.2, run 50527928371/50527928385): шаг инициализации
submodule — 5 с (Linux), 7 с (Windows).

| Коммит | Прогон | Событие | Поведение кэша | Job | Restore | Init | Save | Итог job |
|---|---|---|---|---|---|---|---:|---|
| `7fd145d` (v1) | 50702540370 | workflow_dispatch | cold miss | Linux | ~1 с | 4,69 с | ~1,1 с | success |
| `7fd145d` (v1) | 50702540370 | workflow_dispatch | cold miss | Windows | ~1 с | 8,65 с | ~3,3 с | success |
| `7fd145d` (v1) | 50702616469 | workflow_dispatch | warm hit | Linux | 3 с | 0,01 с | skipped | success |
| `7fd145d` (v1) | 50702616469 | workflow_dispatch | warm hit | Windows | 2 с | 0,27 с | skipped | success |
| `7fd145d` (v1) | 50701626957 | pull_request | cold miss | Linux | <1 с | 4,82 с | ~1,6 с | failure (тесты, см. 11.3) |
| `7fd145d` (v1) | 50701626957 | pull_request | cold miss | Windows | 1 с | 6,68 с | ~2,7 с | success |
| `f46b8c5` (v2) | 50702951707 | pull_request | cold miss | Linux | <1 с | 5,80 с | ~1,0 с | success |
| `f46b8c5` (v2) | 50702951707 | pull_request | cold miss | Windows | 1 с | 7,10 с | ~2,6 с | success |
| `f46b8c5` (v2) | 50703218242 | workflow_dispatch | cold miss | Linux | <1 с | 5,16 с | ~1,8 с | success |
| `f46b8c5` (v2) | 50703218242 | workflow_dispatch | cold miss | Windows | <1 с | 6,59 с | ~2,0 с | success |
| `f46b8c5` (v2) | 50703265078 | workflow_dispatch | warm hit | Linux | 1 с | 0,014 с | skipped | success |
| `f46b8c5` (v2) | 50703265078 | workflow_dispatch | warm hit | Windows | 3 с | 0,305 с | skipped | success |

Как считалось: по шагам job'ов (`gh run view <id> --json jobs`) и строкам логов
(`betaflight submodule …`, `Cache saved/restored …`). В warm hit Init не запускает `git submodule
update` и логирует `betaflight submodule restored from cache at pinned commit
(77d01ba3b76a22909d5f09cb0628820141f95eaa)`; в cold miss — `cache miss/invalid (got 'none'); using
git submodule update` и тот же SHA после клона. Во всех перечисленных прогонах в логах
`betaflight submodule SHA: 77d01ba3b76a22909d5f09cb0628820141f95eaa` (SHA-контроль подтверждён).

Вывод по замерам:
- warm hit убирает клонирование submodule целиком: Init 0,01–0,3 с вместо 5–8 с, но Restore занимает
  1–3 с; чистый выигрыш по шагам кэша ≈ 2–4 с на job (небольшой на фоне тестов и прочих шагов —
  соответствует ожиданию research 07: приоритет 3);
- cold miss добавляет шаг Save (~1–3 с) — разовая цена на область видимости кэша;
- v2 (минимальный gitdir без objects) работает: warm hit подтверждён, SHA-контроль проходит,
  fallback на `git submodule update` в прогонах не потребовался (промах — только на пустом кэше);
- **область видимости кэша GitHub Actions:** кэш, сохранённый в PR-прогоне (`pull_request`),
  не виден запускам `workflow_dispatch` на ветке (после сохранения в 50702951707 прогон
  50703218242 на той же ветке получил cold miss); в пределах одного ref кэш переиспользуется
  (50703265078 — warm hit после 50703218242). Для main это означает: первый push-прогон после
  слияния сохранит кэш, последующие push/PR этого репозитория будут попадать (с учётом политики
  fork PR).

### 11.3 Проверки PR #132

- PR-прогон `betaflight-desktop` 50702951707 (`f46b8c5`): **success**, оба job'а
  (`betaflight-desktop` Linux 56 с, `betaflight-windows` Windows 119 с).
- PR-прогон `ci` 50702951708 (`f46b8c5`): **success**; `linux-x64`, `linux-arm64` (QEMU, 7 м 14 с),
  `wasm-node`, `windows-msvc`, `windows-clangcl-cleanroom`, `llvmpipe-smoke` — success,
  `linux-x64 slow` — skipped (не запускается на PR по регламенту).
- Промежуточный PR-прогон 50701626957 (`7fd145d`, v1): `betaflight-windows` success,
  `betaflight-desktop` Linux — **failure** не из-за кэша: `ground_support_test`, `FAIL: perf:
  cp_step contact <= 25 us/tick` (25,382 мкс/тик при пороге 25; wall-perf флейк на runner'е,
  зона T-125, не затрагивалась). Повторный PR-прогон на `f46b8c5` (50702951707) — зелёный.
- Локальные проверки: `python -c "import yaml; yaml.safe_load(open('.github/workflows/betaflight.yml'))"`
  → PASS; `bash -n` init-скрипта → PASS; `git diff --check` → PASS.
## 13. T-109: пилот внешнего кэша компиляции (sccache)

**Дата:** 2026-12-21. **Задача:** T-109 (Queue 2 ускорения сборки). **Зона:** `CMakeLists.txt`,
`CMakePresets.json`, `.github/workflows/{ci,betaflight}.yml`, `docs/DEV_SETUP.md`,
`docs/handoff/ci_testing.md`; ADR-041 — зона оркестратора.

### 12.1. Выбор инструмента (факты)

- Замеры локально (Windows, Ryzen 5 3600, `-j6`, cleanroom `MT_ENABLE_SDL=OFF`, 113
  компиляций C): **sccache v0.22.0** — GCC: тёплый build 6,4–7,2 с против 13,9–15,1 с без
  кэша, 107/113 попаданий (94,7 %), 6 промахов, 0 ошибок; clang-cl 20.1.8: тёплый
  5,6–7,2 с против 16,2 с (configure+build), через пресет
  `windows-clangcl-cleanroom-cache` configure+build 10,2 с (107/113 попаданий, 0 ошибок).
- **ccache 4.14.4** — GCC работает (107/113 попаданий, 6,4 с), но clang-cl 20.1.8 даёт
  **113/113 uncacheable**: ccache считает `/clang:-ffp-contract=off` и остальные
  strict-FP `/clang:`-флаги `unsupported_compiler_option` и компилирует мимо кэша
  (тёплый build 12,1 с). Обход через `ignore_options` исключил бы флаги из ключа (риск
  ложных хитов) — отклонён.
- Ключи: sccache хеширует компилятор/версию, флаги и препроцессированный вход; проверено:
  новый `-D...` → miss, повтор → hit, исходные флаги → hit; смена компилятора (GCC →
  clang-cl в том же `SCCACHE_DIR`) → miss, повтор → hit. `SCCACHE_BASEDIRS` снимает
  различия абсолютных путей (worktree/каталоги).
- `CMAKE_C_COMPILER_LAUNCHER` не попадает в `compile_commands.json`; при
  `MT_COMPILER_CACHE=OFF` launcher отсутствует и в `build.ninja`; `check_flags` на
  кэшированной сборке — OK (30 gcc). Пресет `windows-clangcl-cleanroom-cache`
  (наследует `windows-clangcl-cleanroom`).

### 12.2. Интеграция в CMake и CI

- CMake: `MT_COMPILER_CACHE` (OFF по умолчанию), `MT_COMPILER_CACHE_TOOL=auto|sccache|ccache`,
  `MT_COMPILER_CACHE_PROGRAM`; при ON и отсутствии инструмента — warning и сборка без
  кэша (проверено). ON/OFF обратимы в одном каталоге (launcher исчезает из `build.ninja`).
- CI (`ci.yml`: `linux-x64`, `windows-clangcl-cleanroom`; `betaflight.yml`:
  `betaflight-desktop`, `betaflight-windows`): `mozilla-actions/sccache-action@fc920bf0ec8de6ee65d409111f7ec508035751ba`
  (v0.0.11), `version: v0.22.0`, GHA cache backend (`SCCACHE_GHA_ENABLED=true`),
  `SCCACHE_BASEDIRS=${github.workspace}`, configure с `-DMT_COMPILER_CACHE=ON`,
  информативный шаг `sccache --show-stats` после Build, env `SCCACHE_GHA_VERSION` на job
  (ОС/архитектура/компилятор 20.1.8/флаги strict-FP).
- **Политика fork PR:** `SCCACHE_GHA_RW_MODE` = `READ_ONLY` на `pull_request` и
  `READ_WRITE` на `push main`/`schedule`/`workflow_dispatch`; на PR из форков
  `SCCACHE_GHA_ENABLED=false` и `SCCACHE_GHA_VERSION` пуст (sccache включает GHA-бэкенд
  по непустому `SCCACHE_GHA_VERSION` даже при `ENABLED=false`, поэтому версия тоже
  условная; GHA-кэш отключён, sccache работает с локальным диском: у форков нет
  токенов/записи; проверено локально: при GHA без токенов sccache падает на старте,
  без GHA — компилирует нормально). Секреты не используются.
- **Наблюдения CI (main, 2026-12-21, run `50705395064`/`50705395066`):** `betaflight-windows`
  — 148 hits / 100 misses / 0 ошибок (тёплый кэш работает); при одновременном всплеске
  прогонов GitHub Actions cache ответил `429 Too Many Requests`, sccache деградировал без
  падения сборки (ошибки read/write в статистике, effective mode мог показываться
  `ReadOnly`); это внешний rate limit, не ошибка конфигурации.
- **Откат:** убрать шаг action/env и `-DMT_COMPILER_CACHE=ON` (локально
  `-DMT_COMPILER_CACHE=OFF`); сброс GHA-кэша — увеличить суффикс `SCCACHE_GHA_VERSION`.
  Сборка без инструмента/опции работает как раньше.
- **Проверки T-109:** GCC cleanroom headless: без кэша configure 1,25 с / build 15,10 с,
  с sccache configure 1,26 с / build 7,17 с (107/113 hits); `ctest -LE slow -j4` 58/58
  PASS (1 SKIP `mt_app_gl_smoke` без GL); `check_deps` OK (14), `check_flags` OK (30 gcc),
  `check_mojibake` OK (673); YAML workflow валиден; `git diff --check` чисто. Полный
  GL/golden/SSIM локально не гонялся (нет GL-контекста; покрытие — CI `llvmpipe-smoke`);
  детерминизм не затронут: кэш не меняет флаги и код.
- **Ограничения:** clang-cl 20.1.8 проверен локально на cleanroom (не betaflight —
  submodule не инициализирован в worktree); MSVC cl не включался в пилот (не замерялся);
  реальный эффект и hit/miss в CI подтвердит один прогон на main (шаг Build 13–20 с,
  доминируют тесты).

## 14. T-110: обрезка SDL3 (ускорение сборки, Queue 2)

**Дата:** 2026-12-21. **Задача:** T-110. **Зона:** `CMakeLists.txt`, `docs/DEV_SETUP.md`,
`docs/handoff/ci_testing.md`. Цель — отключить неиспользуемые проектом подсистемы SDL3 без
изменения поведения/ABI и проверить выигрыш замерами.

**Что изменено.** В блоке подключения `third_party/SDL` (`CMakeLists.txt`, ветка
`MT_ENABLE_SDL` + submodule) выставлены `SDL_AUDIO`, `SDL_GPU`, `SDL_RENDER`, `SDL_CAMERA`,
`SDL_HAPTIC`, `SDL_DIALOG`, `SDL_POWER`, `SDL_SENSOR`, `SDL_TRAY` = `OFF`. Проверка по коду
(`src/`, `tools/`, `tests/`): используются только `SDL_INIT_VIDEO` (окно/GL/дисплеи/курсоры),
`SDL_INIT_JOYSTICK` + `SDL_Joystick*`, `SDL_INIT_EVENTS` + `SDL_PollEvent`, `SDL_hid_*`
(встроенный HIDAPI), потоки/мьютексы/атомики (`SDL_CreateThread`, `SDL_Mutex`, `SDL_AtomicInt`),
таймер (`SDL_GetTicks*`, `SDL_Delay`); вызовов Audio/GPU/Render/Camera/Haptic/Dialog/Power/Sensor/
Tray нет. `SDL_HIDAPI=ON`, `SDL_HIDAPI_LIBUSB=OFF`, `SDL_VIDEO/JOYSTICK/EVENTS` сохранены.
Важно: для будущего `platform_audio`/`audio_synth` (post-MVP) `SDL_AUDIO` нужно вернуть в `ON`.

**Замеры (свежие build-каталоги вне репо, Release/Ninja, `MT_FC_BACKEND=cleanroom`,
`--parallel 8`, SDL3 submodule 4efb4a0):**

| Тулчейн | Метрика | До (base) | После (trim) | Δ |
|---|---|---:|---:|---:|
| GCC 16.2.0 | configure | 69,90 с | 65,56 с | −4,34 с (−6 %) |
| GCC 16.2.0 | build wall (прогон 1 / 2 после `clean`) | 36,15 / 33,86 с | 35,31 / 28,76 с | −0,84 / −5,10 с |
| GCC 16.2.0 | задачи ninja | 439 | 430 | −9 |
| GCC 16.2.0 | CPU-сумма `.ninja_log` (прогон 1 / 2) | 274,6 / 257,3 с | 264,5 / 216,5 с | −10,1 / −40,8 с |
| GCC 16.2.0 | SDL3 CPU-сумма (прогон 1 / 2) | 191,8 / 180,3 с | 170,8 / 139,6 с | −21,0 / −40,7 с |
| clang-cl 23.1.3 | configure | 16,69 с | 15,88 с | −0,81 с (−5 %) |
| clang-cl 23.1.3 | build wall (прогон 1 / 2) | 18,18 / 15,76 с | 13,75 / 13,73 с | −4,43 / −2,03 с |
| clang-cl 23.1.3 | CPU-сумма (прогон 1 / 2) | 133,3 / 115,8 с | 99,0 / 100,1 с | −34,3 / −15,7 с |
| clang-cl 23.1.3 | SDL3 CPU-сумма (прогон 1 / 2) | 84,5 / 72,4 с | 57,3 / 57,2 с | −27,2 / −15,2 с |
| clang-cl 23.1.3 | `mt_app.exe` | 3 930 624 Б | 3 047 424 Б | −883 200 Б |
| GCC 16.2.0 | `mt_app.exe` | 6 500 774 Б | 5 293 510 Б | −1 207 264 Б |

Прогоны 1/2 — две последовательные чистые сборки каждого каталога; разброс между прогонами
объясняется фоновой нагрузкой машины (параллельно работают другие задачи), устойчивее всего
дельта SDL3 CPU-суммы (−15…−41 с, −11…−32 %). Выигрыш умеренный (масштаб ~5–25 % сборки в
зависимости от тулчейна и загрузки), поэтому обрезка оставлена как безопасное улучшение;
предсобранный SDL не внедрялся (потребовал бы хранения/поставки бинарников и не дал бы
принципиально большего эффекта при уже подтверждённой обрезке).

**Проверки (trim):**
- GCC 16.2.0: `ctest --test-dir build-T110-meas-trim --output-on-failure -LE slow -j 4` →
  **59/59 PASS** (70,9 с), включая `platform_hid_smoke` (58 checks, реально перечислено 16 HID-
  устройств), `mt_app_gl_smoke` (Passed), `mt_app_e2e` (Passed), `render_golden_test`,
  `mt_gl_smoke_test`, `render_stress_scene_test`, `det_*` (`det_hover/det_step/det_terminal/
  det_crash/det_hover_fc`, `determinism_free_fall`).
- clang-cl 23.1.3: тот же ctest → **59/59 PASS** (70,9 с), те же ключевые smoke/golden/det тесты.
- `check_deps.py` → OK (14 модулей); `check_flags.py` → OK (30 файлов: gcc и clang-cl);
  `check_symbols.py --platform windows` → OK (9 библиотек, 65 078 инструкций gcc / 73 977 clang-cl);
  `check_mojibake.py` → OK (673 файла, 140 бинарных пропущено); `git diff --check` → чисто.
- Примечание: локально установлен clang-cl 23.1.3 (C:\Program Files\LLVM\bin); закреплённый
  в проекте 20.1.8 в этой среде отсутствовал, поэтому clang-проверка выполнена на 23.1.3
  (T-105 pragma делает сборку `rr_core.c` безопасной); GCC 16.2.0 — основной тулчейн замеров.

## 15. T-112: job `linux-x64-sdl` — SDL3 desktop (nightly/manual)

**Дата:** 2026-12-21. **Задача:** T-112 (покрытие CI, Queue 2, P3). **Зона:** `.github/workflows/ci.yml`
(новый job-блок), `docs/handoff/ci_testing.md`, `docs/DEV_SETUP.md`.

- **Назначение:** покрытие реального desktop-бэкенда, которого нет в быстрых job'ах:
  `MT_ENABLE_SDL=ON`, SDL3 3.4.22 (`third_party/SDL`, pinned commit
  `4efb4a0d95e8187a77f2574d197e6843e483c5bf`), `platform_hid` desktop (SDL3 HIDAPI) и
  `mt_window_sdl`, окно/GL и e2e. Существующие job'ы (`linux-x64`, `linux-arm64`,
  `wasm-node`, `windows-msvc`, `windows-clangcl-cleanroom`, `linux-x64-slow`,
  `llvmpipe-smoke`) и их триггеры не изменены: SDL-субмодуль они не инициализируют
  (`platform_hid` остаётся виртуальным). Стоимость SDL3 ~61–166 с CPU
  (`docs/current_research/07_build_speedup/report.md` §3.2), поэтому job не в PR-пайплайне.
- **Триггер:** только `schedule` (ночной `0 3 * * *`) и `workflow_dispatch`;
  `if: github.event_name == 'schedule' || github.event_name == 'workflow_dispatch'` —
  на `pull_request`/`push` job пропускается (skipped). В обязательные PR-проверки не входит
  (перевод — отдельное решение PO). `timeout-minutes: 45`; actions закреплены на commit SHA
  как в остальных job'ах.
- **Окружение:** `ubuntu-latest`, GCC, Python 3.12; apt: `ninja-build cmake gcc binutils
  pkg-config`, X11 dev (`libx11-dev libxext-dev libxcursor-dev libxi-dev libxfixes-dev
  libxrandr-dev libxrender-dev libxss-dev libxtst-dev`), `libudev-dev`, OpenGL/GLX dev
  (`libgl-dev libglx-dev libopengl-dev`), Mesa llvmpipe/EGL/GLX/Xvfb (`libegl1 libegl-mesa0
  libgl1 libgl1-mesa-dri libglx-mesa0 mesa-utils xvfb`). Без `libgl-dev/libglx-dev/libopengl-dev`
  SDL3 собирается с `SDL_OPENGL OFF`/`SDL_VIDEO_OPENGL_GLX` не определён, и
  `SDL_CreateWindow` с OpenGL падает (`SDL not configured with OpenGL/GLX support`).
- **Шаги:** init `third_party/SDL` с проверкой SHA; configure `-DMT_ENABLE_SDL=ON
  -DMT_FC_BACKEND=cleanroom`; verify: `MT_ENABLE_SDL=ON`, `SDL_HIDAPI=ON`, `SDL_STATIC=ON`,
  `platform_hid_backend_desktop.c` в `compile_commands.json`, в `SDL_build_config.h` определены
  `SDL_VIDEO_DRIVER_X11`, `SDL_VIDEO_OPENGL`, `SDL_VIDEO_OPENGL_GLX`; полная сборка; ctest
  целевого набора из 8 тестов под `xvfb-run -a -s "-screen 0 1280x720x24"` с
  `LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe MT_GL_REQUIRE_RENDERER=llvmpipe
  MT_APP_REQUIRE_GL=1`, `--no-tests=error`, затем grep-проверка, что каждый из 8 тестов
  `Passed` (не SKIP) и `100% tests passed ... out of 8`; артефакт `sdl-desktop-logs`
  (`sdl_desktop_ctest.log`, retention 14 дней, выгружается и при падении).
- **Целевой набор (8):** `platform_hid_smoke`, `platform_hid_bench`, `mt_app_smoke`,
  `mt_app_gl_smoke`, `mt_app_e2e`, `mt_gl_smoke_test`, `render_golden_test`,
  `render_stress_scene_test`.
- **Факт (workflow_dispatch):** run `50702552144`, job `156454552277` — **success**, 2м20с
  (00:42:03–00:44:23 UTC): deps 35 с, configure 32 с, verify <1 с, build 38 с, test 26 с.
  ctest 8/8 PASS за 24,59 с: `render_golden_test` 12,74 с, `mt_app_e2e` 5,29 с,
  `mt_app_gl_smoke` 2,06 с, `mt_app_smoke` 2,30 с, `mt_gl_smoke_test` 0,65 с,
  `render_stress_scene_test` 1,36 с, `platform_hid_smoke` <0,01 с, `platform_hid_bench` 0,14 с.
- **Локальная проверка (Windows, GCC 16.2.0, SDL submodule инициализирован, отдельный
  build-каталог вне репо):** configure `-DMT_ENABLE_SDL=ON -DMT_FC_BACKEND=cleanroom` → build
  433 задач → `ctest -LE slow -j 4` — **59/59 PASS** (включая все 8 SDL-тестов на аппаратном GL:
  `platform_hid_smoke`, `platform_hid_bench`, `mt_app_smoke`, `mt_app_gl_smoke`, `mt_app_e2e`,
  `mt_gl_smoke_test`, `render_golden_test`, `render_stress_scene_test`).
- **Отклонения:**
  - `mt_test_frames_test` в job не входит: известное ограничение T-072 — capture-after-post
    только Windows/реальный GL; в Linux headless EGL pbuffer 1×1 даёт чёрный кадр (32 FAIL),
    к SDL отношения не имеет. Тест остаётся в Windows-покрытии/локально; в `linux-x64` он SKIP.
  - Первый прогон `50701545239` (job `156451351115`) — red: не были установлены
    OpenGL/GLX dev-пакеты (`SDL_OPENGL OFF`) и полный default-набор включал
    `mt_test_frames_test`; исправлено в `a923e82` (пакеты `libgl-dev libglx-dev libopengl-dev`,
    целевой набор `-R`).
  - В run `50701545239` job `linux-x64` дал flaky `ground_support_test` (perf-бюджет
    `cp_step contact <= 25 us/tick`: 25,083 мкс/тик под параллельной нагрузкой на runner'е);
    к T-112 не относится, в run `50702552144` `linux-x64` зелёный.
