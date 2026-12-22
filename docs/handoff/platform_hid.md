# platform_hid — handoff (T-073)

**Статус:** реализовано (T-073, ветка `task/T-073-platform-hid`). Публичный контракт
`include/mt_api/platform_hid.h` v1 не изменялся.

## 1. Что реализовано

- **Ядро** (`src/platform/hid/platform_hid.c`): синглтон, двойной буфер профиля
  (`hid_set_profile`/`hid_get_profile`), SPSC-кольцо 32×64 Б
  (`hid_inject_sample`/`hid__backend_push` → `hid_tick_begin`/`hid_poll`/`hid_poll_raw`),
  политика тика (ZOH ≤1 сэмпл/тик, coalesce самых свежих, failsafe по
  `failsafe_timeout_ms`×8 тиков, удержание aux при `failsafe_hold_aux`), `hid_to_rc`
  (AETR → `[Roll,Pitch,Yaw,Throttle,Aux1..12]`, half-away rounding, clamp 1000..2000),
  `hid_apply_profile` (split-scale → invert → deadband → expo → rate → trim → clamp;
  aux-каналы из свитчей), `hid_eval_switches` (2/3-поз., пороги в тысячных, invert,
  axis/button), калибровка (`begin/update/capture_center/finish`), реплей
  (`hid_replay_begin/push/end`, 64 записи, строго возрастающие тики, ZOH между
  записями, `connected=0` → FAILSAFE), `hid_get_last_sample` (seqlock),
  `hid_get_status`/`hid_reset_stats`, `hid_backend_supported`, `hid_request_device`.
- **JSON-профиль** (`platform_hid_json.c`): рекурсивный парсер схемы v1
  (`format_version: 1`, `$schema`, `profile.match/report/layout_override/channels/switches`),
  перевод raw counts → нормированные −1..+1 по `logical_min/max` оси layout, валидация
  диапазонов (`MT_ERR_CONFIG`, текст в `err`). Добавлен пресет
  `presets/input_profile_elrs.json` (EdgeTX Classic, 19 Б) — файл упомянут в комментарии
  публичного заголовка.
- **Парсер HID report descriptor** (`platform_hid_parse.c`): short items, Usage Page/Usage
  Min-Max, Logical Min/Max, Report Size/Count/ID, Input (Data/Var/Rel/Const), кнопки
  (Usage Page 9, до 32 бит) и оси Generic Desktop 0x30..0x37 / Simulation Controls;
  извлечение 19-байтного отчёта EdgeTX Classic (24 кнопки + 8×uint16 0..2047).
  `hid__default_layout()` — та же раскладка как fallback без дескриптора.
- **Desktop-бэкенд** (`platform_hid_backend_desktop.c`, SDL3 3.4.22 + встроенный HIDAPI):
  `SDL_hid_init/enumerate/open_path/get_report_descriptor/read_timeout/close/device_change_count`;
  поток опроса 1 кГц (`SDL_CreateThread` + `SDL_hid_read_timeout(..., read_timeout_ms=1)`),
  push в SPSC ядра; hot-plug: маркер `HID_RAW_FLAG_DISCONNECT`, событие `HID_EVT_DETACHED`,
  при `HID_OPEN_AUTO_RECONNECT` переоткрытие по сохранённому пути/usage с опросом
  `SDL_hid_device_change_count` 2 Гц (500 мс); `SDL_Joystick` fallback (XInput/BLE) отдельным
  потоком, помечается `backend=HID_BACKEND_SDL_JOYSTICK`, `poll_hz_max=60` («медленный
  источник», опрос ≤125 Гц); клавиатурный fallback — состояние `SDL_GetKeyboardState`,
  виртуальные каналы со slew-rate 4/с на тик (W/S — pitch, A/D — roll, Q/E — yaw,
  Shift/Ctrl — throttle, 1/2/3 — свитчи). `hid_request_device` на desktop — no-op (0).
- **Виртуальный бэкенд** (`platform_hid_backend_virtual.c`, `-DMT_HID_VIRTUAL_ONLY=1` или
  отсутствие SDL): один виртуальный источник EdgeTX Classic
  (`virtual://edgetx-classic`, vid 0x1209/pid 0x4F54, 19 Б, 1000 Гц), инъекция сэмплов,
  детерминированный monotonic-счётчик `device_ts_us`, тестовый хук клавиш
  `hid__virtual_set_keys`.
