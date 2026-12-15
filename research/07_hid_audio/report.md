# Agent 07 — Low-Latency HID & Procedural Audio: отчёт

Владелец: Agent 07. Поставка: `mt_api_platform_hid.h`, `mt_api_audio_synth.h`, `hid_design.md`,
`audio_design.md`, `presets/input_profile_elrs.json`, `report.md`.
Соответствие: CONSTRAINTS (C6, C7, C8, R15, §2, §5, §6), INTERFACES_BASELINE §6, §8.

## 1. Решение

### 1.A HID-ввод

| Критерий | Значение | Вердикт |
|---|---|---|
| Desktop-бэкенд (Win/Linux) | HIDAPI из состава SDL3 3.4.22 (`SDL_hidapi.h`): свой поток, `SDL_hid_read_timeout(..., 1 мс)` | принято |
| Web-бэкенд | WebHID (Chromium 89+, user gesture) → Gamepad API → клавиатура | принято |
| Fallback desktop | `SDL_Joystick` для XInput/BLE-геймпадов (не для ELRS: частота 60 Гц) | принято как fallback |
| Частота опроса | 1000 Гц (USB FS, bInterval=1 мс) | принято |
| Передача в sim | SPSC-кольцо 32 × `hid_raw_sample` (64 Б); `hid_tick_begin(T)` — ровно 1 сэмпл на тик | принято |
| Политика | ZOH; ≤1 сэмпл/тик; при k≥2 — самый свежий, старые отбрасываются; таймаут 50 мс → failsafe | принято |
| Детерминизм | LIVE недетерминирован по приходу; реплей пишет tick-stamped поток `(tick, seq, ch, switches, connected)` | принято (R15) |
| Калибровка | split-scale min/center/max → invert → deadband → expo → rate → trim; свитчи 2/3-поз.; JSON-профили | принято |
| Задержка до FC | ~0.77 мс типично, ~2.0 мс худший случай (оценка) при бюджете 4 мс | принято |
| Размер | 0 новых зависимостей (SDL3 уже в стеке), ~+60–80 КБ кода (оценка) | принято (C6) |

### 1.B Процедурный аудио-синтезатор

| Критерий | Значение | Вердикт |
|---|---|---|
| Формат | 48 кГц, float32, моно/стерео, блок 256 фреймов (5.33 мс) / 512 (Low) | принято |
| Передача телеметрии | seqlock-снапшот последнего значения (sim → audio) + SPSC-кольцо ударов (16) | принято |
| Голоса | 4 ротора, ветер (L/R), prop-wash, свист, 6 мод рамы, скрейп, удары, бипер | принято |
| Тон мотора | `f_m=rpm/60`, `f_e=f_m·p`, `f_bp=f_m·B`; PolyBLEP-пила на `f_bp` + аддитивные партиалы | принято |
| ESC PWM | аналитический свёрнутый тон `f_esc = abs(round(f_pwm/f_e)·f_e − f_pwm)`, веса 24/48/96 кГц = 1.0/0.6/0.3 | принято |
| Антиалиасинг | PolyBLEP (−40…−50 дБ, оценка) + пропуск партиалов выше 0.45·Fs | принято |
| Шум/свист | xorshift32 → розовый (Kellet 3-пол.) → LP/BPF; свист SVF Q=18 от `v_tip` | принято |
| Рама | 6 мод (118…1040 Гц, Q 12–18), квадратичная нелинейность для интермодуляции | принято |
| Без сэмплов | таблица синусов 1025 float (4.1 КБ) генерируется в `as_init` через `mt_sin` | принято (C6) |
| Стоимость | ~385 оп/фрейм Medium → ~18.5 млн оп/с → 1.5–2.5 % CPU (2.4 ГГц, оценка) | принято (<3–5 %) |
| Лимитер | мягкий tanh-Паде от `0.75·ceiling`, ceiling 0.89 (−1 dBFS), `peak_abs ≤ 0.89` | принято |

## 2. Альтернативы

### 2.A HID-бэкенды

