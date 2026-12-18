# ADR-037 — SDL3 3.4.22 как кроссплатформенный слой и встроенный HIDAPI для desktop HID (OQ-2)

**Дата:** 2026-12-18. **Статус:** принято оркестратором по решению PO (Stage 4).

## Контекст
Открытый вопрос OQ-2 (`docs/STATUS.md`): SDL3 отсутствует в репозитории, а для T-073
(`platform_hid`) нужен desktop-бэкенд HID для пульта ELRS/Crossfire (USB HID, 1 кГц, бюджет
задержки C7 ≤4 мс на desktop), fallback для геймпадов и клавиатуры. Варианты — вендорить
SDL3 3.4.22 со встроенным HIDAPI, взять отдельный hidapi 0.14/0.15 или написать собственный
HID-бэкенд (Win32 HID + Linux hidraw/evdev).

Дополнительно SDL3 — целевой кроссплатформенный слой проекта по `research/00_MASTER_ARCHITECTURE.md`
и `research/01_engine_stack`: окно/события/GL-контекст, ввод (клавиатура/мышь/геймпад/HIDAPI),
аудио (`audio_synth`/`platform_audio`, post-MVP — в MVP звука нет), потоки/системные
возможности, а также Emscripten-путь для Stage 5. Stage 3 использует встроенный GL-loader без
SDL3 как временное отклонение (ADR-028), которое не отменяет SDL3 как целевой стек для
интерактивного окна/UI в Stage 4.

Данные research:
- `research/07_hid_audio/hid_design.md` §1: SDL3 HIDAPI — 1000 Гц, `SDL_hid_read_timeout(..., 1)`,
  0.2–0.8 мс до приложения (оценка), hot-plug `SDL_hid_device_change_count`,
  `SDL_hid_get_report_descriptor`, 0 КБ новых зависимостей (код hidapi уже в SDL3, ~60–80 КБ);
  отдельный hidapi — +50–70 КБ, нужен `libudev`; `SDL_Joystick`/Gamepad — 16.7 мс @60 Гц, только
  fallback (XInput/BLE), не для ELRS.
- `research/01_engine_stack/report.md`: SDL3 3.4.22 (zlib), `SDL3.dll` — 2.74 МБ, статическая
  `libSDL3.a` (mingw x64, все подсистемы) — 6.13 МБ (измерено); бинарь Windows x64 ~5–5.8 МБ.
- VRAM: SDL3 не создаёт текстур — вклад в VRAM 0; HID-поток 1 кГц даёт малую нагрузку CPU
  (оценка, замер — в T-073); аудио-тракт (post-MVP) — отдельная оценка 1.5–2.5 % CPU Medium.

## Решение
1. **Вендорить SDL3 3.4.22** (pin) в `third_party/SDL` как единственную зависимость
   платформенного слоя (git submodule или эквивалентный vendor-механизм с фиксацией тега/коммита;
   конкретный commit фиксируется при добавлении). Лицензия zlib; добавить текст/атрибуцию в
   `LICENSES/` и обновить `SOURCE_OFFER.md`/лицензионный пакет до релиза.
2. **Сборка:** SDL3 подключается только к платформенным/прикладным целям (`mt_platform`,
   `platform_hid`, `mt_app`, window/input/audio targets), не к core/fc-библиотекам. CMake-опция
   `MT_ENABLE_SDL` (по умолчанию ON для desktop/интерактивных целей), статическая сборка SDL3
   (`SDL3::SDL3-static` / `SDL3::SDL3`), `SDL_HIDAPI=ON` (не отключать
   `SDL_HIDAPI_DISABLED`), на Linux — `libudev-dev`; Windows дополнительных библиотек не требует;
   для Emscripten — сборка SDL3 в web-цель Stage 5. Детерминированные unit-тесты
   `platform_hid` должны собираться без SDL (`-DMT_HID_VIRTUAL_ONLY=1`).
3. **Desktop HID-бэкенд:** использовать **HIDAPI из SDL3** (`<SDL3/SDL_hidapi.h>` только в
   `platform_hid_desktop.c`; публичный `include/mt_api/platform_hid.h` не меняется):
   `SDL_hid_init/enumerate/open_path/get_report_descriptor/read_timeout/close/device_change_count`;
   свой поток опроса 1 кГц через `SDL_CreateThread` (или pthread на Linux), SPSC-кольцо 32×64 Б,
   ZOH на тик, ≤1 сэмпла на тик, профили/калибровка JSON. `SDL_Joystick`/Gamepad — только
   fallback для устройств вне raw HID (XInput/BLE) с пометкой «медленный источник»; клавиатура —
   события SDL. Web (Stage 5): WebHID → Gamepad → клавиатура через JS-глю (Emscripten),
   `requestDevice` вызывается из DOM-жеста/колбэка SDL.
