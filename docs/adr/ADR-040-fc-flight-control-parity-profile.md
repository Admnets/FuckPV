# ADR-040 — Единый профиль управления полётом FC (flight-control parity profile v1)

**Дата:** 2026-12-20. **Статус:** принято оркестратором; реализация — T-130/T-131/T-133/T-134.

## Контекст

- `docs/current_research/08_flight_control_parity/report.md` показал, что бит-в-бит паритет cleanroom и Betaflight 4.5.1 недостижим, но практический паритет при одинаковых входах и профиле возможен.
- Решения PO от 2026-12-20 (report §12): эталон — общий профиль + логика Betaflight 4.5.1; дефолты рейтов/PID — Betaflight 4.5.1; одинаковый реалистичный шум и калибровка в игре, чистый сенсор в тестах; критерий — допуски Level A; общий предел yaw; Acro остаётся основным режимом.
- P0-задачи T-125/T-126/T-127/T-128 закрыты: контактная опора, IMU-семантика, RC-smoothing и RC-центр/газ согласованы. Требуется зафиксировать единый словарь параметров и способ его задания.

## Решение

1. **Канонический профиль** — дефолты Betaflight 4.5.1. Cleanroom повторяет их семантику в своих единицах; Betaflight host-HAL применяет тот же профиль к `pidProfile`, `controlRateProfile`, `mixerConfig`, `rcConfig`, `gyroConfig`.

2. **Расположение.** В v0.1 профиль является **приватным** модулем `src/fc_sitl/fc_parity.h/.c` (не public `include/mt_api/`). Структура `fc_parity_profile` имеет поля `struct_size` и `version` (v1), что позволяет позже экспонировать её через `fc_config` append-only без слома совместимости. Публичный `MT_API_VERSION` и `FC_SITL_ABI_VERSION` этим ADR **не** меняются; публичное расширение — отдельный ADR после v0.1.
   - `fc_parity_default()` возвращает дефолты BF 4.5.1; нулевые/незаполненные поля трактуются как дефолт.
   - Валидация: конечные значения, положительные частоты/гейны, диапазоны рейтов, разумные лимиты; ошибка → `MT_ERR_CONFIG`.
   - Только детерминированные C17/float32 вычисления; без `malloc`, `time`, `rand`, `getenv` в тике. Профиль — конфигурация, поэтому сам по себе не меняет `fc_state_hash`; изменение поведения отражается в состоянии.

3. **Словарь параметров v1** (оси 0=roll, 1=pitch, 2=yaw):
   - `rates_type = ACTUAL`, `rc_rate[3]`, `rate[3]`, `expo[3]`, `rate_limit[3]`;
   - `pid_p[3]`, `pid_i[3]`, `pid_d[3]`, `pid_ff[3]`, `d_min[3]`; `iterm_relax`, `tpa`, `anti_gravity`, `airmode_off_mix_scaling`;
   - `gyro_lpf_hz`, `dterm_lpf_hz`, `rc_smoothing_mode` и cutoff'ы;
   - `throttle`: `mincheck`, `minthrottle`, `maxthrottle`, `mincommand`, `idle`, `sag_compensation`;
   - `rc_deadband_us`, `rc_trim_us[3]`, `rc_center_us = 1500`;
   - `gyro_model`/`imu_mode` и калибровка: в игре одинаковый реалистичный профиль для обоих FC, в тестах — `FC_IMU_EXTERNAL`/`FC_GYRO_IDEAL`.

4. **Применение по бэкендам:**
   - **T-130 (cleanroom):** читать профиль, перевести BF-единицы PID/FF/D_MIN и рейты ACTUAL в внутренние коэффициенты, добавить iterm relax/TPA/anti-gravity/airmode-off scale, throttle mapping/idle, RC-smoothing/deadband/trim, LIMIT `pidSum`/`iterm`; сохранить запас устойчивости на рабочих точках висения (step 0.2/0.4/0.8/1.0 при thr≈1253/1285).
   - **T-131 (Betaflight host-HAL):** писать те же поля в PG Betaflight и привести моторный выход к согласованному представлению (float/round/DShot или зафиксированный допуск 1 мкс).
   - **T-133:** e2e-компаратор CR vs BF на одинаковых входах; **T-134:** интеграция в приложение и подсказки; **T-135:** golden/fixtures и документация.

5. **Критерии приёмки (Level A, report §5.3):** знаки совпадают всегда; steady/mean ≤2% или ≤0.02 рад/с; overshoot ≤5 п.п.; rise/lag ≤5 мс; rms/cross ≤2%; post-release ≤0.05 рад/с; угол ≤2–3° (2–3° на 30–60°); на земле 10 с: `|roll|,|pitch|≤0.05°`. Level B (целевой): `Δpos≤0.1 м` за 1 с, угол ≤5° на длинном манёвре. Высокий yaw сравнивается только до согласованного общего предела (T-132).

6. **Golden:** включение профиля изменит поведение cleanroom; `hover_fc` (и при изменении BF-стороны `hover_bf`) перегенерируются владельцем задачи по процедуре `docs/perf/mt_sim.md` с доказательствами двойной генерации и трёх replay. До финальной приёмки T-133 golden-расхождения фиксируются в PR, а не маскируются.

## Влияние

- `include/mt_api/*` не изменяется; публичный контракт остаётся замороженным.
- Новые приватные файлы `src/fc_sitl/fc_parity.*` и тесты в зоне Dev-C/Dev-A; проверки `check_deps/flags/symbols/mojibake`, determinism, `fc_sitl_unit`, `flight_control_e2e`.
- План T-129 завершён этим ADR; дальше — T-130 (cleanroom), T-131 (BF), T-132 (yaw), T-133 (e2e), T-134 (app), T-135 (фиксация). AUDIT-010 зависит от всей цепочки.

## Открытые вопросы

- Публичное API для пользовательского тюнинга профиля — пост-MVP (PRODUCT_DECISIONS §2), отдельный ADR с инкрементом версии.
- Точная карта BF-единиц в cleanroom (масштаб PID, FF-сглаживание, D_MIN) уточняется в T-130 по замерам T-113; расхождения фиксируются в PR, а не «подгонкой под зелёный».
