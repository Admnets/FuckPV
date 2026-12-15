# determinism_qa.md — QA-протокол бит-в-бит детерминизма (C2, R1–R15)

**Agent 08**, 2026-12-15. Дополняет `04_aerodynamics/determinism_spec.md` и
`02_fc_sitl/report.md §8`; обязателен для `mt_sim`, CI-гейтов `det_math_gate` и
`determinism_gate`.

## 1. Что сравнивается и что считается расхождением

| Уровень | Обязательство | Инструмент / гейт |
|---|---|---|
| `det_math` (13 функций) | 18 golden-хешей (`hashes.json`) побитово равны на всех платформах; max ULP ≤ таблицы `det_math.md §9` | `test_det_math` → `detmath_compare.py` (`det_math_gate`) |
| Состояние симуляции на тике `N` | `cp_state_hash` (xxHash64 канонического состояния: tick + `cb_hash` + `pt_hash` + `fc_hash`) совпадает | реплеи + `hashes_compare.py` (`determinism_gate`) |
| Последовательность вход→выход FC | `fc_outputs.dshot`, OSD, `.bbl` совпадают при одинаковом потоке входов | `fc_hash` внутри `cp_state_hash`, `bb_hash_test` |
| Раскладка структур | `sizeof/offsetof` сериализуемых типов одинаковы (static_assert; WASM32 — отдельная ветка `size_t`/указатели) | `test_struct_layout` |
| Бинарник | нет libm (кроме `sqrtf`/`fabsf`), FMA, double в hot path, SIMD/atomics/pthread в core/fc | `check_symbols.py` (`symbols scan`) |
| Компиляция | фактические флаги из `compile_commands.json` соответствуют R2 | `check_flags.py` |
| Уровни `.mtlvl` | `content_hash` одинаков на 3 платформах; два прогона компилятора побайтово равны | `lvl-determinism` (ctest `-L level`) |
| `rr_ref` | `rr_ref_hash` битово равен эталону для 8-битного CPU-пути; SSIM ≥ 0.98 | `ctest -L render_ref` |

**Расхождение** — первый тик, на котором хеши двух прогонов (или прогона и golden) различны,
либо различается набор тиков, либо `nan>0`. Допуска в ULP для симуляции **не существует**:
даже 1 ULP — баг, который локализуется и исправляется, а не «допуск».

Не сравниваются: время выполнения, такты, адреса памяти, порядок потоков вне тика,
пиксели GPU-рендера (допуски §9), звук, UI-анимации, логи, `mtime` файлов.

> **Унификация реплея (отклонение от ранних набросков).** Agent 04 предложил `.mtreplay` v1
> (header 64 Б, без CRC), Agent 01 — `.mtrep`/`MTRP` с 28-байтовым сэмплом (`uint16 ch[16]`).
> Каноническим объявляется **`.mtreplay` v2** (расширение v1 Agent 04: CRC-32C, flags,
> `profile`, `hash_every`, 48-байтовый Q15-сэмпл). Читатель обязан принимать и v1 (без CRC).
> `.mtrep`/`MTRP` не используется; поля Agent 01 считать устаревшими.

## 2. Headless-протокол `mt_sim`

```
mt_sim --headless --replay <file.mtreplay> --ticks <N> --hash-every <K> --out <hashes.txt>
       [--until <T>] [--hash-detail] [--allow-nan] [--quiet]
```

