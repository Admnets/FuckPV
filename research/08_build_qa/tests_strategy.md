# tests_strategy.md — стратегия тестирования mt_fpv

**Agent 08**, 2026-12-15. Согласовано с CONSTRAINTS.md (C1–C10), `determinism_qa.md`,
`04_aerodynamics/determinism_spec.md §8`, `05_graphics_levels/report.md §8.2`,
`02_fc_sitl/report.md §8.3`.

## 1. Принципы

1. **Быстрый PR-контур ≤ 15 мин** на платформу: unit, contract, det_math, 5 коротких реплеев,
   symbols/flags, size gate. Тяжёлое (60-секундный WASM-реплей, fuzz, Playwright,
   Configurator/BB Explorer, TSan, coverage) — nightly или отдельные job'ы.
2. **Ноль внешних зависимостей в тестовом рантайме**: C17-тесты линкуются только с
   проверяемыми модулями и libc; Python-оркестрация — stdlib 3.11+.
3. **Детерминизм тестов**: никаких `time()`, `rand()`, сети, реальных часов в unit/contract;
   симуляционные тесты идут только через `tick` и фиксированные seed.
4. **Изоляция**: каждый тест-кейс, меняющий глобальное состояние (`fc_sitl` — синглтон,
   `mt_platform`, `mt_rand`), запускается в отдельном процессе (форк/`subprocess`), а не
   «сбрасывается» вручную.
5. **Один источник golden**: эталоны (`tests/det_math/hashes.json`,
   `tests/determinism/golden/*.hashes`, `tests/golden/`) обновляются только PR с явным
   diff-превью и записью причины; CI никогда не перезаписывает golden автоматически.
6. **Никаких retry для детерминизм-тестов**: падение `determinism_gate`/`det_math_gate` —
   всегда реальный баг (или смена инструмента), повторный запуск не допускается.

## 2. Уровни тестов

### 2.1 Unit (blocking, каждый PR, все платформы)

Расположение: `tests/unit/test_<module>_<topic>.c`; бинарь на модуль или группу;
CTest label `unit`. Бюджет: ≤ 30 с на платформу (native), ≤ 120 с WASM/ARM64-QEMU.

| Модуль | Что покрывается | Примеры кейсов (кол-во) | Ориентир времени |
|---|---|---|---:|
| `core_math` | `det_math` (18 хешей + ULP-таблица), RNG (xoshiro/SplitMix64), vec/quat, `mt_rinti/mt_saturate`, xxHash64 known vectors, ppc-переполнения | 13 функций × граничные/случайные векторы, 1 млн RNG-чисел | 2 с |
| `core_units` | FRD↔world, единицы, конверсии, инварианты матриц | 40 | <1 с |
| `core_body` | интегратор free-fall/vertical_drag/quat_spin (5 траекторий `trajectories.json`), аэро, контакты, VRS, gust | 60 | 2 с |
| `core_powertrain` | Thevenin-батарея, BLDC, Bluejay ESC (PWM 24/48/96k, timing, DShot decode/CRC), тепло, насыщение | 70 | 2 с |
| `core_physics` | фасад, снапшоты, `cp_state_hash`, сериализация полей, 0 аллокаций в тике | 30 | 2 с |
| `fc_sitl` (порт и шимы) | виртуальные часы (`micros/millis` из тика), scheduler quantum, виртуальный SPI/IMU (ICM42688P, BMI270), MAX7456 VRAM/шрифт, W25Q128/flashfs, CRSF, MSP framing, `.bbl` writer, `fc_reset` | 80 | 10 с |
| `rr_ref` | fixed-point растеризатор: edge-функции, 1/w-UV, DXT1/ETC1 decode, отсечение, LOD, OSD-раскладка, `rr_ref_hash` | 45 | 5 с |
| `audio_synth` | голоса/микс/огибающие, SPSC push/render, детерминизм 2 прогонов | 25 | 1 с |
| `ui_layer` | навигация стиками, состояния экранов (без GL — с `rr_stub`), форматирование OSD | 30 | 1 с |
| `mt_app` / replay | парсер CLI, `.mtreplay` v1/v2 (валидный/битый CRC/порядок тиков), hash-лог, ZOH, canon JSON `config_hash` | 35 | 2 с |
| `platform_fs` / `platform_hid` | VFS-пути, HID-профили/кривые, очередь SPSC (без железа) | 25 | 1 с |