| Вариант | Частота/задержка | Размер/лицензия | WASM | Итог |
|---|---|---|---|---|
| SDL3 HIDAPI (выбран desktop) | 1000 Гц; 0.2–0.8 мс до приложения | 0 новых зависимостей; zlib + BSD-3-Clause (код hidapi в SDL3); ~60–80 КБ | нет (замена — WebHID) | **выбран** |
| Отдельный hidapi 0.14/0.15 | 1000 Гц; 0.2–0.8 мс | +50–70 КБ, на Linux libudev/libusb; BSD-3-Clause или GPL-3.0 | нет | отклонён: дублирует встроенный |
| SDL3 Joystick/Gamepad | event pump/rAF: 16.7 мс @60 Гц | 0 КБ | да (Gamepad API) | только fallback (XInput/BLE) |
| Win32 HID (SetupAPI/HidD) | 1000 Гц; 0.1–0.5 мс, overlapped ReadFile | 0 КБ, WinAPI | нет | отклонён: дубль hidapi; резерв для `HidP_GetTsData` |
| Linux hidraw/evdev | hidraw 1 мс; evdev даёт метку ядра `input_event.time` | 0 КБ, udev-правила | нет | отклонён как основной (hidraw уже внутри SDL3) |
| WebHID (выбран web) | доставка задачей main-thread; 4–17 мс (rAF) | 0 КБ, Chromium-only | да | **выбран web** |
| Gamepad API | rAF 60–240 Гц: 4.2–16.7 мс | 0 КБ, все браузеры, deadzone браузера | да | fallback web |
| Клавиатура | шаг тика; slew 4/с, детерминировано | 0 КБ | да | последний fallback |

Числа: USB Full-Speed HID interrupt endpoint имеет bInterval в миллисекундах (мин. 1 мс) → потолок 1000 отчётов/с.
16.7 мс у SDL Joystick/Gamepad в 4× хуже бюджета C7 (4 мс), поэтому они не основной путь. WebHID требует
secure context и `navigator.hid.requestDevice()` из user gesture; разрешение сохраняется за origin.

### 2.B Аудио-подходы

| Вариант | Качество/управляемость | Стоимость | Размер | Итог |
|---|---|---|---|---|
| Процедурный синтез (выбран) | все параметры от телеметрии (rpm/cmd/airspeed/contact), детерминирован | 1.5–2.5 % CPU Medium (оценка) | ~10–15 КБ кода | **выбран** |
| Сэмплы (WAV/ADPCM) + пич-шифт | артефакты пич-шифта, зависимость от громкости/нагрузки, лицензии записей | ~1 % CPU | 5–20 МБ (C6) | отклонён: C6 и отсутствие данных |
| Запись реального дрона (референс) | не масштабируется по rpm/нагрузке | — | — | только для калибровки на слух |

## 3. Архитектура модуля

```mermaid
flowchart TB
  subgraph HID["platform_hid (singleton, desktop: 1 поток опроса)"]
    TX["EdgeTX/ELRS USB Joystick<br/>HID Gamepad 19 B, 1 кГц"] --> RD["poll thread<br/>SDL_hid_read_timeout(1)"]
    RD --> PR["parse_report(layout)"] --> Q[("SPSC 32×64 B")]
    Q --> TM["hid_tick_begin(T)<br/>ZOH / coalesce / failsafe"] --> RC["hid_to_rc -> mt_rc_frame"]
    PFJ["JSON профиль (presets/)"] --> TM
    WEB["WebHID / Gamepad / Keyboard (JS)"] --> Q
  end
  subgraph APP["mt_app (sim-поток)"]
    TICK["tick T (8 кГц)"] --> TM
    RC --> FCRC["fc_set_rc(); fc_step()"]
    TM --> LOG["replay logger: (tick, seq, ch, sw, conn)"]
    LOG --> RPL["replay: hid_replay_push()"]
  end
  subgraph AUD["audio_synth (singleton)"]
    SNAP[("seqlock snapshot<br/>as_telemetry 96 B")] --> BLK["block control 187.5 Гц<br/>smoothing + коэффициенты"]
    IR[("impact ring 16")] --> BLK
    BLK --> VOX["4 ротора · ветер · свист · prop-wash<br/>6 мод рамы · скрейп · бипер"]
    VOX --> MIX["DC-block · soft limiter · master"] --> OUT["as_render -> mt_audio_device"]
    MIX --> MIC[("mic ring 65536")]
  end
  FCRC --> SIM["cp_state / fc_outputs"]
  SIM -->|as_push_telemetry| SNAP
  SIM -->|as_push_impact| IR
```