- **Web-заглушка** (`platform_hid_backend_web.c`, Emscripten): без SDL HIDAPI; корректное
  API-поведение — REPLAY/KEYBOARD доступны (инъекция/тесты), HIDAPI/SDL_JOYSTICK/WEBHID/
  GAMEPAD недоступны, `hid_request_device() < 0` (WebHID/JS-глю — Stage 5), статус с
  `HID_STATUS_WEB`.
- **Сборка** (`CMakeLists.txt`): опции `MT_ENABLE_SDL` (ON по умолчанию для desktop) и
  `MT_HID_VIRTUAL_ONLY` (OFF). Собирается `third_party/SDL` (static `SDL3::SDL3-static`,
  `SDL_HIDAPI=ON`, tests/examples/install/shared off, `SDL_HIDAPI_LIBUSB=OFF`); SDL3
  линкуется только к `platform_hid` (платформенная цель), core/fc/render от SDL не зависят.
  Если submodule не инициализирован — `message(WARNING)` и виртуальный бэкенд (CI без
  submodules не ломается). На Linux для сборки SDL HIDAPI нужен `libudev-dev`; Windows
  дополнительных библиотек не требует. Emscripten-ветка не собирает SDL.

## 2. SDL3 submodule и лицензии

- `third_party/SDL`: git submodule `https://github.com/libsdl-org/SDL.git`, тег
  **`release-3.4.22`**, зафиксированный коммит
  **`4efb4a0d95e8187a77f2574d197e6843e483c5bf`** (проверено `git ls-remote --tags`).
- Лицензия SDL3 — **zlib**; встроенный HIDAPI — BSD-3-Clause-совместимый текст (совпадает
  с п.3 zlib, см. шапку `SDL_hidapi.h`), совместимо с GPL-3.0-or-later.