| Флаг | Семантика | По умолчанию |
|---|---|---|
| `--headless` | без окна, SDL, GL, аудио; только `core_physics` + `fc_sitl` + `rr_ref` (опционально валидатор); один поток | обязателен для CI |
| `--replay FILE` | входной реплей `.mtreplay` v1/v2; поля seed/config/level/profile берутся из него | обязателен |
| `--ticks N` | симулировать ровно `N` тиков начиная с `start_tick` (end = `start_tick + N`); `N=0` допустимо (только стартовый хеш) | из header `tick_count`, если флаг не задан |
| `--until T` | симулировать до тика `T` включительно (для bisect); взаимоисключающе с `--ticks` | — |
| `--hash-every K` | хеш на тиках `t % K == 0` (от `start_tick`), плюс всегда старт и финальный тик | 100 (в реплее) |
| `--out FILE` | канонический hash-лог (§4); `-` = stdout | обязателен |
| `--hash-detail` | в stderr/отдельный файл `--detail FILE`: `cb_hash`, `pt_hash`, `fc_hash` и 60-байтовая запись позы на каждом хеше | off |
| `--allow-nan` | не завершаться с кодом 4 при `nan>0` (только отладка; CI не использует) | off |
| `--quiet` | не печатать прогресс в stderr | off |

Требования к процессу:
- никаких `sleep`, `time()`, `getenv()`, файловых операций в тике; ввод — только из реплея
  (ZOH с тика сэмпла до следующего сэмпла, R15);
- перед первым тиком `mt_fp_env_init()`; `mt_fp_env_ok()` проверяется на старте и каждом
  1000-м тике; несоответствие → код 6;
- `nan_count` входит в хеш; в release при NaN — clamp + счётчик (`nan=N` в hash-логе), в
  debug-сборке (`MT_ASSERT=1`) — немедленный fail-fast с кодом 4;
- финальная строка лога содержит `nan=<итог>`; при `nan>0` и без `--allow-nan` процесс
  завершается кодом 4 **после** записи лога (лог нужен для диагностики);
- stdout пуст (кроме `--out -`); диагностика — в stderr; сообщения не входят в сравнение.

Коды возврата: `0` — успех; `2` — ошибка CLI/ввода-вывода; `3` — реплей невалиден
(magic/version/CRC/размер/сортировка тиков); `4` — NaN/Inf (R14); `5` — несовпадение
`config_hash`/`profile` с golden-манифестом (если передан `--expect-config`); `6` — FP-окружение
некорректно; `7` — внутренняя ошибка (недостижимо в релизе).

Профили (входят в `config_hash`; между профилями хеши **не** сравниваются):

| profile | id | physics_hz | fc_hz | Назначение |
|---|---:|---:|---:|---|
| `high` | 0 | 8000 | 8000 | эталон C2, генерация golden (linux-gcc, `-O2`) |
| `medium` | 1 | 4000 | 4000 | desktop по умолчанию (Agent 01) |
| `low` | 2 | 2000 | 2000 | WASM / слабый CPU |
| `compat4k` | 3 | 8000 | 4000 | сверка с Betaflight SITL при 4k-петле FC |
| `compat8k` | 4 | 4000 | 8000 | совместимость с 4k-физикой и 8k-FC (High из Agent 01) |

Headless не запускает `rr_render_frame`, `as_*`, `ui_*`; `rr_level_load` используется только
для CPU-коллайдеров и валидации (без GL). Память — фиксированные арены, число аллокаций в
тике = 0.

## 3. Формат реплея `.mtreplay` v2 (канонический, little-endian)

Все целые — little-endian, без знаковых перепаковок. Структуры без неявного padding:
каждое поле таблицы имеет явное смещение, `reserved` пишется нулём.

### 3.1 Header (96 байт)