### 2.2 Contract (blocking, каждый PR, все платформы)

CTest label `contract`. Проверяют не поведение, а **контракты** из `INTERFACES_BASELINE.md`
и `include/mt_api/*.h`:

- ABI: `sizeof`, `_Alignof`, `offsetof` всех POD-структур (`cp_state`, `fc_config`,
  `fc_sensors`, `fc_osd_frame`, `mt_input_sample`, `mt_replay_*`) — `static_assert` в
  `*_abi.c`; одинаковые значения на платформах (кроме 32-битных указателей WASM — отдельная
  ветка ожиданий).
- Заголовки: публичные заголовки компилируются отдельно как C17 с `-Wall -Wextra -Werror
  -pedantic` (без включения приватных); проверка `check_deps.py` (граф, циклы, системные
  include).
- Символьная изоляция: каждая `lib<module>.a` линкуется с тестом **отдельно** с
  `-Wl,--no-undefined` (Linux) / `/WX` (MSVC); `check_symbols.py` запрещает символы чужих
  модулей сверх разрешённых deps, libm, потоки, время, ФС.
- FP-контракт: `mt_fp_env_init()` → `mt_fp_env_ok() == 1`; после `mt_fp_env_init` вызов
  `sinf/cosf` линкуется ошибкой (тест-негатив на линковку — в CI-скрипте, не в CTest).
- Владение/потоки: тесты-«стражи» (snapshot read-only: `render_retro`/`audio_synth` не
  пишут в `cp_state` — проверяется `const`-квалификацией и ASan на копии состояния);
  `mt_alloc`-счётчик: 0 аллокаций на тик симуляции (`test_zero_alloc_tick`).
- Отсутствие глобального мутабельного состояния в core (ревью + grep по `.bss/.data`
  размерам объектов через `nm -S` — порог ≤ 256 Б на модуль, кроме явных констант).

### 2.3 Property / fuzz (nightly + seed-корпус в PR)

Инструмент: **libFuzzer** (clang 18, `-fsanitize=fuzzer,address,undefined`); таргеты в
`tests/fuzz/`, корпус в `tests/fuzz/corpus/` (коммитится, ≤ 5 МБ).

| Таргет | Вход | Инвариант/оракул | Время |
|---|---|---|---|
| `fuzz_replay` | байты `.mtreplay` v1/v2 | не падает, не читает за границами; при успехе `write(load(x)) == канонический`, хеш-лог детерминирован | 5 мин nightly, 30 с PR-сид |
| `fuzz_mtlvl` | байты `.mtlvl` | валидатор не падает; отклонённый файл → `RR_ERR_FORMAT`; roundtrip `.mtlvl→JSON→.mtlvl` сохраняет `content_hash` | 5 мин nightly |
| `fuzz_config` | JSON дрона/уровня | `cp_validate` / schema-валидатор: нет UB, ошибки с номерами строк | 3 мин nightly |
| `fuzz_det_math` | float-биты `x` | `mt_sin/cos/exp/log/atan2/pow` не дают UB/NaN-битов кроме `MT_NAN`; `mt_atan2` симметрии; точность ≤ ULP-таблицы | 5 мин nightly |
| `fuzz_osd_font` | байты `.mcm` | ровно 13 824 Б, глифы 2 бита/пиксель без OOB | 1 мин nightly |

