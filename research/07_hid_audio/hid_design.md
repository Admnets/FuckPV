# hid_design.md — HID-ввод: выбор, потоки, очередь, тик-маппинг, калибровка

Владелец: Agent 07. Контракт: `mt_api_platform_hid.h` (→ `include/mt_api/platform_hid.h`).
Связанные якоря: CONSTRAINTS §2 (задержка ввода), §5 (DAG), R15 (реплей); INTERFACES_BASELINE §1, §5, §6.

## 1. Выбор бэкендов

| Критерий | SDL3 HIDAPI (`SDL_hidapi.h`) | Отдельный hidapi 0.14/0.15 | SDL3 Joystick/Gamepad | Win32 HID (SetupAPI/HidD) | Linux hidraw/evdev | WebHID | Gamepad API |
|---|---|---|---|---|---|---|---|
| Платформы | Win, Linux (в составе SDL3 3.4.22) | Win, Linux, macOS | Win, Linux, Web | Win only | Linux only | Chromium 89+ (Chrome/Edge/Opera), secure context | все браузеры |
| Частота опроса | до 1000 Гц: свой поток, `SDL_hid_read_timeout(dev, buf, 64, 1)` | то же | обновление в event pump: 60 Гц (16.7 мс) или rAF | overlapped ReadFile, 1000 Гц | hidraw read() 1 мс; evdev с `input_event.time` | событие `inputreport`, доставка задачей main-thread | `getGamepads()` в rAF: 60 Гц (16.7 мс) … 240 Гц (4.2 мс) |
| Задержка до приложения (оценка) | 0.2–0.8 мс | 0.2–0.8 мс | 8–17 мс @60 FPS | 0.1–0.5 мс | 0.2–0.6 мс | 4–17 мс (rAF + задача) | 4–17 мс |
| Доступ к raw HID/report | да: enumerate/open/read + `SDL_hid_get_report_descriptor` | да | нет (оси после маппинга/дедзоны SDL; generic ELRS — без `SDL_Gamepad`-маппинга) | да | да | да: `collections[].inputReports[].items[]` | нет (только axes/buttons) |
| Hot-plug | `SDL_hid_device_change_count()` + перечисление при ошибке чтения | `hid_device_change_count` | события SDL_EVENT_JOYSTICK_* | WM_DEVICECHANGE | udev monitor | `navigator.hid` connect/disconnect | `gamepadconnected` + null в rAF |
| Лицензия / вклад в размер | zlib (SDL3), hidapi-код в SDL3 под BSD-3-Clause; 0 КБ новых зависимостей, ~60–80 КБ кода в уже линкуемой SDL3 (оценка) | BSD-3-Clause/GPL-3.0 (выбор); +50–70 КБ, на Linux libudev | 0 (в составе SDL3) | 0 (WinAPI) | 0 | 0 (браузер) | 0 (браузер) |
| WASM | не для ввода | нет | есть (→ Gamepad/WebHID SDL) | нет | нет | да (JS-глю) | да |
| Вердикт | **primary desktop** | отклонён (дублирует встроенный) | **fallback**: XInput/BLE-геймпады, не для ELRS (16.7 мс > 4 мс) | зарезервирован для точных kernel-меток `HidP_GetTsData` (опция) | отклонён как основной; hidraw внутри SDL3 HIDAPI | **primary web** | **fallback web** |

Решения:
1. Desktop (Windows x86_64, Linux x86_64/ARM64): **HIDAPI из состава SDL3 3.4.22** (`SDL_hid_init`, `SDL_hid_enumerate`, `SDL_hid_open_path`, `SDL_hid_get_report_descriptor`, `SDL_hid_read_timeout`, `SDL_hid_close`, `SDL_hid_device_change_count`). SDL3 уже линкуется по решению C17/SDL3; отдельная hidapi не нужна. На Windows SDL3 HIDAPI работает через HIDClass (SetupAPI/HidD), на Linux — через hidraw (udev). Сборка: `SDL_HIDAPI=ON` (дефолт); на Linux нужен `libudev-dev` (см. риски для Agent 08).
2. Web (WASM/Emscripten): **WebHID** (`navigator.hid`) как основной путь для ELRS/EdgeTX HID; **Gamepad API** — фолбэк (Safari/Firefox, BLE-джойстик «ExpressLRS Joystick»); **клавиатура** — последний фолбэк.
3. `SDL_Joystick` используется только как fallback-адаптер для устройств, не видимых через HIDAPI как raw HID (XInput-геймпады; на Windows BLE HID может не перечисляться HIDAPI). Он не даёт ≤4 мс и помечается `hid_status.flags`/UI как «медленный источник».

