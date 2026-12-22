# perf: mt_sim (Stage 2, T-004 — ZOH-вход FC, ADR-023; после T-006/ADR-024, T-010 и T-014)

> **Актуальные эталоны (T-135, 2026-12-22):** раздел **T-134** в конце файла —
> `hover_fc` `0x3aa251d1f7b2bc05` (4801 хеш), `hover_bf` `0x1de1f2f6b52d129d`;
> `hover` `0x195ddfcff020b547`, `step` `0xd4bd77b9bbf625f1`, `free_fall`
> `0x467187f2a9315499`, `terminal` `0x827490f4ed74694c`, `crash` `0x5e795a66d27d90e8`.
> Разделы T-004/T-010/T-014/T-016/T-092/T-127/T-128/T-130/T-131/T-133/T-146 ниже —
> исторические срезы на дату задачи (в т.ч. хеши `0x848083…`, `0xe722f9…`,
> `0xfc2df4…`, `0x56cdab…` и метрики `T_HOVER=1256`/ARM 2600 не являются текущими).
> Процедура перегенерации golden — ниже и в `docs/handoff/fc_sitl.md` (T-135).

**Дата:** 2026-12-15 (замеры), обновлено 2026-12-16 (T-010 — новый `fc_state_hash`;
T-014 — сценарий `hover_bf` на Betaflight).
**Окружение:** Windows 10 x64, GCC 16.2.0 `-O2` + strict-FP (`mt_deterministic`);
виртуализированное окружение; замеры зависят от нагрузки. Сборка cleanroom: default
(`MT_FC_BACKEND=cleanroom`, замеры T-004/T-006 на `C:\Temp\fpv-build-t004-final`, после merge
T-006 `9f9f21b`; T-010 изменил только канонический хеш, не горячий путь — метрики полёта и
порядок стоимости тика те же). Сборка `hover_bf`: Windows reference-сборка betaflight
(`C:\Temp\fpv-t014-bf-ref`, bf-src + патчи 0001–0019, GCC 16.2.0 strict-FP; CI — Linux
x86_64 CMake).

| Сценарий / контур | Замер | Бюджет C4 | Статус |
|---|---|---|---|
| `mt_sim --headless --replay hover_fc.mtreplay --scenario hover_fc` (480 000 тиков = 60 с, 8k/8k, включая `cp_step` + `fc_step` + `sim_state_hash` каждые 100 тиков + I/O) | 1,104–1,106 с wall/CPU | — | PASS (информативно) |
| `cp_step + fc_step` (сценарий `hover_fc`, серия 480 000 тиков после прогрева 4 000) | 2,210 мкс/тик (1,061 с на 480 000 тиков) | `cp_step` ≤25 + `fc_step` ≤60 | PASS |
| `mt_sim --headless --replay hover_bf.mtreplay --scenario hover_bf` (480 000 тиков = 60 с, 8k/8k, Betaflight 4.5.1 + ICM42688P/INTERNAL + T-015, `sim_state_hash` каждые 100 тиков + I/O) | 1,588–1,618 с wall (3 прогона) | — | PASS (информативно) |
| `cp_step + fc_step` (сценарий `hover_bf`, 480 000 тиков после прогрева 4 000) | 3,244–3,260 мкс/тик (1,557–1,565 с) | `cp_step` ≤25 + `fc_step` ≤60 (85) | PASS |

> Строки `hover_bf` выше (1,588–1,618 с wall и 3,244–3,260 мкс/тик) — **reference-оценка**
> локальной Windows reference-сборки с временным harness вне репозитория (AUDIT-006 A-005);
> воспроизводимый harness и реальные числа CI — в разделе T-016 в конце файла.

**Команда замера:** `C:\Temp\fpv-build-t004-final\mt_sim.exe --headless --replay ... --out
... --scenario hover_fc` (прогоны 1,106 / 1,104 с; повторная генерация реплея/хешей
бит-в-бит совпадает). Средняя стоимость тика `cp_step + fc_step` — временный harness
(`clock()/CLOCKS_PER_SEC`, `mt_sim_fc` + `fc_cleanroom`, RC/датчики как в `hover_fc`,
без хеширования и I/O); при фоновой нагрузке наблюдался разброс до ~3,0 мкс/тик
(ср. AUDIT-004 A-007 о разбросе замеров).

