# handoff: mt_sim / .mtreplay (Stage 1–2)

**Состояние (T-004, ADR-023, после merge T-006/ADR-024; актуализировано T-010/A-003):**
- `src/app/mt_replay.c/.h` — `.mtreplay` v2 writer/reader (заголовок 96 Б, сэмплы 48 Б Q15,
  hash-манифест, трейлер 16 Б, CRC-32C заголовка/файла, чтение v1); формат не изменялся.
- `src/app/mt_sim_main.c` — CLI `--headless --replay <f> [--ticks N] [--hash-every K] [--out file]
  [--platform LABEL] [--scenario {free_fall,hover,step,terminal,crash[,hover_fc]}] [--allow-nan]`,
  `--gen-replay <f>`; сценарные детерминированные входы для 5 сценариев Stage 1 не менялись
  (после T-006 их golden `hover`/`step` обновлены в main, `free_fall`/`terminal`/`crash` не
  менялись). При `MT_FC_BACKEND=cleanroom` дополнительно зарегистрирован сценарий `hover_fc`
  (480 000 тиков = 60 с, `hash_every` по умолчанию 100). В stub-сборке `hover_fc` не
  регистрируется (`unknown scenario`, код 2). Golden остальных сценариев в ветке T-004 —
  ровно как в main (не перегенерялись в T-004).