Контракты: `platform_hid` ← только `mt_types.h` (+ SDL3/JS в .c); `audio_synth` ← `mt_types.h` +
`core_math` (`mt_sin/mt_cos/mt_exp` на блоке и в `as_init`); `render/ui` ввода-звука не касаются.
Никаких колбэков из audio/render в sim. Потоки: poll (HID), sim, audio, main (UI/JSON) — обмен только
через SPSC/seqlock/атомарные скаляры.

## 4. API-контракт

Полные заголовки: `mt_api_platform_hid.h` (≈450 строк) и `mt_api_audio_synth.h` (≈250 строк) — поставляются
отдельными файлами (проверены `gcc -std=c17 -Wall -Wextra -Werror -pedantic`); ниже сводка
владения/потоков/ошибок. Все функции — C ABI, `thread:/owns:/deterministic:` в комментариях заголовков.

### 4.A `platform_hid.h`

| Функция | Поток | Владение / эффект | Ошибки |
|---|---|---|---|
| `hid_init` / `hid_shutdown` | main | синглтон, поток опроса; join при shutdown | <0 при OOM/ошибке бэкенда |
| `hid_enumerate(out, cap)` | main | снимок устройств для `hid_open` | <0; `out` обрезается по cap |
| `hid_open(device_id, cfg)` | main | открывает устройство, стартует поток | <0: не найдено/занято/очередь |
| `hid_close()` | main | стоп потока; очередь сохраняется | <0 если не открыто |
| `hid_poll(out, cap)` | sim/main (1 потребитель) | drain SPSC + профиль (совместимость §6) | 0..cap; не сочетать с `hid_tick_begin` |
| `hid_apply_profile(p, raw, out_ch)` | any | чистая: split-scale→invert→deadband→expo→rate→trim→aux | — (NaN→clamp 0) |
| `hid_eval_switches(p, axes, buttons)` | any | чистая: позиции свитчей 2 бита/свитч | — |
| `hid_set_profile` / `hid_get_profile` | sim/main / any | копия профиля; вход в конфиг реплея | <0 при невалидном профиле |
| `hid_profile_from_json` | main | парсинг JSON схемы v1, валидация диапазонов | <0 + текст в `err` |
| `hid_tick_begin(T, out)` | sim (1 раз/тик) | ZOH/coalesce/failsafe; заполняет `mt_input_tick_sample` | <0 только при NULL; 0 аллокаций |
| `hid_to_rc(s, out)` | any | чистая: AETR→`rc_us[Roll,Pitch,Yaw,Throttle,Aux1..12]` | — |
| `hid_poll_raw` / `hid_calibration_*` | sim/main | экран калибровки: min/max/center → профиль | <0 если калибровка неполная |
| `hid_replay_begin/push/end` | sim/main | буфер 64 записи; тики строго возрастают | <0 при переполнении/непорядке |
| `hid_inject_sample` / `hid_request_device` | producer / main | web-глю, тесты; запрос WebHID (user gesture) | <0 при полной очереди / недоступно |
| `hid_get_status` / `hid_reset_stats` | any / main | снимок счётчиков/гистограмм, event_flags сбрасываются | — |

### 4.B `audio_synth.h`

| Функция | Поток | Владение / эффект | Ошибки |
|---|---|---|---|
| `as_init(cfg, sample_rate, max_voices)` | main | синглтон, таблица синусов (mt_sin), PRNG-сиды | `MT_ERR_*`; аргументы ≠0 перекрывают cfg |
| `as_shutdown()` | main | освобождение | — |
| `as_set_drone_desc(d)` | main | двойной буфер, применяется на границе блока | <0: частоты ≥0.45·Fs, Q вне 1..64 |
| `as_push_telemetry(t)` | sim | seqlock write 96 Б, ~40 нс, без блокировок | — |
| `as_push_impact(ev)` | sim | SPSC 16; при полном — дроп нового | — (счётчик `dropped_impacts`) |
| `as_render(out, frames, ch)` | audio | читает снапшот/кольцо, пишет out; 0 аллокаций, без libm | — |
| `as_set_master_gain` / `as_set_muted` / `as_reset` | any | атомарные флаги, применяются на границе блока | — |
| `as_trigger_beeper(f, ms)` | sim/main | SPSC команд (8), монофонический голос | — |
| `as_peek_telemetry` / `as_get_stats` | any | согласованная копия / статистика | 1/0 для peek |
| `as_mic_enable/disable/read` | main / any | post-limiter кольцо 65536 фреймов | `MT_ERR_CONFIG` при несовпадении Fs |

