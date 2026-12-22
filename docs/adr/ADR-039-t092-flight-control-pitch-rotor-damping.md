# ADR-039 — T-092: соглашение канала PITCH (Betaflight/FPV) и роторное демпфирование растения

**Дата:** 2026-12-19. **Статус:** принято в рамках T-092 (HR-002-1, 1a–1c, PP4);
в части дефолтов PID/cleanroom, общего профиля паритета и итоговой фиксации дополнено
ADR-040 и разделом **T-135** в конце этого файла (2026-12-22).

## Контекст
PO (HR-002) сообщил о кривом управлении в обеих сборках: подозрение на инверсию pitch (замечено в
bf-версии), сильную раскачку roll/pitch/yaw. Решение PO Q1: использовать штатные PID Betaflight 4.5.1
(проверить оба варианта — с патчем 0019 `yaw P=I=20` и без него) по всем 4 осям; при воспроизведении
автоколебаний — проверить гипотезу «не PID/SITL, а гироскоп/другое место» и исправить корневую причину,
не подгонять только PID.

Диагностика T-092 (детерминированные прогоны `cp_step + fc_step`, 8 кГц, 5" пресет, seed=1, стик 1700 мкс):
1. **Betaflight, дефолтные PID 45/80 (yaw) и патч 0019 20/20** — yaw-контур в bang-bang автоколебании
   (mean 1.58 рад/с, пик 5.13 рад/с, post_rms 2.34; полный стик yaw 2000 — runaway-takeoff disarm). roll/pitch
   устойчивы (mean 2.17, пик 2.23–2.48). С идеальным IMU (`FC_GYRO_IDEAL`, `FC_IMU_EXTERNAL`, без шума)
   автоколебание сохраняется — **гипотеза о гироскопе/шуме не подтвердилась**.
2. Причина — отсутствие в `core_body` ротационного демпфирования винтов: в `research/04_aerodynamics/
   physics_model.md §5.2` для 5" рамы принято `∂ω̇/∂ω ≈ 8 1/с` (демпфирование винтов), но в интеграторе
   члена не было (только тяга/реактивный момент/гироскопика). На растении без затухания yaw I-терм
   Betaflight (`ITERM_SCALE·I·2.5`, `itermLimit=400`, D=0) и чистый double-integrator по yaw образуют релейный
   предел цикла; штатные PID на реальном квадрокоптере работают именно благодаря демпфированию.
3. В cleanroom дефолт `kff=0.03` при `kp=0.08` (roll/pitch) давал на ступеньке стика перегрузку/раскачку
   (mean 2.78 при цели 3.2, пик 8.23, post_rms 1.79); при `kff≈0` — mean 3.22, пик 3.84, post_rms 0.43.
4. Канал PITCH в проекте был инвертирован относительно Betaflight/реального пульта: `fc_betaflight.c`
   инвертировал PITCH (`3000-pitch`) под «семантику ADR-024/cleanroom» (высокий стик = нос вверх), а
   `fc_cleanroom.c` трактовал высокий стик как `+pitch` (нос вверх). Нативный Betaflight и FPV-пульт:
   высокий канал PITCH (стик вперёд) = нос вниз.

## Решение
1. **Канал PITCH (1b, обе сборки):** высокий `rc_us[1]` (стик вперёд/от себя) = нос вниз (`-y` FRD).
   - `fc_betaflight.c`: инверсия убрана, `rc_bf[1] = rc_clamp(rc_us[1])` — как нативно в BF.
   - `fc_cleanroom.c`: `sp[1] = -fc_stick_unit(rc_us[1]) * FC_RATE_MAX_RP`.
   - Контракт `fc_rc_input`/`fc_sitl.h` (AETR) не меняется; меняется только знак трактовки PITCH.
2. **Роторное демпфирование (корневая причина 1c/1a):** в `cb_step_internal` добавлен момент
   `M_damp_i = -8.0 · ratio · I_ii · ω_i` для roll/pitch, где `ratio = clamp(Σ thrust_eff_n / (m·g), 0, 1.5)` —
   момент пропорционален тяге и исчезает без вращения винтов; в `wrench`-пути (без роторов) не применяется.
   **T-146 (2026-12-21):** для yaw коэффициент снижен до `2.0 · ratio · Izz · ω_z`
   (`src/core/body/cb_integrator.c`): значение 8 1/с из `physics_model.md §5.2` относится к крену
   («Крен, ∂ω̇/∂ω ≈ 8 1/с»); для yaw касательная скорость от вращения (ω·r ≈ 1.3 м/с при 670 °/с)
   на порядок меньше окружной скорости винта (~60 м/с), поэтому демпфирование существенно меньше
   (консервативная оценка 2 1/с). Именно ошибочные 8 1/с на yaw ограничивали установившийся yaw
   ~206–234 °/с вместо рейтовых 670 °/с; см. ADR-040 и `docs/handoff/fc_sitl.md` (T-146).
   Новых полей в публичные заголовки не вводится (коэффициент — свойство модели 5" класса по
   `physics_model.md §5.2`; параметризация в пресете — отдельный пост-MVP ресёрч).
3. **Betaflight PID:** патч `0019-host-hal-sitl-yaw-pid.patch` удалён из патч-сета; используются штатные
   дефолты Betaflight 4.5.1 (yaw 45/80/0/120). ADR-026 в части yaw PID 20/20 считается перекрытым T-092.
   *Актуально с T-146 (см. раздел T-135): штатный профиль ADR-040 для обоих FC — yaw
   45/**20**/0/120, т.е. yaw I=20 — санкционированное отклонение от BF-дефолта 80.*
4. **Cleanroom defaults:** `kff_def = {0.0, 0.0, 0.02}` (roll/pitch — 0, yaw — 0.02); `kp/ki/kd` без
   изменений (0.08/0.20/0.0008; yaw 0.12/0.30/0.0005). *Историческое: с T-129/T-130/T-133/T-146
   cleanroom использует общий BF-профиль ADR-040 в BF-единицах (P/I/D/FF/D_MIN, rates ACTUAL,
   RC-smoothing/TPA/AG/iterm relax), а не эти внутренние коэффициенты.*
5. **Детерминизм/golden:** роторное демпфирование меняет вращательную динамику → перегенерированы
   `tests/replays/{hover,step,hover_fc,hover_bf}.mtreplay` и `tests/determinism/golden/*.hashes` для
   затронутых сценариев (free_fall/terminal/crash не изменились); `hover_fc` финал `0x6a8aa9167f7804fd`,
   `hover_bf` финал `0x9de6277f64abd453`, `hover` `0xc2b1b64a484bc894`, `step` `0x84944aeb40f35a46`
   (исходные 32000 тиков). Фикстура MSP-транскрипта перегенерирована (`diff all` 1313 Б).
   *Исторические значения T-092; актуальные хеши — раздел T-135.*
6. **Тест PP4:** `tests/unit/test_flight_control_e2e.c` (`flight_control_e2e`) — стики → желаемые по рейтам
   (cleanroom 8/8/5 рад/с; Betaflight default ACTUAL rates 70 dps + 600 dps², max 670 dps) vs фактические
   угловые скорости/наклон; 75 проверок в cleanroom и betaflight, знаки осей/pitch, rms установившегося
   режима, отсутствие перекрёстной связи, покой до стика и затухание после отпускания.

## Влияние / проверки
- `ctest -LE slow` локально (Windows): cleanroom **54/54**, betaflight **62/62** PASS.
- `flight_control_e2e`: 75/75 в обеих сборках; фактические значения — `docs/handoff/fc_sitl.md` (T-092),
  `docs/perf/fc_sitl.md`.
- `check_deps` OK (14), `check_mojibake` OK (640), `check_flags` OK (30 gcc / 140 clang-cl),
  `check_symbols` OK (9/63143 и 10/144302).
- Публичные заголовки (`include/mt_api/`) не изменялись; ABI/версия не затронуты.
- Открытый вопрос: коэффициент роторного демпфирования (8 1/с roll/pitch, 2 1/с yaw —
  T-146, масштаб по тяге) — инженерная оценка по `physics_model.md §5.2`; стендовая
  идентификация/параметризация по типоразмерам — пост-MVP.

## T-146 — исправление yaw-демпфирования (2026-12-21)

- **Симптом:** на полном стике yaw в cleanroom и Betaflight выходил на плато
  ~3.6–4.1 рад/с (~206–234 °/с) при рейтовой команде 670 dps (11.694 рад/с), тогда как
  roll/pitch отслеживали ~670 dps.
- **Причина:** `cb_integrator.c` применял `damp = 8.0*ratio` ко всем осям; при `ratio=1.5`
  (насыщение yaw) `damp_yaw=12 1/с`, момент сопротивления `damp_yaw·Izz·ω` (Izz=4.40e-3)
  при `pidSumLimitYaw=400`/idle 0.070 ограничивал установившийся yaw. Даже при
  `pidSumLimitYaw=1000`/`itermLimit=500` потолок был ~5.45 рад/с (~312 °/с) — подъём
  лимитов не решает; `FC_PARITY_YAW_LIMIT_RPS/DPS` в production не используется.
- **Исправление:** для yaw принято `damp_yaw = 2.0*ratio` (roll/pitch — 8.0 без изменений);
  в общем профиле ADR-040 yaw I снижен 80 → 20 (`fc_parity.c`/`fc_parity_bf_defaults.h`)
  для устойчивости при малом физическом демпфировании yaw. Рейты ACTUAL (670 dps) не
  менялись.
- **Golden:** изменение физики затронуло `hover`, `step`, `hover_fc`, `hover_bf`; все
  перегенерированы по процедуре `docs/perf/mt_sim.md` (двойная генерация + 3 replay);
  `free_fall`/`terminal`/`crash` не изменились. Хеши и доказательства — `docs/perf/mt_sim.md`
  (T-146), `docs/handoff/fc_sitl.md` (T-146). *Актуальный `hover_fc` после T-134 —
  `0x3aa251d1f7b2bc05`; `hover_bf` `0x1de1f2f6b52d129d` совпал с T-146.*

---

## T-135 — фиксация паритета: дефолты PID BF, принятое определение паритета и границы (2026-12-22)

**Статус:** профиль паритета v1 заморожен; golden/replays/fixtures перегенерировать не
требовалось. Раздел фиксирует итоговые значения после T-125…T-134, T-146, T-144, T-145.

### Дефолты PID/рейтов/фильтров BF 4.5.1 в общем профиле ADR-040 (cleanroom = BF host-HAL)

- **Rates:** `rates_type=ACTUAL`, `rc_rate={7,7,7}`, `rate={67,67,67}`, `expo={0,0,0}`,
  `rate_limit={2000,2000,2000}` (в PG BF ограничивается CLI-максимумом 1998 dps, −0.1 %);
  полный стик — 670 dps (11.694 рад/с).
- **PID:** roll P/I/D/FF = 45/80/40/120, pitch = 47/**84**/46/125, yaw = 45/**20**/0/120
  (yaw I=20 — санкционированное T-146 отклонение: при исправленном физическом
  демпфировании yaw 2 1/с BF-дефолт I=80 давал автоколебание ~2 Гц; P=45/FF=120 без
  изменений).
- **D_MIN:** roll/pitch/yaw = 30/34/0; `d_min_gain=37`, `d_min_advance=20`, `use_d_min=default`.
- **Фильтры:** gyro LPF 250…500 Гц (expo 5) + LPF2 500 Гц; dterm LPF 75…150 Гц (expo 5) +
  LPF2 150 Гц; `yaw_lpf_hz=100`; dynamic LPF default; D_MIN LPF 35…85 Гц; RC smoothing
  auto (factor 30), feedforward smooth 25 %/jitter 7/boost 15/max-rate 90 %.
- **Прочее:** iterm relax RP (setpoint, 15 Гц), TPA D 65 %/1350 мкс (+low 20 %/1050 мкс),
  anti-gravity on (gain 80, cutoff 5 Гц, P 100), airmode-off mix scaling default;
  `pidSumLimit=500`, `pidSumLimitYaw=400`, `itermLimit=400`, `itermWindup=85 %`;
  mincheck 1050, minthrottle 1070, maxthrottle 2000, mincommand 1000, idle 0.070,
  range 0.930, RC center 1500, `rc_deadband_us=2` (±2 мкс, T-128), CRSF 250 Гц.

### Санкционированные отклонения от буквальных дефолтов BF 4.5.1 (сводно, см. ADR-040)

- `rc_deadband_us=2` вместо 0 (компенсация 11-битного CRSF квантования, T-128).
- `rate_limit` 2000 → 1998 dps при записи в PG BF (CLI-максимум, T-131).
- Моторный выход: точный float в `host_motor_float[]` + целочисленный PWM с усечением;
  допуск 1 мкс (T-131), суммарная проверка газ→мотор ≤3 мкс.
- `yaw pid_i[2]=20` вместо 80 (T-146) и `damp_yaw=2·ratio` вместо 8·ratio 1/с у yaw
  (roll/pitch — 8·ratio 1/с); причина — T-146/ADR-039.
- Для паритета Acro: в BF air mode off тестовым хуком (патч 0032), anti-taz off в
  desktop/host-профиле BF (`runaway_takeoff_prevention=0`, патч 0033); `cfg.tune=0`;
  в тестах чистый сенсор (`FC_GYRO_IDEAL`+`FC_IMU_EXTERNAL`); в игре — реалистичный
  `FC_GYRO_ICM42688P`+`FC_IMU_INTERNAL` с калибровкой при ARM (T-126).
- `FC_PARITY_YAW_LIMIT_RPS/DPS` = 3.6 рад/с (206.26481 dps) — **только порог требования
  Level A** (PO T-133), не production-ограничение; выше порога проверяются нормальные
  рейты/устойчивость/затухание, потолки CR/BF не выравниваются.

### Принятое определение паритета (итог T-125…T-146)

- Бит-в-бит паритет недостижим; принят **практический паритет по общему профилю**:
  одинаковые входы/конфиг/физика и допуски Level A/B (ADR-040, research/08 §5.3 и
  уточнения PO T-133): Acro — основной режим; знаки совпадают всегда; steady/mean ≤2 %
  или ≤0.02 рад/с; overshoot ≤5 п.п.; rise/лаг ≤5 мс; rms/cross ≤2 % (yaw `|want|>0.1`
  — относительный rms и `rms≤0.10·|mean|`); settle time после release roll/pitch ≤0.25 с,
  yaw ≤1.5 с; угол ≤2–3°; на земле 10 с `|roll|,|pitch|≤0.05°`; hover-hold |Δ|≤3 мкс;
  Level B: Δpos за 1 с ≤0.1 м, угол на длинном манёвре ≤5°.
- Итог компаратора (T-135): full 58 сценариев — 560 PASS, Level A 0 / Level B 0; fast
  16 — 133 PASS, 0/0 в обе стороны; `flight_control_e2e` 215/0 в CR и BF.
- **T-134 (дефолты приложения/сценариев):** `MT_SIM_FC_HOVER_THROTTLE_US=1242`,
  таймлайн `MT_SIM_FC_SCEN_ARM_TICKS=5200` / `_THROTTLE_TICKS=5800`, `tune=0`,
  ICM42688P + `FC_IMU_INTERNAL`, CRSF 250 Гц/16 для CR и BF; проверочные сценарии
  центрированы (демо-стики — `--demo-sticks`). Hover-hold parity 1234/1235 мкс —
  результат теста, а не дефолт приложения.
- **T-144/T-145 (границы):** калибровка HID по устройствам (`settings_calibration.json`
  v2), блокировка неоткалиброванного физического пульта и HID hot plug/безопасное
  состояние — app/HID/UI; профиль FC, физика и golden/хеши не менялись. Исключения
  калибровки: клавиатура, виртуальный/REPLAY, WebHID/Gamepad, тестовый/синтетический ввод;
  одинаковые пульты без уникального serial делят запись (`shared=true`).

### Итоговые golden/fixtures (T-135, без перегенерации)

- `hover` `0x195ddfcff020b547`, `step` `0xd4bd77b9bbf625f1`, `hover_fc`
  `0x3aa251d1f7b2bc05`, `hover_bf` `0x1de1f2f6b52d129d`; `free_fall`
  `0x467187f2a9315499`, `terminal` `0x827490f4ed74694c`, `crash` `0x5e795a66d27d90e8`.
- Fixture `tests/fixtures/bf_configurator_e2e_transcript.hex` — LF SHA-256
  `67073ac319d098adc90445bca75f48507c38881522abe776fa30dc7df5009254` (T-146, yaw I=20);
  `fc_sitl_bf_msp` 158/0; повторная `--emit`-эмиссия совпадает после нормализации CRLF.
- Гейты T-135 (Windows, clang-cl 20.1.8 + lld-link): cleanroom (SDL3) `ctest -LE slow`
  66 (65 PASS + 1 SKIP), slow 4 (3 PASS + 1 SKIP), `mt_app_gl_smoke` PASS; betaflight
  (headless) `ctest -LE "slow|level"` 72 (70 PASS + 2 SKIP), `flight_control_parity`
  58/199 0 fails, `det_hover_bf` PASS; компаратор CR↔BF full 560 PASS (0/0), fast 133 PASS
  (0/0); `fc_sitl_bf_msp` 158/0, `fc_sitl_bf_smoke` 205/0; `run_determinism`
  `hover_fc`/`hover_bf` OK (4801 хеш); `check_deps` (14), `check_flags` (32 CR / 141 BF),
  `check_symbols` (9/77 723 CR, 10/146 249 BF), `check_mojibake` (706), `py_compile`,
  `git diff --check` PASS. CI в GitHub не проверялся по указанию PO (один прогон после
  T-144/T-145/T-135). Подробности — `docs/handoff/fc_sitl.md`, раздел T-135.