Property-тесты (без libFuzzer, обычные C-тесты, каждый PR): инварианты кватерниона
(`|q|² = 1 ± 1e-6`), сохранение энергии на свободном теле, симметрия `mt_atan2`, `mt_sin² +
mt_cos² = 1`, `mtlvl` roundtrip, канонизация JSON (перестановка ключей не меняет hash),
стабильность сортировки.

### 2.4 Golden (blocking)

| Golden | Файл | Критерий | Job / label |
|---|---|---|---|
| `det_math` | `tests/det_math/det_math_vectors.json`, `det_math_atan2.json`, `det_math_pow.json`, `hashes.json` | 18 хешей совпали; ULP ≤ таблицы | `det_math_gate` |
| Траектории тела | `tests/det_math/trajectories.json` | 5 final_hash (free_fall 125/250 мкс, vertical_drag, quat_spin slow/fast) | unit `core_body` |
| Уровни `.mtlvl` | `tests/levels/*.json` → `tests/golden/mtlvl/<name>.content_hash` | два прогона `cmp`, cross-platform hash | ctest `-L level` |
| CPU-рендер `rr_ref` | `tests/golden/ref/*.png` (9 кадров 640×360) | SSIM ≥ 0.98; Δ>8/255 ≤ 0.5 %; `rr_ref_hash` равен | ctest `-L render_ref` |
| GPU llvmpipe | сравнение с `rr_ref` | SSIM ≥ 0.90, L1 ≤ 10/255 | ctest `-L gl_smoke` |
| Шейдеры | `shaders/variants.json` | 2 прогона генератора → одинаковые байты; число программ = манифест | unit shader_gen |
| Звук | `tests/golden/audio/*.wav` (опционально) | 2 прогона битово равны; RMS-допуск между платформами | unit `audio` |

### 2.5 Determinism (blocking; протокол — `determinism_qa.md`)

- 5 реплеев (`free_fall`, `hover_10s`, `step_roll_5s`, `crash_fall_10s`, `race_60s`) ×
  4 платформы (win-clangcl, linux-gcc, linux-arm64/QEMU, wasm-release) → `hashes_compare.py`
  vs `tests/determinism/golden/`; `windows-msvc` (stub FC) — только `det_math_gate`.
- `test_replay_determinism_two_runs`: один бинарь, два запуска — логи побайтово равны.
- `test_denormal`: 4096 edge-значений + 10k тиков с `|v| ~ 1e-39`; `test_nan_failfast`;
  `test_fp_env`; `test_struct_layout`; `test_zero_alloc_tick`.
- Регресс-реплеи из bisect (`tests/determinism/regressions/`) — label `determinism_regress`.
- `test_hash_detail`: `cb_hash`/`pt_hash`/`fc_hash` сравниваются по отдельности для
  локализации (используется `bisect_replay.py`).

### 2.6 E2E: Betaflight Configurator и Blackbox Explorer (nightly / workflow_dispatch)

Не в PR (тяжёлые Electron-приложения, 3–6 мин); пин версий в `tests/e2e/package.json`
(Configurator 10.x, API 1.46 по Agent 02; Blackbox Explorer — актуальный релиз).

- **Configurator 10.x** (Windows runner + com0com / Linux runner + `socat PTY,link=/tmp/ttyFC`):
  `mt_app` (или `fc_e2e_bridge`) поднимает `fc_vuart` → TCP 127.0.0.1:5761 ↔ pty/COM.
  Сценарий (Playwright для Electron): подключиться → вкладки Setup/Ports/Configuration/
  Power&Battery/Motors/Receiver/OSD/Modes/Blackbox загрузились без ошибок → `diff all` в
  CLI совпадает с golden-текстом → изменить параметр и `save` → переподключение видит
  значение → загрузка OSD-шрифта → `MSP_API_VERSION` = 1.46. Артефакты: скриншоты,
  лог MSP-обмена (без байтов, зависящих от wall-clock).