**Отклонения/уточнения от baseline** (все — append-only, базовые имена и семантика сохранены):
1. `hid_profile`, `hid_device_config`, `as_config`, `as_stats`, `as_telemetry` расширены полями в конец;
   `struct_size`/`format_version` добавлены для ABI-эволюции. Префиксы полей совпадают с эскизами Agent 01
   (`api_contracts.md` §11, §13).
2. `hid_profile.min/max/center` в памяти — в нормированных единицах оси −1..+1 (JSON — в raw counts, перевод
   в `hid_profile_from_json`/`hid_calibration_finish`); причина — `hid_apply_profile` работает с нормированным
   входом `mt_input_sample.ch`.
3. `mt_input_sample.switches` уточнён: 2 бита на свитч, позиция 0..2 (16 свитчей). `mt_rc_frame` побайтово
   совпадает с `fc_rc_input` Agent 02 (`rc_us[16]`, `switch_state[16]`, `channel_count`, `reserved[3]`).
4. `hid_poll` сохранён (drain + профиль); канонический путь — новый `hid_tick_begin` + `hid_to_rc` (mt_app
   вызывает только его; `hid_poll` — UI/тесты). Порядок `rc_us`: `[0]=Roll,[1]=Pitch,[2]=Yaw,[3]=Throttle`.
5. `as_push_telemetry`: не FIFO, а seqlock «последнее значение» (single-writer/single-reader). Это
   сознательное уточнение формулировки «SPSC» из §1/§8 baseline: аудио читает 187.5 раз/с, промежуточные
   тики не нужны; события, которые терять нельзя (удары), идут отдельным SPSC-кольцом `as_push_impact`.
6. WebHID/Gamepad: задержка 4–17 мс (кадр rAF) — платформенное отклонение от C7 (бюджет 4 мс относится к
   desktop-аппаратуре); в UI показывается предупреждение, для web доступен только Gamepad/WebHID путь.
7. `as_init`: аргументы `sample_rate`/`max_voices` (≠0) перекрывают `cfg`; `cfg==NULL` — дефолты (MEDIUM на
   desktop, LOW на WASM).

## 5. Математика и алгоритмы

### 5.1 HID: нормализация, кривые, свитчи, RC

```
normalize: x0 = (raw − lmin)/(lmax − lmin)·2 − 1             EdgeTX: (raw − 1023.5)/1023.5
split:     x1 = (x0 < C) ? (x0 − C)/(C − m) : (x0 − C)/(M − C), clamp[-1,1]   (m=M => m=-1,M=1,C=0)
invert:    x2 = inv ? −x1 : x1
deadband:  |x2| ≤ d ? 0 : sign(x2)·(|x2| − d)/(1 − d)
expo:      x4 = x3·(1 − e) + x3³·e
rate/trim: x5 = clamp(x4·r, −1, 1);  x6 = clamp(x5 + t, −1, 1)
свитч 3-поз.: pos = (v < th0) ? 0 : (v < th1) ? 1 : 2;  invert => 2 − pos;  aux = −1/0/+1
rc_us:     us = clamp(1500 + trunc(ch·500 ± 0.5), 1000, 2000)   (half-away-from-zero)
```