| offset | size | type | поле | примечание |
|---:|---:|---|---|---|
| 0 | 8 | `char[8]` | `magic` | ASCII `"MTREPLAY"` |
| 8 | 4 | `u32` | `version` | `2` (читатель принимает и `1`) |
| 12 | 4 | `u32` | `header_size` | `96` (для v1 — `64`) |
| 16 | 8 | `u64` | `master_seed` | seed симуляции (SplitMix64 → потоки) |
| 24 | 8 | `u64` | `config_hash` | xxHash64 канонического JSON дрона + профиля + окружения |
| 32 | 8 | `u64` | `level_hash` | xxHash64 `level.json` + BVH-конфига |
| 40 | 4 | `u32` | `physics_hz` | 8000/4000/2000 |
| 44 | 4 | `u32` | `fc_hz` | 8000/4000/2000 |
| 48 | 4 | `u32` | `profile` | 0..4 (§2) |
| 52 | 4 | `u32` | `hash_every` | 100 по умолчанию; 0 запрещён |
| 56 | 8 | `u64` | `sample_count` | число записей входа |
| 64 | 8 | `u64` | `start_tick` | начальный тик (обычно 0) |
| 72 | 8 | `u64` | `tick_count` | длительность в тиках |
| 80 | 4 | `u32` | `flags` | bit0 — есть hash-манифест; bit1 — Q15-сэмплы; остальные = 0 |
| 84 | 4 | `u32` | `reserved` | 0 |
| 88 | 4 | `u32` | `header_crc32` | CRC-32C по байтам `[0,88)` |
| 92 | 4 | `u32` | `reserved2` | 0 |

### 3.2 Samples (`sample_count × 48` байт, сразу после header)

| offset | size | type | поле | примечание |
|---:|---:|---|---|---|
| 0 | 8 | `u64` | `tick` | абсолютный тик; неубывающий; `>= start_tick` |
| 8 | 32 | `i16[16]` | `ch` | Q15: `-32768..32767`; каналы AETR; `-32768` = −1.0, `32767` = +1.0 |
| 40 | 4 | `u32` | `switches` | битовая маска свитчей |
| 44 | 4 | `u32` | `reserved` | 0 |

Несколько сэмплов на один тик разрешены; порядок при равных `tick` сохраняется (stable).
ZOH: сэмпл действует с тика `tick` до следующего сэмпла (включительно до `tick_next − 1`).

### 3.3 Hash-манифест (если `flags & 1`)

`u64 hash_count`, затем `hash_count × u64` — ожидаемые хеши на тиках
`start_tick + k·hash_every` (`k = 0..hash_count−1`) и финальный хеш на
`start_tick + tick_count`. Манифест необязателен в пользовательских реплеях; golden-реплеи
в `tests/replays/` его содержат.

### 3.4 Trailer (16 байт, всегда)

| offset от конца | size | type | поле |
|---:|---:|---|---|
| −16 | 8 | `u64` | `final_hash` — `cp_state_hash` на последнем тике |
| −8 | 4 | `u32` | `file_crc32` — CRC-32C по всем байтам `[0, file_size−16)` |
| −4 | 4 | `u32` | `trailer_magic` = `0x4C52544D` (ASCII `"MTRL"` LE) |

CRC-32C (Castagnoli): отражённый полином `0x82F63B78`, init `0xFFFFFFFF`, xorout
`0xFFFFFFFF`; контрольное значение для ASCII `"123456789"` = `0xE3069283`.

### 3.5 Канонический вид и валидация

Канонизация гарантирует, что один и тот же реплей побайтово одинаков на Windows/Linux/ARM/WASM:
1. Индексы и размеры — LE; никаких указателей, путей ОС, `mtime`, версии ОС, имён файлов.
2. `reserved` = 0; padding отсутствует; заголовок фиксированной длины 96 Б.
3. `samples` отсортированы по `tick` (неубывание), при равенстве — в порядке записи.
4. `config_hash` считается по каноническому JSON: ключи отсортированы, разделитель `:` без
   пробелов, числа `%.9g` (float) / `%llu`, UTF-8 без BOM, переводы строк LF, без комментариев.
5. `hash_every > 0`; `sample_count == 0` допустим (сценарии без входа); `tick_count > 0`.
6. Никаких `double` в бинарных полях.

Порядок проверки при загрузке (дешёвые первыми): размер ≥ 112 → `magic` → `version` →
`header_size` → `header_crc32` → диапазоны `profile/physics_hz/fc_hz` → `sample_count ·
48 + 96` не выходит за файл → `file_crc32` и `trailer_magic` → монотонность `tick` →
`reserved == 0` → (если есть манифест) `hash_count` соответствует сетке. Любая ошибка → код 3.

## 4. Формат hash-лога (`hashes.txt`, v2) и строк сравнения

