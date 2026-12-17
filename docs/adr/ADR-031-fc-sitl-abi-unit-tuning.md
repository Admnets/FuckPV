# ADR-031 — fc_sitl ABI v3: единицы `loop_rate_hz` и опциональная настройка контура cleanroom

**Дата:** 2026-12-17. **Статус:** принято оркестратором (закрытие техдолга перед Stage 4).

## Контекст
Два открытых вопроса по `fc_sitl.h`:
1. **D-07 / T-003:** в замороженном `fc_config` нет полей PID-гейнов и частот фильтров —
   cleanroom-бэкенд использует захардкоженные константы (`FC_GYRO_LPF_HZ=200`,
   `FC_GYRO_LPF_Q=0.7071`, `FC_DTERM_LPF_HZ=100`, `kp={0.08,0.08,0.12}`,
   `ki={0.20,0.20,0.30}`, `kd={0.0008,0.0008,0.0005}`, `kff={0.03,0.03,0.02}`), а расширение
   контракта требует ADR.
2. **AUDIT-006 A-008:** `fc_outputs.loop_rate_hz` — `uint8_t`, фактически хранит кГц (2/4/8),
   тогда как `fc_config.loop_rate_hz` и `fc_stats.loop_rate_hz` — Гц (2000/4000/8000);
   комментарий в заголовке отсутствовал, что давало двусмысленность.

## Решение (append-only, `FC_SITL_ABI_VERSION 2 -> 3`)
1. **Единицы `loop_rate_hz`:**
   - `fc_config.loop_rate_hz` — Гц (2000/4000/8000, `fc_loop_rate`);
   - `fc_outputs.loop_rate_hz` — кГц (2/4/8), т.к. поле `uint8_t`;
   - `fc_stats.loop_rate_hz` — Гц (uint16_t).
   Комментарии в `fc_sitl.h` уточнены; типы/раскладка полей не меняются; семантика
   существующего кода подтверждена (cleanroom `out = cfg/1000`, betaflight `out = cfg/1000`).
2. **`fc_tune_params` (append-only в конец `fc_config`):**
   ```c
   typedef struct {
       float pid_kp[3], pid_ki[3], pid_kd[3], pid_kff[3]; /* оси: roll,pitch,yaw */
       float gyro_lpf_hz, gyro_lpf_q, dterm_lpf_hz, reserved;
   } fc_tune_params;
   ```
   - Нулевое поле = значение по умолчанию (текущие константы профиля); ненулевое — переопределяет
     соответствующий гейн/частоту cleanroom-бэкенда. Поля валидируются (`>0`, конечные, разумные
     верхние границы; `fc_validate_config` возвращает -1/`MT_ERR_CONFIG`).
   - **Betaflight-бэкенд** `tune` игнорирует: PID/фильтры задаются реальной конфигурацией
     Betaflight 4.5.1 (host-HAL; yaw P/I=20 по ADR-026). Это явно документировано в
     `fc_sitl.h`.
   - `fc_state_hash` не меняется: при нулевом `tune` поведение идентично (golden `hover_fc`
     и `hover_bf` должны совпасть бит-в-бит). Ненулевые поля в хеш не входят (это конфигурация,
     а поведение отражается в состоянии).
3. **Версия ABI:** `FC_SITL_ABI_VERSION` 2 -> 3; `fc_abi_version()` возвращает 3. Все тесты
   используют макрос, копии конфигов в тестах/`mt_sim` получают нулевой `tune` (memset/
   `mt_sim_fc_default_config` — проверить и дополнить). `fc_cleanroom`, `fc_betaflight`,
   `fc_stub` компилируются без изменения типа `fc_config`.
4. **`mt_api_version_string()`** — см. ADR-030 §6.

## Влияние
- Append-only: новые 13 `float` в конец `fc_config` (52 Б); существующие поля не затронуты.
- `hover_fc`/`hover_bf` golden-хеши не должны измениться (нулевой `tune` = прежние константы);
  прогон детерминизма обязателен.
- Реализация: Dev-C — `src/fc_sitl/fc_cleanroom.c` (чтение `tune`, валидация), проверка
  `fc_betaflight.c`/`fc_stub.c`, `src/app/mt_sim_fc.c` (нулевой `tune`), тесты cleanroom и
  `fc_sitl_unit` (T-062). Документация — `docs/handoff/fc_sitl.md`, `docs/perf/fc_sitl.md`.
- Гейты: cleanroom/stub/betaflight ctest, `check_deps/check_flags/check_symbols`,
  determinism 6/6 + `hover_fc`/`hover_bf`.

## Открытые вопросы
- Тюнинг через UI — вне MVP (PRODUCT_DECISIONS §2: «Без тюнинга и сбо…»); поля ABI нужны для
  тестов/калибровки и будущего гаража (пост-MVP).
- Betaflight-бэкенд не маппит `tune` в BF `pidProfile` — отдельный ADR при появлении
  требования; сейчас игнорирование явно документировано.
