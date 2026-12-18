# PROGRESS — 06_ui_design_night_crt (2026-12-18: TODO 1–3, A6, PID-таблица, раунды ревью PO 1–2)

**Статус:** ресёрч завершён — `report.md` **final** (принят PO и слит в `main` 2026-12-18, PR #78).
TODO 1–3, A6 `previews/`, исправление PID-таблицы, раунд 1 ревью PO (ellipsis + тултипы,
tip «?», скроллбар-аудит, модалки без скролла и TEXT BOX) и **раунд 2 ревью PO** (ellipsis без
уменьшения шрифта, tip «?» по высоте строки/1 px/цвет текста, 1920×1080 и 4K без ресайза глифов,
единая типографическая шкала плашек, тултип 0 мс + следование за мышью) закрыты.
**Ветка:** `research/06-ui-design-night-crt` (PR #78, squash-merged 2026-12-18).
**Рабочая папка:** `docs/current_research/06_ui_design_night_crt/`.
**PR:** https://github.com/kotik-1337/FuckPV/pull/78 (docs-only; обновлён этим раундом).
**Решение PO:** дизайн `night-crt-osd`, шрифт `IBM Plex Sans`; T-074 **не начинать** до приёмки
ресёрча и отдельного указания PO.

---

## 0. Раунд 2 ревью PO (2026-12-18): ellipsis, tip, шрифты 1920/4K, плашки, тултип

### 1) Ellipsis без уменьшения шрифта — DONE
- Причина: в `renderElement` признак small читался только с самого элемента (`classList.contains('sm')`),
  поэтому `data-ru` внутри обёртки `.sm` (обычная строка TIPS, подзаголовки, теги, плашки) рисовался
  страйком body 16 px, а обрезанная строка с `.sm` на самом элементе — small 12 px; визуально
  «в обрезанной строке уменьшался шрифт» (та же проблема давала разный кегль одинаковых плашек).
  Исправлено: `small` наследуется от ближайшего предка `.sm/.small` (`el.closest('.sm,.small')`),
  обрезка `data-ellipsis` не меняет страйк/кегль/line-height (`blockW` меняется, но не шрифт);
  пунктир `.ellip` (`1px dotted`, `padding-bottom:1px`, `overflow:visible`) сохранён, в фокусе —
  `currentColor`. Проверено: TIPS 640×360/1280×720/1920×1080/2560×1440/3840×2160 — высота canvas
  обрезанной и обычной строки совпадает (10/18/27/36/54 px), вывод `check_text_pixels.py` — PASS.

### 2) Tip «?»: высота строки, 1 px, цвет текста — DONE
- `.tip`: 22×22 вирт. px в body-контексте (line-height 22) и 18×18 в small-контексте (line-height 18)
  (`.tip.sm`, `.sm .tip`); обводка **1 px dotted currentColor** (было 2 px/28×28); знак `?` из атласа
  (body 16 px / small 12 px) — паддинги/размер знака уменьшены, чтобы обводка совпадала с высотой
  строки текста. Цвет обводки и знака наследуется (`color: inherit; currentColor`, без фиксированного
  cyan/amber): normal/dim/amber/focus/disabled берут цвет окружающего текста; focus-состояние
  строки (`focus-fg` на `focus-bg`) и disabled (`dim`) работают по правилам текста. `tip()` в
  `build_mockups.py` получил параметр `small`; обновлены применения: `SETTINGS_INPUT/A11Y/SYS` (body,
  22×22), `CALIBRATION`, `PID_RATES` (small, 18×18), `TIPS` (демо normal/dim/accent/focus/disabled —
  цвет tip = цвет подписи). Контраст прежний: `tip_ui_3=True`.

### 3) Шрифты на 1920×1080 и 4K: диагноз и исправление — DONE
- **Диагноз (проверено):** `.stage` масштабировался CSS `transform: scale(s)` при `image-rendering:
  pixelated`. При 1.5× (1920×1080) Chromium сначала растеризует canvas в его CSS-бокс (intrinsic/1.5,
  nearest-downscale с потерей каждой третьей строки/столбца), затем композитор растягивает слой
  обратно 1.5× nearest (дубли строк/столбцов) — «ресайз глифов по соседним пикселям». Пиксельное
  сравнение заголовка TIPS 1920×1080 с bitmap `ui_font_lg` до исправления: 211/1628 пикселей
  расходились (max diff 224). При 0.5× ошибка маскировалась (upscale 2× → downscale 0.5× nearest
  возвращал пиксели), при 1.0× масштаба нет; поэтому проявлялось именно на 1920. На 4K (3×) к этому
  добавлялся выбор 24 px страйка при целевом 48 px (текст вдвое мельче + тройной nearest-ресайз).
- **Решение:** масштаб холста через CSS `zoom` (`stage.style.zoom = s`, `transform:none`), при котором
  layout и растеризация идут в целевом масштабе, а canvas рисуется в собственный размер 1:1 device px
  (без промежуточного downscale/upscale). Для 2×/3× добавлены страйки: `ui_font_2x` 32 px,
  `ui_font_small_2x` 24 px (байт-в-байт = `ui_font_lg`), `ui_font_3x` 48 px, `ui_font_small_3x`
  36 px; `generate_atlas.ps1` v2.1 (вспомогательный холст `max(48, size*2+8)`), `metrics.json`/
  `metrics.js`, `SOURCE.md`, `verify_coverage.py` (проверка 9 страйков/ролей/tiers), `atlas-text.js`
  (выбор страйков 2×/3×). TTF взят из temp-копии прошлого раунда (SHA-256 сверен, 207 768 Б), не
  коммитился; генерация 9 страйков — 18,4 с. VRAM: 2 981 888 Б = 2.84 МиБ (4.44 % 64 МиБ), уникально
  без дубля 24 small — 2 719 744 Б = 2.59 МиБ (4.05 %); активный набор 4K — 1.5 МиБ.
- **Проверка:** `tools/check_text_pixels.py` — 15/15 PASS (TIPS 5 разрешений, MAIN/ SETTINGS_INPUT
  1920/3840): все непрозрачные пиксели canvas совпадают с bitmap атласа (допуск ±1), т.е. 1:1
  без ресайза; на 1920 — 162×33 (24 px), 2560 — 211×44 (32 px), 3840 — 316×66 (48 px) для
  h1; 640/1280 не изменились. `audit_layout` на 2560/3840 — 0 находок.
- **Рекомендация ui_layer:** не масштабировать текстовые canvas/атласы CSS-transform'ом/GL-скейлом
  поверх 1:1; выбирать страйк по `ui_ui_scale` (tier-таблица) и рисовать глифы 1:1 в физических
  пикселях (в макетах — `zoom`); для 4K держать активными 2 текстуры (48+36 px, 1.5 МиБ), остальные
  грузить лениво; `ui_font_small_2x` и `ui_font_lg` — одна и та же текстура 24 px (общий id).

### 4) «Плашки с текстом разного размера» — DONE
- Причина — та же потеря наследования `.sm` (см. п.1) + точечные исключения: на BINDINGS теги
  рисовались body 16 px, в COMPONENTS — small 12 px; кнопки BINDINGS — small 12 px при body 16 px
  в остальных экранах; заголовки PID-таблицы (`.ptable-hdr sm`) — small 12 px при значениях body
  16 px; строки списка в SCROLLBARS — small 12 px при body 16 px в SETTINGS; mini-модалка
  COMPONENTS_1 — title small 12 px при body 16 px в MODALS.
- Исправлено: наследование `.sm`; описана **типографическая шкала/токены** в `shared/mock.css`:
  H1/заголовок экрана — body 16 bold, line 22; заголовок панели/подпись/мета/тег/бейдж/вкладка —
  small 12 (line 18); тело/значения/кнопки/поля — body 16 (line 22); плашки: `.tag`/`.badge`
  высота 20 (`--plate-tag-h`), padding 0 6 (`--plate-tag-pad-x`), `.btn` 42 (`--plate-btn-h`),
  компактные колонки 38 (`--plate-btn-h-compact`), `.mini` — только компактный предпросмотр
  внутри COMPONENTS. Все теги/бейджи — small 12 в 20 px; все `.btn` — body 16; BINDINGS-кнопки
  приведены к body 16/38 px; заголовки PID-таблицы и её значения — body 16; строки SCROLLBARS —
  body 16 (как SETTINGS); title demo-модалки в COMPONENTS_1 — body 16 bold amber. Проверено
  визуально и `audit_layout` (0 находок, в т.ч. исправлено обрезание подписи типографики в
  COMPONENTS_2).

### 5) Тултип: 0 мс и следование за мышью — DONE
- Задержки убраны: `HOVER_DELAY=HIDE_DELAY=AUTO_HIDE=0`, `setTimeout` удалены; показ по `mouseover`
  синхронный, скрытие по `mouseout`/`focusout` мгновенное, Esc скрывает, фокус показывает сразу;
  CSS transition/animation нет (`0s`/`none`).
- Следование: при показе по ховеру запоминаются `startMouse` и базовая позиция `basePos` (координаты
  появления не меняются); на `mousemove` `left = baseX + (mouseX − startX)/s`, `top = baseY +
  (mouseY − startY)/s` (в виртуальных px; клампинг в safe area 64×36 при выходе за границу); при
  уходе с триггера — мгновенное скрытие. Клавиатурный фокус без следования; `?tip=<id>` — sticky
  диагностика. Подтверждено `tools/check_tooltip.py` в headless Edge (офлайн): 1280×720 — показ
  сразу (`base 95,261`), move +30/−20 → `125,241`, move +42/−12 → `137,249`; 1920×1080 (scale 1.5)
  — `base 95,243`, move +30/−20 device → `115,229.667` (+20/−13.333 virtual = ровно device-сдвиг),
  move +42/−12 → `123,235`; mouseout/focusout — скрыт; focusin/escape — работают; timings 0/0/0.
  Превью с открытым тултипом обновлены (`tips-tooltip-ellipsis-*`, `tips-tooltip-icon-*`).

### 6) Документация, превью, проверки — DONE
- Обновлены `shared/atlas-text.js`, `shared/tooltip.js`, `shared/mock.css`, `shared/mock.js`,
  `shared/viewer.js`, `index.html`, `tools/build_mockups.py`, `tools/shot_matrix.py`,
  `tools/audit_layout.py`, добавлены `tools/check_text_pixels.py` и `tools/check_tooltip.py`;
  атлас v2.1 и `atlas/{SOURCE.md,metrics.json,metrics.js,coverage_report.*}`; `report.md` (§4.14 и
  обновления), `README.md`, `PROGRESS.md`, `previews/README.md`, строка 06 в
  `docs/current_research/README.md`.
- `previews/`: **26 PNG, 1 386 693 Б** (обновлены 22 существующих + добавлены
  `main-1920x1080-ru`, `main-3840x2160-ru`, `tips-1920x1080-ru`, `tips-3840x2160-ru`).
- Проверки: `build_mockups.py` — PASS; `verify_coverage.py` — PASS (9 fonts, 171/191, 2 981 888 Б,
  0 ошибок); `contrast.py` — PASS; `check_tooltip.py` — PASS; `check_text_pixels.py` — PASS (15
  кейсов); точечная съёмка (10+21+2+1+1 = 35 снимков) — `bad=0`, `analyze_shots` — `empty=0`;
  `audit_layout` точечно (27+2+6 = 35) — `with_issues=0, errors=0`; `check_mojibake.py` — OK.
  Полная матрица 126 снимков не гонялась (по требованию PO — при приёмке оркестратором).

---

## 0a. Раунд ревью PO 1 (2026-12-18): ellipsis+тултип, tip «?», скроллбар-аудит, модалки/TEXT BOX

### 1) Ellipsis + показ полной строки — DONE
- В `shared/atlas-text.js` добавлена обрезка `data-ellipsis="<W вирт. px>"` по метрикам
  **advance** текущего страйка: если `sum(advance) + spacing·(n−1) > W·scale`, префикс
  обрезается по глифам и добавляется `…` (U+2026 — есть в атласе IBM Plex Sans), с учётом
  `letter_spacing`; экспорт `MTText.ellipsize(text, small, maxW)`.
- Обрезанный элемент получает класс `.ellip` (пунктирное подчёркивание `1px dotted var(--line2)`,
  в фокусных/инверсных строках — `currentColor`), `tabindex="0"` (клавиатурный фокус; в ui_layer —
  аналог фокуса геймпада), `data-ellipsis-active="1"`, `data-full-text`, `aria-label` = полный текст.
- `shared/tooltip.js`: одиночный тултип `.mt-tooltip` внутри `.stage` (рисуется тем же атласом,
  без CSS-шрифтов). Ховер: показ через **300 мс**, скрытие через **80 мс**, автоскрытие **10 с**;
  фокус (Tab/будущий геймпад) — сразу; Esc закрывает. Позиционирование в виртуальных px:
  ширина переноса **360 px** (несколько строк), клампинг в safe area **64×36**; при нехватке
  места снизу — **сверху**; при выходе за правый край — сдвиг влево; не выходит за кадр/safe area.
  RU/EN — из `data-ru/data-en` (ellipsis) или `data-tip-ru/data-tip-en` (tip), на смене языка/масштаба
  тултип скрывается/перерисовывается. Диагностика/превью: `?tip=<id>` (sticky), `?audit=1`.
- Работающий hover проверен в реальном браузере: `mouseover` → через 330 мс `.mt-tooltip.on`
  (`display:block`, rect `[95,255,368,54]`), `mouseout` → скрыт через 80 мс; `focusin` показывает
  сразу; Escape скрывает; тестовый анкор у нижнего правого края → тултип **над** анкором,
  внутри safe area (`inSafe=true`, `aboveAnchor=true`).
- Демо-экран **TIPS** (RU/EN): 4 строки ellipsis (обычная, короткая обрезка, фокусная, полная
  строка без подчёркивания), правила для `ui_layer`, состояния tip, TEXT BOX.
- Документированы правила `ui_layer`: определение переполнения по advance, ширина, U+2026 из атласа,
  событие/состояние ховера/фокуса, таймеры в тиках, бюджеты команд/шрифтов — `report.md` §4.11, §5, §7, §10.

### 2) Скроллбар в маленьких окнах — DONE (аудит + исправления)
- Добавлен headless-аудит вёрстки: `shared/mock.js` (`?audit=1` → `<pre id="audit-out">` с
  `clip / box-overflow / overlap-hintbar / clip-screen`) и `tools/audit_layout.py` — 126 прогонов
  (21 экран × RU/EN × 640×360/1280×720/1920×1080). Итог: `with_issues=0, errors=0`.
- Исправлены обрезания без скроллбара/вёрсткой: `COMPONENTS 1/3` карточка 9-SLICE (нижняя строка
  «9 квадов…» + EN), карточки `COMPONENTS 2/3` (заголовок «КЛЮЧ-ЗНАЧЕНИЕ…», подписи), `COMPONENTS 3/3`
  (подписи, тег «ЗАНЯТ», заголовок скроллбара, нижняя подпись PID), `GARAGE` (баннер 1920),
  `SETTINGS_INPUT` (переполнение правой колонки на 1920), `CALIBRATION` (ширина `.cval` на 640),
  `SCROLLBARS` (нижняя строка правил), `TIPS` (мини-TEXT BOX).
- `SCROLLBARS`: панель «МОДАЛКА · ПЕРЕПОЛНЕНИЕ» заменена на **TEXT BOX · ПЕРЕПОЛНЕНИЕ** (скролл
  в текстовом боксе, а не в модалке) + правило «модалка растёт по высоте (без скролла); много
  текста → TEXT BOX».

### 3) Модалки без скролла: высота по контенту — DONE
- `.modal-grid` переведён на CSS grid 2×2 (560+560, gap 32×12), `.modal-card` — flow-layout
  (`width/height:auto`, `padding 8/18/16`, `gap 8`), заголовок/текст/подсказка/кнопки больше не
  абсолютно позиционированы и не перекрывают друг друга. Подтверждено 640×360/1280×720/1920×1080
  RU/EN: `UI_MODAL_CONFIRM_EXIT_FLIGHT`, `UI_MODAL_CONFIRM_RESTART`, `UI_MODAL_CONFIRM_QUIT_APP`,
  `UI_MODAL_RESET_SETTINGS` — нижний текст и кнопки видны полностью; `audit_layout` — 0 находок.
- Добавлен компонент **TEXT BOX** (`.textbox` + `.scrollbox/.vscroll`, заголовок, скролл, пример
  лицензий) в `SCROLLBARS` и `TIPS`; правило: в модалке — заголовок + 2–3 строки + кнопки; длинный
  текст — отдельный TEXT BOX со скроллом; модалка не скроллится.

### 4) Tip-значок «?» — DONE
- Компонент `.tip`: 28×28 вирт. px (14×14 физ. на 640×360), прозрачный фон, пунктирная обводка
  **2 px dotted currentColor**, знак `?` (ASCII 0x3F из атласа), цвет обводки и знака = цвет
  текста (`hi` 15.16:1, `dim` 5.63:1, `focus-fg` 12.39:1; `tip_ui_3=True` в `colors/contrast.py`).
  Без CSS-шрифтов. Тултип — тот же механизм, что у ellipsis (ховер/фокус/геймпад, safe area,
  RU/EN). Добавлены состояния normal/dim/amber/focus в `TIPS`; применён в 4 реальных местах:
  `SETTINGS_INPUT` («Мёртвая зона»), `SETTINGS_A11Y` («Снижение мерцания CRT»),
  `SETTINGS_SYS` («Сбросить настройки»), `CALIBRATION` («Уход центра»), `PID_RATES` (заголовок FF).

### 5) Документация и превью — DONE
- Обновлены `report.md` (разделы 1–7, 9–11, приложения), `README.md`, `PROGRESS.md`,
  `previews/README.md`, строка 06 в `docs/current_research/README.md`.
- Атлас **не перегенерировался**: `…` (U+2026) и `?` (U+003F) уже есть в наборе (191 глиф);
  используется 171/191. TTF не скачивался/не коммитился.
- `previews/`: **22 PNG, 1 019 002 Б** (обновлены settings-input/calibration/scrollbars/pid-rates;
  добавлены `modals-640x360-ru`, `modals-1280x720-en`, `tips-*` RU/EN/640, `tips-tooltip-ellipsis-*`,
  `tips-tooltip-icon-*`, `components-1-1280x720-ru`, `scrollbars-640x360-ru`).

---

## 1. Предыдущий раунд (2026-12-18, завершение TODO 1–3, A6, PID-таблица)

### TODO 1 — Калибровка пульта и привязки
- Изучены практики FPV-симуляторов и конфигураторов (VelociDrone, Liftoff, DRL Sim, Uncrashed,
  FPV SkyDive, Betaflight Configurator, RealFlight; источники с URL и датой обращения — `report.md`
  §11): общий паттерн «устройство → оси → центр → края → deadzone/trim/invert → проверка/сохранение»,
  Betaflight `Auto` в Modes (переключить тумблер → захват AUX), Receiver-бары/`rxrange`/центр
  тримом, VelociDrone `ASSIGN STICKS`/`CALIBRATE` (Zero/Dead Zone/Sensitivity/Invert),
  Liftoff `Calibrate → Start Calibration` и опция джойстика в OSD.
- Новый экран **`CALIBRATION`** (RU/EN): 6 шагов (устройство → центр → края/углы 4/4 → газ
  мин/макс → deadzone/trim/endpoints → проверка/сохранение), прогресс 3/6, live-индикаторы
  стиков и 4 полосы каналов (`min / center / max`, live-маркер), подсказка/ошибка, таймаут шага
  20 с и повтор, отмена без сохранения, кнопки Далее/Назад/Повтор/Отмена; проверка дрейфа центра.
- Новый экран **`BINDINGS`** (RU/EN): таблица функций с AUX/диапазоном/этапом (MVP: ARM, PREARM,
  ANGLE/HORIZON; post-MVP: FLIP/TURTLE, BEEPER, VTX PIT, BLACKBOX, свободный AUX), панель
  автоопределения тумблера: «нажмите переключатель», захват канала/направления по фронту
  (удержание 0.3 с), ожидание 4 с/10 с, таймаут 10 с без изменения привязки, конфликт →
  подтверждение замены; AUX1 (ARM) не используется меню.
- Обновлены `SETTINGS_INPUT` (режим стиков MODE 2, мастер калибровки, привязки функций, trim/
  endpoints) и `SETTINGS_A11Y` (опция «Индикаторы стиков»). Компоненты — `COMPONENTS 3/3`.
- Рекомендации для `ui_layer`/`platform_hid` в `report.md` §4.6/§10: использовать существующие
  `hid_poll_raw`, `hid_calibration_*`, `hid_eval_switches`, `hid_profile`, `hid_set_profile`;
  расширение событий/настроек — append-only по ADR, API `ui_layer.h` не меняется.

### TODO 2 — Индикаторы стиков
- В `FLIGHT` добавлены два квадрата 84×84 вирт. px (42×42 физ. на 640×360) в нижних углах safe
  area (x=64 / right=64, y=512…632), вне рамки OSD 192…1088; крест/рамка 2 px, deadzone 12×12
  (15 %), точка 8×8, метки газа min/mid/max, подписи `L · ГАЗ/РЫСК` / `R · КРЕН/ТАНГАЖ`,
  статус `ARMED · MODE 2` / `ARMED · 47%`.
- Mode 2 по умолчанию (левый — газ/рыск, правый — крен/тангаж), Mode 1/3/4 описаны и показаны
  в компонентах (swap осей); состояния ARM (cyan/amber/ok) и DISARM (dim, `line/line2`);
  ретро-стиль без свечения/блюра/градиентов; опция вкл/выкл в `SETTINGS_A11Y` (по умолч. ВКЛ),
  режим стиков в `SETTINGS_INPUT`.
- Компоненты: `COMPONENTS 3/3` (индикатор Mode 2, ARM/DISARM/Mode 1, правила deadzone/точек).

### TODO 3 — Скроллбары
- Спроектирован общий компонент: трек 16 вирт. px (8 физ. на 640×360), ползунок ≥ 24 вирт. px
  (12 физ.), стрелки ↑/↓ 16×16, отступ контента 22 px; при помещении контента скрыт, при
  переполнении трек виден всегда; колесо — 1 строка, PgUp/PgDn — страница, ↑↓ — фокус; состояния
  idle (`dim` 6.06:1), hover (`ok` 11.28:1), active (`amber` 11.8:1), disabled (`line2`);
  без скруглений/градиентов.
- Новый экран **`SCROLLBARS`** (RU/EN): список настроек 16 строк (видно 9, прокрутка), модалка
  выбора пресета с переполнением (активный ползунок), состояния/правила; компоненты в
  `COMPONENTS 3/3`.
- Контраст добавлен в `colors/contrast.py` (`scroll_ui_3`, `stick_ui_3` — PASS).

### PID-таблица
- Причина дефекта: вложенный `.pcell > .pcell.sel` (двойная ширина выбранной ячейки) и
  центрирование; исправлено на единую левую сетку `130 + 4×92` px, padding 10 px, выбранная
  ячейка выравнивается по левому краю, вертикальные границы ячеек — `1px dotted var(--line)`
  (как строки). Проверено на 640×360/1280×720/1920×1080 RU/EN, выбранная и обычные ячейки;
  компактный вариант — в `COMPONENTS 3/3`. Заодно устранены обрезания/наложения нижних подписей
  `PID_RATES` на 1920×1080 и длинных подписей FLIGHT.

### A6 — `previews/` (раунд до ревью PO; подборка на тот момент — 22 PNG / 1 019 002 Б; текущая — 26 PNG / 1 386 693 Б, см. §0)
- Добавлены 13 PNG (551 854 Б) в `previews/`: MAIN, FLIGHT, SETTINGS_INPUT, CALIBRATION (RU/EN),
  BINDINGS, SCROLLBARS, PID_RATES (RU/EN) на 640×360 и 1280×720; описание и команда съёмки —
  `previews/README.md`.

### Отчёт, README, артефакты
- `report.md` переписан/дополнен по `TEMPLATE-report.md`, статус **review**: новые разделы
  §3.4–3.8 (альтернативы), §4.6–4.10 (калибровка/биндинги, стики, скроллбары, PID-таблица,
  post-MVP-границы), §5 (формулы), §6–8 (данные/бюджеты/детерминизм), обновлены §2, §9, §10,
  §11 (проверенное vs оценки, веб-источники с URL и датой 2026-12-18), приложения A–D.
- `README.md` обновлён (новые экраны, previews, счётчики 120 снимков / 170 глифов).
- `atlas/coverage_report.{json,md}`, `colors/contrast_report.{json,md}` перегенерированы.
- Атлас не перегенерировался: новых глифов не потребовалось (использовано 170 из 191 встроенных
  глифов; TTF в репозитории отсутствует).
- Post-MVP-идеи (экран rates с кривыми газа/рейтов и вращаемой 3D-моделью квадрокоптера; такая
  же модель в мастере калибровки) сознательно **не реализовывались** и отмечены в `report.md`
  §4.10/§10; кандидаты в бэклог.

---

## 2. TODO-статус (все пункты закрыты)

| # | Пункт | Статус | Комментарий |
|---|---|---|---|
| 1 | Калибровка пульта (мастер, биндинги, автоопределение тумблера) | **DONE** | экраны `CALIBRATION`/`BINDINGS`, `SETTINGS_INPUT/A11Y`, `COMPONENTS 3/3`; источники и рекомендации — `report.md` §3.4–3.5, §4.6, §10 |
| 2 | Индикаторы стиков (квадраты с крестиками/точками) | **DONE** | `FLIGHT`, `COMPONENTS 3/3`; Mode 2/1, ARM/DISARM, deadzone, опция A11Y; `report.md` §3.6, §4.7 |
| 3 | Скроллбары для маленьких окон | **DONE** | экран `SCROLLBARS`, `COMPONENTS 3/3`, состояния/контраст; `report.md` §3.7, §4.8 |
| 4 | Сглаживание шрифтов (640×360) | **DONE** | grayscale-AA хинтованные страйки 8/12/16/18/24, 1:1 физ. px, выбор по масштабу; `atlas-text.js` v2; отчёт §3.1/§4.3 |
| 5 | Й/Ё и диакритика/выносные | **DONE** | ячейки по bbox, baseline от ascent; `verify_coverage.py` проверяет `Й≠И`, `Ё≠Е`; «СВОБОДНЫЙ ПОЛЁТ» корректен |
| 6 | Стрелки `←/→` строго друг под другом, текст по центру | **DONE** | `.srow .sv` сетка 14px/212px/14px, `.sel-strip` сетка; placeholders для action/none |
| 7 | Межбуквенный интервал (letter-spacing) | **DONE** | `letter_spacing_px` 0/1/1/1/2 в метриках; защита `advance ≥ ink_maxX+1` |
| A1 | Корректная генерация малых атласов | **DONE** | `generate_atlas.ps1` v2, `finalize_atlas.py`; метрики/атласы/хеши обновлены |
| A2 | Хинтинг растровых атласов | **DONE** | pre-baked GDI+ `AntiAliasGridFit`; альтернативы в `report.md` §3.2; детерминизм через SHA-256 |
| A3 | Размер атласа | **DONE** | 9 POT R8 (v2.1, 8–48 px) = 2 981 888 Б = 2.84 МиБ (4.44 %); уникально 2.59 МиБ (4.05 %); отчёт §3.3/§7 |
| A4 | Проверки `verify_coverage.py`, `SOURCE.md` | **DONE** | PASS (171/191 использовано, включая `…` и `?`, 9 fonts, 0 ошибок); точечные снимки/аудит + `check_text_pixels`/`check_tooltip` |
| A5 | Полный `report.md` по шаблону | **DONE (review)** | разделы 1–11 + приложения A–E; статус review |
| A6 | `previews/` | **DONE** | 26 PNG (1 386 693 Б, 640×360…3840×2160) + `previews/README.md` |
| PID | PID-таблица: левая сетка и границы ячеек | **DONE** | `mock.css` `.ptable-*/.pcell`, `screen_pid`, `COMPONENTS 3/3`; проверено 3 разрешения RU/EN |
| PO-1 | Ellipsis + тултип полной строки (ховер/фокус, safe area, RU/EN) | **DONE** | `atlas-text.js` (`data-ellipsis`, U+2026), `tooltip.js`, `.ellip`, экран `TIPS`; `report.md` §4.11 |
| PO-2 | Скроллбар в маленьких окнах: аудит всех экранов/компонентов | **DONE** | `tools/audit_layout.py` + `?audit=1`: 126 прогонов, `with_issues=0`; исправлены обрезания `COMPONENTS 1–3`, `GARAGE`, `SETTINGS_INPUT`, `CALIBRATION`, `SCROLLBARS`, `TIPS` |
| PO-3 | Модалки без скролла: высота по контенту; компонент TEXT BOX | **DONE** | `.modal-grid`/`.modal-card` flow-layout; `.textbox` + скролл в `SCROLLBARS`/`TIPS`; `report.md` §4.13 |
| PO-4 | Tip-значок «?» (пунктир, прозрачный фон, цвет текста, тултип) | **DONE** | `.tip` 28×28 в раунде 1; переработан в PO-6 (18/22 px, 1 px dotted, currentColor); применён в `SETTINGS_INPUT/A11Y/SYS`, `CALIBRATION`, `PID_RATES`, `TIPS`; `tip_ui_3=True` |
| PO-5 | Ellipsis без уменьшения шрифта; пунктир сохранить | **DONE** | наследование `.sm` в `atlas-text.js`; обрезка не меняет страйк/line-height; проверено TIPS 5 разрешений (`check_text_pixels.py` PASS) |
| PO-6 | Tip «?» по высоте строки, 1 px dotted, цвет текста | **DONE** | `.tip` 22×22 body / 18×18 small, `1px dotted currentColor`, `?` из атласа; `tip(small=...)`; TIPS-демо normal/dim/accent/focus/disabled |
| PO-7 | Шрифты 1920×1080/4K: причина ресайза и исправление | **DONE** | `transform: scale` → CSS `zoom`; страйки 32/24/48/36 px; атлас v2.1 (2.84 МиБ); `check_text_pixels.py` PASS (0 расхождений) |
| PO-8 | Одинаковые плашки — один кегль/высота/паддинг | **DONE** | типографическая шкала/токены в `mock.css`; `.sm`-наследование; исправлены BINDINGS-кнопки, PID-заголовок, SCROLLBARS-строки, demo-модалка; COMPONENTS_2 подпись |
| PO-9 | Тултип: 0 мс, следование за мышью, без анимации | **DONE** | `tooltip.js` (timings 0/0/0, mousemove-follow, мгновенное скрытие); `check_tooltip.py` PASS (1280/1920) |
| P-MVP | Rates-кривые и 3D-модель квадрокоптера | **OUT OF SCOPE** | сознательно post-MVP, не реализовано; `report.md` §4.10 |

---

## 3. Проверки (2026-12-18, из `docs/current_research/06_ui_design_night_crt/`)

### Раунд 2 (финальные, выборочно — по требованию PO без полной матрицы 126)
- `python tools/build_mockups.py` → `built fosfor` — **PASS**.
- `python atlas/verify_coverage.py` → `coverage: html=3 css=3 used=171/191 fonts=9 r8=2981888B errors=0`
  — **PASS** (проверяет 9 страйков/роли/tiers, SHA-256, AA, `Й≠И`, `Ё≠Е`, `…`/`?`).
- `python colors/contrast.py` → **PASS** (те же значения; `tip_ui_3=True`).
- `python tools/check_tooltip.py` → **PASS**: 1280×720 `base=(95,261)`, move1 `(125,241)`,
  move2 `(137,249)`; 1920×1080 scale 1.5 `base=(95,243)`, move1 `(115,229.667)`, move2 `(123,235)`;
  mouseout/focusout — скрыт сразу; focusin/Escape — работают; timings `0/0/0`, transition `0s`.
- `python tools/check_text_pixels.py` → **PASS** (15 кейсов: TIPS×5 разрешений, MAIN/SETTINGS_INPUT
  ×1920/3840) — все непрозрачные пиксели canvas совпадают с bitmap атласа 1:1 (допуск ±1),
  `ellipsis` высота = `small` (10/18/27/36/54 px).
- `python tools/shot_matrix.py <temp> --screens TIPS,MAIN --langs ru --res 640x360,1280x720,1920x1080,2560x1440,3840x2160`
  → `shots: 10 total, bad=0`; `--screens SETTINGS_INPUT,CALIBRATION,MODALS,COMPONENTS_1,PID_RATES,SCROLLBARS,BINDINGS --langs ru --res 640x360,1280x720,1920x1080`
  → `21 total, bad=0`; `--screens TIPS,MODALS --langs en --res 1280x720` → `2 total, bad=0`;
  тултипы `--extra "tip=demo-ell|demo-tip"` → `1+1, bad=0`; `analyze_shots.py` →
  `analyzed=35 sizes=[(640,360),(1280,720),(1920,1080),(2560,1440),(3840,2160)] empty=0`.
- `python tools/audit_layout.py --screens TIPS,MAIN,SETTINGS_INPUT,CALIBRATION,MODALS,COMPONENTS_1,PID_RATES,SCROLLBARS,BINDINGS --langs ru --res 640x360,1280x720,1920x1080`
  → `checked=27 with_issues=0 errors=0`; EN TIPS/MODALS 1280 → `2/0/0`; 2560/3840 TIPS/MAIN/SETTINGS_INPUT
  → `6/0/0`; ранее в раунде — `42/0/0` (7 экранов × RU/EN × 3 разрешения) и `COMPONENTS_2` после
  правки подписи — `6/0/0`. Полная матрица 126 — при приёмке оркестратором.
- `python scripts/check_mojibake.py --root <repo>` → **OK (573 файла, бинарных пропущено 109)**.
- `previews/`: 26 PNG, 1 386 693 Б; визуально проверены TIPS/MAIN/SETTINGS_INPUT/CALIBRATION/
  MODALS/COMPONENTS_1–3/PID_RATES/SCROLLBARS/BINDINGS/FLIGHT.

### Раунд 1 (историческая сводка)
- `verify_coverage.py`: PASS (171/191, 5 strikes, 622 592 Б); точечная/полная матрица 126 — `bad=0`,
  `empty=0`; `audit_layout` 126 — `with_issues=0`; hover тултипа 300/80/10 000 мс (заменено в раунде 2
  на 0/0/0 + следование за мышью); `check_mojibake` — OK.
- Атлас v2.1 перегенерирован из TTF (temp-копия, SHA-256 сверен; TTF не коммитился); SHA-256 и
  TTF-происхождение — `atlas/SOURCE.md`.

---

## 4. Как продолжить (для оркестратора/PO)

1. Приёмка `report.md` (статус review), макетов (`index.html`) и `previews/` (26 PNG) PO/оркестратором.
2. Открытые вопросы PO: список функций биндингов MVP, показ индикаторов стиков по умолчанию,
   Mode 1/3/4 в MVP, append-only ADR на события/настройки калибровки (`stick_mode`,
   `show_stick_indicators`), судьба `★☆◄►`/иконок, выбор палитры из 05; для тултипов/ellipsis —
   append-only ADR на события/состояние ховера/фокуса (`UI_EVT_*`/`ui_state`) и лимит текста в модалках.
3. T-074 — только после приёмки и отдельного указания PO; проверить `ui_build_stats`, golden-хеш, 640×360/1280×720/1920×1080/2560×1440/3840×2160 (1:1 текст, не масштабировать текстуры/UI transform-скейлом),
   640×360/1280×720/1920×1080, работу колеса/PgUp/PgDn, реальные пульты, клавиатурный/геймпадный
   фокус тултипов и отсутствие scroll в модалках.
4. Post-MVP-бэклог: rates-экран с кривыми газа/рейтов и вращаемой 3D-моделью квадрокоптера;
   такая же модель в мастере калибровки.
5. PR #78 не сливать без ревью; при доработках — править только
   `docs/current_research/06_ui_design_night_crt/**` и строку 06 в `docs/current_research/README.md`.
