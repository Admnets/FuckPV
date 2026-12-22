/* ui_text.c — localization tables, deterministic formatting, font metrics. */
#include "ui_internal.h"
#include "ui_font_data.h"

#include <string.h>

typedef struct {
    const char *key;
    const char *ru;
    const char *en;
} ui_tr_entry;

static const ui_tr_entry g_tr[] = {
    {"app.title", "FUCKPV // FPV ТРЕНАЖЁР", "FUCKPV // FPV SIM"},
    {"app.subtitle", "СВОБОДНЫЙ ПОЛЁТ · v0.1 MVP", "FREE FLIGHT · v0.1 MVP"},
    {"app.lang", "ЯЗЫК", "LANG"},
    {"app.mode_free", "СВОБОДНЫЙ ПОЛЁТ", "FREE FLIGHT"},
    {"menu.main", "ГЛАВНОЕ МЕНЮ", "MAIN MENU"},
    {"menu.flight", "ПОЛЁТ", "FLY"},
    {"menu.garage", "ГАРАЖ", "GARAGE"},
    {"menu.records", "РЕКОРДЫ", "RECORDS"},
    {"menu.settings", "НАСТРОЙКИ", "SETTINGS"},
    {"menu.quit", "ВЫХОД", "QUIT"},
    {"menu.preset", "ПРЕСЕТ", "PRESET"},
    {"menu.fly_hint", "ПРЕСЕТ И УРОВЕНЬ", "PRESET & LEVEL"},
    {"menu.settings_hint", "ИНТЕРФЕЙС · ГРАФИКА · ВВОД", "INTERFACE · GRAPHICS · INPUT"},
    {"menu.quit_hint", "ЗАКРЫТЬ ТРЕНАЖЁР", "CLOSE SIMULATOR"},
    {"menu.post_mvp_note", "Гараж, гонка, рекорды, звук — post-MVP.",
     "Garage, race, records, audio — post-MVP."},
    {"menu.note", "Enter — открыть · Esc — выход из приложения · L — язык",
     "Enter — open · Esc — quit app · L — language"},
    {"preset.active", "ТЕКУЩИЙ ПРЕСЕТ", "ACTIVE PRESET"},
    {"preset.auw", "AUW", "AUW"},
    {"preset.tw", "T/W", "T/W"},
    {"preset.time_mix", "ВРЕМЯ (МИКС)", "TIME (MIXED)"},
    {"preset.class", "КЛАСС", "CLASS"},
    {"preset.level", "УРОВЕНЬ", "LEVEL"},
    {"preset.input", "ВВОД", "INPUT"},
    {"preset.osd", "OSD", "OSD"},
    {"preset.osd_readable", "ЧИТАЕМЫЙ", "READABLE"},
    {"preset.input_keyboard", "КЛАВИАТУРА", "KEYBOARD"},
    {"preset.input_hid", "HID-ПУЛЬТ", "HID RADIO"},
    {"preset.note",
     "Пресеты 3\" / 5\" / 7\" выбираются на экране УРОВНИ. Профиль камеры и OSD — в НАСТРОЙКАХ.",
     "Presets 3\" / 5\" / 7\" are selected on LEVELS. Camera profile and OSD are in SETTINGS."},
    {"preset.name_3", "3\" CINEWHOOP", "3\" CINEWHOOP"},
    {"preset.name_5", "5\" FREESTYLE", "5\" FREESTYLE"},
    {"preset.name_7", "7\" LONG-RANGE", "7\" LONG-RANGE"},
    {"preset.sub_3", "1404 4600KV · 4S 850 LiPo · 3×2.5×3", "1404 4600KV · 4S 850 LiPo · 3×2.5×3"},
    {"preset.sub_5", "2306 1750KV · 6S 1300 LiPo · 51466", "2306 1750KV · 6S 1300 LiPo · 51466"},
    {"preset.sub_7", "2807 1300KV · 6S Li-Ion P45B 4.5 Ач · 7×4×3",
     "2807 1300KV · 6S Li-Ion P45B 4.5 Ah · 7×4×3"},
    {"preset.meta_3", "AUW 275 г · T/W ≈5.6 · VTX 23 дБм", "AUW 275 g · T/W ≈5.6 · VTX 23 dBm"},
    {"preset.meta_5", "AUW 600 г · T/W 9.3 · VTX 27 дБм", "AUW 600 g · T/W 9.3 · VTX 27 dBm"},
    {"preset.meta_7", "AUW 940 г · T/W ≈5.2 · VTX 30 дБм", "AUW 940 g · T/W ≈5.2 · VTX 30 dBm"},
    {"preset.selected", "ВЫБРАНО", "SELECTED"},
    {"levels.title", "УРОВНИ", "LEVELS"},
    {"levels.subtitle", "ПРЕСЕТ → УРОВЕНЬ", "PRESET → LEVEL"},
    {"levels.mode", "РЕЖИМ: СВОБОДНЫЙ ПОЛЁТ", "MODE: FREE FLIGHT"},
    {"levels.preset", "ПРЕСЕТ ДРОНА", "DRONE PRESET"},
    {"levels.preset_note",
     "Пресет применяется к следующему полёту. VTX/антенна задаются пресетом (T-082).",
     "The preset applies to the next flight. VTX/antenna come from the preset (T-082)."},
    {"levels.level", "УРОВЕНЬ", "LEVEL"},
    {"levels.ring_name", "«КОЛЬЦО»", "\"RING\""},
    {"levels.bando_name", "«ПРОМЗОНА»", "\"BANDO\""},
    {"levels.ring_sub", "Арена 160×160 м · 6 ворот-пропов · петля 289,5 м · открытый бетон",
     "160×160 m arena · 6 gate props · 289.5 m loop · open concrete"},
    {"levels.bando_sub", "Дворы, склады и ангары · крытые проходы · близкие препятствия",
     "Yards, warehouses and hangars · covered passages · tight obstacles"},
    {"levels.type", "ТИП ", "TYPE "},
    {"levels.difficulty", "СЛОЖНОСТЬ ", "DIFFICULTY "},
    {"levels.fly_tag", "ENTER → ЛЕТАТЬ", "ENTER → FLY"},
    {"levels.note", "Оба уровня доступны сразу. Гонка, таймер и рекорды — post-MVP.",
     "Both levels are available at once. Race, timer and records are post-MVP."},
    {"levels.empty", "Нет уровней", "No levels"},
    {"garage.title", "ГАРАЖ", "GARAGE"},
    {"garage.tab.frame", "РАМА", "FRAME"},
    {"garage.tab.motors", "МОТОРЫ", "MOTORS"},
    {"garage.tab.props", "ПРОПЫ", "PROPS"},
    {"garage.tab.battery", "АКБ", "BATTERY"},
    {"garage.tab.esc", "ESC", "ESC"},
    {"garage.tab.camera", "КАМЕРА/VTX", "CAMERA/VTX"},
    {"garage.tab.summary", "СВОДКА", "SUMMARY"},
    {"garage.summary", "СВОДКА", "SUMMARY"},
    {"garage.auw", "AUW", "AUW"},
    {"garage.dry_mass", "СУХАЯ МАССА", "DRY MASS"},
    {"garage.thrust", "ТЯГА (4)", "THRUST (4)"},
    {"garage.tw", "T/W", "T/W"},
    {"garage.hover", "ГАЗ ВИСЕНИЯ", "HOVER THR."},
    {"garage.peak_current", "ТОК ПИК", "PEAK CURRENT"},
    {"garage.flight_hover", "ВРЕМЯ (ВИС.)", "TIME (HOVER)"},
    {"garage.flight_mixed", "ВРЕМЯ (МИКС)", "TIME (MIXED)"},
    {"garage.disk", "ДИСК. НАГРУЗКА", "DISK LOADING"},
    {"garage.status", "СТАТУС", "STATUS"},
    {"garage.can_fly", "К ПОЛЁТУ ГОТОВ", "READY TO FLY"},
    {"garage.no_fly", "ЕСТЬ ОШИБКИ", "HAS ERRORS"},
    {"garage.warn", "ПРЕДУПРЕЖДЕНИЕ", "WARNING"},
    {"garage.error", "ОШИБКА", "ERROR"},
    {"garage.mount", "КРЕПЁЖ", "MOUNT"},
    {"garage.stack", "СТЕК", "STACK"},
    {"garage.max_prop", "МАКС. ПРОП", "MAX PROP"},
    {"garage.postmvp_note",
     "ДИЗАЙН-МАКЕТ POST-MVP · 6 ВКЛАДОК (= UI_MAX_TABS) · СВОДКА — ПОСТОЯННАЯ ПАНЕЛЬ.",
     "POST-MVP MOCKUP · 6 TABS (= UI_MAX_TABS) · SUMMARY IS A PERMANENT PANEL."},
    {"garage.summary_note", "Сводка — постоянная панель (не вкладка).",
     "Summary is a permanent panel (not a tab)."},
    {"chk.prop_fit", "Проп не влезает в раму", "Prop does not fit frame"},
    {"chk.crate", "C-rate ниже пикового тока", "C-rate below peak current"},
    {"chk.esc_v", "Напряжение выше предела ESC", "Voltage above ESC limit"},
    {"chk.tw", "Слишком низкая тяговооружённость", "Thrust-to-weight too low"},
    {"chk.temp", "Перегрев мотора", "Motor overheating"},
    {"chk.short", "Малое время полёта", "Short flight time"},
    {"chk.part_missing", "Не выбрана деталь", "Part not selected"},
    {"chk.mount", "Крепёж не совпадает", "Mount mismatch"},
    {"chk.motor_v", "Напряжение выше предела мотора", "Voltage above motor limit"},
    {"chk.esc_i", "Ток выше предела ESC", "Current above ESC limit"},
    {"chk.pload", "Проп перегружает мотор", "Prop overloads motor"},
    {"chk.btemp", "Перегрев АКБ", "Battery overheating"},
    {"chk.disk", "Высокая нагрузка на диск", "High disk loading"},
    {"chk.tip", "Высокая скорость кончика", "High tip speed"},
    {"chk.weight", "Слишком тяжёлая сборка", "Build too heavy"},
    {"chk.vtx", "Напряжение вне диапазона VTX", "Voltage outside VTX range"},
    {"flight.live", "FUCKPV // LIVE", "FUCKPV // LIVE"},
    {"flight.osd_prefix", "OSD: ", "OSD: "},
    {"flight.osd_note",
     "OSD 30×16 — буфер FC (read-only), проход RR_FLAG_OSD; не команды ui_layer.",
     "OSD 30×16 — FC buffer (read-only), RR_FLAG_OSD pass; not ui_layer commands."},
    {"flight.osd_hidden", "OSD СКРЫТ", "OSD HIDDEN"},
    {"flight.pause", "пауза", "pause"},
    {"flight.restart", "рестарт", "restart"},
    {"flight.osd", "OSD", "OSD"},
    {"flight.stats", "статистика", "stats"},
    {"flight.lap", "Круг", "Lap"},
    {"flight.rec", "ЗАПИСЬ", "REC"},
    {"flight.hud_left", "L · ГАЗ/РЫСК", "L · THR/YAW"},
    {"flight.hud_right", "R · КРЕН/ТАНГАЖ", "R · ROLL/PITCH"},
    {"flight.armed", "ARMED", "ARMED"},
    {"flight.disarmed", "DISARMED", "DISARMED"},
    {"flight.mode", "MODE", "MODE"},
    {"flight.edge", "КРАЙ", "EDGE"},
    {"flight.corner", "УГОЛ", "CORNER"},
    {"pause.title", "ПАУЗА", "PAUSED"},
    {"pause.resume", "ПРОДОЛЖИТЬ", "RESUME"},
    {"pause.restart", "РЕСТАРТ", "RESTART"},
    {"pause.settings", "НАСТРОЙКИ", "SETTINGS"},
    {"pause.garage", "ГАРАЖ (POST-MVP)", "GARAGE (POST-MVP)"},
    {"pause.exit", "ВЫЙТИ В МЕНЮ", "EXIT TO MENU"},
    {"pause.exit_hint", "Смена дрона недоступна в гонке", "Drone change disabled in race"},
    {"pause.note",
     "Пауза замораживает симуляцию на текущем тике. Анимации UI идут по презентационному тику.",
     "Pause freezes the simulation at the current tick. UI animations run on the presentation "
     "tick."},
    {"modal.restart", "ПЕРЕЗАПУСТИТЬ ПОЛЁТ?", "RESTART FLIGHT?"},
    {"modal.exit", "ВЫЙТИ В МЕНЮ?", "EXIT TO MENU?"},
    {"modal.delete", "УДАЛИТЬ ПРЕСЕТ?", "DELETE PRESET?"},
    {"modal.quit", "ВЫЙТИ ИЗ ПРИЛОЖЕНИЯ?", "QUIT THE APP?"},
    {"modal.yes", "ДА", "YES"},
    {"modal.no", "ОТМЕНА", "CANCEL"},
    {"modal.yes_exit", "ДА, ВЫЙТИ", "YES, EXIT"},
    {"modal.restart_ok", "РЕСТАРТ", "RESTART"},
    {"modal.delete_ok", "УДАЛИТЬ", "DELETE"},
    {"modal.quit_ok", "ВЫХОД", "QUIT"},
    {"modal.exit_body",
     "Полёт будет остановлен. Текущая сессия не сохраняется (в MVP нет рекордов и таймера).",
     "The flight will stop. The current session is not saved (MVP has no records or timer)."},
    {"modal.exit_hint", "Фокус по умолчанию — «Отмена» (защита от случайного выхода).",
     "Default focus is Cancel (guards against accidental exit)."},
    {"modal.restart_body", "Полёт начнётся заново с той же точки старта и тем же seed.",
     "The flight restarts from the same spawn point with the same seed."},
    {"modal.restart_hint", "Показывается, если flight_ticks > 3 с; иначе рестарт сразу.",
     "Shown when flight_ticks > 3 s; otherwise restart is immediate."},
    {"modal.delete_body", "Пользовательский пресет будет удалён без возможности восстановления.",
     "The user preset will be deleted permanently."},
    {"modal.delete_hint", "Фокус по умолчанию — «Отмена».", "Default focus is Cancel."},
    {"modal.quit_body", "Настройки и выбранные пресет/уровень будут сохранены.",
     "Settings and the selected preset/level will be saved."},
    {"modal.quit_hint", "Фокус по умолчанию — «Отмена». Выход через UI_REQ_QUIT_APP.",
     "Default focus is Cancel. Quit is requested via UI_REQ_QUIT_APP."},
    {"modal.error_banner", "! ОШИБКА: УРОВЕНЬ НЕ НАЙДЕН", "! ERROR: LEVEL NOT FOUND"},
    {"modal.banner_note", "Некритичная ошибка: баннер/тост, фокус не блокируется.",
     "Non-critical error: banner/toast, focus stays usable."},
    {"modal.focus_hint", "Фокус по умолчанию — «Отмена».", "Default focus is Cancel."},
    {"results.title", "ПОЛЁТ ЗАВЕРШЁН", "FLIGHT COMPLETE"},
    {"results.crashed", "КРЭШ", "CRASHED"},
    {"results.new_record", "НОВЫЙ РЕКОРД !", "NEW RECORD !"},
    {"results.tab.overview", "Обзор", "Overview"},
    {"results.tab.laps", "Круги", "Laps"},
    {"results.tab.graph", "График", "Graph"},
    {"results.repeat", "Повторить", "Retry"},
    {"results.next", "Следующий уровень", "Next level"},
    {"results.to_menu", "В меню", "To menu"},
    {"results.distance", "Дистанция", "Distance"},
    {"results.max_speed", "Макс. скорость", "Top speed"},
    {"results.avg_speed", "Средняя", "Average"},
    {"results.energy", "Энергия", "Energy"},
    {"results.efficiency", "Расход", "Efficiency"},
    {"results.min_cell", "Мин. напр.", "Min cell"},
    {"results.time", "Время", "Time"},
    {"results.best_lap", "Лучший круг", "Best lap"},
    {"results.laps", "Круги", "Laps"},
    {"results.gates", "Ворота", "Gates"},
    {"results.crashes", "Крэши", "Crashes"},
    {"results.avg_throttle", "Газ средний", "Avg throttle"},
    {"results.race", "Трасса", "Track"},
    {"results.drone", "Дрон", "Drone"},
    {"results.energy_wh", "Энергия", "Energy"},
    {"results.max_current", "Макс. ток", "Max current"},
    {"results.esc_temp", "Темп. ESC", "ESC temp"},
    {"results.lap_col", "# / ВРЕМЯ / ДЕЛЬТА / СКОРОСТЬ", "# / TIME / DELTA / SPEED"},
    {"results.graph_empty", "Нет данных графика", "No graph data"},
    {"rec.title", "РЕКОРДЫ", "RECORDS"},
    {"rec.level", "УРОВЕНЬ", "LEVEL"},
    {"rec.class", "КЛАСС", "CLASS"},
    {"rec.time", "ВРЕМЯ", "TIME"},
    {"rec.lap", "КРУГ", "LAP"},
    {"rec.speed", "СКОРОСТЬ", "SPEED"},
    {"rec.drone", "ДРОН", "DRONE"},
    {"rec.empty", "Рекордов пока нет", "No records yet"},
    {"rec.filter.all", "Все", "All"},
    {"rec.filter.race", "Гонки", "Race"},
    {"rec.filter.free", "Фристайл", "Freestyle"},
    {"rec.note", "Оба уровня доступны сразу. Рекорды — post-MVP.",
     "Both levels are available at once. Records are post-MVP."},
    {"rec.class_race", "гонка", "race"},
    {"rec.class_free", "фристайл", "freestyle"},
    {"set.title", "НАСТРОЙКИ", "SETTINGS"},
    {"set.tab.ui", "ИНТЕРФЕЙС", "INTERFACE"},
    {"set.tab.gfx", "ГРАФИКА", "GRAPHICS"},
    {"set.tab.input", "ВВОД", "INPUT"},
    {"set.tab.drone", "ДРОН / VTX", "DRONE / VTX"},
    {"set.tab.a11y", "ДОСТУПНОСТЬ", "ACCESSIBILITY"},
    {"set.tab.sys", "СИСТЕМА", "SYSTEM"},
    {"set.tab.audio", "ЗВУК", "AUDIO"},
    {"set.ui", "ИНТЕРФЕЙС", "INTERFACE"},
    {"set.gfx", "ГРАФИКА / ВИДЕО", "GRAPHICS / VIDEO"},
    {"set.input", "ВВОД / УПРАВЛЕНИЕ", "INPUT / CONTROL"},
    {"set.drone", "ДРОН · КАМЕРА · VTX", "DRONE · CAMERA · VTX"},
    {"set.a11y", "ДОСТУПНОСТЬ", "ACCESSIBILITY"},
    {"set.sys", "СИСТЕМА / О ПРОГРАММЕ", "SYSTEM / ABOUT"},
    {"set.lang", "Язык", "Language"},
    {"set.units", "Единицы", "Units"},
    {"set.hud_scale", "Масштаб HUD", "HUD scale"},
    {"set.osd_alpha", "Прозрачность OSD", "OSD opacity"},
    {"set.hints", "Подсказки", "Hints"},
    {"set.show_fps", "Показывать FPS", "Show FPS"},
    {"set.anim", "Анимации UI", "UI animations"},
    {"set.audio", "Звук", "Audio"},
    {"set.audio_off", "ВЫКЛ · POST-MVP", "OFF · POST-MVP"},
    {"set.resolution", "Разрешение", "Resolution"},
    {"set.window_mode", "Режим окна", "Window mode"},
    {"set.quality", "Качество", "Quality"},
    {"gfx.preset", "Пресет графики", "Graphics preset"},
    {"gfx.reset", "Сброс к пресету", "Reset to preset"},
    {"gfx.reset_action", "СБРОСИТЬ К ПРЕСЕТУ", "RESET TO PRESET"},
    {"gfx.internal_scale", "Внутренний масштаб", "Internal scale"},
    {"gfx.render_quality", "Профиль рендера", "Render profile"},
    {"gfx.post", "Постобработка", "Post-processing"},
    {"gfx.post_optics", "Проход: оптика", "Pass: optics"},
    {"gfx.post_vtx", "Проход: VTX", "Pass: VTX"},
    {"gfx.post_grade", "Проход: грейд", "Pass: grade"},
    {"gfx.fx_agc", "Эффект: AGC", "Effect: AGC"},
    {"gfx.fx_crt", "Эффект: CRT/скан-линии", "Effect: CRT/scanlines"},
    {"gfx.fx_vignette", "Эффект: виньетка", "Effect: vignette"},
    {"gfx.fx_dither", "Эффект: дизеринг", "Effect: dither"},
    {"gfx.fx_saturation", "Эффект: насыщенность", "Effect: saturation"},
    {"gfx.fx_ca", "Эффект: хром. аберрация", "Effect: chroma aberration"},
    {"gfx.vis_mode", "Visibility prep", "Visibility prep"},
    {"gfx.vis_contrast", "Visibility: контраст", "Visibility: contrast"},
    {"gfx.vis_presharp", "Visibility: резкость", "Visibility: presharp"},
    {"gfx.preset_performance", "ПРОИЗВОДИТЕЛЬНОСТЬ", "PERFORMANCE"},
    {"gfx.preset_competitive", "СОРЕВНОВАТЕЛЬНЫЙ", "COMPETITIVE"},
    {"gfx.preset_balanced", "СБАЛАНСИРОВАННЫЙ", "BALANCED"},
    {"gfx.preset_quality", "КАЧЕСТВО", "QUALITY"},
    {"gfx.preset_high", "ВЫСОКОЕ", "HIGH"},
    {"gfx.preset_ultra", "УЛЬТРА", "ULTRA"},
    {"gfx.preset_true", "TRUE", "TRUE"},
    {"gfx.preset_custom", "ПОЛЬЗОВАТЕЛЬСКИЙ", "CUSTOM"},
    {"gfx.vis_val_off", "ВЫКЛ", "OFF"},
    {"gfx.vis_val_contrast", "КОНТРАСТ", "CONTRAST"},
    {"gfx.vis_val_presharp", "РЕЗКОСТЬ", "PRESHARP"},
    {"gfx.vis_val_contrast_presharp", "КОНТРАСТ+РЕЗКОСТЬ", "CONTRAST+PRESHARP"},
    {"gfx.tip_preset_performance",
     "Дефолт слабых GPU и 9600 GT: 25 % RT + visibility contrast and presharp. 60+ FPS по "
     "RESEARCH-09 на 9600 GT; на другой машине зависит от GPU.",
     "Weak GPU / 9600 GT default: 25 % RT + visibility contrast and presharp. 60+ FPS per "
     "RESEARCH-09 on 9600 GT; on other machines it depends on the GPU."},
    {"gfx.tip_preset_competitive",
     "30 % RT + лёгкие FPV-эффекты (виньетка/AGC) + visibility prep. Ориентир 9600 GT: 66–83 FPS "
     "(RESEARCH-09).",
     "30 % RT + light FPV effects (vignette/AGC) + visibility prep. 9600 GT reference: 66–83 FPS "
     "(RESEARCH-09)."},
    {"gfx.tip_preset_balanced",
     "35 % RT + FPV-эффекты и дизеринг + visibility prep. На 9600 GT 60+ не гарантируется в bando.",
     "35 % RT + FPV effects and dither + visibility prep. 60+ is not guaranteed in bando on 9600 "
     "GT."},
    {"gfx.tip_preset_quality",
     "40 % RT + FPV-эффекты/дизеринг + visibility prep. Для средних GPU; на 9600 GT с оговоркой.",
     "40 % RT + FPV effects/dither + visibility prep. For mid GPUs; on 9600 GT with a caveat."},
    {"gfx.tip_preset_high",
     "50 % RT + полный FPV-пост без scanlines + visibility prep. На 9600 GT ~48 FPS (не 60+); "
     "для средних/сильных GPU.",
     "50 % RT + full FPV post without scanlines + visibility prep. ~48 FPS on 9600 GT (not 60+); "
     "for mid/high GPUs."},
    {"gfx.tip_preset_ultra",
     "100 % native + полный пост (CA/AGC/CRT/scanlines/dither). Только вручную; на 9600 GT "
     "~13–16 FPS (не 60+).",
     "100 % native + full post (CA/AGC/CRT/scanlines/dither). Manual only; ~13–16 FPS on 9600 GT "
     "(not 60+)."},
    {"gfx.tip_preset_true",
     "100 % native + SSAA 1.25× (внутренний RT 125 %) + полный пост. Эталон; только вручную, "
     "на 9600 GT < 60 FPS.",
     "100 % native + 1.25× SSAA (125 % internal RT) + full post. Reference; manual only, "
     "< 60 FPS on 9600 GT."},
    {"gfx.tip_preset_custom",
     "Пользовательский: значения отличаются от пресета. Сброс к пресету — строка «Сбросить к "
     "пресету».",
     "Custom: values differ from the preset. Use Reset to preset to return."},
    {"gfx.scale_tip",
     "Внутренний масштаб RT 25–200 % (25 % = 480×270 при 1080p; 125 % = SSAA 1.25×). "
     "Применяется сразу.",
     "Internal RT scale 25–200 % (25 % = 480×270 at 1080p; 125 % = 1.25× SSAA). Applies live."},
    {"gfx.post_tip",
     "Общий выключатель постобработки: ВЫКЛ = NO_POST (максимальный FPS, без эффектов), "
     "ниже — отдельные проходы и эффекты.",
     "Master post-processing switch: OFF = NO_POST (max FPS, no effects); per-pass and per-effect "
     "toggles below."},
    {"gfx.vis_tip",
     "Source-res visibility prep в post_optics (25–99 % RT): contrast и/или presharp; на 100 "
     "%/SSAA "
     "— no-op. Силы 0–2.",
     "Source-res visibility prep in post_optics (25–99 % RT): contrast and/or presharp; no-op at "
     "100 %/SSAA. Strengths 0–2."},
    {"gfx.window_tip",
     "Режим окна не привязан к пресету и применяется при следующем запуске. Window добавляет "
     "~9–13 мс present на слабых GPU.",
     "Window mode is independent of presets and applies on the next launch. Window adds ~9–13 ms "
     "present cost on weak GPUs."},
    {"gfx.cam_tip",
     "Профиль камеры P1–P5 подключается к линзе рендера (FOV/дисторсия) и хранится в "
     "settings_graphics.json.",
     "Camera profile P1–P5 drives the render lens (FOV/distortion) and is stored in "
     "settings_graphics.json."},
    {"gfx.notes_title", "ПОДСКАЗКИ И ПРЕДУПРЕЖДЕНИЯ", "HINTS AND WARNINGS"},
    {"gfx.note_title", "ПРЕСЕТЫ ГРАФИКИ", "GRAPHICS PRESETS"},
    {"gfx.note_body",
     "7 пресетов: Performance/Competitive/Balanced/Quality/High/Ultra/True; любое изменение "
     "настройки → «Пользовательский» (Custom), сброс возвращает к пресету. Окно/разрешение/VSync "
     "отвязаны от пресетов. Хранится в settings_graphics.json.",
     "7 presets: Performance/Competitive/Balanced/Quality/High/Ultra/True; editing any setting "
     "switches to Custom, reset returns to the preset. Window/resolution/VSync are independent of "
     "presets. Stored in settings_graphics.json."},
    {"gfx.note_first_run",
     "Первый запуск: выбран пресет «Производительность» (25 % + visibility prep).",
     "First run: Performance preset selected (25 % + visibility prep)."},
    {"gfx.note_custom",
     "Пользовательский режим: значения вне пресета; автоматический golden его не покрывает.",
     "Custom mode: values are outside the preset; automatic golden does not cover it."},
    {"gfx.warn_9600_high",
     "GeForce 9600 GT: High ≈ 48 FPS — не 60+ (RESEARCH-09); выбор только вручную.",
     "GeForce 9600 GT: High ≈ 48 FPS — not 60+ (RESEARCH-09); manual choice only."},
    {"gfx.warn_9600_ultra",
     "GeForce 9600 GT: Ultra/True ≈ 13–16 FPS — не для 60+ (RESEARCH-09); выбор только вручную.",
     "GeForce 9600 GT: Ultra/True ≈ 13–16 FPS — not for 60+ (RESEARCH-09); manual choice only."},
    {"gfx.warn_gpu_depends",
     "High/Ultra/True: ожидаемый FPS зависит от GPU; на 9600 GT 60+ не будет.",
     "High/Ultra/True: expected FPS depends on the GPU; 60+ is not expected on 9600 GT."},
    {"gfx.warn_ssaa",
     "SSAA > 100 % (True): тяжелее native; на слабых GPU ожидаемый FPS зависит от GPU.",
     "SSAA > 100 % (True): heavier than native; on weak GPUs expected FPS depends on the GPU."},
    {"gfx.warn_vis_off",
     "Масштаб < 100 % и visibility prep ВЫКЛ: 60+ на слабых GPU/bando не гарантируется, это "
     "Custom.",
     "Scale < 100 % with visibility prep OFF: 60+ on weak GPUs/bando is not guaranteed; this is "
     "Custom."},
    {"gfx.warn_no_post",
     "Постобработка выключена (NO_POST): максимальный FPS, аналоговые эффекты/CRT отключены.",
     "Post-processing is off (NO_POST): maximum FPS, analog effects/CRT disabled."},
    {"gfx.hint_borderless",
     "Для Performance/Competitive рекомендуется borderless/fullscreen (окно добавляет ~9–13 мс).",
     "Borderless/fullscreen is recommended for Performance/Competitive (window adds ~9–13 ms)."},
    {"gfx.note_gpu_weak",
     "Обнаружен слабый GPU/9600 GT: рекомендуется Performance; пресеты не блокируются.",
     "Weak GPU / 9600 GT detected: Performance is recommended; presets are not blocked."},
    {"set.vsync", "VSync", "VSync"},
    {"set.flight_hud", "HUD в полёте", "Flight HUD"},
    {"set.osd", "OSD", "OSD"},
    {"set.osd_mode", "Режим OSD", "OSD mode"},
    {"set.camera_profile", "Профиль камеры", "Camera profile"},
    {"set.scanlines", "Скан-линии", "Scanlines"},
    {"set.crt", "CRT-эффекты", "CRT effects"},
    {"set.device", "Устройство", "Device"},
    {"set.stick_mode", "Режим стиков", "Stick mode"},
    {"set.calibration", "Мастер калибровки", "Calibration wizard"},
    {"set.bindings", "Привязки функций", "Function bindings"},
    {"set.deadzone", "Мёртвая зона", "Deadzone"},
    {"set.trim", "Trim / endpoints", "Trim / endpoints"},
    {"set.dz_roll", "Мёртвая зона: крен", "Deadzone: roll"},
    {"set.dz_pitch", "Мёртвая зона: тангаж", "Deadzone: pitch"},
    {"set.dz_yaw", "Мёртвая зона: рысканье", "Deadzone: yaw"},
    {"set.dz_thr", "Мёртвая зона: газ", "Deadzone: throttle"},
    {"set.trim_roll", "Трим: крен", "Trim: roll"},
    {"set.trim_pitch", "Трим: тангаж", "Trim: pitch"},
    {"set.trim_yaw", "Трим: рысканье", "Trim: yaw"},
    {"set.trim_thr", "Трим: газ", "Trim: throttle"},
    {"set.inv_roll", "Инверсия: крен", "Invert: roll"},
    {"set.inv_pitch", "Инверсия: тангаж", "Invert: pitch"},
    {"set.inv_yaw", "Инверсия: рысканье", "Invert: yaw"},
    {"set.inv_thr", "Инверсия: газ", "Invert: throttle"},
    {"set.reset_cal", "Сбросить калибровку", "Reset calibration"},
    {"set.repeat_delay", "Задержка автоповтора", "Repeat delay"},
    {"set.repeat_rate", "Шаг автоповтора", "Repeat rate"},
    {"set.invert_y", "Инверсия стика Y", "Invert stick Y"},
    {"set.preset", "Пресет дрона", "Drone preset"},
    {"set.vtx_power", "Мощность VTX", "VTX power"},
    {"set.antenna", "Антенна", "Antenna"},
    {"set.frequency", "Частота", "Frequency"},
    {"set.mass_tw", "Масса · T/W", "Mass · T/W"},
    {"set.pid_rates", "PID и рейты", "PID & rates"},
    {"set.garage_parts", "Гараж и комплектующие", "Garage & parts"},
    {"set.bf_bridge", "Betaflight Configurator", "Betaflight Configurator"},
    {"set.bf_connect", "ПОДКЛЮЧИТЬ", "CONNECT"},
    {"set.bf_disconnect", "ОТКЛЮЧИТЬ", "DISCONNECT"},
    {"set.bf_unavailable", "ТОЛЬКО BETAFLIGHT", "BETAFLIGHT ONLY"},
    {"set.bf_note_title", "BETAFLIGHT CONFIGURATOR", "BETAFLIGHT CONFIGURATOR"},
    {"set.bf_note",
     "Горячее подключение Configurator 10.x по TCP 127.0.0.1:5761 "
     "(tcp://127.0.0.1:5761) к текущему SITL. Только Betaflight-сборка.",
     "Hot-connect Configurator 10.x over TCP 127.0.0.1:5761 "
     "(tcp://127.0.0.1:5761) to the running SITL. Betaflight build only."},
    {"set.bf_status_off", "ОТКЛЮЧЕНО", "DISCONNECTED"},
    {"set.bf_status_on", "ОЖИДАНИЕ CONFIGURATOR", "WAITING FOR CONFIGURATOR"},
    {"set.bf_status_err", "ОШИБКА", "ERROR"},
    {"set.bf_status_unavail", "НЕДОСТУПНО (CLEANROOM)", "UNAVAILABLE (CLEANROOM)"},
    {"set.bf_err_busy", "ПОРТ ЗАНЯТ", "PORT BUSY"},
    {"set.bf_err_start", "СБОЙ ЗАПУСКА МОСТА", "BRIDGE START FAILED"},
    {"set.bf_err_unavail", "НУЖНА BETAFLIGHT-СБОРКА", "BETAFLIGHT BUILD REQUIRED"},
    {"set.bf_notice_started", "МОСТ ЗАПУЩЕН", "BRIDGE STARTED"},
    {"set.bf_notice_stopped", "МОСТ ОСТАНОВЛЕН", "BRIDGE STOPPED"},
    {"set.bf_notice_busy", "ОШИБКА: ПОРТ ЗАНЯТ", "ERROR: PORT BUSY"},
    {"set.bf_notice_start", "ОШИБКА ЗАПУСКА МОСТА", "ERROR: BRIDGE START FAILED"},
    {"set.bf_notice_unavail", "НЕДОСТУПНО: НУЖНА BETAFLIGHT-СБОРКА",
     "UNAVAILABLE: BETAFLIGHT BUILD REQUIRED"},
    {"set.flicker", "Снижение мерцания CRT", "Reduce CRT flicker"},
    {"set.stick_indicators", "Индикаторы стиков", "Stick indicators"},
    {"set.flashes", "Вспышки и анимации", "Flashes & animations"},
    {"set.version", "Версия", "Version"},
    {"set.engine", "Движок", "Engine"},
    {"set.fc", "FC", "FC"},
    {"set.licenses", "Лицензии", "Licenses"},
    {"set.reset", "Сбросить настройки", "Reset settings"},
    {"set.quit", "Выход из приложения", "Quit app"},
    {"set.on", "ВКЛ", "ON"},
    {"set.off", "ВЫКЛ", "OFF"},
    {"set.run", "ВЫПОЛНИТЬ", "RUN"},
    {"set.open", "ОТКРЫТЬ", "OPEN"},
    {"set.open_postmvp", "ОТКРЫТЬ · POST-MVP", "OPEN · POST-MVP"},
    {"set.postmvp", "POST-MVP", "POST-MVP"},
    {"set.quit_action", "ВЫХОД", "QUIT"},
    {"set.module_planner", "ОБЪЯВЛЕНИЕ", "ANNOUNCEMENT"},
    {"set.module_check", "ПРОВЕРКА", "CHECK"},
    {"set.viewport", "ОКОННЫЙ", "WINDOWED"},
    {"set.osd_realistic", "РЕАЛИСТИЧНЫЙ", "REALISTIC"},
    {"set.units_metric", "м/с, м", "m/s, m"},
    {"set.units_aviation", "км/ч, футы", "km/h, ft"},
    {"set.crt_low", "СЛАБЫЕ", "LOW"},
    {"set.crt_reduced", "УМЕНЬШЕНЫ", "REDUCED"},
    {"set.defaults_note_title", "ЗНАЧЕНИЯ ПО УМОЛЧАНИЮ", "DEFAULTS"},
    {"set.defaults_note",
     "RU · м/с, м · подсказки ВКЛ · FPS ВЫКЛ. Общие UI/язык/единицы/доступность — "
     "settings_ui.json; "
     "графика/окно/OSD/HUD/камера — settings_graphics.json; мощность VTX — settings_ui.json.",
     "RU · m/s, m · hints ON · FPS OFF. General UI/language/units/a11y live in settings_ui.json; "
     "graphics/window/OSD/HUD/camera live in settings_graphics.json; VTX power in "
     "settings_ui.json."},
    {"set.cam_note_title", "ПРОФИЛИ КАМЕР P1–P5", "CAMERA PROFILES P1–P5"},
    {"set.cam_note",
     "P1 CADDX RATEL 2 · P2 FOXEER PREDATOR 5 M8 · P3 RUNCAM PHOENIX 2 SP · P4 FOXEER TOOTHLESS 2 "
     "WIDE · P5 CADDX ANT. P3/P4 имеют 16:9 CROP-варианты (T-069). Реалистичный OSD вжигается до "
     "VTX-помех; читаемый — чистый после грейда (ADR-035/036).",
     "P1 CADDX RATEL 2 · P2 FOXEER PREDATOR 5 M8 · P3 RUNCAM PHOENIX 2 SP · P4 FOXEER TOOTHLESS 2 "
     "WIDE · P5 CADDX ANT. P3/P4 have 16:9 CROP variants (T-069). Realistic OSD burns in before "
     "VTX noise; readable OSD is clean after grade (ADR-035/036)."},
    {"set.input_binds_title", "ПРИВЯЗКИ КЛАВИШ (ФИКСИРОВАНЫ)", "KEY BINDINGS (FIXED)"},
    {"set.input_note_title", "СТИКИ И СВИТЧИ", "STICKS AND SWITCHES"},
    {"set.input_note",
     "Стики меню: E/A — фокус, R — значение; SA/SB — подтвердить/назад. AUX1 (ARM) не используется "
     "UI. Клавиатура, HID и геймпад равноправны.",
     "Menu sticks: E/A focus, R value; SA/SB confirm/back. AUX1 (ARM) is never used by UI. "
     "Keyboard, HID and gamepad are equal."},
    {"set.deadzone_tip",
     "Мёртвая зона канала HID отдельно по каждой оси (0–30 %, шаг 1 %). Хранится в "
     "settings_calibration.json вместе с тримом и инверсией.",
     "Per-axis HID channel deadzone (0–30 %, step 1 %). Stored in settings_calibration.json "
     "together with trim and inversion."},
    {"set.flicker_tip",
     "Отключает мерцание скан-линий и интерлейс; связано с профилем качества и "
     "RR_FLAG_OSD_READABLE.",
     "Disables scanline flicker and interlace; tied to quality profile and RR_FLAG_OSD_READABLE."},
    {"set.reset_tip",
     "Сбрасывает settings_ui.json и settings_graphics.json (UI, графику к Performance, VTX) к "
     "значениям по умолчанию; калибровка хранится отдельно.",
     "Resets settings_ui.json and settings_graphics.json (UI, graphics to Performance, VTX) to "
     "defaults; calibration is stored separately."},
    {"set.drone_note_title", "ИСТОЧНИК ДАННЫХ", "DATA SOURCE"},
    {"set.drone_note",
     "presets/drone_*.json → video_link (T-082): мощность VTX редактируется (23/27/30 дБм), "
     "антенна/частота/масса — чтение из пресета; PID/рейты в bf-сборке читаются из Betaflight. "
     "Профиль камеры P1–P5 применяется к линзе рендера (T-114); гараж — post-MVP.",
     "presets/drone_*.json → video_link (T-082): VTX power is editable (23/27/30 dBm), "
     "antenna/frequency/mass are read from the preset; PID/rates in the bf build come from "
     "Betaflight. Camera profile P1–P5 drives the render lens (T-114); garage is post-MVP."},
    {"set.a11y_note_title", "ДОСТУПНОСТЬ", "ACCESSIBILITY"},
    {"set.a11y_note",
     "WCAG 2.x: основной текст ≥ 7:1 (AAA), dim ≥ 4.5:1 (AA), фокус ≥ 3:1. Здесь только снижение "
     "мерцания и вспышек; OSD/CRT/скан-линии и индикаторы стиков — во вкладках «Графика» и "
     "«Интерфейс» (единый источник истины, T-114).",
     "WCAG 2.x: body text ≥ 7:1 (AAA), dim ≥ 4.5:1 (AA), focus ≥ 3:1. Only flicker and flashes "
     "live here; OSD/CRT/scanlines and stick indicators are on Graphics and Interface (single "
     "source of truth, T-114)."},
    {"set.sys_lic_title", "ЛИЦЕНЗИИ И СБОРКА", "LICENSES AND BUILD"},
    {"set.sys_note_title", "ИСТОЧНИКИ", "SOURCES"},
    {"set.sys_note",
     "Полный текст лицензий — в LICENSES/ и SOURCE_OFFER.md; TTF в дистрибутив не входят.",
     "Full license texts live in LICENSES/ and SOURCE_OFFER.md; TTF files are not shipped."},
    {"set.foot_ui",
     "Изменения применяются сразу и сохраняются на выходе (Esc). OSD/HUD — на вкладке «Графика»; "
     "звук в MVP отсутствует.",
     "Changes apply immediately and are saved on exit (Esc). OSD/HUD live on Graphics; MVP has no "
     "audio."},
    {"set.foot_gfx",
     "Пресет/масштаб/пост/visibility/VSync/HUD/OSD/камера применяются сразу; разрешение и режим "
     "окна — при следующем запуске. Хранится в settings_graphics.json; любое изменение → Custom.",
     "Preset/scale/post/visibility/VSync/HUD/OSD/camera apply immediately; resolution and window "
     "mode apply on the next launch. Stored in settings_graphics.json; any edit → Custom."},
    {"set.foot_input",
     "Мёртвая зона 0.05–0.40 (умолч. 0.15); автоповтор 100–1500 мс / 40–300 мс. Режим стиков MODE "
     "2 (по умолч.), 1/3/4 реально меняют оси полёта.",
     "Deadzone 0.05–0.40 (default 0.15); repeat 100–1500 ms / 40–300 ms. Stick mode MODE 2 "
     "(default); 1/3/4 actually remap flight axes."},
    {"set.foot_drone",
     "Пресет меняется также на экране УРОВНИ и применяется к следующему полёту. Мощность VTX "
     "влияет на видеотракт; PID/рейты (bf) — чтение из Betaflight; гараж — post-MVP.",
     "The preset can also be changed on LEVELS and applies to the next flight. VTX power feeds "
     "the video link; PID/rates (bf) are read from Betaflight; garage is post-MVP."},
    {"set.foot_a11y",
     "Доступность не меняет физику и управление. OSD/CRT/скан-линии — во вкладке «Графика»; "
     "индикаторы стиков — во вкладке «Интерфейс».",
     "Accessibility does not change physics or controls. OSD/CRT/scanlines live on Graphics; "
     "stick indicators live on Interface."},
    {"set.foot_sys",
     "Настройки сохраняются на выходе (Esc). Сброс возвращает значения по умолчанию. Сторонние "
     "компоненты и лицензии перечислены для соблюдения GPL-3.0-or-later и OFL 1.1.",
     "Settings are saved on exit (Esc). Reset restores defaults. Third-party components and "
     "licenses are listed to comply with GPL-3.0-or-later and OFL 1.1."},
    {"cal.title", "МАСТЕР КАЛИБРОВКИ", "CALIBRATION WIZARD"},
    {"cal.subtitle", "ШАГ %u/6 · %s", "STEP %u/6 · %s"},
    {"cal.steps", "ЭТАПЫ", "STEPS"},
    {"cal.device", "Устройство", "Device"},
    {"cal.center", "Центр стиков", "Center sticks"},
    {"cal.extremes", "Края и углы", "Extremes & corners"},
    {"cal.directions", "Направления осей", "Axis directions"},
    {"cal.deadzone", "Мёртвая зона / trim", "Deadzone / trim"},
    {"cal.verify", "Проверка и сохранение", "Verify & save"},
    {"cal.device_inst", "Проверьте подключение пульта и назначение осей. Нажмите «Далее».",
     "Check radio connection and stick assignment. Press Next."},
    {"cal.center_inst", "Отпустите стики и не двигайте их. Центр будет зафиксирован.",
     "Release the sticks and keep them still. Center will be captured."},
    {"cal.extremes_inst",
     "Переведите крен, тангаж, газ и рысканье в крайние положения (все 4 угла и полный газ), "
     "затем верните в центр.",
     "Move roll, pitch, throttle and yaw to their extremes (all 4 corners and full throttle), "
     "then return to center."},
    {"cal.directions_inst",
     "По очереди потяните: крен вправо, тангаж вверх, газ вверх, рысканье "
     "вправо.",
     "In order, pull: roll right, pitch up, throttle up, yaw right."},
    {"cal.dir_roll_right", "Потяните крен вправо", "Pull roll to the right"},
    {"cal.dir_pitch_up", "Потяните тангаж вверх", "Pull pitch up"},
    {"cal.dir_throttle_up", "Поднимите газ вверх", "Move throttle up"},
    {"cal.dir_yaw_right", "Потяните рысканье вправо", "Pull yaw to the right"},
    {"cal.dir_done", "Все оси захвачены. Нажмите «Далее».", "All axes captured. Press Next."},
    {"cal.throttle_inst", "Переведите газ в минимум и максимум, затем в центр.",
     "Move throttle to minimum and maximum, then to center."},
    {"cal.deadzone_inst",
     "↑↓ — выбор поля, ←→ — изменение: мёртвая зона (%), трим (%) и инверсия отдельно по каждой "
     "оси.",
     "↑↓ selects a field, ←→ changes it: deadzone (%), trim (%) and inversion per axis."},
    {"cal.verify_inst", "Проверьте значения и сохраните профиль. Отмена не сохраняет изменения.",
     "Review values and save the profile. Cancel discards changes."},
    {"cal.step_progress", "ШАГ %u ИЗ 6 · %u %%", "STEP %u OF 6 · %u %%"},
    {"cal.hold_note",
     "Таймаута шага нет. Удерживайте стик у края до фиксации. Esc — отмена без сохранения.",
     "No step timeout. Hold the stick at the edge until captured. Esc cancels without saving."},
    {"cal.save_file", "Файл калибровки", "Calibration file"},
    {"cal.save_file_value", "settings_calibration.json", "settings_calibration.json"},
    {"cal.verify_title", "ПРОВЕРКА", "VERIFY"},
    {"cal.captured", "Захват", "Captured"},
    {"cal.center_drift", "Уход центра", "Center drift"},
    {"cal.center_drift_tip",
     "Дрейф центра после калибровки. Норма ≤ 3 %; при большем отклонении повторите шаг 2.",
     "Center drift after calibration. Norm ≤ 3 %; if larger, retry step 2."},
    {"cal.step_timeout", "Таймаут шага", "Step timeout"},
    {"cal.next", "ДАЛЕЕ →", "NEXT →"},
    {"cal.back", "← НАЗАД", "← BACK"},
    {"cal.retry", "ПОВТОР ШАГА", "RETRY STEP"},
    {"cal.cancel", "ОТМЕНА", "CANCEL"},
    {"cal.cancel_note",
     "Отмена не сохраняет калибровку. Сохранение — шаг 6: settings_calibration.json и профиль HID.",
     "Cancel discards calibration. Save — step 6: settings_calibration.json and HID profile."},
    {"cal.no_device", "Устройство не подключено", "No device connected"},
    {"cal.timeout_err", "Таймаут шага", "Step timeout"},
    {"cal.hint_edge",
     "Край фиксируется удержанием нужной оси в любом направлении; если ось не доходит до края, "
     "проверьте MIXES на пульте и повторите шаг.",
     "The edge is captured by holding any axis in any direction; if an axis does not reach the "
     "edge, check MIXES on the radio and retry."},
    {"cal.saved", "Профиль сохранён", "Profile saved"},
    {"set.cal_status_title", "СТАТУС КАЛИБРОВКИ", "CALIBRATION STATUS"},
    {"cal.status_exempt", "КЛАВИАТУРА/ТЕСТ — КАЛИБРОВКА НЕ ТРЕБУЕТСЯ",
     "KEYBOARD/TEST — CALIBRATION NOT REQUIRED"},
    {"cal.status_ok", "КАЛИБРОВКА: ОК", "CALIBRATION: OK"},
    {"cal.status_required", "ТРЕБУЕТСЯ КАЛИБРОВКА — УПРАВЛЕНИЕ ЗАБЛОКИРОВАНО",
     "CALIBRATION REQUIRED — CONTROLS BLOCKED"},
    {"cal.status_shared", "ОБЩАЯ ЗАПИСЬ КАЛИБРОВКИ (НЕТ УНИКАЛЬНОГО SERIAL)",
     "SHARED CALIBRATION RECORD (NO UNIQUE SERIAL)"},
    {"cal.status_shared_tip",
     "Устройство без уникального serial использует общую запись по VID:PID/usage/"
     "дескриптору; одинаковые пульты делят калибровку.",
     "A device without a unique serial uses a shared record by VID:PID/usage/descriptor; "
     "identical radios share the calibration."},
    {"cal.status_required_hint", "Откройте «Ввод → Мастер калибровки».",
     "Open Input → Calibration wizard."},
    {"cal.status_key", "Ключ", "Key"},
{"hid.link_blocked",
 "ТРЕБУЕТСЯ КАЛИБРОВКА ПУЛЬТА — УПРАВЛЕНИЕ ЗАБЛОКИРОВАНО (ВВОД → МАСТЕР КАЛИБРОВКИ)",
 "RADIO CALIBRATION REQUIRED — CONTROL BLOCKED (INPUT → CALIBRATION WIZARD)"},
{"hid.link_fallback", "ПУЛЬТ ОТКЛЮЧЁН — КЛАВИАТУРА (БЕЗОПАСНЫЙ РЕЖИМ; RC НЕЙТРАЛЬ)",
 "RADIO DISCONNECTED — KEYBOARD FALLBACK (SAFE MODE; RC NEUTRAL)"},
{"hid.link_disconnected", "ПУЛЬТ ОТКЛЮЧЁН — ОЖИДАНИЕ ПОДКЛЮЧЕНИЯ (RC НЕЙТРАЛЬ)",
 "RADIO DISCONNECTED — WAITING FOR RECONNECT (RC NEUTRAL)"},
    {"cal.warn_center", "ЦЕНТР/ТРИМ НЕ НУЛЕВЫЕ — ВОЗМОЖЕН ДРЕЙФ",
     "CENTER/TRIM NONZERO — DRIFT POSSIBLE"},
    {"cal.warn_center_tip",
     "После калибровки центр/трим дают отклонение RC сверх ±2 мкс (fc_parity_center_nonzero); "
     "повторите шаг «Центр стиков» или обнулите трим.",
     "After calibration the center/trim still puts RC outside ±2 µs (fc_parity_center_nonzero); "
     "repeat Center sticks or zero the trim."},
    {"cal.warn_center_short", "ЦЕНТР/ТРИМ ≠ 0", "CENTER/TRIM ≠ 0"},
    {"cal.hdr_required", "! КАЛИБРОВКА", "! CALIBRATION"},
    {"cal.hdr_shared", "ОБЩАЯ КАЛИБРОВКА", "SHARED CALIBRATION"},
    {"bind.title", "НАСТРОЙКИ ПУЛЬТА", "REMOTE SETTINGS"},
    {"bind.subtitle", "ПРИВЯЗКИ ФУНКЦИЙ · АВТООПРЕДЕЛЕНИЕ ТУМБЛЕРА",
     "FUNCTION BINDINGS · SWITCH AUTO-DETECT"},
    {"bind.range", "AUX 1–12 · 8 SW", "AUX 1–12 · 8 SW"},
    {"bind.functions", "ФУНКЦИИ И ПРИВЯЗКИ", "FUNCTIONS AND BINDINGS"},
    {"bind.function", "ФУНКЦИЯ", "FUNCTION"},
    {"bind.channel", "КАНАЛ", "CH"},
    {"bind.range_hdr", "ДИАПАЗОН", "RANGE"},
    {"bind.stage", "ЭТАП", "STAGE"},
    {"bind.arm", "ARM", "ARM"},
    {"bind.prearm", "PREARM", "PREARM"},
    {"bind.mode", "РЕЖИМ (ANGLE/HORIZON)", "MODE (ANGLE/HORIZON)"},
    {"bind.flip", "FLIP / TURTLE", "FLIP / TURTLE"},
    {"bind.beeper", "BEEPER", "BEEPER"},
    {"bind.vtx_pit", "VTX PIT", "VTX PIT"},
    {"bind.blackbox", "BLACKBOX", "BLACKBOX"},
    {"bind.free_aux", "СВОБОДНЫЙ AUX 8", "FREE AUX 8"},
    {"bind.mvp_fc", "MVP · FC", "MVP · FC"},
    {"bind.mvp", "MVP", "MVP"},
    {"bind.postmvp", "POST-MVP", "POST-MVP"},
    {"bind.note",
     "AUX1 (ARM) не используется меню; UI читает свитчи только вне FLIGHT и при cms_active = 0. "
     "Занятый канал требует подтверждения замены.",
     "AUX1 (ARM) is never used by UI menus; UI reads switches only outside FLIGHT and when "
     "cms_active = 0. A busy channel asks to confirm replacement."},
    {"bind.detect", "АВТООПРЕДЕЛЕНИЕ ТУМБЛЕРА", "SWITCH AUTO-DETECT"},
    {"bind.waiting", "ОЖИДАНИЕ ВВОДА… 4 с / 10 с", "WAITING FOR INPUT… 4 s / 10 s"},
    {"bind.flip_switch", "НАЖМИТЕ ПЕРЕКЛЮЧАТЕЛЬ", "FLIP THE SWITCH"},
    {"bind.hold_hint", "Переключите с меньшего на большее (+15%); удержание 0.3 с.",
     "Flip from lower to higher (+15%); hold 0.3 s."},
    {"bind.result", "Результат", "Result"},
    {"bind.waiting_ch", "ожидание", "waiting"},
    {"bind.conflict", "КАНАЛ ЗАНЯТ — ПОДТВЕРДИТЕ ЗАМЕНУ", "CHANNEL BUSY — CONFIRM REPLACEMENT"},
    {"bind.timeout", "ТАЙМАУТ 10 с — ПРИВЯЗКА НЕ ИЗМЕНЕНА", "10 s TIMEOUT — BINDING UNCHANGED"},
    {"bind.retry", "ПОВТОРИТЬ", "RETRY"},
    {"bind.cancel", "ОТМЕНА", "CANCEL"},
    {"bind.range_min", "МИН", "MIN"},
    {"bind.range_max", "МАКС", "MAX"},
    {"bind.hint_range", "диапазон", "range"},
    {"bind.hint_field", "мин/макс", "min/max"},
    {"bind.timeout_note",
     "Таймаут 10 с → возврат без изменения привязки; занятый канал → подтверждение или отмена.",
     "10 s timeout → return without changing the binding; busy channel → confirm or cancel."},
    {"osd.title", "OSD / CMS", "OSD / CMS"},
    {"osd.readonly", "Только чтение", "Read-only"},
    {"osd.sticks_fc", "CMS: стики у FC", "CMS: sticks → FC"},
    {"osd.note", "Буфер 30×16, только чтение; навигация — стиками FC.",
     "30×16 buffer, read-only; navigation is via FC sticks."},
    {"boot.title", "ЗАГРУЗКА УРОВНЯ", "LOADING LEVEL"},
    {"boot.progress_fmt", "ЗАГРУЗКА: %s… %s %%", "LOADING: %s… %s %%"},
    {"boot.stage.read", "ЧТЕНИЕ ФАЙЛА", "READING FILE"},
    {"boot.stage.parse", "РАЗБОР ГЕОМЕТРИИ", "PARSING GEOMETRY"},
    {"boot.stage.upload", "ЗАГРУЗКА ТЕКСТУР", "UPLOADING TEXTURES"},
    {"boot.stage.preset", "ПРЕСЕТ И СПАВН", "PRESET & SPAWN"},
    {"boot.stage.physics", "ФИЗИКА И КОЛЛАЙДЕРЫ", "PHYSICS & COLLIDERS"},
    {"boot.stage.rebind", "СБОРКА СЦЕНЫ", "BINDING SCENE"},
    {"boot.stage.ready", "ГОТОВО", "READY"},
    {"boot.cancel", "Подождите…", "Please wait…"},
    {"boot.note",
     "Прогресс отражает фактические этапы: чтение, разбор, ассеты, физика, сборка сцены.",
     "Progress reflects actual stages: read, parse, assets, physics, scene binding."},
    {"pid.title", "PID И РЕЙТЫ", "PID & RATES"},
    {"pid.profile", "ПРОФИЛЬ 1 / 3", "PROFILE 1 / 3"},
    {"pid.mock", "POST-MVP · МАКЕТ", "POST-MVP · MOCKUP"},
    {"pid.banner", "ДИЗАЙН-МАКЕТ, РЕАЛИЗАЦИЯ ПОСЛЕ MVP; В MVP НЕДОСТУПНО.",
     "DESIGN MOCKUP, IMPLEMENTED AFTER MVP; NOT AVAILABLE IN MVP."},
    {"pid.axis", "ОСЬ", "AXIS"},
    {"pid.filters", "ФИЛЬТРЫ", "FILTERS"},
    {"rates.title", "РЕЙТЫ", "RATES"},
    {"rat.rc_rate", "RC RATE", "RC RATE"},
    {"rat.super_rate", "SUPER RATE", "SUPER RATE"},
    {"rat.expo", "EXPO", "EXPO"},
    {"rat.throttle_curve", "THROTTLE CURVE", "THROTTLE CURVE"},
    {"rat.mid", "MID", "MID"},
    {"rat.axis", "ОСЬ", "AXIS"},
    {"rat.note", "Rates и throttle — иллюстрация; Betaflight 4.5.1 defaults.",
     "Rates and throttle — illustrative; Betaflight 4.5.1 defaults."},
    {"hint.enter", "Enter выбрать", "Enter select"},
    {"hint.back", "Esc назад", "Esc back"},
    {"hint.lang", "L RU/EN", "L RU/EN"},
    {"hint.stats", "F3 статистика", "F3 stats"},
    {"hint.tab", "Q/E вкладка", "Q/E tab"},
    {"err.level_missing", "Уровень не найден", "Level not found"},
    {"err.preset_missing", "Пресет не найден", "Preset not found"},
    {"err.save_failed", "Не удалось сохранить", "Save failed"},
    {"err.cms_timeout", "CMS не отвечает", "CMS not responding"},
    {"err.can_fly", "Сборка не готова к полёту", "Build is not airworthy"},
    {"hint.select", "выбор", "select"},
    {"hint.open", "открыть", "open"},
    {"hint.confirm", "подтвердить", "confirm"},
    {"hint.cancel", "отмена", "cancel"},
    {"hint.value", "значение", "value"},
    {"hint.tab", "вкладка", "tab"},
    {"hint.back_save", "назад (сохранить)", "back (save)"},
    {"hint.pause", "пауза", "pause"},
    {"hint.restart", "рестарт", "restart"},
    {"hint.osd", "OSD", "OSD"},
    {"hint.stats", "статистика", "stats"},
    {"hint.level", "уровень", "level"},
    {"hint.preset", "пресет", "preset"},
    {"hint.fly", "летать", "fly"},
    {"hint.back", "назад", "back"},
    {"hint.row", "строка", "row"},
    {"hint.item", "параметр", "item"},
    {"hint.next", "далее", "next"},
    {"hint.step", "шаг", "step"},
    {"hint.assign", "назначить", "assign"},
    {"hint.clear", "сброс", "clear"},
    {"hint.focus", "фокус", "focus"},
    {"hint.page", "страница", "page"},
    {"hint.wheel", "колесо", "wheel"},
    {"hint.close", "закрыть", "close"},
    {"hint.repeat", "повторить", "retry"},
    {"hint.preset", "пресет", "preset"},
    {"set.fullscreen", "ПОЛНЫЙ ЭКРАН", "FULLSCREEN"},
    {"set.borderless", "БЕЗ РАМКИ", "BORDERLESS"},
    {"set.qual_low", "НИЗКОЕ", "LOW"},
    {"set.qual_medium", "СРЕДНЕЕ", "MEDIUM"},
    {"set.qual_high", "ВЫСОКОЕ", "HIGH"},
    {"set.cam_p1", "P1 CADDX RATEL 2", "P1 CADDX RATEL 2"},
    {"set.cam_p2", "P2 FOXEER PREDATOR 5 M8", "P2 FOXEER PREDATOR 5 M8"},
    {"set.cam_p3", "P3 RUNCAM PHOENIX 2 SP", "P3 RUNCAM PHOENIX 2 SP"},
    {"set.cam_p4", "P4 FOXEER TOOTHLESS 2 WIDE", "P4 FOXEER TOOTHLESS 2 WIDE"},
    {"set.cam_p5", "P5 CADDX ANT", "P5 CADDX ANT"},
    {"flight.hud_left_short", "L ГАЗ/РЫСК", "L THR/YAW"},
    {"flight.hud_right_short", "R КРЕН/ТАНГАЖ", "R ROLL/PITCH"},
    {"bind.busy_reason", "занят функцией", "used by"},
    {"bind.conflict_none", "канал не определён", "channel not detected"},
    {"bind.confirm_replace", "ПОДТВЕРДИТЬ ЗАМЕНУ", "CONFIRM REPLACEMENT"},
    {"bind.assign", "НАЗНАЧИТЬ", "ASSIGN"},
    {"tips.title", "ПОДСКАЗКИ", "TIPS"},
    {"tips.note",
     "Модалка растёт по высоте; скролл в ней не нужен. Много текста → отдельный TEXT BOX со "
     "скроллом.",
     "A modal grows in height; no inner scroll needed. Lots of text → a separate TEXT BOX with "
     "scroll."},
    {"tip.icon", "Подсказка", "Hint"},
    {"status.no_record", "НЕТ РЕКОРДА", "NO RECORD"},
};