Типовое устройство: пульт EdgeTX (RadioMaster Boxer/TX16S/Zorro и др.) в режиме USB Joystick (HID), Classic-layout: 24 кнопки (байты 0..2) + 8 осей uint16 (0..2047, центр 1024, байты 3..18), payload 19 байт, report_id 0, bInterval = 1 мс (USB Full-Speed → максимум 1000 отчётов/с). Источник раскладки: `radio/src/usb_joystick.cpp` EdgeTX (см. report §11). BLE-джойстик ELRS: «8 axis 0 button gamepad» (Oscar Liang) — идёт через Gamepad API/SDL Joystick.

## 2. Архитектура и потоки

```mermaid
flowchart LR
  subgraph DEV["Устройство"]
    TX["EdgeTX/ELRS USB Joystick<br/>HID Gamepad, 19 B, 1 кГц"]
  end
  subgraph PF["platform_hid (singleton)"]
    RD["hid_poll_thread (desktop)<br/>SDL_hid_read_timeout(...,1)<br/>rec 50-300 мкс"]
    PARSE["parse_report()<br/>layout + descriptor"]
    Q[("SPSC ring<br/>32 × hid_raw_sample (64 B)<br/>head/tail, release/acquire")]
    MAP["hid_tick_mapper (sim)<br/>ZOH, ≤1 sample/tick, coalesce<br/>profile -> ch[16]"]
    PROF["active hid_profile<br/>(double-buffer, swap на тике)"]
  end
  subgraph WEB["web (main thread)"]
    WH["WebHID inputreport<br/>event.timeStamp"]
    GP["Gamepad rAF poll"]
    KB["Keyboard tick poll"]
  end
  subgraph SIM["sim / mt_app (поток симуляции)"]
    TICK["tick T (1/8000 с)"]
    RC["hid_to_rc() -> mt_rc_frame<br/>== fc_rc_input"]
    FC["fc_set_rc(); fc_step()"]
    LOG["replay logger<br/>(tick, seq, ch, switches, connected)"]
  end
  TX --> RD --> PARSE --> Q --> MAP --> RC --> FC
  Q --> MAP --> LOG
  WH --> Q
  GP --> Q
  KB --> Q
  PROF --> MAP
  TICK --> MAP
```

Потоки:
- **Поток опроса** (desktop: один на процесс, создаётся в `hid_open`, закрывается в `hid_close`/`hid_shutdown`): открывает устройство, читает отчёт блокирующе с таймаутом 1 мс, парсит, инкрементит `seq`, ставит `tick_hint = atomic_load(current_tick_hint)` и делает push в SPSC. Не вызывает ничего из sim/render/audio. Раз в 500 мс при отсутствии устройства опрашивает `SDL_hid_device_change_count()`; при ошибке чтения (`<0`) — close, `HID_RAW_FLAG_DISCONNECT`, событие `HID_EVT_DETACHED`, переход в режим сканирования (если `HID_OPEN_AUTO_RECONNECT`).
- **Поток симуляции**: раз в тик вызывает `hid_tick_begin(T, &s)`, затем `hid_to_rc(&s, &rc)` и `fc_set_rc()`. В конце тика пишет `atomic_store(current_tick_hint, T)`. Только этот поток мутирует активный профиль (`hid_set_profile`) и replay-буфер. Никаких `chrono/time()` в логике; `tick` — единственное время.
- **Main/UI**: `hid_enumerate`, `hid_open`, `hid_request_device`, загрузка JSON, экран калибровки (`hid_poll_raw`). `hid_get_status`/`hid_get_last_sample` — из любого потока (копия под seqlock).
- **Web**: потока нет. `inputreport` / rAF-поллер / tick-поллер клавиатуры вызывают `hid_inject_sample()` (или прямой push через JS-глю); всё остальное — тот же `hid_tick_begin`.