- **LICENSES/** (`LICENSES/README.md`, `SOURCE_OFFER.md`, лицензионный пакет) не
  обновлялись — это зона оркестратора; нужно добавить текст zlib и атрибуцию SDL3/HIDAPI
  до релиза (см. ADR-037 §Влияние).

## 3. Принятые решения/отклонения (в рамках контракта)

1. **Раскладка:** если `profile.layout.axis_count != 0` — используется override; иначе
   для HIDAPI парсится descriptor устройства; для REPLAY/KEYBOARD/SDL_JOYSTICK и при
   отсутствии layout — EdgeTX Classic по умолчанию (8 осей 0..2047, 24 кнопки, 19 Б).
2. **Нормализация без layout:** при `hid_poll`/`hid_poll_raw`/тике без открытого
   устройства/раскладки оси трактуются как 0..2047 (EdgeTX Classic).
3. **Конвертация JSON raw counts:** по `logical_min/max` оси `layout_override`, если ось
   не описана — 0..2047; raw вне логического диапазона → ошибка парсера. JSON задаёт
   `min/max/center` в raw counts (как в research), в памяти — нормированные −1..+1.
4. **Свитчи:** source `button` маппится в биполярное значение (−1 отпущено / +1 нажато),
   чтобы пороги `threshold_milli` работали единообразно с осями; 2-поз. использует
   `threshold_milli[0]`, 3-поз. — `[0]`/`[1]`; `flags` бит 0 — инверсия позиций.
5. **`switch_state` в `hid_to_rc`:** AUX-канал считается свитчем, если его индекс активен
   (`4+i < channel_count`) и значение в пределах 1e-4 от −1/0/+1; иначе `0xFF`.
   (Контракт не содержит отдельного флага «канал — свитч», поэтому границей служит
   `channel_count` и дискретность значения.)
6. **`hid_tick_begin` при `replay`:** до `start_tick` и до первой записи выдаётся
   `FAILSAFE|DISCONNECTED`; после записи — `NEW` на тике записи, `HOLD` (ZOH) между,
   `connected=0` добавляет `FAILSAFE|DISCONNECTED`. Живые счётчики не меняются.
7. **Таймаут:** `timeout_ticks = failsafe_timeout_ms*8` (0 → 50 мс); HOLD пока
   `T - last_new_tick <= timeout_ticks`, затем FAILSAFE; `timeouts` инкрементируется один раз
   на переход из HOLD/живого состояния; старт без устройства уже в failsafe (без
   инкремента `timeouts`).
8. **Клавиатурный fallback:** slew 4/с на тик (`4 * MT_DT_S`), старт с центров;
   throttle — Shift/Ctrl ±1, без клавиш 0; свитчи-оси 4..6 — ±1, кнопки 0..2. На desktop
   `SDL_GetKeyboardState` требует, чтобы основной цикл приложения (T-075) прокачивал
   события SDL; бэкенд только читает состояние.
9. **SDL_Joystick fallback:** обновление `SDL_UpdateJoysticks()` в потоке с шагом 8 мс
   (~125 Гц) вместо 1 кГц, чтобы не жечь CPU на заведомо медленном источнике;
   `enumerate` помечает такие устройства `poll_hz_max=60`, `backend=SDL_JOYSTICK`.
10. **`check_flags.py`:** исключён `third_party/` (иначе пути SDL `src/core/`,
    `src/render/` попадали под DET_PATTERNS и давали ложные VIOLATION). Минимальная
    правка гейта для интеграции SDL3 (аналог исключения `research/`/`third_party/` в
    `check_mojibake.py` и `betaflight` в `check_deps.py`).
11. **Пресет `presets/input_profile_elrs.json`:** добавлен как JSON-профиль модуля
    (упомянут в `platform_hid.h`), значение по умолчанию для EdgeTX Classic.

## 4. Открытые вопросы / что проверить дальше

- **Реальное железо:** EdgeTX/ELRS-пульт на 1 кГц и замер p99 задержки ≤4 мс (C7) на
  Windows/Linux — не выполнялся (в среде нет пульта). Внутренние этапы измерены
  (см. `docs/perf/platform_hid.md`), внешняя часть (USB/ОС/DPC) — оценка.
- **Linux:** проверить сборку с `libudev-dev` и права `/dev/hidraw*` (udev `uaccess`);
  локально собиралось только Windows/MinGW. В этой среде Emscripten-сборка не
  проверялась (`emcc` 3.1.40 без wasm-objdump — см. `docs/STATUS.md`), web-заглушка
  проверяется компиляцией в CI wasm-node.
- **CI:** `actions/checkout` не инициализирует submodules, поэтому в CI `third_party/SDL`
  будет отсутствовать → CMake соберёт виртуальный бэкенд (unit-тесты зелёные, smoke не
  создаётся). Для сборки desktop SDL-пути в CI нужно добавить `submodules: recursive`
  (или только `third_party/SDL`) и `libudev-dev` на Linux — правка workflow вне зоны T-073.
- **BLE HID:** на Windows через HIDAPI не гарантирован; используется `SDL_Joystick`
  fallback (пометка медленного источника), поведение с реальным BLE-пультом не проверено.
- **WebHID/Gamepad (Stage 5):** JS-глю `navigator.hid`/`getGamepads`, `requestDevice` из
  DOM-жеста — отдельный срез; сейчас web-заглушка возвращает `<0` из
  `hid_request_device()`.
- **Лицензии:** добавить zlib/HIDAPI в `LICENSES/` (зона оркестратора).

## 5. Тесты и гейты

- `tests/unit/test_platform_hid.c` (`platform_hid_unit`): 4304 проверки в virtual-only
  (788 в SDL desktop-сборке — ветка клавиатурного ввода через `hid__virtual_set_keys`
  выполняется в virtual/web), включая JSON/валидацию, дескриптор EdgeTX Classic,
  кривые/свитчи/`to_rc`, калибровку, tick-политику (NEW/HOLD/coalesce/failsafe/
  восстановление), переполнение очереди 32, `poll`/`poll_raw`, реплей, клавиатуру,
  статус/события, enumerate/жизненный цикл, детерминизм.
- `tests/unit/test_platform_hid_smoke.c` (`platform_hid_smoke`, только desktop SDL):
  init/backend_supported/enumerate (реальные HID-устройства, без открытия) + конвейер
  через REPLAY-источник.
- `tests/unit/test_platform_hid_bench.c` (`platform_hid_bench`): информативный микробенч
  (см. `docs/perf/platform_hid.md`).
- Сборка проверена в `C:\Temp\fpv-build-t073\{sdl,virtual}` (вне репозитория):
  `cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc` (SDL) и
  `-DMT_HID_VIRTUAL_ONLY=1` (virtual), default ctest SDL-сборки 49/49 PASS,
  гейты `check_deps/check_flags/check_symbols/check_mojibake` PASS.

## 6. Зависимости и владение

- `platform_hid` зависит от `mt_api/platform_hid.h`/`mt_types.h`, системных заголовков
  (`string.h`, `stdio.h` в JSON-парсере), SDL3 (только desktop-бэкенд) и `mt_platform`
  (формально в `modules.json`; фактически `mt_platform.h` не включается).
  `core_*`, `fc_sitl`, `render_retro` от `platform_hid` не зависят.
- `mt_app` (T-075/T-076) — единственный, кто соединяет `hid_tick_begin → hid_to_rc →
  fc_set_rc` и пишет tick-stamped реплей (R15).
- Файлы зоны: `src/platform/hid/*`, `tests/unit/test_platform_hid*`,
  `third_party/SDL` (submodule), `presets/input_profile_elrs.json`,
  `docs/handoff/platform_hid.md`, `docs/perf/platform_hid.md`; минимальные правки
  `CMakeLists.txt` и `scripts/check_flags.py`.

## 7. T-087 — HID/калибровка по HR-001 (2026-12-19, общий срез с T-085)

- **Дескриптор HIDAPI:** в `hid_open()` для `HID_BACKEND_HIDAPI` приоритет — реальный report
  descriptor устройства (EdgeTX Classic/Advanced и др.), затем `profile.layout` override;
  для остальных бэкендов — override профиля, иначе EdgeTX Classic по умолчанию.
  При ошибке разбора дескриптора HIDAPI используется override профиля/дефолт (открытие
  не падает только из-за нераспознанного дескриптора).
- **Имя устройства:** виртуальный источник отдаёт `Virtual EdgeTX Joystick (Classic)`;
  desktop/HIDAPI — product из `hid_enumerate`; UI показывает `product (VID:PID)`.
- **Калибровка:** `hid_calibration_*` применяет min/max/center по всем 8 осям раскладки;
  профиль после калибровки даёт центр≈0 и края ±1 по всем каналам.
- **Тесты (`tests/unit/test_platform_hid.c`):** `test_calibration_all_axes` (центр, min/max,
  направления roll/pitch/thr/yaw, `hid_calibration_finish`, `hid_apply_profile`),
  `test_layout_override_non_hidapi` (override профиля для REPLAY: logical_min/max 100..900 →
  −1..+1), проверка product имени виртуального устройства. `platform_hid_unit` — 816
  проверок в SDL-сборке (virtual-only — больше, ветка клавиатуры), 0 failures.
- **Отклонения:** живой HIDAPI-путь (реальный дескриптор Radiomaster Pocket) в среде без
  пульта не проверялся; приоритет дескриптора покрыт разбором дескриптора и unit-тестами
  профиля/override, но не интеграционным тестом с реальным устройством.

## 8. T-144 — стабильный ключ HID-устройства для калибровок (2026-12-21)

- **Внутреннее API (`platform_hid_internal.h`, публичный `include/mt_api/platform_hid.h`
  не менялся):** `hid_device_key_info` (`key`, `kind`, `shared`, `serial_unique`,
  `calibration_required`, VID/PID/usage/hash/path) и функции
  `hid__device_key_compute`, `hid__device_key_active`, `hid__device_test_key`,
  `hid__hotplug_device_key`, `hid__device_active_info`,
  `hid__device_calibration_required`, `hid__device_key_kind_name`.
- **Правила ключа:** уникальный непустой `serial` (generic-значения вроде `0000`/`none`/
  `unknown` и дублирующийся serial отвергаются) → `serial:<serial>` (`shared=0`);
  иначе fallback `desc:<vid>:<pid>:<usage_page>:<usage>:<fnv1a64 report descriptor>`
  (`shared=1`), а при отсутствии descriptor hash — `path:<vid>:<pid>:<usage_page>:
  <usage>:<fnv1a64 path>` (`shared=1`). Hash реального report descriptor считается в
  `hid_open()` для HIDAPI и кэшируется по path (до 32 записей) для T-145/hot-plug.
- **Ограничение одинаковых пультов:** без уникального serial и при одинаковом
  дескрипторе/VID:PID они получают общий ключ и общую запись калибровки (`shared=1`),
  что явно показывается в UI предупреждением.
- **Политика калибровки:** `hid__device_calibration_required()` возвращает 1 только для
  физического HIDAPI/SDL-joystick устройства (path не `virtual://`); клавиатура,
  виртуальный/REPLAY, WebHID/Gamepad и тестовый/синтетический ввод не требуют
  калибровки. Клавиатурный backend исключён из ключей (`hid__device_key_active()<0`,
  приложение использует `test:default`). Тестовый/синтетический источник —
  `test:default` (kind `test`, `shared=0`).
- **Перф/тик:** расчёт ключа и hash — только на open/refresh вне горячего тика; в тике
  добавлена лишь проверка флага блокировки в `mt_app`.
- **Тесты:** `test_t144_device_keys_and_policy` в `tests/unit/test_platform_hid.c`
  (serial/generic/дубликат, descriptor- и path-fallback, общий ключ, test key,
  классификация required для HIDAPI/SDL/web/keyboard/REPLAY/virtual). `platform_hid_unit`
  PASS.

## 9. T-145 — HID hot plug: смена устройства/порта, переподключение и безопасное состояние (2026-12-22)

- **Идентичность устройства в hot-plug (`platform_hid.c`):** кроме `path` кэш/снимок
  отслеживает подпись устройства (`hid_hp_identity`: path + serial + product + VID:PID +
  usage + backend + release/interface). Замена устройства на том же USB-порту (тот же
  path, другой serial/VID:PID) даёт события `attached+detached+switched` и переоткрытие;
  `hid_hotplug_reconcile` проверяет активное устройство по path+идентичности.
  `platform_hid_backend_desktop.c` (`hid_device_same`) также сравнивает serial/версию/
  интерфейс/шину, поэтому watcher обновляет снимок при подмене на том же порту.
- **Переподключение на другом порту / выбор по ключу T-144:** `hid__hotplug_set_preference`
  и `hid__hotplug_select` запоминают стабильный ключ предпочитаемого устройства
  (`hp_pref_key`); `hid_hotplug_pref_index()` ищет сначала по path, затем по ключу
  (`serial:`/`desc:`), поэтому пульт, вернувшийся на другой USB-порт, автоматически
  выбирается снова; `hp_pref_path` обновляется на фактический path. Для десктопного
  HIDAPI-потока `hid_reopen_hidapi()` при пустом VID/PID в конфиге берёт VID/PID из
  открытого `info`.
- **Безопасное состояние:** при отключении активного пульта без альтернативы и без
  keyboard-fallback устройство закрывается (`device_open=0`), `hid_tick_begin` отдаёт
  `VALID|FAILSAFE|DISCONNECTED`, `hid_to_rc` — нейтральный кадр (roll/pitch/yaw 1500,
  газ 1000). При `HID_OPEN_KEYBOARD_FALLBACK` включается клавиатурный backend; его газ
  по умолчанию теперь в минимуме (-1 → 1000 мкс, Shift поднимает, Ctrl снижает), поэтому
  отключение пульта не оставляет «висящий» газ в центре. Клавиатура/virtual:// остаются
  исключениями T-144 (`hid__device_calibration_required()==0`).
- **Тестовый хук:** `hid__hotplug_debug_set_calibration_required(1)` эмулирует физический
  пульт для debug-устройств (`HID_BACKEND_REPLAY` с не-`virtual://` path) — нужен для
  сценария/тестов hotplugcal без реального устройства; клавиатура и `virtual://`
  исключены.
- **Тесты:** `test_t145_hotplug_flow` в `tests/unit/test_platform_hid.c` — замена на
  том же порту, смена порта с возвратом по `serial:`-ключу, отключение → keyboard
  fallback с газом 1000 (исключение T-144), ручная клавиатура не перехватывается,
  отключение без fallback → failsafe/нейтраль → переподключение, `virtual://`-исключение.
  `platform_hid_unit` PASS (5585 проверок в headless/virtual-only сборке).