Текст ASCII/UTF-8, LF, строки ≤ 64 символов; заголовок — строки `# key=value`; данные:

```
# mt_hashes v2
# scenario=free_fall
# platform=linux-gcc
# replay_crc32=0x1a2b3c4d
# config_hash=0x0123456789abcdef
# profile=high
# hash_every=100
# ticks=8000
0 0x0123456789abcdef
100 0x89abcdef01234567
...
8000 0xfedcba9876543210 nan=0
```

Грамматика строки данных: `^(\d+)\s+(?:0x)?([0-9a-f]{16})(?:\s+nan=(\d+))?\s*$`.
- `tick` — десятичный `u64`; хеш — ровно 16 hex-цифр в нижнем регистре (ведущие нули обязательны);
- хеши пишутся на тиках `start_tick + k·hash_every` **и** на финальном тике (если он не кратен
  `hash_every`); дубли тиков запрещены; тики строго возрастают;
- `nan=N` — накопленный `nan_count`; при `N>0` CI-гейт падает (R14);
- метаданные `scenario/profile/config_hash/replay_crc32` обязаны совпадать у всех логов
  сценария; `platform` — произвольная метка (`windows-clangcl`, `linux-gcc`, `linux-arm64`,
  `wasm-release`, `windows-msvc`); время/коммит в лог не пишутся (они в артефактах CI);
- эталонный файл `tests/determinism/golden/<scenario>.hashes` имеет `platform=linux-gcc`;
  при сравнении метка платформы игнорируется, остальные метаданные — нет.

Почему не JSON: потоковый вывод без аллокаций в тике, 4801 строка на 60 с (≈ 120 КБ),
обычный `diff` и бинарный поиск по индексу строки.

## 5. Эталонные сценарии

| Сценарий | Файл | Тиков (с) | Профиль | Seed | Вход | Что проверяет | Ожидание |
|---|---|---:|---|---|---|---|---|
| Free-fall | `free_fall.mtreplay` | 8 000 (1 с) | high | `0x0000000000000001` | нет; моторы=0, газ 1000 мкс | гравитация, интегратор, quat, хеш позы | хеш-лог; сверка с `trajectories.json` Agent 04 (free_fall dt125us = `0xA7722B724A049FFC` для 60-байтовой записи) |
| Hover | `hover_10s.mtreplay` | 80 000 (10 с) | high | `0x0000000000000002` | arm + газ 1450 мкс, стики в центре | PID, IMU-шум, вибрации, VBAT, фильтры FC | golden-лог из 801 строки |
| Step input | `step_roll_5s.mtreplay` | 40 000 (5 с) | high | `0x0000000000000003` | тик 8 000: roll 1500→1750, тик 24 000: назад | маппинг RC→FC, микшер, динамика, первая точка расхождения | golden-лог; чувствителен к 1 ULP |
| Crash | `crash_fall_10s.mtreplay` | 80 000 (10 с) | high | `0x0000000000000004` | падение с 5 м, idle, удар о плоский ground, respawn | коллизии, контакт-флаги, crash timer, NaN, respawn | golden-лог; `nan=0` |
| Full replay 60 s | `race_60s.mtreplay` | 480 000 (60 с) | high | `0x0000000000000005` | 1 кГц поток AETR + свитчи (запись с HID/логгера), трек `junkyard_01` | всё: аэро, powertrain, FC, контакты, OSD/BB-счётчики | golden-лог 4801 строка |
| Расширенные (nightly) | `hover_60s`, `gust_30s`, `quat_spin`, `vertical_drag` | по Agent 04 §7 | high | по файлу | по файлу | длинный дрейф, Dryden/RNG, квот-нормировка | golden или сверка с `trajectories.json` |