**Сравнение с бюджетом:** суммарный бюджет тика `cp_step` (25 мкс) + `fc_step` (60 мкс)
= 85 мкс; фактически 2,21 мкс/тик (запас ~38×). Для сравнения: Stage 1 `cp_step` —
2,24–2,69 мкс/тик (`docs/perf/core_physics.md`), `fc_step` cleanroom — 0,063 мкс/тик
(`docs/perf/fc_sitl.md`); стоимость интегрированного тика соответствует сумме с
накладными расходами цикла/адаптера.

**Параметры и метрики сценария `hover_fc` (default 5" пресет, seed=1, 480 000 тиков,
исправленный FC T-006/ADR-024):**
- `T_HOVER = 1256` мкс RC (throttle ≈0,256; dshot ≈525–530 в полёте — чуть выше равновесия
  на полной батарее, компенсирует просадку; подобрано по 60-с прогону);
- ARM-задержка AUX1 = 1000 на 2600 тиков (325 мс) — требуется `arm_time_ms` ESC
  (300 мс нулевого газа с валидными кадрами), затем AUX1 = 2000;
- финал 60 с (после ARM): `pos.y = 0,020 м`, `vel.y = -0,893 м/с`, наклон (tilt) `4,24°`,
  `ω_body = (-0,0026, -0,0017, -0,0008) рад/с`, `max|ω| = 0,129 рад/с`,
  `vbat = 24,718 В`, `ibat = 4,184 А`, `soc = 0,943`, диапазон `motor_cmd = 0…0,278`,
  `dshot = 0…569`, `contact_flags = 0`, `respawns = 0`, `nan_count = 0`;
- траектория за 60 с: `y ∈ [-6,089; 17,851] м`, `vy ∈ [-3,639; 1,236] м/с`;
  начальное падение до `-6,09 м`/`-3,64 м/с` — свободное падение в первые 2600 тиков до
  ARM/ESC arming; далее набор высоты до ~18 м и медленный дрейф к стартовой высоте по мере
  просадки батареи (rate-режим без altitude hold, подъём/дрейф допустим);
- полёт управляемый: крашей/respawn нет, углы/угловые скорости не расходятся
  (наклон 4,2° к концу 60 с, `max|ω|=0,129 рад/с`), NaN нет;
- *Историческое (T-010):* финальный хеш `hover_fc` = **`0x84808355567409fc`** (T-010, после включения `arm_lock`/
  `was_armed` и общего префикса `fc_state_hash`; прежний `0x9b70b5bed256498a`); реплей
  `hover_fc.mtreplay` 38 528 Б (SHA-256 `9ba31a19517627a13cb8dcd69516b63950fcf8e9d9bc4a183d88ffe0be7ff658`),
  golden 4801 строка. *Актуально (T-134/T-135): `0x3aa251d1f7b2bc05`, replay SHA-256
  `B5F87A34…E41C`, hashes `1320c31e…e04` (LF); см. раздел T-134.*

**Методика:** один тик — RC-ZOH (`fc_set_rc`) → `cp_step` с `cp_esc_input` из
`fc_out.dshot` предыдущего тика → `fc_sensors` из свежего `cp_state` → `fc_step` ровно
1 раз (внутренний счётчик FC синхронен: 0,1,2…) → хеш `sim_state_hash =
xxHash64(0, [cp_state_hash, fc_state_hash])` каждые 100 тиков. Аллокаций в тике нет.

**Примечание:** при правках `fc_cleanroom`/`fc_state_hash`/`mt_default_desc`/пресетов или
T_HOVER golden `hover_fc` подлежит перегенерации (`mt_sim --gen-replay ... --scenario hover_fc
--ticks 480000 --hash-every 100`), затем повторному снятию `hover_fc.hashes` (`--replay ...
--scenario hover_fc --platform windows-gcc-local`). Так сделано в T-010 (A-003).