Синхронизация SPSC-очереди (классическое кольцо Лэмпорта, без блокировок):

```c
typedef struct {
    _Alignas(64) uint32_t tail;            /* пишет producer: release-store */
    _Alignas(64) uint32_t head;            /* пишет consumer: release-store */
    _Alignas(64) hid_raw_sample slot[32];  /* 2048 B */
    /* счётчики, пишет только producer: */
    _Alignas(64) uint32_t dropped;         /* не поместилось (очередь полна) */
    uint32_t produced;
} hid_spsc;                                /* ~2.2 КБ, один синглтон */
```

- Индексы 32-битные свободно бегущие (младшие 5 бит — слот), переполнение через `uint32_t` корректно: `used = tail - head` (в кольце не более 32).
- Producer: `if ((tail - head) == 32) { dropped++; return -1; }` (новый сэмпл отбрасывается, `seq` при этом уже инкрементирован → разрыв виден в `seq_gaps`); запись `slot[tail & 31]`; `tail.store(tail+1, release)`.
- Consumer: `if (tail.load(acquire) == head) empty`; читает `slot[head & 31]`; `head.store(head+1, release)`.
- Атомики инкапсулированы в `platform_hid.c` (`__atomic_*` для GCC/Clang; `_Interlocked*`/`MemoryBarrier` для MSVC), в публичном заголовке `<stdatomic.h>` не требуется (совместимость MSVC C17).
- Заполнение при push: `tick_hint` (текущий тик, relaxed) → потребитель считает `queue_latency_ticks = T − tick_hint` — детерминированная метрика без wall clock.

## 3. Политика «сэмпл → тик» (ключ детерминизма)

Вход устройства — поток `hid_raw_sample` (1 кГц, ~1 сэмпл на 8 тиков). Выход — ровно один `mt_input_tick_sample` на каждый тик 8 кГц (`hid_tick_begin`). Правила:

| Ситуация на тике T | available = tail − head | Действие | flags | Счётчики |
|---|---|---|---|---|
| Норма (1 сэмпл на ~8 тиков) | 1 | применить его к тику T; `hold = ch` | NEW | consumed++ |
| Сэмпла ещё нет (между приходами) | 0 | ZOH: выдать `hold` без изменений | HOLD | held++ |
| Пакет/джиттер: в очереди k ≥ 2 | k | применить **самый свежий**, k−1 старых отбросить (перевести head на tail−1), `queue_depth = min(k,31)` | NEW \| COALESCED | consumed++, coalesced += k−1 |
| Пусто дольше `failsafe_timeout_ms` (50 мс = 400 тиков) | 0 | failsafe: газ −1 (1000 мкс), стики 0 (1500 мкс), aux удерживаются если `failsafe_hold_aux`; `connected=0` | FAILSAFE \| (DISCONNECTED) | timeouts++ (однократно на переход) |
| Появился сэмпл после failsafe | ≥1 | применить, `connected=1` | NEW | — |

Инварианты: (1) применённых сэмплов на тик — не более одного; (2) ZOH без интерполяции; (3) отбрасываются всегда СТАРЫЕ сэмплы, а не новые — приоритет задержки (C7); (4) таймаут считается в тиках (`timeout_ticks = timeout_ms × 8`), не по часам; (5) `hid_apply_profile` вызывается на тике применения → смена профиля вступает в силу детерминированно на границе тика.

Псевдокод:

```c
int hid_tick_begin(mt_tick_t T, mt_input_tick_sample* out) {
    out->tick = T; out->flags = HID_TICK_VALID; out->queue_depth = 0;
    if (ctx->mode == HID_MODE_REPLAY) return replay_tick(T, out);   /* без coalescing */
    uint32_t tail = spsc_load_tail_acquire(), head = spsc_load_head_relaxed();
    uint32_t avail = tail - head;
    if (avail >= 1) {
        if (avail > 1) {                                   /* coalesce: оставить самый свежий */
            head = tail - 1; ctx->st.samples_coalesced += avail - 1;
            out->flags |= HID_TICK_COALESCED;
        }
        hid_raw_sample r; spsc_pop_at(head, &r); head++; spsc_store_head_release(head);
        if (ctx->have_seq && r.seq > ctx->last_seq + 1) ctx->st.seq_gaps += r.seq - ctx->last_seq - 1;
        ctx->last_seq = r.seq;
        raw_to_calibrated(ctx, &r, out);                  /* normalize -> switches -> profile */
        ctx->hold = *out; ctx->have_sample = 1; ctx->last_new_tick = T; ctx->in_failsafe = 0;
        ctx->st.samples_consumed++; out->flags = HID_TICK_VALID | HID_TICK_NEW | (out->flags & HID_TICK_COALESCED);
        ctx->queue_latency_ticks = (uint32_t)(T - r.tick_hint); hist_add(...);
        if (ctx->open_dev) ctx->st.connected = 1;
    } else if (ctx->have_sample && (T - ctx->last_new_tick) <= ctx->timeout_ticks) {
        *out = ctx->hold; out->tick = T; out->flags = HID_TICK_VALID | HID_TICK_HOLD;
        ctx->st.samples_held++;
    } else {
        *out = failsafe_sample(ctx, T);                   /* FAILSAFE | DISCONNECTED, connected=0 */
        if (!ctx->in_failsafe) { ctx->in_failsafe = 1; ctx->st.timeouts++; }
    }
    seqlock_store_last(out); return 0;
}
```

**LIVE vs REPLAY.** В LIVE момент прихода сэмпла зависит от планировщика ОС — сам по себе он недетерминирован. Детерминизм обеспечивается тем, что реплей-логер (`mt_app`) записывает **уже разрешённый** поток `(tick, seq, ch[16], switches, connected)` для каждого тика с `HID_TICK_NEW` (ZOH между ними восстанавливается по тикам; первый тик — `tick = 0`, если нет сэмпла — failsafe-значения). В `HID_MODE_REPLAY` `hid_tick_begin` выдаёт записанные значения в их тики без coalescing и без таймаутов: `replay_tick` берёт из кольца реплея запись с `tick <= T` (если запись с `tick < T` — ZOH до её тика, т.к. логер пишет только NEW-тики; при `connected=0` в записи — FAILSAFE). R15: реплей = seed + конфиг (включая `hid_profile` и `as_drone_desc`) + поток входных сэмплов. Валидация: запись с дублирующимся тиком отклоняется `hid_replay_push` (тики строго возрастают). В REPLAY `tick_hint`/`device_ts_us` игнорируются.

## 4. Парсинг отчёта и раскладка

1. При `hid_open` читается HID report descriptor (`SDL_hid_get_report_descriptor`, до 512 байт) и парсится минимальным парсером short items: Usage Page (0x04), Usage (0x08), Usage Min/Max (0x18/0x28), Logical Min/Max (0x14/0x24/0x34), Report Size (0x74), Report Count (0x94), Input (0x80/0x81), Collection/End (0xA0/0xC0), Report ID (0x84). Поддерживаются поля до 32 бит, little-endian bit packing. Результат — `hid_report_layout` (оси: usage, bit_offset, bit_size, logical_min/max; кнопки: offset/count; report_id).
2. Если `profile.layout.axis_count != 0` и `prefer_descriptor == false` или парсер не справился — берётся `layout_override` из JSON (для EdgeTX Classic он проверен: 152 бита = 19 байт).
3. Извлечение поля: `u32 v = (le32(payload + (bit_off>>3)) >> (bit_off & 7)) & mask(bit_size)`; для signed — знаковое расширение; для relative — накопление (не используется для осей пульта).
4. WebHID: layout берётся из `device.collections[].inputReports[].items[]` (`reportSize`, `reportCount`, `logicalMinimum`, `logicalMaximum`, `usages`/`usageMinimum`), поля читаются из `DataView` события; `reportId === 0` — устройство без numbered reports.
5. Нормализация оси: `x = (raw − lmin) / (lmax − lmin) * 2 − 1` (float32), затем профиль. Никаких NaN: `raw` целочисленный, `lmax > lmin` проверяется при открытии (иначе ошибка `MT_ERR_CONFIG`).