Политика тика (детерминизм): `timeout_ticks = timeout_ms·8` (50 мс → 400 тиков). На тике T:
`avail = tail − head`; `avail==0` → HOLD (ZOH) или FAILSAFE после таймаута; `avail==1` → NEW;
`avail=k≥2` → NEW|COALESCED (применяется самый свежий, `head = tail − 1`, счётчик `coalesced += k−1`).
`seq` растёт на каждый прочитанный отчёт (даже отброшенный producer'ом) → разрывы видны в `seq_gaps`.
`queue_latency_ticks = T − tick_hint` — детерминированная метрика без часов. Профиль применяется на тике
(`hid_tick_begin`), поэтому его смена и запись в реплей-конфиг детерминированы. REPLAY: записи из буфера
выдаются в записанные тики (`tick <= T`), без coalescing, `connected=0` → FAILSAFE.

### 5.2 Аудио: частоты, синтез, фильтры

```
f_m = rpm/60;  eRPM = rpm·p;  f_e = eRPM/60 = f_m·p;  f_bp = f_m·B      (p=7, B=3; 30k об/мин → 500/3500/1500 Гц)
PolyBLEP: v = 2φ−1; φ<dt: v −= (t+t−t²−1), t=φ/dt; φ>1−dt: v −= (t²+t+t+1), t=(φ−1)/dt; dt=f_bp/Fs
партиалы: 2f_bp·0.45A, 3f_bp·0.25A, f_e·0.40A·cmd^0.8, f_m·0.15A;  пропуск при k·f > 0.45·Fs
A_i = motor_gain·(0.28·cmd^1.2·(0.3 + 0.7·rpm/rpm_max) + 0.02·cmd)
ESC PWM: N = max(1, round(f_pwm/f_e)); f_esc = |N·f_e − f_pwm|; amp = 0.05·esc_gain·w_pwm·cmd²   (w: 24/48/96 кГц = 1.0/0.6/0.3)
ветер:   g_w = wind_gain·min(v²/900, 1);  fc_w = clamp(250 + 16·v, 250, 2500) Гц;  белый → розовый (Kellet 3-пол.) → LP
свист:   v_tip = π·D·f_m;  w = clamp((v_tip − 90)/160, 0, 1);  fc_s = clamp(2·mean(f_bp), 1200, 8000);
         SVF BPF (Q=18),  amp = whistle_gain·w²
рама:    y = rotor_bus + 0.25·LP4k(rotor_bus²);  6× BPF (RBJ, TDF-II): f=118..1040 Гц, Q=12..18, τ=Q/(πf)=4.3..32.4 мс
         удар: импульс strength·gain_m·s_dir в вход каждой моды; surface 2 (пропеллер) — только шумовой щёлк 15 мс
DC-block: y[n] = x[n] − x[n−1] + 0.9980·y[n−1]   (fc ≈ 15.3 Гц)
limiter:  t = 0.75·ceiling; |x|≤t: y=x; иначе u=min((|x|−t)/(ceiling−t),1);
          y = sign(x)·(t + (ceiling−t)·u·(27+u²)/(27+9u²)), clamp ±ceiling  (ceiling=0.89)
сглаживание блока: p += (target − p)·0.35  (τ ≈ 2.9 блока ≈ 15 мс);  таблица синусов 1024+1, uint32-фаза
```

Устойчивость: все биквады RBJ с `Q ≤ 18` при `f ≤ 0.45·Fs` устойчивы; SVF перестраивается только на блоке;
огибающие сбрасываются в 0 при значениях < 1e-20 (защита от денормалов); деление в PolyBLEP защищено
`dt ∈ [1/8000, 0.45]`; `x²`-нелинейность ограничена LP4k до подачи в моды; NaN-проверка снапшота (при
нефинитных полях — clamp/0, инкремент счётчика) — вне горячего цикла влияет только на параметры блока.

## 6. Данные и форматы

### 6.1 JSON-профиль ввода (`presets/input_profile_elrs.json`, `format_version: 1`)

```json
{
  "$schema": "urn:fuckpv:schema:input_profile:v1",
  "format_version": 1,
  "profile": {
    "name": "...", "backend": "auto",
    "match": { "vendor_id": 0, "product_id": 0, "usage_page": 1, "usage": 5, "report_id": 0, "report_size": 19 },
    "report": { "report_id": 0, "report_size": 19, "prefer_descriptor": true,
      "layout_override": { "button_offset": 0, "button_count": 24,
        "axes": [ { "usage": 48, "bit_offset": 24, "bit_size": 16, "logical_min": 0, "logical_max": 2047, "flags": 0 } ] } },
    "poll_hz": 1000, "channel_map": "AETR", "channel_count": 8, "switch_count": 3,
    "failsafe_timeout_ms": 50, "failsafe_hold_aux": true, "failsafe_throttle": 0,
    "channels": [ { "channel": 0, "role": "roll", "src_axis": 0, "min": 0, "center": 1024, "max": 2047,
                    "invert": false, "deadband": 0.01, "expo": 0.0, "rate": 1.0, "trim": 0.0 } ],
    "switches": [ { "name": "arm", "source": "axis", "index": 4, "positions": 2,
                    "threshold_milli": [-350, 350], "aux_channel": 0, "flags": 0 } ]
  }
}
```

Правила: `src_axis = -1` (JSON) ↔ `0xFF` (C); оси 0..7 = X,Y,Z,Rx,Ry,Rz,Slider,Dial; пороги — тысячные
доли −1..+1; валидация диапазонов при `hid_profile_from_json` → `MT_ERR_CONFIG` + текст. Раскладка EdgeTX
Classic (24 кнопки + 8×uint16 0..2047, 19 Б, axes с бита 24) проверена по исходнику EdgeTX.

### 6.2 Реплей-лог (R15)

Последовательность записей по тикам с `HID_TICK_NEW` (бинарно, little-endian, explicit padding):
`{ uint64 tick; uint64 seq; float ch[16]; uint32 switches; uint8 connected; uint8 _pad[3]; }` = 88 Б;
для каждого тика без записи sim применяет ZOH последней записи; `connected=0` → failsafe. Конфиг реплея:
`{ seed, cp_desc, fc_config, hid_profile, as_drone_desc, as_config, replay-записи }`. Аудио-выход в
хеш состояния не входит (аудио вне симуляции), но для тестов аудио-детерминизма пишется отдельный хеш
буфера `as_render`.

### 6.3 Параметры синтеза (дефолты `as_drone_desc`)

| Поле | Значение | Поле | Значение |
|---|---|---|---|
| `pole_pairs` | 7 (14P) | `blades` | 3 |
| `pwm_khz` | 24 (вариации 48/96) | `rpm_max` | 40000 |
| `prop_dia_m` | 0.127 (5") | `rotor_pos_frd` | (±0.105, ±0.105, 0), порядок FR, RL, FL, RR |
| `frame_modes_hz` | 118, 214, 342, 520, 760, 1040 | `frame_modes_q` | 12, 14, 16, 18, 16, 14 |
| `frame_modes_gain` | 1.0, 0.75, 0.6, 0.45, 0.3, 0.2 | `wind_gain_coeff` | 1/900 |
| `wind_lp_hz_min/per_ms` | 250 / 16 | `whistle_hz_ratio/q/gain` | 2.0 / 18 / 0.10 |
| `esc_gain` | 0.05 | `motor_gain` | 1.0 |

## 7. Производительность

### 7.1 Бюджет задержки HID (оценки для desktop; замер — `test_hid_latency`)

| Этап | Типично, мкс | Худший, мкс |
|---|---|---|
| USB FS кадр (bInterval=1 мс) | 500 | 1000 |
| Шина + HC + DPC | 150 | 500 |
| Пробуждение/возврат `SDL_hid_read_timeout` | 50 | 400 |
| Парсинг 19 Б + push SPSC | 0.3 | 1 |
| Ожидание границы тика 8 кГц | 62.5 | 125 |
| `hid_tick_begin` (normalize + switches + профиль) | 0.6 | 2 |
| `hid_to_rc` + `fc_set_rc` (в том же тике, что `fc_step`) | 0.5 | 2 |
| **Итого до входа в FC (бюджет 4000)** | **~765** | **~2030** |
| Web (WebHID/Gamepad @60 Гц, вне бюджета C7) | 8500 | 17000 |

Измерение: (1) детерминированно `queue_latency_ticks = T − tick_hint` (p50/p99/max в `hid_status`);
(2) опционально `HID_OPEN_STATS_WALLCLOCK`: `wall_us = monotonic_us() − device_ts_us` при применении
(только live, в хеши не входит); (3) приёмочный тест: 100 000 сэмплов, p99 ≤ 4000 мкс; внутренние этапы
(parse ≤ 1 мкс, tick_begin ≤ 2 мкс) проверяются независимо от ОС.

### 7.2 Стоимость аудио (48 кГц, блок 256)

| Профиль | Оп/фрейм | Оп/с | CPU 2.4 ГГц (оценка) | WASM (×2.5–4) | Блок |
|---|---|---|---|---|---|
| Low | ~200 | 9.6 млн | 0.8–1.5 % | 2.5–5 % | 512 фреймов (10.7 мс) |
| Medium (default) | ~385 | 18.5 млн | 1.5–2.5 % | 5–8 % (не реком.) | 256 (5.33 мс) |
| High | ~540 | 25.9 млн | 2.6–3.5 % | — | 256 |

Бюджет блока 5.33 мс; расчётное время `as_render` Medium ~0.1–0.15 мс (запас ×35–50). Критерии приёмки:
`max_block_us < 1000` на 2.4 ГГц x86; `cpu_load < 0.05` Medium; 0 аллокаций; память состояния ~16 КБ
(+512 КБ mic ring при записи); таблица синусов 4.1 КБ; код ~10–15 КБ (оценки). Размер пакета не растёт (C6).

## 8. Детерминизм

| Аспект | HID | Аудио |
|---|---|---|
| Что влияет на sim | поток `(tick, ch, switches, connected)` через `fc_set_rc`; `device_ts_us`, `seq` (кроме лога), `tick_hint` — нет | ничего (audio только читает снапшоты) |
| Как обеспечено | тик-маппинг без часов (счётчик тиков); профиль применяется на тике; реплей использует записанные тик-штампы; чистые `hid_apply_profile`/`hid_to_rc` на float32 без libm | фиксированный PRNG, целочисленные фазы, таблица из `mt_sin`, обновление параметров на блоке, float32 без libm, `-ffp-contract=off`; нет зависимости от wall clock |
| Тесты | `test_hid_tick_policy`, `test_hid_replay_roundtrip` (хеш-ряд `fc_sitl`), `test_hid_profile_golden` (3 платформы + WASM), `test_hid_spsc` (TSan) | `test_as_determinism` (хеш буфера бит-в-бит на 4 целях), `test_as_seqlock` (TSan), `test_as_spectrum_rpm`, `test_as_thd_noise`, `test_as_clipping`, `test_as_latency`, `test_as_impact_queue` |
| Граничные случаи | k=32 (полная очередь, дроп нового), пропуск seq, таймаут 400 тиков, восстановление, NaN в профиле → clamp | тишина (все голоса off → 0.0), денормалы (сброс < 1e-20), `dt → 0.45`, удар при полном кольце, `NO_SMOOTHING` |

Детерминизм симуляции не зависит от момента прихода HID-сэмпла: LIVE-прогон недетерминирован по
построению, но записанный tick-stamped поток воспроизводится бит-в-бит (R15). Аудио-выход детерминирован
независимо (одинаковая телеметрия на одинаковых границах блоков → одинаковый хеш).

## 9. Риски

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| HIDAPI не видит пульт (права hidraw/udev, BLE HID) | средняя | высокое | udev-правило `uaccess` в инструкции; диагностика `hid_enumerate` в UI; fallback `SDL_Joystick`/Gamepad |
| Джиттер планировщика ОС > 2 мс на Windows/Linux | средняя | среднее | чтение по USB-прерываниям (не по таймеру); поток опроса 1 шт.; опционально повышенный приоритет; p99-мониторинг |
| Очередь переполнена/потеря сэмплов | низкая | среднее | drop-newest + seq_gaps; потребитель всегда берёт свежий; `queue_depth_max` в статусе |
| WebHID отсутствует (Firefox/Safari) или задержка rAF 16.7 мс | высокая | среднее | Gamepad API → клавиатура; предупреждение в UI; C7-бюджет только desktop |
| Разнообразие HID-раскладок (Advanced-режим EdgeTX, другие пульты) | средняя | среднее | парсер дескриптора + `layout_override` в JSON + экран калибровки |
| Реплей не совпадает с live (ошибка логгера тиков) | низкая | высокое | логгер пишет только `HID_TICK_NEW` с тиком; roundtrip-тест с хешем `fc_sitl` в CI |
| Аудио: превышение 5 % CPU на WASM | средняя | среднее | профиль Low (2 партиала, 3 моды, без свиста), блок 512, моно-опция; Medium на WASM отключён по умолчанию |
| Щелчки при смене параметров/старте | средняя | низкое | непрерывные фазы, сглаживание 15 мс, beeper с огибающей, reset только по флагу на границе блока |
| Клиппинг на 4 моторах + ветер + удары | средняя | среднее | soft limiter ceiling 0.89; `test_as_clipping` (worst-case 5 с) |
| Seqlock starvation/теаринг на 32-бит ARM | низкая | среднее | выравнивание 64 Б, 4 попытки, fallback на прошлый снапшот, TSan-тест |
| Субъективно «синтетический» тембр | средняя | среднее | параметры мод/шума/свиста в `as_drone_desc` и JSON-пресетах дрона; A/B-прослушивание; спектр-тесты |

## 10. План работ

| Этап | Содержание | Готовность | Дни |
|---|---|---|---|
| H1 | SPSC, tick-маппер, профиль, `hid_apply_profile`, `hid_to_rc`, JSON-парсер (virtual-only сборка) | `test_hid_tick_policy`, `test_hid_profile_golden` зелёные | 2.0 |
| H2 | Desktop-бэкенд SDL3 HIDAPI: поток, парсер дескриптора, hot-plug, калибровка | живой пульт EdgeTX 1 кГц, статус/логи | 2.0 |
| H3 | Web-глю: WebHID, Gamepad, клавиатура, rAF-интеграция | mock-тест + ручная проверка в Chrome | 1.5 |
| H4 | Реплей-интеграция с mt_app, latency-стенд, CI-матрица | `test_hid_replay_roundtrip`, p99 ≤ 4 мс | 1.0 |
| A1 | Ядро: таблица синусов, роторные голоса, PolyBLEP, партиалы, ESC-тон | `test_as_spectrum_rpm` | 2.0 |
| A2 | Ветер/свист/моды/удары/скрейп, лимитер, seqlock, impact ring | `test_as_clipping`, `test_as_seqlock` | 2.0 |
| A3 | Микрофон, бипер, профили Low/Medium/High, оптимизация, замер CPU | `test_as_latency`, `test_as_determinism` на 4 целях | 1.5 |
| A4 | Тюнинг тембра (моды, свист, шум), интеграция с `mt_audio_device` | `cpu_load < 0.05`, приёмка на слух | 1.0 |
| — | **Итого** | | **13.0** |

## 11. Источники

- SDL3 3.4.22 (решение C17, Agent 01 `stack_matrix.md`); SDL3 HIDAPI: `SDL_hid_enumerate`,
  `SDL_hid_open_path`, `SDL_hid_read_timeout`, `SDL_hid_get_report_descriptor`,
  `SDL_hid_device_change_count` — SDL Wiki `SDL3/CategoryHIDAPI` и `include/SDL3/SDL_hidapi.h`
  (github.com/libsdl-org/SDL; проверено 2026-12-15).
- EdgeTX `radio/src/usb_joystick.cpp` (ветка main, получено 2026-12-15): Classic report descriptor —
  24 кнопки (1 бит), 8 осей uint16 (логические 0..2047), payload 19 байт; Advanced — доп. батарея/D-pad.
  EdgeTX User Manual «USB Joystick» (Classic: Ch1–Ch8 → оси X,Y,Z,Rx,Ry,Rz,Slider,Dial; Ch9–Ch32 → кнопки 1–24).
- Oscar Liang, «How to Use ExpressLRS Bluetooth Joystick» — BLE-джойстик ELRS «8 axis 0 button gamepad»
  (проверено по выдержке поиска; BLE HID на Windows через HIDAPI не гарантирован — пометка «требует проверки»).
- W3C WebHID API (navigator.hid, requestDevice/user gesture, collections/inputReports/items, inputreport,
  event.timeStamp) и W3C Gamepad API (getGamepads, rAF) — спецификации; поддержка WebHID: Chromium 89+
  (Chrome/Edge/Opera), отсутствие в Firefox/Safari — проверить на дату релиза (пометка: не проверялось в браузере).
- Betaflight 4.5+/2026.12.2 (Agent 02): `fc_rc_input` (`rc_us[16]` 1000..2000, `switch_state[16]`),
  Betaflight channel order; Bluejay PWM 24/48/96 кГц и `PT_DEFAULT_POLE_PAIRS=7` (Agent 03).
- PolyBLEP: полиномиальная коррекция разрыва пилы (Välimäki/Esqueda и др.; метод описан в audio_design §3.3);
  точная ссылка на статью не проверялась — пометка «непроверено».
- Paul Kellet, pink noise filter (3-полюсные коэффициенты) — общеизвестная публикация, коэффициенты
  приведены в audio_design §3.5 (числа не сверялись с первоисточником в этой сессии — пометка «непроверено»).
- Числа производительности (CPU %, мкс этапов, оп/фрейм, размеры кода) — **оценки**, не замеры; подлежат
  проверке `test_hid_latency`, `test_as_latency`, `test_as_spectrum_rpm` в CI.