**Сценарий `hover_bf` (T-014, desktop Betaflight 4.5.1, default 5" пресет, seed=1,
480 000 тиков = 60 с, `FC_GYRO_ICM42688P`, `FC_IMU_INTERNAL` — полная модель шума/вибраций
T-015, профиль High 8k/8k, OSD/BB off, CRSF 16ch):**
- RC-таймлайн (`mt_sim_fc_fill_rc_bf`): тики `[0; 5200)` (0.650 с) AUX1=1000/throttle=1000
  (RX-линк CRSF 250 Гц, RXLOSS-recovery ~0.5 с, калибровка гироскопа 500 мс); `[5200; 5800)`
  AUX1=2000/throttle=1000 (ARM реальными проверками Betaflight); с тика 5800 throttle=**1242**
  (`T_HOVER`, подобран по 60-с прогону); roll/pitch/yaw=1500; только постоянный RC, ZOH.
- ARM происходит на тике 5249 (0.656 с), далее armed до конца (DISARM/respawn нет).
- Финал 60 с: `pos=(-78.472, 12.068, 96.549) м`, `vel=(-2.779, -0.520, 3.503) м/с`,
  `ω_body=(-0.00113, 0.00150, 0.00127) рад/с`, наклон `2.04°`; диапазон
  `y ∈ [-25.813; 14.155] м`, `vy ∈ [-6.995; 1.419] м/с`, `max|ω|=0.0026 рад/с`,
  `tilt_max=2.04°`; `motor_cmd=0…0.3249` (финал 0.269), `dshot=0…716`,
  `vbat_min=24.382 В`, `vbat=24.717 В`, `ibat_max=56.520 А`, `ibat=4.283 А`, `soc=0.9431`;
  `contact_flags=0`, `nan_count=0`; горизонтальный дрейф (rate-режим без удержания позиции) —
  штатное поведение сценария.
- *Историческое (T-014):* Финальный хеш `hover_bf` = **`0xe722f95daebc40a8`**; реплей `hover_bf.mtreplay` 38 528 Б
  (SHA-256 `dc21ee650be0e51464770be19ae9b05ea0d22886473e499c18aa934711ae6deb`), golden 4801
  строка (SHA-256 `6920562be77d297608e523070386bc9da919ae3be4db9d632b4181712b2b360b`);
  3 повторных прогона бит-в-бит совпадают. *Актуально (T-146/T-134/T-135):
  `0x1de1f2f6b52d129d`, replay SHA-256 `22ee2aa1…5d4c`, hashes `976220e1…1f8` (LF).*
- Перф: `cp_step+fc_step` 3,244–3,260 мкс/тик (запас ~26× к суммарному бюджету 85 мкс),
  время полного 60-с прогона 1,588–1,618 с wall; замер — временный харнесс
  (`clock()/CLOCKS_PER_SEC`, тот же цикл, без хеширования/I/O) и `mt_sim --replay`.
- При правках `fc_betaflight`/`fc_host`/`bf_host`/`fc_vspi`/`mt_sim_fc`/T_HOVER или
  патч-сета golden `hover_bf` перегенерировать: `mt_sim --headless --gen-replay
  tests/replays/hover_bf.mtreplay --scenario hover_bf --ticks 480000 --hash-every 100`, затем
  `--replay tests/replays/hover_bf.mtreplay --out tests/determinism/golden/hover_bf.hashes
  --platform windows-gcc-local --scenario hover_bf` (финальная платформа — CI Linux).

---

## T-016 (AUDIT-006 A-005): воспроизводимый bench-harness и CI-лог `hover_bf` 60 с

**Дата:** 2026-12-16. **Команды:** `bash scripts/bench_betaflight.sh` (configure/build
`MT_FC_BACKEND=betaflight`, `test_fc_sitl_bf_bench`, timed `mt_sim hover_bf`,
`run_determinism.py --scenario hover_bf`) или вручную:
```
./build/linux-bf/mt_sim --headless --replay tests/replays/hover_bf.mtreplay \
  --scenario hover_bf --out /tmp/hover_bf_bench.hashes --platform ci-linux-x86_64
```
**CI-лог** (run `49681719641`, PR #18, `betaflight-desktop`, Linux 7.0.0-1020-azure x86_64,
AMD EPYC 9V74 80-Core Processor, nproc=4, gcc 15.2.0, cmake 4.5.1, Release + strict-FP):
- `BENCH mt_sim hover_bf: 1.599 s wall (480000 ticks, 4801 hashes)` — информативно, без гейта
  по времени (шаг workflow «Bench mt_sim hover_bf 60s (informative wall time)»);