Правила: golden-хеши генерируются **один раз** на `linux-gcc 13.x -O2` и коммитятся в
`tests/determinism/golden/`; все платформы (win-clangcl, linux-gcc, linux-arm64, wasm-release)
обязаны их повторить. Изменение golden — отдельный PR с указанием причины (изменение
физики/конфига), обновлением `replay_crc32` и записью в changelog. `windows-msvc` (stub FC)
участвует только в `det_math_gate`; отдельные сценарии без FC (`free_fall`) на нём —
информационная локальная проверка, в CI-гейт не входят.

Оценка времени headless-прогона (замеров ещё нет, оценки по бюджетам Agent 01 §7):
native 480 000 тиков ≈ 30–45 с (High), WASM ≈ 120–200 с (в 4–5× медленнее) — поэтому
`race_60s` на WASM запускается в отдельном job с `timeout-minutes: 60`, а в PR-матрице
допускается профиль `medium` с отдельным golden-набором (помечено как оценка, замерить на
этапе 3 плана).

## 6. Инструмент bisect расхождений

`scripts/bisect_replay.py`:

```
# 1) быстрый поиск по двум логам (без запуска бинарей)
python3 scripts/bisect_replay.py compare --a win.hashes --b linux.hashes --json-out diff.json

# 2) бинарный поиск точного тика (запускает mt_sim на обеих платформах)
python3 scripts/bisect_replay.py bisect --a win.hashes --b wasm.hashes \
  --replay tests/replays/race_60s.mtreplay \
  --runner-a "build/windows-clangcl/mt_sim.exe --headless --replay {replay} --until {tick} --hash-every 1 --out {out}" \
  --runner-b "node build/wasm-release/mt_sim.js --headless --replay {replay} --until {tick} --hash-every 1 --out {out}"
```

Алгоритм:
1. `compare` находит первый различающийся тик `T_diff` и последний общий совпавший тик
   `T_prev` (индекс в логе). Если расхождение уже на первом тике — сужать нечего.
2. Поскольку хеши пишутся каждые 100 тиков, `T_diff − T_prev ≤ 100`: бинарный поиск требует
   не более `ceil(log2 100) = 7` пробных пар запусков (`--until mid --hash-every 1`).
3. На каждой пробе сравнивается хеш на тике `mid`; совпал → `lo = mid`, иначе `hi = mid`;
   цикл до `hi − lo == 1`. Результат: `prev_equal_tick = lo`, `first_diff_tick = hi`.
4. Если бинаря нет под рукой, `compare` даёт грубый тик `T_diff` (точность 100 тиков).

После нахождения тика `T`:
- запустить `mt_sim --headless --replay ... --until T --hash-detail --out ...` на обеих
  платформах и сравнить `cb_hash`, `pt_hash`, `fc_hash` на `T−1` и `T`: изменившийся первым
  подмодуль и есть виновник (их состояния независимы внутри тика, кроме входа);
- выгрузить 60-байтовую запись позы (`pos, quat.wxyz, vel, omega`, `tick`) и поля
  `cb_state`/`pt_*`/`fc_*` на `T−1`, `T` в hex; первое различающееся поле — точка входа;
- классифицировать по таблице §7;
- минимизировать: `--until T` + один флаг/параметр за раз;
- регресс: сохранить реплей (≤ 200 КБ; для 60 с — сжатый входной поток или укороченный
  фрагмент с тем же префиксом) в `tests/determinism/regressions/<id>.mtreplay` и golden-лог
  в `tests/determinism/regressions/<id>.hashes`; добавить в CI-джоб `regressions`.

## 7. Правила анализа расхождений

