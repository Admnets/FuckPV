# STATUS.md — доска оркестратора

**Дата:** 2026-12-21. **Этап:** **Stage 3 «Рендер и уровни» — ЗАКРЫТ; техдолг перед Stage 4 закрыт** (T-055…T-064, T-066; ADR-030/ADR-031; `main` `6a13ea5`) (2026-12-17; повторный аудит
`AUDIT-008-stage3-reaudit.md` — PASS WITH FINDINGS, BLOCKER/MAJOR нет; `AUDIT-007a`/`AUDIT-007b`
закрыты: A-001 fixed-verified после T-047; задачи T-038…T-052 выполнены; 60 FPS — RX 550 + NO_POST,
waiver PO, полный кадр — Stage 4). **Stage 2 «FC SITL» — ЗАКРЫТ** (2026-12-16; `AUDIT-006` PR #17,
`4211e76`: PASS WITH FINDINGS, BLOCKER/MAJOR нет, заключение — Stage 2 может быть закрыт;
`ADR-026`; carry-over T-016…T-018 закрыт — PR #18–#20, ADR-027). Web-часть закрыта (T-003/T-004/T-006),
CI активирована (T-007, 4 платформы + desktop workflow). **T-008 слит**: реальный цикл Betaflight
4.5.1 в `fc_step` 8 кГц (scheduler/PID/mixer/ARM/RC/MSP RX, патч-сет 0001–0007, виртуальные
SITL gyro/acc; `betaflight-desktop` CI зелёный, ctest 16/16, smoke 100 проверок). **T-009 слит**
(Stage 3, срез 1): детерминированный компилятор/валидатор `.mtlvl` (`tools/mtlvl_build.py`) и
CPU-загрузчик/валидатор в `render_retro` без GL; default ctest 18/18 на 4 платформах.
**AUDIT-005** (промежуточный, PR #8): PASS WITH FINDINGS, BLOCKER/MAJOR нет; MINOR A-001…A-007,
A-012 исправлены в **T-010** (PR #11, merged `ad78d57`): счётчик/порог инструкций и расширенный
libm-контроль `check_symbols`, самотест `check_symbols_selftest`, покрытие `src/render` гейтами,
`fc_state_hash` с `arm_lock/was_armed` (hover_fc перегенерирован, финал `0x84808355567409FC`),
полный лицензионный пакет, lrintf-шим, betaflight workflow push/SHA, актуализация handoff/README.
Default ctest 19/19 (stub 18/18); CI 4 платформы + betaflight — зелёные. **T-011 слит**
(PR #12, `d091c1c`): vSPI + регистровые модели ICM42688P/BMI270, реальные драйверы Betaflight
(`accgyro_spi_icm426xx/bmi270`, `bus`), калибровка FRD→BF (accel в покое (0,0,+9.80665)),
`fc_sitl_bf_vspi` 136 проверок; `betaflight-desktop` ctest 20/20, check_flags 87, check_symbols
7 библиотек. **T-012 слит** (PR #13, `ecd5a85`): OSD MAX7456 на vSPI (реальные `osd.c`/`osd_elements`/
`displayport_max7456`/`max7456`, кадр 30×16, шрифт-заглушка), W25Q128+flashfs+Blackbox `.bbl`
(заголовок/данные/seek/erase), `fc_osd_*`/`fc_blackbox_*`, синхронизация `sensor_sign_*`;
`fc_sitl_bf_osd_bb` 149 проверок. **T-013 слит** (PR #14, `e51f552`): MSP/CLI/Configurator-
протокол (`diff all` 1313 Б, API 1.46), CRSF RX (UART2 420000, 16×11 бит + CRC8), eRPM/DShot-
телеметрия через GCR/CRC + RPM-фильтр (`motor_rpm = eRPM/pole_pairs`), `fc_sitl_bf_msp` 120
проверок; `betaflight-desktop` ctest 22/22, check_flags 128, check_symbols 7 библиотек/86172
инструкции; `fc_step` 1,24–1,25 мкс/тик. **T-015 слит** (PR #15, `4829a25`): полная
детерминированная модель IMU-шума/вибраций Betaflight (`bf_imu_model.c`, патч 0018: ARW, OU
bias instability, temp drift, scale/misalignment, моторные гармоники 1x/2x/blade-pass,
3 резонанса рамы, broadband, accel noise/vibration, AAF/UI, квантование; 7 RNG-потоков;
`fc_sitl_bf_imu_noise` 109 проверок; `fc_step` 2,27–2,28 мкс/тик). **T-014 слит** (PR #16,
`6276f7e`): детерминированный 60-с сценарий `hover_bf` на Betaflight в `mt_sim` (480 000
тиков, 8k/8k, ICM42688P + `FC_IMU_INTERNAL`, RC-ZOH таймлайн, T_HOVER=1242, golden
`hover_bf.hashes`, финал `0xE722F95DAEBC40A8`; 60-с полёт без крашей/respawn/NaN, tilt 2,04°;
`det_hover_bf` в betaflight-ctest 24/24; `cp_step+fc_step` 3,25 мкс/тик; патч 0019 — yaw PID
20/20 в host-HAL, `ADR-026`). **AUDIT-006** (PR #17, `4211e76`): PASS WITH FINDINGS,
BLOCKER/MAJOR нет — **Stage 2 закрыт**; carry-over `ADR-026` закрыт: **T-016** (PR #18, `5a9abf6`:
bench-harness, протокольный e2e Configurator, доки), **T-018** (PR #19, `efc12b7`: MSP DisplayPort,
оригинальный OSD-шрифт MIT, W25Q capacity, детерминизм `H Firmware date`), **T-017** (PR #20,
`84f5861`: Windows clang-cl + lld-link, `scripts/betaflight_patchset.py`/`coff_rename_sections.py`,
патч 0021, job `betaflight-windows`, ADR-027, D-17). Ручной GUI e2e Configurator/Blackbox Explorer
выполнен 2026-12-17 (T-054/PR #55; `AUDIT-006` A-001 fixed-verified; доказательства —
`docs/handoff/evidence/AUDIT-006-A-001/`). Stage 1 «Ядро симуляции» **закрыт** (`AUDIT-004-stage1` —
PASS WITH FINDINGS). Пресеты — JSON-загрузчик (T-002, PR #2).

**Ветка `deepseek` принята и слита в `main`** (2026-12-21, merge `7e42eba`): T-119 (батчинг UI/меню ≤250 DC), T-121 (CPU bando ≤3–4 мс, OBB AABB broadphase, `--profile-cpu`), T-139 (бывш. локальный `T-001-deepseek`: фикс сборки CI после волны T-119+T-121). CI на `deepseek` перед слиянием зелёный (`ci` run 50662736532, `betaflight-desktop` run 50662740027); CI на `main` после слияния — success (`ci` run 50699905062, `betaflight-desktop` run 50699905067). Локальный ID `T-001-deepseek` → глобальный **T-139** (см. журнал `L-164`/`L-165`).

**Ветка `hy4-p0-parity` принята и слита в `main`** (2026-12-21, merge `56f54ce`): паритет FC T-126…T-131 (IMU-семантика и калибровка, RC-smoothing BF, RC-центр/газ, ADR-040 профиль паритета, cleanroom-паритет, BF host-HAL), T-138 (детекторы LLM-артефактов в `check_mojibake`); AUDIT-001-hy4-p0-parity (FAIL) → находки A-001…A-007 закрыты исправлением `8f67e49` (pitch I 84, дедупликация ID журнала, документация), ревью main-оркестратора подтвердило закрытие. Соответствие локальных ID: `T-125-hy4-p0-parity` → T-125, `T-126-hy4-p0-parity`…`T-131-hy4-p0-parity` → T-126…T-131, `T-138-hy4-p0-parity` → T-138; `T-001-hy4-p0-parity` — дубль T-140 (best-of-3 perf-gate). CI на `hy4-p0-parity` перед слиянием зелёный (`ci` run 50724305429, `betaflight-desktop` run 50724308940, commit `ea07a2b`; после — только docs `eb66696`); CI на `main` после слияния — success (`ci` run 50726176862, `betaflight-desktop` run 50726176931). См. журнал `L-170`/`L-172`.

**Ветка `hy4-parity` принята и слита в `main`** (2026-12-21, merge `65ba19b`, ветка `3d2eb4c`): паритет FC T-132 (общий предел yaw 3.6 рад/с по решению PO, e2e высокого yaw) и T-133 (e2e-набор `flight_control_parity` CR↔BF, Acro, air mode off в BF, компаратор Level A/B, критерии варианта A по PO); golden `hover_fc` перегенерирован по ADR-040 §6 (`0xd5663d236c58b61a`), `hover_bf` не менялся (`0x3f88c1548340c81e`); локальные гейты на объединённом дереве: cleanroom ctest 64/64, betaflight ctest 70/70, компаратор full 58 сценариев 536 PASS Level A 0 / Level B 0 (обе стороны), `det_hover_fc`/`det_hover_bf` PASS. CI на `main` после слияния — success (`ci` run 50799401291, `betaflight-desktop` run 50799401364). Соответствие локальных ID: `T-132-hy4-parity` → T-132, `T-133-hy4-parity` → T-133. См. журнал `L-181`/`L-182`.

**Ветка `hy4-audits` принята и слита в `main`** (2026-12-21, merge `ecde831`): независимые аудиты `AUDIT-001-graphics-opt-hy4-audits` и `AUDIT-002-fc-bf-parity-hy4-audits` — оба PASS WITH FINDINGS, BLOCKER/MAJOR нет; открытые находки (графика: A-001/A-002 MINOR, A-003/A-004/A-005 INFO; паритет: A-002 MINOR, A-003/A-004 INFO, A-001 исправлен строкой T-132) подлежат закрытию до AUDIT-010; CI по указанию PO пока не чинится. См. журнал `L-185`.

**Процесс:** журнал действий — `docs/ORCHESTRATOR_LOG.md` (последние записи `L-016..L-199` плюс `L-001-hy4-audits..L-003-hy4-audits`, включая `L-*-deepseek`, `L-*-hy4-p0-parity`, `L-*-hy4-parity` и `L-*-hy4-audits`); политика выбора модели/reasoning — `docs/ORCHESTRATOR.md` §13; независимый аудитор — `docs/AUDITOR.md`, отчёты в `docs/audit/` (`AUDIT-001-hy4-p0-parity.md` — FAIL, находки A-001…A-007 закрыты в `8f67e49` и повторно подтверждены в `AUDIT-002-fc-bf-parity-hy4-audits.md`; новые отчёты ветки `hy4-audits`: `AUDIT-001-graphics-opt-hy4-audits.md` и `AUDIT-002-fc-bf-parity-hy4-audits.md` — оба PASS WITH FINDINGS; впереди `AUDIT-010`).

## Гейты Stage 1 (ядро симуляции)

| Гейт | Статус | Детали |
|---|---|---|
| Сборка/тесты Windows GCC 16.2.0 strict-FP | PASS | `ctest` 13/13: `det_math_gate`, `core_math_extra`, `core_body_unit`, `core_powertrain_unit`, `core_physics_unit`, `core_physics_refs`, `replay_v1_v2`, `headers_compile`, `determinism_free_fall`, `det_hover`, `det_step`, `det_terminal`, `det_crash` |
| Сборка/тесты WASM Emscripten 7.0.5 + Node 24.19.0 | PASS | `ctest` 13/13; все 5 сценариев совпали с golden, снятым на Windows |
| 5 эталонных реплеев `determinism_gate` | PASS | `free_fall`, `hover`, `step`, `terminal`, `crash` (финальные хеши: `0x467187F2A9315499`, `0x196BAC32AA1FB0D7`*, `0xA5BF636C4C12A905`*, `0x827490F4ED74694C`, `0x13D35A801ADD297D`; * перегенерированы в T-006 после канона `spin_dir`, ADR-024) |
| Физические эталоны (висение ±2 %, NaN-тест) | PASS | hover: тяга −0,047 % от mg, |vy|max 0,020 м/с; terminal −0,039 % от аналитики; crash 8,04 Дж > 6 Дж; NaN/стресс 50k — 0; см. `docs/perf/core_physics.md` |
| Производительность (бюджет тика ≤25 мкс) | PASS | `cp_step` 2,24–2,69 мкс/тик (Windows; под нагрузкой до 3,76 по замеру аудитора), 2,45–2,51 (WASM); `cb_step` 0,95; `pt_step` 1,06–1,22 мкс/тик. Жёсткий бюджет C4 ≤25 мкс/тик соблюдён с запасом ≥6×; ориентир research 0,95–2,27 мкс/тик превышен незначительно (принято, AUDIT-004 A-002) |
| `check_deps.py` | PASS | 14 модулей (вкл. `core_body`, `core_powertrain`, `core_physics`), граф ацикличен |
| `check_flags.py` | PASS | Windows gcc: 14 файлов; WASM emcc: 14 файлов (`--wasm`) |
| `check_symbols.py` | PASS (Windows и WASM) | Windows: 5 библиотек; WASM: 5 библиотек, дизассемблер-проверка с `wasm-objdump` (wabt; в CI — пакет wabt 1.0.36 из apt, см. D-01/D-03) — 0 нарушений (AUDIT-004 A-004) |
| Linux x86_64 / Linux ARM64 / WASM / Windows MSVC | PASS (CI, T-007) | `.github/workflows/ci.yml`: `linux-x64`, `linux-arm64` (QEMU), `wasm-node` (Emscripten 7.0.5, Node 24, wabt), `windows-msvc` (cl) — `ctest` 16/16 и гейты `check_deps/flags/symbols`; golden совпали на всех платформах (вкл. `det_hover_fc` на WASM/ARM64). `windows-clang-cl` — активирован для betaflight-сборки в T-017 (job `betaflight-windows`, ADR-027); cleanroom-clang-cl не активирован (опционально) |
| `core_math` golden 13/13 | PASS | без изменений с Stage 0 |
| Независимый аудит Stage 1 | PASS WITH FINDINGS | `AUDIT-004-stage1.md` (T3, read-only): BLOCKER/MAJOR нет; MINOR A-001 (маппинг turbulence_sigma в ADR-020/комментарии), A-002 (трактовка перф-ориентира), A-003 (README Stage 0→1) исправлены; INFO A-004..A-010 учтены |

## Сделано на Stage 1
- `core_body` (`src/core/body/`): 6-DoF, аэро, BVH/CCD, коллизии, триггеры, crash/respawn, канон-хеш;
- `core_powertrain` (`src/core/powertrain/`): батарея 2-RC, Bluejay ESC FSM, BLDC, пропеллер,
  кодеки DShot/GCR/eRPM/EDT, `pt_world`/`pt_hash`; исправлены sign torque и carry-dither (ADR-020);
- `core_physics` (`src/core/physics/cp_world.c`): реальный фасад, стаб `cp_stub.c` удалён,
  `cp_state_hash` по канону determinism_spec §4.2 (ADR-020);
- `src/app/mt_default_desc.c` + сценарии `mt_sim`: `free_fall/hover/step/terminal/crash`;
- пресеты `presets/drone_{3_cinewhoop,5_freestyle,7_longrange}.json` (JSON валиден; загрузчик — далее);
- `docs/perf/{core_body,core_powertrain,core_physics}.md`, handoff-файлы модулей обновлены.

## Сделано на Stage 2
- **T-003 (PR #3, merged `8f3543b`)** — clean-room FC для web (ADR-021) в `src/fc_sitl/fc_cleanroom.c`:
  rate PID + feedforward + фильтры (biquad LPF гироскопа, PT1 LPF D-терма), ARM/DISARM по AUX1
  (гистерезис), газ/idle, микшер quad X, `dshot`/`motor_rpm`, детерминированный `fc_step` 8 кГц
  с делителем 2/4/8 кГц, `fc_state_hash` (xxHash64, MSP/Configurator исключён), санитизация
  NaN/Inf входов; MSP/CLI/Blackbox/OSD — безопасные заглушки по ограничениям web.
  Сборка: `-DMT_FC_BACKEND=cleanroom` (по умолчанию `stub`); тест `fc_sitl_unit`
  (`tests/unit/test_fc_sitl.c`, 227 проверок на cleanroom).
  Гейты: stub и cleanroom `ctest` 15/15 PASS; `check_deps` OK (14 модулей); `check_flags` OK
  (14/15 файлов); `check_symbols` OK (5 библиотек); `fc_step` 0,065 мкс/тик (бюджет 60, см.
  `docs/perf/fc_sitl.md`). WASM/`--wasm`-гейты — PENDING (окружение).
  Открытые вопросы T-003: PID-гейны/частоты фильтров фиксированы константами (в `fc_config` нет
  полей — только через отдельный ADR); `fc_outputs.loop_rate_hz` трактуется в кГц (тип uint8_t).
- **T-006 (PR #5, merged `9f9f21b`)** — канон осей/моторов FRD (ADR-024): микшер `fc_cleanroom`
  исправлен на порядок FR,RL,FL,RR (`FR=thr-r+p+y`, `RL=thr+r-p+y`, `FL=thr+r+p-y`, `RR=thr-r-p-y`);
  `spin_dir={+1,+1,-1,-1}` в пресетах и `mt_default_desc.c`; валидация невырожденности `spin_dir`
  в `mt_preset.c`; физические тесты микшера (`test_fc_sitl` 247 проверок). Перегенерированы
  `tests/replays/{hover,step}.mtreplay` и `golden/{hover,step}.hashes` (hover final
  `0x196BAC32AA1FB0D7`, step final `0xA5BF636C4C12A905`; free_fall/terminal/crash не изменены).
  Гейты: stub и cleanroom `ctest` 15/15 PASS (на ветке до T-004), check_* PASS.
- **T-004 (PR #4, merged `1ddf23f`)** — интеграция clean-room FC в `mt_sim` по ADR-023:
  `src/app/mt_sim_fc.c/.h` (конфиг FC, RC-ZOH, сенсоры из `cp_state`, `sim_state_hash =
  xxHash64([cp_state_hash, fc_state_hash])`), порядок тика RC-ZOH → `cp_step` (DShot FC(T−1)) →
  сенсоры → `fc_step` 8 кГц → хеш; сценарий `hover_fc` (480 000 тиков = 60 с, 8k/8k,
  `FC_IMU_INTERNAL`, OSD/BB off); `MT_FC_BACKEND` по умолчанию `cleanroom`; ctest `det_hover_fc`
  (default 16/16, stub 15/15); `tests/replays/hover_fc.mtreplay` + `golden/hover_fc.hashes`
  (финальный хеш `0x9B70B5BED256498A`, перегенерированы после T-006). 60-с полёт управляемый:
  без крашей/respawn/NaN, финал `y=0,020 м`, `vy=-0,893 м/с`, наклон 4,24°, dshot 0…569,
  vbat 24,718 В; `cp_step+fc_step` 2,21 мкс/тик, прогон 60 с — 1,1 с (`docs/perf/mt_sim.md`).
  WASM-гейт `hover_fc` — PENDING (окружение).
- **T-007 (PR #6, merged `ee961fc`)** — активирована CI-матрица `.github/workflows/ci.yml`:
  `linux-x64`, `linux-arm64` (cross GCC + QEMU user), `wasm-node` (Emscripten 7.0.5 + Node 24 +
  wabt `wasm-objdump`), `windows-msvc` (cl 14.52); `ctest` 16/16 и `check_deps`/`check_flags`/
  `check_symbols` PASS, артефакты hash-логов; золеные совпали на всех платформах (включая
  WASM `det_hover_fc`). Попутно исправлены Linux `-Werror` в тестах, WASM-дизасм в
  `check_symbols.py` (был ложно-зелёным), ARM64 `fmov` GPR↔FPR, бюджеты под QEMU (`MT_EMULATED=1`).
  Прогон: `49542767242` (на PR #7 после merge main) — success, все 4 джоба.
- **T-005 (PR #7, merged `0463030`)** — первый срез desktop-пути (ADR-025): submodule
  `third_party/betaflight` на теге 4.5.1 (`77d01ba3b76a22909d5f09cb0628820141f95eaa`); патч-сет
  `src/fc_sitl/patches/0001-sitl-single-thread-virtual-clock.patch` (single-thread, без
  `SIMULATOR_MULTITHREAD`, `FC_SITL_VIRTUAL_CLOCK`, `USE_IMU_CALC`); host-HAL `src/fc_sitl/bf_host/`
  (виртуальные часы от тика, PG-границы, `lrintf`-шим), фасад `src/fc_sitl/fc_betaflight.c`
  (все символы `fc_sitl.h`, безопасное детерминированное поведение; реальный цикл Betaflight не
  запущен); CMake `-DMT_FC_BACKEND=betaflight` (только Linux x86_64, default остаётся `cleanroom`);
  `fc_sitl_bf` из 16 реальных исходников Betaflight 4.5.1 + шимы; `test_fc_sitl_bf_smoke` (77 проверок);
  `.github/workflows/betaflight.yml` (Linux x86_64) — success `49542767271`: ctest 16/16,
  `check_deps` OK, `check_flags` OK (34 файла), `check_symbols` OK (6 библиотек, linux);
  LICENSES/README и SOURCE_OFFER обновлены (GPL-3.0-or-later, submodule, патч-сет).
- **T-008 (PR #10, merged `d60483b`)** — desktop Betaflight, срез 2: реальный цикл Betaflight
  4.5.1 в `fc_step` 8 кГц. Патч-сет `src/fc_sitl/patches/0002…0007` (target.h control-slice,
  PG-секции, serial host-HAL, scheduler virtual quantum, battery host injection, `fc_host.c`):
  инициализация BF (BG-конфиг BOXARM на AUX1, QUADX, PID/mixer, sensorsAutodetect c виртуальными
  SITL gyro/acc, MSP RX), реальный `scheduler()` с `taskGyroSample`/`taskFiltering`/`taskMainPidLoop`
  (`processRcCommand` → `pidController` → `mixTable` → `writeMotors`), ARM/DISARM средствами BF,
  маппинг моторов BF→контракт (`{1,2,3,0}`), FRD→BF через `board.sensor_rot/sign`, `fc_state_hash`
  по контрактным выходам + реальному состоянию BF (PWM/mix/PID/RC/gyroADCf/armed). CI:
  `betaflight-desktop` до `49600541697` success (ctest 16/16, smoke 100/100, check_deps OK,
  check_flags OK 76 файлов, check_symbols OK 6 библиотек); `ci` run `49600541712` success (4 джоба).
  Отклонения — D-10.
- **T-015 (PR #15, merged `4829a25`)** — desktop Betaflight, полная детерминированная модель
  IMU-шума/вибраций: `src/fc_sitl/bf_host/bf_imu_model.c` (631 строка) + патч
  `0018-fc-vspi-imu-noise.patch`. Режимы `FC_GYRO_IDEAL` (без шума) / `FC_IMU_EXTERNAL`
  (значения как есть + квантование/насыщение) / `FC_IMU_INTERNAL` (истина + модель): гироскоп
  `M·x` misalignment, turn-on bias + temp drift, OU bias instability (`gyro_bias_tau_s`),
  ARW (`σ=N·√(ODR/2)`), моторные гармоники 1x/2x/blade-pass (4 мотора × 3, `blade_count`,
  `imbalance`, частоты из `esc_erpm`/`motor_cmd`), 3 RBJ-bandpass резонанса рамы
  (`frame_resonance_hz/q/coupling_dps`), broadband; акселерометр noise/bias/scale/accel
  vibration; scale ppm, AAF Butterworth 2-го порядка, UI-фильтр (гиро), quantize/clamp ±FSR,
  `FC_STATUS_GYRO_OVERFLOW`; 7 `mt_rng`-потоков (SplitMix64+xoshiro256**) от `master_seed`,
  416 Б состояния модели в `fc_state_hash`. Тест `fc_sitl_bf_imu_noise` (109 проверок). CI:
  `betaflight-desktop` run 49641751146 success (ctest 23/23, check_flags 129, check_symbols
  7/88331, `fc_step` 2,27–2,28 мкс/тик); `ci` run 49641751077 success (4 джоба, 19/19);
  cleanroom `hover_fc` golden не изменён. Упрощения — D-15.
- **T-014 (PR #16, merged `6276f7e`)** — desktop Betaflight, срез 6: сценарий `hover_bf` в
  `mt_sim` (только betaflight-сборка). 480 000 тиков = 60 с, 8k/8k, порядок тика ADR-023,
  `mt_sim_fc_default_config` + `gyro_model=FC_GYRO_ICM42688P`, `imu_mode=FC_IMU_INTERNAL`
  (модель T-015), OSD/BB off, CRSF. RC-ZOH таймлайн: `[0;5200)` AUX1=1000/throttle=1000
  (0,65 с — RX/ESC/BF init), `[5200;5800)` AUX1=2000/throttle=1000 (ARM на тике 5249), с тика
  5800 AUX1=2000/throttle=`T_HOVER=1242`. Патч `0019-host-hal-sitl-yaw-pid.patch`: yaw PID
  `P=I=20` в host-HAL вместо дефолтных BF 45/80 (иначе автоколебания из-за момента
  сопротивления пропеллеров в физике). Golden `tests/replays/hover_bf.mtreplay` (38 528 Б,
  SHA-256 `dc21ee65…`) и `tests/determinism/golden/hover_bf.hashes` (4801 строка, SHA-256
  `6920562b…`), финал **`0xE722F95DAEBC40A8`**; генерация ×2 и replay ×3 бит-в-бит, манифест
  проходит. 60-с полёт: `contact_flags=0`, respawn=0, `nan_count=0`, наклон 2,04°, финал
  `pos=(-78.47, 12.07, 96.55) м`, `vel=(-2.78, -0.52, 3.50) м/с`, `ω≈1e-3 рад/с`, высота
  `y∈[-25.8; 14.2] м`, `vy∈[-7.0; 1.42] м/с`, `motor_cmd 0…0.325`, `dshot 0…716`,
  `vbat 24.717 В` (min 24.382), `ibat 4.28 А` (max 56.5), `soc 0.943`. Перф: `cp_step+fc_step`
  3,244–3,260 мкс/тик, 60-с прогон 1,59–1,62 с. CI: `betaflight-desktop` run 49646708318
  success (ctest 24/24, `det_hover_bf` PASS, check_flags 129, check_symbols 7/88333); `ci` run
  49646708404 success (4 джоба, 19/19). Отклонения — D-15.
- **T-012 (PR #13, merged `ecd5a85`)** — desktop Betaflight, срез 4: патчи `0013…0015`.
  OSD MAX7456 на vSPI (NVM/VRAM, `DMAH/DMAL/DMDI`, `CMAH/…`, `STAT`, `OSDBL`; реальные
  `osd.c`/`osd_elements.c`/`osd_warnings.c`/`displayport_max7456.c`/`max7456.c`; в полёте BF
  рисует `AIR`, `22.2V`, `00:23`, RSSI, предупреждения; `fc_osd_frame` 30×16, `seq`/blink 2 Гц,
  PAL/LOS/INVERT; `MSP_DP` — пустой кадр; шрифт — детерминированные нули 13824 Б (R-12),
  `fc_osd_upload_glyph` пишет в буфер и NVM). W25Q128 16 МиБ на vSPI (JEDEC `0xEF4018`, page
  program/sector erase) + реальные `flash.c`/`flash_m25p16.c`/`flash_w25m.c`/`flashfs.c`/
  `blackbox*.c`; `fc_blackbox_*` API, `bb_chunk/bb_len/bb_bytes_written/bb_log_number`;
  `.bbl` — настоящий Betaflight 4.5.1 (`H Product:Blackbox flight data recorder…`); синхронизация
  `sensor_sign_*` в `mt_sim_fc_default_config` (gyro `{+1,-1,-1}`, acc `{+1,-1,+1}`); тест
  `fc_sitl_bf_osd_bb` 149 проверок. CI: `betaflight-desktop` run 49624622935 success (ctest
  21/21, smoke 126, check_flags 110, check_symbols 7/67288); `ci` run 49624622833 success
  (4 джоба, 19/19). Отклонения — D-14.
- **T-013 (PR #14, merged `e51f552`)** — desktop Betaflight, срез 5: патчи `0016`/`0017`.
  Виртуальный VCP + реальные `msp.c`/`msp_serial.c`/`cli.c`/`settings.c`: MSP API 1.46, `BTFL`/
  4.5.1/`SITL`, CLI (`version`, `status`, `get`, `mixer`, `diff all` — реальный вывод 1313 Б:
  `board_name`, `feature`, `serial`, `aux`, `profile`, `rateprofile`, `save`), повторное
  подключение, MSP не входит в `fc_state_hash`. CRSF RX: реальные `rx/rx.c` + `rx/crsf.c`, UART2
  420000, кадр `0xC8`/`0x16` 16×11 бит + CRC8 DVB-S2, ARM/AUX/газ/оси по ADR-024, битый CRC
  игнорируется. eRPM/DShot-телеметрия: виртуальный ESC → GCR/CRC-кодек → `dshotTelemetryState`
  → реальные `updateDshotTelemetry()`/`rpm_filter.c`/`getDshotRpm()`, `motor_rpm = eRPM/pole_pairs`,
  телеметрия в `fc_state_hash`. Тест `fc_sitl_bf_msp` 120 проверок. CI: `betaflight-desktop`
  run 49637717460 success (ctest 22/22, smoke 126, check_deps OK, check_flags 128, check_symbols
  7/86172); `ci` run 49637717416 success (4 джоба, 19/19); `fc_step` 1,24–1,25 мкс/тик (MSP/CRSF/
  DShot/RPM, armed 8k, бюджет 60). Отклонения — D-14.
- **T-011 (PR #12, merged `d091c1c`)** — desktop Betaflight, срез 3: vSPI + ICM42688P/BMI270.
  Патчи `0008…0012` (`target-spi-imu`, `atomic-virtual-clock`, `nvic-spi-detect`, `fc-vspi`
  (1016 строк: `drivers/bus_spi.h`, выбор устройства по bus/CS, регистры/burst, IO/EXTI/SPI-заглушки),
  `host-hal-vspi`); модели регистров ICM-42688P (`WHO_AM_I 0x47`, банки 0x76, PWR/CONF, AAF,
  INT, data 0x1F..0x2A BE) и BMI270 (`CHIP_ID 0x24`, INIT_DATA 328 Б, CONF/RANGE, CMD/PWR,
  16-битный протокол + dummy, data 0x0C..0x17 LE); подключены реальные драйверы Betaflight
  (`accgyro_spi_icm426xx.c`, `accgyro_spi_bmi270.c`, `accgyro_mpu.c`, `bus.c`,
  `bmi270_maximum_fifo.c`), `USE_VIRTUAL_GYRO/ACC` отключены; выбор чипа по `cfg->gyro_model`
  (`IDEAL`→ICM42688P без шума, `ICM42688P`, `BMI270`); `fc_step` крутит реальный цикл BF с
  gyro/acc из vSPI-регистров; калибровка FRD→BF: `rot=I`, gyro `{+1,-1,-1}`, accel `{+1,-1,+1}`
  (покой → `(0,0,+2048)` = `+9.80665 м/с²`, attitude roll/pitch проверены); тест
  `fc_sitl_bf_vspi` (136 проверок) + smoke 126. CI: `betaflight-desktop` run `49612196271`
  success (ctest 20/20, check_deps OK, check_flags OK 87 файлов, check_symbols OK 7 библиотек,
  52394 инструкции); `ci` run `49612196286` success (4 джоба, 19/19). Замер `fc_step` (ref,
  armed 8k): IDEAL 0,690 / ICM42688P 0,695 / BMI270 0,690 мкс/тик. Отклонения — D-13.
- **T-009 (PR #9, merged `97c220b`)** — Stage 3, срез 1: формат `.mtlvl`. `tools/mtlvl_build.py`
  (+`mtlvl_hash.py`, `mtlvl_schema.py`, stdlib): `validate`/`compile`/`info`/`check-source`,
  канонический JSON, детерминированный `.mtlvl` (16 секций для grid-примера, 3 хеша + `source_hash`);
  `src/render/` (модуль `render_retro`): CPU-загрузчик/валидатор без GL (`rr_level_load/free/info_get`,
  `rr_level_raycast`, `rr_level_overlap_sphere`, `rr_last_error`, `rr_status_string`), GL-заглушки;
  тесты `mtlvl_unit` + `mtool_mtlvl`, фикстуры `tests/fixtures/mtlvl/example_level.{json,mtlvl}`;
  default ctest 18/18 (stub 17/17) на Windows GCC и в CI (`ci` run 49601926843: linux-x64, arm64,
  wasm-node, windows-msvc; `betaflight-desktop` 49601926826). Отклонения — D-11.
- **AUDIT-005 (PR #8, merged `adb5c78`)** — независимый read-only аудит Stage 2 (`docs/audit/
  AUDIT-005-stage2-interim.md`, коммит `f1ffbde`): **PASS WITH FINDINGS**, BLOCKER/MAJOR нет;
  подтверждены web-FC, CI-матрица, T-005-срез, D-01…D-09; MINOR A-001 (нет счётчика инструкций
  WASM в check_symbols + ссылку в STATUS обновить), A-002 (неполный список libm), A-003 (cleanroom
  hash без arm_lock/was_armed), A-004 (устаревшие handoff/README), A-005 (лицензионный пакет до
  релиза), A-006 (единицы host-HAL/диапазон lrintf-шима), A-007 (betaflight workflow без push/SHA-
  проверки, пиннинг actions), A-008 (отсутствует L-026 — сделано в L-026), INFO A-009…A-012.
  Исправления — T-010.

## Сделано на Stage 3
- **T-009 (PR #9, merged `97c220b`)** — см. описание выше (`.mtlvl` компилятор + CPU-загрузчик).
- **T-020 (PR #22, merged `855e4c5`)** — Stage 3, срез 2: шейдерный конвейер `render_retro` —
  `shaders/src/*.glsl` (12 программ, 25 вариантов: 4 референсных исходника из research + 8 новых),
  `tools/shader_gen.py` (stdlib Python: include-раскрытие, мини-препроцессор, GLSL 120 / ES 100,
  FNV-1a64, 50 C-заголовков + `shader_manifest.json`, детерминизм два прогона байт-в-байт),
  `shader_gen_test` (742 проверки); cleanroom ctest 20/20, stub 19/19; `check_*` PASS;
  `glslangValidator`/GL/ANGLE локально отсутствуют — валидация GLSL структурная (D-19).
- **T-021 (PR #23, merged `ac13419`)** — Stage 3, срез 3: `mtool preview` — детерминированное
  PNG-превью без GPU (`map`/`top`, `level.json` и `.mtlvl`, overlays, отчёт `mt_output-1.0`,
  собственный stdlib PNG-энкодер и 5×7 шрифт); `mtool_preview_test` 129/129; cleanroom ctest
  21/21, stub 20/20; `python tools/mtool.py preview tests/fixtures/mtlvl/example_level.json
  --out map.png --renderer map` → PNG 640×360; D-20.
- **T-022 (PR #24, merged `8b1133d`)** — Stage 3, срез 4: расширены проверки валидатора
  `tools/mtlvl_schema.py` — G6, G8, G9, V-11, V-12, V-20, V-21, V-37, V-39 по доступным JSON/
  коллайдерам/nav; `mtool_mtlvl` 90/90, compile/хеши фикстуры не изменились; V-20 warning на
  `example_level.json` (CP2→CP3 × `col_warehouse_02`) зафиксирован; D-21.
- **T-023 (PR #25, merged `56a7344`)** — Stage 3, срез 5: рантайм шейдеров `render_retro`:
  `tools/shader_gen.py` 1.1 (C-каталог `shader_catalog.h/.c`, 18 material bindings), приватные
  `src/render/rr_gl.h` (таблица GL-указателей) и `rr_shader.c/.h` (выбор variant/диалекта,
  разбиение blob по `//#stage fragment`, компиляция/линковка/кэш/униформы через таблицу GL,
  обработка ошибок); тест `render_retro_shader_unit` (mock-GL, 1624 проверки); cleanroom ctest
  22/22, stub 21/21, WASM 22/22; `glslangValidator`/реальный GL не проверялись; D-22.
- **T-024 (PR #27, merged `5bbbda0`)** — Stage 3, срез 6: GL-ядро `render_retro`, слой 1 —
  `rr_gl_api` (47 указателей), `rr_core.c/.h` (`rr__core_bind_gl`, `rr_init`/`rr_shutdown`/
  `rr_resize`/`rr_get_caps`, RT/FBO, профили качества, stats, `rr_shader_init`); mock-GL тест
  `render_retro_core_unit` 402 проверки; cleanroom 23/23, stub 22/22, WASM 23/23; D-23.
- **T-025 (PR #26, merged `8ff75e8`)** — Stage 3, срез 7: ассетные секции `.mtlvl`
  `MESD`/`TEXI`/`TEXD`/`LMPI`/`LMPD` в компиляторе (`--asset-dir`, `--synthetic-lightmaps`,
  бюджеты) и CPU-загрузчике (view-структуры/валидация); фикстура без ассетов байт-в-байт
  (11128 Б), `mtool_mtlvl` 227 проверок, `mtlvl_unit` 96; D-24.
- **T-026 (PR #29, merged `e14af18`)** — Stage 3, срез 8: CPU-растеризатор `rr_ref`
  (`src/render/ref/rr_ref.c`, без GL/SDL), CLI `mt_ref_render` (собственный stdlib PNG-энкодер),
  `mtool preview --renderer ref` и synthetic asset-фикстура; `render_retro_ref_unit` 73 проверки,
  `mt_ref_render_test` PASS, `mtool_preview_test` 166; cleanroom 25/25, stub 24/24, WASM 24/24;
  D-25.
- **T-027 (PR #28, merged `ff6b8d8`)** — Stage 3, срез 9: `BSPL`/`LEAF`/`PVSD` и
  `geometry_mode=bsp` в `tools/mtlvl_build.py` и CPU-загрузчике (приватные view/валидация);
  synthetic-bsp детерминизм, grid-фикстура без изменений (11128 Б); `mtool_mtlvl` 1063 проверки,
  `mtlvl_unit` 959; D-26.
- **T-028 (PR #32, merged `6a10e19`)** — Stage 3, срез 10: GL-ядро слой 2a — реальный upload
  текстур/мешей/уровня через `rr_gl_api` (mock-GL), владение id/поколениями, бюджеты и
  атомарная очистка; `render_retro_core_unit` 842 проверки; D-27.
- **T-029 (PR #31, merged `3df2125`)** — Stage 3, срез 11: `mtbake` C11 (`.mtbs`, BVH,
  люксели, прямой свет/небо/AO, dilate 2, skyline, RGB565/overbright, `lm_index`/`bake_report`,
  CLI); `mtbake_core_test` 131 проверка; `bounce>0`/hero/потоки отложены (D-28).
- **T-030 (PR #30, merged `4ee9e95`)** — Stage 3, срез 12: рекурсивный `OCTR`, `SURF→GRID` с
  heightfield-LOS `PVSD`, каноническая LOD-таблица `.mtmesh`; фикстура `example_level.mtlvl`
  15816 Б (`content_hash=0x7a2a3b5f73850db7`), synthetic `rr_ref` перегенерирована
  (`fd5b72be…`); `mtool_mtlvl` 1254 проверки, `mtlvl_unit` 1150; D-29.
- **T-031 (PR #34, merged `316ceb4`)** — Stage 3, срез 13: `rr_render_frame`/`rr_capture` на
  mock-GL — PVS/GRID + frustum/distance cull, LOD, батчинг, WORLD/PROPS/ALPHA_TEST/SKY/
  TRANSPARENT, uniforms/attribs/draw, stats, capture; `render_retro_core_unit` 1132 проверки;
  D-30.
- **T-032 (PR #35, merged `5a2e775`, ADR-028)** — Stage 3, срез 14: `src/platform/mt_platform.c`
  (Win32 WGL, Linux EGL/GLX dlopen, Emscripten-заглушка), `rr_gl_loader` (63 поля `rr_gl_api`),
  `mt_gl_smoke` + `mt_gl_smoke_test`; локальный реальный GL smoke на RX 550: draw_calls=3,
  triangles=26, batches=3, hash `0x1d820dbba7be50b6`, PNG 691 678 Б; Linux/llvmpipe не
  запускался; D-30.
- **T-033 (PR #33, merged `b8e2f43`)** — Stage 3, срез 15: `mtbake` `bounce=1/2` радиосити,
  3-NN перенос, hero-люксели top-64/128, отчёты/тесты; `mtbake_core_test` 171 проверка;
  потоки по-прежнему однопоточные (D-28/D-30).

## Исправления по AUDIT-005 (T-010, PR #11, merged `ad78d57`)
- **A-001/A-002/A-012:** `check_symbols.py` считает распознанные инструкции (сводка по модулям/
  платформе, ошибка при 0), расширенный C99 libm-список с исключением определённых внутри
  библиотеки символов (`lrintf/fmaxf/fminf` в `fc_sitl_bf`), самотест `check_symbols_selftest`
  (40 проверок, ctest); `check_flags.py` распознаёт `gcc.exe`/`cc.exe`; покрытие `src/render`:
  `check_flags` матчит `/src/render/`, `check_symbols` включает `render_retro` (6 библиотек,
  29349 инструкций локально; в CI — 7 библиотек на betaflight-сборке).
- **A-003:** `fc_state_hash` cleanroom и betaflight включают `arm_lock`/`was_armed` и общий
  LE-префикс (остаточные поля бэкендов документированы); `hover_fc.mtreplay`/`hover_fc.hashes`
  перегенерированы — новый финальный хеш **`0x84808355567409FC`** (5 сценариев Stage 1 не изменены).
- **A-004:** актуализированы `docs/handoff/{fc_sitl,mt_sim,render_retro}.md`, `README.md`,
  `docs/DEV_SETUP.md`, `docs/perf/mt_sim.md`.
- **A-005:** добавлены `LICENSES/GPL-3.0-or-later.txt` (канонический текст gnu.org, SHA-256
  `3972dc97…b36986`), `LICENSES/MIT.txt`; обновлены `LICENSES/README.md`, `SOURCE_OFFER.md`
  (URL репозитория, контакт — GitHub Issues). Юр. review и лицензия шрифта MAX7456 — до релиза.
- **A-006:** `lrintf`-шим ограничен 32-битным диапазоном без UB, smoke дополнен 26 проверками
  (итого 126); `bf_host_clock.c` документирует 1-мкс псевдо-циклы.
- **A-007:** `betaflight.yml` — `push: main`, жёсткая проверка SHA submodule `77d01ba3…`,
  actions закреплены по commit SHA в обоих workflow.
- Гейты T-010: локально default ctest **19/19**, stub 18/18, `check_deps` OK, `check_flags` OK
  (20 cleanroom / 19 stub), `check_symbols` OK (6 библиотек, 29349 инструкций), 6/6
  `run_determinism` OK; CI `ci` run `49605821315` (4 jobs, 19/19) и `betaflight-desktop` run
  `49605821118` (ctest 19/19, smoke 126/126, check_flags 81, check_symbols 7 библиотек).

## Принятые отклонения последних задач (ревью оркестратора)

| # | Задача | Отклонение | Оценка / действие |
|---|---|---|---|
| D-01 | T-007 | `check_symbols.py` ранее неверно разбирал `wasm-objdump -d` (regex не матчил формат `<addr>: <bytes> \| <mnemonic>`) — WASM-проверка была ложно-зелёной | Исправлено в T-007; CI-wasm теперь реально сканирует инструкции (wabt 1.0.36). Проверить в AUDIT-005; историческую формулировку AUDIT-004 A-004 считать подтверждённой заново в CI, а не старым скриптом |
| D-02 | T-007 | Изменены тесты: Linux `-Werror`-фиксы (`fread`/`fwrite`, `snprintf`-буфер); при `MT_EMULATED=1` (только ARM64 QEMU job) пропускаются **только** wall-clock бюджеты `us/tick`, функциональные проверки не пропускаются | Принято; на нативных платформах бюджеты проверяются; не маскирует функциональные регрессии |
| D-03 | T-007 | В CI `windows-msvc` — это `cl` (контрольная сборка), не `clang-cl`; wabt из apt Ubuntu 1.0.36 (не 1.0.42) | Принято; betaflight-сборка на Windows clang-cl реализована в T-017 (D-17, ADR-027, job `betaflight-windows`); cleanroom-clang-cl не активирован (опционально) |
| D-04 | T-006 | Исправление `spin_dir` изменило хеши `hover`/`step` (ULP yaw-момента, поза идентична); golden/реплеи перегенерированы; research-документы (`garage_model.md`, `INTERFACES_BASELINE.md`) содержат старое `{+1,−1,+1,−1}` (архив не редактируется) | Принято (уточнение ADR-024); свободные от FC сценарии `free_fall/terminal/crash` не менялись |
| D-05 | T-005 | Срез 1: реальный цикл Betaflight в `fc_step` НЕ запущен (фасад — безопасное детерминированное поведение); `fc_sitl_bf` — 16 исходников (не 257), `-w` для upstream, `C_EXTENSIONS ON` (gnu17), `double` в `fc_sitl_bf` допущен существующим исключением `check_symbols.py`, полный текст GPL ещё не добавлен в `LICENSES/` | Принято как честный срез 1; T-008 закрывает реальный цикл/сенсоры; в T-008 по возможности сузить `-w`; текст GPL-3.0 добавить до релиза |
| D-06 | T-005 | `git describe --tags` в CI на shallow submodule печатает `fatal: No names found` (SHA зафиксирован в `.gitmodules`/логе); SMOKE `fc_sitl_bf_smoke` проверяет ABI/lifecycle/детерминизм фасада, не поведение PID Betaflight | Косметика; AUDIT-005 проверить, что `fc_sitl_unit`/smoke не создают ложного впечатления о готовности desktop-FC |
| D-07 | T-003/T-004 | Замороженный `fc_config` не содержит PID-гейнов/частот фильтров (константы cleanroom), `fc_outputs.loop_rate_hz` трактуется в кГц, `sensor_rot_*` cleanroom не применяет (identity FRD), `accel` — `diag(1,1,-1)`, `hover_fc` — rate-режим без altitude hold (дрейф ±18 м), сценарий передаётся CLI (`.mtreplay` v2 сценарий не хранит) | Принято и задокументировано в handoff; расширение ABI (гейны в `fc_config`) — отдельный ADR при необходимости |
| D-08 | T-004 | `T_HOVER=1256` мкс и ARM-задержка 2600 тиков (325 мс) подобраны под 5" пресет и `arm_time_ms=300`; первые ~0,33 с — свободное падение | Принято; параметры сценария зафиксированы в `docs/perf/mt_sim.md`; для других пресетов потребуется калибровка |
| D-09 | T-003/T-006 | `fc_cleanroom` не реализует MSP/CLI/Blackbox/полный OSD/вибрации/акселерометр/AHRS/failsafe (ограничения web по ADR-021/B5) | Принято по продуктовому решению B2/B5; отразить в описании продукта при Stage 4 |
| D-10 | T-008 | Betaflight-исходники остаются с `-w` (host-файлы — `-Wall -Wextra -Werror`); soft-reset BF через `objcopy`-переименование секций (GNU ld `__start_*`, PE-fallback); ARM BOXARM ≥1700 мкс без гистерезиса, RXLOSS-recovery ~0.5 с — реальное поведение BF; виртуальные SITL gyro/acc без регистров vSPI/ICM42688P/BMI270; `motor_rpm=0`, DShot-телеметрия отложена; accel x/y sign mapping не откалиброван (identity, Z+ в покое проверен); `motor_cmd=pwm/1000` armed, `dshot=0`/`round(cmd*2047)` | Принято для среза 2; vSPI/IMU/OSD/BB/MSP/CLI/Configurator — T-011+; сужение `-w` — по мере патчей; документировано в handoff |
| D-11 | T-009 | `uuid` в `.mtlvl` = 2×xxHash64 вместо XXH3-128 (stdlib Python); `compile` поддержан только `geometry_mode=grid` (bsp → ошибка); ассетные секции MESD/TEXI/TEXD/LMPI/LMPD/BSPL/LEAF/PVSD не реализованы; TRIG/COLL convex-хвост `elem_size=0`; валидатор — подмножество V/G-проверок (V-05…V-21, G6/G8/G9 и др. отложены); замороженный `render_retro.h` объявляет `rr_level_*` как `mt_status` при enum `rr_status` — возвращаются коды с приведением; GL-путь — заглушки `RR_ERR_GL/RR_ERR_STATE` | Принято для среза 1; дополнить в следующих задачах Stage 3; покрытие `src/render` гейтами закрыто в T-010 (D-12) |
| D-12 | T-010 | `SOURCE_OFFER.md`: контакт — GitHub Issues (отдельный e-mail не выдумывался); `choco install llvm` (fallback) не закреплён, major-обновления actions отложены (Node 20 deprecation); действия в workflow закреплены на commit SHA; лицензия шрифта MAX7456 `.mcm` (R-12) и юридический review GPL — до релиза | Принято; закрыть до релиза (Stage 6) |
| D-13 | T-011 | vSPI/IMU-срез: `gyroCalibrationDuration=1` (10 мс вместо 1.25 с — иначе ARM блокируется `ARMING_DISABLED_CALIBRATING`; усреднение counts выполняется; в T-013 из-за минимума CLI-диапазона стало 50 — см. D-14); `FC_GYRO_IDEAL` = ICM42688P без шума даже при `FC_IMU_INTERNAL`; шум betaflight-IMU упрощён (ARW + bias0 + temp + accel density, без вибраций/резонансов/OU — T-015); FSR/ODR — из `cfg->imu` (fallback из регистров), коды сверх 2000 dps/16 g/8k не расширялись; FIFO BMI270 (6.4 кГц) не моделируется; `mt_sim_fc_default_config` синхронизирован в T-012 (`sensor_sign_gyro={+1,-1,-1}`, `sensor_sign_acc={+1,-1,+1}`); `hover_fc` для betaflight — T-014 | Принято для среза 3; vspi-драйверы и калибровка подтверждены тестами и CI; полная модель IMU — T-015 |
| D-14 | T-012/T-013 | OSD/BB/MSP-срез: `MSP_DP` — пустой кадр (MAX7456 — основной путь); шрифт OSD — детерминированные нули 13824 Б (проприетарный `.mcm` не встраивается, R-12); W25Q128 в модели всегда 16 МиБ (capacity/FULL следуют `flash_kb`, но flashfs видит 16 МиБ); Blackbox `H Firmware date` — upstream `__DATE__/__TIME__` (детерминирован в пределах сборки); `bb_log_number` — счётчик фронтов ARM; 64-битные host-фиксы upstream (`uintptr_t` callbackArg/callback, `flashPartitionFindByType`, `STATIC_DMA_DATA_AUTO=static`) в патче 0013; E2E «Configurator читает `diff all`» — протокольный тест MSP/CLI (реальный GUI Configurator не запускался); DShot-телеметрия — виртуальный ESC → GCR/CRC → RPM-фильтр, физический DShot bit-bang/DMA не моделируется; `gyroCalibrationDuration=50` (минимум CLI-диапазона 50..3000); `MSP_DATAFLASH_READ`, CRSF-телеметрия, MSP DP, барометр/магнитометр/GPS, angle/horizon, полная IMU-вибрация — отложены | Принято для срезов 4–5; полнота `diff all`/`.bbl`/OSD подтверждена тестами и CI; IMU-вибрация — T-015 |
| D-15 | T-014/T-015 | T-015: модель IMU считается на 8 кГц (непрерывная часть), скалярные гармоники/резонанс одинаковы по осям, UI не применяется к акселерометру, AAF общий gyro/accel, FIFO BMI270 6.4 кГц и anti-alias при ODR<8 кГц не моделируются, спектральные стенды (FFT/Allan) отложены, `quantize=0` всё равно квантует в int16-регистр, misalignment только гироскоп; T-014: патч 0019 меняет yaw PID по умолчанию в host-HAL на `P=I=20` (дефолт BF 45/80 даёт bang-bang автоколебания из-за момента сопротивления пропеллеров в `core_physics`; другие оси и дефолты не тронуты), `T_HOVER=1242` мкс подобрано под 5"/Betaflight, горизонтальный дрейф ~100 м за 60 с — штатный rate-режим без position hold, golden `hover_bf` снят с `platform=windows-gcc-local`, платформо-независимость подтверждена зелёным `det_hover_bf` на Linux CI; `hover_bf` доступен только в betaflight-сборке (cleanroom/stub — `unknown scenario`) | Принято; yaw-тюнинг и границы модели IMU отразить в описании продукта/ADR при необходимости; спектральные тесты — пост-MVP |
| D-16 | T-018 | MSP DisplayPort — реальный `displayport_msp.c` через виртуальный USART3/MSP-порт, host-парсер MSP v1 собирает канву 30×16 из `MSP_DISPLAYPORT` (WRITE_STRING/CLEAR_SCREEN/DRAW_SCREEN/SYS), `fc_osd_frame` заполняется из неё (cleanroom OSD по-прежнему не рендерит содержимое — пустая канва `0x20`/attr 0); шрифт MAX7456 — собственный оригинальный 12×18 2 бит/пиксель, 256×54 Б (MIT, `tools/gen_osd_font.py`), R-12 закрыт без сторонних `.mcm`; W25Q capacity — поддерживаются геометрии 1/2/4/8/16 МиБ, иной `flash_kb` округляется вниз до степени двойки; `H Firmware date`/`version` фиксированы `Dec 16 2026 00:00:00` при `FC_SITL_VIRTUAL_CLOCK` (детерминизм `.bbl` между сборками) | Принято; поведение полёта/golden не изменилось (determinism 6/6, ctest 19/19 + betaflight 25/25); патч 0020 |
| D-17 | T-017 | Windows betaflight-бэкенд поддерживается только на clang-cl + lld-link (MSVC link.exe сливает `bf_data/bf_bss`, отклоняется в CMake; cleanroom MSVC cl не изменён); COFF-переименование секций — `scripts/coff_rename_sections.py` на POST_BUILD; strict-FP для clang-cl — `/clang:-ffp-contract=off` и др. + `#pragma STDC FP_CONTRACT OFF`; патч-сет — `scripts/betaflight_patchset.py` (GNU patch с закрытым stdin/таймаутом, `git apply` фолбэк, CRLF→LF); патч 0021 — atomic barriers без inline asm для single-thread, `bf_host_strtol/strtoul/atoi` против UCRT, POSIX-шимы; Windows LLVM-версия не пиннится (D-12), fallback `choco install llvm`; `betaflight-windows` CI (windows-latest, ctest 25/25, check_flags 131 clang-cl, check_symbols 7/108859) | Принято (ADR-027); A-002 закрыт, golden `hover_bf` совпадает на Windows clang-cl |
| D-18 | T-019 | MSP-мост `fc_e2e_bridge` (TCP 127.0.0.1:5761 + serial/COM) и тест `fc_sitl_bf_bridge` — только betaflight-сборка; TCP-путь проверен автотестом/CI (26/26 Linux и Windows clang-cl), serial/COM-путь только компилируется и проверяется вручную (com0com/PTY); ручной GUI e2e Configurator 10.x/Blackbox Explorer не выполнен (нет среды и приложений) — A-001 остаётся open; `--arm` при входе в CLI — проверить вручную, для CLI рекомендуется disarmed | Принято как выполненная автоматизируемая часть carry-over; ручной e2e — отдельный остаток до закрытия A-001 (после установки clang-cl/VS Build Tools и приложений или на Linux) |
| D-19 | T-020 | Шейдерный конвейер: один `char[]`-блоб на вариант/диалект с маркером `//#stage fragment` (будущий `rr_shader` делит по маркеру); `//#include` относительно каталога включающего файла в пределах `shaders/src/`; `#if` допускает скобки/hex; VS-бюджеты `decal` (5 vec4) и `debug_line` (4) выше целевых из-за `mat4`, лимиты WebGL1 не затронуты; 4 референсных исходника скопированы с исходными BOM/CRLF; GLSL-валидация только структурная (`glslangValidator`/ANGLE/GL отсутствуют), компиляция всех 25 GLSL 120 — опционально при наличии glslangValidator, ветка ES100 — в следующем срезе/CI | Принято для среза 2; GL-компиляция/кэш шейдеров, ES100-валидация и GPU-бюджеты — следующие срезы Stage 3 |
| D-20 | T-021 | `mtool preview`: только 2D `map`/`top` (без GL/SDL/окна), `--renderer ref` → exit 3 `MT-E-TOOL-MISSING` до `rr_ref`/`mt_ref_render`; `--camera` валидируется, но на map не влияет; overlay по умолчанию включает все 7 флагов (включая `nav`); `.mtlvl` convex-хвост не разбирается по-элементно (AABB-box-приближение), `top` по top-Y коллайдеров (terrain-меша нет); golden сверяется по SHA-256 распакованных пикселей, байтовый PNG-детерминизм — между двумя прогонами на одной машине (zlib Python 3.13/3.15 даёт 8172/8174 Б при совпадающих пикселях); exit 4 — перехват исключений без отдельного теста | Принято для среза 3; `rr_ref`/`mt_ref_render` и 3D-`ref` — следующий срез; превью работает без Windows-сборки и GPU |
| D-21 | T-022 | Валидатор уровня: G6 — 16-гранная призма вокруг цилиндра, convex — world-AABB; G8 — дистанция решения 15 м (пример §6.4); G9 — 3 точки подхода `approach_m×{1/3,2/3,1}`, cam tilt +25°; V-12 — только race-спавны; V-20 — прямой 3D-отрезок CP→CP (без вертикального расширения ±2 м), на фикстуре находит пересечение `checkpoint 2->3` с `col_warehouse_02` (t=0.55) и выдаётся **warning**, чтобы не менять фикстуру/golden; V-21 — error только при `>1` нарушении (§6.5); V-37 — только box/convex-коллайдеры; trimesh/меш-дубликаты и V-05…V-10, V-13…V-19, V-23…V-29, V-31/V-32, V-41 отложены (нужны ассеты/текстуры) | Принято для среза 4; реальное нарушение V-20 в `example_level.json` зафиксировано для отдельного решения/исправления фикстуры; severity V-20 пересмотреть при обновлении фикстуры |
| D-22 | T-023 | Рантайм шейдеров: введены внутренние биты флагов материала `RR_SHADER_MATF_*` (8…12) для `detail/wind/no_clouds/cutout/fog_exp2`, т.к. в канонических `MATL.flags` их нет — GL-ядру выставлять их из материала/SURF/прохода; референсные исходники используют `a_ca`/`a_uv`/`a_col`, а рантайм привязывает 5 канонических имён 0..4 (`a_pos,a_nrm,a_uv0,a_uv1,a_color`) — требуется решение GL-ядра (алиас-биндинги или переименование отдельным PR); проверка только mock-GL (реальный GL/GLSL/ANGLE/glslangValidator не запускался); программы компилируются лениво, кэш фиксированный 64 записи без `malloc`, смена диалекта требует `shutdown`+`init`, лог компиляции 512 Б / `rr_last_error` 256 Б; `rr_init`/`rr_render_frame` пока не подключены (GL-ядро — следующий срез) | Принято для среза 5; реальная GL-компиляция и алиасы атрибутов — в GL-ядре/валидации GLSL |
| D-23 | T-024 | GL-ядро слой 1: таблица `rr_gl_api` расширена до 47 указателей, таблица привязывается внутренним `rr__core_bind_gl` (реальный GL/`glad`/WebGL1-загрузчик, окно и `rr_config.window/gl/alloc` пока не подключены; `rr_init` без привязанной таблицы → `RR_ERR_GL`); caps по строкам версии/расширений через подстрочный матчинг без запроса compressed-форматов; `internal_scale_pct` LOW 75 / MEDIUM 100 / HIGH 125 (SSAA как линейный множитель), дефолт backbuffer LOW 960×540, MEDIUM/HIGH 1280×720; depth-текстура `DEPTH_COMPONENT16`/`UNSIGNED_SHORT` требует проверки на реальном драйвере; `clear_depth` как float; `rr_upload_*`/`rr_render_frame`/`rr_capture`/OSD/draw_list остаются заглушками; реальный GL/GLSL/llvmpipe не проверялись — только mock-GL (402 проверки) | Принято для слоя 1; реальный GL-загрузчик/контекст/upload/frame и алиасы `a_ca/a_uv/a_col` — следующие срезы |
| D-24 | T-025 | Ассетные секции `.mtlvl`: `MESD`/`TEXI`/`TEXD`/`LMPI`/`LMPD` компилируются из `.mtmesh` v1/`.mttex` v1 по `--asset-dir` (разрешение URI внутри каталога, без `..`/абсолютных путей/`\`), `--synthetic-lightmaps` даёт детерминированные 256×256 RGB565 страницы (overbright q8=512) — не полноценный `mtbake`; для `geometry_mode=bsp`/BSPL/LEAF/PVSD/рекурсивных OCTR и привязки SURF к GRID не реализовано; заголовочные флаги присутствия ассетных секций каноном не заданы (счётчики и таблица секций используются); `.mttex.flags` (`tileable/atlas/has_alpha`) отображены на `TEXI.flags` (`MIPMAP` при mip_count>1, `WRAP_CLAMP` при tileable=false); LOD-таблица `.mtmesh` трактуется как непрерывная; фикстура без ассетов компилируется байт-в-байт (11128 Б, `content_hash 0xe5294f8db7436ff4`) | Принято для среза 7; BSP/PVS/реальный lightmap bake/GPU upload — следующие срезы |
| D-25 | T-026 | `rr_ref`: нет backface culling (двусторонняя растеризация), билинейной/мип-фильтрации, прозрачных/additive-проходов, спрайтов (формат 2), геометрии ворот/неба/декалей/частиц, OSD/UI/draw-list/постобработки; `cp_state`/`osd` из `rr_frame_desc` не используются; `cam.view`/`cam.proj` обязательны (fallback по `pos/forward/fov` не строится); `INFO.time_of_day`/`flags` не влияют; `rr_ref_hash` — собственный потоковый xxHash64 (seed 0) по LE-заголовку `(format,width,height,stride)` и пикселям без padding; golden-кадры/SSIM не фиксировались; `mt_ref_render` PNG без сжатия (zlib stored) ≈`(W*3+1)*H+~15` Б, на Emscripten не собирается; workdir теста `mt_ref_render_test_work` отделён от имени бинарника (фикс Linux CI `c387945`) | Принято для среза 8; golden/SSIM, реальный GL и полный набор проходов — следующие срезы |
| D-26 | T-027 | BSP — осевое рекурсивное деление `world.bounds` по максимальному extent до `max_leaf_size_m`/`max_leafs` (f32, tie x/y/z, глубина ≤24), не polygon-CSG; `BSPL` — pre-order (внутренние узлы `leaf_index=0xFFFFFFFF`, терминальные `front/back=-1`, root 0); `LEAF` — AABB, непрерывный диапазон `SURF`, `pvs_offset/pvs_size`, `cluster_id=leaf index`, `flags=0`; `SURF` в bsp-режиме переупорядочивается по листьям по `transform.position`; PVS — консервативный битсет по центрам листьев против AABB box/convex-коллайдеров (trimesh пропускается), ≤256 листьев, выше — all-visible; `pvs_compress="none"` всё равно пишет RLE-пары с `run_len=1`; `GRID` не пишется, в `hflags` выставляется только бит 3 (`PVSD`, без бита 2 `GRID`); загрузчик валидирует раскладку/BSPL/LEAF/RLE и даёт приватные read-only view (`rr__level_bsp_*`/`leaf_*`/`leaf_pvs_expand`); `world.bsp` уже валидируется схемой, `mtlvl_schema.py` не менялся | Принято для среза 9; рекурсивный `OCTR`, `SURF→GRID`, реальный lightmap bake и GPU upload — следующие срезы |
| D-27 | T-028 | GL-ядро слой 2a: upload идёт через `rr_gl_api` (mock-GL), реальный GL/окно и `rr_render_frame`/`rr_capture` — заглушки; `rr_gl_api` расширена append-only полем `compressed_tex_image2d`; `RR_TEX_OWN_DATA` — рендерер копирует payload в CPU-память и освобождает копию на release/shutdown, указатель вызывающего не освобождается; `RR_TEX_ETC1_ALPHA` → `RR_ERR_UNSUPPORTED`; лимиты 64 МБ текстур / 24 МБ геометрии, 2048 текстур / 4096 мешей / 16 лайтмапов, ≤60000 вершин; `rr_level.c` изменён удалением 3 старых заглушек (логика CPU-загрузчика не менялась); под `__EMSCRIPTEN__` фикстурные level-тесты `test_rr_core.c` пропускаются из-за отсутствия NODERAWFS; реальные GPU-тайминги не измерялись | Принято для среза 10; реальный GL-загрузчик/`rr_render_frame`/`rr_capture`/perf — следующие срезы |
| D-28 | T-029 | `mtbake` срез 1: только `bounce=0` (CLI `--bounce 1/2` → exit 1 `MT-E-ARG`; `lightmap.bounce>0` без `--bounce 0` → exit 1 `MT-E-FORMAT`), hero/радиосити отложены; однопоточное выполнение (`--jobs` 1..64 валидируется, страницы/`lm_index` от jobs не зависят, отчёт отличается `settings.jobs`/`report_hash`); `.mtbs` v1: surface 48 Б и triangle 64 Б с нулевым паддингом, chart 84 Б (в research §3 заявлено 80 Б, но перечисленные поля дают 84); только `rgb565`, `sky.kind=gradient`, один чарт на bake-поверхность; `input_hash` проверяется на ненулевость/целостность, `lightmap_key` = xxh64(le64(input_hash ^ xxh64("mtbake 1.0.0"))); `level_id`/`mesh_uris` — необязательные поля JSON; `--bench` не заменяет замер реальной сцены | Принято для среза 11; bounce/hero, потоки, производительность на реальной сцене и интеграция `mtool bake-*` — следующие срезы |
| D-29 | T-030 | `OCTR` — BFS-раскладка (дети подряд по октантам; depth 0..7, лист ≤8 пропов, куб от `world.bounds` с расширением до пропов), внутренние узлы с нулевым диапазоном; `PROP` переупорядочен по листьям с сохранением `prop_id`; `SURF→GRID` — группировка по `static_geometry.transform.position`, `heightfield`-LOS (AABB box/convex, trimesh пропускается, сэмпл 2 м, ≤512 ячеек, выше all-visible), `vis_offset=0` = видит всё, `pvs_compress="none"` → RLE `run_len=1`, `world.grid.pvs_compress` отсутствует в JSON-схеме (поддерживается только API/compile_level); legacy grid с пустыми диапазонами принимается; `.mtmesh` LOD-таблица 16 Б `{first_index,index_count,target_ratio_q16,reserved}`, полей `first_vertex/vertex_count/lod_distance_m` нет, в `MESD` экспортируется только LOD0; `example_level.mtlvl` обновлена (15816 Б, 17 секций, `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`), `synthetic_assets.mtlvl` перегенерирована (`152760 Б`, SHA-256 `fd5b72be…`) | Принято для среза 12; `SURF→GRID` для >512 ячеек и полная схема/валидатор, `OCTR`-оптимизации, реальный GPU upload/lightmap bake — следующие срезы |
| D-30 | T-031/T-032/T-033 | T-031: `rr_capture` без `RR_FLAG_CAPTURE` → `RR_ERR_STATE`; viewport в пикселях scene RT с GL-ориентацией, capture переворачивает строки (верхняя первой); `rr_render_frame` без GL-таблицы → `RR_ERR_GL`, без `rr_init` → `RR_ERR_STATE`; пост/OSD/UI/draw-list/частицы/декали/debug и флаги `NO_POST/OSD/UI/DEBUG/WIREFRAME/VSYNC` — заглушки Stage 4; `lightmap_rect` (кроме полной страницы), `tint/uv_scale/uv_offset`, ветер и two-sided cull не применяются; BSP-ветка PVS реализована, фикстурой покрыта только GRID. T-032: ADR-028 — встроенный GL-loader без SDL3/glad2 (Win32 WGL; Linux EGL/GLX через dlopen; Emscripten-заглушка), реальный smoke проверен только на Windows RX 550 (GL 4.6 compat; `mt_gl_smoke_test` 62 проверки, 3 draw calls / 26 tris / hash `0x1d820dbba7be50b6`), Linux/llvmpipe не запускался, WebGL1-таблица/браузерный smoke — Stage 5; `mt_platform` не покрывает HID/аудио/ФС, `d->samples>0`/`webgl` на desktop → `MT_ERR_CONFIG`; `samples`/`webgl` и `d->samples` не используются; T-033: `--jobs` однопоточный, hero-люксели выбираются по весу прямой радиации без флага hero-поверхности, в схеме `mt_bake_report-1.0` нет `hero_share/hero_luxel_limit`, `bounce_patch_pairs` считает фактические лучи | Принято для срезов 13–15; Linux/llvmpipe/WebGL1 smoke, golden/SSIM, perf-бюджеты, `mtool bake-*`, оставшиеся проверки валидатора — следующие срезы |
| D-31 | T-036 | Валидатор: V-09 — OBB SAT по box/convex (convex — world-AABB), глубина >1 мм, пары с `merge`/`merge_tag`/flag `merge` исключены; V-10 — 200 точек полилинии CP→CP в XZ на `min(y_a,y_b)`, луч вниз 30 м, только race; V-25 — консервативная оценка draw calls без frustum/PVS; V-26 — явный `max_pages>8` → error, фактические страницы → warning; V-31 — только `semantic_validate(full=True)`/явный build_mod (в обычном `validate` не запускается); V-05…V-08, V-23/V-24/V-27/V-28/V-29, V-41 — проверена доступная без ассетов часть, остальное warning-пропуски; V-32 — warning (нет обратного декодера `.mtlvl→JSON`); V-13…V-19 зарезервированы каноном и не выдаются; `example_level.json`/golden не менялись, V-20 warning сохранён | Принято для среза 18; проверки с реальными `.mtmesh`/`.mttex` и декодером V-32 — при появлении ассетов/инструмента |
| D-32 | T-034/T-035/T-037 | T-037: алиас-биндинги `a_uv`→2, `a_col`→4, `a_ca`→4 (канонические шейдеры не переписывались; слот 4 не смешивается между `RR_VF_WORLD`/`RR_VF_PROP`); `RR_VF_WORLD` атрибут 4 `ca u8` offset 15, `RR_VF_PROP` uv0 offset 20; `rr_ref` — каноническое небо `sky.glsl` (без облаков, `INFO.horizon_color` не используется), билинейная фильтрация текстур/лайтмапов только mip0, backface culling (alpha_test двусторонний), прямой `fog_color`; `rr_ref` применяет `tint/uv_scale/uv_offset/emissive`, GL-путь — нет (D-30), на фикстуре нейтрально; остаточные 15 px на силуэтах пропа — субпиксельная растеризация. T-034: SSIM — непересекающиеся окна 8×8 (канон не задаёт перекрытие), PNG-эталоны не коммитятся, CPU-кадр генерируется на лету, `render_golden_test` host-only/SKIP 77 без GL, `rr_ref_hash` эталоны перегенерированы после T-037. T-035: `--bench` с `RR_FLAG_NO_POST`, `glFinish`, без swap/vsync, capture/PNG вне таймера, QPC/`clock_gettime`; `texture_bytes` включает текстуры+лайтмапы, `buffer_bytes` — геометрию, `vram_estimate_kb` — только RT; замеры synthetic-сцены на RX 550 (640×360/1280×720), не реальные уровни; CI без GL даёт SKIP 77 | Принято для срезов 16–19; паритет на реальных уровнях (tint/uv/emissive/mip>0), Linux/llvmpipe, WebGL1, перф на сценах A/B/C — следующие срезы/проверки |
| D-33 | T-038 | Введён новый продуктовый бюджетный код `V-42` (>150k tris — error/exit 2, 100001..150000 — warning; `compile` — `BudgetError`/warning в stderr); канонические `V-23` (400k) и `V-24` (150k в кадре) не изменены. `7inch_longrange` принимается схемой 1.1, но `.mtlvl` v1 `SPWN.drone_class` ограничен 0..4 C-загрузчиком → компилятор пишет 0 (бинарь/`src/` не менялись; расширение enum — отдельный ADR/пост-MVP). `F-01…F-03` — выполнимое advisory-подмножество §5.3 (`F-04/F-05` покрыты V-04/V-09; `F-06` — T-042); `--asset-dir` в `validate` считает только `tri_count`, полные ассетные бюджеты — T-039. Нулевые `content_hash`/`file_hash`/`size_bytes` в `files[]` — заглушки и пропускаются; `track.elements[]` валидируются резолвером, но не компилируются (MVP); `mtool gen-*`/`bake-*` — T-044/T-039 | Принято для T-038; ассетные бюджеты и `MATL.diffuse_tex/detail_tex` закрываются в T-039, расширение `drone_class` — отдельный ADR, если понадобится |
| D-34 | T-044 | Генераторы `tools/mtgen/`: `gen-texture`/`gen-mesh` (stdlib) — типы текстур/мешей покрывают заявки 02/03 (17 `.mttex` + 27 `.mtmesh` в представительной генерации), DXT1 — только opaque 4-цветный режим (альфа — RGBA8), `.mtmesh` не хранит material slots; LOD1/2 нетеррейновых мешей — валидный поднабор LOD0 (общий буфер вершин, LOD-таблица), у `terrain` — реальное прореживание; `uv1` world-мешей — локальная [0,1]-развёртка (упаковка lightmap-чартов — T-039), у prop-формата `uv1` нет; `--out`/`--report` перезапись только с `--force`; проёмы `building`/`hangar` прямоугольные (люк — `side:"roof"`); кириллический шрифт добавлен в `tools/mtgen/font5x7.py` (T-043 `research_textures` не тронут) | Принято для T-044; чарты/lightmap-развёртка и `MATL` — T-039, материалы/слоты — на уровне материалов T-039/T-040; полноценный QEM-дециматор не требуется для бюджетов уровней |
| D-35 | T-039 | Пайплайн лайтмапов: `.mtbs`-сборщик делает один планарный chart на bake-поверхность (сложные непланарные UV1-меши отклоняются явной ошибкой — дробить на поверхности или vertex/flat); albedo = `material.tint`; пропы в BVH теней не входят; `static_geometry.transform` применяется в `.mtbs`, но компилятор/рендер хранят `MESD` в world-координатах → статика уровня должна быть world-space (отражено в handoff); при отсутствующей/битой текстуре `validate --asset-dir` сохраняет warning-пропуски (совместимость с T-036/T-038), а `compile`/`bake-lightmaps` завершаются exit 3 `MT-E-IO-NOTFOUND`; `BUDGET_LIGHTMAPS` компилятора выровнен на 8; `src/render/` не изменялся; `test_mtlvl_1_1.py` обновлён под реальные `MATL` (158 проверок) | Принято для T-039; ограничения `.mtbs` (1 chart/поверхность, tint-альбедо, статика world-space) учитывать в T-040/T-041; полные тени пропов и многокартовые чарты — пост-MVP при необходимости |
| D-37 | T-046 | Ускорение level-тестов и CI: тесты разделены CTest-метками — быстрый `level_race_ring_test` (`level`, один прогон + golden/бюджеты/validate) и полный `level_race_ring_test_slow` (`slow;level`, double-run); канонический default — `ctest -LE slow -j N` (голый `ctest` исполняет и slow); `linux-x64-slow` job только на schedule/push main/workflow_dispatch (на PR — skipping); QEMU ARM64 исключает все `level`-тесты (`-LE "slow|level"`); оптимизация `tools/mtgen/texcore.py` без изменения байт-артефактов (golden SHA-256 16/16); `mtbake` (C, ~37–40 с race_ring, ~20 с bando) остаётся узким местом и не менялся (отдельная задача Dev-H на профилирование); workflow-правки из `ci/T-046-workflows.patch` применены оркестратором после переавторизации `gh` со scope `workflow` (временный patch-файл удалён); в `ci.yml` исправлено YAML-экранирование имени шага с двоеточием | Принято; default ctest 33/33 за 72,3 с (бюджет ≤60–90 с), slow 1/1 за 94,3 с; CI PR #50 6/6 PASS (linux-x64 1m40s); `check_*` PASS; PO подтверждает приемлемость времени |
| D-38 | T-041 | Контент `bando`: `meshspec.py` получил опциональное поле `placement {position_m, yaw_deg}` (world-space вершины/нормали) — следствие D-35 (статика `MESD` в world-space), спеки без placement байт-идентичны; 17 текстур, 59 мешей, 44 `SURF` + 67 `PROP` (111 видимых), 27 материалов, 204 коллайдера, 1 планарная LM-страница 512²; `gates[]/checkpoints[]/triggers[]` пустые, `track/nav/audio/wind` нет, `detail_props.enabled=false`; validate 0 errors: без сгенерированных ассетов — 9 warnings (V-37, V-23/24/26/27/28/29/41, V-32), с `--asset-dir` на сгенерированные `.mtmesh/.mttex` — только V-37/V-32 (`test_level_bando.py:476`); `level_bando_test` получил метку `slow;level` (T-046), fast-покрытие — generic `level_bando_fast`; при мерже main в ветку конфликт CMakeLists.txt разрешён сохранением обеих регистраций; генерируемые `.mtmesh/.mttex/lightmaps` в репо не коммитятся (пересобираются из `gen/*.json`) | Принято; tris 11 842 ≤150k (V-42 не срабатывает), default ctest 34/34 (82,8 с), slow 2/2 (77,2/114,9 с), CI 6/6 PASS |
| D-39 | T-042 | Приёмка рендера реальных уровней: паритет `rr_ref`/GL для `u_tint`/`u_uv`(uv scale/offset)/`u_lm_rect` (SURF lightmap_rect)/`u_normal` (alpha-test) / `u_static` (world-vertexlit ca); PVS для world-space статики (D-35) сделан консервативным в рантайме `rr_core` (SURF с mesh AABB вне своей ячейки/листа не отсекается) — исправление привязки в компиляторе вне зоны T-042; реальные golden 7+7 ракурсов (`level_render_cameras.json`, `level_render_hashes.json`), порог SSIM 0.98/0.5 % не менялся; bench `NO_POST`, RX 550, warmup 3/`glFinish`/без vsync, 3 прогона: max DC 110 (`bando/yard_overview`), max tris 13 186, min median 4 236,87 FPS (1280×720), VRAM оценка ≤12,43 МиБ; сцены C в MVP нет — добавлен стресс-ракурс `bando/yard_overview`; цель research `state_changes ≤120` не выполнена (97–246, per-item bind без merge статики) — не входит в гейты T-042; `INFO.horizon_color` шейдером не используется; detail-вариант world_lightmap не включается (`SURF.flags=0` на реальных уровнях); FPS без OSD/UI/постобработки (Stage 4), Linux/llvmpipe не проверялся, на CI без GPU `render_golden_test`/`mt_gl_smoke_test` → SKIP 77 | Принято; `render_golden_test` 569 checks/0 fails (race_ring mean 0.997312 min 0.994539; bando mean 0.992621 min 0.984230; max outlier 0.004023); default ctest 34/34 (105,7 с — вариативность `level_race_ring_test`); check_deps OK (14), check_flags OK (25), check_symbols OK (7/47876); CI PR #51 6/6 PASS; бюджеты Stage 3 по DC/Tris/VRAM выполнены на реальных сценах; 60 FPS — замер на RX 550 (класс выше целевого C3) и NO_POST (согласовано PO), на целевом классе/полном кадре не измерялось (принятая экстраполяция; полный кадр — Stage 4) |
| D-40 | T-119 | Батчинг UI/меню: цель ≤250 DC выполнена (66/54/54/29), CPU-эмиссия <0,1 мс; полный UI-проход на 1280×720 на 9600 GT остаётся ~5–8 мс (fill-rate полноэкранного alpha-оверлея; на 640×360 ~2–4 мс) — строгое «UI <2–3 мс» требует изменения оверлея/визуала вне зоны T-119; парные FPS-замеры на шумном стенде не доказывают прирост (итог — T-122); поток ограничен 2048 квадами/4096 батчами с автосбросом; статический IBO/VBO удаляются в `rr_shutdown` | Принято: бюджет DC/CPU и пиксельная идентичность подтверждены; fill-rate/визуал и приёмка 9600GT 1080p — T-122 |

## Гейты Stage 2 (FC SITL) — ЗАКРЫТ (AUDIT-006, 2026-12-16)

| Гейт | Статус | Детали |
|---|---|---|
| Web: clean-room FC + `hover_fc` 60 с детерминирован | PASS | T-003/T-004/T-006; ctest 19/19 (T-010) на Windows GCC, Linux x64, Linux ARM64 (QEMU), WASM (Node), Windows MSVC; hover_fc финал `0x84808355567409FC` |
| `fc_step` 8 кГц / бюджет ≤60 мкс | PASS | cleanroom 0,063 мкс/тик; betaflight фасад с реальным циклом (локальный reference, armed 8k) 0,650 мкс/тик; интегрированный тик `cp_step+fc_step` 2,21 мкс/тик |
| Desktop Betaflight: сборка host-HAL на Linux CI | PASS (срез T-005) | `betaflight-desktop` job: `fc_sitl_bf` + фасад + `mt_sim`; smoke 77/77, check_* OK |
| Desktop Betaflight: реальный цикл FC в `fc_step` | PASS (срез T-008) | `betaflight-desktop` run 49600541697: ctest 16/16, smoke 100/100, check_deps/flags(76)/symbols(6) OK; патчи 0001–0007 |
| Desktop Betaflight: vSPI + ICM42688P/BMI270 | PASS (срез T-011) | `betaflight-desktop` run 49612196271: ctest 20/20, `fc_sitl_bf_vspi` 136/136, smoke 126/126, check_flags 87, check_symbols 7 библиотек |
| Desktop Betaflight: OSD MAX7456, W25Q128/Blackbox `.bbl`, MSP/CLI `diff all`, CRSF RX, eRPM/DShot-телеметрия | PASS (срезы T-012/T-013) | `betaflight-desktop` run 49637717460: ctest 22/22 (`fc_sitl_bf_msp` 120, osd_bb 149, vspi 136, smoke 126), check_flags 128, check_symbols 7/86172; `ci` run 49637717416 (4 джоба) |
| Desktop Betaflight: hover-реплей 60 с детерминирован (`hover_bf`) | PASS (T-014) | `betaflight-desktop` run 49646708318: ctest 24/24 (`det_hover_bf`), финал `0xE722F95DAEBC40A8`; 60-с полёт без крашей/NaN, tilt 2,04°; `cp_step+fc_step` 3,25 мкс/тик |
| Desktop Betaflight: IMU-шум/вибрации (T-015) | PASS | `bf_imu_model.c` (ARW, OU, гармоники, резонансы, broadband, accel), `fc_sitl_bf_imu_noise` 109 проверок; `fc_step` 2,28 мкс/тик |
| Независимый аудит `AUDIT-006` и формальное закрытие Stage 2 | PASS WITH FINDINGS — **этап закрыт** | `docs/audit/AUDIT-006-stage2-final.md` (PR #17 `4211e76`): BLOCKER/MAJOR нет; MINOR A-001…A-006 → T-016…T-018/ADR-026; exit-критерии §5 выполнены |
| Независимый аудит `AUDIT-005` | PASS WITH FINDINGS (промежуточный; MINOR закрыты T-010) | `AUDIT-005-stage2-interim.md`: BLOCKER/MAJOR нет; A-001…A-007/A-012 исправлены в T-010, A-008 — L-026; повторный аудит после закрытия desktop-среза |

## Гейты Stage 3 — ЗАКРЫТ (AUDIT-008, 2026-12-17)

| Гейт | Статус | Детали |
|---|---|---|
| ≤250 draw calls, ≤150k tris | PASS | реальные уровни: race_ring ≤66 DC / 6 948 tris, bando ≤110 DC / 13 186 tris; стресс-сцена `stress_scene` 210 DC (84 %) / 131 270 tris (87,5 %), 12 culled, 7 batches; `render_golden_test`, `render_stress_scene_test` |
| `rr_ref` SSIM ≥0,98 | PASS | synthetic 9 кадров mean 0,999834 min 0,999696; race_ring mean 0,997312 min 0,994539; bando mean 0,992621 min 0,984230; стресс 0,999485; llvmpipe min 0,984758; outlier ≤0,004023 ≤0,005; 569 checks/0 fails |
| llvmpipe smoke | PASS | CI job `llvmpipe-smoke` (ubuntu-latest, Mesa 26.2.4, `GL_RENDERER=llvmpipe (LLVM 22.1.2, 256 bits)`): `mt_gl_smoke_test` 98/0, `render_golden_test` 569/0; CI run `50006879029` (push main) success; T-047 (PR #52, `93251cd`) |
| 60 FPS на целевом GPU | PASS с waiver PO | RX 550 + NO_POST: min median 3 027,87 FPS (1280×720, стресс-сцена); целевой класс GT 8600 и полный кадр не измерялись — экстраполяция/оговорка принята PO 2026-12-17; полный кадр — Stage 4 |
| Тесты / гейты / CI | PASS | default `ctest -LE slow -j4`: 35/35 за 62,17 с (аудитор); slow 2/2 за 57,14 с; `check_deps` OK (14), `check_flags` OK (25), `check_symbols` OK (7/47 876); CI 7/7 (PR #52–#54) |
| Независимый аудит Stage 3 | PASS WITH FINDINGS | `AUDIT-007a`/`AUDIT-007b` (2026-12-17): FAIL по A-001 (llvmpipe smoke, MAJOR); исправления T-047…T-052; `AUDIT-008` (повторный): PASS WITH FINDINGS, BLOCKER/MAJOR нет, A-001 fixed-verified; MINOR A-006 и INFO A-014/A-015 исправлены docs-коммитом закрытия; `docs/audit/README.md` обновлён |

## Спайки

| Спайк | Статус | Итог |
|---|---|---|
| SPIKE-G1 | DONE (частично) | RX 550: GL 4.6 compat, GL2.1, FBO/VAO/S3TC есть; замер сцены B — в Stage 3 |
| SPIKE-W2 | DONE (частично) | Chromium 150: WebHID/Gamepad/WebGL1/WebGL2/AudioWorklet 48 кГц есть; rAF/латентность — в видимом табе |
| SPIKE-W1 | DONE (T-001, PR #1) | Betaflight 4.5.1 SITL: 257/257 юнитов под Emscripten 7.0.5, линковка с shim 236 КБ, запуск падает на pthread_create; desktop-путь реализован: Linux x86_64 (T-005/T-008+) и Windows x86_64 clang-cl (T-017, ADR-027); принят план B2-A → `docs/adr/ADR-021-web-cleanroom-fc.md` |

## Открытые пункты (не блокируют Stage 1; закрыть до/в Stage 2)
1. ~~Активировать CI-матрицу~~ — сделано (T-007, PR #6): Linux x64/ARM64 QEMU, WASM (`wasm-objdump`
   wabt), Windows MSVC; golden совпали на всех платформах (AUDIT-001 A-001/A-003/A-008 закрыты по
   существу; betaflight-Windows clang-cl — T-017/ADR-027, cleanroom-clang-cl опционально).
3. ~~Закрыть SPIKE-W1~~ — закрыт (T-001, ADR-021): web clean-room FC; desktop Betaflight — Linux
   x86_64 (T-005+) и Windows clang-cl (T-017, ADR-027).
4. Референсный `hover/step/crash` (Stage 1) остаются скриптовыми; FC-вход ZOH реализован в
   новом сценарии `hover_fc` (T-004, 60 с). Перевести остальные сценарии на FC — при необходимости
   отдельной задачей (формат/сценарии заморожены до решения).
5. ~~JSON-загрузчик пресетов~~ — сделан (T-002, PR #2): `--preset`/`--preset-name`, тесты; наблюдение
   для пост-MVP калибровки: полный газ 5" T/W 3.22 против оценки research Appendix A.
6. API-вопросы для отдельного ADR: spawn-поза в `cp_desc`, `CP_STATE_FLAG_*`, `turbulence_seed`,
   `pt_out.err_count` (см. ADR-020).

## Доска задач (git-процесс §15; ветка `<type>/<T-NNN>-<slug>`, PR `[T-NNN] ...`)

| ID | Задача | Зона | Статус | Ветка / PR |
|---|---|---|---|---|
| T-001 | SPIKE-W1: Betaflight 4.5.1 SITL под Emscripten 7.0.5 без pthread (+ clang-cl, если доступен); протокол и план B2-A | Dev-C / docs/spikes | done | PR #1 (merged `c598f8c`), `docs/spikes/SPIKE-W1.md`, ADR-021 |
| T-002 | JSON-загрузчик пресетов (`presets/*.json` → `cp_desc`) для `mt_sim`/`core_physics`, выбор пресета `--preset`, калибровка 3" Cinelog30 | Dev-I/Dev-B | done | PR #2 (merged `0623cd2`), `src/app/mt_preset.c/.h`, `tests/unit/test_presets.c` |
| T-003 | Clean-room FC (web, план B2-A, ADR-021) за `include/mt_api/fc_sitl.h`: rate PID + feedforward + фильтры, ARM/DISARM, газ, AUX, детерминизм 8 кГц, тесты контракта | Dev-C (`src/fc_sitl/`, `tests/unit/`) | done | PR #3 (merged `8f3543b`); ветка `task/T-003-cleanroom-fc` |
| T-004 | Интеграция реального ZOH-входа FC в `mt_sim` (ADR-023): сценарий `hover_fc` 60 с, `fc_step` 8 кГц, app-level `sim_state_hash` (`cp_state_hash` + `fc_state_hash`), goldens | Dev-C/Dev-I | done | PR #4 (merged `1ddf23f`); ветка `task/T-004-fc-zoh` |
| T-005 | Desktop Betaflight 4.5.1 submodule + patch-set + host-HAL каркас и сборка на Linux CI (ADR-025); первый срез desktop-пути | Dev-C (`src/fc_sitl/`, `third_party/betaflight/`, `.github/workflows/betaflight.yml`) | done (срез 1) | PR #7 (merged `0463030`); ветка `task/T-005-betaflight-host-hal` |
| T-006 | Фикс канона осей/моторов FRD (ADR-024): микшер и тесты `fc_cleanroom`, `spin_dir` в пресетах и `mt_default_desc.c` | Dev-C / данные пресетов | done | PR #5 (merged `9f9f21b`); ветка `task/T-006-fc-mixer-frd` |
| T-007 | Активация CI-матрицы `ci/stage0.yml` → `.github/workflows/ci.yml` (Linux x64, Linux ARM64 QEMU, WASM, Windows MSVC), `wasm-objdump` в CI, зелёный прогон на PR; scope `workflow` есть | Dev-G (`ci/`, `.github/workflows/`, `scripts/`) | done | PR #6 (merged `ee961fc`); ветка `infra/T-007-ci-matrix` |
| T-008 | Desktop Betaflight, срез 2: реальный цикл Betaflight в `fc_step` 8 кГц (host-HAL init/scheduler/PID/mixer, патчи 0002+), виртуальные сенсоры/RC→DShot, детерминизм, CI `betaflight-desktop`; vSPI/IMU — по возможности или следующим срезом | Dev-C | done | PR #10 (merged `d60483b`); ветка `task/T-008-betaflight-loop` |
| T-009 | Stage 3, срез 1: формат `.mtlvl` — детерминированный компилятор JSON→`.mtlvl` (`tools/`) и CPU-загрузчик/валидатор уровня в `render_retro` без GL + unit-тесты | Dev-D/Dev-H (`src/render/`, `tools/`, `tests/`) | done | PR #9 (merged `97c220b`); ветка `task/T-009-mtlvl` |
| AUDIT-005 | Независимый read-only аудит Stage 2 (web FC + CI + desktop-срез T-005), включая проверку отклонений последних задач | Аудитор T3 | done | PR #8 (merged `adb5c78`); `docs/audit/AUDIT-005-stage2-interim.md` |
| T-010 | Исправления по AUDIT-005 (MINOR A-001…A-007, A-012): счётчик/порог инструкций и libm-список `check_symbols`, полнота `fc_state_hash` (cleanroom+betaflight) + перегенерация `hover_fc`, актуализация handoff/README, лицензионный пакет, host-HAL lrintf/часы, betaflight workflow push/SHA, `compiler_kind` gcc.exe, покрытие `src/render` гейтами | Dev-G/Dev-C | done | PR #11 (merged `ad78d57`); ветка `fix/T-010-audit005-fixes` |
| T-011 | Desktop Betaflight, срез 3: vSPI + ICM42688P/BMI270 (регистры/WHO_AM_I/ODR/FSR, gyro/acc detect), калибровка accel mapping, валидация в smoke/CI | Dev-C | done | PR #12 (merged `d091c1c`); ветка `task/T-011-betaflight-vspi` |
| T-012 | Desktop Betaflight, срез 4: OSD MAX7456/MSP DisplayPort (кадр 30×16, шрифт, seq) и W25Q128/flashfs/Blackbox `.bbl` (запись/чтение/seek/erase); синхронизация sensor_sign для betaflight-сценария `mt_sim` при подключении | Dev-C | done | PR #13 (merged `ecd5a85`); ветка `task/T-012-betaflight-osd-bb` |
| T-013 | Desktop Betaflight, срез 5: MSP/CLI/Configurator `diff all` (вход `fc_msp_rx/poll`), CRSF RX, eRPM/DShot-телеметрия | Dev-C | done | PR #14 (merged `e51f552`); ветка `task/T-013-betaflight-msp` |
| T-014 | Desktop Betaflight, срез 6: сценарий `hover_bf` 60 с на Betaflight в `mt_sim` (ZOH 8 кГц, калиброванный маппинг, `sim_state_hash`, golden/ctest, perf) | Dev-C/Dev-I | done | PR #16 (merged `6276f7e`); ветка `task/T-014-betaflight-hover60` |
| T-015 | IMU-шум/вибрации Betaflight по `imu_model.md`: ARW, bias instability OU, temperature, vibration harmonics/frame resonance/broadband из `cfg.imu/vib`, тесты и перф | Dev-C | done | PR #15 (merged `4829a25`); ветка `task/T-015-betaflight-imu-noise` |
| AUDIT-006 | Повторный независимый аудит Stage 2 (desktop-путь T-011…T-015 + web/CI) и закрытие гейта | Аудитор T3 | done | PR #17 (merged `4211e76`); `docs/audit/AUDIT-006-stage2-final.md`; ADR-026 |
| T-016 | Carry-over AUDIT-006: ручной e2e GUI Betaflight Configurator (`diff all` через MSP/TCP bridge) и Blackbox Explorer (`.bbl`), сохранение betaflight perf-harness/лога, чистка оставшихся устаревших доков/комментариев (A-001/A-004/A-005) | Dev-C/Dev-G | done (A-001: протокольный e2e/транскрипт; ручной GUI e2e — остаток до Stage 4/6) | PR #18 (merged `5a9abf6`); ветка `task/T-016-audit006-carryover` |
| T-017 | Windows clang-cl host-HAL (`MT_FC_BACKEND=betaflight` на Windows) (A-002) | Dev-C | done | PR #20 (merged `84f5861`); ветка `task/T-017-windows-clang-cl-betaflight`; ADR-027, D-17, job `betaflight-windows` |
| T-018 | MSP DisplayPort (`FC_OSD_MODE_MSP_DP`), лицензионно чистый шрифт MAX7456 `.mcm` (R-12), W25Q128 capacity по `flash_kb`, детерминизм `H Firmware date` в `.bbl` (A-003) | Dev-C | done | PR #19 (merged `efc12b7`); ветка `task/T-018-msp-dp-osd-font-flash`; патч 0020, `src/fc_sitl/fonts/fc_osd_font_data.*`, `tools/gen_osd_font.py`, D-16 |
| T-019 | Carry-over перед Stage 4 (AUDIT-006 A-001): TCP/serial MSP-мост от виртуального VCP betaflight-бэкенда к Betaflight Configurator (`fc_msp_rx`/`fc_msp_poll` ↔ TCP 127.0.0.1:5761 / виртуальный COM/PTY), CLI/цель запуска, ручной GUI e2e (`diff all`, `.bbl` → Blackbox Explorer) и фиксация лога/скриншотов | Dev-C/Dev-I (`src/fc_sitl/`, `src/app/`, `tools/`), консультация Dev-G (`tests/e2e/`, CI) | done (мост/автотест — PR #21; ручной GUI e2e выполнен 2026-12-17, A-001 fixed-verified) | PR #21 (merged `2756197`); ветка `task/T-019-msp-bridge-configurator-e2e`; `fc_e2e_bridge`, тест `fc_sitl_bf_bridge` (betaflight ctest 26/26 Linux/Windows clang-cl); ручной e2e: Configurator 10.10.0 → `tcp://127.0.0.1:5761`, `.bbl` 583 539 Б → Blackbox Explorer; доказательства — `docs/handoff/evidence/AUDIT-006-A-001/`, детали — `docs/handoff/fc_sitl.md` (T-019); попутно T-054 (PR #55, `b9ea82b`) |
| T-020 | Stage 3, срез 2: шейдерный конвейер `render_retro` — `shaders/src/*.glsl` (12 программ, 25 вариантов: 4 готовых исходника из research + 8 по спецификации `shaders/README.md`/`variants.json`), `tools/shader_gen.py` (include-раскрытие, мини-препроцессор, GLSL 120 / ES 100, FNV-1a64, C-заголовки и `shader_manifest.json`, детерминизм), тесты генератора | Dev-D/Dev-H (`shaders/`, `tools/`, `tests/tooling/`, `CMakeLists.txt`) | done | PR #22 (merged `855e4c5`); ветка `task/T-020-shader-pipeline`; `shader_gen_test` (ctest 20/20 cleanroom, 19/19 stub); D-19 |
| T-021 | Stage 3, срез 3: `mtool preview` — детерминированное PNG-превью уровня без GPU (`--renderer map\|auto`, `--mode map\|top`, `--overlay`, `--width/--height`, `--report`, `--out`) для `level.json`/`.mtlvl`, stdlib Python (собственный PNG-writer, 5×7 шрифт), тесты и golden-детерминизм | Dev-H/Dev-D (`tools/mtool.py`, `tests/tooling/`, `CMakeLists.txt`) | done | PR #23 (merged `ac13419`); ветка `task/T-021-mtool-preview`; `mtool_preview_test` (129 проверок; ctest 21/21 cleanroom, 20/20 stub); D-20 |
| T-022 | Stage 3, срез 4: расширение валидатора `.mtlvl` — G6, G8, G9, V-11, V-12, V-20, V-21, V-39, V-37 (по доступным данным JSON/коллайдеров/nav), негативные тесты, без ломки фикстуры/хешей | Dev-D/Dev-H (`tools/mtlvl_schema.py`, `tests/tooling/test_mtlvl_build.py`) | done | PR #24 (merged `8b1133d`); ветка `task/T-022-level-validator`; `mtool_mtlvl` 90 проверок; D-21 (V-20 warning на фикстуре) |
| T-023 | Stage 3, срез 5: рантайм шейдеров `render_retro` — каталог/выбор 12 программ/25 вариантов по material class/flags, разбиение блоба по `//#stage fragment` и применение префикса к fragment, компиляция/линковка/кэш через абстракцию GL-вызовов (mock-GL в тестах, без реального GL/glad), отчёт об ошибках, unit-тесты и интеграция в сборку | Dev-D (`shaders/`, `tools/shader_gen.py`, `src/render/`, `tests/unit/`, `CMakeLists.txt`) | done | PR #25 (merged `56a7344`); ветка `task/T-023-shader-runtime`; `render_retro_shader_unit` 1624 проверки; ctest 22/22 cleanroom, 21/21 stub, 22/22 WASM; D-22 |
| T-024 | Stage 3, срез 6: GL-ядро `render_retro`, слой 1 — жизненный цикл (`rr_init`/`rr_shutdown`/`rr_resize`), `rr_get_caps`, RT/FBO и профили качества, расширение таблицы GL-функций и интеграция `rr_shader_init`; mock-GL тесты, без реальных GL-библиотек/новых зависимостей | Dev-D (`src/render/`, `tests/unit/`, `CMakeLists.txt`, `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`) | done | PR #27 (merged `5bbbda0`); ветка `task/T-024-gl-core`; `rr_core.c/.h`, `rr_gl.h` 47 указателей; `render_retro_core_unit` 402 проверки; ctest 23/23 cleanroom, 22/22 stub, 23/23 WASM; D-23 |
| T-025 | Stage 3, срез 7: ассетные секции `.mtlvl` `MESD`/`TEXI`/`TEXD`/`LMPI`/`LMPD` — компиляция из `.mtmesh`/`.mttex` / lightmap-ресурсов (по research), детерминизм, загрузка/валидация в CPU-загрузчике `render_retro`, тесты; golden существующей фикстуры не меняется | Dev-D/Dev-H (`tools/mtlvl_build.py`, `src/render/rr_level*.c/.h`, `tests/tooling/`, `tests/unit/`) | done | PR #26 (merged `8ff75e8`); ветка `task/T-025-level-assets`; `mtool_mtlvl` 227 проверок, `mtlvl_unit` 96; фикстура без изменений (11128 Б); D-24 |
| T-026 | Stage 3, срез 8: `rr_ref` CPU-растеризатор (`src/render/ref`, без GL/SDL) + `mt_ref_render` CLI (PNG) + `mtool preview --renderer ref`; детерминированный `rr_ref_hash`, synthetic asset-тесты | Dev-D/Dev-H (`src/render/ref/`, `tools/mt_ref_render.c`, `tools/mtool.py`, `tests/unit/`, `tests/tooling/`, `CMakeLists.txt`) | done | PR #29 (merged `e14af18`); ветка `task/T-026-rr-ref`; `render_retro_ref_unit` 73 проверки, `mt_ref_render_test` PASS, `mtool_preview_test` 166; cleanroom 25/25, stub 24/24, WASM 24/24; D-25 |
| T-027 | Stage 3, срез 9: `BSPL`/`LEAF`/`PVSD` и `geometry_mode=bsp` в компиляторе `.mtlvl` и CPU-загрузчике; детерминизм, synthetic-bsp тесты | Dev-H/Dev-D (`tools/mtlvl_build.py`, `tools/mtlvl_schema.py`, `src/render/rr_level*.c/.h`, `tests/tooling/`, `tests/unit/`) | done | PR #28 (merged `ff6b8d8`); ветка `task/T-027-bsp-pvs`; `mtool_mtlvl` 1063 проверки, `mtlvl_unit` 959; golden grid без изменений (11128 Б); D-26 |
| T-028 | Stage 3, срез 10: GL-ядро слой 2a — реальный upload текстур/мешей/уровня через `rr_gl_api` (mock-GL): `rr_upload_texture/mesh/level`, `rr_level_unload/id`, владение ресурсами, идемпотентность/ошибки, счётчики; без `rr_render_frame`/`rr_capture` и реального GL | Dev-D (`src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`, `tests/unit/test_rr_core.c`) | done | PR #32 (merged `6a10e19`); ветка `task/T-028-gl-upload`; `render_retro_core_unit` 842 проверки; cleanroom 26/26, stub 25/25 combined; `compressed_tex_image2d` append-only; D-27 |
| T-029 | Stage 3, срез 11: `mtbake` срез 1 — детерминированный C11 CPU-бейкер лайтмапов: `.mtbs` v1, BVH, люксели, солнце/небо/AO, dilate 2, skyline-упаковка 512², RGB565 + overbright q8=512, `lm_index.json`/`bake_report.json`, CLI и тесты; `bounce>0`/hero — отложены до следующего среза с честным отклонением | Dev-H (`tools/mtbake/`, `tests/tooling/test_mtbake.py`, `CMakeLists.txt`) | done | PR #31 (merged `3df2125`); ветка `task/T-029-mtbake-core`; `mtbake_core_test` 131 проверка; cleanroom 26/26, stub 25/25; D-28 |
| T-030 | Stage 3, срез 12: рекурсивный `OCTR`, привязка `SURF→GRID` (surface ranges и `vis_offset` в `PVSD`) и корректная LOD-таблица `.mtmesh`; компилятор/CPU-загрузчик, synthetic-тесты, grid/octree golden обновлены согласованно | Dev-H/Dev-D (`tools/mtlvl_build.py`, `src/render/rr_level*.c/.h`, `tests/tooling/test_mtlvl_build.py`, `tests/unit/test_render_retro_level.c`, `tests/fixtures/mtlvl/`, `tests/fixtures/rr_ref/`) | done | PR #30 (merged `4ee9e95`; фикстура `19eac5d`); ветка `task/T-030-octr-grid-lod`; `mtool_mtlvl` 1254 проверки, `mtlvl_unit` 1150; grid-фикстура 15816 Б; D-29 |
| T-031 | Stage 3, срез 13: `rr_render_frame` и `rr_capture` на mock-GL — реальный frame-пайплайн (PVS/GRID, frustum/distance cull, LOD, сортировка/батчинг, WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT, uniforms/attribs/draw, stats/capture) | Dev-D (`src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`, `tests/unit/test_rr_core.c`) | done | PR #34 (merged `316ceb4`); ветка `task/T-031-render-frame`; `render_retro_core_unit` 1132 проверки; `rr_gl_api` 63 поля; cleanroom 27/27, stub 26/26 combined; D-30 |
| T-032 | Stage 3, срез 14: реальный GL 2.1 loader/headless-контекст (Win32 WGL, Linux EGL/GLX dlopen, Emscripten-заглушка), `mt_platform`, `mt_gl_smoke` и ctest smoke | Dev-D/Dev-G (`src/platform/`, `src/render/rr_gl_loader.*`, `tools/mt_gl_smoke.c`, `tests/tooling/test_mt_gl_smoke.py`, `CMakeLists.txt`) | done | PR #35 (merged `5a2e775`); ADR-028; ветка `task/T-032-gl-loader`; `mt_gl_smoke_test` 62 проверки, локально RX 550 GL 4.6; Linux/llvmpipe не запускался; D-30 |
| T-033 | Stage 3, срез 15: `mtbake` radiosity `bounce=1/2` и hero-люксели по канону (`patch_size_m`, patch-patch, 3-NN, top-64/128, отчёты/тесты); потоки/`--jobs` оставлены однопоточными с отклонением | Dev-H (`tools/mtbake/`, `tests/tooling/test_mtbake.py`) | done | PR #33 (merged `b8e2f43`); ветка `task/T-033-mtbake-bounce`; `mtbake_core_test` 171 проверка; cleanroom 27/27, stub 26/26 combined; D-30 |
| T-034 | Stage 3, срез 16: golden-ракурсы `rr_ref` (9×640×360) и SSIM-инструмент/тест против реального GL (`mt_gl_smoke`) | Dev-D/Dev-G (`tools/mt_ssim.py`, `tests/tooling/test_render_golden.py`, `tests/fixtures/rr_ref/golden_*`, CMakeLists.txt) | done | PR #36 (merged `ebcecbd`); ветка `task/T-034-render-golden-ssim`; после T-037 и перегенерации golden: `render_golden_test` 248/248 PASS на RX 550, mean SSIM 0.999834, min 0.999696, outlier ≤0.0052 %; cleanroom 28/28, stub 27/27, WASM 24/24; CI 6/6; D-32 |
| T-035 | Stage 3, срез 17: перф-замеры/бюджеты `render_retro` (FPS 640×360 и 720p, draw calls/tris/VRAM) на реальном GL + ctest | Dev-D/Dev-G (`tools/mt_gl_smoke.c`, `tests/tooling/test_mt_gl_smoke.py`, `docs/perf/render_retro.md`) | done | PR #38 (merged `5d99bcf`); ветка `task/T-035-render-perf`; `--bench` (97 проверок `mt_gl_smoke_test`), RX 550: 640×360 ~8150–9871 FPS, 1280×720 ~4130–4231 FPS на synthetic; cleanroom 27/27, stub 26/26; CI 6/6; D-32 |
| T-036 | Stage 3, срез 18: оставшиеся проверки валидатора уровня (V-05…V-10, V-13…V-19, V-23…V-29, V-31/V-32, V-41) | Dev-H (`tools/mtlvl_schema.py`, `tests/tooling/test_mtlvl_build.py`, `docs/handoff/render_retro.md`) | done | PR #37 (merged `0c35442`); ветка `task/T-036-validator-checks`; `mtool_mtlvl` 1309 проверок; cleanroom 27/27, stub 26/26; CI 6/6; D-31 |
| T-037 | Stage 3, срез 19: паритет `rr_ref`/GL для SSIM (D-22 `a_ca` alias, модель неба, culling/фильтрация) без ослабления порога 0.98 | Dev-D (`src/render/`, `shaders/src/`, `tools/shader_gen.py`, `tests/unit/`, `docs/handoff/render_retro.md`) | done | PR #39 (merged `c57929e`); ветка `task/T-037-render-parity`; SSIM 0.716657–0.900155 → 0.999696–0.999943, mean 0.999834; cleanroom 27/27, stub 26/26, WASM 24/24; CI 6/6; D-32 |
| RESEARCH-01 | Уровни MVP `race_ring`/`bando`: ресерч геометрии/контента, пайплайна ассетов и лайтмапов, совместимости с шаблонами, бюджетов, детерминизма и интеграции (Deep Researcher; 3 исследования) | Deep Researcher (`docs/current_research/{01_levels_common,02_level_race_ring,03_level_bando}/`) | done | 01 — PR #42 (merged `ead0304`); T-043 PNG — PR #43 (merged `0770739`); 02 — PR #40 (merged `f046559`); 03 — PR #41 (merged `0f156f5`); все три отчёта в `main` в статусе `review`; ветки удалены |
| T-043 | Stage 3 (pre-T-038): PNG-примеры текстур 02/03 (16+17) детерминированными stdlib-генераторами по `texture_request.md` | Dev-H (`tools/research_textures/`, `docs/current_research/{02,03}/textures/`) | done | PR #43 (merged `0770739`); ветка `task/T-043-research-texture-samples`; 33 PNG + README-манифесты (1,27 МБ); `verify_textures.py` PASS: AST-скан, детерминизм ×2 (35 файлов побайтово), PNG-структура/чанки (IHDR/IDAT/IEND), RGB565 PSNR 38.0–50.0 дБ; независимая проверка оркестратора PASS; CI 6/6 PASS |
| T-038 | Stage 3: ядро инструментов уровня — схема 1.1 (`tools/schemas/`), валидатор/компилятор 1.0/1.1 (`track`, `prefab`, `out_of_bounds`, `material_ref.diffuse/detail`, `7inch_longrange`), каталог props `mt_prop-1.0`/`mt_props_catalog-1.0` + `prefab://`-резолвер, `mtool validate/compile/info/check-source` + лимит 150k error | Dev-H (`tools/`, `tests/tooling/`, CMake) | done | PR #44 (merged `06ec5c4`); ветка `task/T-038-level-schema-props-cli`; 8 файлов, 5216 insertions; V-42 (≤150k error / >100k warning), F-01…F-03 advisory, prefab-резолвер; тесты `test_mtlvl_1_1.py` 157 PASS, `test_mtlvl_build.py` 1309 PASS, `test_mtool_preview.py` 129 PASS, cleanroom ctest 29/29, `check_*` PASS; 1.0-фикстура байт-в-байт 15816 Б; CI 6/6 PASS; D-33 |
| T-044 | Stage 3: генераторы контента уровня — `mtool gen-mesh`/`gen-texture` (stdlib), `.mtmesh`/`.mttex` writer (DXT1/RGB565/RGBA8/R8, мипы), шрифт с кириллицей, меш-генераторы обоих уровней (вкл. промышленные для `bando`) | Dev-H (`tools/`, `tests/tooling/`, CMake) | done | PR #45 (merged `9a01517`); ветка `task/T-044-level-generators`; `tools/mtgen/` (12 модулей, 5057 строк на T-044; 5363 на 2026-12-17), `mtool` 1.2.0 `gen-texture`/`gen-mesh`, кириллица в `font5x7.py`; тесты `test_gen_texture.py` 538 PASS, `test_gen_mesh.py` 731 PASS, cleanroom ctest 31/31 PASS, `check_*` PASS, T-043 verify PASS; генерация 17 `.mttex`+27 `.mtmesh`, компиляция временного уровня 1.1 PASS; CI 6/6 PASS; D-34 |
| T-039 | Stage 3: пайплайн лайтмапов уровня (`mtool bake-lightmaps`/`bake-level`, сборщик `.mtbs`, `mtlvl_build --lightmap-dir`, `MATL.diffuse_tex/detail_tex` из `material_ref.diffuse/detail`, валидатор с ассетами/`--props-dir`; ADR-029) | Dev-H/Dev-D (`tools/`, `src/render/`) | done | PR #46 (merged `1d1d6b2`); ветка `task/T-039-lightmap-pipeline`; `tools/mtbs_build.py` (1228 строк), `mtlvl_build.py`/`mtlvl_schema.py`/`mtool.py` (`bake-lightmaps`/`bake-level`/`--lightmap-dir`, `MATL.diffuse_tex/detail_tex`, `BUDGET_LIGHTMAPS=8`), `test_lightmap_pipeline.py` 144 PASS, `test_mtlvl_1_1.py` 158 PASS, cleanroom ctest 32/32 PASS, `check_*` PASS, C-загрузчик принимает реальный `.mtlvl` с `LMPI/LMPD`; 1.0-фикстура байт-в-байт; CI 6/6 PASS; D-35 |
| T-040 | Stage 3: контент уровня `race_ring` (`level.json` 1.1 + `track`, коллайдеры ворот с проёмом, `out_of_bounds`, ассеты/`.mtlvl`, `mtool validate` 0 ошибок, бюджеты) | Dev-H/Dev-D (`levels/race_ring/`, `tests/`) | done | PR #47 (merged `a235a5f`); ветка `task/T-040-level-race-ring`; 44 файла: `levels/race_ring/{level.json,gen/* (16 tex + 22 mesh),race_ring.mtlvl,golden.json,README.md}`, `tests/tooling/test_level_race_ring.py`, CTest `level_race_ring_test`; validate 0 errors (warnings V-37×1, F-03×6, V-32×1); tris 5 776, видимых 77 (SURF 2 + PROP 75), 16 текстур (TEXD 3,10 МБ), 1 LM-страница 512² (524 288 Б), `.mtlvl` 3 838 472 Б, `content_hash=0x0ff81a9e6fd400cc`, `source_hash=0xd8405dad2886210c`; ctest 32/32 PASS (level_race_ring_test ~260 с), `check_*` PASS, CI 6/6 PASS; D-35 учтён (world-space, `pvs_mode=none`, 1 bake-страница) |
| T-041 | Stage 3: контент уровня `bando` (`level.json` 1.1, промзона 160×120×46, только `props[]`, `out_of_bounds`, ассеты/`.mtlvl`, `mtool validate` 0 ошибок, бюджеты) | Dev-H/Dev-D (`levels/bando/`, `tests/`) | done | PR #48 (squash-merged `2d14742`); ветка `task/T-041-level-bando`; `levels/bando/` (83 файла): `level.json` 1.1, 17 текстур, 59 .mtmesh-спек, 204 коллайдера, `bando.mtlvl` 3 365 768 Б; validate 0 errors: без сгенерированных ассетов — 9 warnings (V-37, V-23/24/26/27/28/29/41, V-32); с `--asset-dir` на сгенерированные `.mtmesh/.mttex` — только V-37/V-32 (`test_level_bando.py:476`); tris 11 842, видимых 111 (SURF 44 + PROP 67), 17 текстур (1 966 392 Б), 1 LM-страница 512², `content_hash=0x754a90ac7e24085c`, `source_hash=0x0b8842e57011ca06`; `test_level_bando.py` (653 проверки), `test_level_fast.py` (fast); ctest 34/34 (82,8 с), `-L slow` 2/2 (bando 77,2 с); CI 6/6 PASS; D-38 |
| T-045 | CI: исключить тяжёлые level-тесты (`level_race_ring_test`, `level_bando_test`) из эмулируемого QEMU ARM64 job `linux-arm64` (немедленное смягчение CI-001) | Dev-G (`.github/workflows/ci.yml`) | done | PR #49 (merged `cb9b6d2`); ветка `task/T-045-ci-arm64-heavy-tests`; в шаге `Test (QEMU user-mode)` добавлено `ctest -E "level_(race_ring|bando)_test"` + комментарий; CI PR #49 6/6 PASS; таймаут job и нативные job не изменялись |
| T-046 | **P0:** ускорение тяжёлых level-тестов и CI (PO: «ТЕСТЫ СЛИШКОМ ДОЛГО ИДУТ»): профилирование gen/bake/compile, разделение fast/slow CTest (метки/цели), быстрый default `ctest` и отдельный полный double-run determinism job, `linux-arm64` QEMU без тяжёлых тестов, целевые бюджеты времени | Dev-G/Dev-H (`tests/tooling/`, `CMakeLists.txt`, `.github/workflows/ci.yml`, `tools/mtgen`, handoff) | done | PR #50 (merged `22a5e38`); ветка `task/T-046-ci-test-speedup`; `test_level_race_ring.py --mode fast|full`, `test_level_fast.py`, метки `level`/`slow`, `COST`, `linux-x64-slow` job; `mtgen/texcore.py` оптимизирован (golden 16/16); default ctest 33/33 (72,3 с), slow 1/1 (94,3 с); CI 6/6 PASS (linux-x64 1m40s); D-37 |
| T-042 | Stage 3: приёмка рендера уровней (`rr_ref`/GL-кадры, golden/SSIM, `mt_gl_smoke --bench` с `NO_POST` на сценах A/B/C, бюджеты ≤250 DC/≤150k tris/60 FPS/VRAM ≤64 МБ, `check_*`, handoff/perf) | Dev-D/Dev-G | done | PR #51 (squash-merged `fa957f1`); ветка `task/T-042-level-render-acceptance`; паритет GL/CPU: `u_tint`/`u_normal`/`u_uv`/`u_lm_rect`/`u_static` в шейдерах, `rr_ref` emissive/alpha-test/туман/mip-LOD, консервативный PVS для world-space SURF; real golden 7+7 ракурсов: `render_golden_test` 569 checks/0 fails (race_ring mean 0.997312 min 0.994539; bando mean 0.992621 min 0.984230; max outlier 0.004023 ≤0.005); bench NO_POST RX 550: max DC 110, max tris 13 186, min median 4 236,87 FPS (1280×720), VRAM ≤12,43 МиБ; ctest 34/34 PASS, check_* PASS, CI 6/6 PASS; D-39 |
| T-047 | **P0 — блокер Stage 3 (AUDIT-007a/b A-001, MAJOR):** Linux EGL/GLX + Mesa llvmpipe smoke — headless-прогон `mt_gl_smoke`/`mt_gl_smoke_test` с `GL_RENDERER=llvmpipe`, лог/версии/при наличии SSIM+bench; починка Linux-пути при выявлении дефектов; фиксация в perf/handoff | Dev-D/Dev-G (`src/platform/`, `.github/workflows/`, `docs/perf/`) | done | PR #52 (squash-merged `93251cd`); ветка `task/T-047-llvmpipe-smoke`; CI job `llvmpipe-smoke` (ubuntu-latest, Mesa 26.2.4, `GL_RENDERER=llvmpipe (LLVM 22.1.2, 256 bits)`): `mt_gl_smoke_test` 98/0, `render_golden_test` 569/0 (SSIM race_ring min 0.996357, bando min 0.984758, outlier ≤0.004019); probe hash `0x619775204626036f`, bench llvmpipe 1280×720 synthetic 328,82 FPS / стресс `bando/yard_overview` 83,57 FPS; исправлен Linux EGL surfaceless (`eglGetPlatformDisplay` core + EXT); CI 7/7 PASS; локально ctest 34/34 (79,9 с), check_* PASS |
| T-048 | **Первая очередь (согласованные находки, без PO):** актуализация документации — шапка STATUS (дата, диапазон L-…), неточные числовые факты (mtgen 12 модулей/5057 строк на T-044, mtbs_build 1228, актуальные счётчики тестов или пометка «на момент задачи»), оговорка по «60 FPS на целевом GPU» (RX 550/NO_POST, waiver/формулировка), зафиксировать отложенное наполнение `assets/props` и известные ограничения PVS/state_changes | Оркестратор (docs) | done (T-048, docs-актуализация) | — |
| T-049 | **Вторая очередь (ожидает подтверждения PO; AUDIT-007a A-002):** превышение бюджета default `ctest` ≤60–90 с (факт 105,7–119,6 с, узкое место — fast `level_race_ring_test` ~83–95 с): профилирование/ускорение (кэш/предсборка `.mtbs`/ассетов, `mtbake`) или пересмотр бюджета | Dev-G/Dev-H | done | PR #53 (squash-merged `759c10a`); ветка `task/T-049-ctest-budget`; `tools/mtbake/mtb_bake.c` (грид патчей, безопасный префильтр до `sqrtf`, all-zero shortcut `transfer_3nn`; `pages_hash` совпали `0x060b953199f1b286`/`0xe26be25163da7b23`), `tests/tooling/mtgen_cache.py` (content-addressed кэш `gen-texture` для fast; slow cache-free), `test_level_race_ring.py`/`test_level_fast.py`/`DEV_SETUP`/`ci_testing`; `mtbake` race_ring 39,0→4,06 с, bando 17,3→3,60 с; default `ctest -LE slow -j4`: 73,1 с холодный / 49,55–52,47 с тёплый (оркестратор: 68,07 с); `ctest -L slow` 2/2 (59,8 с); CI 7/7 PASS; check_* PASS |
| T-050 | **Вторая очередь (ожидает подтверждения PO; AUDIT-007a A-004):** сцена C / стресс-сцена ближе к бюджетным лимитам (сейчас стресс-ракурс 110 DC / 13 186 tris ≈ 9 % лимита 150k) | Dev-D/Dev-G | done | PR #54 (squash-merged `1a996d0`); ветка `task/T-050-stress-scene`; `tests/fixtures/stress/` (генератор `make_stress_scene.py`, `stress_scene.mtlvl` 216 312 Б, golden) + ctest `render_stress_scene_test` (145/0 в обычном режиме; +1 strict при `--require-renderer`/`MT_GL_REQUIRE_RENDERER`): 207 пропов + 2 SURF + sky = **210 DC** (84 % лимита ≤250), **131 270 tris** (87,5 % лимита ≤150k), 7 batches, 12 culled, `state_changes=425`; RX 550 NO_POST 1280×720 median 3 027,87 FPS (запас >50×), VRAM 8,96 МиБ; SSIM CPU vs GL 0,999485; default ctest 35/35 (62,45 с); CI 7/7 PASS; check_* PASS |
| T-051 | **Вторая очередь (ожидает подтверждения PO; AUDIT-007a A-005/A-010, AUDIT-007b A-005/A-008, часть A-006):** исправление опечатки L-068 (`a957f1` → `fa957f1`) новой записью журнала (append-only); устаревший «Следующий приоритет»; пометка о разбросе FPS; `.gitignore` для `output/`/`example-level-*.png`; приложить CI-логи при закрытии гейта | Оркестратор/Dev-G | done | исправление L-068 новой записью L-072 (верный merge-хеш `fa957f1`, append-only, L-068 не редактировалась); устаревший блок «Следующий приоритет» актуализирован; в `docs/perf/render_retro.md` добавлена оговорка о разбросе FPS (AUDIT-007a A-010); `.gitignore` дополнен `output/` и `example-level-*.png` (AUDIT-007b A-005); в STATUS добавлены ссылки на CI-раны PR #50/#51/#52 (AUDIT-007b A-008) |
| T-052 | **Третья очередь (ожидает подтверждения PO; противоречие AUDIT-007a A-006 ↔ AUDIT-007b):** уточнить формулировки режимов `mtool validate` для `bando` (без сгенерированных ассетов — 9 warnings V-37/V-23/V-24/V-26/V-27/V-28/V-29/V-41/V-32; с `--asset-dir` и сгенерированными .mtmesh/.mttex — только V-37/V-32, `test_level_bando.py:476`); устранить противоречие в документации/журнале | Оркестратор (docs) | done | уточнены формулировки в STATUS (T-041, D-38): без сгенерированных ассетов — 9 warnings, с `--asset-dir` на сгенерированные `.mtmesh/.mttex` — только V-37/V-32 (`test_level_bando.py:476`); противоречие AUDIT-007a A-006 ↔ AUDIT-007b разрешено в пользу 007a; зафиксировано в журнале L-076 |
| T-054 | Фикс дефекта, найденного в ручном e2e A-001: падение `fc_e2e_bridge.exe` на CLI `get` без аргумента (APPCRASH `0xc0000005`: host-сборка не линкует опциональные PG, `cliGet` перебирал весь `valueTable` и разыменовывал `NULL`) | Dev-C/Dev-I (`src/fc_sitl/patches/`, `tests/unit/test_fc_sitl_bf_bridge.c`) | done | PR #55 (squash-merged `b9ea82b`); ветка `task/T-054-e2e-bridge-cli-get-crash`; `src/fc_sitl/patches/0022-host-hal-cli-optional-pg.patch`, регрессионный TCP-тест (CLI `get`/`diff all`/`save`); CI `betaflight` run 50022886222 (`betaflight-desktop` 40/40, `betaflight-windows` 40/40 PASS), `ci` run 50022886401 (5/5 PASS) |

## Техдолг перед Stage 4 (старт 2026-12-17, решение PO — закрыть весь MVP-долг)

**Закрыто (2026-12-17):** T-055/T-056 (ADR-030/031, `include/mt_api/` 1.0→1.1, `FC_SITL_ABI_VERSION` 2→3), T-057…T-064, T-066 — все слиты в `main` (`6a13ea5`), CI зелёный; T-065 docs-уборка выполнена. Открытого MVP-техдолга перед Stage 4 нет. Пост-MVP-пункты (FR-03 — ранее T-053, WebGL1/Stage 5, звук/гараж/гонка, спектральные стенды, физический DShot bit-bang, FIFO BMI270, MSP_DATAFLASH_READ) в техдолг MVP не входят.

| ID | Задача | Зона | Статус | Ветка / PR |
|---|---|---|---|---|
| T-055 | **Контракт (оркестратор, ADR-030):** spawn-поза в `cp_desc` (`spawn_pos/spawn_rot`), `CP_STATE_FLAG_*`, `cp_state.pt_err_count`, `turbulence_seed` reserved, `loop_rate_hz` единицы; `MT_API_VERSION 0x0110`, `CP_API_VERSION 0x0110` | Оркестратор (`include/mt_api/core_physics.h`, `mt_types.h`, `mt_api.h`, `fc_sitl.h`); реализация — T-061 | done (правки в main) | `docs/adr/ADR-030-stage3-contract-spawn-flags-err.md` |
| T-056 | **Контракт (оркестратор, ADR-031):** `fc_tune_params` (append-only в `fc_config`), единицы `loop_rate_hz` (config/stats — Гц, outputs — кГц), `FC_SITL_ABI_VERSION 3` | Оркестратор (`include/mt_api/fc_sitl.h`); реализация — T-062 | done (правки в main) | `docs/adr/ADR-031-fc-sitl-abi-unit-tuning.md` |
| T-057 | **Рендер R1:** `SURF→GRID`/консервативный PVS для >512 ячеек (снять ограничение all-visible), исправление привязки SURF→ячейка в компиляторе + регрессионный PVS-тест; `pvs_compress` схема/валидатор | Dev-D/Dev-H (`tools/mtlvl_build.py`, `tools/mtlvl_schema.py`, `src/render/rr_level*.c/.h`, `tests/`) | done | PR #58 (squash-merged `d9a2cc4`); ветка `task/T-057-render-pvs`; `tools/mtlvl_build.py` (снят лимит 512, XZ-фильтр/DDA, бюджеты 8192 ячеек/2M пар, AABB-привязка SURF, `pvs_compress` в схеме 1.1), уровни/стресс/`level_render_hashes` перегенерированы согласованно (race_ring `content 0x6b4999df9dd8cf6c`, bando `0xb4b1f0718ac0a482`, stress `0x2262468b75b42dbf`); `test_mtlvl_build` 1400/0, ctest 35/35, slow 2/2, render_golden 569/0, stress 145/0; CI 7/7 PASS |
| T-058 | **Рендер R2:** `rr_level_raycast` для convex/trimesh (сейчас OBB-приближение/skip) + тесты | Dev-D (`src/render/`, `tests/unit/`) | done | PR #59 (squash-merged `f56817b`); ветка `task/T-058-level-raycast`; точный convex-рейкаст по плоскостям для единственного convex-коллайдера, trimesh — консервативный OBB (канон COLL v1 без per-collider counts/меша); `mtlvl_unit` 1200/0, ctest 35/35; CI 7/7 PASS; ограничения канона зафиксированы |
| T-059 | **Рендер R3:** `state_changes` merge/инстансинг статики (стресс-сцена 425 → ориентир ≤120; не гейт Stage 3, но техдолг) | Dev-D (`src/render/`) | done | PR #63 (squash-merged `6a13ea5`); ветка `task/T-059-state-changes`; runtime-merge статики в world-space батчи: stress DC 210→7, state_changes 425→11; уровни state_changes 25–43, DC 19–64; golden/SSIM 569/0, stress 145/0, core_unit 1192/0; CI 7/7 PASS |
| T-060 | **Рендер R4:** паритет `rr_ref`/GL: `INFO.horizon_color` в шейдере/«каноническое небо»; включение detail-варианта `world_lightmap` для `SURF.flags` (сейчас `flags=0`) | Dev-D (`src/render/`, `shaders/src/`, `tools/shader_gen.py`, `tests/`) | done | PR #62 (squash-merged `d4d122f`); ветка `task/T-060-ref-gl-parity`; `sky.glsl` использует `INFO.horizon_color` (+`rr_ref`), detail-вариант `world_lightmap` включается по `MATL.detail_tex` (race_ring 1/21, bando 13/27), GL R8 → `GL_LUMINANCE`, golden `rr_ref_hash` перегенерированы согласованно; `render_golden_test` 569/0 (mean 0.999842/min 0.999701), stress 145/0, ref_unit 87/0, core_unit 1149/0; CI 7/7 PASS (был фикс wasm-node `13a9195`) |
| T-061 | **Контракт-реализация (Dev-A/Dev-I/Dev-G):** потребление ADR-030: `cp_reset`/`cp_validate` spawn-поза, `cp_fill_state` `CP_STATE_FLAG_*` и `pt_err_count`, комментарий `turbulence_seed`; `mt_api_version_string` (реализация/строка "1.1"); тесты; golden `cp_*`/детерминизм 6/6 | Dev-A/Dev-I/Dev-G (`src/core/physics/`, `src/app/`, `tests/unit/`) | done | PR #57 (squash-merged `88ff510`); ветка `task/T-061-mtapi-adr030`; `cp_world.c`: spawn-поза/валидация, `CP_STATE_FLAG_*`, `pt_err_count`, комментарий `turbulence_seed`; `ctest 35/35` (golden не изменились), check_* PASS; CI 7/7 PASS |
| T-062 | **Контракт-реализация (Dev-C/Dev-I):** потребление ADR-031: cleanroom читает `cfg.tune` (0=default) + валидация; `fc_betaflight.c`/`fc_stub.c`/`mt_sim_fc.c` — нулевой `tune`, `FC_SITL_ABI_VERSION=3`; тесты `fc_sitl_unit`; golden `hover_fc`/`hover_bf` не меняются | Dev-C/Dev-I (`src/fc_sitl/`, `src/app/`, `tests/unit/`) | done | PR #56 (squash-merged `30741fd`); ветка `task/T-062-fc-tune-abi`; cleanroom читает/валидирует `cfg.tune` (0=default), betaflight/stub — комментарии, `mt_sim_fc` обнуляет tune; `fc_sitl_unit` 310/0, ctest 35/35 (cleanroom) + 34/34 (stub), `hover_fc` golden `0x84808355567409FC` не изменился; betaflight локально PENDING (CI 7/7 PASS) |
| T-063 | **Инструменты B:** валидатор V-05/V-08 (тримеш-проверки по `.mtmesh` из `--asset-dir`), V-32 decoder `.mtlvl → JSON` (round-trip), полный движок JSON Schema 2020-12 (или чёткое обоснование подмножества + тест) | Dev-H (`tools/mtlvl_schema.py`, `tools/mtlvl_build.py`, `tests/tooling/`) | done | PR #61 (squash-merged `b95010b`); ветка `task/T-063-validator-assets-schema`; `tools/json_schema_2020.py` (Draft 2020-12, stdlib), `tools/mtlvl_decode.py` (V-32 round-trip), V-05..V-08 по `.mtmesh` из `--asset-dir`, `mtool decode`; `test_mtlvl_t063` 81/0, test_mtlvl_build 1361/0, ctest 37/37; CI 7/7 PASS |
| T-064 | **Каталог props:** наполнение `assets/props/<ns>/<cat>/<id>/` (`prop.json`, `.mtmesh`, `.mttex`, `catalog.json`) реальными переиспользуемыми пропами MVP-уровней (по ресерчу 01 §14) + тест | Dev-H (`assets/props/`, `tests/tooling/`) | done | PR #60 (squash-merged `ca9aeeb`); ветка `task/T-064-props-catalog`; `assets/props/` 82 файла/16 пропов (`catalog.json`, `prop.json`, `.mtmesh`/`.mttex`, `gen/*`, `tools/props_catalog_build.py`), `test_props_catalog` 992/0, ctest 36/36; CI 7/7 PASS; уровни не менялись |
| T-065 | **Docs/уборка:** актуализировать устаревшие секции handoff/STATUS («Уровни on hold», «Следующий шаг», «Что отложено», V-32, state_changes и т.п.) под фактическое состояние | Оркестратор (docs) | done | `docs/handoff/render_retro.md` актуализирован (V-32/T-059/T-060/T-063/T-064, «Что отложено», «Следующий шаг», убран on-hold по уровням); STATUS обновлён |
| T-066 | **Остаток ADR-030 §6:** реализация `mt_api_version_string()` (строка "1.1"), тест контракта версии, CMake-цель `mt_api` | Dev-I/Dev-G (`src/app/`, `tests/unit/`, `CMakeLists.txt`) | done | PR #64 (squash-merged `3d6b6c8`); ветка `task/T-066-mt-api-version`; `src/app/mt_api_version.c`, `test_api_version.c`, ctest 38/38 cleanroom / 37/37 stub; CI 7/7 PASS |

## Внеплановый техдолг (вне Stage 4)

| ID | Задача | Зона | Статус |
|---|---|---|---|
| T-079 | **Исправление битой кодировки (mojibake) во всех файлах + тест-регресс:** исправлены 6 файлов (44 строки/225 сегментов: `tools/gen_osd_font.py`, `src/fc_sitl/fonts/fc_osd_font_data.c/.h`, `shaders/src/alpha_test.glsl`, `shaders/src/world_lightmap.glsl`, `src/render/rr_cpu_api.c`) — только символы комментариев/докстрингов, код/функционал не менялись; добавлены `scripts/check_mojibake.py` и ctest `encoding_hygiene_test` (скан всех текстовых файлов, самотест CP1251/Latin1 mojibake, без ложных срабатываний на типографику; узкое исключение — пример-цитата в строке T-079 `STATUS.md`); `test_shader_gen.py` нормализует mojibake архива `research/` при сравнении; документировано в `docs/handoff/ci_testing.md` | Dev-G/Dev-H (весь репозиторий, кроме `research/`, `third_party/`) | done: PR #73 (squash-merged `f476993`), ветка `task/T-079-mojibake-fix`; коммиты `b026895`, `9da1f3e`, `b72bf1e`; перегенерация `gen_osd_font.py` даёт `fc_osd_font_data.{c,h}` байт-в-байт; ctest 45/45, `check_mojibake` OK (534 файла), check_deps/flags/symbols OK; CI 7/7 PASS |
| T-138 | **Расширение `check_mojibake` на артефакты LLM-генерации (запрос PO):** в существующий гейт добавить детерминированное обнаружение посторонних символов: CJK/Hiragana/Katakana/Hangul/полноширинные формы; смешение кириллицы и латиницы в одном слове (гомоглифы `a/а`, `o/о`, `c/с`, `y/у`, `x/х` и др.); невидимые формат-символы U+200B/200C/200D/2060/00AD/200E/200F; уже ловимые U+FFFD/BOM/невалидный UTF-8 сохранить. Тесты — только stdlib, без ИИ/сети: синтетические позитив/негатив-кейсы в `tests/tooling/test_encoding_hygiene.py`, AST-проверка «только stdlib», микробенчмарк (10 000 строк < 1 с), существующий ctest-скан репозитория. Исключения: `research/`, `third_party/`, бинарники, легитимная типографика и греческие технические обозначения (`Δ`, `Σ`, `μ`, `φ`); уже существующие артефакты в чужих доках — узкие `KNOWN_ALLOWED` с обоснованием и списком на уборку, а не правки чужих зон. Не редактировать `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`, `include/mt_api/` | Dev-G/Dev-H (`scripts/check_mojibake.py`, `tests/tooling/test_encoding_hygiene.py`, `docs/handoff/ci_testing.md`) | T-079 (done) | **done** — PR #119 squash-слит в `hy4-p0-parity` коммитом `2462d53`: детекторы `llm-cjk`/`llm-mixed-script`/`llm-homoglyph`/`llm-zero-width`, `encoding_hygiene_test` 71/0, скан 1,7–1,9 с, JSON v2; отдельная уборка задокументированных артефактов — владельцам зон |

## Бэклог будущих ресёрчей (post-MVP; НЕ реализовывать в research-06)

| # | Тема будущего ресёрча | Область | Заметки |
|---|---|---|---|
| FR-01 | Отдельный экран `rates` как в Betaflight: кривые газа (throttle), кривые рейтов (rates) и вращаемая мини-модель квадрокоптера | post-MVP, UI/дизайн + `ui_layer` | Заказ PO 2026-12-18; в research-06 сознательно не реализуется; нужен отдельный Deep-Researcher перед реализацией |
| FR-02 | Мини-модель квадрокоптера в мастере калибровки пульта для проверки стиков (вращение модели при движении стиков) | post-MVP, UI/дизайн + `ui_layer`/HID | Заказ PO 2026-12-18; в research-06 сознательно не реализуется; связана с FR-01 (общая 3D-модель/вращение) |
| FR-03 | **Реальная эмуляция прошивки Bluejay** (BLHeli_S rev 16.7): проверить осуществимость запуска реальной прошивки (эмулятор CIP-51/EFM8BB1/BB2 + периферия АЦП/компаратор BEMF/PCA/таймеры/flash/EEPROM) в контуре симулятора с детерминизмом R1–R15/M8 и бюджетами; учесть GPL-3.0; при положительном решении — реализовать исполнение реальной прошивки Bluejay, регулирующей виртуальные моторы, с возможностью подключения ESC Configurator (BLHeli/Bluejay configurator: настройка/прошивка через виртуальный интерфейс); при отрицательном — обоснованный отказ/ограничение | post-MVP, Dev-B/Dev-C/Dev-H (`src/core/powertrain/`, `src/fc_sitl/`, `tools/`, `docs/current_research/`) + Deep Researcher (ресерч) | Ранее T-053 (переименовано по указанию PO 2026-12-18); требует ресерча (сначала отчёт-ресерч, затем ADR/решение PO); planned — post-MVP |

## Stage 4 — план задач (T-067+, старт 2026-12-17)

**Цель Stage 4 (ORCHESTRATOR §5):** камера, аналоговый тракт/постобработка, OSD (2 режима), UI,
ввод (HID/геймпад/клавиатура), без звука; гейт — сценарий «меню → пресет → уровень → полёт →
пауза» на Windows, ввод ≤4 мс (desktop). Зоны: Dev-E (`src/ui/`, `src/ui/camera/`, `assets/ui/`),
Dev-D (`src/render/`, `shaders/`, `tools/`), Dev-F (`src/platform/hid/`), Dev-I (`src/app/`).

**Решения PO/оркестратора (2026-12-17):**
- **UI:** требуется ресёрч по дизайну — сделать макеты основных экранов UI (HTML/CSS — design-time,
  не рантайм; рантайм — императивный `ui_layer` на C по `research/06_camera_ui`); до реализации UI.
- **Камеры/линзы:** нужен дополняющий мини-ресёрч по линзам популярных аналоговых FPV-камер
  (реальные параметры, если доступны) и реализация нескольких самых популярных камер с разными
  характеристиками.
- **Тестовые картинки** (те же ракурсы `race_ring`/`bando` с аналоговыми искажениями + помехами +
  OSD) — после реализации камеры, OSD и постобработки, **но до оконной реализации** (`mt_app`/окно).
- **Позиция пилота (влияет на SNR)** — вопрос открытый; решить после полной реализации аналогового
  видеотракта; предварительно «дом пилота» = точка спавна (см. «Открытые вопросы Stage 4»).

**Решения PO по OSD (2026-12-18):**
- Глифы стартовой картинки в собственном шрифте пока не рисуем — позже будет своя картинка;
  отдельная задача **T-078**: загрузка стартовых картинок/логотипов и шрифтов через Betaflight
  Configurator.
- Все остальные несостыковки OSD исправляем: кодировка пикселей шрифта по канону
  MAX7456/Betaflight (`00`=чёрный/фон, `10`=белый=2, `01`/`11`=прозрачный) и конвертер `.mcm`
  (256×64 = 16 384 Б, 54 данных + 10 паддинг) ↔ компактный шрифт (256×54 = 13 824 Б) — задача
  **T-077** (до/параллельно T-071).
- Вне Stage 4 в техдолг добавлена **T-079**: исправление всей битой кодировки (mojibake) в файлах
  репозитория — только кодировка, без изменения кода/функционала.

**Решения PO по OSD/VTX (2026-12-18, раунд 2; ADR-034…ADR-036):**
- **Фон OSD-шрифта:** прозрачный (код `1`), белые штрихи (`2`), чёрная обводка 1 px (`0`) —
  исправляем на уровне шрифта; палитра/рендерер уже поддерживают (ADR-034, задача **T-080**).
- **Порядок OSD/VTX (ADR-035, `render_retro` v0.5, `RR_API_VERSION 0x0230`):** **3 прохода** —
  Pass 1 оптика (линза/CA/виньетка) → OSD «реалистичный» → Pass 2 VTX-помехи (шум/снег/синхро/
  chroma/ringing/ghost/AGC/interlace/dirt/saturation/виньетка) → Pass 3 грейд/display
  (+скан-линии HIGH/dither). «Реалистичный» OSD получает помехи VTX (включая полный снег),
  «читаемый» (`RR_FLAG_OSD_READABLE`) — полностью чистый overlay после Pass 3. `NO_POST`
  по-прежнему обходит все проходы (golden не меняются). PO сознательно допустил 3 fullscreen-прохода.
- **Радиотракт Stage 4 (T-082):** динамический SNR каждый кадр (`mt_link_eval` от позиции/
  ориентации дрона и пилота: дистанция, окклюзия/Френель по геометрии уровня, поляризация,
  multipath); **дом пилота = точка спавна уровня** (OQ-1 решён предварительно/для Stage 4);
  мощность VTX/антенны — из пресета дрона.
- **Камера-эффекты Stage 4 (ADR-036, `render_retro` v0.6, `RR_API_VERSION 0x0240`):** motion blur
  (`MT_POSTF_MOTION_BLUR`) и rolling shutter (`MT_POSTF_ROLLING_SHUT`) — задача **T-083**;
  `MT_POSTF_FREEZE` PO не выбрал (не реализуем в Stage 4).

**Решение PO по T-074 (2026-12-18):**
- Дизайн-концепция UI утверждена: **«night-crt-osd»**; шрифт — **IBM Plex Sans** (растровый атлас,
  не браузерный/TTF в рантайме).
- Перед T-074 запускается дополнительный Deep-Researcher **`06_ui_design_night_crt`**
  (`docs/current_research/06_ui_design_night_crt/`): детальные HTML/CSS-макеты всех экранов
  (главный, выбор уровня/трассы, выбор пресета дрона, настройки — интерфейс/графика/OSD/ввод/дрон,
  отдельный экран PID/рейтов — дизайн сейчас, реализация post-MVP; приблизительный гараж —
  post-MVP), отдельные элементы (окна/модалки/переключатели со стрелками и т.д.), несколько
  различающихся вариантов «night-crt-osd», показ на 640×360 / 1280×720 / 1920×1080 и
  **настоящий растровый атлас IBM Plex Sans**, который будет использоваться в реализации.
- Ресёрч **дополняет** `research/06_camera_ui` и `docs/current_research/05_ui_design` и не
  отменяет их.
- **T-074 пока не начинать:** остановиться после приёмки ресёрча `06_ui_design_night_crt`;
  старт T-074 — только по отдельному указанию PO после приёмки.
- **Статус ресёрча 06 (2026-12-18): ПРИНЯТ PO и слит в `main` (PR #78, squash-merge
  `d40bceb`, ветка `research/06-ui-design-night-crt`, отчёт `report.md` — `final`).** Закрыты TODO 1–3 (мастер
  калибровки/биндинги, индикаторы стиков, скроллбары), `previews/` (26 PNG), исправлена
  PID-таблица (левая сетка + пунктирные границы ячеек); учтено ревью UI PO: ellipsis +
  тултип полной строки (пунктир), tip «?» (пунктирная обводка), модалки по высоте контента +
  TEXT BOX со скроллом; раунд 2 ревью UI: ellipsis без уменьшения кегля, tip «?» по высоте
  строки с тонкой пунктирной обводкой и цветом текста, тултип 0 мс с движением за мышью,
  исправлен масштаб шрифта на 1920×1080/4K (CSS zoom вместо transform + 9 страйков 8–48 px,
  2.84 МиБ VRAM), единые плашки; финальный полный прогон оркестратором — 210 снимков
  (`bad=0`, `empty=0`, `audit_layout with_issues=0`), проверки PASS; см.
  `docs/current_research/06_ui_design_night_crt/report.md`.
- **Пометка PO для реализации T-074:** pixel-perfect **НЕ требуется** — в макете могут
  встречаться мелкие косяки; цель — максимальная схожесть с макетом «на глаз».
- T-074 разблокирована по ресёрчу; старт — только по отдельному указанию PO (новые задачи
  без указания не начинать).

| ID | Задача | Зона | Зависимости | Статус |
|---|---|---|---|---|
| T-067 | **RESEARCH (Deep Researcher, T3):** мини-ресёрч по линзам/камерам популярных аналоговых FPV-камер — 7 моделей (Caddx Ratel 2, Foxeer Predator 5 M8/M12, Toothless 2, RunCam Phoenix 2 SP V3 / Standard, Micro Eagle, Caddx Ant), факты с источниками и оценки разделены; предложены 5 профилей P1–P5 (HFOV 122–150°, k1/k2 — оценки) для T-069; errata `camera_shaders.md` §1.2; отчёт `docs/current_research/04_fpv_lenses/report.md` + `profiles.json` | Deep Researcher (`docs/current_research/04_fpv_lenses/`) | — | done: PR #65 (squash-merged `270f2d4`), ветка `docs/T-067-fpv-lenses-research`; CI 7/7 PASS; открытые вопросы OQ-A/OQ-B (модель сенсора 1/3", k1/k2 — оценки) |
| T-068 | **RESEARCH/дизайн (T3/Dev-E):** ресёрч по дизайну UI — HTML/CSS-макеты (design-time) **5 концепций** (night-crt-osd, industrial-utilitarian, aviation-2000s, magazine-dark, daylight-contrast), экраны MAIN/LEVELS/FLIGHT/PAUSE/SETTINGS + модалки, RU/EN, виртуальный холст 1280×720, учтены ограничения стека (примитивы draw-list, 9-slice, растровые атласы, без blur/теней/градиентов); галерея `concepts/index.html`, отчёт `docs/current_research/05_ui_design/report.md`; рекомендация Deep Researcher — концепция 1, **выбор за PO** | Deep Researcher / дизайн + Dev-E (`docs/current_research/05_ui_design/`) | — | done: PR #66 (squash-merged `e77e402`), ветка `docs/T-068-ui-design-research`; CI 7/7 PASS; **review: ждёт утверждения концепции PO перед T-074** |
| T-069 | **Camera core (`camera`):** по контракту `camera.h` — линзы/проекция (`mt_lens_solve`, equidistant 120–160°, DFOV-разворот >144°), `mt_cam_build_view`, вибрации, `mt_link_eval`/`mt_analog_from_link`/`mt_analog_defaults`, `mt_post_feature_mask`; **профили камер P1–P5** по решениям PO (OQ-A гибрид: P3 Phoenix 2 SP — 1/2.8" 5.37×4.04, остальные 1/3" 4.8×3.6; OQ-B f из HFOV; k1/k2 — оценки T-067 с `k_source`; 16:9 CROP для P3/P4); модульный API профилей `src/ui/camera/camera_profiles.h`; `camera_unit` 319 + `camera_profiles_unit` 340, ctest 40/40; handoff `docs/handoff/camera.md` | Dev-E (`src/ui/camera/`, `tests/unit/`, `CMakeLists.txt`) | T-067 | done: PR #67 (squash-merged `64e4e3f`), ветка `task/T-069-camera-core`; CI 7/7 PASS; `check_deps/flags/symbols` OK (camera 4835 инстр., 0 libm); отклонение: `mt_analog_from_link` без счётчика кадров — `noise_seed` детерминированный хеш входов/состояния (рендерер может смешать свой `u_frame`; при необходимости — append-only ADR) |
| T-070 | **Render post + draw-list каркас (`render_retro`):** 2 fullscreen-прохода (analog/distort → grade/display), `lens_k1/k2` (LUT 256×1 R8), FBO A/B, `analog` (`mt_analog_params`, ADR-032) — шум/снег/хрома/синхронизация/ghost/ringing/tear/roll/dirt/AGC/interlace детерминированно, `RR_FLAG_NO_POST` (бит-в-бит прежний результат), выход на backbuffer/present-путь + `rr_capture` после post, draw-list (`rr_draw.c`: арена 4096+32768 Б, `RR_PASS_UI`, QUAD/LINE/GLYPH/TEXT, сортировка по layer, overflow), `post_distort.glsl` расширен (12/25/50 сохранены) | Dev-D (`src/render/`, `shaders/`, `tools/shader_gen.py`, `tests/`) | T-069, ADR-032 | done: PR #68 (squash-merged `d40ed9e`), ветка `task/T-070-render-post-drawlist`; ctest 41/41 (43,5 с), `render_golden_test` 569/0 (SSIM/золотые не менялись), `render_stress_scene_test` PASS, `render_retro_core_unit` 1325/0, `render_retro_post_gl_test` 42/0, `shader_gen_test` 769/0; check_deps OK (14), check_flags OK (28), check_symbols OK (8/57 612); CI 7/7 PASS; ограничения: CPU `rr_ref` post/UI не реализует (NO_POST паритет сохранён), OSD-композит/Glyph-атлас/шрифт — T-071; `MT_POSTF_MOTION_BLUR/ROLLING_SHUT/FREEZE` во shader не реализованы; capture-after-post читает default framebuffer (на не-Windows headless не проверялось; T-075 — backbuffer ≥ viewport) |
| T-077 | **OSD: совместимость шрифта с MAX7456/Betaflight:** исправить кодировку пикселей в `tools/gen_osd_font.py` по даташиту MAX7456 (`00`=чёрный, `10`=белый=2, `01`/`11`=прозрачный), регенерировать `src/fc_sitl/fonts/fc_osd_font_data.c`, тест кодов пикселей; конвертер `.mcm` (256×64 = 16 384 Б, 54 данных + 10 паддинг) ↔ компактный шрифт 256×54 = 13 824 Б (импорт/экспорт Configurator, `rr_osd_set_font`/`fc_osd_upload_glyph`); доки/комментарии привести к канону; без изменения `include/mt_api` | Dev-H/Dev-C (`tools/`, `src/fc_sitl/fonts/`, `tests/`) | — | done: PR #69 (squash-merged `db0cd96`), ветка `task/T-077-osd-font-mcm-compat`; коммиты `21ed556`, `91750e3`, `1b57ef5`; `tools/osd_mcm.py`, `tests/tooling/test_osd_mcm.py` (52/0); CI 7/7 PASS; ctest 42/42 (оркестратор на merged main) |
| T-071 | **OSD-композит (2 режима):** `fc_osd_frame` 30×16 → OSD-квады, атлас 256×512 R8 (декодер по канону MAX7456: 0=bg, 1/3=прозрачный, 2=white), 12 Гц, «реалистичный» burn-in и «читаемый» overlay, `RR_FLAG_OSD`, тесты; переключение режимов — `RR_FLAG_OSD_READABLE` (ADR-033: `RR_API_VERSION 0x0220`, render_retro v0.4) | Dev-E/Dev-D (`src/ui/`, `src/render/`, `tests/`) | T-070, T-077; ADR-033 (done) | done: PR #70 (squash-merged `9c15df1`), ветка `task/T-071-osd-composite`; коммиты `10df7fe`, `57394b9`, `01a6299`, `d5184be`, `3128996`, `29e7481`; `rr_osd_*` в `rr_core.c`, `osd_glyph.glsl`; `render_retro_core_unit` 1461/0, `render_retro_post_gl_test` 106/0, `shader_gen_test` 780/0, `render_golden_test` 569/0, `render_stress_scene_test` 145/0 (strict 146/0); WASM 33/33; CI 7/7 PASS; ctest 42/42 (оркестратор) |
| T-078 | **Загрузка стартовых картинок/логотипов и шрифтов через Betaflight Configurator:** путь Font Manager (`MSP_OSD_CHAR_WRITE` → `fc_osd_upload_glyph`) и загрузка `.mcm` в SITL до виртуальной NVM MAX7456/`fc_osd_font` → `font_rev` → атлас OSD; поддержка стартовой картинки/логотипа (глифы 160…255, 24×4), загружаемой через Configurator; e2e/unit-тесты, обновление атласа по `font_rev`; собственные глифы стартовой картинки не рисуем (позже — своя картинка) | Dev-C/Dev-I/Dev-E (`src/fc_sitl/`, `src/render/`, `tests/`, `tools/`) | T-077, T-071 | done: PR #71 (squash-merged `dbbaec9`), ветка `task/T-078-osd-configurator-upload`; коммиты `1c762f0`, `e855c0a`, `8841b09`, `9fbf82d`; патч 0023 (NVM `nvm_generation`, `bf_host_osd_font_init`, сброс `fontIsLoading`), синхронизация `fc_osd_font`/`font_rev` после `MSP_OSD_CHAR_WRITE`, `tools/upload_osd_font.py` (TCP 127.0.0.1:5761, `.mcm`→MSP, `--logo`), `fc_msp_bridge_osd_frame/osd_font`, тесты `fc_sitl_bf_osd_upload` (308/0), `fc_sitl_bf_bridge` (119/0), `mtool_upload_osd_font_test` (36/0); ctest 43/43, render_golden 569/0, CI 7/7 PASS; отклонение: MAX7456 Betaflight заменяет 0xFF→пробел (95 глифов логотипа в VRAM), MSP_DP не поддерживает MSP_OSD_CHAR_WRITE (шрифт через `fc_osd_upload_glyph`) |
| T-072 | **Генератор тестовых PNG (аналог + OSD + помехи):** те же 14 ракурсов `race_ring`/`bando` (`tests/fixtures/rr_ref/level_render_cameras.json`) с аналоговыми искажениями, шумом/помехами и OSD; CLI-флаги (`--analog`/профиль/SNR, `--osd`), детерминизм, 640×360 и 1920×1080; тесты/эталоны | Dev-D/Dev-H (`tools/`, `tests/tooling/`, `src/render/ref` при паритете) | T-069, T-070, T-071; **до T-075** | done: PR #72 (squash-merged `ddb0834`), ветка `task/T-072-test-frames-png`; `tools/mt_test_frames.c` (реальный GL-путь `render_retro`, 14 встроенных камер, `--profile/--analog/--snr` −150..100, `--osd/--no-osd/--osd-readable`, `--camera-profile P1..P5`, `--width/--height` до 1920×1080, `--report`, свой PNG-энкодер), `tests/tooling/test_test_frames.py` (`mt_test_frames_test` 259/0, strict 260/0); ctest 44/44, `render_golden_test` 569/0, `render_stress_scene_test` 145/0, check_deps OK (14)/check_flags OK (29)/check_symbols OK (8/59 918); CI 7/7 PASS; ограничения: capture-after-post только Windows/реальный GL (headless pbuffer 1×1), пиксельные golden не хранятся (детерминизм в пределах платформы + структурные/пороговые проверки) |
| T-080 | **OSD-шрифт: прозрачный фон + чёрная обводка (ADR-034):** глифы инициализируются кодом `1` (прозрачный), белые штрихи `2`, чёрная обводка 1 px `0` (8-соседняя дилатация, клип 12×18); `to_bytes()` допускает 0/1/2; перегенерирован `src/fc_sitl/fonts/fc_osd_font_data.c` (8 798 пикс. `0`, 40 283 `1`, 6 215 `2`, кода 3 нет); тесты T-077 обновлены (разрешены 0/1/2, требуют фон/обводку/белый); `.mcm` round-trip сохранён; визуально `mt_test_frames` — прозрачный фон + обводка; `docs/handoff/fc_sitl.md` | Dev-H/Dev-C (`tools/`, `src/fc_sitl/fonts/`, `tests/`, `docs/handoff/`) | ADR-034 (done); независимо от T-081 | done: PR #74 (squash-merged `6727892`), ветка `task/T-080-osd-font-transparent-outline`; коммиты `430296e`, `df1ef81`; перегенерация дважды идентична; `fc_sitl_unit` 319/0, `mtool_osd_mcm_test` 56/0, `fc_sitl_bf_osd_bb` 236/0, ctest 45/45; CI 7/7 PASS; отклонение: в `test_test_frames.py` порог `mean_abs 2.0→0.5` (факт 0.715, пиксели OSD под пост-эффектами) |
| T-081 | **Render: 3-проходный пайплайн оптика → OSD → VTX → грейд/display (ADR-035, `render_retro` v0.6/0x0240):** `post_optics` (LUT-дисторсия, CA/`RR_NO_CA`, линзовая виньетка) → «реалистичный» OSD в postA → `post_vtx` (весь аналоговый канал + clean-вариант `RR_POST_VTX_CLEAN`) → `post_grade` (грейд/скан-линии HIGH/dither); «читаемый» OSD чистый после Pass 3; `RR_FLAG_NO_POST` бит-в-бит; postB ленивый, пересоздаётся resize/quality, освобождается в shutdown; `shader_gen` 13 программ/27 вариантов/54 файла, 18 bindings; mock/real GL тесты; `mt_test_frames`/test; handoff/perf | Dev-D/Dev-H (`src/render/`, `shaders/`, `tools/`, `tests/`, `docs/handoff/`, `docs/perf/`) | ADR-035 (done); до T-075/T-083 | done: PR #76 (squash-merged `63b5c46`), ветка `task/T-081-osd-vtx-three-pass`; коммиты `186249e`, `29f5b58`; `render_retro_core_unit` 1477/0, `render_retro_post_gl_test` 133/0, `render_retro_shader_unit` 1746/0, `shader_gen_test` 878/0, `mt_test_frames_test` 280/0 (strict 281/0), `render_golden_test` 569/0, `render_stress_scene_test` 145/0 (strict 146/0); замеры RX550 720p: no_post 0.2075 мс, clean 0.5510 мс, analog 1.0790 мс; CI 7/7 PASS; ограничения: `MT_POSTF_MOTION_BLUR/ROLLING_SHUT/FREEZE` не реализованы (T-083/не выбрано), `gpu_ms/cpu_ms=0`, `vram_estimate_kb` без ленивого postB |
| T-082 | **Радиотракт/VTX в Stage 4:** новый модуль `src/app/video_link.c/.h`: динамический SNR каждый кадр через `mt_link_eval` (позиция/ориентация дрона из `cp_state`, пилот/дом = точка спавна уровня, дистанция, бинарная окклюзия 0/1 по `rr_level_raycast` + Френель ≤5 лучей/кадр, поляризация, multipath/fade), `mt_analog_from_link` с детерминированными AGC/freeze-state; VTX/антенны в `presets/*.json` + парсер `mt_preset` (3" 23 дБм, 5" 27 дБм, 7" 30 дБм; RHCP 2 dBi, cable 0.5 дБ — оценки классов); helper `mt_vl_home_from_mtlvl` (SPWN); тесты | Dev-I/Dev-E/Dev-H (`src/app/`, `presets/`, `tests/unit/test_video_link.c`, `docs/handoff/`) | T-081 (для интеграции в рендер — T-075/T-076) | done: PR #75 (squash-merged `500fd56`), ветка `task/T-082-radio-link-vtx`; коммиты `07d9022`, `e63c7e4`; `video_link_unit` 229/0, ctest 46/46, `render_golden_test` 569/0, check_* OK; CI 7/7 PASS; ограничения: окклюзия бинарная 0/1 (отрезок укорочен на 0.02 м), vel/ang_vel в модели не участвуют, VTX/антенны — оценки, интеграция в окно/цикл — T-075/T-076 |
| T-083 | **Камера-эффекты Stage 4: motion blur и rolling shutter (ADR-036, `render_retro` v0.6, `RR_API_VERSION 0x0240`):** motion blur — варианты `post_optics/motion` и `no_ca_motion` (4 тапа без `textureLod`, NDC→UV `*0.5`, `mix(c0, acc*0.25, clamp(len*80,0,0.7))` в Pass 1 до OSD); rolling shutter — `u_roll` в VS 6 scene-программ (`clip.x += roll_shear*clip.y; clip.y += roll_shift_y*clip.w`), OSD/UI/sky не искажаются; валидация конечности полей (NaN/Inf→`RR_ERR_INVALID`), clamp [-1,1]; нули/флаг 0/`NO_POST` бит-в-бит как T-081; `mt_test_frames` flags `--motion-x/y`, `--roll-shear/shift-y`; `shader_gen` 13 программ/29 вариантов/58 файлов | Dev-D/Dev-E (`src/render/`, `shaders/`, `tools/`, `tests/`, `docs/handoff/`, `docs/perf/`) | ADR-036 (done), T-081 | done: PR #77 (squash-merged `daf641d`), ветка `task/T-083-motion-blur-rolling-shutter`; коммиты `6d2523e`, `8ae6f78`, `45040dc`; `render_retro_core_unit` 1549/0, `render_retro_post_gl_test` 173/0, `render_retro_shader_unit` 1856/0, `shader_gen_test` 966/0, `mt_test_frames_test` 325/0 (strict 326/0), `render_golden_test` 569/0, `render_stress_scene_test` 145/0 (strict 146/0); замеры 720p RX550: clean 0.5622 мс, motion 0.7051 мс (+25.4%), roll 0.5988 мс (+6.5%); ctest 46/46, check_deps/flags/symbols/mojibake OK; CI 7/7 PASS; ограничения: `MT_POSTF_FREEZE` не реализован, CPU `rr_ref` motion/roll не паритетен, `sky.glsl` без rolling shutter, motion blur — экранный сдвиг без velocity buffer/параллакса |
| T-073 | **`platform_hid`:** desktop HID пульт ELRS/Crossfire (USB HID; SDL3 3.4.22 + встроенный HIDAPI, ADR-037; git submodule `third_party/SDL`), геймпад-fallback, клавиатура, JSON-профили/калибровка, SPSC-кольцо → ZOH на тик, failsafe, тест задержки ≤4 мс; web-заглушка | Dev-F (`src/platform/hid/`, `tests/unit/`) | **ADR-037 (done)**; старт по решению PO 2026-12-18 | done — PR #80 (squash-merged `d997790`), ветка `task/T-073-platform-hid`; SDL3 submodule `third_party/SDL` `release-3.4.22` (`4efb4a0d`); `platform_hid_unit` 788/0, virtual-only 4304/0, smoke 58/0, bench; ctest 49/49; замер C7 p99 на реальном пульте — PENDING; Linux/Emscripten — не локально |
| T-074 | **UI layer (`ui_layer`):** экраны `MAIN`/`LEVELS`/`FLIGHT`/`PAUSE`/`SETTINGS` (+модалки), PID/рейты/гараж — дизайн-макеты по ресёрчу `06_ui_design_night_crt` (утверждено PO: `night-crt-osd`, IBM Plex Sans), RU/EN, полу-immediate `ui_build`/`ui_emit`/`ui_update`/`ui_input_key`, ассеты `assets/ui/` (9-slice/иконки/9 страйков атласов/manifest), golden `ui_build_hash`, тесты. **Не pixel-perfect:** мелкие косяки макета допустимы; добиться максимальной схожести «на глаз» | Dev-E (`src/ui/`, `assets/ui/`, `tests/`) | T-068, T-070, **ресёрч 06 (принят PO 2026-12-18, PR #78), ADR-038 (done)** | done — PR #79 (squash-merged `2198715`), ветка `task/T-074-ui-layer`; `ui_layer.h` v2 (ADR-038), экраны/калибровка/биндинги/стики/тултипы/скроллбары/гараж, `assets/ui/` (9 страйков R8 + PNG + icons/panels/manifest, 2.88 МиБ, 4.50 % VRAM), `ui_layer_unit` 348/0, ctest 5/5 (UI+HID+headers), виртуальный HID 2/2; не pixel-perfect; отклонения: `deadzone_permille` uint8 50..255, switch_mask uint8 наружу, garage voltage check; GARAGE/PID — дизайн-уровень |
| T-075 | **`mt_app`: первая картинка в окне:** видимое окно на SDL3 (ADR-037), GL-контекст, главный цикл (тик 8 кГц + рендер), загрузка пресета/уровня `.mtlvl`, камера из `cp_state`, `rr_render_frame` + present, выход; фактический backbuffer/viewport; контракт `font_rev → rr_osd_set_font` | Dev-I (`src/app/`, `src/platform/`) | T-069, T-070, T-071, T-072, T-081 (done); старт после интеграции SDL3 в T-073 (решение PO 2026-12-18) | done — PR #81 (squash-merged `2a3435d`), ветка `task/T-075-mt-app-window`; SDL3-окно/GL, `mt_app` (пресет/`.mtlvl`, `cp_world`+`fc_ctx`, камера, `video_link`, OSD `font_rev→rr_osd_set_font`, `rr_render_frame`+present, PNG), headless/GL smoke; ctest 52/52 (smoke 30/30, GL smoke 10/10, GTX 1050 Ti 720p 1893–2228 fps vsync0 / 60.47 fps vsync1); CI без submodule SDL — `mt_app_gl_smoke` SKIP 77, workflow не менялся; UI/HID/сценарий — T-076 |
| T-076 | **`mt_app`: сценарий Stage 4:** «меню → пресет → уровень → полёт → пауза» на Windows, ввод → FC/RC, UI/OSD, настройки, e2e-smoke | Dev-I (`src/app/`, `tests/`) | T-073, T-074, T-075 (done) | done — PR #82 (squash-merged `34d7782`), ветка `task/T-076-stage4-scenario`; сценарий Stage 4 (меню → пресет → уровень → полёт → пауза/модалка/выход), HID → FC/RC, UI/OSD (9 страйков, `assets/ui`), настройки `settings_ui.json`, калибровка/биндинги, `mt_app_e2e` 76/0, `mt_app_gl_smoke` 19/0, ctest 53/53; 720p vsync0 медиана 841 fps; тестовые PNG в `output/` (9 шт., не в репо); отклонения: `app_calibration_shim` (обход бага T-074 `ui_calib.c`, нужна T-084), `UI_REQ_SAVE_RECORDS` no-op, OSD cleanroom пустой, события resize/focus/close не автотестированы |
| T-084 | **Фикс T-074:** `src/ui/ui_calib.c` шаг 1→2 вызывает `hid_calibration_begin` (T-076 вынужден иметь `app_calibration_shim`); исправить и убрать shim после перепроверки | Dev-E (`src/ui/`, `tests/`, минимально `src/app/mt_app.c` для удаления shim) | T-074; найдено в T-076 | done — PR #83 (squash-merged `bb6159f`), ветка `task/T-084-ui-calib-fix`; `hid_calibration_begin` один раз в enter; min/max/center/finish + `hid_set_profile`; shim удалён; `ui_layer_unit` 406, `mt_app_e2e` 90, ctest 53/53, virtual-only 52/52; калибровочные PNG пересняты без изменений |
| HR-UI | **Human-Review Session по UI (до AUDIT-009):** показать PO реализованный UI/сценарии (меню, пресет/уровень, полёт/OSD/стики, пауза/модалки, настройки, калибровка, привязки), собрать обратную связь и записать отчёт `docs/reviews/HR-NNN-ui.md`; код не правится | Human-Review Session (PO) | T-074, T-076, T-084 | done — **HR-001-ui.md** (2026-12-19): 19 блокеров (HR-001-01…18,21) + 2 пожелания (HR-001-19…20); визуал 5/5 главный/выбор, полёт 4/5 |
| T-085 | **UI-исправления HR-001 (Dev-E):** модульная переработка виджета строк/стрелок (значение между стрелками; клик только по стрелке, не по всей строке), переключение настроек «Графика», исправление скроллбаров/границ и инверсии колеса (скролл окна под курсором HR-001-19), тултип «?» (высота/цвет/толщина, ховер строго внутри квадрата), переполнение/клиппинг текста (CAMERA PROFILES, Licences, привязки), ховеры во всех интерактивных элементах (HR-001-21), правая стрелка как действие (HR-001-20), навигация/возврат из подэкранов настроек на тот же экран и пункт, привязки (AUX1–AUX4, «канал занят» с деталями, «подтвердить»), полётные плашки/индикаторы стиков/текст armed/THR%/модалка паузы (кнопки рисуются; видимость кнопок — AUDIT-009 A-001, исправление T-090) — HR-001-04…12,16…21 | Dev-E (`src/ui/`, `src/ui/ui_calib.c` по согласованию с T-087, `tests/unit/test_ui_layer.c`, `docs/handoff/ui_layer.md`) | HR-001-04,05,06,07,08,09,10,11,12,16,17,18,19,20,21 | done — PR #84 (squash-merged `3cc56d7`, совместный срез с T-087); закрыты HR-001-04…12,16…21; `ui_layer_unit` 493, ctest 53/53, virtual 52/52, e2e 102; GFX-настройки UI-local (не сохраняются/не применяются к окну — вне контракта ui_layer) |
| T-086 | **Полёт/выбор/спавн/OSD по HR-001 (Dev-I + Dev-C/D):** клик по карточке выбора только выбирает уровень/пресет, старт отдельным действием; стартовая точка не в воздухе (спавн/уровни/пресеты); OSD в полёте реально отображается (убрать заглушку «OSD 30x16…», проверить cleanroom/Betaflight-бэкенд) — HR-001-01,02,03 | Dev-I (`src/app/`), Dev-C/Dev-D (`src/fc_sitl/`, `levels/`, `src/render/` при необходимости) | HR-001-01,02,03 | done — PR #85 (squash-merged `0de4440`), ветка `task/T-086-flight-spawn-osd`; HR-001-01 выбор без старта (сценарий select/e2e), HR-001-02 посадка на опору под SPWN (race_ring 0.085/0.055, bando 0.110; respawns/crashes 0), HR-001-03 cleanroom OSD telemetry (osd_cells 45–52, GL 1480 пикселей OSD); ctest 53/53, e2e 129, gl smoke 27; `SPWN` не менялся, ручная проверка PO/реальный пульт — PENDING |
| T-087 | **HID/калибровка по HR-001 (Dev-F + Dev-E):** калибровка работает с HID-пультом (Radiomaster Pocket), в Input device показывать имя устройства, этап 4 калибровки — все оси, поток ближе к Velocidrone (центры/края стиков, крен/тангаж/газ/рысканье) — HR-001-13,14,15 | Dev-F (`src/platform/hid/`), Dev-E (`src/ui/ui_calib.c`, `src/app/mt_app.c` минимально, тесты) | HR-001-13,14,15 | done — PR #84 (squash-merged `3cc56d7`, совместный срез с T-085); закрыты HR-001-13…15; `platform_hid_unit` 816 SDL / 4333 virtual; реальный Radiomaster Pocket — PENDING (нет устройства) |
| HR-002 | **Human-Review Session по UI (повторная, после HR-001 fixes T-085/T-086/T-087):** показать Windows-сборку `mt_app` и снимки `output/hr-002/` (все достижимые экраны/сценарии), собрать обратную связь, отчёт `docs/reviews/HR-002-ui.md`; код не правится | Human-Review Session (PO) | T-085, T-086, T-087, T-088; **AUDIT-009** (FAIL), T-090, T-091; решение PO по A-002 | **done** — **2026-12-19, отчёт `docs/reviews/HR-002-ui.md` принят**: PO проверил обе сборки (cleanroom `output/hr-002/mt_app.exe`, Betaflight `output/hr-002-betaflight/mt_app.exe`) и реальный Radiomaster Pocket; 8a (модалки) подтверждено/работает; выявлены блокеры HR-002-1…8m и пожелания PP1–PP6, получены ответы Q1–Q15; решение PO по A-002 получено (реализовать разрешение/vsync/окно/качество/HUD/OSD; камеру нет); A-008: реальный пульт проверен PO, выявлены дефекты 8i/8j; пакет HR-002 заведён в T-092…T-103 (planned; не запускались); Stage 4 не готов к AUDIT-010 до исправлений |
| HR-003 | **Human-Review Session по калибровке и привязкам (перед AUDIT-010):** показать PO актуальную сборку и сценарии калибровки HID и привязок (T-099/T-100 и новые возможности T-144/T-145 после их выполнения), собрать обратную связь по удобству, понятности и ошибкам, записать отчёт `docs/reviews/HR-003-calibration-bindings.md`; код не правится | Human-Review Session (PO) | T-099, T-100 (done); T-144, T-145; **до AUDIT-010** | planned — перед AUDIT-010 |
| T-088 | **P0 — починить CI в обоих workflow (`ci.yml`, `betaflight.yml`) после реализации UI layer:** разобраться в реальных причинах падений, исправить корневую причину (сборка/зависимости/SDL submodule/тесты/конфигурация), оба workflow должны проходить честно; функционал не должен пострадать; запрещены искусственные подгонки, пропуски/подмена проверок и правки «под зелёный» | Инфраструктура/CI (оркестратор + Dev-G/Dev-H при необходимости) | нет; регресс после T-074/T-076/T-085/T-086/T-087 | **done** — PR #86, squash `6cfee54` (2026-12-19): корни — MSVC `/W4 /WX` C4310/C4324/C4701/C4244/C4090/C4456; тайминги ARM/газа stage4/input/bando для Betaflight (boot 5200 / throttle 5800); уточнён OSD-чек после реального arm. Проверки: PR CI `ci` + `betaflight-desktop` зелёные (runs 50450571667/50450571632), локально cleanroom 51/51, betaflight 59/59, check_mojibake/check_deps/check_flags/check_symbols PASS; без подавлений и пропусков тестов |
| T-089 | **Глубокий performance-тест-ресёрч на реальной NVIDIA GeForce 9600 GT (пометка PO: мини-ревью 2026-12-20, не HR; расширение запланированного T-089):** сейчас реальная 9600GT даёт ~15 FPS в Betaflight и ~19–20 FPS в cleanroom, цель 60+; **обязательный критерий PO — разрешение 1920×1080** (все ключевые замеры/геймплей выполнять в 1920×1080; 1280×720 — дополнительно); провести очень глубокое тест-исследование производительности на РЕАЛЬНОМ геймплее и стресс-сценах (НЕ синтетика): логи/профилировщики/варианты сборок; разрешено (carte blanche PO) собирать любые сборки и менять исходный код ТОЛЬКО ДЛЯ ТЕСТОВ/ЗАМЕРОВ, НЕ КОММИТИТЬ и НЕ ПУШИТЬ изменения кода; предпочтительны точечные изменения, коренным образом влияющие на производительность; запрещены изменения, влияющие на какой-либо функционал программы, кроме производительности; зафиксировать GPU/драйвер/ОС/CPU/команды, FPS (avg/min/percentiles), ms/frame, p95/p99, draw calls, tris, VRAM/GL_RENDERER/GL_VERSION, найти узкие места (CPU/GPU/рендер/UI/уровни/буферы/драйвер), проверить гипотезы и включить в отчёт план решения проблемы с ожидаемым эффектом; сравнить с бюджетами Stage 3/4 (60+ FPS 1280×720, ≤250 DC, ≤150k tris, VRAM ≤64 МБ); записать факты/логи/план в `docs/perf/mt_app.md` (и отчёт research); пороги не ослаблять, замеры на другом GPU не подменять; при недоступности 9600GT — блокер | Dev-I/Dev-D/Dev-G + QA (реальная 9600 GT) | T-088 (done), HR-002 (done), T-104…T-108 (done); **до AUDIT-010** | **done** — PR #101, squash `b3d427b` (2026-12-20): отчёт `docs/current_research/09_9600gt_perf/report.md` + measurements/logs; замеры 1920×1080 на реальной 9600GT: cleanroom/BF ~10.3 FPS race_ring, ~10.5 FPS bando (разница <1%); узкие места post_optics/post_vtx/post_grade (~61–63 мс из 97), present ~9–13 мс, меню 505–512 DC; прототип compile-time shaders + no_ca + внутренний масштаб 25–30% + borderless даёт 74–95 FPS (25%: race 94.7/bando 74.2); нативный 1080p 60 FPS недостижим; план P0/P1/P2; addendum PR #102, squash `686b717`: §12 «пресеты графики/Ultra/True» (5 курируемых пресетов + Advanced; Ultra/True для сильных GPU, на 9600 GT не 60+) и 6 PNG 1920×1080 в `docs/current_research/09_9600gt_perf/frames/` + FRAMES.md (60+ прототипы 25–40%, native 100% — референс); addendum 2 PR #103, squash `8afd764`: §13 visibility-шейдер/подготовка кадра при 25% (минимальный рабочий набор — source-res contrast/saturation prep; race 60,7–61,9 FPS, полные CAS/bicubic/FSR-like на 1080p не держат 60+), 6 сравнительных PNG в `frames_visibility/`; §12 переработан под решение PO: 7 пресетов (Performance/Competitive/Balanced/Quality/High/Ultra/True), тонкая настройка → Custom, отдельный `settings_graphics.json`; минимум качества — 25% с visibility prep (если возможно); временные изменения кода не коммитились |
| T-090 | **Исправления не-PO находок AUDIT-009 (по указанию PO 2026-12-19):** A-001 (BLOCKER) — кнопки модалок рисовать выше панели/вуали (фон/рамка/текст/hover/focus), усилить тест реальной видимостью/слоями; A-004 — зафиксировать observed `osd_cells` betaflight, пояснить/сузить `flight_osd_ok`, добавить доказательства телеметрии; A-005 — дефолт `stage4-bando` ≥140 кадров и проверка завершения до MAIN/модалки, обновить handoff; A-006 — handoff/perf: e2e 130, тайминги bando, `--fc-backend`; A-007 — убрать JetBrains Mono из экрана лицензий, синхронизировать с manifest/лицензиями. **Не трогать:** A-002 (решение PO), A-003 (пересборка/пересъёмка — T-091), A-008 (PENDING), `STATUS.md`/журнал | Dev-E/Dev-I (`src/ui/`, `src/app/`, `tests/`, `docs/handoff/`, `docs/perf/`) | AUDIT-009; до HR-002 | **done** — PR #87, squash `71c0fec` (2026-12-19): A-001 (слои кнопок модалок/тесты), A-004 (betaflight OSD 5..32 + telemetry checks), A-005 (bando default 140 + e2e), A-006 (handoff/perf), A-007 (licences); cleanroom 53/53 (ui_layer_unit 542, e2e 140), betaflight 59/59; CI ci 50484500504 / betaflight 50484500559 success; A-002/A-003/A-008 не тронуты |
| T-091 | **Пересборка и пересъёмка артефактов HR-002 после исправлений (A-003):** собрать актуальный Windows Release cleanroom и betaflight (реальный Betaflight 4.5.1) от main после T-090; переснять достижимые экраны/сценарии с корректными подписями (LEVELS focus/bando, CALIBRATION шаги/завершение, модалки с видимыми кнопками, bando на кадрах 98..117), без дублей-подмен; манифест SHA-256/сценарий/кадр/backend; обновить `output/hr-002` и `output/hr-002-betaflight`; проверить размеры/уникальность/визуально; код не менять | Dev-I/Dev-E (сборка/контент) | T-090; до HR-002 | **done** — 2026-12-19: cleanroom `output/hr-002/mt_app.exe` (b249b81/71c0fec, SHA-256 `9E11BBC8…`, `ctest -LE slow` 53/53, e2e 140); betaflight `output/hr-002-betaflight/mt_app.exe` (реальный Betaflight 4.5.1, SHA-256 `83BAE75D…`, ctest 59/59, e2e 140); `output/hr-002/` — 45 уникальных PNG 1280×720 + MANIFEST/README, подписи/состояния сверены, A-003 исправлен; betaflight 2 контрольных снимка; старые дубли/лишние файлы удалены |
| T-092 | **Полёт/PID/оси/раскачка (HR-002-1, 1a–1c, PP4):** диагностика и исправление кривого управления в cleanroom и Betaflight: проверить дефолтные PID Betaflight и оба варианта (с yaw PID патчем P=I=20 и без него) по всем 4 осям; проверить инверсию pitch/всех осей и раскачку roll/yaw/pitch; при подтверждении автоколебаний — ресёрч гироскопа/другой причины; e2e-тест «стики → желаемый/фактический наклон с учётом рейтов» | Dev-C (`src/fc_sitl/`, патчи), Dev-A/Dev-I, QA | HR-002 (done) | **done** — PR #89, squash `2847c10` (2026-12-19): восстановлены дефолтные PID Betaflight (патч yaw PID 0019 удалён), соглашение PITCH (высокий стик = нос вниз) в обеих сборках, роторное демпфирование `core_body` (∂ω̇/∂ω≈8 1/с), kff roll/pitch cleanroom=0; добавлен `flight_control_e2e` (75 проверок, PP4), обновлены golden/фикстуры/ADR-039; cleanroom 54/54, betaflight 62/62; CI PR #89 зелёный |
| T-093 | **Критический периодический фриз (HR-002-2b):** найти и устранить фриз ~0.5 с каждые 2–3 с в обеих сборках (весь цикл: приложение/рендер/FC/HID/ОС); профилирование и тест на отсутствие периодических задержек | Dev-I, Dev-D, Dev-C, QA | HR-002 (done) | **done** — PR #88, squash `47c50f6` (2026-12-19): корень фриза — периодический `hid_enumerate()` раз в 2 с в `ui_hid_name_refresh` (SDL_HIDAPI ~210 мс); имя кэшируется на подключение/смену backend, добавлены метрика `--profile` и регрессия `test_hid_name_not_periodic`; замеры до/после в `docs/perf/mt_app.md`; cleanroom 53/53, betaflight 59/59; CI PR #88 зелёный |
| T-094 | **Полётные дефекты: коллизии и рестарт (HR-002-2e, 2g):** перепроверить пролетание сквозь препятствия после T-092 и исправить коллизии; починить ненадёжное срабатывание R | Dev-A/Dev-C/Dev-I | T-092 (для 2e), HR-002 (done) | **done** — PR #98, squash `fb7784e` (2026-12-20): 2e — `COLL` .mtlvl (OBB/материалы/convex AABB) переносится в `cp_world` при `scene_rebind` (новый `src/app/app_level_colliders.c/.h`, OBB в `cp_world`); 2g — R обрабатывается в `mt_app` в FLIGHT/PAUSE/OSD_MENU, ввод по `SDL_Scancode` (не зависит от раскладки); `level_colliders_test` 29, `mt_app_e2e` 150, `det_*` PASS; CI PR зелёный |
| T-095 | **Рендер, OSD и уровни (HR-002-2a, 2d, 2f):** Betaflight OSD обрезается — вписать/исправить; сильный периодический motion blur; зеркальные надписи BANDO/RING сверху вниз | Dev-D/Dev-C/Dev-H | HR-002 (done); T-104…T-108 (build acceleration, Queue 1 — **done**) | **done** — PR #91, squash `80c6118` (2026-12-20): 2a OSD полный конверт 30×16/53×20 вместо 80% safe-area (unit + GL угловые ячейки); 2d multipath без временной фазы, ghost ~3.46 px, порог motion blur 0.15 рад/с; 2f `v=0` на верхней кромке label/banner, перегенерированы уровни/ассеты/эталоны (RING IoU 0.595 vs 0.35; residual 0.13/0.10 vs 8.22/10.17). Проверено новыми правилами: clang-cl 20.1.8, cleanroom 55/55 (configure 63.9→14.8 с, build wall 57.54→12.19 с, CPU 227.5→156.16 с), betaflight 61/61 (повторный configure 2.09 с, build 0.93 с/no work); CI PR #91 зелёный (включая windows-clangcl-cleanroom); handoff/perf обновлены |
| T-096 | **Сигнал/SNR (HR-002-2c, Q3):** временно вариант C — постоянный SNR с ручным изменением прямо во время полёта; убрать/исправить сильные провалы/шум в бетонном здании | Dev-I/Dev-D/Dev-E | HR-002 (done) | **done** — PR #97, squash `729c44c` (2026-12-20): вариант C — постоянный SNR (дефолт 40 дБ, `snr_fixed/snr_fixed_db`, без окклюзионных лучей), ручное изменение в полёте (`[`/`]` или `-`/`=`, ±1 дБ), `--snr <dB>`, сценарий `snr`, лог `SNR_MANUAL`; тесты `video_link_unit` 285, `mt_app_e2e` 164, CI PR зелёный (после синхронизации с T-094) |
| T-097 | **UI-вёрстка и интерактив (HR-002-8b–8h, 8k, PP1, PP2):** убрать заглушку OSD; hover на вкладках не должен срабатывать от «Ввод»; ellipsis→многострочный текст; drag скроллбара и точность попадания; цвет стрелок выбранной строки; «КЛАВИАТУРА» disabled; cursor pointer на кликабельных элементах; убрать полосы/подписи/armed-disarm/THR% и смену цвета на крестиках; PP1 — плашка/высота пресета; PP2 — двойной клик по уровню запускает полёт | Dev-E/Dev-I | HR-002 (done) | **done** — PR #99, squash `d1ed0f6` (2026-12-20): 8b убрана заглушка OSD; 8c исправлена коллизия hit-id/hover вкладок; 8d многострочный текст вместо ellipsis; 8e drag/попадание скроллбара; 8f тёмные стрелки/значения выбранной строки; 8g `КЛАВИАТУРА` disabled; 8h cursor pointer и мышь; 8k крестики без полос/подписей/цвета arm; PP1 плашка/высота пресета; PP2 двойной клик запускает полёт; `ui_layer_unit` 647, `mt_app_e2e` 175 (после T-094/T-096), CI PR зелёный |
| T-098 | **Настройки «Графика»/окно/«Дрон/VTX» (A-002, HR-002-8m, Q7, Q11–Q15):** применить разрешение/vsync/окно-полный экран/качество/HUD/OSD (камеру не подключать), FPS вкл/выкл, «Режим стиков» Mode 2, убрать «Инверсия стика Y» и дубли «Масштаб HUD»/«Подсказки», «Индикаторы стиков» перенести в «Интерфейс», «Сбросить настройки» — только `settings_ui.json`; VTX мощность редактировать, антенна/частота/масса read-only, PID/рейты/гараж post-MVP, в bf PID читать из настроек Betaflight; «Анимации UI» не реализовывать | Dev-I/Dev-E/Dev-C | HR-002 (done); решение PO по A-002 получено | **done** — волна HR-002 (2026-12-20); детали в разделе «Итоги волны HR-002» |
| T-099 | **Калибровка HID (HR-002-8i1–8i5, 8l, Q5, Q10, Q11, Q15):** исправить порядок/привязку баров THR и YAW; настоящая калибровка всех осей с фиксацией края по удержанию; 4 отдельные галочки инверсии; убрать таймаут шага; deadzone/trim отдельно по каждой оси; крестики учитывают калибровку; сохранять/сбрасывать отдельный `settings_calibration.json` (не `settings_ui.json`); проверить на реальном Radiomaster Pocket | Dev-F/Dev-E/Dev-I | HR-002 (done); A-008 проверка PO | **done** — волна HR-002 (2026-12-20); детали в разделе «Итоги волны HR-002» |
| T-100 | **Привязки (HR-002-8j1–8j4, Q6):** привязка по переключению меньшего→большего с ростом ~15% (предв., тестировать); кнопка «Отмена» при занятом канале; AUX1–AUX12 барами с реальным значением канала (белая полоска) в окне со скроллом; редактируемые мин/макс диапазоны со стрелками; проверить на реальном пульте | Dev-E/Dev-F/Dev-I | HR-002 (done) | **done** — волна HR-002 (2026-12-20); детали в разделе «Итоги волны HR-002» |
| T-101 | **HID hot-plug и выбор устройства (PP3):** горячее подключение пультов и выбор при нескольких HID | Dev-F/Dev-I | HR-002 (done) | **done** — волна HR-002 (2026-12-20); детали в разделе «Итоги волны HR-002» |
| T-102 | **Betaflight Configurator hot-connect (PP5, Q9):** кнопка «подключить/отключить» в настройках «Дрон/VTX» с уведомлением об успешном подключении/отключении/ошибке (bf-версия) | Dev-I/Dev-C/Dev-E | HR-002 (done) | **done** — волна HR-002 (2026-12-20); детали в разделе «Итоги волны HR-002» |
| T-103 | **Сокращение времени сборки (PP6):** ресерч и замеры узких мест сборки, план ускорения без изменения функционала; отчёт/рекомендации; отдельно — причина зависания clang-cl 23 на `rr_core.c` (гипотеза: размер файла 6000+ строк), кэширование и исключение пересборки неизменённых субмодулей | Dev-G (Deep Researcher/оркестратор) | HR-002 (done); вне очереди по указанию PO 2026-12-20 | **done** — PR #90, squash `170c900` (2026-12-20): отчёт `docs/current_research/07_build_speedup/report.md` + `measurements.json` (статус review); причина зависания clang-cl 23.1.3 на `rr_core.c` — не размер файла (6748 строк), а `loop-vectorize` на цикле `post_update_lut` при отключённой FP-контракции; план ускорения декомпозирован в T-104…T-112 (Queue 1 — блокирует T-095; Queue 2 — перед AUDIT-010); решение PO 2026-12-20: единая версия clang-cl — **20.1.8**, 19.1.7 — fallback |
| T-104 | **Ускорение сборки / P0, блокер Stage 4 и T-095: зафиксировать единую версию clang-cl 20.1.8** — решение PO 2026-12-20; закрепить точную версию LLVM/clang-cl 20.1.8 в CI `betaflight-windows` (проверка `clang-cl --version`, установка/кэш именно 20.1.8, не `choco` latest), в `docs/DEV_SETUP.md` и локальных пресетах; убрать ручные правки `build.ninja` (`/O1`) и проверить повторный configure; 19.1.7 — только fallback; версия компилятора — в ключе любого кэша | Dev-G (CI/сборка), docs/DEV_SETUP | T-103; **очередь 1 — блокирует T-095** | **done** — PR #93, squash `4601417` (2026-12-20): LLVM_VERSION=20.1.8 в `betaflight.yml` и `ci.yml` (проверка точных версий clang-cl/lld-link/llvm-nm/llvm-objdump; при несовпадении установка официального llvmorg-20.1.8), DEV_SETUP обновлён (19.1.7 — локальный fallback; запрет ручных `/O1` в build.ninja); CI PR зелёный, в логах подтверждён 20.1.8 |
| T-105 | **Ускорение сборки / P0, блокер Stage 4 и T-095: guarded pragma в `post_update_lut` (`src/render/rr_core.c:5203-5237`)** — `#if defined(__clang__)` + `#pragma clang loop vectorize(disable) interleave(disable)` для цикла 256, сохраняя `/O2` и strict-FP; проверить GCC/MSVC/clang-cl 19/20/23, golden/SSIM, `det_*`, полный ctest и bench | Dev-D (`src/render/`, tests) | T-103; T-104 (валидация); **очередь 1 — блокирует T-095** | **done** — PR #92, squash `ffe2dde` (2026-12-20): guarded `#if defined(__clang__)` + `#pragma clang loop vectorize(disable) interleave(disable)` в `post_update_lut`; `/O2` и strict-FP сохранены; локально компиляция TU: clang-cl 23.1.3 0.79 с (без зависания), 19.1.7 0.88 с, GCC 2.10 с, MSVC 1.15 с; CI на PR зелёный (golden/det/оба workflow) |
| T-106 | **Ускорение сборки / P1, блокер Stage 4 и T-095: идемпотентный `prepare_betaflight`** — stamp по SHA submodule Betaflight + содержимому патчей/скриптов/prepare-файла; при совпадении не удалять/копировать/патчить `bf-src`, force-флаг; убрать пересборку 106–109 BF-объектов на каждом configure; тесты инвалидации/stamp, сравнение SHA `bf-src`, betaflight ctest | Dev-G/Dev-C (`src/fc_sitl/bf_host/prepare_betaflight.cmake`, `scripts/`, CMake) | T-103; **очередь 1 — блокирует T-095** | **done** — PR #94, squash `d85e486` (2026-12-20): stamp `.mt_bf_prepare_stamp` (git HEAD/content-fallback + SHA патчей/скриптов/prepare), атомарная запись, сброс при ошибке, `BF_PREPARE_FORCE=ON`; tooling-тест 49/49 PASS; temp-build: первый configure 4.92 с, повторный 0.63 с (`up to date`), `ninja fc_sitl_bf` — 0 BF-объектов (force — 106), SHA содержимого `bf-src` совпадает; CI на PR зелёный |
| T-107 | **Ускорение сборки / P1, блокер Stage 4 и T-095: переиспользуемые build-каталоги и Windows headless-preset `MT_ENABLE_SDL=OFF`** — добавить/документировать явный Windows-пресет без SDL (configure 1,1 с vs 58,5 с; CPU 58,4 vs 227,5 с), правило не пересоздавать build-каталог на задачу и не делить его между параллельными агентами, `--target mt_app`/`MT_BUILD_TESTS=OFF` для итераций; релизные сборки — только `MT_ENABLE_SDL=ON`; обновить DEV_SETUP/CMakePresets | Dev-G/Dev-I (CMakePresets, docs/DEV_SETUP) | T-103; **очередь 1 — блокирует T-095** | **done** — PR #95, squash `2135632` (2026-12-20): добавлен `windows-headless-nosdl` (MT_ENABLE_SDL=OFF/MT_HEADLESS=ON/cleanroom) и docs/DEV_SETUP §3.2 о переиспользуемых build-каталогах/изоляции/минимальных целях; configure 1.82 с, SDL-целей 0, `mt_sim` 1.33 с, `mt_app` 2.61 с; CI на PR зелёный |
| T-108 | **Ускорение сборки / P1, блокер Stage 4 и T-095: валидация и переход Windows cleanroom на clang-cl 20.1.8** — прогнать cleanroom сборку/`ctest`/golden/SSIM/`det_*`/`check_flags/symbols/deps` на clang-cl 20.1.8; при успехе перевести локальный Windows cleanroom preset на clang-cl 20.1.8, сохранить GCC/Linux+MSVC-покрытие (или отдельный job); измерить ~2× снижение CPU | Dev-G/QA | T-104; **очередь 1 — блокирует T-095** | **done** — PR #96, squash `ec74fb9` (2026-12-20): добавлены preset `windows-clangcl-cleanroom` и CI job `windows-clangcl-cleanroom` на закреплённом clang-cl 20.1.8; CI на PR зелёный (48 passed + 6 GL skipped как windows-msvc, CPU-golden/det_* PASS, check_deps/flags/symbols OK, build CPU ~75–90 с/150 задач); `windows-msvc` и Linux GCC сохранены; DEV_SETUP §3.3/матрица CI обновлены; T-095 разблокирована |
| T-109 | **Ускорение сборки / P2, перед AUDIT-010: пилот ccache/sccache + ADR** — внешний кэш компиляции (выбрать ccache/sccache); ADR по AGENTS №9; ключи ОС/компилятор 20.1.8/флаги/архитектура; локальный пилот, затем CI `actions/cache`/sccache с политикой fork PR; замер hit/miss, golden/det/`check_*`; в CI Build 13–20 с, доминируют тесты | Dev-G + оркестратор (ADR/сборка) | T-103; T-104; **очередь 2 — перед AUDIT-010** | **done** — волна 2026-12-21, PR #134 (squash `2dd90f0`), ветка `task/T-109-build-cache`: `MT_COMPILER_CACHE` (OFF default) / `MT_COMPILER_CACHE_TOOL` / `MT_COMPILER_CACHE_PROGRAM`, пресет `windows-clangcl-cleanroom-cache`; sccache v0.22.0 (SHA-pinned action) в `linux-x64`, `windows-clangcl-cleanroom`, `betaflight-desktop`, `betaflight-windows` (GHA cache, `READ_ONLY` на PR, fork PR — off); GCC build 15,10→7,17 с, clang-cl 16,21→5,64 с (107/113 hits, 94,7 %); `ctest -LE slow` 58/58 (1 SKIP); ADR-041 |
| T-110 | **Ускорение сборки / P3, перед AUDIT-010: обрезка SDL3 или предсобранный SDL** — оценить отключение SDL_GPU/RENDER/AUDIO/CAMERA/HAPTIC/DIALOG или prebuilt SDL; ожидаемо ~10% SDL/~5% сборки/configure −4 с; полный ctest/smoke HID/окна; не для релизного артефакта без проверки | Dev-G/Dev-I | T-103; T-107; **очередь 2 — перед AUDIT-010** | **done** — волна 2026-12-21, PR #135 (squash `98a4e6f`), ветка `task/T-110-sdl-trim`: `SDL_AUDIO/GPU/RENDER/CAMERA/HAPTIC/DIALOG/POWER/SENSOR/TRAY=OFF` в `CMakeLists.txt`; SDL3 CPU −15…−41 с (−11…−32 %), configure GCC 69,90→65,56 с, clang-cl build 18,18→13,75 с; `ctest -LE slow` 59/59 (GCC 16.2.0 и clang-cl 23.1.3), smoke HID/GL/e2e PASS; откл.: 20.1.8 локально отсутствовал (подтверждено CI), `SDL_AUDIO=ON` вернуть при пост-MVP аудио |
| T-111 | **Ускорение сборки / P3, перед AUDIT-010: кэш субмодуля Betaflight/зависимостей в CI** — опциональный `actions/cache` для инициализации Betaflight/apt/emsdk по pinned SHA; ожидаемо 5–7 с на job; проверить SHA и политику кэша | Dev-G (CI) | T-103; T-104; **очередь 2 — перед AUDIT-010** | **done** — волна 2026-12-21, PR #132 (squash `b62d203`), ветка `infra/T-111-bf-ci-cache`: `actions/cache/restore+save` (v4.3.0, SHA-pinned) в обоих job'ах `betaflight.yml`, ключ ОС+`77d01ba3…`-v2, кэшируются исходники + минимальный gitdir без `.git/objects`; SHA-контроль сохранён, fallback на `git submodule update`; warm hit: Init 5,80→0,014 с (Linux) / 7,10→0,305 с (Windows); PR/workflow_dispatch зелёные; откл.: эффект ~2–4 с net на job |
| T-112 | **Покрытие CI (не ускорение) / P3, перед AUDIT-010: отдельный job с SDL3 `MT_ENABLE_SDL=ON`** — инициализировать `third_party/SDL` в отдельном job (Linux Xvfb/llvmpipe или Windows), проверять реальный desktop HID/GL/e2e; из-за стоимости SDL3 61–166 с CPU — сначала nightly/manual, затем в обязательные по решению PO; не подменять существующие быстрые job | Dev-G/QA | T-104; T-107; T-103; **очередь 2 — перед AUDIT-010** | **done** — волна 2026-12-21, PR #133 (squash `d452a9e`), ветка `infra/T-112-ci-sdl-job`: job `linux-x64-sdl` (`MT_ENABLE_SDL=ON`, X11/GLX dev, Xvfb + llvmpipe, 8 SDL-тестов: HID/GL/e2e/golden) только `schedule`/`workflow_dispatch`, на PR/push skipped; `workflow_dispatch` run 50702552144 — success (2м20с); локально GCC SDL `ctest -LE slow` 59/59; откл.: `mt_test_frames_test` вне job (T-072), перевод в обязательные — решение PO |
| T-113 | **Ресёрч 100% паритета управления полётом cleanroom vs Betaflight (пометка PO: мини-ревью 2026-12-20, не HR):** цель — одинаковые PID/рейты/входы дают одинаковые повороты/ориентацию/траекторию в обеих версиях; диагностировать остаточный кривой полёт: крен/наклон сразу после арма (видно в cleanroom и bf; гипотеза PO — неровная поверхность спавна), непредсказуемый уход назад в обеих версиях; проверить спавн/поверхность/коллайдеры, знаки PITCH/осей, трим/центр стиков, PID/рейты/микшер/модель растения, интегратор/начальные условия; T-092 закрыл часть, но не всё; продумать и описать e2e-тесты поворотов дрона (roll/pitch/yaw, разные величины/длительности, одинаковые PID/рейты/входы, сравнение углов/скоростей/траекторий и критерии паритета); подготовить отчёт с корнями и планом исправлений (ADR при необходимости); production-код без отдельной задачи не менять, диагностические сборки/логи в temp допустимы | Dev-C/Dev-A/Dev-I + QA | T-092 (done), HR-002 (done); **до AUDIT-010** | **done** — PR #100, squash `6e054d9` (2026-12-20): отчёт `docs/current_research/08_flight_control_parity/report.md` + measurements.json; корни: контактная модель тела (3 коллинеарные точки), BF RC smoothing до ~1 c, CRSF-центр/deadband, разные рейты/PID/FF/микшер/рабочая точка газа; спавн ровный (гипотеза не подтверждена); предложены план P0/P1/P2 и e2e-матрица паритета; production-код не менялся; решения PO по открытым вопросам получены 2026-12-20: общий профиль + логика BF 4.5.1, дефолты BF, одинаковый реалистичный шум и калибровка, починить запуск RC smoothing, исправить причины крена/ухода + калибровка/подсказки, допуски Level A, согласовать общий предел yaw (см. отчёт §12) |
| T-114 | **Оптимизация графики / P0, перед AUDIT-010: 7 пресетов, Custom и `settings_graphics.json` + UI настроек:** 7 пресетов (Performance/Competitive/Balanced/Quality/High/Ultra/True), тонкая настройка любой настройки → Custom (сравнение по значениям; сброс к пресету), общий выключатель постобработки + тонкая настройка частей/эффектов (Advanced), старт с Performance + подсказка, Ultra/True только вручную с предупреждением; Performance без тяжёлых FPV-эффектов (только visibility contrast+presharp), Competitive с лёгкими FPV-эффектами; **режим окна и разрешение отвязаны от пресетов** и хранятся отдельно; отдельный версионируемый `settings_graphics.json` (валидация/клампы/атомарная запись, битый→дефолты без перезаписи), миграция из `settings_ui.json`; тесты/GUI | Dev-I/Dev-E | T-089 (done); T-115, T-116, T-117; ответы PO 2026-12-20; до AUDIT-010 | **done** — волна 2026-12-20 (Dev-I/Dev-E): PR #117, squash `7b971f0` (+ фикс MSVC C4310 `98bbeff`); см. раздел «Итоги волны T-114 + T-125» |
| T-115 | **Оптимизация графики / P0, перед AUDIT-010: переключаемая постобработка и compile-time специализация шейдеров:** общий выключатель и переключатели частей (`post_optics`, `post_vtx`, `post_grade`, эффекты AGC/CRT/scanlines/vignette/dither/saturation), NO_POST fast-path; compile-time варианты `post_vtx` (clean/medium/…) и `post_grade` (identity без pow/saturation), `post_optics no_ca`; сохранить dither/визуал или вынести отдельными вариантами; golden/SSIM/пиксельные тесты; ожидаемо −11…−25 мс по T-089 | Dev-D/Dev-I (`shaders/src/`, `src/render/rr_core.c`) | T-089 (done); до AUDIT-010 | **done** — PR #105, squash `bb71acb` (2026-12-20): внутренний `rr__post_controls` (master/проходы/эффекты, NO_POST fast-path, частичные проходы с OSD/UI), compile-time `post_optics` no_ca по фактическому CA, `post_vtx` vignette/vignette_interlace/vignette_interlace_agc + base/clean, `post_grade` identity{,_no_scan}{,_no_dither} + base/no_scan; каталог 13/38/76; тесты shader_gen 1199, core 1745, shader 2342, post_gl 227 (реальный GL 9600 GT), golden PASS; фикс wasm-предупреждений PR #107 `43f546b`; фактический perf-замер — T-122 |
| T-116 | **Оптимизация графики / P0, перед AUDIT-010: visibility prep contrast+presharp при 25–40%:** source-resolution contrast+presharp в `post_vtx` до bilinear-апскейла (PO: оставляем contrast+presharp), сила/переключатель в графических настройках; замеры race_ring/bando 1920×1080, визуальная приёмка; сохранить 60+ FPS на 9600 GT | Dev-D/Dev-I | T-089 (done), T-115; до AUDIT-010 | **done** — PR #106, squash `9b02e5e` (2026-12-20): `rr__visibility_controls` (contrast 0..2 / presharp 0..2, default off), prep в `post_optics` до OSD burn-in/апскейла, только при internal scale 25..99 и включённом optics; compile-time 4×4 вариантов (+`RR_VIS_CONTRAST`/`RR_VIS_PRESHARP`, каталог 13/50/100), `RR_UNIFORM_VIS`; CLI `--visibility off|contrast|presharp|contrast_presharp`, `--visibility-strength`/раздельные силы; тесты shader_gen 1493, core 1811, shader 2983, post_gl 286 (реальный GL 9600 GT), `mt_app` smoke/GL/e2e PASS; замеры 9600 GT 1920×1080 25% borderless: off 63.2–63.5 FPS, contrast 62.6–62.7, combo 60.4–60.9 (p95 >16.7), bando <60; saturation не добавлялась (PO) |
| T-117 | **Оптимизация графики / P0, перед AUDIT-010: внутренний масштаб 25–100% + SSAA 1.25× (True), borderless/fullscreen low-present; окно и разрешение независимо от пресетов:** quality-tier масштабы (25/30/35/40/50/100 + SSAA 1.25× для True), настройки разрешения/окна/полноэкранного режима отдельно от пресетов, низкий present-налог, `--vsync 0` для замеров; проверить фокус/alt-tab/мультимонитор | Dev-I/Dev-D/Dev-E (`src/app/mt_app.c`, `src/platform/mt_window_sdl.c`, `src/render/rr_core.c`) | T-089 (done); до AUDIT-010 | **done** — PR #104, squash `cb15f0f` (2026-12-20): CLI `--window-mode window|borderless|fullscreen` и `--internal-scale 25..200` (независимо от пресетов; 125 — SSAA 1.25× для True); `mt_app_window_create_ex`/enum + SDL3 window/borderless (WS_POPUP)/fullscreen с выбором монитора, events сохранены; поля `window_mode`/`internal_scale_pct` в сводке/PROFILE; `mt_app_smoke` 80, `mt_app_gl_smoke` 41, `mt_app_e2e` 175 PASS (реальный GL 9600 GT), check_* PASS; на текущем рендере (до T-115/T-118) borderless/fullscreen 1080p ускорения не дали — перепроверка в T-122 |
| T-118 | **Оптимизация графики / P0, перед AUDIT-010: финальный 1080p-композит:** объединить/оптимизировать `post_vtx+post_grade` (убрать лишний fullscreen read/write), рассмотреть `glBlitFramebuffer`-апскейл + дешёвый dither/эффект; ожидаемо −5…−10 мс; сохранить OSD-burn-in/CRT-контракт и golden/SSIM | Dev-D | T-115; до AUDIT-010 | **done** — PR #108, squash `c36718d` (2026-12-20): fused `post_final` для clean VTX + identity grade (4 compile-time варианта scanlines/dither, без `postB`/runtime-ветвлений), 8 вариантов `post_grade` с `RR_GRADE_NO_OSD`, опциональный `glBlitFramebuffer` fast-path (чистый апскейл при off scanlines/dither; WebGL1/GL2.1 без расширения — shader-цепочка), `rr__core_post_legacy_final_set/get`; эффекты VTX остаются на `post_vtx` (на 9600 GT 1080p дороже на +3…+7 мс); фикс wasm-предупреждений PR #110 `c0e408d`; замеры 9600 GT 25% borderless race_ring: main 16.75–17.17 мс (58–59.4 FPS) → ветка 15.00–15.18 мс (65.6–66.4 FPS), stage4 19.75→17.02 мс, bando 20.08→18.17 мс; p95 >16.7, 60+ по p95 не заявлены; golden/SSIM PASS |
| T-119 | **Оптимизация графики / P1, перед AUDIT-010: батчинг UI и меню ≤250 DC:** объединить `RR_CMD_QUAD`/текст в VBO/индексный буфер вместо draw на quad; цель меню ≤250 DC и UI <2–3 мс; пиксельная идентичность/скриншоты | Dev-D/Dev-E (`src/render/rr_core.c`) | T-097 (done), T-115; до AUDIT-010 | **done** — PR #127 (squash `5ab40fa`, ветка `task/T-119-ui-batching` от `deepseek`): staging-поток 2048 квадов + static IBO, state-run батчи; DC MAIN 508→66, LEVELS 159→54, SETTINGS 665→54, FLIGHT 98→29; пиксельная идентичность PNG (SHA-256); `render_retro_core_unit` 4001/0, `post_gl` 429/0, golden 569/569, ctest 59/59; отклонение D-40 (UI <2–3 мс на 1280×720 не строго) |
| T-120 | **Оптимизация графики / P1, перед AUDIT-010: сцена/небо/world-шейдеры:** упростить `sky.glsl` (`pow(sd,256)`, `pow(h,0.55)`, шум), world/detail-выборки; замер и golden/SSIM; резерв для 40–50% масштаба | Dev-D/Dev-H | T-115; до AUDIT-010 | **done** — PR #109, squash `0ab8d0e` (2026-12-20): `sky.glsl` (`sqrt(h)`, общее repeated squaring для sd^8/sd^256, шум только в base/no_clouds), `world_lightmap.glsl` (перенос lightmap rect/overbright в VS, fragment без remap/branch), `alpha_test.glsl` (compile-time fog, branchless enable/gl_FrontFacing); golden/SSIM без ослабления порогов PASS, реальный GL 9600 GT PASS; scene-only −0.42…−1.26 мс, полный кадр 100% −1.1 мс, на 25% в пределах шума; branchless-горизонт и 5-й varying отклонены по замерам |
| T-121 | **Оптимизация графики / P1, перед AUDIT-010: CPU bando/Betaflight:** профилировать `sim_step_tick`/`fc_step`/`cp_step` (bando ~5–5.5 мс), снизить накладные/перекрыть CPU с GPU; цель ≤3–4 мс CPU на кадр bando | Dev-I/Dev-C/Dev-A | T-094/T-095/T-096 (done); до AUDIT-010 | **done** — PR #130 (squash `7793a3a`, ветка `task/T-121-cpu-bando` от `deepseek`): OBB AABB broadphase в `core_body`, `--profile-cpu`; bando CPU-кадр clean 5,142→1,558 мс, BF 8,863→1,593 мс (полётный участок 4,884→1,767 / 5,207→2,072); хеши/золотые байт-в-байт; ctest clean 59/59, BF 65/65; цель ≤3–4 мс выполнена |
| T-122 | **Оптимизация графики / приёмка перед AUDIT-010: 9600GT 1920×1080 (чистый стенд) и визуальная приёмка (ПОСЛЕ бенчмарка T-137):** приёмка выполняется после T-137 и использует его бенчмарк (его прогоны/логи/метрики и матрицу настроек; при необходимости — дополнительные контрольные прогоны); ≥3 прогона stage4/race_ring, stage4-bando, snr, окно/borderless, пресеты Performance/Competitive и др.; avg/median/p95/p99, min/max, DC/tris/VRAM; цель 60+ FPS и p95 ≤16.7 мс; сверить с исходными 15 vs 19–20 FPS PO; обновить docs/perf и скриншоты/SSIM | Dev-G/Dev-I/Dev-D + QA (реальная 9600 GT) | T-114…T-121, T-137, T-089; до AUDIT-010 | planned — **очередь 2** (после T-137; использует бенчмарк в приёмке) |
| T-123 | **Оптимизация графики / P2, после стабилизации P0–P1: динамическое разрешение/адаптивный пресет:** гистерезис 25–40% для удержания 60 FPS в bando/стресс-сценах без ухудшения читаемости; только по решению PO | Dev-I/Dev-D/Dev-E | T-122; до AUDIT-010 | planned — **очередь 2 / P2** (после стабилизации P0–P1) |
| T-124 | **Ресёрч оценки влияния графических настроек на FPS (не срочная; после T-122 и T-137; не блокирует Stage 4/AUDIT-010):** разработать единый подход к оценке влияния на FPS каждой настройки графики: внутренний масштаб/разрешение, режим окна (window/borderless/fullscreen), общий выключатель и части/эффекты постобработки, visibility prep и её силы, качество/SSAA, сцена/шейдеры/OSD/HUD/UI и CPU-часть; опираться на данные RESEARCH-09 (9600 GT) и T-115/T-116/T-117/T-118/T-120/T-122; единый протокол: сцены race_ring/bando/stage4/snr, 1920×1080 (при необходимости 1280×720), `--vsync 0`, базовый профиль + A/B-изоляция одной настройки, повторы и разброс, mean/median/p95/p99/min/max, CPU/GPU-время, учёт взаимодействий настроек, проверка аддитивности/модели оценки; предварительные замеры на двух разных 9600 GT (DDR2 и DDR3), GTX 1050 Ti и при возможности RX 550; определить, достаточно ли предварительных замеров или нужны ОЧЕНЬ подробные замеры каждой настройки; результат — отчёт с методикой, таблицей/формулой оценки FPS для пресетов и Custom, ограничениями и предложением по реализации (код в ресёрче не менять; реализация — отдельной задачей после решения PO) | Dev-G/Dev-D/Dev-I + QA (Deep Researcher/исследователь) | T-122; T-137; RESEARCH-09; T-115…T-120; **не блокирует Stage 4/AUDIT-010** | planned — **ресёрч; не срочная, после T-122 и T-137; не блокирует Stage 4** |
| T-125 | **Паритет BF/cleanroom / P0, очередь 1: контактная модель и устойчивая опора на земле:** заменить 3 коллинеарные сферы тела на невырожденную опору (4 сферы в позициях лучей по эксперименту T-113), убрать дублирование статической плоскости `ground_y_m` и OBB-пола/дедуплицировать контакты, сохранить `collision_mask`/`ground_y_m`; тесты покоя на земле на 3"/5"/7" пресетах, yaw 0/30/60/90, наклонные/краевые поверхности и посадка, `|roll|,|pitch|≤0.05°`, равенство тяг; при изменении хешей — перегенерация golden/replays по процессу | Dev-C/Dev-A/Dev-I | T-113 (done); T-094 (done); **до AUDIT-010** | **done** — волна 2026-12-20: PR #116, squash `f8aefea`; после merge main в hy4 — в составе общей ветки |
| T-126 | **Паритет BF/cleanroom / P0, очередь 1: единая семантика IMU и калибровка:** cleanroom уважает `gyro_model=FC_GYRO_IDEAL` (без шума/смещения как BF); в игре оба FC получают одинаковый реалистичный профиль шума/смещения и калибровку при арме (как BF ~500 мс), в тестах — явный чистый `FC_IMU_EXTERNAL/IDEAL`; синхронизировать `mt_sim_fc_default_config`; тесты `imu_semantics` (10 с на земле/в воздухе, дрейф в допусках) | Dev-C/Dev-I | T-113 (done); семантика в ADR-040 (T-129); **до AUDIT-010** | **done** — PR #121 squash-слит в `hy4-p0-parity` коммитом `2a3f5eb`: единая семантика IMU, калибровка гироскопа при ARM; golden `hover_fc` перегенерирован после merge |
| T-127 | **Паритет BF/cleanroom / P0, очередь 1: исправить сглаживание газа Betaflight на 1-й секунде:** инициализировать RC-smoothing фильтр текущим газом до арма/первого газа (или синхронизировать запуск в host-HAL), убрать провал газа на ~1.0 с при arm 5200/throttle 5800 и срыв на высоком газе; e2e «arm 0.65 с → throttle 0.725 с → наблюдение 2 с», высокий газ 1800–2000; обновить патч-сет/тесты | Dev-C/Dev-D | T-113 (done); **до AUDIT-010** | **done** — PR #118 squash-слит в `hy4-p0-parity` коммитом `e04f8af`: патч 0024 SITL-seed pt3, golden `hover_bf` перегенерирован после merge |
| T-128 | **Паритет BF/cleanroom / P0, очередь 1: RC-тракт, центр, газ, deadband/trim:** убрать CRSF-смещение центра (1500 мкс → ровно 0 `rc_command` у обоих, округление/компенсация в host-HAL), согласовать throttle mapping (`mincheck/minthrottle/mincommand/idle`/диапазон) и deadband/trim в общем профиле; совместно с T-099 — калибровка центра, мёртвые зоны/тримы по осям и предупреждение о ненулевом центре; тесты центра ±2/5/10 мкс и таблицы газ→мотор | Dev-C/Dev-F/Dev-I | T-113 (done); T-099 (HID deadband/trim/калибровка); **до AUDIT-010** | **done** — PR #120 squash-слит в `hy4-p0-parity` коммитом `a04f9ff`: общий RC-профиль (центр 1500, газ/deadband), golden перегенерированы после merge |
| T-129 | **Паритет BF/cleanroom / P1, очередь 2: ADR-040 «FC flight-control parity profile v1»:** единый словарь параметров (rates type/rcRate/rate/expo/limit; PID P/I/D/FF/D_MIN; iterm relax/TPA/anti-gravity/airmode; фильтры gyro/dterm/RC smoothing; throttle mapping; deadband/trim; семантика gyro_model/imu_mode/калибровки), способ задания в `fc_config`/новой структуре с `struct_size`, дефолты BF 4.5.1 для обоих, применение BF host-HAL, эталонная кривая, допуски Level A/B, версионирование/golden | Dev-A/Dev-C + оркестратор (ADR) | T-113 (done); решения PO 2026-12-20; T-125…T-128 (семантика); **до AUDIT-010** | **done** — ADR-040 принят оркестратором: приватный `fc_parity_profile` (struct_size/version), дефолты BF 4.5.1, Level A/B допуски, без изменения `include/mt_api/`; `docs/adr/ADR-040-fc-flight-control-parity-profile.md` |
| T-130 | **Паритет BF/cleanroom / P1, очередь 2: cleanroom приводит семантику к BF 4.5.1:** rates ACTUAL, BF-единицы PID/FF/D_MIN, iterm relax/TPA/anti-gravity/airmode-off mix scaling, throttle mapping/idle, фильтры gyro/dterm/RC smoothing, лимиты pidSum/iterm, запас устойчивости на рабочих точках висения (thr≈1253/1285, step 0.2/0.4/0.8/1.0); реализовать по ADR-040 | Dev-C/Dev-A | T-129, T-126, T-128; **до AUDIT-010** | **done** — PR #126 squash-слит в `hy4-p0-parity` коммитом `fde589e`: приватный `fc_parity`, рейты/PID/DP-единицы BF, RC-smoothing/газ/лимиты, golden `hover_fc` `0xfc2df44a768b0d4e` (две генерации, 3 replay); cleanroom 58/58, `fc_parity` 128048/0, `flight_control_e2e` 131/0; CI-fix PR #128 `2c350a0` (GCC array bound + канонический нуль в rates ACTUAL), хеш `0x178bb4a0ef24bd8d` подтверждён на clang-cl/MSVC/GCC; после A-001 заменён на `0xfc2df44a768b0d4e`; повторные CI — run `50659559110`/`50659563316` |
| T-131 | **Паритет BF/cleanroom / P1, очередь 2: Betaflight host-HAL применяет общий профиль и согласован вывод моторов:** применять `fc_config`/parity profile к `pidProfile`/`controlRateProfile`/`mixerConfig`/`rcConfig`/`gyroConfig`, привести моторный выход к согласованному представлению (float/round/DShot вместо потери 1 мкс), проверить arm-порядок и throttle; тесты readback/таблицы газ→мотор | Dev-C/Dev-A | T-129, T-127; **до AUDIT-010** | **done** — PR #138 squash-слит в `hy4-p0-parity` коммитом `f8f4490` (+ `cffbeec` фикс homoglyph): профиль ADR-040 пишется в PG Betaflight, точный float мотора, readback/газ→мотор, golden `hover_bf` `0x3f88c1548340c81e` (A-001); betaflight 67/67, гейты зелёные; CI на `b20fd0e`: `50718794394`/`50718797512` |
| T-132 | **Паритет BF/cleanroom / P1, очередь 2: насыщение yaw и общий предел:** разобрать причину насыщения BF ~2.3–2.8 рад/с (pidSumLimitYaw/yaw PID/FF/лимиты мотора/физика), согласовать общий предел/эталон для обеих версий по решению PO, не требовать совпадения выше предела; e2e-проверка высокого yaw | Dev-C/Dev-A | T-129, T-130, T-131; **до AUDIT-010** | **done** — коммит `ce38c36` в `hy4-parity` (PR #139 закрыт без merge-коммита на GitHub): общий предел yaw 2.8 рад/с — решение T-132 (историческое); PO 2026-12-21 пересмотрел его до **3.6 рад/с** в T-133 (см. ADR-040, `fc_parity.h`, `L-003-hy4-parity`); e2e высокого yaw 174/0; cleanroom 58/58; golden не менялись |
| T-133 | **Паритет BF/cleanroom / P1, очередь 2: e2e-набор `flight_control_parity`:** C-тест `tests/unit/test_flight_control_parity.c` + Python-компаратор `tests/tooling/compare_flight_parity.py`: одинаковые RC-последовательности и hover-hold, матрица step/импульсы/синус/центр/газ/контакт/земля, прямое сравнение CR vs BF с допусками Level A (знаки, steady/mean ≤2%, overshoot ≤5 п.п., rise/lag ≤5 мс, rms/cross ≤2%, post-release ≤0.05 рад/с, angle ≤2–3°, Level B Δpos ≤0.1 м); интеграция в ctest fast/slow | Dev-A/Dev-C/Dev-I + QA | T-125…T-128, T-129; приёмка после T-130…T-132; **до AUDIT-010** | **done** — PR #141 squash-слит в `hy4-parity` коммитом `75e75e9`: `tests/unit/test_flight_control_parity.c` (58 сценариев/16 fast) + `tests/tooling/compare_flight_parity.py`, ctest fast/slow; Acro, air mode off в BF (патч 0032), BF-exact исправления cleanroom (одиночный AG/TPA, FF max-rate, deadband), общий предел yaw 3.6 (PO 2026-12-21), anti-taz off в desktop-профиле (патч 0033); критерии Level A уточнены PO (вариант A: settle time roll/pitch ≤0.25 с, yaw ≤1.5 с; относительный rms yaw + `rms≤0.10·|mean|`, относительные/Level B без ослабления) — ADR-040; golden `hover_fc` перегенерирован по ADR-040 §6 (`0xd5663d236c58b61a`, двойная генерация + 3 replay), `hover_bf` не менялся (`0x3f88c1548340c81e`). Компаратор: full 536 PASS, **Level A 0 / Level B 0**, fast 129 PASS, 0/0; cleanroom ctest 62/62, betaflight ctest 69/69 (compare с peer PASS в обе стороны); `flight_control_e2e` CR/BF 209/0; `check_deps/flags/symbols` OK |
| T-134 | **Паритет BF/cleanroom / P1, очередь 2: интеграция профиля паритета в приложение и сценарии:** единый профиль ADR-040 для desktop/web, обновить stage4/проверочные сценарии (убрать ненулевые демо-стики из проверочных сценариев/явно помечать), согласовать default throttle/hover и IMU config; Acro остаётся (angle/horizon — отдельно T-136); обновить `docs/handoff/mt_app.md` и `docs/handoff/fc_sitl.md` (калибровка/подсказки и предупреждение о ненулевом центре/триме выделены в T-144) | Dev-I / Dev-E / Dev-C | T-128, T-130, T-131, T-132, T-133, T-146; **до AUDIT-010** | **done** — PR #147 squash-merged в `main` `dc26b9d`: единые дефолты ADR-040 для desktop/web (cleanroom/BF): `MT_SIM_FC_HOVER_THROTTLE_US=1242`, единый timeline ARM 5200/газ 5800 (`mt_sim_fc.h/.c`, `mt_sim_main.c`, `mt_app.c`, `fc_msp_bridge.c`), `mt_sim_fc_default_config` (ICM42688P + `FC_IMU_INTERNAL`, High 8k/8k, CRSF 250 Гц, tune=0), `scene_rebind` обнуляет `tune`; проверочные сценарии stage4/stage4-bando/input держат roll/pitch/yaw по центру, старые демо-стики — только `--demo-sticks`; новый `test_app_fc_defaults` 32/0, `test_mt_app.py` дополнен, golden `hover_fc` перегенерирован по процедуре (`0x3aa251d1f7b2bc05`, первое расхождение тик 100), `hover_bf` бит-в-бит без изменений (`0x1de1f2f6b52d129d`); cleanroom ctest 64/64, CR↔BF компаратор full 560 PASS 0/0 / fast 133 PASS 0/0, WASM key-цели PASS, `fc_parity` 128051/0, гейты OK; CI PR #147 зелёный (`50835069278`/`50835069000`) |
| T-135 | **Паритет BF/cleanroom / P2, очередь 3: фиксация, golden/fixtures и документация:** перегенерировать golden/replays/фикстуры и обновить `docs/handoff/fc_sitl.md`, `docs/handoff/mt_app.md`, `docs/perf/fc_sitl.md`, ADR-039 (дефолты PID BF/принятое определение паритета), полный прогон гейтов/CI | Dev-G/Dev-A/Dev-C + QA | T-125…T-134, T-133; **до AUDIT-010** | **done** — PR #151 squash-merged в `main` `f8b7669`: 7 docs-файлов (ADR-039, ADR-040, handoff fc_sitl/mt_app/mt_sim, perf fc_sitl/mt_sim) — зафиксированы актуальные дефолты ADR-040 (PID/рейты/фильтры, yaw I=20), демпфирование yaw 2 1/с, hover 1242 мкс и timeline 5200/5800, границы T-144/T-145, определение паритета и санкционированные отклонения; устаревшие 2.8/3.6/T_HOVER=1256/ARM 2600/старые хеши помечены историческими; golden/replays/fixtures проверены и актуальны без перегенерации (hover `0x195ddfcff020b547`, step `0xd4bd77b9bbf625f1`, hover_fc `0x3aa251d1f7b2bc05`, hover_bf `0x1de1f2b6b52d129d` — уточнить опечатку по факту `0x1de1f2b6...`), fixture `fc_sitl_bf_msp` 158/0; локальные гейты: cleanroom SDL ctest 66 (65 PASS/1 SKIP), slow 4 (3 PASS/1 SKIP), BF headless ctest 72 (70 PASS/2 SKIP), parity CR 58/142, BF 58/199, comparator full 560 PASS 0/0 / fast 133 PASS 0/0, `det_*` PASS, `check_deps/flags/symbols/mojibake/diff-check` OK; CI по указанию PO не проверялся до завершения всех задач |
| T-136 | **Angle/horizon режим и air mode как продуктовая опция:** отдельная задача для жалоб новичков на дрейф в Acro; включать только по отдельному решению PO; Acro остаётся основным; **Angle и Horizon должны иметь такой же паритет с Betaflight, как Acro (ADR-040, Level A/B, e2e-набор паритета); расширить задачу air mode — с паритетом с Betaflight и возможностью отключения (переключатель/настройка)** | Dev-I/Dev-C/Dev-E | T-134; T-144; T-133 (done); **не блокирует AUDIT-010** | planned — P2 / опционально, по решению PO |
| T-137 | **Бенчмарк комбинаций графических настроек (Windows; ПЕРЕД T-122 и T-124; приоритет поднят PO 2026-12-21):** написать Windows-инструмент/скрипт, который многократно запускает короткий самый нагруженный по графике сценарий с КАЖДОЙ комбинацией настроек графики, включая разные разрешения и режимы окна (window/borderless/fullscreen); если у пункта настроек слишком много значений — брать 3 значения (условно минимальное/среднее/максимальное), для булевых — оба состояния; сценарий и фиксированный базовый набор настроек зафиксировать/задокументировать (выбрать самый тяжёлый короткий, например stage4-bando после проверки); VSync принудительно 0, одинаковый прогрев/длительность/повторы; **обязательно: бенчмарк работает локально, без интернета и без ИИ-агентов — только запуск программы с множеством прогонов и логи; логи сохраняются с timestamp с точностью до миллисекунд** (каждая запись/запуск; формат timestamp и файла задокументировать, например ISO-8601 с .mmm или epoch_ms); писать лог каждого запуска: минимум список фактически применённых настроек, timestamp (мс) и FPS; подумать и добавить полезное (mean/median/p95/p99/min/max FPS и frame time, количество кадров/ошибки, режим окна/разрешение/внутренний масштаб, постобработка/visibility, повтор, длительность, стабильность); метаинформацию (модель GPU/драйвер, ОС/сборка, CPU/RAM, версия сборки/коммит, монитор/режим экрана, дата) писать ОДИН раз в заголовке лога, не дублировать в каждом запуске; машиночитаемый формат (CSV/JSONL + header) и понятный README для пользователя: как запустить на разных компьютерах, куда сохраняются логи, как передать логи в T-124 и использовать в T-122; устойчивость к ошибкам/пропускам запусков; инструмент только Windows (можно отдельный exe/скрипт), не менять геймплей; результат — готовый бенчмарк + инструкция + тестовый прогон; сбор логов на разных ПК выполняет PO; анализ — Deep Researcher в T-124, логи/метрики также используются в приёмке T-122 | Dev-G/Dev-I/Dev-D + QA/PO (запуск на разных ПК) | T-114 (done); **не блокирует Stage 4/AUDIT-010**; **short-режим (PO 2026-12-21, PR #143 squash `7dca806`)**: лаунчеры `run_short.cmd` и `run_oneclick_short.cmd`, флаг `--short` пишет в `--out-dir` ТОЛЬКО ОДИН файл `runs_short.csv` (append; заголовок один раз; рабочие файлы `mt_app` во временном каталоге вне логов; без metadata/plan/jsonl/raw/команд/статусов/метаданных); колонки — 23 значения настроек `settings_graphics.json` + `fps` + 4 метрики `mean_ms`/`p95_ms`/`p99_ms`/`max_ms`; `output/t137-benchmark` пересобран (657 файлов, 29,16 МБ, `MANIFEST.json`, встроенный Python 3.12.4), проверены `run_short.cmd` и `run_oneclick_short.cmd` при PATH без системного Python: в out-dir ровно один `runs_short.csv`, строки только настройки/fps/метрики; CI на `main` — success (`ci` run 50793968092, `betaflight-desktop` run 50793967977) |
| T-139 | **Фикс красного CI после волны T-119+T-121 (бывш. локальный `T-001-deepseek`, глобальный номер присвоен при слиянии ветки `deepseek` в `main`):** устранить `-Wunused-but-set-global` в `tests/unit/test_rr_core.c` (wasm-node, clang) и `-Wmaybe-uninitialized`/C2220 для `ta` в `src/app/mt_app.c` (linux-x64/arm64, windows-msvc, betaflight-desktop); локально воспроизвести предупреждения под строгими флагами и подтвердить сборку; PR в `deepseek` | Dev-G/Dev-D/Dev-I (`tests/unit/test_rr_core.c`, `src/app/mt_app.c`) | CI run 50661707586, 50661710500 (FAIL); T-119/T-121 (done) | **done** — PR #131 (squash `47ae4e3`, ветка `fix/T-001-deepseek-ci-green` от `deepseek`): `ta`/`tb` инициализированы в `sim_step_tick`, `(void)`-чтения mock-счётчиков под Emscripten; GCC clean 58/58, clang-cl 2/2, Emscripten 42/42; повторный один CI на `deepseek` — см. журнал `L-007-deepseek` |
| T-140 | **Стабилизация CI (фикс красного `main` после волны T-109…T-112):** best-of-3 в перф-гейте контактного шага `ground_support_test` (`cp_step contact` 25,081 мкс/тик при лимите 25,0 — одиночный выброс general-purpose runner, не регрессия физики); бюджет C4 и проверка не ослаблены, все 3 замера печатаются | Dev-G (оркестратор по указанию PO) | T-125; CI run 50705395064 (FAIL, linux-x64) | **done** — 2026-12-21, PR #136 (squash `9bbd003`), ветка `fix/T-140-ground-support-perf-gate` (перенос `1ca7a99` из закрытой ветки hy4): `test_contact_perf` — 3 окна × 100 000 тиков, минимум против ≤25 мкс/тик; локально GCC: cb 8,27 / cp 9,47 мкс/тик (best of 3), `ground_support_test` PASS; `docs/perf/core_body.md` дополнен; тот же фикс в `hy4-p0-parity` — локальный `T-001-hy4-p0-parity` (дубль, слияние `56f54ce`) |
| T-141 | **Исправление политики fork PR для sccache (найдено на ревью T-109):** `SCCACHE_GHA_VERSION` включал GHA-бэкенд sccache даже при `SCCACHE_GHA_ENABLED=false`; сделать VERSION условным; зафиксировать поведение при rate limit GHA cache (429) | Dev-G (оркестратор по указанию PO) | T-109 (done); ADR-041 | **done** — 2026-12-21, PR #137 (squash `8b0de8f`), ветка `fix/T-141-sccache-fork-policy`: условный `SCCACHE_GHA_VERSION` в `ci.yml`/`betaflight.yml` (для форков пуст → локальный диск), уточнение `docs/handoff/ci_testing.md` и ADR-041; YAML/check_mojibake OK |
| T-142 | **Anti-bloatware research/audit (post-Stage-4 техдолг; запрос PO 2026-12-21):** большой ресёрч/аудит по всему проекту — инвентаризация и метрики размера/сложности/дублирования по модулям (C17, shaders, Python tools, tests, docs); статический анализ (clang-tidy, Clang Static Analyzer/scan-build, GCC `-fanalyzer`, cppcheck, PVS-Studio/CodeQL/semgrep — выбрать лучшие для стека), прогонка AST (clang AST/query, libclang/Clang Plugin, tree-sitter/ast-grep для C и Python), IWYU/граф зависимостей; поиск мёртвого кода (неиспользуемые функции/переменные/ветки/флаги/CMake-цели/CLI-флаги/ресурсы/шрифты/API; nm/objdump/dumpbin, `ld --print-gc-sections`, wasm-objdump, gcov/llvm-cov по ctest/e2e/сценариям); дубли/копипаст (jscpd и др.), сложность (lizard/radon), Python (ruff/pyflakes/vulture/mypy/bandit); динамический анализ (ASan/UBSan/MSan, valgrind/Dr.Memory, perf/ETW/PGO-профили, фаззинг парсеров `.mtlvl`/JSON/`.mtreplay`); отчёт с находками (`file:line`, severity, риск) и приоритезированным планом рефакторинга по зонам. Инструменты разрешены любые; новые зависимости/бинарники в репо/CI — только через ADR; `include/mt_api/*` заморожен, `research/` и `third_party/` вне ревизии; сохранить детерминизм/golden/гейты; код в T-142 не меняется | Dev-G/Dev-D/Dev-C/Dev-A/Dev-H/Dev-I + QA/Deep Researcher/аудитор | Stage 4 закрыт (AUDIT-010 PASS); не блокирует MVP; после Stage 4 | planned — **post-Stage-4 / P2 (техдолг)** |
| T-143 | **Anti-bloatware refactoring (по отчёту T-142):** удаление мёртвого кода и дублей, упрощение/декомпозиция раздутых файлов и функций, чистка неиспользуемых зависимостей/опций/CMake-целей/CLI-флагов/артефактов, рефакторинг по зонам отдельными PR; без изменения функционала и публичных контрактов (ADR при необходимости), с сохранением детерминизма/golden/тестов/гейтов и метриками до/после | все Dev-зоны + QA | T-142; после Stage 4 | planned — **post-Stage-4 / P2 (техдолг)** |
| T-144 | **HID-калибровка по устройствам и запрет использования неоткалиброванного пульта (решение PO 2026-12-21; выделено из T-134):** нельзя пользоваться пультом, пока он не прошёл калибровку; хранить отдельные калибровки в `settings_calibration.json` по стабильному идентификатору HID-устройства: serial number (если непустой и уникальный), иначе fallback VID:PID + usage + hash HID report descriptor и/или стабильный device path; учесть, что HID-дескриптор и VID:PID не уникальны у одинаковых пультов без уникального serial (общая запись с предупреждением/ограничением); версионировать формат и мигрировать старую одиночную калибровку; при отсутствии/неполной калибровке блокировать управление/полёт, оставляя доступ к UI калибровки; исключения — клавиатура, виртуальный/веб-HID и тестовый/симуляционный ввод; UI-подсказки о ненулевом центре/триме и статусе калибровки, тесты, документация; `include/mt_api` не менять без ADR | Dev-I / Dev-E / Dev-F | T-099 (done); T-101 (done); координация с T-134 (app/UI); до AUDIT-010 | **done** — PR #148 squash-merged в `main` `10a5598`: `settings_calibration.json` v2 по устройствам (`format_version=2`, `devices`), ключ `serial:<serial>` при уникальном serial, иначе `desc:<vid>:<pid>:<usage_page>:<usage>:<fnv1a64 report descriptor>` или `path:...`; fallback-записи `shared=true` (предупреждение для одинаковых пультов без serial); миграция v1/старого файла; блокировка управления/ARM/старта полёта при отсутствии/неполной калибровке физического HID-пульта с доступом к UI калибровки, снятие после калибровки без перезапуска; исключения — клавиатура, виртуальный/REPLAY, WebHID/Gamepad, тестовый ввод; UI статус калибровки и предупреждение о ненулевом центре/триме (`fc_parity_center_nonzero()`); новые/расширенные тесты `app_calibration_unit` 62, `platform_hid_unit`, `ui_layer_unit` 953, `mt_app_e2e` PASS, сценарий `calblock`; cleanroom ctest 63/63 (headless), `check_deps/flags/symbols/mojibake/diff-check` OK; CI по указанию PO не проверялся (один раз после T-144/T-145/T-135) |
| T-145 | **Реализация HID hot plug (следующая задача после T-144):** горячее подключение/отключение/переподключение HID-пультов во время работы приложения: автоматически обнаруживать устройство, выбирать сохранённую калибровку по стабильному ключу T-144 без перезапуска, для нового неоткалиброванного пульта блокировать управление и направлять в калибровку, при отключении переходить в безопасное состояние, корректно обрабатывать смену устройства/порта; тесты (включая виртуальный HID) и документация; `include/mt_api` не менять без ADR | Dev-F / Dev-I / Dev-E | T-144; T-101 (done); до AUDIT-010 | **done** — PR #150 squash-merged в `main` `96f83f3`: полноценный HID hot plug attach/detach/reconnect (кэш различает path+serial+product+VID:PID+usage+backend; desktop watcher сравнивает serial/версию/интерфейс/шину); при отключении активного пульта переключение на другое устройство/klaviaturnyy fallback с безопасным нейтральным RC (газ 1000) или failsafe, при подключении/смене порта калибровка `settings_calibration.json` v2 подхватывается по ключу T-144 без перезапуска (`CALIBRATION_SWITCHED`); новый неоткалиброванный физический/debug-пульт блокирует управление/ARM/старт (`FLIGHT_BLOCKED`, баннер «ТРЕБУЕТСЯ КАЛИБРОВКА ПУЛЬТА»), мастер калибровки доступен, сохранение калибровки сразу освобождает; UI-канал `ui_hid_link_set` (NONE/CONNECTED/FALLBACK/DISCONNECTED/BLOCKED) на всех экранах, строки RU/EN `hid.link_*`; сценарий `hotplugcal` (attach/detach/reconnect, смена порта, блокировка B, подхват A, keyboard fallback, сохранение калибровки B); cleanroom ctest 63/63 (headless), `platform_hid_unit` 5585, `app_calibration_unit` 95, `ui_layer_unit` 975, `mt_app_e2e` 460, `check_deps/flags/symbols/mojibake/diff-check` OK; betaflight/SDL локально не собирались (CI один раз после всех задач) |
| T-146 | **Баг (P1, перед T-134): медленный yaw на полном отклонении стика в cleanroom и Betaflight (~180 °/с; pitch/roll ~600 °/с):** воспроизвести в обеих версиях (CR/BF, приложение/сборка и e2e), выяснить, связано ли поведение с общим пределом паритета 3.6 рад/с (~206 °/с) или с настройками рейтов/лимитов yaw; проверить, что `FC_PARITY_YAW_LIMIT_RPS/DPS` не является production-ограничением, согласовать и исправить рейты yaw; вернуть нормальные рейты yaw (~670 °/с — уточнить эталон по дефолтам BF 4.5.1/ADR-040 и прежним значениям); добавить регрессионный тест/e2e, обновить документацию; Acro/angle/horizon (T-136) не смешивать; до AUDIT-010 | Dev-C / Dev-A / Dev-I | T-132, T-133 (done); **перед T-134**; до AUDIT-010 | **done** — PR #146 squash-merged в `main` `a1ddf0b`: причина — ошибочное роторное демпфирование yaw `8·ratio` в `cb_integrator.c` (8 1/с относится к roll/pitch; на yaw ограничивало плато ~3.6–4.1 рад/с ≈206–234 °/с) при корректных рейтах ACTUAL 670 dps и пороге 3.6 только Level A; fix: `damp_yaw=2·ratio`, yaw I 80→20 в общем профиле ADR-040 (CR/BF синхронно); golden `hover`/`step`/`hover_fc`/`hover_bf` перегенерированы по процедуре (`0x195ddfcff020b547`, `0xd4bd77b9bbf625f1`, `0x56cdab8550ae8c52`, `0x1de1f2f6b52d129d`), fixture `fc_sitl_bf_msp` обновлена (yaw I=20); e2e CR/BF 215/0, parity CR 142/0 / BF 199/0, компаратор full 560 PASS 0/0, fast 133 PASS 0/0, `fc_parity` 128051/0, `det_*` PASS, гейты OK; CI PR #146 зелёный (`50824334260`/`50824334211`) |
| T-147 | **Баг MSP-моста BF Configurator (P1):** 1) при горячем подключении BF Configurator соединение работает только когда окно программы активно — исправить; 2) зависают вкладки BF Configurator (режимы/моторы/приёмник/CLI и остальные) — проверить и исправить, возможно следствие неактивного окна/цикла событий; 3) при нажатии «сохранить и перезагрузить» программа зависает — должно сохраняться и перезагружаться, определить и реализовать хранение настроек BF Configurator; **e2e-проверки для всех трёх сценариев** (горячее подключение при неактивном/активном окне, вкладки, save/reboot и сохранение настроек) | Dev-I / Dev-F / Dev-E | T-102 (BF bridge, done); T-145 (HID hotplug, done); T-134 (done); до AUDIT-010 | **done** — PR #153 squash-merged в `main` `a1d1b6c`: горячее подключение BF Configurator работает без активного окна — добавлен `app_bg_service()` (poll моста + `fc_msp_service()`, BF `bf_host_msp_service()` с двумя проходами `mspSerialProcess`/CLI), работает при потере фокуса, сворачивании и паузе; зависание вкладок исправлено тем же фоновым дренажом MSP/CLI и сохранением хвоста ответа при reboot (`fc_bridge_io_drop_input`); save/reboot: патч 0034 (`loadEEPROM`/`writeConfigToEEPROM` — NVM-снимок PG в формате MTBF + CRC16) + файловый backend `settings_bf_nvm.bin` (атомарная запись, читается после reboot/перезапуска приложения; отключается `--no-save`/headless без `--settings`); e2e `bf-bridge-bg`/`bf-bridge-tabs`/`bf-bridge-save` (530 проверок), unit `fc_sitl_bf_msp` 179/0, `fc_sitl_bf_bridge` 119/0, `app_bf_bridge` 53/0; cleanroom 63/63, betaflight subset 14/14, `det_hover_bf` PASS, гейты OK; CI по указанию PO не проверялся |
| T-148 | **Баг: при открытом меню на фоне рисуется сцена с уровнем (непонятно каким) и происходит управление полётом:** когда пользователь находится в меню, отключить прорисовку уровня (не скрывать, а именно отключать рендер сцены) и управление полётом, чтобы не тратить ресурсы; сохранить корректный возврат в полёт; **e2e-проверка**, что в меню нет рендера уровня и полётного тика/управления, после выхода полёт возобновляется корректно | Dev-I / Dev-E / Dev-D | T-134 (done); до AUDIT-010 | **done** — PR #154 squash-merged в `main` `a692dbf`: при любом открытом меню/модалке (все экраны кроме `UI_SCREEN_FLIGHT`, `ui_state.modal`) отключены рендер сцены уровня и полётный тик/управление: `app_menu_active()`, `rr_render_ui_only()` (фон + только `RR_PASS_UI`, 0 scene-объектов), `sim_step_tick`/HID/FC не вызываются, состояние симуляции/FC заморожено, `hid_enabled=0`; при выходе в `FLIGHT` тик/управление/рендер сцены возобновляются без потери состояния; диагностика `RENDER_MODE`/`flight_ticks`/`scene_frames`; unit `test_render_ui_only_t148`, e2e `mt_app_smoke` 113 / `mt_app_e2e` 493 (сцена/тик только в FLIGHT, модалка в паузе, возврат RESUME), cleanroom ctest 65/65, `render_retro_core_unit`/`ui_layer_unit`/`encoding_hygiene_test`, `check_deps/flags/symbols/mojibake/diff-check` OK; CI по указанию PO не проверялся |
| T-149 | **Реальная индикация загрузки уровня:** заменить заглушку «загрузка 64%» на фактический прогресс загрузки уровня (реальные этапы/проценты, детерминированный UI); **e2e-проверка** прогресса и завершения загрузки | Dev-E / Dev-D / Dev-I | T-134 (done); до AUDIT-010 | **done** — PR #155 squash-merged в `main` `a066e4a`: заглушка «64%» заменена реальной пошаговой загрузкой (`src/app/app_loading.c/.h`, `mt_app.c`) — этапы read 10%, parse 35%, upload 55% (headless skipped=1), preset 70%, physics 85%, rebind 95%, ready 100%, один этап на кадр без sleep, прогресс монотонен 0→100%; UI-only кадры загрузки (T-148), логи `LOAD_BEGIN`/`LOAD_PROGRESS`/`FLIGHT_START`/`LOAD_DONE`, ошибка этапа очищает ресурсы и возвращает на LEVELS с error-banner; приватный `ui_loading_set`/этапы/локализация RU/EN; `app_loading_unit` 55 проверок, `ui_layer_unit` 997, e2e `loading` (0→10→35→55→70→85→95→100, `skipped=1`, `FLIGHT_START`, `LOAD_DONE`, повторяемый хеш), `mt_app_e2e` 529 / `mt_app_smoke` 113; cleanroom ctest 64/64, `check_deps/flags/symbols/mojibake/diff-check` OK; GL/betaflight локально не проверялись (submodule), CI по указанию PO не проверялся на момент приёмки |
| AUDIT-009 | **Промежуточный независимый read-only аудит Stage 4 перед HR-002 (T3):** проверить закрытие HR-001 (T-085/T-086/T-087), исправление CI T-088 (оба workflow зелёные, без подавлений/подгонок), отсутствие регрессов UI/FC/OSD/HID, актуальность STATUS/handoff/сборки и снимков HR-002, контракты/детерминизм/лицензии в части Stage 4; отчёт `docs/audit/AUDIT-009-stage4-interim.md`; BLOCKER/MAJOR должны быть исправлены до HR-002 | Аудитор T3 | T-085, T-086, T-087, T-088; **до HR-002** | **done — FAIL** (2026-12-19): A-001 BLOCKER (кнопки модалок под панелью; HR-001-04 фактически не закрыт), A-002 MAJOR (PO: GFX-настройки только UI-local), A-003 MAJOR (`output/hr-002` недостоверны/устарели), A-004…A-007 MINOR, A-008 INFO; T-088 подтверждён (CI зелёные, без подавлений); non-PO фиксы T-090/T-091 выполнены (A-001/A-003/A-004…A-007); A-002: решение PO получено (реализовать разрешение/vsync/окно/качество/HUD/OSD; камеру нет); A-008: реальный Radiomaster Pocket проверен PO (выявлены 8i/8j); HR-002 проведена (HR-002-ui.md); до AUDIT-010 — исправления по HR-002 и повторная проверка |
| AUDIT-010 | **Финальный независимый read-only аудит Stage 4 и закрытие гейта (T3):** включая проверку результатов perf-тестов T-089 на реальной GeForce 9600 GT; отчёт `docs/audit/AUDIT-010-stage4-final.md`; BLOCKER/MAJOR блокируют закрытие этапа | Аудитор T3 | T-076, HR-UI, T-084, T-085, T-086, T-087, T-088, AUDIT-009, HR-002, T-089, T-092…T-103, T-104…T-112, T-113, T-114…T-123, T-125…T-135, T-144, T-145, T-146, HR-003 | planned — после исправлений по HR-002 (T-092…T-103), T-089, T-113, паритета управления полётом T-125…T-135, задач ускорения сборки T-104…T-112 (Queue 2 — перед аудитом), оптимизации графики T-114…T-123 (перед аудитом), повторной проверки AUDIT-009 и закрытия открытых находок; до аудита — HR-003 (калибровка/привязки), T-146 (yaw), T-144/T-145 |
| AUDIT-001-graphics-opt-hy4-audits | **Независимый read-only аудит оптимизации настроек графики (T3):** волна T-114…T-121, T-137, T-139, RESEARCH-09, D-40, `docs/perf/*`; проверить реальность замеров/логов, соответствие решениям PO, T-137 (offline, ms-timestamp, машиночитаемый формат, README), контракты/детерминизм, актуальность STATUS/perf/handoff; отчёт `docs/audit/AUDIT-001-graphics-opt-hy4-audits.md` | Аудитор T3 (независимый субагент) | T-114…T-121; T-137; T-139; RESEARCH-09; до AUDIT-010 | **done — PASS WITH FINDINGS** (2026-12-21, PR #144, squash `df2dad1` в `hy4-audits`): BLOCKER/MAJOR нет; A-001 MINOR (short-лог T-137 без ms-timestamp — требование PO выполнено только в полном режиме), A-002 MINOR (сырые логи T-116/T-118/T-119 вне репозитория), A-003 INFO (нет формального `fixed-verified` по AUDIT-009 — за AUDIT-010), A-004 INFO (60+ mean при 25 % borderless, p95 >16,7 мс; нативный 1080p и T-122 PENDING), A-005 INFO (развести формулировку «без камеры» и `camera_profile` T-114). Проверки: `git diff fcf43eb..HEAD -- include/mt_api research/` пусто, `check_deps` 14, `check_flags` 30, `check_symbols` 9/65078, `test_gfx_benchmark.py` 5918 PASS, `gh api` 12 PR/12 CI-run реальны, SSIM-пороги 0.98/0.005 не ослаблены. Отчёт принят, гейт Stage 4 не закрывает — финальный PASS только после AUDIT-010 и T-122 |
| AUDIT-002-fc-bf-parity-hy4-audits | **Независимый read-only аудит паритета cleanroom vs Betaflight 4.5.1 (T3):** ADR-040, T-125…T-133, T-136 (planned), AUDIT-001-hy4-p0-parity, golden/компаратор/air mode/anti-taz/предел yaw 3.6, RC/IMU/моторный тракт; отчёт `docs/audit/AUDIT-002-fc-bf-parity-hy4-audits.md` | Аудитор T3 (независимый субагент) | T-125…T-133; T-134/T-135/T-136; ADR-040; до AUDIT-010 | **done — PASS WITH FINDINGS** (2026-12-21, PR #145, squash `5f96e75` в `hy4-audits`): BLOCKER/MAJOR нет; A-001 MINOR (устаревшие 2.8 в строке T-132 — исправлено этой правкой STATUS), A-002 MINOR (старые хеши в верхних разделах `docs/perf/mt_sim.md`,Epoch T-010/T-014, без пометки «устарело»), A-003 INFO (CR↔BF-компаратор и fast 129 локально не воспроизведены — нет BF-сабмодуля; подтверждено CI 70/70 и самосравнением 58/536), A-004 INFO («64/64» требует оговорки: 64 при SDL/desktop-HID, 63/63 в CI и virtual HID). Повторно подтверждены `fixed-verified` все находки AUDIT-001-hy4-p0-parity (A-001…A-007, в т.ч. pitch I=84, 210 уникальных ID логов, хеши golden, ADR-040 deviations). Проверки аудитора: изолированная сборка cleanroom 173/173 (GCC 16.2.0), `ctest -LE slow` 63/63 (2 SKIP по дизайну), `check_deps` 14 / `check_flags` 32 / `check_symbols` 9/69075, `flight_control_e2e` 209/0, `fc_parity` 128050/0, determinism `hover_fc` 4801/480000 `0xd5663d236c58b61a`, CF-компаратор self 58/536 0/0, PR/CI через `gh` реальны. A-002/A-003/A-004 остаются открытыми до AUDIT-010 |

### Открытые вопросы Stage 4
- **OQ-1 (позиция пилота → SNR):** решён PO (2026-12-18): «дом пилота» = точка спавна уровня/старта; динамический SNR от спавна до дрона — T-082 (SNR в `mt_test_frames` по-прежнему задаётся флагом `--snr`).
- **OQ-2 (зависимость SDL3/HIDAPI):** решён PO/оркестратором (2026-12-18, **ADR-037**): вендорить SDL3 3.4.22 (`third_party/SDL`, zlib) как кроссплатформенный слой (окно/события/GL-контекст, ввод, HIDAPI, аудио, Emscripten для Stage 5) и использовать встроенный SDL3 HIDAPI для desktop HID в T-073; `SDL_Joystick`/Gamepad — только fallback (16.7 мс > C7), WebHID/Gamepad — JS-глю в Stage 5.
- **OQ-3 (UI декларативный vs императивный):** по ресерчу рантайм — императивный `ui_layer`; HTML/CSS — только design-time макет (T-068). Отступление в сторону декларативного UI потребует ADR/решения PO.
- **OQ-4 (первая картинка):** минимальный путь T-069 → T-070 → T-075 (3 задачи; без OSD/UI/HID), но по решению PO генератор тестовых картинок T-072 выполняется до T-075 и зависит от T-069/T-070/T-071.

### План ускорения сборки (Stage 4 blocker, T-103)

- **Решение PO (2026-12-20):** единая версия clang-cl — **20.1.8**; 19.1.7 — только fallback.
- **Очередь 1 — сильный эффект, блокирует T-095:** T-104 (пин 20.1.8) → T-105 (guarded pragma
  `post_update_lut`) → T-106 (идемпотентный `prepare_betaflight`) → T-107 (переиспользуемые
  build-каталоги + Windows headless-preset без SDL) → T-108 (валидация/переход cleanroom на
  clang-cl 20.1.8).
- **Очередь 2 — малый эффект/высокая стоимость, перед AUDIT-010:** T-109 (ccache/sccache + ADR)
  → T-110 (обрезка/предсобранный SDL) → T-111 (кэш субмодуля/зависимостей в CI) → T-112
  (отдельный SDL3 job в CI — покрытие, не ускорение).
- **Не планируются (отклонены исследованием):** PCH для собственных целей и unity build;
  оптимизация времени тестов — отдельная тема вне ускорения сборки.

## План оптимизации графики (Stage 4, T-114…T-123; приоритеты PO/оркестратора 2026-12-20)

Основание: RESEARCH-09 (`docs/current_research/09_9600gt_perf/report.md` §10, §12–§14), ответы и
пометки PO 2026-12-20 (переключаемая постобработка; Performance без тяжёлых FPV-эффектов +
visibility contrast+presharp; Competitive с лёгкими эффектами; окно/разрешение отвязаны от
пресетов; старт с Performance, Ultra/True вручную с предупреждением). Правило волн:
`docs/ORCHESTRATOR.md` §15.4 — CI не ждётся на каждом PR, один прогон CI на `main` после слияния
волны, затем исправления.

- **Очередь 1 — максимальный эффект при минимальных затратах времени (влияет на 60+ FPS):**
  - **T-115** — compile-time специализация `post_vtx`/`post_grade`/`post_optics no_ca` + управляемые
    переключатели постобработки (ожидаемо −11…−25 мс);
  - **T-117** — внутренний масштаб 25–100% + SSAA 1.25× (True), borderless/fullscreen с низким
    present-налогом (ожидаемо −9…−13 мс present; окно/разрешение отдельно от пресетов);
  - **T-116** — visibility contrast+presharp при 25–40% (малая стоимость, качество картинки;
    выполняется после T-115 из-за общего `post_vtx`).
- **Очередь 2 — остальные задачи (стоимость выше/эффект меньше или зависит от очереди 1):**
  T-114 (7 пресетов, Custom, `settings_graphics.json`, UI), T-118 (финальный 1080p-композит,
  −5…−10 мс), T-119 (батчинг UI/меню ≤250 DC), T-120 (sky/world-шейдеры), T-121 (CPU bando/BF),
  T-137 (бенчмарк, ПЕРЕД T-122), T-122 (приёмка 9600GT 1920×1080 с использованием бенчмарка), T-123 (P2 динамическое разрешение).
- **Волны:** волна 1 — T-115 и T-117 параллельно; после слияния T-115 — T-116 (при наличии
  возможности параллельно с оставшейся работой T-117); один прогон CI после слияния очереди 1.
  Затем задачи очереди 2 волнами по зонам/зависимостям; на каждую волну один прогон CI на `main`.
- **Перед T-122 и T-124 (решение PO 2026-12-21: бенчмарк раньше приёмки; Windows, требуется
  участие пользователя; не блокирует Stage 4/AUDIT-010):** **T-137** — Windows-бенчмарк:
  многократный запуск короткого самого нагруженного сценария с каждой комбинацией графических
  настроек (включая разрешения и режимы окна; для многозначных пунктов — 3 значения
  min/среднее/max); **работает локально, без интернета и без ИИ-агентов — только запуск
  программы с множеством прогонов и логи; логи сохраняются с timestamp с точностью до
  миллисекунд**; лог каждого запуска (настройки + timestamp (мс) + FPS и доп. метрики),
  метаинформация один раз в заголовке лога; PO запускает на разных ПК и собирает логи.
  **T-122 выполняется после T-137 и использует бенчмарк** (его прогоны/логи/метрики и матрицу
  настроек) в приёмке; Deep Researcher анализирует логи в T-124.
- **После T-122 и T-137 (исследование, не блокирует Stage 4/AUDIT-010):** **T-124** — ресёрч единой оценки
  влияния графических настроек на FPS (RESEARCH-09 + предварительные/подробные замеры на двух
  9600 GT DDR2/DDR3, GTX 1050 Ti, при возможности RX 550; единый протокол и формула для пресетов и
  Custom). Не срочная; зависимость от T-122 и T-137; в зависимости AUDIT-010 не входит.

## Post-Stage-4 техдолг: anti-bloatware (запланировано PO 2026-12-21)

**Статус:** post-Stage-4, не блокирует MVP/Stage 4; старт — после закрытия Stage 4 (`AUDIT-010` PASS). Запрос PO 2026-12-21: T-142 (ресёрч/аудит) → T-143 (рефакторинг по отчёту). Новые инструменты/зависимости в репозиторий/CI — только через ADR; код в T-142 не правится.

- **Цель:** устранить «раздутость» кода по всему проекту (anti-bloatware): мёртвый и дублирующийся код, лишние абстракции/ветки/опции/зависимости/артефакты, раздутые файлы и функции, устаревшие заглушки и комментарии; повысить сопровождаемость без изменения поведения, детерминизма и публичных контрактов.
- **Разрешено:** применять любые инструменты статического/динамического анализа (выбирать лучшие для стека CMake + Ninja + C17 + clang-cl 20.1.8/GCC/MSVC/Emscripten + Python 3.12), включая установку временных инструментов локально; инструменты/конфиги/правила, добавляемые в репозиторий или CI, — через ADR и без бинарников/секретов.
- **Статический анализ и AST:** clang-tidy (включая собственные checks), Clang Static Analyzer (`scan-build`), GCC `-fanalyzer`, cppcheck, PVS-Studio (free/OSS) / CodeQL / semgrep; прогонка AST — `clang -ast-dump`/`clang-query`, libclang/Clang Plugin, tree-sitter/ast-grep (C и Python); IWYU и граф зависимостей/заголовков; для Python — ruff, pyflakes, vulture, mypy, bandit, radon.
- **Поиск мёртвого кода:** неиспользуемые функции/переменные/параметры/ветки/флаги/константы/шрифты/ресурсы, CMake-цели/опции/переменные, CLI-флаги, публичные/приватные API (nm/llvm-nm/objdump/dumpbin, `ld --print-gc-sections`, wasm-objdump, gcov/llvm-cov/LCOV по ctest/e2e/сценариям); дубли и копипаст (jscpd/similarity), сложность (lizard/radon/цикломатика), инвентаризация размера по модулям.
- **Динамический анализ:** ASan/UBSan/MSan (clang-cl/GCC), valgrind/Dr. Memory, perf/ETW/профили времени и аллокаций, PGO-профили, фаззинг парсеров (`.mtlvl`, JSON/настройки, `.mtreplay`, Python-инструменты), стресс-сценарии и покрытие ветвей; проверка утечек/неинициализированных чтений/UB.
- **Ограничения:** `include/mt_api/*` заморожен (удаление/изменение публичного API — только отдельный ADR с версионированием; обратная совместимость v0.1); `research/` — архив, не редактируется; `third_party/` — только политика версий/сборки без форка; сохранить детерминизм R1–R15/M8, golden/SSIM, все гейты (`check_deps/flags/symbols/mojibake`, ctest/CI на всех платформах, betaflight/WASM/ARM64).
- **Артефакты T-142:** отчёт `docs/current_research/10_anti_bloatware/report.md` (методика, версии инструментов, воспроизводимые команды, метрики до, находки с `file:line` и severity, оценки риска/выигрыша, приоритезированный план рефакторинга по зонам; при необходимости — машинные JSON/CSV и AST-правила); отчёт read-only по коду, ревью оркестратора; реализация — T-143 (и/или отдельные задачи по зонам).
- **Критерии приёмки T-142:** все ключевые инструменты прогнаны и зафиксированы с версиями; находки классифицированы (BLOCKER/MAJOR/MINOR/INFO) и проверяемы (команда + `file:line`); план рефакторинга упорядочен по риску/эффекту и разбит по зонам владения; код/публичные контракты не изменены; гейты репозитория не сломаны; ограничения и непроверенное честно перечислены.
- **T-143:** выполнение принятого плана рефакторинга волнами/PR по зонам с тестами, golden/детерминизмом и метриками до/после; каждая волна — с локальными гейтами и одним CI на `main` (§15.4).

## Итоги волны HR-002 (T-098…T-102; 2026-12-20)

Все пять незавершённых задач HR-002 реализованы, приняты и слиты в `main` (CI-прогон на `main`
после слияния волны: `ci` https://github.com/kotik-1337/FuckPV/actions/runs/50627073424 и
`betaflight-desktop` https://github.com/kotik-1337/FuckPV/actions/runs/50627073422 — PASS):

- **T-098** — PR #114, squash `0b2b640`: настройки «Графика»/окно/«Дрон/VTX» реально применены
  (разрешение/режим окна — со следующего запуска, VSync/качество/HUD/OSD/FPS/прозрачность OSD и
  мощность VTX — live); PID/рейты в BF читаются из Betaflight; `settings_ui.json` расширен
  `graphics`/`drone`; «Инверсия стика Y» убрана, Mode 2 реально работает, «Индикаторы стиков» в
  «Интерфейсе», дубли в «Доступности» убраны; камера только отображается, «Анимации UI» убраны;
  публичный `include/mt_api/*` не менялся.
- **T-099** — PR #113, squash `634ecbf`: калибровка HID — бары THR/YAW исправлены, захват краёв
  удержанием, 4 инверсии по осям, deadzone/trim по осям, крестики с учётом калибровки, таймаут
  шага убран, отдельный `settings_calibration.json` (сброс отдельно от `settings_ui.json`).
- **T-100** — PR #112, squash `642d6e5`: привязки — фронт «меньшее→большее» +15%, «Отмена» при
  занятом канале, AUX1–AUX12 в окне со скроллом с белой полоской реального значения, редактор
  МИН/МАКС со стрелками.
- **T-101** — PR #111, squash `69429c1`: HID hot-plug и выбор устройства — фоновый наблюдатель без
  частого `hid_enumerate` (кэш/поколение), выбор устройства/клавиатуры в настройках, sidecar
  `settings_hid.json`, fail-safe/возврат на клавиатуру.
- **T-102** — PR #115, squash `8e52978`: Betaflight Configurator hot-connect — TCP/MSP-мост
  `127.0.0.1:5761` к живому `fc_ctx`, кнопка «Подключить/Отключить» и уведомления на экране
  «Дрон/VTX», обработка занятого порта/ошибок/reboot; в cleanroom кнопка недоступна.
- **CI-фикс T-102:** первый прогон после слияния (`50624161527`) упал только в Linux
  `betaflight-desktop` на `app_bf_bridge_test` (2 проверки частичного MSP-кадра). Причина —
  задержка доставки хвоста частичного TCP-кадра на Linux (Nagle/delayed ACK) при коротком
  CPU-цикле теста; фикс `2a76e89` выставляет `TCP_NODELAY` на принятом сокете моста и в тестовом
  клиенте. После фикса `ci` и `betaflight-desktop` зелёные.

## Итоги волны T-114 + T-125 (2026-12-20)

Обе задачи реализованы субагентами в изолированных worktree, приняты после ревью и локальных
гейтов и слиты в `main` (squash-merge); после слияния волны — один прогон CI на `main` (§15.4):
`ci` https://github.com/kotik-1337/FuckPV/actions/runs/50638470344, `betaflight-desktop`
https://github.com/kotik-1337/FuckPV/actions/runs/50638470435 (PASS):

- **T-125** — PR #116, squash `f8aefea`: 3 коллинеарные сферы тела заменены на 4 сферы
  `body_radius_m` в точках лучей `arm_pos_m` (+ 4 винтовые сферы) с общим набором примитивов для
  контактов и CCD; статическая плоскость `ground_y_m` дедуплицируется с OBB/мешем по нормали и
  глубине; `collision_mask`/`ground_y_m`/пустой мир сохранены. Новый `ground_support_test` (187
  проверок: покой 3"/5"/7" × yaw 0/30/60/90, наклон 12°, край платформы, посадка, разброс тяг
  ≤4e-6); ctest cleanroom 57/57, betaflight-цели 9/9; `crash.mtreplay`/`crash.hashes`
  перегенерированы (первый контакт тик 4322, финал `0x5e795a66d27d90e8`), остальные `det_*` без
  изменений; `cb_step` контактный 9,49–9,63 мкс/тик, `cp_step` 10,68–11,14 мкс/тик (бюджет ≤25).
- **T-114** — PR #117, squash `7b971f0` (+ фикс MSVC C4310 `98bbeff`): `settings_graphics.json`
  (схема v1, `preset/base_preset` + полный снимок настроек; валидация/клампы, атомарная запись,
  битый файл → дефолты в памяти без перезаписи, миграция из `settings_ui.json`); 7 пресетов
  (Performance — дефолт 25 %, …, True — 125 % SSAA) + Custom (сравнение по значениям, сброс),
  окно/разрешение/VSync отвязаны от пресетов; экран «Графика/Видео» (24 строки), предупреждения
  High/Ultra/True, GPU-подсказка; применение к рендеру/окну/OSD/HUD/камере/VSync; `include/mt_api/*`
  не менялся. Проверки: ctest 60/60 (cleanroom headless), `app_graphics_unit` 181,
  `ui_layer_unit` 938, `render_retro_core_unit` 1884, `mt_app_smoke` 111, `mt_app_e2e` 399;
  MSVC-сборка/тесты PASS после `98bbeff`; GL smoke локально SKIP (headless), CI пройден.
- **Приёмка:** PR #116 CI — все job'ы PASS; PR #117 первый прогон выявил MSVC C4310 (фикс
  `98bbeff`), после фикса — PASS; один CI-прогон на `main` после волны — PASS (см. ссылки выше).
  `include/mt_api/*`, `research/`, `docs/STATUS.md`/`docs/ORCHESTRATOR_LOG.md` субагентами не
  менялись; запрещённые файлы не обнаружены.

## План исправлений паритета управления полётом (T-113 → T-125…T-136; решения PO 2026-12-20)

Основание: RESEARCH-08 (`docs/current_research/08_flight_control_parity/report.md` §10, §12 и решения
PO 2026-12-20). Открытых вопросов к PO по «кривому» полёту не осталось; выбор PO:
общий профиль + логика BF 4.5.1, дефолты рейтов/PID BF, одинаковый реалистичный шум и калибровка
для обоих в игре (чистый сенсор в тестах), починить запуск RC smoothing, исправить причины
крена/ухода + калибровка/подсказки (Acro остаётся), допуски Level A, согласовать общий предел yaw.

- **Очередь 1 — P0, общие дефекты и безопасность полёта (сначала):** T-125 (контакты/опора на
  земле), T-126 (семантика IMU и калибровка), T-127 (RC smoothing BF на 1-й секунде),
  T-128 (центр/газ/deadband/trim, совместно с T-099).
- **Очередь 2 — P1, контракт и полный паритет:** T-129 (ADR-040 parity profile v1 — первый после
  P0), T-130 (cleanroom приводит семантику к BF 4.5.1), T-131 (BF host-HAL применяет профиль и
  согласует вывод моторов), T-132 (насыщение yaw и общий предел), T-133 (e2e-паритет Level A),
  T-134 (интеграция профиля паритета в приложение и сценарии), T-144 (HID-калибровка по устройствам и запрет неоткалиброванного пульта; выделено из T-134), T-145 (HID hot plug, следующая после T-144), T-146 (баг медленного yaw перед T-134). HR-003 (калибровка/привязки) — перед AUDIT-010.
- **Очередь 3 — P2, фиксация и документация:** T-135 (golden/fixtures, handoff, ADR-039, полный
  CI). Опционально, по отдельному решению PO (не блокирует AUDIT-010), но с паритетом с BF:
  T-136 (Angle/Horizon с таким же паритетом, как Acro; air mode с паритетом BF и отключением).

## Промежуточный мини-ревью PO (2026-12-20; не HR)

Зафиксировано в журнале `L-145`; не является Human-Review Session, отчёт в `docs/reviews/` не создаётся.

- **Полёт и паритет FC:** cleanroom всё ещё летит криво — дрон отклоняется по крену сразу после арма
  (в Betaflight тоже видно; гипотеза PO — неровная поверхность спавна); в обеих версиях дрон
  непредсказуемо уходит назад. T-092 улучшил, но не устранил проблему. Требуется **100% паритет**
  управления cleanroom и Betaflight при одинаковых PID, рейтах и входах (одинаковые повороты дрона)
  и e2e-тесты поворотов. Задача — **T-113** (planned, не запускалась).
- **Производительность 9600GT:** на реальной карте сейчас ~15 FPS в bf и ~19–20 FPS в cleanroom
  (цель 60+). Требуется очень глубокий тест-ресёрч на реальном геймплее и стресс-сценах, не только
  синтетика; **PO дал carte blanche** на сборки/логи и изменение исходного кода ТОЛЬКО ДЛЯ ТЕСТОВ,
  без коммитов/пушей кода; предпочтительны точечные изменения, коренным образом влияющие на
  производительность; запрещены изменения, влияющие на функционал программы, кроме производительности;
  в ресёрч включить план решения проблемы. Задача — **T-089** (planned, расширена, не запускалась).

## HR-002 — Human-Review Session (2026-12-19)

Отчёт: `docs/reviews/HR-002-ui.md` (принят 2026-12-19). PO проверил cleanroom-сборку
`output/hr-002/mt_app.exe` (45 снимков), Betaflight-сборку `output/hr-002-betaflight/mt_app.exe`
(2 контрольных снимка) и реальный пульт Radiomaster Pocket.

- **Подтверждено:** модалки — 8a закрыто, кнопок хватает (PO: «отметить как хорошо и работает»);
  реальный Radiomaster Pocket проверен вживую (AUDIT-009 A-008 PENDING снят по факту проверки,
  но выявлены дефекты калибровки/привязок 8i/8j).
- **Блокеры HR-002-1…8m:** управление полётом (1, 1a–1c: дефолтные PID/проверка осей/раскачка),
  рендер и выполнение (2a–2g: OSD bf обрезан, фриз ~0.5 с каждые 2–3 с, шум/сигнал, motion blur,
  возможные коллизии, зеркальные BANDO/RING, кнопка R), интерфейс/GFX (8b–8h, 8k–8m),
  калибровка (8i1–8i5) и привязки (8j1–8j4); пожелания PP1–PP6 (hot-plug HID, e2e наклонов/рейтов,
  Betaflight Configurator, время сборки и др.).
- **Решения PO (Q1–Q15):** 1a — дефолтные PID Betaflight + отдельная проверка/ресерч всех 4 осей
  с yaw-патчем и без; 2b — фриз воспроизводится везде; 2c — временно вариант C: постоянный SNR с
  ручным изменением в полёте; 8i2 — 4 отдельные галочки инверсии, фиксация края по удержанию
  (предв.); 8j1 — рост в большую сторону ~15% (предв.); 8m/A-002 — реализовать разрешение, vsync,
  оконный/полноэкранный режим, качество, HUD и OSD, камеру не подключать; PP2 — двойной клик
  запускает полёт, одиночный выбирает; PP5 — кнопка подключить/отключить Betaflight Configurator
  с уведомлением на «Дрон/VTX»; 8i4 — deadzone/trim отдельно по каждой оси; «Режим стиков» реально
  работает (по умолчанию Mode 2), «Инверсию стика Y» убрать; VTX мощность — редактировать,
  антенна/частота/масса — read-only, PID/рейты и гараж — post-MVP, в bf PID читать из настроек
  Betaflight; «Доступность» — убрать дубли HUD/Подсказок, индикаторы стиков перенести в «Интерфейс»;
  сброс только `settings_ui.json`, калибровка — отдельный `settings_calibration.json`;
  «Показывать FPS» работает, «Анимации UI» пока не реализовывать.
- **Хранение Betaflight-настроек:** пресет PID/режимы не задаёт; конфиг встроенный (дефолты BF 4.5.1
  + правки host-HAL, включая yaw PID P=I=20, патч 0019), RAM-EEPROM сбрасывается при перезапуске FC.
- **Статус:** отчёт принят и закоммичен; пакет HR-002 запланирован в T-092…T-103 (все planned, не
  запускались); AUDIT-009 остаётся FAIL до исправлений и повторной проверки, AUDIT-010 — после
  исправлений HR-002 (T-092…T-103) и T-089.

## Независимый аудит Stage 3 (2026-12-17) — AUDIT-007a и AUDIT-007b

**Вердикты:** оба независимых аудитора (T3, read-only, разные сессии без общего контекста) вернули
**FAIL** — блокирует `A-001` (MAJOR): exit-критерий Stage 3 «llvmpipe smoke»
(`docs/ORCHESTRATOR.md:95`) не выполнен, формального waiver нет. Отчёты:
`docs/audit/AUDIT-007a-stage3-final.md`, `docs/audit/AUDIT-007b-stage3-final.md` (коммит `ba6669a`).
Остальные заявления воспроизведены: сборка, `ctest` 34/34 (+ slow 2/2), `check_deps/flags/symbols`
PASS (14/25/7 библиотек, 47 876 инструкций), `render_golden_test` 569/0 (SSIM/outlier совпали),
уровни/хеши/validate/bench совпали.

**Классификация находок:**
- **[1] Оба нашли и согласны → первая очередь (без подтверждения PO):** llvmpipe smoke (A-001
  обоих, MAJOR — блокер Stage 3 → T-047); «60 FPS на целевом GPU» подтверждено только на RX 550
  + NO_POST (007a A-003 / 007b A-002); устаревшая шапка/дата/диапазон журнала STATUS (007a A-006 /
  007b A-004); неточные/устаревшие числовые факты в доках (007a A-011 / 007b A-003);
  `assets/props` не наполнен (007a A-007 / 007b A-006, INFO — отложено); известные ограничения
  PVS/state_changes/detail/horizon (007a A-008/A-009 / 007b A-007, INFO — бэклог) → T-048.
- **[2] Нашёл только один → вторая очередь (ожидает подтверждения PO):** 007a A-002 (бюджет
  default `ctest` превышен), 007a A-004 (сцена C / стресс-сцена), 007a A-005 (опечатка merge-хеша
  в L-068), 007a A-010 (разброс FPS), 007b A-005 (`output/` и `example-level-*.png` вне
  `.gitignore`), 007b A-008 (CI не перепроверен локально), часть 007a A-006 (устаревший
  «Следующий приоритет») → T-049…T-051.
- **[3] Противоречие → третья очередь (ожидает подтверждения PO):** warnings `validate` `bando`.
  007a A-006: 9 warnings — это режим без сгенерированных ассетов, с реальными ассетами тест
  допускает только V-37/V-32 (`tests/tooling/test_level_bando.py:476`); 007b (в проверенных
  утверждениях): «с реальными ассетами … 9 warning-пропусков (bando)». Проверка: тест с
  `--asset-dir` требует `warn_codes ⊆ {V-37, V-32}` — прав 007a; 9 warnings получены при
  `validate` без сгенерированных `.mtmesh`/`.mttex` (V-37, V-23, V-24, V-26, V-27, V-28, V-29,
  V-41, V-32). Причина расхождения — разные режимы `validate` (JSON-only/без ассетов vs с
  ассетами); 007b смешал режимы → T-052.

**План:** T-047 (P0, первая очередь), T-048 (первая очередь), T-049…T-051 (вторая очередь —
подтверждение PO), T-052 (третья очередь — подтверждение PO). После закрытия A-001 — повторный
аудит новым номером отчёта.

**Решение PO (2026-12-17):** очередь 2 (T-049…T-051) подтверждена; очередь 3 (T-052) остаётся
на подтверждении PO; T-047 и T-048 запущены (первая очередь, без PO).

**Решение PO (2026-12-17, повторно):** T-052 подтверждена и выполнена (формулировки режимов
`validate` уточнены); оговорка по «60 FPS на целевом GPU» (замер на RX 550 + NO_POST, экстраполяция
на целевой класс/полный кадр — Stage 4) принята PO; поручено довести Stage 3 до закрытия
(повторный независимый аудит → запись о закрытии гейта).

**CI-доказательства для закрытия гейта (T-051):** PR #50 `ci` run
[49971062046](https://github.com/kotik-1337/FuckPV/actions/runs/49971062046) / `betaflight-desktop`
run [49971062031](https://github.com/kotik-1337/FuckPV/actions/runs/49971062031) — 6/6 PASS;
PR #51 `ci` run [49979448132](https://github.com/kotik-1337/FuckPV/actions/runs/49979448132) /
`betaflight-desktop` run [49979448112](https://github.com/kotik-1337/FuckPV/actions/runs/49979448112)
— 6/6 PASS; PR #52 `ci` run
[49991957140](https://github.com/kotik-1337/FuckPV/actions/runs/49991957140) /
`betaflight-desktop` run [49991957063](https://github.com/kotik-1337/FuckPV/actions/runs/49991957063)
— 7/7 PASS (включая `llvmpipe-smoke`, Mesa llvmpipe: `mt_gl_smoke_test` 98/0,
`render_golden_test` 569/0).

**Закрытие A-001 (промежуточно):** T-047 (PR #52, `93251cd`) — llvmpipe smoke выполнен и
зафиксирован (`docs/perf/render_retro.md` §18, CI job `llvmpipe-smoke`); статус `fixed` —
требуется повторный аудит новым номером отчёта (`fixed-verified` ставится только после проверки
исправления, `docs/AUDITOR.md` §5).

**Закрытие очереди 2 (2026-12-17):** T-049 (PR #53, `759c10a`) — default `ctest` снова в бюджете
(68,1 с локально; `mtbake` race_ring 39,0→4,06 с, bando 17,3→3,60 с; fast-кэш `gen-texture`;
slow cache-free; AUDIT-007a A-002 закрыт); T-050 (PR #54, `1a996d0`) — стресс-сцена `stress_scene`
210 DC / 131 270 tris / 3 027,87 FPS (1280×720, RX 550, NO_POST) — AUDIT-007a A-004 закрыт;
T-051 (`88c613b`) — L-068 исправлен записью L-072, устаревший блок приоритетов и `.gitignore`,
FPS-оговорка, ссылки на CI-раны (AUDIT-007a A-005/A-010, AUDIT-007b A-005/A-008, часть A-006).
Очередь 3 (T-052) подтверждена PO и выполнена (`66c6bcf`, L-076); повторный аудит `AUDIT-008` —
PASS WITH FINDINGS (BLOCKER/MAJOR нет); Stage 3 закрыт (см. раздел «Гейты Stage 3»).

**T-048 (выполнено, согласованные находки):** шапка STATUS актуализирована (дата 2026-12-17,
диапазон журнала `L-016..L-069`); уточнены числовые факты: `tools/mtgen/` — 12 модулей, 5057
строк на T-044 (5363 на 2026-12-17), `tools/mtbs_build.py` — 1228 строк; актуальные счётчики
проверок (на 2026-12-17): `mtool_mtlvl` 1345, `render_retro_shader_unit` 1636,
`render_retro_core_unit` 1136, `render_retro_ref_unit` 76, `shader_gen_test` 767 (в исторических
разделах и handoff — снимки на момент задач); 60 FPS оговорено как замер на RX 550 + NO_POST
(целевой класс/полный кадр не измерялся); зафиксировано, что `assets/props/` не наполнен
(формат + `prefab://`-резолвер + тесты, MVP-уровни используют inline `props[]`), а исправление
привязки `SURF→GRID`/консервативный PVS и `state_changes` — в бэклог Stage 4.

## Stage 3, срез 3 (выполнен: PR #23) — T-021 «mtool preview»

**Статус:** выполнено и слито (PR #23, `ac13419`); `tools/mtool.py preview` даёт PNG `map`/`top` из
`.json`/`.mtlvl`, ctest `mtool_preview_test` 129/129, D-20. Остаток: `--renderer ref`/`rr_ref`.

**Источник:** `research/09_ai_tooling/tool_specs.md` §3.7, `ai_agent_workflow.md`,
`research/05_graphics_levels/example_level.json`; обсуждение визуализации уровней без Windows-сборки.

**Цель (одна):** детерминированное PNG-превью уровня без GPU/окна/нативной Windows-сборки — карта
уровня для визуальной проверки компоновки в Stage 3.

**Объём:**
1. `tools/mtool.py` (stdlib Python 3.11+): подкоманда `preview SUBJECT --out PNG` с
   `--renderer auto|map|ref` (`auto` → `map`, пока нет `mt_ref_render`/`rr_ref`; `ref` — честная
   ошибка `MT-E-TOOL-MISSING`/exit 3), `--mode map|top`, `--overlay`
   `gates,corridors,colliders,spawn,nav,labels,grid`, `--width/--height` (по умолчанию 640×360,
   320…2560), `--report PATH` (`mt_output.json`), `--mtlvl PATH`. Вход — `level.json` или
   `.mtlvl` (секции COLL/GATE/CKPT/SPWN/NAV/GRID/PROP; для отсутствующих ассетов — честная
   схема без текстур).
2. Рендер `map`: границы мира, сетка, коллайдеры (AABB/проекция), ворота с номером чекпоинта и
   стрелкой `pass_direction`, коридоры `radius/approach/exit`, спавн, nav-граф, подписи
   встроенным 5×7 ASCII-шрифтом; `top` — орто-карта высот по коллайдерам. PNG пишется
   собственным stdlib-энкодером без `tIME`/текстовых чанков; два прогона байт-в-байт.
3. Тесты `tests/tooling/test_mtool_preview.py` (ctest `mtool_preview_test`): PNG-сигнатура/размеры/
   отсутствие `tIME`, детерминизм, `map`/`top`, overlay-флаги, `level.json` и `.mtlvl`-фикстура,
   `--report`, коды возврата 0/1/3/4; golden-хеш превью `example_level` (PNG в build, не в repo).
4. Документация: раздел в `docs/handoff/render_retro.md` и `docs/perf/render_retro.md`.
5. Ограничения: без numpy/внешних зависимостей (ADR не требуется); не трогать
   `include/mt_api/`, `research/`, `src/`; `rr_ref`/3D-рендер — следующие срезы. Не ломать
   cleanroom/stub ctest и `check_*`.

**Приёмка:** `shader_gen_test` + новый `mtool_preview_test` в cleanroom ctest (21/21, stub 20/20);
`check_deps`/`check_flags`/`check_symbols` PASS; `python tools/mtool.py preview
tests/fixtures/mtlvl/example_level.json --out <build>/map.png --renderer map` → exit 0, PNG
открывается и детерминирован; ветка `task/T-021-mtool-preview`, PR `[T-021] ...`.

## Stage 3, срез 4 (выполнен: PR #24) — T-022 «расширение валидатора уровня»

**Статус:** выполнено и слито (PR #24, `8b1133d`); добавлены G6/G8/G9/V-11/V-12/V-20/V-21/V-37/V-39,
`mtool_mtlvl` 90/90; на `example_level.json` V-20 даёт warning (CP2→CP3 × `col_warehouse_02`),
фикстура/golden не менялись (D-21).

**Источник:** `research/05_graphics_levels/report.md` §6.5 (G1–G9, V-01…V-41), `docs/handoff/render_retro.md`
(«Что отложено: проверки V-05…V-21/G6/G8/G9…»).

**Цель (одна):** добавить в `tools/mtlvl_schema.py` / `mtlvl_build.py validate` проверки, которые
выполнимы на текущих данных JSON без реальных `.mtmesh`-ассетов: **G6** (коридор ворот не
пересекает коллайдеры), **G8** (угловая ширина ворот ≥ 24 px при 1280/HFOV 120° на дистанции
решения), **G9** (4 внутренних угла ворот в safe area 90 % на 3 точках подхода при cam tilt 25°),
**V-11** (сфера спавна 0.16 м vs коллайдеры), **V-12** (спавн видит первый чекпоинт — raycast/
frustum по доступным коллайдерам), **V-20** (отрезок CP→CP на высоте ±2 м не пересекает
коллайдеры), **V-21** (угол подъёма/спуска ≤ 35°), **V-39** (nav-рёбра не в стенах), **V-37**
(дубликаты AABB/геометрии, если данные доступны; иначе явный skip). Проверки с
отсутствующими ассетами (V-23…V-29, V-41 и т.п.) не выдумывать — явно документировать как
отложенные.

**Ограничения:** не менять `tests/fixtures/mtlvl/example_level.{json,mtlvl}` и golden-хеши без
согласования; если новая проверка находит реальное нарушение в фикстуре — вернуть факт в отчёте;
новые проверки покрыть позитивными/негативными тестами в `tests/tooling/test_mtlvl_build.py`
(без новых C/CMake-целей); не трогать `include/mt_api/`, `research/`, `src/`, docs/handoff/perf
(заметку вернуть оркестратору); stdlib Python.

**Приёмка:** `python tools/mtlvl_build.py validate tests/fixtures/mtlvl/example_level.json` — exit 0
(или зафиксированное согласованное нарушение); `mtool_mtlvl` ctest PASS; cleanroom 20/20, stub
19/19, `check_*` PASS; ветка `task/T-022-level-validator`, PR `[T-022] ...`.

## Stage 3, срез 5 (выполнен: PR #25) — T-023 «рантайм шейдеров render_retro»

**Статус:** выполнено и слито (PR #25, `56a7344`): генератор 1.1 с C-каталогом,
`src/render/rr_shader.c/.h` + `rr_gl.h` (таблица 15 GL-указателей), mock-GL тест 1624 проверки;
cleanroom 22/22, stub 21/21, WASM 22/22; D-22.

**Источник:** `docs/handoff/render_retro.md` (T-020: контракт блоба `//#stage fragment`),
`shaders/README.md`, `research/05_graphics_levels/report.md` §4/5, `research/01_engine_stack/report.md`
§5.1; следующий шаг после шейдерного конвейера T-020.

**Цель (одна):** реализовать рантайм-загрузчик/компилятор/кэш шейдеров `render_retro` по
сгенерированному каталогу T-020 без зависимости от реального GL/окна/glad в тестах.

**Объём:**
1. `tools/shader_gen.py`: детерминированно дополнительно генерировать C-каталог (например
   `shader_catalog.h`): метаданные 12 программ/25 вариантов/диалектов (имя, defines, hash,
   длина/данные blob, материал/вариант), плюс сами сгенерированные заголовки в `build/gen/shaders`;
   не ломать существующие 50 заголовков/манифест/`shader_gen_test`.
2. `src/render/rr_shader.c/.h` (+ приватный `rr_gl.h` с типами/константами/таблицей функций):
   выбор программы по `rr_material_class`/флагам материала, разбиение blob по маркеру
   `//#stage fragment` (префикс `#version/#define/precision` применяется к обеим стадиям),
   компиляция/линковка/линковка атрибутов (`glBindAttribLocation` 0..4) через переданную
   таблицу GL-функций, кэш программ по (program, variant, dialect), униформы/самплеры,
   обработка ошибок компиляции/линковки, `rr_shader_shutdown`/освобождение, без GL-вызовов
   вне таблицы; `rr_init`/`rr_render_frame` пока не трогать (GL-ядро — следующий срез).
3. Тесты `tests/unit/test_rr_shader.c` с mock-GL: проверить разбиение всех 25×2 шейдеров,
   префикс fragment, выбор программы/варианта для классов/флагов, вызовы
   create/source/compile/link/bindAttribLocation/useProgram, кэш/повторное использование,
   ошибки компиляции/линковки, отсутствие утечек/детерминизм; зарегистрировать в CTest
   (cleanroom и stub; WASM-сборка тоже должна собираться, mock-GL не требует GL).
4. Документация: `docs/handoff/render_retro.md`, `docs/perf/render_retro.md` (раздел T-023).
5. Ограничения: `include/mt_api/*`, `research/`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`,
   `docs/adr/`, чужие зоны не трогать; новых зависимостей/GL-библиотек нет; C17, `-Wall -Wextra
   -Werror`, strict-FP-модуль, без malloc в горячем пути/кадра.

**Приёмка:** ctest cleanroom/ stub с новым тестом; `check_deps`/`check_flags`/`check_symbols`
PASS; генератор детерминирован; тест mock-GL проверяет все 50 шейдеров; ветка
`task/T-023-shader-runtime`, PR `[T-023] ...`.

## Stage 3, срез 6 (выполнен: PR #27) — T-024 «GL-ядро render_retro, слой 1»

**Статус:** выполнено и слито (PR #27, `5bbbda0`): `rr_gl_api` расширен до 47 указателей,
`rr_core.c/.h` (жизненный цикл, caps, RT/FBO, качество, stats, интеграция `rr_shader_init`),
mock-GL тест 402 проверки; cleanroom 23/23, stub 22/22, WASM 23/23; D-23.

**Цель (одна):** запустить GL-ядро `render_retro` без реальной GL-библиотеки в тестах: жизненный
цикл (`rr_init`/`rr_shutdown`/`rr_resize`), `rr_get_caps`, render target/FBO, профили качества,
расширение приватной таблицы `rr_gl_api` и подключение `rr_shader_init`.

**Объём:** расширить `src/render/rr_gl.h` (типы/константы и указатели на минимум GL 2.1 для
state/buffers/textures/FBO/viewport/clear/draw — по необходимости), реализовать ядро в новых
приватных файлах (например `rr_core.c/.h`) с `rr_init`: валидация `rr_config`/диалекта/качества,
выбор GL-таблицы (внутренний хук для таблицы; реальный загрузчик/окно — следующий слой,
`rr_config.gl` пока не даёт proc-resolver), создание RT/FBO/текстур, caps по GL-строкам/лимитам,
`rr_resize`/`rr_set_quality` с пересозданием RT, `rr_shutdown` с освобождением, `rr_shader_init`
с выбранным диалектом; убрать/заменить соответствующие GL-заглушки в `rr_cpu_api.c` только для
реализованных функций; `rr_upload_texture`/`rr_upload_mesh`/`rr_upload_level`/`rr_render_frame`/
`rr_osd_*`/`rr_capture` пока могут оставаться заглушками (следующие срезы) — но не ломать их
публичные сигнатуры и существующие CPU-тесты. `rr_get_caps` заполняет `rr_caps` из таблицы/мокa
и не требует реального контекста. Тесты `tests/unit/test_rr_core.c` с расширенным mock-GL:
успешный init/shutdown, caps/лимиты, resize/quality/power-of-two/невалидные аргументы,
повторный init/утечки вызовов, ошибки создания шейдеров/ресурсов, детерминированная
последовательность GL-вызовов; зарегистрировать ctest, проверить cleanroom/stub/WASM,
`check_deps/flags/symbols`. Обновить handoff/perf. Без `include/mt_api/*`, research, новых
зависимостей, без изменения файлов `rr_level*`/`tools/mtlvl*` (их ведёт T-025).

## Stage 3, срез 7 (выполнен: PR #26) — T-025 «ассетные секции .mtlvl MESD/TEXI/TEXD/LMPI/LMPD»

**Статус:** выполнено и слито (PR #26, `8ff75e8`): `tools/mtlvl_build.py` 1.1 (`--asset-dir`,
`--synthetic-lightmaps`, секции MESD/TEXI/TEXD/LMPI/LMPD, бюджеты), приватные view-функции и
проверки в CPU-загрузчике; фикстура/golden без изменений; `mtool_mtlvl` 227 проверок; D-24.

**Цель (одна):** научить компилятор `.mtlvl` и CPU-загрузчик реальным ассетным секциям
`MESD`/`TEXI`/`TEXD`/`LMPI`/`LMPD` (меши/текстуры/лайтмапы) без изменения существующей фикстуры
и её golden-хешей.

**Объём:** изучить `research/05_graphics_levels/binary_format_mtlvl.md` §4.5–4.8,
`research/09_ai_tooling/procedural_meshes.md` §13 (`.mtmesh` v1), `procedural_textures.md`
(`.mttex`), `tools/mtlvl_build.py`, `src/render/rr_level*.c/.h`; добавить детерминированную
сборку секций из доступных ресурсов (например, `--asset-dir`/разрешение URI `mesh://`/`tex://`
в файлы; для лайтмапов — формат/источник по research или явный детерминированный synthetic
fixture в тестах), проверку бюджетов/границ и корректные счётчики/`tri_count`/`vertex_count`/
`texture_bytes`/`geometry_bytes`/`lightmap_bytes` в `INFO`/`rr_level_info`; расширить
CPU-загрузчик `rr_level_sections.c`/`rr_level.c` разбором/валидацией этих секций (уже есть
каркас валидации — дополнить доступом/структурами по необходимости, только приватные
заголовки); добавить позитивные/негативные тесты в `tests/tooling/test_mtlvl_build.py` и
`tests/unit/test_render_retro_level.c` (временные synthetic `.mtmesh`/`.mttex`, два прогона
побайтово, повреждённые границы/выравнивания/отсутствующие ресурсы → ошибка); `example_level.json`
без ассетов должен компилироваться байт-в-байт как раньше (golden `content_hash` не меняется).
BSPL/LEAF/PVSD, `geometry_mode=bsp`, рекурсивные OCTR и `rr_ref` — следующие срезы. Не менять
`include/mt_api/*`, research, CMake, docs/handoff/perf, чужие зоны (заметку вернуть в отчёте).

## Stage 3, срез 8 (выполнен: PR #29) — T-026 «rr_ref CPU-растеризатор, mt_ref_render и preview ref»

**Статус:** выполнено и слито (PR #29, `e14af18`): `src/render/ref/rr_ref.c`, `mt_ref_render`,
`mtool preview --renderer ref`, synthetic asset-фикстура; `render_retro_ref_unit` 73 проверки,
`mt_ref_render_test` PASS, `mtool_preview_test` 166; cleanroom 25/25, stub 24/24, WASM 24/24;
D-25. Ограничения — в handoff и D-25.

**Цель (одна):** реализовать эталонный CPU-рендер `rr_ref` без GL/SDL и подключить его к `mt_ref_render`/`mtool preview --renderer ref` для детерминированных кадров и визуализации без GPU/Windows-сборки.

**Объём:**
1. `src/render/ref/` (модуль `rr_ref` уже в `modules.json`, путь `src/render/ref`): статическая библиотека без GL/SDL/окон, публичные `rr_ref_create/destroy/render/hash` из `include/mt_api/render_retro.h`; использовать read-only данные `rr_level_gpu` (секции MESD/TEXI/TEXD/LMPI/LMPD/MESI/SURF/PROP/GATE/SPAWN, приватные view-функции T-025; `rr_level_internal.h` не менять — T-027 работает с `rr_level*`), детерминированный растеризатор: clear, z-buffer, world-треугольники с трансформами/UV (минимально: flat/vertex shading + базовая текстура/лайтмап по доступным данным; точный набор честно описать), проекция камеры `rr_camera`/`rr_frame_desc`, `rr_image` RGBA8/RGB8; `rr_ref_hash` — xxHash64 пиксельного блока; никаких GL-символов/зависимостей, без `malloc` в `rr_ref_render` (только create по контракту), strict-FP, детерминизм между прогонами.
2. `mt_ref_render` CLI (C, отдельная цель сборки): `--level <.mtlvl> --camera <spec/json> --width W --height H --out <PNG>`, детерминированный PNG без внешних библиотек (собственный энкодер, без `tIME`/текстовых чанков) или честная документированная альтернатива при ограничениях; коды 0/1/3/4; тест на synthetic `.mtlvl` с ассетами (генерировать в temp через `tools/mtlvl_build.py`, существующую фикстуру/golden не трогать).
3. `tools/mtool.py preview --renderer ref`: вызов `mt_ref_render` (путь через опцию/переменную/поиск рядом; в `mtool_preview_test` передать путь к цели или проверить честный exit 3 `MT-E-TOOL-MISSING` без неё), `--camera`/`--mtlvl`/`--out`/`--report`; `auto` при наличии `.mtlvl` + `mt_ref_render` идёт в `ref`, иначе `map` (как в research §3.7); обновить/расширить `tests/tooling/test_mtool_preview.py` и `CMakeLists.txt`.
4. Тесты: new C-тест `render_retro_ref_unit` (mock/без GL): create/destroy, кадр/размеры/форматы, стабильность `rr_ref_hash` двух прогонов, synthetic mesh/текстура, ошибки NULL/невалидный уровень/камера; тест `mt_ref_render` CLI (PNG сигнатура/детерминизм/коды); регистрация в CTest; cleanroom/stub/WASM сборка (rr_ref без GL), `check_deps/flags/symbols` — если для покрытия `rr_ref` гейтами нужна минимальная правка `scripts/check_flags.py`/`check_symbols.py` (добавить rr_ref) — вернуть вопрос или внести минимально с обоснованием; фикстуры/golden существующие не менять.
5. Обновить `docs/handoff/render_retro.md`, `docs/perf/render_retro.md`; `include/mt_api/*`, research, уровни, чужие зоны не трогать; новых зависимостей нет.

**Приёмка:** cleanroom ctest + новые тесты (ориентир 24–25/25), stub, WASM (если применимо), `check_*` PASS; `python tools/mtool.py preview <synthetic.mtlvl> --renderer ref --out x.png` даёт детерминированный PNG через `mt_ref_render`; ветка `task/T-026-rr-ref`, PR `[T-026] ...`.

## Stage 3, срез 9 (выполнен: PR #28) — T-027 «BSPL/LEAF/PVSD и geometry_mode=bsp»

**Статус:** выполнено и слито (PR #28, `ff6b8d8`): `BSPL`/`LEAF`/`PVSD` и `geometry_mode=bsp`
в компиляторе и CPU-загрузчике; `mtool_mtlvl` 1063 проверки, `mtlvl_unit` 959; фикстура grid
байт-в-байт не изменилась (11128 Б); D-26.

**Цель (одна):** поддержать в компиляторе `.mtlvl` и CPU-загрузчике `geometry_mode=bsp` с секциями `BSPL`/`LEAF`/`PVSD` (канон `research/05_graphics_levels/binary_format_mtlvl.md` §4.9–4.11/§5), не меняя существующую grid-фикстуру и её golden.

**Объём:** в `tools/mtlvl_build.py` реализовать детерминированное построение BSP/листьев/PVS для `geometry_mode="bsp"` из доступных данных уровня/коллайдеров/геометрии (алгоритм и раскладка секций — по канону и отчёту 05; допустимые упрощения честно задокументировать), запись `BSPL` (32 Б), `LEAF` (48 Б), `PVSD` RLE-битсетов, флаги/счётчики/границы/выравнивание; в `src/render/rr_level_sections.c`/`rr_level_internal.h`/`rr_level.c` дополнить загрузку/валидацию/доступ (границы индексов, RLE run_len≠0 и сумма == ceil(leaf_count/8), ссылки LEAF→BSP/GRID/SURF); `tools/mtlvl_schema.py` — проверки, если нужны; тесты в `tests/tooling/test_mtlvl_build.py` и `tests/unit/test_render_retro_level.c` на synthetic bsp-уровне (два прогона побайтово, негативные повреждения RLE/ссылок, C-загрузчик принимает, grid-фикстура без изменений); CMake/docs/handoff/perf не менять (заметку вернуть в отчёте); рекурсивные `OCTR`/реальный `mtbake` — следующие срезы; уровни `race_ring`/`bando` не создавать.
**Приёмка:** `mtool_mtlvl`/`mtlvl_unit` PASS (расширенные), cleanroom 23/23? (в ветке без T-026 — 23/23, stub 22/22; после объединения учитывать оба набора), `check_deps/flags/symbols` PASS; ветка `task/T-027-bsp-pvs`, PR `[T-027] ...`.

## Stage 3, срез 10 (выполнен: PR #32) — T-028 «GL-ядро слой 2a: upload ресурсов и уровня»

**Статус:** выполнено и слито (PR #32, `6a10e19`): загрузка текстур/мешей/уровня через
`rr_gl_api` с mock-GL; `render_retro_core_unit` 842 проверки; cleanroom/stub PASS; D-27.

**Цель (одна):** реализовать реальный путь загрузки GPU-ресурсов `render_retro` через таблицу `rr_gl_api` с проверкой на mock-GL, без реального GL/окна и без публичного API.

**Объём:** `rr_upload_texture`/`rr_release_texture`, `rr_upload_mesh`/`rr_release_mesh`,
`rr_upload_level`/`rr_level_unload`/`rr_level_id`; владение слотами и поколениями `mt_id_t`;
загрузка `MESD/TEXI/TEXD/LMPI/LMPD` (с учётом `BSPL/LEAF/PVSD/GRID/PROP/SURF`), буферы/текстуры
через `rr_gl_api`; проверки NULL/size/format/GL-state, атомарность при ошибке, освобождение
ресурсов при `rr_shutdown`/`rr_level_unload`/`rr_shutdown`; счётчики загрузок/освобождений;
append-only расширение `rr_gl_api` минимально нужными GL-вызовами (attrib pointers/draw/uniform
setters для будущего кадра — первые 47 полей не двигать). `rr_render_frame`/`rr_capture`/реальный
GL-загрузчик — следующие срезы; `src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`,
`tests/unit/test_rr_core.c`; CMake/docs не менять (заметку вернуть в отчёте).

**Приёмка:** расширенный `render_retro_core_unit` (mock-GL, happy-path и негативные кейсы,
идемпотентность, release/shutdown, счётчики GL-вызовов), cleanroom/stub/WASM сборка и ctest
PASS, `check_deps/flags/symbols` PASS; ветка `task/T-028-gl-upload`, PR `[T-028] ...`.

## Stage 3, срез 11 (выполнен: PR #31) — T-029 «mtbake срез 1: детерминированный CPU-бейкер лайтмапов»

**Статус:** выполнено и слито (PR #31, `3df2125`): `mtbake` C11 (прямой свет/небо/AO,
dilate 2, skyline, RGB565/overbright, `lm_index`/`bake_report`, CLI), `mtbake_core_test` 131
проверка; `bounce>0`/hero/потоки отложены — D-28.

**Цель (одна):** реализовать реальный детерминированный бейк лайтмапов в C11 `tools/mtbake/` по
`research/09_ai_tooling/lightmap_baker.md` (вход `.mtbs` v1, выход `lightmaps/lm_index.json` +
`lightmaps/page_NNN.bin` + `bake_report.json`) и подключить CLI/CTest.

**Объём:** парсер `.mtbs`/JSON настроек, детерминированный BVH, растеризация чартов в люксели,
прямой солнечный свет + небо/ambient + AO по лучам, dilate 2 текселя, skyline-упаковка страниц
512² с лимитом `max_pages`, RGB565 LE с `overbright_scale`/`overbright_scale_q8=512`, отчёты
`mt_bake_report-1.0`/`mt_lm_index-1.0`, CLI `mtbake --scene --out [--quality --bounce --jobs --report --no-hero --bench]`;
коды 0/1/2/3/4; детерминизм между прогонами и при `--jobs`; без новых зависимостей (stdlib C11,
только разрешённый `sqrtf`/собственный detmath). `bounce>0` (радиосити/hero) допускается отложить
с явным отклонением и ошибкой/честным ограничением, но прямой свет/небо/AO/dilate/упаковка/RGB565
обязательны. Тесты `tests/tooling/test_mtbake.py` на synthetic `.mtbs` (два прогона побайтово,
проверка RLE/страниц/хешей/бюджета/кодов; C-сборка через CMake, не для Emscripten).
CMake/docs — только в рамках этой задачи (заметку вернуть в отчёте); ветка `task/T-029-mtbake-core`.

**Приёмка:** cleanroom/stub ctest PASS (новый тест), `check_deps/flags/symbols` PASS; ветка
`task/T-029-mtbake-core`, PR `[T-029] ...`.

## Stage 3, срез 12 (выполнен: PR #30) — T-030 «рекурсивный OCTR, SURF→GRID и LOD»

**Статус:** выполнено и слито (PR #30, `4ee9e95`, фикстура `19eac5d`): рекурсивный `OCTR`,
`SURF→GRID` + heightfield-LOS `PVSD`, каноническая LOD-таблица `.mtmesh`; `example_level.mtlvl`
15816 Б (`content_hash=0x7a2a3b5f73850db7`), synthetic `rr_ref` `fd5b72be…`; `mtool_mtlvl` 1254
проверки, `mtlvl_unit` 1150; D-29.

**Цель (одна):** закрыть оставшиеся пробелы формата уровня: рекурсивное октодерево пропов
`OCTR`, привязку `SURF` к ячейкам `GRID` и корректную LOD-таблицу `.mtmesh` — в компиляторе и
CPU-загрузчике.

**Объём:** в `tools/mtlvl_build.py` — детерминированное рекурсивное построение `OCTR` (центры/
half_extent/диапазоны пропов по канону §4.14, лимит глубины), размещение `SURF` в ячейках `GRID`
(`first_surf/surf_count`, непрерывность), `vis_offset` в `PVSD` по conservative heightfield-LOS/
LOS-видимости (с явными упрощениями), обновление `GRID`/`OCTR` для grid-уровней; в
`src/render/rr_level_internal.h`/`rr_level_sections.c`/`rr_level.c` — загрузка/валидация/read-only
view для рекурсивного `OCTR`, ячеек `GRID` и `SURF`-диапазонов; исправить трактовку LOD-таблицы
`.mtmesh` по канону (`first_index`/смещения), не ломая BSP-режим и существующий API. Если
изменение компилятора меняет `example_level.mtlvl`, согласованно обновить фикстуру и все
golden-хеши/тесты (или сохранить байт-в-байт при отсутствии ассетов — обосновать в отчёте).
Тесты tooling + C unit: synthetic grid/OCTR/LOD, два прогона побайтово, негативные повреждения;
CMake/docs не менять (заметку вернуть в отчёте); уровни `race_ring`/`bando` не создавать.
Ветка `task/T-030-octr-grid-lod`.

**Приёмка:** `mtool_mtlvl`/`mtlvl_unit` PASS, cleanroom/stub ctest PASS, `check_deps/flags/symbols`
PASS; ветка `task/T-030-octr-grid-lod`, PR `[T-030] ...`.

## Stage 3, срез 13 (выполнено, PR #34 `316ceb4`) — T-031 «rr_render_frame и rr_capture на mock-GL»

**Итог:** `rr_render_frame` и `rr_capture` работают на mock-GL поверх ресурсов/уровня T-028:
PVS/GRID + frustum/distance cull, выбор LOD, батчинг, проходы WORLD/PROPS/ALPHA_TEST/SKY/
TRANSPARENT, uniforms/attribs/draw, `rr_stats`, capture RGBA8/RGB8; `rr_gl_api` расширена
append-only до 63 полей. Пост/OSD/UI/draw-list/дебаг и флаги `NO_POST/OSD/UI/DEBUG/WIREFRAME/
VSYNC` — заглушки Stage 4; `lightmap_rect` кроме полной страницы, `tint/uv_scale/uv_offset`,
ветер и two-sided cull не применяются; BSP-ветка PVS есть в коде, но фикстурой покрыта только
GRID (D-30). `render_retro_core_unit` **1132 проверки**; combined cleanroom 27/27, stub 26/26.

**Цель (одна):** реализовать реальный frame-пайплайн `rr_render_frame` и чтение кадра
`rr_capture` поверх загруженных T-028 ресурсов/уровня и `rr_gl_api` (mock-GL), без реального GL.

**Объём:** расширить `rr_gl_api` append-only минимально нужными GL-вызовами (vertex attrib
pointers/enable, draw arrays/elements, active texture, uniform setters, нужные константы);
реализовать `rr_render_frame`: валидация `rr_frame_desc`, clear, PVS/GRID + frustum/distance
cull, выбор LOD по MESI/дистанции, сортировка/батчинг по pass/material/lightmap page/batch_group,
выбор программы/варианта через `rr_shader_use_material`, uniforms через `rr_shader_uniform_loc`,
привязка VBO/IBO/текстур/лайтмапов, проходы WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT; обновление
`rr_stats` (draw_calls, triangles, batches, state_changes, pvs/visible_leafs, objects_culled/
drawn, overflow_cmds); `rr_capture` с `RR_FLAG_CAPTURE` и `rr_image` RGBA8/RGB8 (stride,
capacity, ориентация как у `rr_ref`/документировать), ошибки состояния/аргументов, без
`malloc` в кадре. OSD/UI/draw-list/пост/реальный GL-загрузчик остаются заглушками Stage 4/следующих
срезов (если `rr_draw_list_*` успеешь — минимальный fixed arena с overflow-счётчиком и пометкой).
Файлы: `src/render/rr_core.c/.h`, `rr_cpu_api.c`, `rr_gl.h`, при необходимости `rr_shader.c/.h`,
`tests/unit/test_rr_core.c`; CMake/docs не менять (заметку вернуть в отчёте).

**Приёмка:** расширенный `render_retro_core_unit` (mock-GL: вызовы draw/uniform/attrib,
батчи/статистика, cull/PVS/LOD, capture RGBA8/RGB8/stride/ошибки, два прогона детерминированы
по последовательности mock-вызовов), cleanroom/stub/WASM ctest PASS, `check_deps/flags/symbols`
PASS; ветка `task/T-031-render-frame`, PR `[T-031] ...`.

## Stage 3, срез 14 (выполнено, PR #35 `5a2e775`, ADR-028) — T-032 «реальный GL 2.1 loader и headless-контекст»

**Итог:** по ADR-028 реализованы `src/platform/mt_platform.c` (Win32+WGL, Linux EGL/GLX через
`dlopen`, Emscripten-заглушка) и `src/render/rr_gl_loader.c/.h` (63 указателя `rr_gl_api`,
проверка GL≥2.1), инструмент `tools/mt_gl_smoke.c` и ctest `mt_gl_smoke_test` (SKIP код 77).
`rr__core_bind_gl` получает реальную таблицу; `samples>0`/`webgl` на desktop → `MT_ERR_CONFIG`.
Локально на Windows RX 550 (GL 4.6 compatibility): 3 draw calls, 26 треугольников, 3 батча,
`hash=0x1d820dbba7be50b6`, PNG 640×360 — 691 678 Б. `mt_gl_smoke_test` **62 проверки**;
combined cleanroom 27/27, stub 26/26, WASM 24/24. Linux/llvmpipe не запускался; WebGL1 —
только компиляционная заглушка до Stage 5 (D-30).

## Stage 3, срез 15 (выполнено, PR #33 `b8e2f43`) — T-033 «mtbake bounce и hero»

**Итог:** `mtbake` поддерживает `bounce=0/1/2` (1-bounce радиосити: патчи `patch_size_m`,
patch-patch по BVH, 3-NN перенос), hero-люксели top-64/128 с `--no-hero`; `--bounce` из CLI и
`settings.bounce`; байты не зависят от `--jobs`, но `--jobs` остаётся однопоточным. Hero-
люксели выбираются по весу прямой радиации (без флага hero-поверхности), `hero_share/
hero_luxel_limit` в схему `mt_bake_report-1.0` не входят; `bounce_patch_pairs` считает
фактические лучи (D-30). `mtbake_core_test` **171 проверка**; combined cleanroom 27/27, stub 26/26.

**Цель (одна):** довести `mtbake` до канонического 1-bounce радиосити и hero-люкселей
(`research/09_ai_tooling/lightmap_baker.md` §7) в C11-реализации `tools/mtbake/`.

**Объём:** патчи `patch_size_m` по поверхностям (детерминированный порядок `surface_id, row, col`,
площадь/центроид/нормаль/альбедо), `E_ind` patch-patch по лучам BVH с `bounce_radius_m`,
перенос на люксели через 3-NN, hero-люксели top-64/128 с `hero_luxel_limit` и `--no-hero`;
`bounce=0/1/2` (по умолчанию из `world.lightmap.bounce`/канона), обновление
`patches`/`stats`/`settings` в `bake_report.json`, `--bounce` CLI; детерминизм по порядку
патчей/лучей; `--jobs` можно оставить однопоточным с честным отклонением, но байты не должны
зависеть от jobs. Тесты `tests/tooling/test_mtbake.py`: synthetic-сцена, `bounce=0/1/2`
(влияние на страницы, отчёт), `--no-hero`, детерминизм, бюджет/коды, скорость разумная.
`tools/mtbake/*`, `tests/tooling/test_mtbake.py`, при необходимости `CMakeLists.txt`; docs не
менять (заметку вернуть в отчёте). Ветка `task/T-033-mtbake-bounce`.

**Приёмка:** `mtbake_core_test` PASS, cleanroom/stub ctest PASS, `check_deps/flags/symbols` PASS;
ветка `task/T-033-mtbake-bounce`, PR `[T-033] ...`.

## Stage 3, срез 16 (выполнено, PR #36 `ebcecbd` после T-037) — T-034 «golden-кадры `rr_ref` и SSIM против реального GL»

**Итог:** 9 числовых ракурсов 640×360 (`golden_cameras.json`), перегенерированные после T-037
`golden_hashes.json` (9 разных `rr_ref_hash`), `tools/mt_ssim.py` (stdlib, SSIM по luma,
непересекающиеся окна 8×8, C1/C2, outlier |ΔY|>8/255) и ctest `render_golden_test`. На RX 550:
**248/248 проверок PASS**, mean SSIM **0.999834**, min **0.999696** (`prop_close`), максимум
outlier **0.0052 %** (12 px `left_side`), агрегатный outlier 15 px из 2 073 600; без GL — SKIP 77.
cleanroom 28/28, stub 27/27, WASM 24/24, CI PR #36 6/6 PASS; D-32.

**Цель (одна):** зафиксировать 9 эталонных ракурсов `rr_ref` 640×360 и дать инструмент/тест
сравнения CPU-эталона с реальным GPU-кадром (`mt_gl_smoke`) по канонической SSIM (luma, окна
8×8, C1=(0.01·255)², C2=(0.03·255)², порог ≥0.98, доля пикселей |Δ|>8/255 ≤0.5 %).

**Объём:** `tests/fixtures/rr_ref/golden_cameras.json` — 9 детерминированных ракурсов
(`preview`/`start` + ручные числовые камеры вокруг `synthetic_assets.mtlvl`); `golden_hashes.json`
— `rr_ref_hash` каждого ракурса (PNG-эталоны не коммитить: CPU-эталон генерируется на лету);
`tools/mt_ssim.py` — pure Python stdlib, luma BT.601, SSIM 8×8, среднее по окнам, отчёт JSON;
`tests/tooling/test_render_golden.py` — (1) два прогона `mt_ref_render` по каждому ракурсу
воспроизводят золотые хеши, (2) на desktop с реальным GL `mt_gl_smoke` рендерит те же ракурсы,
SSIM и порог пикселей проверяются против `rr_ref` (при отсутствии GL/GPU — ctest SKIP, код 77),
(3) ошибки аргументов/PNG. Использовать существующие CLI `mt_ref_render`/`mt_gl_smoke` без
переписывания рендереров; если SSIM <0.98 из-за отличий реализаций — зафиксировать фактические
значения и причины в `docs/perf/render_retro.md` и вернуть как отдельное предложение, не
подгонять тест.

**Приёмка:** `test_render_golden` PASS (или честный SKIP на машине без GL), cleanroom/stub ctest
PASS, `check_deps/flags/symbols` PASS; ветка `task/T-034-render-golden-ssim`, PR `[T-034] ...`.

## Stage 3, срез 17 (выполнено, PR #38 `5d99bcf`) — T-035 «перф-замеры и бюджеты `render_retro`»

**Итог:** `mt_gl_smoke --bench N` (warmup 3, `glFinish`, `RR_FLAG_NO_POST`, capture/PNG вне
замера, `BENCH`-строка со stats/hash), 97 проверок `mt_gl_smoke_test`. RX 550, synthetic, N=600:
640×360 — 0.101–0.123 мс/кадр (8150–9871 FPS), 1280×720 — 0.236–0.242 мс/кадр (4130–4231 FPS),
`draw_calls=3`, `triangles=26`, `batches=3`, `texture_bytes=149504`, `buffer_bytes=1680`,
`vram_estimate_kb=2250/9000`; CPU `rr_ref` 1280×720 — 55.4–61.7 мс wall-clock (включая PNG).
Вердикт — PASS только для synthetic-сцены; 60 FPS/VRAM на реальных сценах/уровнях (сцен A/B/C)
не доказаны (уровни on hold), Linux/llvmpipe и CI-замер без GL — PENDING; D-32.

**Цель (одна):** измерить реальную производительность кадра `render_retro` на доступном GPU и
зафиксировать соответствие бюджетам Stage 3 (≤250 draw calls, ≤150k tris, 60 FPS, VRAM ≤64 МБ).

**Объём:** `tools/mt_gl_smoke.c` — режим `--bench N` (прогрев + N кадров, wall-clock мс/кадр,
FPS, stats), поддержка 1280×720; `tests/tooling/test_mt_gl_smoke.py` — тесты разбора `--bench`
и детерминированности stats; `docs/perf/render_retro.md` — раздел с фактическими числами
(Windows RX 550, 640×360 и 1280×720), отдельно CPU-`rr_ref` 720p и оговорка, что CI без GPU
не измеряет FPS/VRAM. Не симулировать perf-числа при отсутствии GL.

**Приёмка:** `mt_gl_smoke_test` PASS, cleanroom/stub ctest PASS, `check_*` PASS; ветка
`task/T-035-render-perf`, PR `[T-035] ...`. Зависит от T-034 только по зоне `mt_gl_smoke.c`.

## Stage 3, срез 18 — T-036 «оставшиеся проверки валидатора уровня»

**Цель (одна):** закрыть отложенные проверки `mtlvl_schema.py`: V-05…V-10, V-13…V-19,
V-23…V-29, V-31/V-32, V-41 по канону `research/05_graphics_levels/report.md` §6.4–6.5 и
`research/09_ai_tooling/tool_specs.md`.

**Объём:** `tools/mtlvl_schema.py` — реализовать проверки с каноническими кодами/severity,
не ломая G6/G8/G9/V-11/V-12/V-20/V-21/V-37/V-39; для проверок, требующих ассетов (бюджеты
мешей/текстур), использовать synthetic-данные/чёткие предупреждения; `tests/tooling/test_mtlvl_build.py`
— позитивные/негативные тесты на каждую проверку; `docs/handoff/render_retro.md` — обновить
список закрытых/отложенных проверок. V-20 warning на `example_level.json` сохранить.

**Приёмка:** `mtool_mtlvl`/`mtlvl_unit` PASS, cleanroom/stub ctest PASS, `check_*` PASS; ветка
`task/T-036-validator-checks`, PR `[T-036] ...`.

**Итог T-036 (PR #37, merged `0c35442`):** реализованы V-09 (OBB SAT, merge-исключение), V-10
(200 точек трассы, луч вниз 30 м), V-25 (консервативная оценка draw calls), V-26 (`max_pages > 8`),
V-31 (двойной in-memory `compile_level` в `--full`/`semantic_validate(full=True)`), частично
V-05…V-08, V-23/V-24/V-27/V-28/V-29, V-41 с явными warning-пропусками при отсутствии ассетов;
V-32 — warning-пропуск (нет обратного декодера); V-13…V-19 зарезервированы каноном и не
выдаются. V-20 warning на фикстуре сохранён, фикстура/golden не менялись; `mtool_mtlvl` 1309
проверок; cleanroom 27/27, stub 26/26, CI PR #37 6/6 PASS; D-31.

## Stage 3, срез 19 (выполнено, PR #39 `c57929e`) — T-037 «паритет rr_ref и GL для SSIM»

**Итог:** D-22 закрыт алиас-биндингами `a_uv`→слот 2, `a_col`→4, `a_ca`→4; `rr_core` включает
атрибут 4 (`ca u8`, offset 15) для `RR_VF_WORLD` и исправляет offset `a_uv0=20` для `RR_VF_PROP`.
`rr_ref` приведён к канону `sky.glsl` (луч через `inv_vp`, zenith/горизонт/солнце, no_clouds),
добавлены билинейная фильтрация текстур/лайтмапов (mip0), backface culling (alpha_test —
двусторонний), прямой `fog_color`, детерминированные `log2/exp2/pow` без libm. SSIM на 9
ракурсах: 0.716657–0.900155 → **0.999696–0.999943** (mean 0.999834), outlier ≤0.0052 %;
cleanroom 27/27, stub 26/26, WASM 24/24; CI PR #39 6/6 PASS; D-32.

**Цель (одна):** устранить расхождения `rr_ref` и реального GL-пайплайна, из-за которых SSIM
на 9 golden-ракурсах составляет 0.717–0.900 вместо ≥0.98, не ослабляя порог и не подгоняя
эталон.

**Объём:** `src/render/` (алиасы атрибутов D-22: `a_ca`/`a_uv`/`a_col` → канонические
`a_uv1/a_uv0/a_color` или эквивалент в `rr_shader`/`rr_core`), `shaders/src/sky.glsl` и/или
`world_lightmap.glsl`/`prop_vertexlit.glsl` (согласование модели неба/освещения с `rr_ref`),
`src/render/ref/rr_ref.c` — только если требуется для согласования эталона; `tools/shader_gen.py`
и перегенерация `shader_catalog` при правке шейдеров; unit/интеграционные тесты. Использовать
подготовленные в PR #36 `tools/mt_ssim.py`/`tests/tooling/test_render_golden.py` можно только
как временный инструмент из ветки `origin/task/T-034-render-golden-ssim` (не коммитить их в
T-037); после слияния T-037 PR #36 перебазируется/перегенерирует golden-хеши, если `rr_ref`
менялся, и `render_golden_test` должен стать PASS при SSIM ≥0.98 и outlier ≤0.5 %.

**Приёмка:** `render_retro_*` unit/mock-GL PASS, реальный SSIM по 9 ракурсам ≥0.98 (отчёт с
фактическими числами до/после), cleanroom/stub ctest PASS, `check_*` PASS; ветка
`task/T-037-render-parity`, PR `[T-037] ...`.

## Уровни Stage 3 — план ресерча и реализации (зафиксирован 2026-12-16, L-057)

Пауза на задачи по уровням снята: product-owner поручил запланировать ресерч и реализацию уровней
MVP (`race_ring`, `bando`) в Stage 3. Порядок: **ресерч → приёмка отчёта → реализация**. Задачи
`T-038…T-042` (статус `planned`) не стартуют до приёмки отчёта
`docs/current_research/01_levels_mvp/report.md` и решения оркестратора/product-owner по его
выводам; объём задач уточняется по ресерчу. Основание паузы ранее: шаблоны `research/09_ai_tooling`
не утверждены как продуктовая реализация и содержат расхождения с MVP (например, race/timer-поля
при свободном полёте) — ресерч 01 должен их явно перечислить и предложить урезание.

### Ресерч `01_levels_mvp` (Deep Researcher; ветка `research/01-levels-mvp`, docs-only PR)

**Запуск:** «Прочитай `docs/DEEP_RESEARCHER.md` и следуй роли. Тема: уровни MVP `race_ring` и
`bando` для свободного полёта — геометрия, контент, пайплайн, бюджеты».
**Выход:** `docs/current_research/01_levels_mvp/report.md` по `TEMPLATE-report.md` (`status:
review`), при необходимости вспомогательные файлы в той же папке, строка в индексе
`docs/current_research/README.md`. Заголовок PR: `[research] 01 Уровни MVP`.
**Роль/класс:** T3, reasoning high/max (доступная в среде модель; fallback — текущая модель).
**Вопросы исследования:**
1. **Геометрия и компоновка** `race_ring` (геометрия как площадка) и `bando` для свободного
   полёта: границы/размеры мира, состав объектов, зоны интереса и пролёты, спавн, коллизии
   (box/convex/trimesh), высоты и безопасность полёта, ориентиры/навигационные подсказки без
   гонки; какие поля формата обязательны для свободного полёта, а что можно не заполнять
   (гонка/таймер/рекорды/чекпоинты/часть `nav` — вне MVP).
2. **Пайплайн контента:** `geometry_mode` (grid/bsp), получение `.mtmesh`/`.mttex` генераторами
   (`research/09_ai_tooling/procedural_meshes.md`, `procedural_textures.md`), лайтмапы `mtbake` →
   `mtlvl_build --lightmap-dir`/`mtool bake-lightmaps`/`bake-level` (сейчас отложены), фикстуры и
   тесты; что из генераторов уже есть в `tools/`, а что надо написать.
3. **Совместимость с шаблонами:** что берём из `research/09_ai_tooling` (`tool_specs.md` §3.7,
   `ai_agent_workflow.md`, `procedural_*`) и `research/05_graphics_levels/example_level.json`,
   какие поля/шаблоны противоречат `PRODUCT_DECISIONS.md` (гонка/таймер/рекорды, поля при
   свободном полёте) — список расхождений и предлагаемое урезание.
4. **Бюджеты на уровень:** ≤250 draw calls, ≤150k tris, VRAM ≤64 МБ текстур, 60 FPS на GPU класса
   GT 8600 / RX 550, размер `.mtlvl` и пакета (<100 МиБ); оценка по каждому уровню и метод
   проверки (`mtool validate` V-*, `rr_ref`/GL, `mt_gl_smoke --bench`).
5. **Детерминизм и воспроизводимость:** seed/детерминированная генерация байт-в-байт; что
   коммитить в repo (`level.json` + генераторы или готовые `.mtlvl`/ассеты), влияние на размер
   репозитория; тесты/golden.
6. **Интеграция в MVP:** пути `levels/race_ring/`, `levels/bando/`; подключение в Stage 4
   (`mt_app`) и Stage 5 (web, fetch `.mtlvl`), ограничения web/памяти.
7. **Лицензионная чистота:** только собственная генерация (MIT), без сторонних ассетов/текстур.
**Ограничения:** Deep Researcher правит только `docs/current_research/01_levels_mvp/**` и строку
своего исследования в `docs/current_research/README.md`; код, `research/`, `docs/*` не трогает.
**Приёмка:** DoD `docs/DEEP_RESEARCHER.md` §6; PR docs-only; индекс обновлён; решения — за
оркестратором/product-owner.

**Статус на 2026-12-16 (L-058): ресерч запущен тремя параллельными агентами Deep Researcher**
(ветки от `main`, docs-only PR, работают в фоне):
- `01_levels_common` (`research/01-levels-common`) — общая техническая часть: формат уровня и
  трассы, достаточность `mtool`, каталог props, мультиагентные практики и минимизация багов,
  план T-038…T-042;
- `02_level_race_ring` (`research/02-level-race-ring`) — контент уровня 1 `race_ring`:
  геометрия/наполнение, элементы трассы (хардкод в `level.json`), текстуры (через заявку
  оркестратору → агенты-разработчики);
- `03_level_bando` (`research/03-level-bando`) — контент уровня 2 `bando`: геометрия/наполнение,
  элементы трассы (без обязательного хардкода), текстуры (через заявку оркестратору → агенты-
  разработчики).

**Уточнения Product Owner (2026-12-16, 19 вопросов — ответы):**
- УРОВЕНЬ — неизменяемая локация, ТРАССА — изменяемое дополнение; трассы после MVP; в MVP
  элементы трассы — обычные пропы в `level.json` без механики таймера; хардкод элементов — в
  уровень 1 (`race_ring`).
- Один язык: спроектировать расширяемый слой трассы (`level.json` + опциональный `track`) без
  механики; переиспользуемые объекты — каталог props + `.mtmesh`/`.mttex` + JSON-манифест.
- Нехватка `mtool` → заявка оркестратору на отдельный ресерч/задачу (код не править).
- Стиль: low-poly + ретро-постобработка; текстуры — параметры на усмотрение исследователя
  (обосновать VRAM ≤64 МБ), генерация детерминированными Python-генераторами (stdlib, MIT)
  через агентов-разработчиков по заявке; PNG-примеры (10–20) в папке исследования.
- `race_ring` — компактная арена 150–250 м, сценарий «имитация гоночной петли» (замкнутый
  маршрут через ворота, без таймера/рекордов); `bando` — заброшенная промзона/стройка,
  сценарий «разнообразные пролёты и ориентиры» (тоннели, арки, узкие проходы, высоты).
- Границы: невидимые стены + предупреждение «вернуться в границы»; не вернулся — respawn по
  таймеру 5–10 с.
- Поставка Stage 3: полный визуал (меши, текстуры, лайтмапы, `.mtlvl`), validate 0 ошибок;
  ≤150k tris (цель 50–100k), ≤250 draw calls, VRAM ≤64 МБ, 60 FPS.
- Формат: JSON + расширяемая схема; три отдельных отчёта; расхождения с `research/09` — новый
  ресерч истина, старый — архив; внешние источники можно (ссылка + дата); глубина без жёсткого
  лимита.

### Задачи реализации — `planned` (старт только после приёмки ресерча `01_levels_mvp`)

| ID | Задача (объём уточняется по ресерчу 01) | Зона | Зависит от | Статус |
|---|---|---|---|---|
| T-038 | Ядро инструментов уровня: схема 1.1 (`tools/schemas/`), валидатор/компилятор 1.0/1.1 (`track`, `prefab`, `out_of_bounds`, `material_ref.diffuse/detail`, `7inch_longrange`), каталог props `mt_prop-1.0`/`mt_props_catalog-1.0` + резолвер `prefab://`, `mtool validate/compile/info/check-source` + лимит 150k error, тесты; фикстура 1.0 байт-в-байт | Dev-H (`tools/`, `tests/tooling/`, CMake) | ресерч 01, ADR-029 | done (PR #44, `06ec5c4`) |
| T-044 | Генераторы контента: `mtool gen-mesh`/`gen-texture` (stdlib), `.mtmesh`/`.mttex` writer (DXT1/RGB565/RGBA8/R8, мипы), шрифт с кириллицей, меш-генераторы обоих уровней (вкл. промышленные), тесты | Dev-H (`tools/`, `tests/tooling/`, CMake) | T-038 | done (PR #45, `9a01517`) |
| T-039 | Пайплайн лайтмапов: `mtool bake-lightmaps`/`bake-level`, сборщик `.mtbs`, `mtlvl_build --lightmap-dir`, `MATL.diffuse_tex/detail_tex`, валидатор с ассетами (`--asset-dir`/`--props-dir`) | Dev-H/Dev-D (`tools/`, `src/render/`) | T-044 | done (PR #46, `1d1d6b2`) |
| T-040 | Контент уровня `race_ring`: `level.json` 1.1 + `track`, коллайдеры ворот с проёмом, `out_of_bounds`, `.mtlvl`, `mtool validate` 0 ошибок, детерминизм, бюджеты | Dev-H/Dev-D (`levels/race_ring/`, `tests/`) | T-038, T-044, T-039 | done (PR #47, `a235a5f`) |
| T-041 | Контент уровня `bando`: `level.json` 1.1, только `props[]`, `out_of_bounds`, `.mtlvl`, `mtool validate` 0 ошибок, детерминизм, бюджеты | Dev-H/Dev-D (`levels/bando/`, `tests/`) | T-038, T-044, T-039 | done (PR #48, `2d14742`) |
| T-042 | Приёмка рендера уровней: `rr_ref`/GL-кадры реальных уровней, golden/SSIM, `mt_gl_smoke --bench` на сценах A/B/C, бюджеты ≤250 DC/≤150k tris/60 FPS/VRAM ≤64 МБ, `check_*`, handoff/perf | Dev-D/Dev-G | T-040, T-041 | done (PR #51, `fa957f1`) |

Интеграция уровней в `mt_app` и web — Stage 4/5. Независимый аудит Stage 3 — после T-042.
Новые зависимости, бинарники и сторонние ассеты без ADR не добавляются.

**Статус и решения на 2026-12-16 (L-059):**
- Отчёты получены: `01_levels_common` — **принят** (DoD выполнен, PR #42 squash-merged `ead0304`);
  `02_level_race_ring` (PR #40) и `03_level_bando` (PR #41) — **draft**: текстовая часть готова
  и достаточна, ждут PNG-примеры текстур по `texture_request.md` (16+17).
- **ADR-029** (`docs/adr/ADR-029-stage3-levels-schema-props-materials-bounds.md`): схема 1.1
  (вне `research/`, `tools/schemas/`; `format_version` 1.0/1.1; `.mtlvl` v1 без изменений;
  `track` — метаданные без механики); каталог props `assets/props/` + `prop.json` +
  `catalog.json` и `prefab://`-резолвер; привязка `material_ref.diffuse/detail` →
  `MATL.diffuse_tex/detail_tex` (T-039, блокер визуала); merge статики и `detail_props` в MVP
  не реализуются (`detail_props.enabled=false`, лимит ≤150–200 видимых `SURF`+`PROP`,
  фактические DC — из `rr_stats` в T-042); `world.out_of_bounds` (5–10 с respawn, поля в
  схеме 1.1, механика — Stage 4) + невидимые стены/потолок в `colliders[]` обоих уровней;
  коллайдеры ворот `race_ring` — полный с проёмом.
- **Ответы PO 2026-12-16 (14 вопросов):** ≤150k tris на уровень — error валидатора (цель
  50–100k — warning); оценка `race_ring` ≈10–12k tris принята; лицензия ассетов CC0-1.0;
  добавить `7inch_longrange` в enum схемы 1.1; кириллица в генератор шрифта (T-038);
  коммитить исходники + финальный `.mtlvl` + golden (`.mtmesh`/`.mttex` пересобирать);
  T-042 — замеры с `NO_POST`; `bando` 160×120×46 м, только `props[]` (0 `gates[]`);
  6 динамических флагов `race_ring` — ок; `audio_emitters`/`nav`/`wind_volumes` — пустые;
  `mtool validate` + лимит 150k — в T-038/T-039; `registry`/`diff`/`--full`/V-32 — пост-MVP;
  слой `track` (справочный маршрут) — добавить в `race_ring`.
- **T-043 выполнена и принята** (PR #43, squash-merged `0770739`, L-060): `tools/research_textures/`
  (`gen_textures.py`, `tex_core.py`, `tex_race.py`, `tex_bando.py`, `mt_font.py`, `verify_textures.py`,
  stdlib-only, MIT, без `time/random/os.urandom/hash/getenv/math` в генераторах); 33 PNG
  (16 `race_ring` + 17 `bando`, 1,27 МБ) + `textures/README.txt` (SHA-256/размеры) в
  `docs/current_research/{02_level_race_ring,03_level_bando}/textures/`; `verify_textures.py`
  PASS (детерминизм ×2 побайтово, чанки только IHDR/IDAT/IEND, 8-bit non-interlaced, размеры/
  цветотип по заявкам, PSNR RGB565 38.0–50.0 дБ); независимая проверка оркестратора PASS;
  CI PR #43 — 6/6 PASS. Остаток: возобновить сессии 02/03 (влить `main`, вставить ссылки на PNG
  в отчёт, перевести в `review`, пересмотреть OQ по ADR-029) и принять PR #40/#41; затем
  T-038/T-039.
- **02 и 03 финализированы и приняты (L-061):** отчёты переведены в `review` с фактическими
  16/17 PNG (`textures/`), учтены ADR-029 и все ответы PO (02: `world.out_of_bounds` + стены,
  `track` в `race_ring`, полный коллайдер ворот с проёмом ≈34 box-сегмента, DC ≈70–90 без merge;
  03: `world.out_of_bounds` + стены/потолок, props-only маркеры, бюджет ≈31,8–56,8k tris,
  ~62–66 видимых объектов, все 10 прежних OQ закрыты; `detail_props.enabled=false` у обоих).
  PR #40 squash-merged `f046559`, PR #41 squash-merged `0f156f5` (README-индекс: строки 01+02+03).
  **RESEARCH-01 закрыт**; дальнейшие шаги — T-038 → T-039 → T-040/T-041 → T-042 → AUDIT-007.
  Открытые технические вопросы, решаемые в T-038/T-039/T-040: OQ-4 (состав генераторов
  `box`/опции ворот), OQ-5 (число страниц LM 512²), OQ-6 (движковые форматы текстур).

## Инцидент CI 2026-12-17 — таймаут linux-arm64 на тяжёлых level-тестах (CI-001)

**Симптом.** PR #48 (`task/T-041-level-bando`, T-041): CI job `linux-arm64` (QEMU user-mode)
завершился `CANCELLED` с сообщением `##[error]The operation was canceled`; остальные 5 проверок —
`SUCCESS`; `mergeStateStatus=UNSTABLE`.

**Факты (лог job `153606618149`, workflow `.github/workflows/ci.yml`, job timeout 40 мин):**
- шаг `Test (QEMU user-mode)` начал `ctest` ~16:46Z после сборки/установки;
- `level_bando_test` — **789,64 с** (13 мин 10 с), Passed;
- `level_race_ring_test` — старт 17:01:03Z, на 17:25:17Z — `The operation was canceled`
  (спустя >24 мин 14 с тест не завершён; исчерпан `timeout-minutes: 40`; orphan-процессы
  `ctest`/`python3`/`mtbake` завершены);
- нативные job PR #48 прошли: `linux-x64` 5 м 38 с, `windows-msvc` 6 м 48 с,
  `betaflight-desktop` 4 м 12 с, `betaflight-windows` 7 м 43 с, `wasm-node` 2 м 01 с;
- локально (Windows, нативный): `level_bando_test` ≈115 с CTest (87 с standalone),
  `level_race_ring_test` ≈260 с CTest; QEMU aarch64 замедляет pure-Python/бейк примерно
  в 6–7 раз (bando: 115 → 790 с).

**Причина (предварительно, подтверждена логом и локальными замерами).** Оба level-теста
выполняют полный end-to-end **двойной** детерминированный прогон (`gen-texture`/`gen-mesh` всех
текстур/мешей → `.mtbs` → `mtbake` → `compile` `.mtlvl`, ×2 на каждый уровень). На QEMU ARM64
сумма (bando 13 мин + race_ring >24 мин) вместе со сборкой и остальными ctest превышает
`timeout-minutes: 40` → job убивается по таймауту. Это **не функциональный провал тестов**: на
нативных job оба теста PASS, на ARM64 тест не падал, а был отменён. PR #47 с одним
`level_race_ring_test` проходил QEMU-job на грани лимита; добавление второго теста (T-041)
вывело за 40 мин. Ограничения CI: `linux-arm64` последовательно гоняет весь CTest, тяжёлые
Python-тесты не помечены/не отделены от быстрых; оба тяжёлых теста не имеют таймаута/метки.
**Обратная связь PO:** «ТЕСТЫ СЛИШКОМ ДОЛГО ИДУТ» — проблема касается и нативных прогонов
(~6 мин только на два level-теста в каждом PR-job).

**Немедленное смягчение — T-045 (PR #49, merged `cb9b6d2`, CI 6/6 PASS).** Из шага
`Test (QEMU user-mode)` job `linux-arm64` исключены `level_(race_ring|bando)_test`
(`ctest -E`), с комментарием в workflow; таймаут и нативные job не менялись. Разблокирует
PR #48, но не решает длительность тестов на нативных job и не заменяет T-046.

**Критически важная первоочередная задача — T-046 (P0) — ВЫПОЛНЕНА (PR #50, merged `22a5e38`,
L-066).** «Ускорение тяжёлых level-тестов и
CI» — зона Dev-G/Dev-H (`tests/tooling/`, `CMakeLists.txt`, `.github/workflows/ci.yml`,
профилирование `tools/mtgen`/`tools/mtbs_build.py`/`tools/mtool.py` без изменения golden,
handoff). Объём:
1. Профилировать этапы level-тестов: gen-texture/gen-mesh vs `.mtbs`-сборка vs `mtbake` vs
   `compile`/`validate`; убрать узкие места pure-Python без изменения байтовых артефактов и
   golden-хешей (детерминизм сохранить).
2. Перестроить тесты: быстрая часть (JSON/schema, validate 0 errors, бюджеты, hashes/golden,
   compile из одного прогона либо предсобранных в temp ассетов) — в default `ctest`; полный
   double-run determinism/rebuild — в отдельную CTest-метку/цель `slow`/`full`, не
   исполняемую в каждом PR-job; покрытие не терять (полный прогон — выделенный нативный
   job/ночной запуск/локально, документированная команда).
3. CI: `linux-arm64` QEMU — быстрый набор без тяжёлых тестов (T-045); убрать дублирование
   тяжёлых прогонов между job'ами; при необходимости `ctest -j` для независимых тестов;
   разумные таймауты/метки.
4. Зафиксировать целевые бюджеты времени (предложение: default `ctest` ≤60–90 с на нативной
   машине; PR CI `linux-x64` включая сборку ≤8 мин; полный `-L slow` — отдельный ограниченный
   запуск) и обновить handoff/CI-документацию.
**Приёмка T-046:** замеры до/после по этапам и по job'ам; `ctest` default PASS и укладывается
в целевой бюджет; полный набор (включая оба level-теста в `slow`/`full`) PASS; CI 6/6 PASS;
обновлены handoff, `docs/STATUS.md`, журнал; PO подтверждает приемлемость времени.

## Carry-over перед Stage 4 — T-019 (выполнена: PR #21; ручной GUI e2e выполнен 2026-12-17)

**Статус:** выполнена и закрыта. Код и автотест — PR #21 (`2756197`): `fc_e2e_bridge` (TCP/serial),
`fc_sitl_bf_bridge` (betaflight ctest 26/26 на Linux и Windows clang-cl). Ручной GUI e2e выполнен
2026-12-17: Betaflight Configurator 10.10.0 portable по `tcp://127.0.0.1:5761` + `fc_e2e_bridge.exe`
из CI-артефакта (`betaflight-windows`, run 50023639586, `main` `b9ea82b`); MSP API 1.46.0/BTFL
4.5.1/SITL, CLI `diff all` корректен, `save` перезагрузил FC (`FC reboot requested ... resetting
sim`) с последующим переподключением (вручную: «Отключить» → «Подключиться», порт ID 11), `.bbl`
583 539 Б открыт в Blackbox Explorer без ошибок (заголовок/gyro/моторы). По ходу e2e найден и
исправлен дефект CLI `get` без аргумента — T-054 (PR #55, `b9ea82b`, патч 0022 + регрессионный
тест). Доказательства — `docs/handoff/evidence/AUDIT-006-A-001/`, результаты — `docs/handoff/fc_sitl.md`
(T-019, «Ручной e2e»). AUDIT-006 A-001 — fixed-verified (ручной e2e выполнен; автопереподключение
ручного TCP-порта после `save` не сработало за 10 с — зафиксировано в отклонениях T-019).

**Источник:** `docs/audit/AUDIT-006-stage2-final.md` A-001 (MINOR, open); carry-over `T-016`
(протокольный e2e сделан, ручной GUI e2e остался); `ADR-026`; `docs/handoff/fc_sitl.md`
(«A-001 — протокольный e2e Configurator'а и честный остаток по GUI»).

**Цель (одна):** закрыть A-001 — дать возможность подключить реальный Betaflight Configurator к
виртуальному VCP betaflight-бэкенда через TCP/serial-мост и провести ручной GUI e2e (`diff all`,
сохранение `.bbl` и открытие в Blackbox Explorer).

**Объём:**
1. TCP-мост `127.0.0.1:5761` ↔ `fc_msp_rx()`/`fc_msp_poll()` (как в `research/02_fc_sitl/osd_and_msp.md` §4)
   и/или serial-мост: Windows — виртуальные COM-порты (com0com), Linux — `socat` PTY; Configurator
   10.x подключается через COM/PTY. Запуск — отдельной CLI-опцией/целью `mt_sim` или
   `fc_e2e_bridge`; headless-реплеи и их хеши не затрагиваются.
2. Тест протокола моста (частичные кадры, reconnect/disconnect, `fc_msp_*`), отсутствие влияния
   MSP/CLI на `fc_state_hash`/`sim_state_hash` и golden.
3. Ручной e2e реальным Configurator (API 1.46/BTFL/SITL): `diff all`, `save`; сохранение Blackbox
   `.bbl` и открытие в BB Explorer; приложить лог/скриншоты в отчёт и `docs/handoff/fc_sitl.md`.
4. Обновить STATUS/handoff/журнал; A-001 перевести в `fixed-verified` после проверки (или
   повторного аудита).

**Зона/владельцы:** Dev-C (`src/fc_sitl/`) + Dev-I (`src/app/`), при необходимости Dev-G
(`tests/e2e/`, CI). Не менять `include/mt_api/` без ADR; новые зависимости/сетевой слой — только
через ADR и вне `core_*`/`fc_sitl` core (DAG). Детерминизм R1–R15/M8 и бюджеты сохраняются.

**Приёмка (факт):** unit/integration-тест моста + `ctest` cleanroom 19/19, stub 18/18, betaflight
**26/26** (Linux и Windows clang-cl); `check_deps`/`check_flags`/`check_symbols` PASS; golden-хеши
не изменились; ветка `task/T-019-msp-bridge-configurator-e2e`, PR #21. Дополнение 2026-12-17:
ручной GUI e2e выполнен (Configurator 10.10.0 + Blackbox Explorer по TCP; доказательства —
`docs/handoff/evidence/AUDIT-006-A-001/`), дефект CLI `get` исправлен T-054 (PR #55, CI betaflight
40/40 Linux/Windows).

**Зависимости/риски:** не блокирует Stage 3; выполнить как carry-over до старта Stage 4
(допускается в начале Stage 4, но до desktop-UI/релиза Stage 6). Для Windows-сборки betaflight
нужны clang-cl + lld-link + VS Build Tools/Windows SDK и инициализированный submodule; на текущей
машине их нет. Betaflight Configurator 10.x и Blackbox Explorer должны быть установлены (на этой
машине не найдены; на прежней был Configurator 10.9.0, BB Explorer — нет).

## Открытые находки аудитов (реестр на 2026-12-16)

Статусы в старых отчётах `docs/audit/` не редактируются (архив аудитора); ниже — фактическое
состояние с учётом закрывающих задач.

| Находка | Severity | Статус | Комментарий / задача |
|---|---|---|---|
| AUDIT-006 A-001 | MINOR | fixed-verified (2026-12-17) | Ручной GUI e2e выполнен: Betaflight Configurator 10.10.0 → `tcp://127.0.0.1:5761` (мост из CI-артефакта, `main` `b9ea82b`), MSP API 1.46/BTFL 4.5.1/SITL, `diff all`, `save` (reboot + переподключение вручную), `.bbl` 583 539 Б открыт в Blackbox Explorer без ошибок; попутно T-054 (PR #55) — фикс падения CLI `get`; доказательства `docs/handoff/evidence/AUDIT-006-A-001/` |
| AUDIT-006 A-007 | INFO | open (намеренно отложено) | Упрощения D-13…D-15: FFT/Allan-стенды, физический DShot bit-bang/DMA, CRSF-телеметрия, `MSP_DATAFLASH_READ`, baro/mag/GPS, angle/horizon, FIFO BMI270 и др. — пост-MVP/Stage 4+; часть D-14 закрыта T-018 |
| AUDIT-006 A-008 | INFO | closed по решению (ADR-030 §5/ADR-031, 2026-12-17) | Единицы `loop_rate_hz` зафиксированы: `fc_config`/`fc_stats` — Гц, `fc_outputs` — кГц; комментарии в `fc_sitl.h` внесены; раскладка полей не менялась |
| AUDIT-006 A-009 | INFO | open | Ограничения web в описании продукта (B5, Stage 4); юр. review GPL до релиза; `research/` содержит устаревший `spin_dir` (архив не редактируется); независимая перепроверка позы hover/step после T-006 не выполнялась |
| AUDIT-004 A-010 | INFO | closed по решению (ADR-030, 2026-12-17; реализация — T-061) | `cp_desc` spawn-поза (`spawn_pos/spawn_rot`), `CP_STATE_FLAG_*`, `cp_state.pt_err_count`, `turbulence_seed` reserved — оформлено append-only, `MT_API_VERSION 0x0110` |
| AUDIT-007a / AUDIT-007b / AUDIT-008 (Stage 3) | MAJOR/MINOR/INFO | closed / fixed-verified | `AUDIT-007a`/`AUDIT-007b` (2026-12-17): FAIL по A-001 (llvmpipe smoke, MAJOR); исправления T-047…T-052; `AUDIT-008` (повторный, 2026-12-17): PASS WITH FINDINGS, BLOCKER/MAJOR нет, A-001 fixed-verified; MINOR A-006 и INFO A-014/A-015 исправлены docs-коммитом закрытия (`66c6bcf` → этот коммит) |
| AUDIT-001 A-003 | MINOR | закрыта по существу | golden `free_fall.hashes` снят на `windows-gcc-local`, но совпадение подтверждено на всех платформах CI (T-007); перегенерация заголовка не выполнялась |
| AUDIT-006 A-002/A-003/A-004/A-005/A-006; AUDIT-005 A-001…A-008/A-012; AUDIT-004 A-001…A-003; AUDIT-001/002/003 MAJOR A-001/A-002 | — | closed | Закрыты T-007, T-001, L-016, T-010, L-026, T-016, T-017, T-018, ADR-026/ADR-027; открытых BLOCKER/MAJOR нет |

## Ход работ и следующий приоритет (Stage 2 закрыт; идёт Stage 3)
- Web-часть (T-003/T-004/T-006) и CI (T-007) закрыты; WASM/Linux/ARM64/MSVC гейты зелёные.
- **T-005 (срез 1) закрыта (PR #7):** submodule Betaflight 4.5.1, патч-сет 0001, host-HAL каркас,
  фасад `fc_betaflight.c`, сборка и smoke на Linux CI (`betaflight-desktop`). Реальный цикл
  Betaflight в `fc_step` ещё не запущен, виртуальной периферии нет — это T-008+.
- **T-008 (done, PR #10):** реальный цикл Betaflight 4.5.1 в `fc_step` 8 кГц — работает, CI зелёный.
- **T-009 (done, PR #9):** Stage 3, `.mtlvl` компилятор + CPU-загрузчик/валидатор — работает, CI 4/4.
- **AUDIT-005 (done, PR #8):** PASS WITH FINDINGS; MINOR A-001…A-008, INFO A-009…A-012.
- **T-010 (done, PR #11 `ad78d57`):** все MINOR AUDIT-005 (A-001…A-007, A-012) закрыты, гейты
  расширены на `src/render`, `hover_fc` финал `0x84808355567409FC`, CI 4 платформы + betaflight зелёные.
- **T-011 (done, PR #12 `d091c1c`):** vSPI + ICM42688P/BMI270, реальные драйверы Betaflight,
  калибровка FRD→BF, `fc_sitl_bf_vspi` 136 проверок, CI зелёный.
- **T-012 (done, PR #13 `ecd5a85`):** OSD MAX7456, W25Q128/Blackbox `.bbl`, sync `sensor_sign`.
- **T-013 (done, PR #14 `e51f552`):** MSP/CLI `diff all`, CRSF RX, eRPM/DShot-телеметрия.
- **T-014 (done, PR #16 `6276f7e`):** `hover_bf` 60 с на Betaflight, golden `0xE722F95DAEBC40A8`,
  `det_hover_bf` в CI; 60-с полёт без крашей/NaN.
- **T-015 (done, PR #15 `4829a25`):** полная детерминированная модель IMU-шума/вибраций,
  `fc_sitl_bf_imu_noise` 109 проверок.
- **AUDIT-006 (done, PR #17 `4211e76`):** PASS WITH FINDINGS, BLOCKER/MAJOR нет; **Stage 2 закрыт**
  (ADR-026); carry-over закрыт: **T-016** (PR #18 `5a9abf6`), **T-018** (PR #19 `efc12b7`),
  **T-017** (PR #20 `84f5861`, ADR-027); открытый остаток A-001 — ручной GUI e2e Configurator/
  Blackbox Explorer до Stage 4/6.
- **T-020 (done, PR #22 `855e4c5`):** Stage 3 срез 2 — шейдерный конвейер (`shaders/` 12
  программ/25 вариантов, `tools/shader_gen.py`, манифест, 50 заголовков, `shader_gen_test`).
- **T-019 (done, PR #21 `2756197`):** TCP/serial MSP-мост `fc_e2e_bridge` и автотест
  `fc_sitl_bf_bridge` (betaflight ctest 26/26 Linux/Windows clang-cl); ручной GUI e2e
  Configurator/Blackbox Explorer — открытый остаток AUDIT-006 A-001 (D-18).
- **T-021 (done, PR #23 `ac13419`):** `mtool preview` (map/top PNG без GPU; визуализация уровней
  без Windows-сборки); 21/21 cleanroom, 20/20 stub; D-20.
- **T-022 (done, PR #24 `8b1133d`):** расширенный валидатор (G6/G8/G9/V-11/V-12/V-20/V-21/V-37/
  V-39); V-20 warning на фикстуре; D-21.
- **T-023 (done, PR #25 `56a7344`):** Stage 3 срез 5 — рантайм шейдеров `render_retro`
  (каталог 50 шейдеров, разбиение blob, компиляция/кэш через таблицу GL-функций, mock-GL тест
  1624 проверки); 22/22 cleanroom, 21/21 stub, 22/22 WASM; D-22.
- **T-024 (done, PR #27 `5bbbda0`):** GL-ядро `render_retro` слой 1 — `rr_init`/`rr_shutdown`/
  `rr_resize`/`rr_get_caps`, RT/FBO, профили качества, `rr_shader_init`, mock-GL 402 проверки;
  23/23 cleanroom, 22/22 stub, 23/23 WASM; D-23.
- **T-025 (done, PR #26 `8ff75e8`):** ассетные секции `.mtlvl` `MESD`/`TEXI`/`TEXD`/`LMPI`/
  `LMPD` в компиляторе и CPU-загрузчике; `mtool_mtlvl` 227 проверок; D-24.
- **T-026 (done, PR #29 `e14af18`):** Stage 3 срез 8 — `rr_ref` CPU-растеризатор,
  `mt_ref_render` CLI и `mtool preview --renderer ref`; `render_retro_ref_unit` 73 проверки,
  `mt_ref_render_test` PASS, `mtool_preview_test` 166; 25/25 cleanroom, 24/24 stub, 24/24 WASM;
  D-25.
- **T-027 (done, PR #28 `ff6b8d8`):** Stage 3 срез 9 — `BSPL`/`LEAF`/`PVSD` и `geometry_mode=bsp`
  в компиляторе/CPU-загрузчике, synthetic-bsp детерминизм; `mtool_mtlvl` 1063 проверки,
  `mtlvl_unit` 959; grid-фикстура без изменений; D-26.
- **Приостановлено до отдельного ресерча:** уровни `race_ring`/`bando`, `mtool gen-level` и
  шаблоны/генераторы контента уровней (не запускать; см. раздел «Приостановлено…»).
- **T-028 (done, PR #32 `6a10e19`):** Stage 3 срез 10 — реальный upload текстур/мешей/уровня
  через `rr_gl_api` (mock-GL), id/поколения, бюджеты, атомарная очистка; `render_retro_core_unit`
  842 проверки; D-27.
- **T-029 (done, PR #31 `3df2125`):** Stage 3 срез 11 — `mtbake` C11 (`.mtbs`, BVH, прямой
  свет/небо/AO, dilate, skyline, RGB565/overbright, `lm_index`/`bake_report`, CLI);
  `mtbake_core_test` 131 проверка; bounce>0/hero/потоки отложены; D-28.
- **T-030 (done, PR #30 `4ee9e95`):** Stage 3 срез 12 — рекурсивный `OCTR`, `SURF→GRID` с
  heightfield-LOS `PVSD`, LOD-таблица `.mtmesh`; обновлены `example_level.mtlvl` (15816 Б,
  `content_hash=0x7a2a3b5f73850db7`) и `synthetic_assets.mtlvl` (`fd5b72be…`); `mtool_mtlvl`
  1254, `mtlvl_unit` 1150; D-29.
- **T-031 (done, PR #34 `316ceb4`):** Stage 3 срез 13 — `rr_render_frame`/`rr_capture` на
  mock-GL (PVS/GRID, cull, LOD, батчинг, WORLD/PROPS/ALPHA_TEST/SKY/TRANSPARENT, stats/capture);
  `render_retro_core_unit` 1132 проверки; D-30.
- **T-032 (done, PR #35 `5a2e775`, ADR-028):** Stage 3 срез 14 — `mt_platform` (Win32 WGL,
  Linux EGL/GLX dlopen, Emscripten-заглушка), `rr_gl_loader`, `mt_gl_smoke`/`mt_gl_smoke_test`
  (62 проверки); локальный smoke RX 550 GL 4.6, `hash=0x1d820dbba7be50b6`; Linux/llvmpipe не
  запускался; D-30.
- **T-033 (done, PR #33 `b8e2f43`):** Stage 3 срез 15 — `mtbake` `bounce=1/2`, 3-NN, hero-
  люксели top-64/128, `--no-hero`; `mtbake_core_test` 171 проверка; `--jobs` однопоточный; D-30.
- **T-034 (done, PR #36 `ebcecbd`):** Stage 3 срез 16 — 9 golden-ракурсов `rr_ref` 640×360,
  `tools/mt_ssim.py`, ctest `render_golden_test` против реального GL; после T-037 и
  перегенерации `golden_hashes`: 248/248 PASS, mean SSIM 0.999834, min 0.999696; D-32.
- **T-035 (done, PR #38 `5d99bcf`):** Stage 3 срез 17 — `mt_gl_smoke --bench N`, 97 проверок;
  RX 550 synthetic: 640×360 0.101–0.123 мс/кадр, 1280×720 0.236–0.242 мс/кадр; реальные сцены/
  llvmpipe PENDING; D-32.
- **T-036 (done, PR #37 `0c35442`):** Stage 3 срез 18 — валидатор: V-09/V-10/V-25/V-26/V-31
  полностью, V-05…V-08/V-23/V-24/V-27…V-29/V-41 частично с warning-пропусками без ассетов;
  `mtool_mtlvl` 1309 проверок; D-31.
- **T-037 (done, PR #39 `c57929e`):** Stage 3 срез 19 — паритет `rr_ref`/GL: D-22 алиасы,
  каноническое небо, билинейная фильтрация, culling/fog; SSIM 0.716657–0.900155 →
  0.999696–0.999943; D-32.
- **Текущий статус (2026-12-17):** **Stage 3 «Рендер и уровни» закрыт** (повторный аудит
  `AUDIT-008` — PASS WITH FINDINGS, BLOCKER/MAJOR нет; exit-критерии подтверждены: ≤250 DC /
  ≤150k tris, `rr_ref` SSIM ≥0,98, llvmpipe smoke, 60 FPS с waiver PO). Задачи Stage 3
  T-038…T-042, T-045/T-046, T-047…T-052 выполнены и слиты; RESEARCH-01 закрыт, ADR-029.
  AUDIT-008: A-001 fixed-verified; открытые MINOR A-006 и INFO A-014/A-015 исправлены
  docs-коммитом закрытия (145+1 strict; L-077). Post-MVP задача FR-03 (ранее T-053; реальная
  эмуляция Bluejay) — planned, требует ресерча. Остатки Stage 4/5/пост-MVP и carry-over: WebGL1 (Stage 5), проверки
  валидатора с ассетами (V-05/08, V-23/V-24/V-27/V-28/V-29, V-32), `SURF→GRID` для >512 ячеек и
  исправление привязки SURF→GRID (консервативный PVS), полный движок JSON Schema 2020-12,
  `rr_level_raycast` для convex/trimesh, `state_changes`/merge статики, наполнение `assets/props`,
  ручной GUI e2e Betaflight Configurator/Blackbox Explorer (AUDIT-006 A-001) — carry-over до Stage 4.

## Локальное окружение (для воспроизведения)
Полная инструкция по развёртыванию на второй машине — `docs/DEV_SETUP.md`.
Текущая машина (состояние на 2026-12-15, T-003): Windows x64; GCC 16.2.0 — `C:\ProgramData\mingw64\mingw64\bin`
(в PATH), CMake 4.5.0, Ninja 1.13.2, Python 3.12.4 — в PATH; Node 22.17.0; Emscripten 3.1.40 —
`C:\Users\Kot\AppData\Local\emsdk\upstream\emscripten` (не 7.0.5; `wasm-objdump`/`clang-format`
отсутствуют, поэтому WASM/`--wasm`-гейты и формат-проверка PENDING).
`git` и `gh` — в PATH (`C:\Program Files\Git\cmd\git.exe`, `C:\Program Files\GitHub CLI\gh.exe`);
gh авторизован как `kotik-1337`, scopes: `gist`, `read:org`, `repo`, `workflow`.
Пути с кириллицей ломают binutils MinGW/GCC — сборка/гейты запускаются через ASCII-джункцию:
источник `C:\Temp\fpv` → `C:\Users\Kot\Documents\MultiTool\FuckPV` (создать при необходимости:
`New-Item -ItemType Junction -Path C:\Temp\fpv -Target <repo>`); сборки — `C:\Temp\fpv-build-*`
(baseline main: `C:\Temp\fpv-build-main`). Слитые ветки T-001..T-003 удалены.