## 5. Калибровка и кривые (`hid_apply_profile`, чистая функция)

Порядок операций для канала c с `src_axis[c] != 0xFF`. Вход `x0 = raw.ch[c]` — нормированное значение оси в −1..+1 (линейно из logical min/max поля отчёта: `x = (raw − lmin)/(lmax − lmin)·2 − 1`, `x = raw/2047·2 − 1 = (raw − 1023.5)/1023.5` для EdgeTX). Поля профиля `min/center/max` хранятся в тех же нормированных единицах (JSON задаёт raw counts, `hid_profile_from_json` переводит по logical range; например center=1024 → 0.0004885):

```
1) split-scale:  m = min[c], M = max[c], C = center[c]; если m==M — m=-1, M=+1, C=0 (нет калибровки)
   x1 = (x0 < C) ? (x0 - C) / (C - m) : (x0 - C) / (M - C),  clamp[-1,1]
2) invert:       x2 = invert[c] ? -x1 : x1
3) deadband d:   |x2| <= d ? 0 : sign(x2) * (|x2| - d) / (1 - d)          (d in [0, 0.5])
4) expo e:       x4 = x3 * (1 - e) + x3*x3*x3 * e                            (e in [0, 1])
5) rate r:       x5 = clamp(x4 * r, -1, 1)   (r in [0.1, 2]; 0 => 1)
6) trim t:       x6 = clamp(x5 + t, -1, 1)   (t in [-0.5, 0.5])
```

- **Свитчи**: `hid_eval_switches(profile, axes_norm, buttons)` — для каждого свитча: источник `axis` (нормированное значение оси layout, -1..+1) или `button` (бит). Порог `threshold_milli/1000` (для 2-позиционного используется `[0]` как граница; для 3-позиционного `[0]`/`[1]`: значение < t0 → 0, < t1 → 1, иначе 2; флаг `invert` переворачивает 0↔2). Результат: 2 бита на свитч в `uint32 switches`. Aux-канал `4 + aux_channel` в `out_ch` получает −1.0 / 0.0 / +1.0 (2-поз.: позиции 0/1 → −1/+1).
- **Канонические каналы**: `ch[0]=Roll(A), ch[1]=Pitch(E), ch[2]=Throttle(T), ch[3]=Yaw(R), ch[4..15]=Aux1..12`. Профиль задаёт `src_axis[channel]`, поэтому порядок входных осей (AETR/TAER) выражается данными, а не кодом. Пресет: `presets/input_profile_elrs.json` (оси 0..3 → Roll/Pitch/Throttle/Yaw; оси 4..6 → свитчи ARM/MODE/BEEPER на AUX1..3; ось 7 → AUX4).
- **`hid_to_rc`** (чистая, детерминированная): `rc_us[0]=ch[0] (Roll)`, `[1]=ch[1] (Pitch)`, `[2]=ch[3] (Yaw)`, `[3]=ch[2] (Throttle)`, `[4+i]=ch[4+i] (Aux1..12)`; `us = 1500 + trunc(ch*500 ± 0.5)` (округление half-away), clamp `[1000, 2000]`; `switch_state[i]` = позиция свитча на AUX i (0..2), иначе `0xFF`; `channel_count=16`. Layout `mt_rc_frame` побайтово совпадает с `fc_rc_input` Agent 02 (static_assert в `mt_app`).
- **Калибровка**: экран калибровки вызывает `hid_poll_raw` (вместо `hid_tick_begin`): `hid_calibration_begin` → пользователь вращает стики, `hid_calibration_update` копит min/max (raw counts) по осям → стики отпущены, `hid_calibration_capture_center` → `hid_calibration_finish(c, layout, p)` переводит raw counts в нормированные −1..+1 по logical range оси и пишет `min/center/max` в каналы профиля с соответствующим `src_axis`. Сохранение профиля — JSON (обратный перевод в raw counts по layout).
- **JSON-профиль**: `format_version=1`, `$schema` (логический URN), секции `match` (VID/PID/usage_page/usage/report_id/report_size, 0 = wildcard), `report.layout_override`, `poll_hz`, `channel_map`, `channel_count`, `failsafe_*`, `channels[]` (channel, role, src_axis, min, center, max, invert, deadband, expo, rate, trim), `switches[]` (name, source, index, positions, threshold_milli, aux_channel, flags). Валидатор: диапазоны полей, `channel < 16`, `src_axis < 8` или −1, `positions ∈ {2,3}`, `threshold_milli` в −1000..1000, `deadband ∈ [0,0.5]`, `expo ∈ [0,1]`, `rate ∈ [0.1,2]`, `trim ∈ [−0.5,0.5]`, `poll_hz ∈ [125,1000]`. Ошибки → `MT_ERR_CONFIG` + текст в `err`.