4. **Остальные функции SDL3:** окно/события/GL-контекст и ввод клавиатуры/мыши для `ui_layer`
   (T-074) и `mt_app` (T-075/T-076); аудио — `platform_audio`/`audio_synth` в post-MVP; для web —
   SDL3/Emscripten окно/события/GL. Встроенный GL-loader Stage 3 (ADR-028) остаётся для
   headless-рендера/тестов и может быть заменён/дополнен SDL3-окном в T-075 без изменения
   `include/mt_api/*`.
5. **Детерминизм и границы:** SDL3/SDL-заголовки не появляются в `core_*`, `fc_sitl`, публичных
   `include/mt_api/*` (кроме существующего `mt_platform.h`); live-ввод недетерминирован по
   приходу, реплей пишет уже разрешённый tick-stamped поток (R15); `platform_hid` не влияет на
   `cp_state_hash`/`fc_state_hash` иначе как через `hid_to_rc`.

## Рассмотренные альтернативы
| Вариант | Разработка | Память/размер | CPU/VRAM | Вердикт |
|---|---|---|---|---|
| **SDL3 3.4.22 + встроенный HIDAPI (выбран)** | Интеграция/сборка SDL3 один раз; переиспользуется для окна, UI-ввода, геймпада, аудио, Web; HID-слой ~60–80 КБ | +~1–2 МБ пакета (оценка; `SDL3.dll` 2.74 МБ, статическая 6.13 МБ); RAM в рантайме не измерялась | VRAM 0; HID-поток 1 кГц — малая нагрузка (оценка) | **принят** |
| Отдельный hidapi 0.14/0.15 | Дублирует HIDAPI SDL3; +50–70 КБ; `libudev` на Linux; нет WASM; вариант лицензии BSD/GPL | Меньше SDL3, но окно/ввод/аудио/Web всё равно отдельно | Сопоставимо | отклонён |
| Собственный Win32 HID + Linux hidraw/evdev | Два нативных бэкенда, парсер дескриптора, hot-plug (WM_DEVICECHANGE/udev), udev-правила, тесты; SDL3 всё равно понадобится для окна/UI/аудио | Без SDL3 меньше, но только если отказываться от SDL3 целиком | Сопоставимо | отклонён |
| Только `SDL_Joystick`/Gamepad | Проще, но 16.7 мс @60 Гц > бюджета C7 4 мс для ELRS | 0 | — | отклонён как основной; только fallback |
| Отказ от SDL3 полностью | Нужны свои окно/события/ввод/аудио/Web-слой; дороже суммарно | Экономия ~1–2 МБ | — | отклонён |

## Влияние
- **T-073 разблокирована:** зависимость OQ-2 закрыта; T-073 реализует `platform_hid` на
  SDL3 HIDAPI + fallback/калибровку/тесты, замер задержки ≤4 мс и CPU/RAM.
- **T-075/T-074/T-076/Stage 5:** получают SDL3 для окна, событий, клавиатуры/мыши, геймпада и
  (позже) аудио; Emscripten-путь готовится в Stage 5.
- **Бинарь/пакет (C6):** SDL3 добавляет ~1–2 МБ (оценка) при лимите дистрибутива <100 МиБ;
  лицензия zlib совместима с GPL-3.0-or-later; обновить `LICENSES/README.md`,
  `SOURCE_OFFER.md`, лицензионный пакет.
- **CI/сборка:** Windows/Linux — сборка SDL3 (Linux `libudev-dev`); web — Emscripten-цель
  Stage 5; `check_deps.py` разрешает `SDL3/` только платформенным/прикладным модулям.
- **VRAM:** без изменений (0 для SDL3/HID); CPU: без изменений в core/fc, добавляется один
  HID-поток 1 кГц и event pump окна.

## Открытые вопросы и проверка
- Зафиксировать точный commit/тег SDL3 3.4.22 и проверить сборку на Windows/Linux/Emscripten
  в T-073/Stage 5; измерить реальные RAM/CPU HID-потока и задержку (p99) на целевом железе.
- Проверить работу HIDAPI с EdgeTX/ELRS-пультами и udev-правилами `uaccess` на Linux; BLE HID
  на Windows — через Gamepad fallback (отметка «медленный источник»).
- Юридический review и включение текста лицензии SDL3 в `LICENSES/` — до релиза (Stage 6).
- `include/mt_api/*` не изменяется; при необходимости новых событий/настроек UI — отдельный
  append-only ADR.