| Симптом на первом расходящемся тике | Вероятная причина | Что проверить / чем исправить |
|---|---|---|
| 1–2 ULP в одном поле в месте `a*b + c` | FMA-контракция (vfmadd*/fmla) или промоушен `float`→`double` (литерал без `f`) | `check_flags.py` (`-ffp-contract=off`, `/fp:strict`), `check_symbols.py` (FMA/double-инструкции), `-Wdouble-promotion -Werror`; разбить выражение на два присваивания |
| Различие в младших битах, накапливается за десятки тиков | вызов libm (`sinf/cosf/expf/powf/atan2f`), разный порядок суммирования | `nm -u` скан; `det_math` вместо libm; фиксированный порядок аккумуляторов (R8) |
| Мгновенное расхождение знака, порядка, контактов | неинициализированная память/padding, обход хеш-таблицы, неустойчивая сортировка, порядок контактов | ASan/MSan-прогон, `_pad=0`, сортировка по `uint32 id`, массивы вместо таблиц (R4); проверить порядок в `collide.c` |
| NaN/Inf; хеши различаются, но `nan` одинаков | разные биты NaN: x86 арифметический qNaN `0xFFC00000`, ARM/WASM `0x7FC00000` | R14: не допускать арифметического NaN; канонический `MT_NAN = 0x7FC00000`; `nan_count` в хеше; fail-fast в debug |
| Расхождение только на ARM или только на WASM при `|v| ~ 1e-39` | денормали: ARM FZ/DAZ, x86 MXCSR, WASM поддерживает денормали | `mt_fp_env_init()` (MXCSR `0x1F80`, FPCR=0), кламп малых величин в физике (R7), тест `test_denormal` (4096 edge-значений + 10k тиков) |
| Разное поведение при `float→int` на границах | UB/насыщение: `-mnontrapping-fptoint`, x86 `cvttss2si` vs WASM `i32.trunc_f32_s` (trap) | только `mt_rinti`/`mt_sat_int` (R6); `-mnontrapping-fptoint` **off**; UBSan-тест границ; запрет `f32x4.relaxed_*` |
| Расхождение после смены компилятора/флагов | `-O3`/`-Oz`, LTO, auto-vectorization/reduction, `-ffast-math` из окружения | `check_flags.py` требует эффективный `-O2` и strict-флаги; LTO off; CI пинит версии компиляторов; после смены — полный прогон `det_math` и golden |
| Расхождение в FC-выходах при одинаковых сенсорах | перестановка фоновых задач, wall-clock, порядок `PG_*`, double в CLI/GPS | virtual clock из тика, фиксированный порядок задач (tie-break по task id), `fc_sitl_bf` собран с теми же strict-флагами; `check_symbols` (нет `clock_gettime/time/rand/pthread`) |
| Различие только в рендере/звуке | допустимо (не входит в C2) | см. §9 — допуски SSIM/L1 для рендера, RMS для звука |

Порядок разбора: (1) убедиться, что сравниваются одинаковые `replay_crc32`, `config_hash`,
`profile`, `hash_every`; (2) `check_flags` + `check_symbols` на обеих сборках; (3) `det_math`
golden; (4) bisect до тика; (5) детализация по подсистемам; (6) исправление + регресс-реплей.

## 8. Как сравниваются платформы

| Платформа (CI job) | Сборка | Роль в C2 | Запуск |
|---|---|---|---|
| `linux-gcc` (ubuntu-24.04, GCC 13.x) | `linux-gcc`, `-O2` | **эталон** golden-хешей | нативно |
| `windows-clangcl` (windows-2022, LLVM clang-cl + MSVC SDK) | `windows-clangcl`, `/O2` | обязательное сравнение | нативно |
| `linux-arm64` (ubuntu-24.04, aarch64-linux-gnu-gcc 13.x) | `linux-arm64`, `-march=armv8-a`, `-O2` | обязательное сравнение | `qemu-aarch64 -L /usr/aarch64-linux-gnu` |
| `wasm-release` (ubuntu-24.04, Emscripten 7.0.5) | `wasm-release`, `-O2` | обязательное сравнение | `node build/wasm-release/mt_sim.js` (NODERAWFS) |
| `windows-msvc` (cl.exe 19.4x) | `windows-msvc`, `MT_FC_BACKEND=stub` | контроль наших C17-модулей в `det_math_gate`; реплеи с FC не сравниваются (stub) | нативно |

Правила:
- каждый лог сравнивается с golden через `hashes_compare.py`; совпадение с golden
  транзитивно означает совпадение платформ между собой;
