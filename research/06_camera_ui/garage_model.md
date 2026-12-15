# garage_model.md — модель сборки дрона (Agent 06B)

Модуль `ui_layer`, подсистема GARAGE.  Описывает модель, из которой UI показывает метрики
(масса, тяга, T/W, hover, время полёта) и проверки совместимости; источник истины в полёте —
`core_physics` (cp_desc строится из той же сборки через `ui_garage_to_cp_desc`).  Цифры —
для сборки **5" 6S freestyle** (Apex 5" True X / 2306-1750KV / 51466 / 6S 1300 100C / ESC
45A / Caddx 1080p / VTX 500 мВт), считаются и в `ui_screens.md`.

Единицы: основная масса — граммы (UI), формулы — SI (кг, м, с, Н).  Всё в `float32`;
детерминированная математика без libm (только `+,-,*,/,sqrtf` — `mt_rsqrt` для корня).

## 1. Компоненты и идентификация

| Часть | Поля (`ui_part_*`) | Единицы |
|---|---|---|
| Рама | `size_in` (класс), `max_prop_in`, `mass_g`, `mount_mm_x10` (крепёж FC), `stack_mm_x10`, `arm_count` | г, дюймы, мм×10 |
| Мотор | `kv`, `r_phase_ohm`, `l_phase_h`, `mass_g`, `max_current_a`, `max_power_w`, `i0_a` (ток ХХ при 6S), `peak_eff_pct`, `r_th_k_per_w`, `pole_pairs`, `max_cells`, `stator_mm` | — |
| Проп | `diameter_in`, `pitch_in`, `mass_g`, `ct_static`, `cp_static`, `blades` | дюймы, г, — |
| АКБ | `chemistry`, `cells_series` (S), `cells_parallel` (P), `cap_mah` (на P-группу), `c_rate_max`, `c_rate_burst`, `mass_g`, `r_pack_mohm`, `r_th_cell_k_per_w` | мАч, C, г, мОм |
| ESC | `max_cells`, `continuous_a`, `burst_a`, `mass_g`, `mount_mm_x10` (стек) | А, г |
| Камера | `mass_g` | г |
| VTX | `power_mw`, `min_cells`, `max_cells`, `mass_g` | мВт, г |
| Антенна | `gain_dbi`, `mass_g` | дБи, г |

Каталог деталей — read-only (`ui_parts_catalog`, владелец mt_app). Сборка — индексы в
каталог (`ui_garage_assembly`, `UI_PART_NONE = 0xFFFF` = не выбрано). Пресет — строковые
`id` (`ui_drone_preset`, схема `drone_preset.schema.json`); `ui_garage_resolve`/
`ui_garage_from_preset` переводят в обе стороны.

## 2. Масса

```
m_comps = m_frame + 4·m_motor + 4·m_prop + m_esc + m_cam + m_vtx + m_ant     [г]
m_hw    = max(10, 0.12 · m_comps)      // стяжки, проводка, RX, зуммер, крепёж АКБ
m_dry   = m_comps + m_hw
m_auw   = m_dry + m_batt
```

Пример: `m_comps = 118+128+16.4+12+8+8+4 = 294.4`; `m_hw = 35.3`; `m_dry = 329.7`; `m_auw = 534.7 г`.

Для `cp_desc` (`ui_garage_to_cp_desc`):
- `arm_len_m = 0.5 · size_in · 0.0254` — плечо от центра к мотору (диагональ колеи пополам).
  Для 5" — `0.0635 м`.
- моменты инерции: `Ixx = Iyy ≈ m_auw·(L²+H²)/12`, `Izz ≈ m_auw·L²/8`, `L = size_in·0.0254`,
  `H = stack_mm/1000`.  Грубая оценка: заменяется калиброванными значениями в cp_desc при
  необходимости; UI их не показывает.
- `spin_dirs = {+1, −1, +1, −1}` (FR, RL, FL, RR — Betaflight); `battery_cells = S`.

## 3. Тяга, питание, время полёта