- **Blackbox Explorer**: открыть `.bbl`, сгенерированный `fc_sitl` в e2e-сценарии полёта;
  проверить число фреймов I/P/G/E/S, наличие графиков gyro/accel/setpoint/motor, отсутствие
  ошибок парсинга; сверить `bb_hash` побайтово между платформами (unit-уровень, каждый PR).
- Дополнительно (каждый PR, дешевле): `test_bbl_parse` — собственный парсер читает `.bbl`
  и сверяет поля с `fc_blackbox_read`; `test_msp_vectors` — golden-байты MSP-ответов
  (MSP_API_VERSION, MSP_STATUS, MSP_OSD_CONFIG, CLI `diff all`) на всех платформах.

### 2.7 Render golden (blocking desktop + nightly web)

Уровни из Agent 05 §8.2, реализация в CTest с метками:
- `render_ref` (label `render_ref`, blocking, linux-gcc, ~8 с): `rr_ref` × 9 кадров (3 уровня ×
  3 ракурса), 640×360; обновление golden — только PR с PNG-diff.
- `gl_smoke` (label `gl_smoke`, blocking desktop, ~40 с): llvmpipe, 1280×720, 1 кадр.
- `webgl-nightly` (job `nightly_render`, не блокирует merge): Playwright/Chromium
  (`--use-gl=angle --use-angle=swiftshader`), WebGL1-контекст; 0 ошибок компиляции шейдеров
  и `glGetError`; SSIM ≥ 0.95, L1 ≤ 8/255; загрузка уровня ≤ 2.5 с.
- `test_frame_stability`: 300 кадров фиксированной камеры → `rr_ref_hash` одинаков.

## 3. Инструменты

### 3.1 Выбор: собственный TAP-харнесс `mt_test` (не Unity)

| Критерий | `mt_test` (свой, ~250 строк) | Unity (ThrowTheSwitch) | CMocka | Check |
|---|---|---|---|---|
| Лицензия | MIT (наш код) | MIT | Apache-2.0 | LGPL-2.1 |
| Зависимости/сборка | один заголовок + `mt_test.c`; C17; без CMake-магии | 3 файла, нужен `unity.c` | libc + fork (не Windows) | fork/autotools, плохо Windows |
| Глобальное состояние | нет (контекст в стеке) | есть (`Unity.*` глобалы) | есть | есть |
| Вывод | TAP13 (`ok/not ok`, `# SKIP`, `# TODO`) | свой + опция | свой | свой |
| Изоляция кейса | отдельный процесс по `--case N` / `fork` | вручную | вручную | автоматом (fork) |
| Windows/MSVC/clang-cl/WASM | да (без fork: `--case` через subprocess) | да | ограниченно | нет |
| CTest-интеграция | `add_test` + `--case` параметризация | да | да | да |
| Фикстуры/таймауты | встроенные `MT_FIXTURE`, `alarm`/watchdog | ограниченно | ограниченно | нет |

**Решение:** `mt_test` + тонкий `tests/CMakeLists.txt`. Причины: нулевая внешняя зависимость,
отсутствие глобального состояния (CONSTRAINTS §6), TAP13 парсится Python-раннером и
GitHub Actions, изоляция синглтон-модулей через `--case N` (запуск подпроцесса), одинаково
работает на MSVC/clang-cl/GCC/emcc. Unity отклонён из-за глобалов и отсутствия TAP по
умолчанию; CMocka — из-за fork-модели; Check — LGPL и autotools.

Соглашения:
- имя бинаря `test_<module>[_<topic>]`; файлы `tests/unit/test_*.c`;
- кейс: `MT_TEST(name)`; ассерты `MT_ASSERT_EQ_U64`, `MT_ASSERT_F32_BITS(a,b)` (сравнение
  битов!), `MT_ASSERT_NEAR_F32(a,b,ulps)` (для не-детерминированных величин), `MT_ASSERT_OK`;