## 6. Hot-plug и выбор устройства

- Desktop: при старте потока — `hid_enumerate` + сопоставление с профилями (VID/PID/usage → точное; иначе сигнатура usage_page=1/usage=5/report_size). Автооткрытие первого совпадения при `HID_OPEN_AUTO_RECONNECT`. Потеря связи: `SDL_hid_read_timeout` вернул `<0` (или 2 подряд таймаута по 50 мс без данных и `SDL_hid_device_change_count()` изменился) → push `HID_RAW_FLAG_DISCONNECT`, close, событие `HID_EVT_DETACHED`; далее опрос счётчика изменений 2 Гц и повторное открытие. Переподключение не сбрасывает профиль/калибровку; таймер failsafe тикает от последнего LIVE-сэмпла.
- Web: `navigator.hid.addEventListener('connect'/'disconnect')`; `getDevices()` (уже разрешённые) при старте без запроса; `hid_request_device()` → `navigator.hid.requestDevice({filters:[{usagePage:1, usage:5}, {vendorId}]})` вызывается только из клика пользователя. Для Gamepad — `gamepadconnected` + проверка `getGamepads()` каждый rAF.
- Приоритет при нескольких устройствах: явный `path` из конфига → первый по порядку `hid_enumerate` с совпавшим профилем → профиль по умолчанию (EdgeTX Classic) → клавиатура (если `HID_OPEN_KEYBOARD_FALLBACK`).
- Ротация профилей «на лету»: `hid_set_profile` копирует структуру в double-buffer; sim-поток забирает новый профиль в начале `hid_tick_begin` (atomic index), поэтому смена не рвёт тик и попадает в реплей-конфиг.

## 7. WebHID, Gamepad API, клавиатура, rAF