Напряжения по химии (на ячейку): LiPo `V_full=4.2, V_nom=3.7`; LiHV `4.35/3.8`;
Li-Ion `4.2/3.6`.

```
V_full = S·V_full_cell;  V_nom = S·V_nom_cell

// обороты на 100 % газе у свежей АКБ (статика): k_load=0.66 эмпирич. под проп-пресеты
n_max  = kv · V_full · k_load            // об/мин; n = n_max/60, об/с
T_max  = C_T · ρ · n² · D⁴               // Н на мотор, статика, ρ=1.225, D в м
P_shaft= C_P · ρ · n³ · D⁵               // Вт на валу, статика
P_in   = P_shaft / (η · 1e-2)           // подводимая, η=peak_eff_pct
I_peak_m = P_in / V_full + i0           // ток одного мотора (несколько итераций сага ниже)
```

Саг напряжения уточняется 2 фиксированными итерациями (детерминизм, одинаковый порядок):
```
V = V_full;  I = P_in/V + i0
I = P_in/(V_full − I·R_pack_batt) + i0     // одна итерация, R_pack в Ом
```
`R_pack_batt = S·(r_pack_mohm·1e-3)`.

Тяга и габариты (Σ по 4 моторам, g=9.80665):
```
thrust_total_N  = 4·T_max
thrust_total_kgf= thrust_total_N / g
T_W             = thrust_total_kgf / (m_auw·1e-3)
tau_hover       = sqrt(1 / T_W)                          // газ висения (фракция макс. тяги)
hover_throttle  = tau_hover                              // без idle/мёртвой зоны
```

Ток и время (ток меняется как `n³`, `I(τ) = i0 + (I_peak_m − i0)·τ³` на мотор, Σ4):
```
I_hover = 4·( i0 + (I_peak_m − i0)·tau_hover³ )
I_mix   = 4·( i0 + (I_peak_m − i0)·0.55³ )      // профиль фристайл, средний газ 55 %
t_hover_min = 60·cap_ah / I_hover
t_mix_min   = 60·cap_ah / I_mix
```
`cap_ah = cap_mah·1e-3 · cells_parallel`.

Оценки пиковой мощности и нагрузки:
```
P_in_total  = 4·P_in                       // Вт, 100 % газ
disk_loading= m_auw / (4·π·(D/2)²)         // г/см² (приводится ×1e-3/1e4 правильно)
tip_speed   = π·D·n                        // м/с на статике
```