- каждый кейс печатает TAP-строку и завершает процесс кодом 0/1; `main` поддерживает
  `--case <substr>`, `--list`, `--out <json>`;
- `ctest` запускает бинарь целиком и/или параметризованные кейсы; таймаут CTest 30 с
  (unit), 300 с (determinism/e2e), 900 с (wasm race_60s);
- флаки запрещены: тест с таймером/потоком имеет явный `# SKIP` на неподходящей платформе
  и фиксируется в `tests/KNOWN_FLAKY.md` (не более 0 записей для C2-уровня).

### 3.2 Прочие инструменты

- **CTest** 3.28+ — единственный раннер; метки: `unit`, `contract`, `golden`, `level`,
  `render_ref`, `gl_smoke`, `determinism`, `determinism_regress`, `e2e`, `fuzz`.
- **Python 3.11 stdlib** — `scripts/*.py`, `ci/check_deps.py`, `tools/mmake/mmake.py`.
- **libFuzzer** (clang 18) — фаззинг; **gcovr/llvm-cov** — покрытие; **clang-format 18** —
  стиль; **clang-tidy** (опционально, не блокирует, предупреждения в отчёт).
- **Playwright + Chromium** (пин версии в `tests/e2e/package-lock.json`) — Configurator,
  BB Explorer, WebGL1.
- **QEMU user** — запуск ARM64-тестов на x86_64-раннере; **Node 22** — WASM-тесты (линкуются с
  `-sNODERAWFS=1` для чтения фикстур) и `mt_sim.js` (NODERAWFS).
- **valgrind/memcheck** — опционально для Linux-x64 nightly (ASan покрывает PR).

## 4. Политика ASan / UBSan / TSan

| Санитайзер | Где | Флаги | Политика |
|---|---|---|---|
| ASan + UBSan | пресет `asan`, каждый PR, linux-gcc x64 | `-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer`; `ASAN_OPTIONS=detect_leaks=1:abort_on_error=1:detect_stack_use_after_return=1`; `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1` | прогон unit + contract + `free_fall`/`step_roll_5s` (не 60 с); любая ошибка/утечка → fail. Детерминированные флаги `-ffp-contract=off` сохраняются (санитайзеры не меняют FP-семантику) |
| UBSan только | внутри `asan` (уже включён); отдельный `ubsan` не нужен | `-fsanitize=undefined,float-cast-overflow,integer`? — только `undefined` + `float-cast-overflow` | `-fno-sanitize-recover=all`; float→int вне `mt_rinti` ловится |
| TSan | отдельный ручной/ночной job `tsan` (clang 18, linux-x64), только потоковые модули: `mt_platform`, `platform_hid`, `platform_audio`, SPSC-очереди | `-fsanitize=thread -O1 -g` | симуляция однопоточная (R9) — TSan на ней не нужен; тесты: `test_spsc_lockfree`, `test_audio_push_render`, `test_hid_queue`, `test_platform_threads`; data race → fail. TSan и ASan несовместимы — отдельная сборка |
| MSan | необязательно, nightly clang | `-fsanitize=memory` | требует инструментированной libc; низкий ROI при ASan+UBSan; включается по желанию для `core_*` |
| WASM | `wasm-debug` пресет | `-sASSERTIONS=2 -sSAFE_HEAP=1` | smoke-тесты и один реплей; санитайзеров в браузере нет |
| Fuzz | `-fsanitize=fuzzer,address,undefined` | clang 18 | nightly 10–15 мин; падение → корпус-регресс в PR |

Правила: ASan-конфигурация не ослабляет `MT_WERROR` и strict-FP; исключения из UBSan
(`-fno-sanitize=...`) запрещены (исправлять код); known-issues не подавляются, кроме
сторонних `third_party` (betaflight/yyjson не инструментируются в ASan-джобе).

## 5. Покрытие