- ARM64 под QEMU: TCG-эмуляция должна соблюдать IEEE и FPCR=0; если QEMU даёт расхождение
  при совпадении x86/WASM — это повод проверить реальный ARM-раннер (ubuntu-24.04-arm) перед
  релизом; QEMU-результат не является основанием ослабить требование;
- WASM: `ALLOW_MEMORY_GROWTH` не влияет на биты, пока код не хеширует/сортирует по адресам
  (запрещено R4); `wasm-objdump -d` проверяет отсутствие SIMD/relaxed-SIMD/atomics/f64 в
  объектных файлах core/fc и отсутствие shared memory в финальном `.wasm`;
- смена версии компилятора или Emscripten — только отдельным PR с прогоном `det_math` и
  всех golden-реплеев; `EMSCRIPTEN_VERSION` и версии инструментов зафиксированы в CI.

## 9. Допуски для не-симуляционных подсистем

| Подсистема | Точность | Допуск | Где проверяется |
|---|---|---|---|
| Симуляция (`core_*`, `fc_sitl`, replay) | побитово | **0 ULP** | `determinism_gate` (блокирующий) |
| `det_math` golden-хеши | побитово | 0; точность против истины — по таблице ULP `det_math.md §9` | `det_math_gate` |
| `rr_ref` (9 кадров 640×360) | CPU fixed-point | SSIM (luma) ≥ 0.98; пикселей с `|Δ|>8/255` ≤ 0.5 %; `rr_ref_hash` повторного прогона — битово равен | `ctest -L render_ref` (блокирующий, linux) |
| GPU smoke на llvmpipe (1 кадр 720p) | GL 2.1 | SSIM ≥ 0.90; средний L1 ≤ 10/255 | `ctest -L gl_smoke` (блокирующий, desktop) |
| WebGL1 в Chromium/SwiftShader (ночь) | WebGL1 | SSIM ≥ 0.95; средний L1 ≤ 8/255; 0 ошибок шейдеров/`glGetError` | `nightly_render` |
| Компилятор уровней `.mtlvl` | детерминированный | `content_hash` побитово; два прогона `cmp == 0`; cross-platform (Win/Linux/ARM64) | `ctest -L level` |
| Аудиосинтез | float32 DSP | битовое совпадение не требуется; на одном билде 2 прогона идентичны; между платформами max abs ≤ 1e-4, RMS ≤ −60 dBFS | unit-тест `audio` |
| HID-маппинг сэмплов | чистые функции | побитово для одинакового входа; тайминги/latency — только бюджет C7 (≤ 4 мс до FC), не C2 | unit + e2e |
| UI, загрузка ассетов, логи, профайлер | — | не сравниваются; время старта/загрузки — бюджеты Agent 01 §7.5 | perf-бюджеты |

## 10. Чек-лист приёмки C2 (сводка с `determinism_spec.md §8`)

```
[x] 1. 4 платформы собраны; check_flags.py: эффективный -O2 и strict-флаги у core_*/fc_sitl/rr_ref
[x] 2. mt_fp_env_ok() == 1 на старте и каждом 1000-м тике реплея (код 6 при ошибке)
[x] 3. det_math_gate: 18 хешей hashes.json совпали на всех платформах
[x] 4. determinism_gate: 5 сценариев × платформы vs golden: 0 расхождений, nan=0
[x] 5. symbols scan: нет libm (кроме sqrtf/fabsf), pthread/time/rand/socket, FMA, double,
        SIMD/relaxed-SIMD/atomics; финальный .wasm без shared memory
[x] 6. test_struct_layout: sizeof/offsetof одинаковы (WASM32 — с учётом 32-битных указателей)
[x] 7. test_denormal, test_nan_failfast, test_uint_bounds (UBSan) — зелёные
[x] 8. регресс-реплеи из bisect-находок подключены к CI
[x] 9. два прогона одного бинаря дают один хеш-лог (test_replay_determinism_two_runs)
[x] 10. golden-обновления — только отдельным PR с записью причины и нового replay_crc32
```