- **WebHID**: Chrome/Edge 89+, secure context (https/localhost), обязательный user gesture на `requestDevice`; разрешение запоминается для origin, `navigator.hid.getDevices()` возвращает уже разрешённые устройства. Отчёт приходит `inputreport`: `event.reportId`, `event.data` (DataView без байта report ID), `event.timeStamp` (мс от time origin → `device_ts_us = round(timeStamp*1000)`). Подписка: `device.open()`, `device.addEventListener('inputreport', ...)`, `device.close()` в `disconnect`. События доставляются задачами main-thread; при 1000 Гц браузер может коалесцировать доставку до частоты кадров (реализация Chromium зависит от устройства — проверить на целевом билде). Задержка: событие → ближайший rAF-тик симуляции 4–17 мс (60 Гц) — это **отклонение от C7 по платформе** (бюджет ≤4 мс — для desktop; в UI показывается предупреждение «web input: ~1 frame lag»).
- **rAF и тики в WASM**: главный цикл Emscripten (`emscripten_set_main_loop`/SDL main callbacks) выполняется в rAF; `mt_app` в platform-слое накапливает `dt_wall × 8000`, запускает N тиков за кадр (N ≈ 133 при 60 Гц), в каждом тике вызывается `hid_tick_begin`; сэмпл, пришедший до кадра, применяется на первом тике кадра; если за кадр пришло несколько — действует coalesce (остаётся самый свежий). Никакого wall clock внутри симуляции: пересчёт N делает `mt_app`, тик-счётчик остаётся целым.
- **Gamepad API** (фолбэк): `navigator.getGamepads()` в rAF; выбор `gamepads[i]` с `mapping==="standard"` или по `id` из профиля; `axes[]` уже −1..+1 (браузер применяет свой deadzone — для осей стиков профиль ставит `deadband=0`), `buttons[].value/pressed` → `buttons` маска. `seq` инкрементится на каждый опрос при изменении хотя бы одного поля (или каждый rAF); `device_ts_us = performance.now()*1000`. Порог: 60 Гц → 16.7 мс.
- **Клавиатура** (последний фолбэк): состояние клавиш опрашивается на каждом тике; виртуальные каналы меняются детерминированным slew-rate: `ch += clamp(target − ch, ±slew*dt)` с `slew = 4.0/с` (полный ход 0.5 с), `target` из клавиш: W/S — pitch, A/D — roll, Q/E — yaw, Shift/Ctrl — throttle ±, 1/2/3 — свитчи. Генерируется `hid_raw_sample` с `HID_RAW_FLAG_SYNTHETIC`, `seq++` на каждый тик, где значение изменилось. Дётч: полная детерминированность (никаких таймеров, только тики) — удобно для тестов и реплея.
- **BLE-джойстик ELRS** («ExpressLRS Joystick», 8 осей, 0 кнопок): на Windows обычно не перечисляется как USB HIDClass — ожидаемый путь через `SDL_Joystick` (backend `HID_BACKEND_SDL_JOYSTICK`) или Gamepad API в web; профиль: оси 0..3 → стики, `deadband` из профиля.

## 8. Бюджет задержки и измерения

Путь: устройство формирует отчёт → USB FS кадр (1 мс) → хост читает → поток опроса → SPSC → тик симуляции → `fc_set_rc` (в том же тике `fc_step`). Все значения — оценки для десктопа (не замеры; замеры делает CI-стенд `test_hid_latency`).

| Этап | Типично, мкс | Худший, мкс | Примечание |
|---|---|---|---|
| Ожидание кадра USB FS (bInterval=1 мс) | 500 | 1000 | 0..1000 мкс от момента опроса в устройстве |
| Передача по шине + прерывание HC + DPC | 150 | 500 | зависит от USB-контроллера и загрузки системы |
| Пробуждение и возврат `SDL_hid_read_timeout` | 50 | 400 | планировщик ОС; при 1 мс таймауте лишний idle-такт не добавляется (чтение завершается по данным) |
| Парсинг отчёта (19 байт, 8 осей) + push SPSC | 0.3 | 1 | ~150 инструкций |
| Ожидание границы тика 1/8 кГц | 62.5 | 125 | равномерно |
| `hid_tick_begin`: normalize + switches + профиль | 0.6 | 2 | 16 каналов × ~15 float-операций |
| `hid_to_rc` + `fc_set_rc` (в тике) | 0.5 | 2 | не добавляет задержки: тот же тик, в котором идёт `fc_step` |
| **Итого от готовности отчёта до входа в FC** | **~765** | **~2030** | бюджет C7 ≤ 4000 мкс выполняется с запасом ×2 |
| Web (WebHID / Gamepad, 60 Гц) | 8500 | 17000 | событие ждёт rAF-кадр; отклонение задокументировано |

Измерение (без влияния на детерминизм):
1. **Детерминированная метрика**: `queue_latency_ticks = T − raw.tick_hint` (тики от push до применения) — гистограмма 64 лог-бакета, поля `latency_ticks_p50/p99/max` в `hid_status`. Не использует часы, одинакова в реплее.
2. **Wall-clock диагностика** (опция `HID_OPEN_STATS_WALLCLOCK`, только live, в хеш не входит): в момент применения `wall_us = mt_platform_monotonic_us() − raw.device_ts_us`; агрегация p50/p99/max. На Linux при желании — `evdev`-метка ядра (`input_event.time`) как `device_ts_us` (отдельный стенд, не в основном пути).
3. **Сквозной тест**: USB-логикатор/стенд `test_hid_latency`: 100 000 сэмплов, отчёт p50/p95/p99/max, критерий приёмки: p99 ≤ 4000 мкс, внутренние этапы (parse ≤ 1 мкс, tick_begin ≤ 2 мкс) проверяются отдельно и не зависят от ОС.
4. **Нагрузочный тест**: 2 потока-«шумовика» на всех ядрах; фиксируем деградацию p99 (ожидание ≤ 6 мс при 100 % загрузке CPU; если хуже — поднять приоритет потока опроса).