Измерение: `-DCOVERAGE=ON` (linux-gcc/clang, `--coverage`), `gcovr --xml` + summary в PR;
исключаются `third_party/`, `src/fc_sitl/betaflight/`, `src/stubs/`, `tests/`, `tools/`.

| Область | Line, ≥ | Branch, ≥ | Обоснование |
|---|---:|---:|---|
| `core_math` | 95 % | 90 % | критичная математика, легко покрывается таблицами |
| `core_units` | 90 % | 85 % | конверсии |
| `core_body` | 85 % | 75 % | физика + граничные контакты |
| `core_powertrain` | 85 % | 75 % | ESC-режимы 24/48/96k, батарея |
| `core_physics` / replay | 90 % | 80 % | хеширование, сериализация, парсеры |
| `fc_sitl` (порт/шимы, без upstream) | 70 % | 60 % | много рег-моделей, часть только e2e |
| `render_retro` + `rr_ref` | 70 % | 55 % | CPU-путь покрывается golden, GL — smoke |
| `audio_synth` | 75 % | 60 % | DSP |
| `ui_layer` | 40 % | 30 % | UI проверяется скриншотами/ручным ревью |
| `mt_platform` / HID / FS | 60 % | 50 % | платформенный код, TSan + e2e |
| **Итого по продукту** | **≥ 80 %** | **≥ 70 %** | абсолютный порог |
| Diff coverage (изменённые строки PR) | ≥ 85 % | — | блокирует PR (кроме `docs/`, `tests/`, `third_party/`) |

Политика: PR не может снизить покрытие модуля более чем на 0.5 п.п. без пометки
`coverage-debt` в описании; отчёт загружается артефактом `coverage-report`; порог проверяется
скриптом `gcovr --fail-under-line <N>` по каждому модулю (или сводкой в `mmake coverage`).

## 6. Definition of Done для модуля

Модуль считается готовым, когда одновременно выполнено:

1. Публичный заголовок `include/mt_api/<module>.h` заморожен: полный C ABI, `struct_size`,
   комментарии `// owns:`, `// thread:`, `// deterministic:` у каждой функции; изменения —
   только через `contract-change` PR.
2. Запись в `modules.json`; `check_deps.py` зелёный (нет циклов, запрещённых рёбер и
   системных include); объявленные deps совпадают с CMake.
3. Сборка и тесты зелёные на `linux-gcc`, `windows-clangcl`, `windows-msvc` (где применимо),
   `linux-arm64`, `wasm-release`, `asan`; `-Wall -Wextra -Werror` (MSVC `/W4 /WX`),
   clang-format без диффа.
4. Unit + contract тесты; для sim-модулей — golden/determinism (`det_math`, траектории или
   реплей-хеши); для парсеров — fuzz-таргет с seed-корпусом.
5. `check_flags.py` и `check_symbols.py` чистые: эффективный `-O2`, strict-FP флаги,
   нет libm (кроме `sqrtf/fabsf`), FMA, double в hot path, pthread/time/rand/socket,
   SIMD/atomics в WASM-core.
6. ASan+UBSan чисто (0 утечек); для потоковых модулей — TSan чисто; WASM — `SAFE_HEAP`.
7. Покрытие: модуль ≥ порога таблицы §5; diff coverage ≥ 85 %; 0 аллокаций в тике
   (`mt_alloc`-счётчик), нет `malloc/time/rand/getenv` в core-коде.
8. Бюджет производительности измерен (`mt_prof`/`mmake bench`) и записан в
   `docs/perf/<module>.md` (мкс/тик, 0 регрессий > 10 % от baseline).
9. Обновлены `docs/status/`, `api_contracts.md`, `CHANGELOG`; SPDX-заголовок в каждом файле;
   для новых third-party — запись в `LICENSES/`.