**Пример (5" 6S, расчёт):** `n_rpm=29106`, `T_max=14.77 Н (1.506 кгс)`, `T_W=4·1.506/0.5347=11.3`,
`tau_hover=0.298`, `I_peak_m=32.5 А → Σ130 А`, `I_hover=8.9 А → 8.8 мин`, `I_mix=26.3 А → 3.0 мин`,
`P_shaft=627 Вт/мотор`, `P_in=784 Вт/мотор`, `disk=1.01 г/см²`, `tip=197 м/с`.  КПД на пике 80 %
(`peak_eff_pct`).

Ограничение честности: статические C_T/C_P — коэффициенты **при J=0** из проп-пресета;
полная полиномиальная кривая `c_t[16]/c_q[16]` поставляется в `cp_desc` из presets
`core_powertrain` (Agent 03).  `ui_garage_to_cp_desc` заполняет `c_t[0]=ct_static`,
`c_q[0]=cp_static` и помечает в комментарии «J-независимая грубая модель для превью» —
числа точны в статике (висение, пик), при пролёте зависят от уровня.  Погрешность против
стенда +12–15 % (по данным Agent 03).

## 4. Проверки совместимости

Список проблем `ui_garage_report` (до 16), каждый с `severity` (OK/WARN/ERROR), значением,
порогом, битовой маской `UI_REF_*` для подсветки поля и запасом `margin_pct`.
`can_fly = (нет ни одного ERROR)`.  Константы порогов:

```
TW_ERR=1.8, TW_WARN=2.5
MOTOR_LIMIT_E=25% (ошибка), MOTOR_LIMIT_W=+0% (warning) vs max_power_w
CRATE_ERR = c_rate_burst, CRATE_WARN = 0.8·c_rate_max
ESC_ERR = burst_a, ESC_WARN = continuous_a, ESC_HARD = 1.2·continuous_a
TEMP_MOTOR_WARN=110 C (обмотка), TEMP_CELL_WARN=55 C
DISK_WARN=1.2 г/см², TIP_WARN=220 м/с, FLIGHT_SHORT_WARN=1.5 мин
AUW_LIMIT = 130 г на дюйм размера рамы
```

Тепловая оценка (стационар, устойчивый полёт при `I_sus=I_mix/4` на мотор и `I_total=I_mix`):
```
motor:  P_loss = 1.5·I_sus²·R_phase      // R_phase в Ом, три фазы
        T_motor = 25 + P_loss · r_th_k_per_w
pack:   P_cell = (I_total²·r_pack_mohm·1e-3)/S
        T_cell = 25 + P_cell · r_th_cell_k_per_w   // по одной типовой ячейке
```

### Таблица проверок

| Код | Severity | Условие ERROR | Условие WARN | `UI_REF_*` | Сообщение (ключ) |
|---|---|---|---|---|---|
| `PART_MISSING` | ERROR | обязательная часть = `UI_PART_NONE` | — | все | `chk.part_missing` |
| `FRAME_PROP_FIT` | ERROR | `prop.diameter_in > frame.max_prop_in` | > −0.05" | FRAME, PROP | `chk.prop_fit` |
| `MOUNT_MISMATCH` | ERROR | `frame.mount_mm != esc.mount_mm` | — | FRAME, ESC | `chk.mount` |
| `ESC_VOLTAGE` | ERROR | `S > esc.max_cells` | — | ESC | `chk.esc_v` |
| `MOTOR_VOLTAGE` | ERROR | `S > motor.max_cells` или `kv·V_full > 30000 об/мин` | `> 28000` | MOTOR | `chk.motor_v` |
| `BATTERY_CRATE` | ERROR | `I_peak_total > c_rate_burst·cap_ah` | `> 0.8·c_rate_max·cap_ah` | BATTERY | `chk.crate` |
| `ESC_CURRENT` | ERROR | `I_peak_m > 1.2·continuous_a` | `> continuous_a` | ESC, MOTOR | `chk.esc_i` |
| `PROP_MOTOR_LOAD` | ERROR | `P_in_total/4 > 1.25·motor.max_power_w` | `> max_power_w` | MOTOR, PROP | `chk.pload` |
| `TW_MIN` | ERROR | `T_W < 1.8` | — | MOTOR | `chk.tw` |
| `VTX_CELLS` | ERROR | `S<min_cells` или `S>max_cells` | — | VTX | `chk.vtx` |
| `MOTOR_TEMP` | WARN | — | `T_motor > 110 C` | MOTOR | `chk.temp` |
| `BATTERY_TEMP` | WARN | — | `T_cell > 55 C` | BATTERY | `chk.btemp` |
| `CRATE_MARGIN` | WARN | — | `I_peak_total > 0.8·c_rate_max·cap_ah` | BATTERY | `chk.crate` |
| `DISK_LOADING` | WARN | — | `disk > 1.2 г/см²` | FRAME, PROP | `chk.disk` |
| `PROP_TIP_MACH` | WARN | — | `tip > 220 м/с` | PROP, MOTOR | `chk.tip` |
| `FLIGHT_SHORT` | WARN | — | `t_mix < 1.5 мин` | BATTERY | `chk.short` |
| `TW_LOW` | WARN | — | `1.8 ≤ T_W < 2.5` | MOTOR | `chk.tw` |
| `IO_OVERHEAD` | WARN | — | `m_auw > 130·size_in` г | FRAME | `chk.weight` |

«ERROR» блокирует кнопку «Летать» (серый + `garage.no_fly` с причиной); «WARN» допустим,
подсвечивается жёлтым рядом с запасом.  `margin_pct = clamp(100·(limit−value)/limit, −999, 999)`
(знак правится по знаку сравнения, чтобы всегда «запас до предела положителен»).

**Пример:** у 5" 6S — `can_fly=1`, 2 warning: `CRATE_MARGIN` (`130 А > 0.8·130=104 А`) и
`PROP_MOTOR_LOAD` (`784 Вт > 700 Вт`).  Errors нет (пик 130 < burst 195; 32.5 А/мотор < 45;
`S=6 ≤ esc.max_cells`).

## 5. «Сводка» и вывод в cp_desc

Порядок `ui_garage_eval` фиксирован: масса → напряжение → тяга → ток → время → температуры →
проверки.  Все значения в итог пишутся в `ui_garage_metrics`; проверки в `ui_garage_report`.
Метрики показываются вкладкой «Сводка» и компактной плашкой в MAIN/LEVELS.

`ui_garage_to_cp_desc` возвращает `UI_ERR_INVALID` с сообщением, если `can_fly == 0`
(нельзя летать на сломанной сборке); иначе заполняет `cp_desc` из той же формулы:
`dry_mass_kg = m_dry·1e-3`, `battery_cells = S`, `kv`, `r_phase_ohm`, `l_phase_h`,
`motor_mass_kg`, `k_t_thermal` (из presets), `dia_in, pitch_in`, `cd0`, `c_t/c_q`
(константы + пометка), `drag_area`, `body_inertia`, `propwash_gain`, `ground_effect_h`,
`wind`, `gravity=9.80665`.  Опциональные hydra-филды (spin, inertia) — см. `core_physics.h`.

## 6. JSON-схема пресета

Формат: `drone_preset.schema.json` (JSON Schema 2020-12), `format_version = 1`.
Пресет — только ссылки на строковые `id` деталей из каталога `assets/garage/*.json`
(+ `level_hint`, `flags`, имя).  Сам каталог деталей описывается отдельными схемами
`core_powertrain` (`motor/prop/battery-preset-v2`) — его численные поля берутся оттуда
(Agent 03).  Валидатор в CI применяет обе схемы и проверяет, что каждый `id` существует.

Проверки пресета на уровне AI: `ui_preset_parse_json`/`ui_preset_write_json` — минимальный
парсер (без зависимости от каталога), используемый для «Сохранить/Удалить» в гараже и для
`presets/drone/*.json`.

## 7. Тесты

1. `garage_eval` на эталонной сборке 5" 6S = золотые числа: `T_W`, `hover_throttle`,
   `I_peak`, `t_hover`, `t_mix`, `margin*`.
2. Каждая из 18 проверок: намеренно сломать сборку (проп больше рамы, S > ESC, занизить
   C-rate, завысить массу) — ожидаемый severity и `can_fly`.
3. `ui_garage_to_cp_desc` ↔ `cp_validate`: cp_desc валиден, масса/`battery_cells`/`r_phase`
   совпадают с источником.
4. Детерминизм: `ui_garage_eval` дважды на любом входе → идентичный `ui_build_hash`-участок
   (метрики — чистая функция).
5. Пресет-круг: `preset → from_preset → to_preset` строковые id теряются? нет — совпадают.

## 8. Источники

- `core_powertrain` (Agent 03): пресеты `motor_2306_1750` (kv 1750, R 0.075 Ом, i0 1.4 А при
  6S, peak_eff 80 %), `prop_51466` (C_T=0.182, C_P=0.123, D=0.12954 м), `battery_lipo_6s_1300`
  (S=6, 1.3 А·ч, 100C/150C, 205 г, r_pack 30 мОм).  Непроверено: тепловые коэффициенты
  мотора/ячейки у нас принимаются 2.2 и 1.2 К/Вт — подлежат уточнению стендом.
- CONSTRAINTS.md §3 (SI, FRD), §8 (русский/EN).