## 9. Тесты

| Тест | Что проверяет | Критерий |
|---|---|---|
| `test_hid_profile_golden` | `hid_apply_profile`/`eval_switches`/`to_rc`: 2000 векторов (deadband/expo/invert/trim/пороги, крайние значения, NaN→clamp) | хеш ответов совпадает x86_64/Linux/ARM64/WASM |
| `test_hid_parse_edgetx` | парсер layout: дескриптор Classic 19 B и JSON-override, граничные raw 0/2047 | оси/кнопки/центр 1024 совпадают |
| `test_hid_spsc` | producer 1 кГц / consumer 8 кГц, 10^7 сэмплов, TSan, переполнение | нет потерь/дублей/гонок; `dropped` учитывается |
| `test_hid_tick_policy` | виртуальные тики: ZOH, ≤1/тик, coalesce (k=2..32), таймаут 400 тиков → failsafe, восстановление | точные flags/счётчики/последовательность |
| `test_hid_replay_roundtrip` | live-запись (синтетический джиттер) → replay: `fc_sitl` хеш-ряд | хеши совпадают; дубль тика в `replay_push` отклонён |
| `test_hid_calibration` | калибровка: min/max/center → профиль → rc_us ±1 мкс | центр 1500, край 1000/2000 |
| `test_hid_web_mock` | JS-глю WebHID/Gamepad на mock-событиях → SPSC → tick | те же сэмплы, что у desktop-пути |

## 10. Что должен знать Agent 08 (сборка/линковка)

- Desktop: линковать SDL3 (3.4.22) со встроенным HIDAPI: опция CMake `SDL_HIDAPI=ON` (дефолт); не отключать `SDL_HIDAPI_DISABLED`. Заголовок `#include <SDL3/SDL_hidapi.h>` — только в `platform_hid_desktop.c` (в публичный `mt_api/platform_hid.h` SDL не попадает).
- Linux: пакет `libudev-dev` (SDL3 HIDAPI перечисляет hidraw через udev); для доступа к hidraw без root — udev-правило `SUBSYSTEM=="hidraw", ATTRS{idVendor}=="...", MODE="0660", TAG+="uaccess"` (или запуск от пользователя с ACL uaccess, обычно работает из коробки). Поток опроса создаётся через `SDL_CreateThread` (или pthread) внутри `platform_hid`; на WASM потоков нет — ветка `__EMSCRIPTEN__` использует JS-глю (`hid_web.c` + `--js-library`/EM_JS для `navigator.hid` и `navigator.getGamepads`).
- Windows: ничего дополнительно (SetupAPI/HidD линкуются SDL3); `hid.lib`/`setupapi.lib` не требуются в нашем таргете.
- Web: WebHID/Gamepad — только JS-глю; `hid_request_device` должен вызываться из DOM-обработчика клика (SDL3 Emscripten: кнопка в меню вызывает `hid_request_device()` синхронно в колбэке события SDL).
- Зависимости модуля: `platform_hid` зависит только от `mt_types.h` (и платформенных SDL3/JS в .c); `fc_sitl` и `core_*` его не включают. `mt_app` — единственный, кто соединяет `hid_tick_begin → hid_to_rc → fc_set_rc` и пишет реплей-лог.
- Тесты: `test_hid_*` линкуют `platform_hid` без SDL (сборка с `-DMT_HID_VIRTUAL_ONLY=1`: очередь, tick-маппер, профиль, JSON, реплей — чистая логика; реальный HIDAPI подключается отдельным таргетом) — это позволяет гонять детерминизм-тесты на всех платформах, включая WASM.