- `src/app/mt_sim_fc.c/.h` — app-level адаптер core_physics ↔ fc_sitl (ADR-023/ADR-024):
  - `fc_config`: `struct_size`/`abi_version=FC_SITL_ABI_VERSION`, `master_seed = seed`,
    `profile=FC_PROFILE_HIGH`, `gyro_model=FC_GYRO_IDEAL`, `imu_mode=FC_IMU_INTERNAL`
    (детерминированный шум IMU от seed), `loop_rate_hz=FC_LOOP_8K`, `osd.mode=FC_OSD_MODE_NONE`,
    `bb.enabled=0`, `rx.proto=FC_RX_CRSF`/16 каналов, `board.target="SITL"`,
    `cell_count` из пресета (6S для 5"), `motor_pole_pairs` из пресета (7),
    `vbat_scale=110`, `amperage_scale=400`, identity `sensor_rot_*`/`+1` знаки.
  - RC-ZOH (Betaflight/AETR `rc_us[16]`): roll=1500, pitch=1500, throttle=**1256 мкс**
    (`T_HOVER`, подобрано по 60-с прогону: компенсирует просадку батареи, финал около
    стартовой высоты), yaw=1500; AUX1 (`rc_us[4]`) = 1000 первые 2600 тиков (325 мс —
    `arm_time_ms` ESC 300 мс нулевого газа с валидными кадрами), затем 2000 (ARM).
  - Сенсоры из свежего `cp_state`: `tick` = 0,1,2… (синхронно с внутренним счётчиком FC),
    `gyro_rad_s = st.gyro_body` (FRD, identity по ADR-024 §5), `accel_m_s2 =
    diag(1,1,-1) * st.accel_body` (в покое core_body FRD даёт `(0,0,-g)`, контракт `fc_sitl`
    ждёт `(0,0,+9.80665)`; cleanroom accel не использует), `vbat_v`, `ibat_a`,
    `valid_mask=GYRO|ACCEL|VBAT|IBAT`, `motor_cmd_applied[4]`, `esc_erpm = st.erpm[4]`,
    `pose`, `temperature_c`, `airspeed_m_s`, `esc_temp_c[4]`.
- **Порядок тика T:** RC-ZOH → `fc_set_rc` → `cp_step` с `cp_esc_input.dshot` из
  `fc_out` предыдущего тика (`dshot_valid=0x0F` после первого `fc_step`; на первом тике
  нулевой вход без валидных кадров) → `fc_sensors` из свежего `cp_state` → `fc_step`
  ровно 1 раз (`tick=0,1,2…`) → `fc_out.dshot` применяется со следующего тика (ZOH) →
  хеш. `cp_step` остаётся FC-агностичным, `motor_cmd` не подменяется.
- **Хеш:** в FC-режиме пишется `sim_state_hash = xxHash64(seed=0)` по 16 Б LE
  `[cp_state_hash(w), fc_state_hash(fc)]` (`mt_put_u64le` из core_math, ADR-023). Формат
  hash-лога v2 и строки (включая tick=0 и финальную) сохранены. Для 5 сценариев без FC
  пишется прежний `cp_state_hash`.
- **Сборка:** `MT_FC_BACKEND` по умолчанию `cleanroom` (`CMakeLists.txt`);
  `-DMT_FC_BACKEND=stub` собирается и проходит 18/18 (T-010; ранее 15/15). Сценарий `hover_fc`
  и ctest `det_hover_fc` регистрируются только при `MT_FC_BACKEND=cleanroom`
  (`MT_FC_BACKEND_CLEANROOM`).
- **Артефакты (перегенерированы в T-010 после изменения `fc_state_hash`):**
  `tests/replays/hover_fc.mtreplay` (38 528 Б, манифест 4801 хеш),
  `tests/determinism/golden/hover_fc.hashes` (4801 строка, meta
  scenario=hover_fc/hash_every=100/ticks=480000, platform=windows-gcc-local),
  финальный хеш **`0x84808355567409fc`** (до T-010 был `0x9b70b5bed256498a`); SHA-256 реплея
  **`9ba31a19517627a13cb8dcd69516b63950fcf8e9d9bc4a183d88ffe0be7ff658`** (был `12ac0122…`);
  повторная генерация/прогон бит-в-бит совпадают. Сгенерированы после T-006/ADR-024 и
  расширения cleanroom `fc_state_hash` в T-010/A-003 (`arm_lock`, `was_armed`, общий префикс
  с betaflight-бэкендом); физические метрики полёта не изменились.
- `src/app/mt_default_desc.c/.h`, `mt_preset.c/.h` — без изменений в T-004 (взяты из main
  после T-006); сценарий `hover_fc` использует тот же пресет (default 5" или
  `--preset`/`--preset-name`).

**Проверено (T-004/T-006 и актуализация T-010; Windows GCC 16.2.0):**
- default (cleanroom): сборка OK, `ctest` **19/19 PASS** (T-010: включая `det_hover_fc` и
  `check_symbols_selftest`; T-009 было 18/18, T-004 — 16/16); `run_determinism.py` по 6
  сценариям → OK; повторная генерация реплея/хешей `hover_fc` бит-в-бит совпадает;
- stub: сборка OK, `ctest` **18/18 PASS** (без `det_hover_fc`), `hover_fc` → код 2;
- `check_deps.py` OK (14 модулей); `check_flags.py` OK (cleanroom 20 файлов, stub 19 —
  включая `src/render`); `check_symbols.py --platform windows` OK (6 библиотек, включая
  `render_retro`) для обеих сборок; дизасм-счётчик/порог (A-001) активен;
- 60-с полёт `hover_fc` (default 5", seed=1): управляемый, без краша/respawn (`contact_flags=0`,
  `nan_count=0`); финал: `y=0,020 м`, `vy=-0,893 м/с`, наклон (tilt) `4,24°`, финальные
  `ω_body=(-0,0026,-0,0017,-0,0008) рад/с`, `max|ω|=0,129 рад/с`, диапазон
  `motor_cmd=0…0,278`, `dshot=0…569`, `vbat=24,718 В`, `ibat=4,184 А`, `soc=0,943`;
  траектория: `ymin=-6,089 м`, `ymax=17,851 м`, `vymin=-3,639 м/с` (свободное падение в
  первые 2600 тиков до ARM/ESC arming), `vymax=1,236 м/с` — физические метрики не изменились
  при смене хеша в T-010;
- перф: 60-с прогон 1,104–1,106 с wall/CPU (замер T-004/T-006), `cp_step+fc_step`
  2,210 мкс/тик (бюджеты 25+60) — `docs/perf/mt_sim.md`;
- WASM-гейты `hover_fc` **подтверждены CI** (job `wasm-node`, Emscripten 7.0.5 + Node 24 +
  wabt; `det_hover_fc` в `ctest` 19/19); Linux x64/ARM64/Windows MSVC — также зелёные CI job'ы
  `ci.yml` (T-007; T-010 — см. PR).

**Ограничения:**
- ARM-задержка AUX1 = 2600 тиков (325 мс): ESC `arm_time_ms=300` требует 300 мс нулевого
  газа с валидными кадрами, поэтому первые ~0,33 с аппарат в свободном падении
  (`vymin≈-3,64 м/с`, `y≈-2,7 м` к 1 с), затем постоянный газ 1256 выводит Vy к нулю и
  удерживает высоту в пределах `-6…+18 м` за 60 с; rate-режим без altitude hold, медленный
  дрейф наклона/высоты из-за просадки батареи — штатное поведение сценария.
- `hover_fc` не использует входные сэмплы `.mtreplay` v2 (сценарий задаётся CLI, как и для
  остальных 5 сценариев); формат реплея не менялся.
- `docs/handoff/fc_sitl.md` хранит канонические разделы T-006/ADR-024 (микшер, `spin_dir`,
  физические тесты); интеграция T-004 отражена там отдельным разделом.

**Следующий шаг:** T-010 закрыл обновление golden и гейты (WASM/Linux/ARM64/MSVC зелёные в CI;
desktop Betaflight T-005/T-008 слиты, срез 2 — реальный цикл в `fc_step`); далее T-011 —
vSPI/IMU и периферия desktop Betaflight, уровни/GL-путь Stage 3. Golden `hover_fc` при
следующих правках `fc_state_hash`/`fc_cleanroom` перегенерировать тем же способом.