- ctest `det_hover_bf`: Passed 1.64 с (golden совпал, финал `0xe722f95daebc40a8`);
- `test_fc_sitl_bf_bench` (тот же запуск): `fc_step` armed 8k 0.570 / 1.186 / 1.024 / 2.340
  мкс/тик по сценариям (`bf_armed_pid`, `bf_msp_crsf_rpm`, `bf_osd_bb`, `bf_imu_noise`;
  `checks=28 fails=0`), см. `docs/perf/fc_sitl.md`, раздел T-016.
Числа reference-оценки выше (Windows reference, временный harness) не менялись и помечены как
справочные; воспроизводимый harness — `tests/unit/test_fc_sitl_bf_bench.c` +
`scripts/bench_betaflight.sh`.

## T-132 (2026-12-21): golden `hover_fc`/`hover_bf` не менялись

Производственный контур не менялся: T-132 добавил только константы
`FC_PARITY_YAW_LIMIT_RPS/DPS` в `src/fc_sitl/fc_parity.h`, e2e-кейсы высокого
yaw и include-dir теста. Оба сценария используют нейтральный yaw 1500, поэтому
перегенерация не требуется. Доказательство: `det_hover_fc` PASS на прежних
хешах (финаль `0xfc2df44a768b0d4e`, replay SHA-256 `e712c632…`, hashes SHA-256
`878a1a39…`); `hover_bf` локально не пересобирался — submodules
`third_party/betaflight`/`SDL` не инициализированы, BF-сторона не менялась.


## T-133 (2026-12-21): перегенерация golden `hover_fc` (AG/TPA cleanroom)

Причина: BF-точное исправление parity-контроллера cleanroom (`fc_parity.c` —
anti-gravity/TPA обновляются один раз за тик в mixTable по сглаженному
throttle до микшера, как в BF, а не дважды с clamp микшера). Старый golden
фиксировал двойное обновление PT2 AG-фильтра; траектория `hover_fc` меняется
с тика 2700 (ARM на 2600, газ 1256 мкс).

- `mt_sim --headless --gen-replay ... --scenario hover_fc --ticks 480000
  --hash-every 100`: две генерации байт-в-байт совпали, SHA-256
  `320481f8a546de8c1adc304939847aec41b5016433508c749c120077682fa062`,
  финальный хеш `0xd5663d236c58b61a`.
- `mt_sim --headless --replay ... --scenario hover_fc --out
  tests/determinism/golden/hover_fc.hashes --platform windows-gcc-local`:
  три прогона байт-в-байт совпали, SHA-256
  `9cd6bf2e3202777bd729a01b451a5ef7b6a4ddbe6b61057ccf439e2e17bc0493`,
  4801 хеш, финальный хеш `0xd5663d236c58b61a`.
- Прежний golden: финаль `0xfc2df44a768b0d4e`, hashes SHA-256
  `878a1a39…`; первое расхождение — тик 2700.
- `tests/replays/hover_fc.mtreplay` 38 528 Б обновлён только по manifest
  хешей (v2-реплей хранит manifest; заголовок и `sample_count=0` не
  менялись), `replay_crc32` `0x45614f13` → `0xc8e48ed5`.
- `det_hover_fc` PASS (новый хеш), `hover_bf`/`hover_bf.hashes` не менялись
  (`0x3f88c1548340c81e`, PASS), 6/6 determinism PASS.

## T-146 (2026-12-21): перегенерация golden `hover`/`step`/`hover_fc`/`hover_bf`