10. CI зелёный (все блокирующие job'ы), PR отревьюен агентом-ревьюером и человеком;
    golden-файлы (если добавлены) приложены с diff-превью.

## 7. Управление тестовыми данными

- Golden/реплеи хранятся в `tests/` и версионируются git; размер одного артефакта ≤ 200 КБ
  (реплей 60 с — поток входов 1 кГц ≈ 48 КБ + хеши), PNG golden ≤ 1.5 МБ на набор.
- Генераторы тестовых данных (`tests/det_math/gen_vectors.py`, `mtlvl_build`) детерминированы:
  без `time/rand`, сортировка по id; повторный запуск даёт те же байты (тест в CI).
- Тесты никогда не ходят в сеть и не зависят от переменных окружения (кроме явных
  `MT_TEST_*` путей); рабочая директория CTest — `tests/` (пути к фикстурам относительные).
- Время выполнения: PR-набор unit+contract ≤ 60 с native; полный PR build+test ≤ 15 мин на
  платформу; nightly ≤ 45 мин.
- Падение любого детерминизм-гейта прикладывает артефакты: hash-логи всех платформ,
  `determinism_report.json` с первым тиком, дампы `T−2..T` (60-байтовые записи) — по
  `--hash-detail`.

## 8. Матрица «уровень теста → CI job»

| Уровень | Job / шаг CI | Блокирует merge | Время (оценка) |
|---|---|---|---|
| Lint, формат, JSON, запрещённые флаги | `lint` | да | 1 мин |
| Include-граф, циклы | `check_deps` | да | 10 с |
| Сборка 5 конфигураций | `build` (matrix) | да | 3–8 мин |
| Unit + contract | `build` → `ctest` | да | 1–3 мин/платформа |
| `det_math` golden | `det_math_gate` | да | 30 с |
| Determinism (5 реплеев × платформы) | `determinism_gate` | да | 2–5 мин (WASM до 6 мин) |
| Level validate + `.mtlvl` determinism + `rr_ref` | `levels` | да | 4–8 мин |
| GPU smoke llvmpipe | `levels` | да | 40 с |
| Size gate < 100 МиБ | `size_gate` | да | 20 с |
| Symbols/flags scan | `build` → шаги | да | 20 с |
| ASan+UBSan | job `asan` (unit+contract+2 реплея) | да | 3–5 мин |
| Fuzz (seed-корпус) | nightly | нет | 15 мин |
| TSan | nightly | нет (обязателен для потоковых PR вручную) | 5 мин |
| Coverage | nightly + PR diff-порог | да (diff ≥ 85 %) | 2 мин |
| E2E Configurator / BB Explorer | nightly / workflow_dispatch | нет (ручной gate релиза) | 5–10 мин |
| WebGL1 render | `nightly_render` | нет | 3–5 мин |

## 9. Риски тестирования

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| 60-секундный WASM-реплей превышает таймаут CI | средняя | среднее | профиль `medium` для WASM-джобы + отдельный golden; `timeout-minutes: 60`; nightly для High |
| Golden-файлы «подгоняются» под баг | средняя | высокое | обновление только PR с diff-превью и записью причины; `rr_ref` не знает о GL |
| Флаки Electron-тестов (Configurator/BB Explorer) | высокая | низкое | nightly/ручной запуск, фиксированные версии, таймауты и ретрай только для e2e (не для C2) |
| QEMU даёт ложное расхождение ARM64 | низкая | среднее | проверка FPCR=0, прогон на нативном ARM-раннере перед релизом |
| fuzz-корпус разрастается | средняя | низкое | лимит 5 МБ, минимизация `-minimize_crash=1`, чистка раз в релиз |
| Покрытие падает при интеграции upstream FC | высокая | низкое | исключение `betaflight/` из знаменателя, пороги для шимов отдельно |
| ASan-джоба не ловит утечки в WASM | высокая | среднее | WASM `SAFE_HEAP`+`ASSERTIONS=2`, ручной smoke; основные проверки — native ASan |