static const size_t g_tr_count = sizeof(g_tr) / sizeof(g_tr[0]);

const char *ui_tr_static(ui_lang lang, const char *key) {
    size_t i;
    if (!key)
        return "";
    for (i = 0; i < g_tr_count; i++) {
        if (strcmp(g_tr[i].key, key) == 0) {
            return (lang == UI_LANG_EN) ? g_tr[i].en : g_tr[i].ru;
        }
    }
    return key;
}

const char *ui_tr(const ui_ctx *ctx, const char *key) {
    ui_lang lang = ctx ? ctx->lang : UI_LANG_RU;
    return ui_tr_static(lang, key);
}

/* ------------------------------------------------------------------ fmt */

static int ui_append_ch(char *buf, size_t cap, int pos, char c) {
    if (buf && cap > 0u && (size_t)pos + 1u < cap)
        buf[pos] = c;
    return pos + 1;
}

static int ui_append_str(char *buf, size_t cap, int pos, const char *s) {
    while (*s)
        pos = ui_append_ch(buf, cap, pos, *s++);
    return pos;
}

static int ui_append_u64(char *buf, size_t cap, int pos, uint64_t v, int min_width) {
    char tmp[24];
    int n = 0;
    if (v == 0u)
        tmp[n++] = '0';
    while (v > 0u) {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    while (n < min_width)
        tmp[n++] = '0';
    while (n > 0)
        pos = ui_append_ch(buf, cap, pos, tmp[--n]);
    return pos;
}

static int ui_finish(char *buf, size_t cap, int len) {
    if (!buf || cap == 0u)
        return 0;
    if ((size_t)len >= cap) {
        buf[cap - 1u] = '\0';
        return (int)(cap - 1u);
    }
    buf[len] = '\0';
    return len;
}

int ui_fmt_int(char *buf, size_t cap, int32_t v) {
    int pos = 0;
    uint32_t uv;
    if (v < 0) {
        pos = ui_append_ch(buf, cap, pos, '-');
        uv = (uint32_t)(-(int64_t)v);
    } else {
        uv = (uint32_t)v;
    }
    pos = ui_append_u64(buf, cap, pos, uv, 1);
    return ui_finish(buf, cap, pos);
}

int ui_fmt_fixed(char *buf, size_t cap, float v, uint8_t decimals) {
    int pos = 0;
    int dec = (decimals >= 2u) ? 2 : 1;
    int32_t ip;
    uint32_t fp;
    uint32_t scale = (dec == 2) ? 100u : 10u;
    if (!(v == v))
        v = 0.0f;
    if (v < 0.0f) {
        pos = ui_append_ch(buf, cap, pos, '-');
        v = -v;
    }
    if (v > 999999.0f)
        v = 999999.0f;
    ip = (int32_t)v;
    fp = (uint32_t)((v - (float)ip) * (float)scale + 0.5f);
    if (fp >= scale) {
        ip++;
        fp -= scale;
    }
    pos = ui_append_u64(buf, cap, pos, (uint64_t)(uint32_t)ip, 1);
    pos = ui_append_ch(buf, cap, pos, '.');
    pos = ui_append_u64(buf, cap, pos, fp, dec);
    return ui_finish(buf, cap, pos);
}

int ui_fmt_time(char *buf, size_t cap, mt_tick_t ticks, uint8_t show_ms) {
    uint64_t total_ms = ticks / 8u; /* 8000 ticks = 1000 ms */
    uint64_t minutes = total_ms / 60000u;
    uint64_t seconds = (total_ms / 1000u) % 60u;
    uint64_t ms = total_ms % 1000u;
    int pos = 0;
    pos = ui_append_u64(buf, cap, pos, minutes, 1);
    pos = ui_append_ch(buf, cap, pos, ':');
    pos = ui_append_u64(buf, cap, pos, seconds, 2);
    if (show_ms) {
        pos = ui_append_ch(buf, cap, pos, '.');
        pos = ui_append_u64(buf, cap, pos, ms, 3);
    }
    return ui_finish(buf, cap, pos);
}

int ui_fmt_speed(char *buf, size_t cap, float m_s, uint8_t units_aviation) {
    int pos;
    if (!(m_s == m_s))
        m_s = 0.0f;
    if (units_aviation) {
        pos = ui_fmt_fixed(buf, cap, m_s * 3.6f, 1);
        if (buf && cap > 0u)
            pos = ui_append_str(buf, cap, pos, " km/h");
        return ui_finish(buf, cap, pos);
    }
    pos = ui_fmt_fixed(buf, cap, m_s, 1);
    if (buf && cap > 0u)
        pos = ui_append_str(buf, cap, pos, " m/s");
    return ui_finish(buf, cap, pos);
}

int ui_fmt_mass(char *buf, size_t cap, float grams) {
    int pos;
    if (!(grams == grams))
        grams = 0.0f;
    pos = ui_fmt_fixed(buf, cap, grams, 1);
    if (buf && cap > 0u)
        pos = ui_append_str(buf, cap, pos, " g");
    return ui_finish(buf, cap, pos);
}

int ui_fmt_cells(char *buf, size_t cap, uint8_t cells_series) {
    int pos = 0;
    pos = ui_append_u64(buf, cap, pos, cells_series, 1);
    pos = ui_append_ch(buf, cap, pos, 'S');
    return ui_finish(buf, cap, pos);
}

/* ------------------------------------------------------------------ font */

const ui_font_strike_data *ui_font_strike(int strike_index) {
    if (strike_index < 0 || strike_index >= UI_FONT_STRIKE_COUNT)
        strike_index = 2;
    return &ui_font_strikes[strike_index];
}

int ui_strike_index(float scale, int small) {
    if (scale <= 0.75f)
        return 0; /* xs */
    if (scale <= 1.25f)
        return small ? 1 : 2;
    if (scale <= 1.75f)
        return small ? 3 : 4;
    if (scale <= 2.5f)
        return small ? 6 : 5;
    return small ? 8 : 7;
}

int ui_glyph_lookup(int strike_index, uint32_t cp) {
    int lo = 0;
    (void)strike_index;
    int hi = (int)ui_font_charset_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t c = ui_font_charset[mid];
        if (c == cp)
            return mid;
        if (c < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

uint32_t ui_utf8_decode(const char *s, size_t len, size_t *pos) {
    size_t p = *pos;
    uint8_t b0;
    uint32_t cp;
    if (p >= len)
        return 0u;
    b0 = (uint8_t)s[p++];
    if (b0 < 0x80u) {
        cp = b0;
    } else if ((b0 & 0xE0u) == 0xC0u && p < len) {
        cp = ((uint32_t)(b0 & 0x1Fu) << 6) | ((uint32_t)(uint8_t)s[p] & 0x3Fu);
        p++;
    } else if ((b0 & 0xF0u) == 0xE0u && p + 1u < len) {
        cp = ((uint32_t)(b0 & 0x0Fu) << 12) | ((uint32_t)((uint8_t)s[p] & 0x3Fu) << 6) |
             ((uint32_t)(uint8_t)s[p + 1u] & 0x3Fu);
        p += 2u;
    } else if ((b0 & 0xF8u) == 0xF0u && p + 2u < len) {
        cp = ((uint32_t)(b0 & 0x07u) << 18) | ((uint32_t)((uint8_t)s[p] & 0x3Fu) << 12) |
             ((uint32_t)((uint8_t)s[p + 1u] & 0x3Fu) << 6) | ((uint32_t)(uint8_t)s[p + 2u] & 0x3Fu);
        p += 3u;
    } else {
        cp = 0xFFFDu;
    }
    *pos = p;
    return cp;
}

static uint32_t ui_glyph_advance(int strike_index, uint32_t cp) {
    const ui_font_strike_data *st = ui_font_strike(strike_index);
    int idx = ui_glyph_lookup(strike_index, cp);
    if (idx < 0)
        return (uint32_t)(st->cell_w / 2 > 0 ? st->cell_w / 2 : 4);
    return (uint32_t)st->advance[idx];
}

static uint32_t ui_glyph_spacing(int strike_index) {
    return (uint32_t)ui_font_strike(strike_index)->letter_spacing_px;
}

uint32_t ui_text_advance_phys(int strike_index, const char *utf8, size_t bytes) {
    size_t pos = 0u;
    uint32_t w = 0u;
    uint32_t n = 0u;
    uint32_t spacing = ui_glyph_spacing(strike_index);
    if (!utf8)
        return 0u;
    while (pos < bytes) {
        uint32_t cp = ui_utf8_decode(utf8, bytes, &pos);
        if (cp == 0u)
            break;
        if (n > 0u)
            w += spacing;
        w += ui_glyph_advance(strike_index, cp);
        n++;
    }
    return w;
}

void ui_utf8_copy_trunc(int strike_index, const char *src, char *dst, size_t cap, float max_phys,
                        uint8_t *out_truncated) {
    size_t len, pos = 0u;
    size_t dpos = 0u;
    uint32_t spacing = ui_glyph_spacing(strike_index);
    uint32_t ell_adv = ui_glyph_advance(strike_index, 0x2026u);
    int has_ell = ui_glyph_lookup(strike_index, 0x2026u) >= 0;
    const char *ell = has_ell ? "\xE2\x80\xA6" : "...";
    uint32_t acc = 0u;
    uint32_t glyphs = 0u;
    size_t best_end = 0u;
    uint32_t best_w = 0u;
    if (out_truncated)
        *out_truncated = 0u;
    if (!dst || cap == 0u)
        return;
    dst[0] = '\0';
    if (!src)
        return;
    len = strlen(src);
    if ((float)ui_text_advance_phys(strike_index, src, len) <= max_phys) {
        while (dpos + 1u < cap && dpos < len) {
            dst[dpos] = src[dpos];
            dpos++;
        }
        dst[dpos] = '\0';
        return;
    }
    if (out_truncated)
        *out_truncated = 1u;
    while (pos < len) {
        size_t start = pos;
        uint32_t cp = ui_utf8_decode(src, len, &pos);
        uint32_t adv = ui_glyph_advance(strike_index, cp);
        uint32_t w_after = acc + (glyphs > 0u ? spacing : 0u) + adv;
        uint32_t total_with_ell = w_after + spacing + ell_adv;
        if ((float)total_with_ell > max_phys)
            break;
        acc = w_after;
        glyphs++;
        best_end = pos;
        best_w = acc;
        (void)start;
    }
    (void)best_w;
    /* drop trailing spaces from prefix */
    while (best_end > 0u && src[best_end - 1u] == ' ')
        best_end--;
    while (dpos < best_end && dpos + 1u < cap) {
        dst[dpos] = src[dpos];
        dpos++;
    }
    while (*ell && dpos + 1u < cap)
        dst[dpos++] = *ell++;
    dst[dpos] = '\0';
}