Причина: исправлено роторное демпфирование yaw в `core_body` (`cb_integrator.c`:
8 → 2 1/с для yaw, roll/pitch 8 1/с без изменений) и yaw I в общем профиле
ADR-040 (80 → 20, `fc_parity.c`/`fc_parity_bf_defaults.h`). Это меняет вращательную
динамику по yaw и контур yaw в `hover_fc`/`hover_bf`; `free_fall`/`terminal`/`crash`
не затронуты (determinism PASS без изменений). Процедура — двойная генерация
(байт-в-байт) + 3 replay (байт-в-байт), платформа golden `windows-gcc-local`:

- `hover` (80 000 тиков, `--hash-every 100`): двойная генерация совпала,
  SHA-256 реплея `3F721BE00392D2CAB7F4EBFB9820C9A593E0E34299E6299E4DFA21DECF7653B4`,
  `replay_crc32=0x56109d78`, 801 хеш; 3 replay совпали, SHA-256 hashes
  `2E2969B5E865DA39FC45B46BE4646D5403E51402F54778B7247DE7323C9F6031`,
  финальный хеш **`0x195ddfcff020b547`** (прежний `0xc2b1b64a484bc894`).
- `step` (32 000 тиков): двойная генерация совпала, SHA-256 реплея
  `75EDE2A01FA16A8EAE1DD447FA2568AB9BDAF55385C2950F4A66C014D15E80E2`,
  `replay_crc32=0x0eda4184`, 321 хеш; 3 replay совпали, SHA-256 hashes
  `6C113651DDB58C5C5F1729DCBD85707E75626CC49F3B878FBF40E51CA287CDA8`,
  финальный хеш **`0xd4bd77b9bbf625f1`** (прежний `0x84944aeb40f35a46`).
- `hover_fc` (480 000 тиков): двойная генерация совпала, SHA-256 реплея
  `5AFE782A878226569D5AE517FCBB7063AC5386723DABA35A34701DD140918458`,
  `replay_crc32=0xf976b8d9`, 4801 хеш; 3 replay совпали, SHA-256 hashes
  `13B88871AA49F4707D8671B9CC911902276DFCF3CA07B16DB119531CA4BDA678`,
  финальный хеш **`0x56cdab8550ae8c52`** (прежний `0xd5663d236c58b61a`;
  первое расхождение со старым golden — тик 2700).
- `hover_bf` (480 000 тиков, betaflight-сборка): двойная генерация совпала,
  SHA-256 реплея `22EE2AA12B506C8A018C488BD09CEFA9554EFF772C8FE112FA00C1061CE05D4C`,
  `replay_crc32=0xd6351666`, 4801 хеш; 3 replay совпали, SHA-256 hashes
  `2B934F57B7A990FF1C7A70D294B1E7BF0214715C2041302C9EE57CAF65E55F96`,
  финальный хеш **`0x1de1f2f6b52d129d`** (прежний `0x3f88c1548340c81e`).
- Проверка: `det_hover`/`det_step`/`det_hover_fc` (cleanroom) и `det_hover_bf`
  (betaflight) PASS; `free_fall`/`terminal`/`crash` PASS на прежних golden.

## T-134 (2026-12-21): единый газ/таймлайн hover, перегенерация `hover_fc`

Причина: приложение/сценарии переведены на единые дефолты ADR-040 для CR и BF —
`MT_SIM_FC_HOVER_THROTTLE_US=1242` (вместо 1256 для `hover_fc` и 1242 для
`hover_bf`) и единый RC-таймлайн `MT_SIM_FC_SCEN_ARM_TICKS=5200` /
`MT_SIM_FC_SCEN_THROTTLE_TICKS=5800` (для `hover_fc` было 2600 и газ без
boot-фазы). 1242 выбран по 60-с прогону при реалистичном IMU/просадке: CR/BF
держат высоту около стартовой (y∈[-23.2; 9.2] / [-24.0; 4.9] м), без
крашей/respawn/NaN; hover-hold parity (чистый сенсор, 10 м) даёт 1234/1235 мкс
(предусловие |Δ|≤3 мкс). Процедура — двойная генерация (байт-в-байт) + 3 replay
(байт-в-байт), платформа `windows-gcc-local`:

- `hover_fc` (480 000 тиков, `--hash-every 100`): двойная генерация совпала,
  SHA-256 реплея `B5F87A34E5F5B2152CD255C8B24064D1ECA40CC7B9B4BF910B3FF91F43C2E41C`,
  `replay_crc32=0xb38c449d`, 4801 хеш; 3 replay совпали, SHA-256 hashes
  `701F4DA843C45C8B525373A7C46904898F9EE79D8E82E5D50E7DF27246355A58`,
  финальный хеш **`0x3aa251d1f7b2bc05`** (прежний `0x56cdab8550ae8c52`;
  первое расхождение — тик 100).
- `hover_bf` (480 000 тиков, betaflight-сборка): штатно перегенерирован и
  бит-в-бит совпал с T-146 — финальный хеш `0x1de1f2f6b52d129d`, SHA-256 реплея
  `22EE2AA12B506C8A018C488BD09CEFA9554EFF772C8FE112FA00C1061CE05D4C`,
  hashes `2B934F57B7A990FF1C7A70D294B1E7BF0214715C2041302C9EE57CAF65E55F96`.
- Проверка: `det_hover_fc` (cleanroom, также WASM Node) и `det_hover_bf`
  (betaflight) PASS; `hover`/`step`/`free_fall`/`terminal`/`crash` не менялись.
- 60-с метрики T-134 (одна и та же пара `mt_sim_fc`+RC для CR/BF, ICM42688P +
  `FC_IMU_INTERNAL`, 1242 мкс): `hover_fc` финал y=-2.86 м, vy=-0.86 м/с,
  y∈[-23.20; 9.20], vy∈[-7.14; 1.51], motor_cmd∈[0; 0.2622], nan=0, respawn=0;
  `hover_bf` финал y=-7.84 м, vy=-0.82 м/с, y∈[-24.0; 4.86], vy∈[-7.12; 1.39],
  motor_cmd∈[0; 0.3249], nan=0, respawn=0.

## T-135 (2026-12-22): сверка golden после T-146/T-134/T-144/T-145 — без перегенерации

Все golden/replays/fixture сверены на текущем коде `task/T-135-parity-freeze`:
перегенерация не требовалась, `det_*` PASS на текущих эталонах. Актуальные финальные
хеши (полные SHA-256 — `docs/handoff/fc_sitl.md`, T-135):
- `hover` `0x195ddfcff020b547` (801 хеш), `step` `0xd4bd77b9bbf625f1` (321),
  `hover_fc` `0x3aa251d1f7b2bc05` (4801), `hover_bf` `0x1de1f2f6b52d129d` (4801),
  `free_fall` `0x467187f2a9315499` (81), `terminal` `0x827490f4ed74694c` (961),
  `crash` `0x5e795a66d27d90e8` (121);
- fixture `tests/fixtures/bf_configurator_e2e_transcript.hex` — LF SHA-256
  `67073ac319d098adc90445bca75f48507c38881522abe776fa30dc7df5009254`, `fc_sitl_bf_msp`
  158/0, повторная `--emit`-эмиссия побайтово совпадает после нормализации CRLF.
- `run_determinism.py`: `hover_fc` (cleanroom `mt_sim`) и `hover_bf` (betaflight
  `mt_sim`) → OK (4801 хеш); `det_hover`, `det_step`, `det_hover_fc`, `det_hover_bf`,
  `det_free_fall`, `det_terminal`, `det_crash` PASS.
- Компаратор CR↔BF: full 58 сценариев — 560 PASS, Level A 0 / Level B 0; fast 16 —
  133 PASS, 0/0 (обе стороны); `flight_control_e2e` 215/0 в CR и BF; cleanroom
  `ctest -LE slow` 66 (65 PASS + 1 SKIP), slow 4 (3 PASS + 1 SKIP); betaflight
  `ctest -LE "slow|level"` 72 (70 PASS + 2 SKIP); гейты `check_deps/flags/symbols/
  mojibake`, `py_compile`, `git diff --check` PASS. CI в GitHub не проверялся по
  указанию PO (один прогон после T-144/T-145/T-135).
