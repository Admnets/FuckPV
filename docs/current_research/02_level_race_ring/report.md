# 02 — Уровень 1 `race_ring`: геометрия, наполнение, текстуры, элементы трассы и план реализации

**Роль:** Deep Researcher
**Дата:** 2026-12-16
**Статус:** review
**Якоря:** `docs/PRODUCT_DECISIONS.md`; `docs/STATUS.md` («Уровни Stage 3 — план ресерча и реализации»); `docs/ORCHESTRATOR_LOG.md` L-056…L-060; `docs/adr/ADR-029-stage3-levels-schema-props-materials-bounds.md`; `docs/current_research/01_levels_common/{report.md,level_schema_1_1.delta.proposed.json,level_with_track.example.json,props_catalog.schema.proposed.json}`; `docs/current_research/02_level_race_ring/{texture_request.md,textures/README.txt,layout_plan.json}`; `research/CONSTRAINTS.md`; `research/05_graphics_levels/{report.md,binary_format_mtlvl.md,level_schema.json,example_level.json,perf_budget.md}`; `research/09_ai_tooling/{report.md,tool_specs.md,procedural_meshes.md,procedural_textures.md,lightmap_baker.md,ai_agent_workflow.md}`; `docs/handoff/render_retro.md`; `docs/perf/render_retro.md`; `include/mt_api/render_retro.h`; `tools/{mtool.py,mtlvl_build.py,mtlvl_schema.py}`; `src/render/{rr_level*.c,ref/rr_ref.c}`
**Рабочая папка:** `docs/current_research/02_level_race_ring/`

Краткий вывод: `race_ring` — компактная открытая арена 160×160 м (игровая зона, `world.bounds`
192×192×54 м) с замкнутой визуальной гоночной петлёй ≈289,5 м из 6 ворот-ориентиров (стартовая
арка 4,0×2,8 м, square 2,0×2,0, hex 2,2×2,2, square на контейнере-башне, hoop Ø2,4, square
2,0×2,0), 6 динамических флагов + 4 статических, 2 барьера-хардла, ангара-ориентира в центре и
бордюра декора снаружи стен. Ворота и элементы трассы — **обычные пропы** `level.json` схемы
1.1 (режим `freestyle`, `gates=[]`, `checkpoints=[]`, `race={}`/опущен, без таймера/рекордов);
справочный слой `track` (замкнутый маршрут G0→G1→…→G5→G0 по пропам ворот) добавляется по PO/ADR-029,
в MVP не компилируется. Границы — `world.out_of_bounds` (`respawn_after_s` 5–10 с) + невидимые
стены/потолок в `colliders[]`; ворота — полный коллайдер с проёмом (сегменты рамы/стоек в
`colliders[]`). Оценка: ≈10–12 тыс. треугольников L0 (принято PO, detail не добиваем),
≈70–90 draw calls в худшем кадре при «1 видимый `SURF`/`PROP` = 1 draw call» (merge статики в MVP
не реализуется; конвенция ≤150–200 видимых объектов), 16 текстур (≈3,0 МБ VRAM DXT1/RGBA8/R8;
RGB565-фолбэк ≈6,6 МБ), 2 страницы лайтмапов 512² RGB565 (1 МБ), `.mtlvl` ≈4,5–5,0 МБ.
Текстуры-примеры (16 PNG, T-043) лежат в `textures/` и вставлены в §4.6. Блокеры сняты ADR-029
(схема 1.1, `material_ref.diffuse/detail` → `MATL.diffuse_tex/detail_tex` в T-039, схема 1.1 и
`mtool validate` в T-038); остаются объёмы реализации T-038/T-039 и открытые вопросы OQ-4…OQ-6.

---

## 1. Вопросы и рамка исследования

- **Тема:** уровень 1 `race_ring` — геометрия, наполнение, элементы трассы, текстуры и план
  реализации контента (вход для T-038…T-042).
- **Вопросы:**
  1. Геометрия и компоновка арены 150–250 м: границы, зоны, ориентиры, спавн, безопасность
     полёта, невидимые стены + предупреждение/резпавн 5–10 с; сценарий — имитация гоночной петли
     без таймера и рекордов.
  2. Наполнение: состав зон/объектов с параметрами, примеры из FPV-симуляторов (ссылка + дата),
     бюджеты (≤150k tris, цель 50–100k; ≤250 draw calls; VRAM ≤64 МБ).
  3. Элементы трассы: несколько видов (ворота разных форм/подъёмов, флаги, хардлы, разметка,
     баннеры) с описанием/размерами/использованием; несколько вшиваются хардкодом как пропы.
  4. Текстуры: полный перечень, назначение, размеры/палитра с обоснованием VRAM; 10–20 PNG
     примеров в `textures/` (сгенерированы по `texture_request.md` в T-043, проверены и вставлены).
  5. План реализации контента: генераторы/ассеты/лайтмапы, структура `level.json`, что
     коммитить, тесты/валидация, риски.
  6. Открытые вопросы PO и расхождения с `research/05_graphics_levels/example_level.json` и
     `research/09_ai_tooling`.
- **Входит в рамки:** контент уровня `race_ring` для свободного полёта в MVP; элементы трассы
  как пропы без механики; план T-038…T-042; примеры текстур; учёт ADR-029 и решений PO 2026-12-16
  (`docs/current_research/01_levels_common/report.md`, схема 1.1, `track`, `world.out_of_bounds`,
  `material_ref.diffuse/detail`, коллайдеры ворот с проёмом, draw calls без merge).
- **Не входит:** механика гонки/таймера/рекордов и механика `track`; проектирование общей схемы
  (сделано в `01_levels_common`), уровень `bando` (`03_level_bando`), код/генераторы/бинарники
  (правят агенты-разработчики по задачам), изменения `include/mt_api/`, `research/`, `tools/`,
  `src/`, `docs/*` вне этой папки и строки 02 в README.
- **Метод:** анализ первичных источников репозитория (схема, компилятор, валидатор, загрузчик,
  `rr_ref`, handoff/perf, ADR-029, отчёт 01, манифест PNG T-043) и внешних публичных страниц
  FPV-рейсинга (MultiGP, VelociDrone) с датой обращения 2026-12-16; расчёты геометрии/бюджетов
  помечены как оценки, проверены формулы по канону; внешние ассеты не копируются. Не отменяет
  архив `research/`, а дополняет его.

---

## 2. Выводы

| Вывод | Значение/факт | Источник |
|---|---|---|
| Игровая арена | 160×160 м (±80 м), `world.bounds` `[-96,-4,-96]..[96,50,96]` (192×192×54 м) | решение исследования; PO «150–250 м» |
| Петля | 6 ворот-ориентиров, полигон 289,5 м, хорды 44,05–56,85 м, повороты 48–70° | расчёт §5, `layout_plan.json` |
| Ворота в MVP | обычные пропы, `mode="freestyle"`, `gates=[]`, `checkpoints=[]`, `race={}`/опущен; опциональный справочный `track` (замкнутый маршрут по пропам ворот, без механики) — в `race_ring` по PO/ADR-029, в `.mtlvl` v1 не компилируется | PO 2026-12-16; ADR-029 §1; схема 1.1 (`tools/schemas/`, T-038) |
| Размеры ворот | старт-арка 4,0×2,8; square 2,0×2,0 (×2 + башня); hex 2,2×2,2; hoop Ø2,4 | дизайн; MultiGP 5'×5'=1,524 м как референс |
| Элементы трассы | 6 ворот, 6 динамич. + 4 статич. флага, 2 хардла 3,0×1,5, разметка старта, баннеры/таблички, ангар-ориентир, 4 мачты света, декоративные контейнеры/деревья/кусты | §4.3–4.4 |
| Спавн | `(10,331; 1,2; 54,105)`, 12 м до старт-арки, курс `[-0,8609, 0, -0,5087]` | расчёт §5; аналог `research/09/ai_agent_workflow.md` §4 |
| Границы | 4 невидимые стены по ±80 м + потолок 45–46 м в `colliders[]`; предупреждение и таймер-respawn 5–10 с — `world.out_of_bounds` (схема 1.1) + механика `mt_app` Stage 4 | ADR-029 §5; §4.7–4.8; OQ-1 решён |
| Треугольники (оценка) | ≈10–12 тыс. L0 (принято PO, искусственно не добивать); лимит ≤150k tris **на уровень** — error валидатора, цель 50–100k — warning | ADR-029 §1/§6; §7 |
| Draw calls (оценка) | ≈70–90 в худшем кадре (все ~76 видимых `SURF`/`PROP` + sky/post/OSD/UI), типично 40–60; merge статики и `detail_props` в MVP не реализуются (`1 видимый SURF/PROP = 1 draw call`), конвенция ≤150–200 видимых объектов; факт — `rr_stats` в T-042 | ADR-029 §4; §7 |
| Текстуры | 16 PNG (T-043, `textures/`); DXT1 512²×6 + 256²×5, RGBA8×4, R8×1; ≈3,0 МБ VRAM (RGB565-фолбэк ≈6,6 МБ) | §4.6, `textures/README.txt` |
| Лайтмапы | 2 страницы 512² RGB565 ≈1,0 МБ (террейн 2,5 люкселя/м ≈230k, ангар 8/м ≈30k); лимит 8; число страниц — за T-039/T-040 (OQ-5) | §5.4 |
| `.mtlvl` (оценка) | ≈4,5–5,0 МБ (TEXD ≈3,1 + LMPD 1,05 + MESD ≈0,6 + мета) | §7 |
| Статус ADR-029 | решено: схема 1.1 (`track`, `world.out_of_bounds`, `material_ref.diffuse/detail`), `.mtlvl` v1 без изменений, `mtool validate` + лимит 150k error, полный коллайдер ворот с проёмом, без merge/`detail_props`; остаются объёмы T-038/T-039/T-040 и OQ-4…OQ-6 | ADR-029; §4.10, §10 |

---

## 3. Альтернативы и сравнение

### 3.1 Форма петли и арены

| Вариант | Длина петли | Читаемость в FPV | Сложность/риск | Вердикт |
|---|---:|---|---|---|
| **Иррегулярное кольцо 6 ворот вокруг центрального ангара (выбран)** | 289,5 м | высокая: центр-ориентир, углы 48–70°, хорды 44–57 м | средняя; ворота-пропы | **выбран**: соответствует «имитации гоночной петли» без таймера |
| Восьмёрка с перекрестьем | ≈340 м | средняя | пересечение маршрутов и коллизий, сложнее безопасность | нет |
| Линейный спринт с возвратом | ≈220 м | средняя (назад по той же линии) | встречный поток, скучнее | нет |
| Кольцо R=28 м как `freestyle_spot` (`research/09` §7.3) | 164,7 м | высокая | слишком тесно для 5" и «компактной арены 150–250 м»; максимум 5 ворот | нет |
| Большой круг 250+ м | >350 м | средняя (ориентиры мельче) | выходит за компактную арену | нет |

### 3.2 Ворота: `gates[]` против пропов

| Вариант | Механика | Вторая валидация G1–G9 | Рендер в `rr_ref` | Вердикт |
|---|---|---|---|---|
| `gates[]` + `checkpoints[]` (как `research/05/example_level.json`, `research/09` §7.1) | гонка/чекпоинты/таймер (вне MVP) | да, автоматически | `GATE` **не рисуется** в `rr_ref` (T-026) | нет для MVP |
| **Пропы `props[]`/`static_geometry` + справочный слой `track` (выбран)** | нет механики; визуальный ориентир; маршрут описан в `track.route.nodes[]` (ссылки на пропы ворот) | нет G1–G9; проверки `T-01…T-10` схемы 1.1 + свои проверки T-040 | `PROP`/`SURF` рисуются, текстуры/лайтмапы поддержаны; `track` в `.mtlvl` v1 не компилируется | **выбран** по PO 2026-12-16 и ADR-029 §1 |

### 3.3 Рельеф и свет

| Вариант | Тris | Коллизия | Лайтмапы | Вердикт |
|---|---:|---|---|---|
| **Плоское поле y=0 + `col_ground` box (выбран)** | 4 608 (сетка 48×48 на 192×192 м) | тривиальная, без дыр | террейн 2,5 люкселя/м ≈230k, 1 страница 512² | **выбран**: «максимально плоская площадка» как в MultiGP UTT |
| Heightmap 96×96 с `amp=2 м` | 18 432 | trimesh-коллайдер, V-05/08 warning, риск дыр | 2–4 страницы, дольше бейк | нет для MVP |
| Террейн 96×96 flat | 18 432 | box | то же | избыточно: плоскому полю не нужна тесселяция 2 м |

### 3.4 Текстуры: форматы

| Вариант | Размер VRAM (набор) | GL 2.1 | `rr_ref` | WebGL1 | Вердикт |
|---|---:|---|---|---|---|
| **DXT1 (opaque) + RGBA8 (декали) + R8 (detail) (выбран)** | ≈3,0 МБ | да (S3TC) | да: форматы 0/1/2/7 поддержаны | фолбэк RGB565 ≈6,6 МБ | **выбран**; DXT5/ETC1/ASTC `rr_ref` не поддерживает |
| Все RGBA8/RGB565 512² | 15–35 МБ | да | да | да | лишний расход, нет ретро-квантования |
| Индексные 8-бит + палитра в шейдере | — | нет палитровых текстур в GL 2.1 core | — | нет | отклонено в `research/05` §2.5 |

---

## 4. Анализ/архитектура/механизмы

### 4.1 Концепция и зоны арены

**Тема:** «испытательный полигон „Кольцо“» — компактная открытая площадка в духе ретро-2000-х:
утрамбованная земля/трава с асфальтовой стартовой плитой, бетонный ангар-ориентир в центре,
контейнеры и мачты освещения по периметру, ворота из оцинкованной трубы с флагами и
жёлто-чёрными барьерами. Арена читается с одного взгляда: центральный ангар + 6 ворот по
кольцу + 4 мачты света в углах.

| Зона | Границы | Содержимое | Назначение |
|---|---|---|---|
| Стартовая зона (юг, +Z) | x∈[-12,12], z∈[42,66] | асфальтовая плита 24×24 м, старт-арка 4,0×2,8 м (z=48), линия-шахматка 4×0,8 м, 2 флага, спавн (z=54,1) | спавн, точка ориентации, «линия старта» |
| Кольцо ворот (маршрут) | радиус ≈44–49 м от центра | 6 ворот (арка, square, hex, square-башня, hoop, square), флаги, 2 хардла, стрелки/таблички | имитация гоночной петли (замкнутый маршрут-ориентир) |
| Центр | радиус ≈8 м | ангар 12×8×6 м с вывеской `RING` (лицом к старту), коллайдер | визуальный якорь, естественный обход по кольцу |
| Периметр внутри стен | 8 м до стен ±80 | свободные манёвренные карманы, 2 хардла | развороты, «свечки», безопасные зоны |
| Внешний бордюр (за стенами) | 80…96 м | 4 мачты света, 2 декоративных контейнера, 8 деревьев, 12 кустов | ретро-силуэт, глубина кадра, fog wall (`fog.end_m=180`) |
| Невидимые границы | ±80 м, потолок 45 м | 4 стеновых коллайдера + потолок; `world.out_of_bounds` (warning 8 м, respawn 8 с) + механика `mt_app` Stage 4 | безопасность полёта |

### 4.2 Геометрия, координаты, безопасность

Система координат — метры, Y вверх, −Z вперёд (`research/CONSTRAINTS.md` §3). Ворота заданы
центром проёма, локальный −Z = направление прохода (как `gate` в `level_schema.json`); для
пропов используется тот же принцип: `mesh://...gate_*` строится генератором `gate` с origin в
центре проёма и локальным −Z = направление прохода, поэтому `transform` пропа = position/rotation
ворота (по `research/09_ai_tooling/procedural_meshes.md` §3–4). Точные координаты — в
`layout_plan.json` (артефакт исследования, не компилируется).

| Ворота | Тип/элемент | Центр проёма (x,y,z) | Проём w×h, м | Квитанция/стойки | Роль на петле |
|---|---|---|---:|---|---|
| `pr_gate_00_start` | арка (`arch`) + баннер `START` | (0, 1,4, 48,0) | 4,0×2,8 | `feet=none` (стойки арки на земле) | старт/финиш, вход в петлю |
| `pr_gate_01` | square 2,0 | (−44, 2,2, 22,0) | 2,0×2,0 | poles 1,1 м | левый поворот |
| `pr_gate_02` | hex 2,2 + split-S флаги | (−46, 3,4, −22,0) | 2,2×2,2 | poles 2,2 м | высокая точка, split-S |
| `pr_gate_03_tower` | square 2,0 на контейнере-башне | (−10, 4,3, −46,0) | 2,0×2,0 | poles 0,6 м на контейнере (верх 2,59 м) | «tower»-элемент, нижний облёт контейнера |
| `pr_gate_04` | hoop Ø2,4 | (36, 3,0, −34,0) | 2,4×2,4 | poles 1,7 м | скоростной проход, кольцо |
| `pr_gate_05` | square 2,0 | (44, 2,2, 12,0) | 2,0×2,0 | poles 1,1 м | выход на стартовую прямую |

Направления прохода (нормированы на следующее ворота) и кватернионы `[x,y,z,w]` (yaw-поворот
вокруг Y): `gate_00` dir (−0,8609, 0, −0,5087), q (0, 0,4956, 0, 0,8685); `gate_01` dir
(−0,0454, 0, −0,9990), q (0, 0,0227, 0, 0,9997); `gate_02` dir (0,8321, 0, −0,5547), q
(0, −0,4719, 0, 0,8817); `gate_03` dir (0,9676, 0, 0,2524), q (0, −0,7913, 0, 0,6114);
`gate_04` dir (0,1713, 0, 0,9852), q (0, −0,9963, 0, 0,0860); `gate_05` dir (−0,7740, 0, 0,6332),
q (0, 0,9037, 0, 0,4282).

**Спавн:** `sp_free_start` в `(10,331; 1,2; 54,105)` (12 м до `gate_00` по линии подхода, курс =
`pass_direction` `gate_00`), `altitude_agl_m=1.2`, `drone_class="5inch_freestyle"`;
`sp_respawn` там же на высоте 2,5 м (`kind="respawn"`). Класс уровня `5inch_freestyle`:
уровень должен быть летабелен и для 3" cinewhoop/7" (проёмы ≥2 м дают запас; 7" габарит
≈0,45 м по винтам — запас в 2,0-м проёме ≈0,55 м на сторону, 1,524-м MultiGP-проём был бы тесен
для 7", поэтому выбраны 2,0–2,4 м; оценка).

**Безопасность полёта:**
- открытое плоское поле без узких щелей: минимальный проём между коллайдерами > 3 м, высота
  полёта до 44 м, «пол» ровный y=0;
- все твёрдые объекты — статические box-коллайдеры без наклонных граней; **ворота получают
  полный коллайдер с проёмом** (решение PO/ADR-029 §5): 4 сегмента рамы вокруг проёма (верхняя/
  нижняя балки и 2 боковые стойки) + стойки до земли в `colliders[]`; проём w×h остаётся
  свободным, сегменты стыкуются гранями без объёма пересечения (V-09), проход не перекрыт;
- зона «мёртвой петли»: ширина кольца 8–12 м до стен; `world.out_of_bounds` задаёт
  `warning_distance_m=8`, `respawn_after_s=8` (диапазон 5–10), `respawn_point="sp_respawn"`;
- потолок 45–46 м ограничен невидимым коллайдером (высота предупреждения — на стороне `mt_app`).

**Невидимые стены, `world.out_of_bounds` и резпавн (реализация):** 4 box-коллайдера в
`colliders[]` (внутренняя грань ровно ±80 м, высота 0…50 м) + потолок 45…46 м; стены и потолок
стыкуются гранями без объёма пересечения (иначе V-09). По ADR-029 §5 в схеме 1.1 добавлен
`world.out_of_bounds`: `enabled=true`, `hard_wall=true`, `warning_distance_m=8.0`,
`warning_message_key="oob.return_to_bounds"`, `respawn_after_s=8.0`, `respawn_point="sp_respawn"`
(жёсткие границы — стены/потолок в `colliders[]`, а не `world.bounds` целиком: бордюр 16 м до
`bounds` отведён под декор). Предупреждение «вернуться в границы» и таймер-резпавн 5–10 с
детерминированно от тика реализует `mt_app` **Stage 4**; `triggers[]` опциональны, не канон для
таймера. В уровне: стены, потолок, `sp_respawn`, `world.out_of_bounds`. OQ-1 решён.

### 4.3 Элементы трассы (виды, размеры, использование)

Референсы: MultiGP — стандартные ворота 5'×5' (1,524×1,524 м), чемпионские 7'×6' (2,134×1,829 м),
башня (tower — ворота на высоте 5 футов), double tower, ladder (3 ворот столбцом), dive gate
(высота 15'), launch gate, split-S с флагами в 1,5' позади и сбоку, offset 90, hurdle 5'×10'
(1,524×3,048 м), super hurdle, gate+flag (боковая панель 5'×1'), флаги; UTT использует 5 ворот и
5 флагов и помещается на футбольном поле (MultiGP, дата обращения 2026-12-16). В VelociDrone
есть редактор трасс с воротами/флагами/препятствиями и объект windsock (VelociDrone Manual,
2026-12-16). Наши размеры масштабированы под 5" и валидатор (`RR_DRONE_ENVELOPE_R=0.16 м`,
минимум проёма 0,60 м): 2,0–2,4 м вместо 1,524 м.

| # | Элемент | Описание/размеры (м) | Кол-во в уровне | Использование | Источник идеи |
|---:|---|---|---:|---|---|
| 1 | Стартовая арка `arch` + баннер | проём 4,0×2,8; рама 0,15×0,18; баннер 3,6×0,6 над проёмом; 4 LED-полосы | 1 | `gate_00` на z=48, лицом к спавну | «start/finish gantry»; MultiGP `gate+flag` |
| 2 | Square-ворота 2,0 | проём 2,0×2,0; рама 0,09×0,12; стойки 6-гранные на 1,1 м; табличка номера, стрелка, LED | 2 (G1, G5) + 1 (G3 на башне) | базовый маршрут; читаемость с 23–25 м | MultiGP 5×5 gate |
| 3 | Hex-ворота 2,2 | проём 2,2×2,2; вписанный r≈0,984 (клиренс 0,824 ≥ 0,10); стойки 2,2 м | 1 (G2) | «техническая» высокая точка | форма `gate/hex` из `research/09` |
| 4 | Tower-ворота на контейнере | square 2,0 сверху на контейнере 6,06×2,59×2,44; стойки 0,6 м до крыши; проём снизу ≥2,8 м | 1 (G3+`pr_container_tower`) | аналог MultiGP `tower`: облёт/пролёт сверху | MultiGP 5×5 tower |
| 5 | Hoop-кольцо Ø2,4 | кольцо S=12, диаметр 2,4; стойки 1,7 м | 1 (G4) | скоростной проём, контрастная геометрия | кольцо `hoop` (`research/09`), DRL-подобные кольца |
| 6 | Split-S флаги | 2 флага 1,2×0,8 на древках 2,5 м; 1,0 м позади и ±2,0 м вбок от оси G2 | 1 пара (G2) | линия «вверх-через» через hex-ворота | MultiGP split-S (1,5' за/сбоку) |
| 7 | Флаги-ориентиры | ткань 1,2×0,8 (48 tris, `animation.kind=flag`), древко 16 tris | 6 динамич. (старт ×2, G2 ×2, G4 ×2) + 4 статич. | трассировка линии и ретро-антураж | MultiGP UTT (5 flags), VelociDrone track editor |
| 8 | Хардл-панель | панель 3,0×1,5, текст `hazard_stripes`, 2 боковые стойки; явный box-коллайдер | 2 (`pr_hurdle_01/02`) | поперечный барьер на середине хорд G1→G2 и G3→G4; нужно набрать высоту | MultiGP hurdle 5'×10' |
| 9 | Стартовая разметка | асфальтовая плита 24×24; полоса-шахматка 4×0,8; стрелки-шевроны на панелях | 1 плита, 1 полоса, 4–6 декалей | визуальная «линия старта» без механики | `markings/checker` (`research/09` §4.8) |
| 10 | Таблички/баннеры | `START` 512×128, `RING` 512×128, атлас номеров 01–06 + стрелка (4×2×128²) | 1+1+1 атлас | навигация, ретро-вывески | VelociDrone «Gate Navigation»-идея, но статичная |

Все элементы — **пропы/статика** в `level.json`, без механики таймера, чекпоинтов и рекордов.
Геометрия ворот строится генератором `gate` (L0 78–170 tris, `procedural_meshes.md` §4);
флаги — `flag` (48 tris) + `pole` (16); хардл — `quad` 3,0×1,5 (2 tris) + 2 `pole` + явный
коллайдер; контейнер — `container` (60 tris); ангар — `building` (≈840 tris); деревья/кусты —
`tree`/`bush`; плита/шахматка/вывески/стрелки — `quad` (2 tris) с `two_sided` для панелей.
**Коллайдеры ворот (PO/ADR-029 §5):** для каждых ворот в `colliders[]` добавляются 4 box-сегмента
рамы в локальных осях ворот (вокруг проёма `w×h`, толщина рамы `t=0,09`, глубина `d=0,12`):
верх `half=[w/2+t, t/2, d/2]`, локальный центр `(0, +(h/2+t/2), 0)`; низ `(0, −(h/2+t/2), 0)`;
левая/правая стойки `half=[t/2, h/2, d/2]`, центры `(∓(w/2+t/2), 0, 0)`; для `feet="poles"` —
2 стойки-бокса `half=[0,04, L/2, 0,04]` под рамой до земли/крыши контейнера. Сегменты
стыкуются гранями (без пересечений >1 мм, V-09), проём не перекрыт; для hex/hoop/arch
прямоугольная рамка снаружи bbox — консервативная, проём `w×h` остаётся свободным. Всего ≈34
сегмента рамы/стоек (6×4 + 5×2) + 10 прочих коллайдеров.

### 4.4 Наполнение и параметры объектов

| Объект | ID (пример) | Меш / материал | Позиция/примечание | Коллайдер |
|---|---|---|---|---|
| Террейн | `sg_terrain` | `terrain` 48×48 (192×192 м, flat y=0), `mat://shared/terrain_ground`, `material_ref.diffuse=tex://shared/terrain_atlas.mttex`, `detail=tex://shared/detail_noise.mttex`, `lightmap.mode=bake`, `luxels_per_meter=2.5` | центр (0,0,0) | `col_ground` box |
| Стартовая плита | `sg_start_pad` | `quad` 24×24 (гориз.), `mat://shared/asphalt_worn`, `lightmap.mode=flat` | (0, 0,02, 54), yaw 0 | — (на полу) |
| Стартовая шахматка | `sg_start_checker` | `quad` 4×0,8 (гориз.), `mat://shared/checker_start`, `flat` | (0, 0,03, 48), yaw 59,42° | — |
| Ангар | `pr_warehouse` | `building` 12×8×6 (module 2, door south), `mat://shared/concrete_wall` | (0, 0, 0) | `col_warehouse` box 6×3×4 |
| Тело ангара (крыша) | — | кровля `corrugated_metal` (часть `building` или отдельный mesh) | — | — |
| Вывеска `RING` | `pr_sign_ring` | `quad` 4×1, `mat://shared/sign_ring` (RGBA8) | (0, 4,2, 4,03), лицом +Z | — |
| Контейнер-башня | `pr_container_tower` | `container` 6,06×2,59×2,44, `metal_painted_rust` | (−10, 1,295, −46), yaw −104,62° | `col_container_tower` |
| Контейнеры декоративные | `pr_decor_cont_1/2` | `container` | (86, 1,295/3,885, 18) за стеной | — (вне зоны) |
| Хардлы | `pr_hurdle_01/02` | `quad` 3,0×1,5 + 2 `pole`, `hazard_stripes` | (−45, 0,75, 0) yaw −177,4°; (13, 0,75, −40) yaw 75,38° | `col_hurdle_01/02` box 1,5×0,75×0,06 |
| Флаги динамические | `pr_flag_*` (6) | `flag` 1,2×0,8 + `pole`, `flag_cloth_red`, `static=false`, `animation.kind=flag` | старт (±3,2 м от G0), split-S G2, G4 | — |
| Флаги статические | `pr_flag_s_*` (4) | те же меши без анимации, `static=true` | у G1, G3, G5, у ангара | — |
| Мачты света | `pr_light_tower_*` (4) | `pole` h=9 м + `quad` 1,2×0,6 (emissive-материал, тёплый цвет `[1.8,1.2,0.5]`) | углы (±84, 0, ±84) за стенами | — |
| Деревья/кусты | `pr_tree_*` (8), `pr_bush_*` (12) | `tree` (40 tris), `bush` (24 tris), `foliage_atlas` (masked) | кольцо 82…94 м, вне стен | — |

**Бюджетные ограничения свойств:** динамических пропов 6 ≤ 24 (V-30; 6 динамических флагов
подтверждены PO); `static=true` пропы **не мержатся** в MVP — merge статики и `detail_props` не
реализуются (ADR-029 §4), `meta.build.merge_static_props=false`, `world.detail_props.enabled=false`;
каждый видимый `SURF`/`PROP` = 1 draw call (см. §7); `shadow`: `blob` у пропов, `projected` у
хардлов; `lod`: у ворот `[18, 45, cull 120]` (из генератора; в `MESD` MVP экспортируется LOD0),
у ангара `[40, 110, cull 180]`; `fog.end_m = 180` (жёсткая дальность отсечения, арена 192 м
покрыта с запасом).

**Сценарий свободного полёта:** пилот стартует лицом к арке `START`, далее по кольцу:
G0 → G1 (влево, square) → хардл → G2 (hex + split-S) → G3 (башня на контейнере) → G4 (hoop) →
G5 (square) → G0. Таймера/рекордов нет; маршрут — зрительный ориентир. Воду/огонь/динамические
препятствия не используем (ретро-бюджет, `research/05` §2.6).

### 4.5 Примеры из существующих FPV-симуляторов/лиг

| Источник | Что взято в дизайн | Дата обращения |
|---|---|---|
| MultiGP Universal Time Trial (`https://www.multigp.com/universal-time-trial-utt`) | компактная площадка (футбольное поле), 5 ворот + 5 флагов, стандартный проём 5'×5'=1,524 м; плоский рельеф и свободные развороты по периметру | 2026-12-16 |
| MultiGP Obstacles Guide (`https://www.multigp.com/multigp-drone-race-course-obstacles/`) | типы элементов: 5×5/7×6 gate, tower, double gate tower, ladder, dive/launch gate, split-S с флагами 1,5' позади/сбоку, offset 90, hurdle 5'×10', super hurdle, gate+flag | 2026-12-16 |
| FPV Drone Guide — Track Design & DIY Gate Setup (`https://fpvdroneguide.com/blog/fpv-racing-track-design-setup`) | стандарт 5'×5' для локальных трасс, 7'×6' для чемпионатов; практика расстановки | 2026-12-16 |
| VelociDrone Desktop Manual (`https://velocidrone.com/desktop_manual`) | редактор трасс с воротами/флагами/препятствиями, навигационные указатели следующего ворот, объект windsock для ветра | 2026-12-16 |

Ассеты/меши/текстуры из перечисленных продуктов не копируются; используются только идеи
компоновки и размеры как ориентир (собственная процедурная генерация).

### 4.6 Текстуры уровня (перечень и обоснование)

Полный перечень — в `texture_request.md` (16 PNG, 10–20 по постановке). **Примеры PNG
сгенерированы и приняты в T-043** (PR #43, `0770739`): 16 файлов лежат в
`docs/current_research/02_level_race_ring/textures/`, манифест размеров/SHA-256 —
[`textures/README.txt`](textures/README.txt). Генераторы — `tools/research_textures/`
(stdlib Python, собственная процедурная генерация, без внешних ассетов; seed `0x43A1`, PNG
8-bit non-interlaced, только IHDR/IDAT/IEND, детерминизм ×2, RGB565 PSNR 38–50 дБ по T-043;
лицензия генераторов MIT, уровни/ассеты — CC0-1.0 по ADR-029). Палитра «пыльный полигон
2000-х» (олива/охра, бетон, выцветшая краска, ржавчина, жёлто-чёрная разметка). Квантование
RGB565 с Bayer 4×4 для непрозрачных тайлящихся; RGBA8 для декалей/табличек (DXT1-энкодер v1
без альфы, `procedural_textures.md` §4.8); R8 для detail. `rr_ref` поддерживает форматы
RGBA8/RGB565/DXT1/R8 (`src/render/ref/rr_ref.c`), DXT5/ETC1/ASTC — нет, поэтому не используем.
HTML-превью (проверка вручную в ревью): PNG вставлены в таблицу как ссылки; для просмотра
открыть файл или `README.txt`.

| # | Файл PNG (ссылка) | Материал `mat://shared/…` + `diffuse` | W×H | PNG, Б | Назначение | Движковый формат | Байт с мипами |
|---:|---|---|---|---:|---|---|---:|
| 01 | [terrain_atlas_512.png](textures/terrain_atlas_512.png) | `terrain_ground` → `tex://shared/terrain_atlas.mttex` | 512² | 104 200 | земля 2×2 (трава/сухая/пыль/гравий) | DXT1 (+RGB565 web) | 174 776 |
| 02 | [asphalt_worn_512.png](textures/asphalt_worn_512.png) | `asphalt_worn` → `tex://shared/asphalt_worn.mttex` | 512² | 47 771 | стартовая плита, фон | DXT1 | 174 776 |
| 03 | [concrete_wall_512.png](textures/concrete_wall_512.png) | `concrete_wall` → `tex://shared/concrete_wall.mttex` | 512² | 78 269 | стены/цоколь ангара | DXT1 | 174 776 |
| 04 | [corrugated_metal_512.png](textures/corrugated_metal_512.png) | `corrugated_metal` → `tex://shared/corrugated_metal.mttex` | 512² | 35 272 | кровля ангара, контейнеры | DXT1 | 174 776 |
| 05 | [metal_painted_256.png](textures/metal_painted_256.png) | `metal_painted_rust` → `tex://shared/metal_painted.mttex` | 256² | 22 815 | контейнеры, опоры | DXT1 | 43 704 |
| 06 | [metal_galvanized_256.png](textures/metal_galvanized_256.png) | `metal_galvanized` → `tex://shared/metal_galvanized.mttex` | 256² | 20 298 | рамы/стойки ворот, мачты | DXT1 | 43 704 |
| 07 | [wood_planks_256.png](textures/wood_planks_256.png) | `wood_planks` → `tex://shared/wood_planks.mttex` | 256² | 17 984 | ящики/брусья/настил | DXT1 | 43 704 |
| 08 | [hazard_stripes_256.png](textures/hazard_stripes_256.png) | `hazard_stripes` → `tex://shared/hazard_stripes.mttex` | 256² | 12 983 | панели хардлов | DXT1 | 43 704 |
| 09 | [checker_start_512.png](textures/checker_start_512.png) | `checker_start` → `tex://shared/checker_start.mttex` | 512² | 49 325 | стартовая линия | DXT1 | 174 776 |
| 10 | [flag_cloth_red_256.png](textures/flag_cloth_red_256.png) | `flag_cloth_red` → `tex://shared/flag_cloth_red.mttex` | 256² | 17 770 | ткань флагов/баннеров | DXT1 | 43 704 |
| 11 | [banner_start_512x128.png](textures/banner_start_512x128.png) | `banner_start` → `tex://shared/banner_start.mttex` | 512×128 | 8 113 | баннер «START» | RGBA8 | 349 525 |
| 12 | [sign_ring_512x128.png](textures/sign_ring_512x128.png) | `sign_ring` → `tex://shared/sign_ring.mttex` | 512×128 | 3 845 | вывеска «RING» | RGBA8 | 349 525 |
| 13 | [gate_numbers_atlas_512x256.png](textures/gate_numbers_atlas_512x256.png) | `gate_numbers` → `tex://shared/gate_numbers.mttex` | 512×256 | 13 395 | номера 01–06 + стрелка (4×2) | RGBA8 | 699 050 |
| 14 | [chevron_arrow_256.png](textures/chevron_arrow_256.png) | `chevron_arrow` → `tex://shared/chevron_arrow.mttex` | 256² | 862 | стрелки/шевроны (альфа 0/255) | RGBA8 | 349 524 |
| 15 | [foliage_atlas_512.png](textures/foliage_atlas_512.png) | `foliage_atlas` → `tex://shared/foliage_atlas.mttex` | 512² | 15 399 | листва/кусты/трава 2×2 | DXT1 | 174 776 |
| 16 | [detail_noise_256.png](textures/detail_noise_256.png) | `detail_noise` → `tex://shared/detail_noise.mttex` | 256² | 47 138 | detail-шум (серый) | R8 | 87 381 |

Итого ≈ **3 102 181 Б ≈ 2,96 МиБ** (DXT1 1 267 176 + RGBA8 1 747 624 + R8 87 381). WebGL1
фолбэк RGB565 для 01–10,15: ≈ **6,9 МБ**. Лимит V-27 — 64 МБ — запас > 10×. Фактические
форматы/размеры/палитры PNG подтверждены манифестом `textures/README.txt` (T-043, независимая
проверка SHA-256/IHDR/чанков — PASS в L-060); PNG остаются только артефактами исследования,
в `levels/` идут `.mttex` из T-038/T-040. Пересборка/изменение PNG не выполнялись (T-043 не
менять).

### 4.7 Границы, предупреждение и резпавн

| Механизм | Где задаётся | Реализация в MVP |
|---|---|---|
| Физические границы | `colliders[]`: 4 box-стены с внутренней гранью ±80 м (y 0…50), потолок 45…46 м; бордюр 16 м до `world.bounds` — декор | коллайдеры компилируются в `COLL`/`CBVH`, физика `core_body` |
| Мягкая граница (предупреждение «вернуться в границы») | `world.out_of_bounds.warning_distance_m=8.0`, `warning_message_key="oob.return_to_bounds"` (схема 1.1, ADR-029 §5) | логика `mt_app` Stage 4: проверка позиции дрона, OSD/сообщение по ключу, детерминированный таймер от тика |
| Резпавн по таймеру | `world.out_of_bounds.respawn_after_s=8.0` (диапазон 5–10), `respawn_point="sp_respawn"`; `spawn_points[]` с `kind="respawn"` | `mt_app` Stage 4: по истечении таймера телепорт на `sp_respawn`, обнуление скоростей |
| Жёсткий сброс (страховка) | опционально `triggers[]` action `reset` (как `trg_reset_pit` в `example_level.json`) | можно добавить box-триггер ниже пола; не обязателен при стенах и не канон для таймера |

OQ-1 решён PO/ADR-029: параметры живут в `world.out_of_bounds` схемы 1.1, жёсткие границы —
невидимые стены/потолок в `colliders[]`, предупреждение и respawn по таймеру 5–10 с —
механика `mt_app` Stage 4 (детерминированно от тика). В `level.json` MVP задаются
`world.out_of_bounds` (см. §4.8), стены, потолок и `sp_respawn`.

### 4.8 Структура `level.json` (план для T-040)

```json
{
  "format_version": "1.1",
  "meta": {
    "id": "race_ring", "name": "Race Ring", "mode": "freestyle",
    "author": "mtool", "license": "CC0-1.0",
    "description": "Компактный полигон с визуальной гоночной петлёй из 6 ворот; свободный полёт, без таймера.",
    "created": "2026-12-16", "modified": "2026-12-16", "difficulty": 2,
    "tags": ["freeflight", "race_ring", "outdoor", "track_elements"],
    "class": "5inch_freestyle",
    "preview_camera": { "position": [28.0, 18.0, 72.0], "yaw_deg": 35.0, "pitch_deg": -20.0, "fov_h_deg": 100.0, "cam_tilt_deg": 0.0 },
    "build": { "lightmap_quality": "normal", "bake_bounce": 1, "detail_props": false, "merge_static_props": false }
  },
  "world": {
    "bounds": { "min": [-96.0, -4.0, -96.0], "max": [96.0, 50.0, 96.0] },
    "geometry_mode": "grid",
    "grid": { "cell_size_m": 32.0, "pvs_mode": "heightfield", "pvs_eye_height_m": 1.5 },
    "sky": { "kind": "gradient", "zenith_color": [0.12, 0.22, 0.42], "horizon_color": [0.68, 0.6, 0.5], "ground_color": [0.22, 0.19, 0.15],
             "sun": { "direction": [-0.42, 0.72, 0.55], "color": [1.0, 0.9, 0.75], "intensity": 2.0, "angular_radius_deg": 0.8, "disc": true },
             "clouds": { "coverage": 0.35, "scale": 1.2, "speed_m_s": 2.0, "height_m": 1000.0 }, "stars": false },
    "fog": { "mode": "linear", "color": [0.62, 0.57, 0.5], "start_m": 70.0, "end_m": 180.0, "density": 0.006, "height_falloff": 0.2, "ground_z": 0.0 },
    "ambient": { "color": [0.24, 0.26, 0.3], "intensity": 1.0 },
    "lightmap": { "page_size": 512, "format": "rgb565", "max_pages": 8, "default_luxels_per_meter": 6.0, "overbright_scale": 2.0, "bounce": 1 },
    "out_of_bounds": { "enabled": true, "hard_wall": true, "warning_distance_m": 8.0,
                       "warning_message_key": "oob.return_to_bounds", "respawn_after_s": 8.0, "respawn_point": "sp_respawn" }
  },
  "static_geometry": ["sg_terrain (lm 2.5 lpm, diffuse=tex://shared/terrain_atlas.mttex, detail=tex://shared/detail_noise.mttex)", "sg_start_pad (flat)", "sg_start_checker (flat)"],
  "props": ["6 ворот-пропов (prefab://…/gate_*)", "10 флагов (6 dynamic)", "2 хардла", "ангар, контейнеры, мачты, деревья/кусты, вывески"],
  "gates": [], "checkpoints": [],
  "spawn_points": ["sp_free_start", "sp_respawn"],
  "triggers": [],
  "colliders": ["col_ground", "col_wall_n/s/w/e", "col_ceiling", "col_warehouse", "col_container_tower", "col_hurdle_01/02",
                "коллайдеры ворот: 4 сегмента рамы + 2 стойки на ворота (≈34 box-сегмента, проём свободен)"],
  "race": {},
  "track": {
    "id": "race_ring_loop", "name": "Race Ring Loop", "kind": "loop", "track_version": "1.0", "closed": true,
    "route": { "nodes": [
      { "id": "wp_00", "kind": "gate", "position": [0.0, 1.4, 48.0], "pass_direction": [-0.8609, 0.0, -0.5087], "prop": "pr_gate_00_start", "radius_m": 1.4, "tags": ["start"] },
      { "id": "wp_01", "kind": "gate", "position": [-44.0, 2.2, 22.0], "pass_direction": [-0.0454, 0.0, -0.9990], "prop": "pr_gate_01", "radius_m": 1.0 },
      { "id": "wp_02", "kind": "gate", "position": [-46.0, 3.4, -22.0], "pass_direction": [0.8321, 0.0, -0.5547], "prop": "pr_gate_02", "radius_m": 1.1 },
      { "id": "wp_03", "kind": "gate", "position": [-10.0, 4.3, -46.0], "pass_direction": [0.9676, 0.0, 0.2524], "prop": "pr_gate_03_tower", "radius_m": 1.0 },
      { "id": "wp_04", "kind": "gate", "position": [36.0, 3.0, -34.0], "pass_direction": [0.1713, 0.0, 0.9852], "prop": "pr_gate_04", "radius_m": 1.2 },
      { "id": "wp_05", "kind": "gate", "position": [44.0, 2.2, 12.0], "pass_direction": [-0.7740, 0.0, 0.6332], "prop": "pr_gate_05", "radius_m": 1.0 }
    ] },
    "tags": ["loop", "visual_only", "mvp"]
  },
  "editor_hints": { "notes": "ворота — пропы, маршрут: G0→G1→G2→G3→G4→G5→G0; см. docs/current_research/02_level_race_ring/layout_plan.json" }
}
```

- **Схема 1.1** — канонический файл `tools/schemas/level_schema_1_1.json` (вне `research/`,
  вводит T-038); `format_version: "1.1"`, `race` можно опустить или `{}`; `track` — опциональный
  справочный слой без механики (таймера/очков/обязательного порядка нет), проверки `T-01…T-10`;
  `.mtlvl` остаётся **v1** и `track` в MVP не компилируется (ADR-029 §1).
- `track.route.nodes[]` ссылаются на `props[]` ворот (`prop`), позиции = центры проёмов,
  `pass_direction` = направление прохода, `radius_m` = половина минимального размера проёма;
  порядок G0→G1→…→G5→G0 замыкает `closed: true`. Визуальные элементы — по-прежнему `props[]`
  (двух источников истины нет; `track.elements` не используем).
- `world.out_of_bounds` — по ADR-029 §5: `enabled`, `hard_wall`, `warning_distance_m` (8 м),
  `warning_message_key`, `respawn_after_s` (8 с в 5…10), `respawn_point` (`sp_respawn`);
  механика — `mt_app` Stage 4.
- `material_ref.diffuse`/`detail` (`tex://…mttex`) — канон привязки материалов по ADR-029 §3;
  T-039 заполняет `MATL.diffuse_tex`/`detail_tex` индексом `TEXI` (не `0xFFFFFFFF`) и включает
  текстуры в `TEXD`; обязательные `materials/*.mat.json` для MVP не нужны.
- `grid.cell_size_m=32` даёт GRID 6×6 = 36 ячеек (≤512 → heightfield-PVS работает); на 192 м
  арене 24 м даёт 8×8=64 — тоже ок; 32 м проще/дешевле, `fog.end_m=180` жёстко отсекает даль.
- `meta.thumbnail` не задаём: компилятор грузит только `tex://…mttex`, PNG-превью в
  `resource_ref` не поддерживается пайплайном (см. §4.10).
- `detail_props.enabled=false`, `merge_static_props=false` — merge и detail в MVP не
  реализуются (ADR-029 §4); `audio_emitters`, `nav`, `wind_volumes` не задаются/пустые (PO).
- Коллайдеры ворот — полные, с проёмом (сегменты рамы/стоек в `colliders[]`, см. §4.3);
  `colliders[]` — единственное место, откуда компилятор строит `COLL` (R-5).

### 4.9 Совместимость с форматом и рантаймом

- `level_schema.json` 1.0 остаётся в `research/` (архив, read-only); аддитивная **схема 1.1** —
  `tools/schemas/level_schema_1_1.json` (вводит T-038, ADR-029 §1): `format_version: "1.0"|"1.1"`,
  `track`, `world.out_of_bounds`, `material_ref.diffuse/detail`, `props[].prefab` (и
  `static_geometry[]`/`track.elements[]`), в 1.1 `race` может отсутствовать/`{}`. Валидатор
  и компилятор принимают 1.0 и 1.1; файлы 1.0 компилируются байт-в-байт как раньше (фикстура
  15816 Б, `content_hash=0x7a2a3b5f73850db7`).
- `mode="freestyle"` допустим; `gates`/`checkpoints`/`triggers` пустые; `colliders` box;
  `props[].static/animation/shadow`; все ID уникальны; resource refs `mesh://…`, `mat://…`,
  `tex://…`, `prefab://…`; лицензия уровней/ассетов `CC0-1.0` (PO/ADR-029 §6).
- Компилятор `tools/mtlvl_build.py`: `geometry_mode="grid"` строит `GRID`/PVSD, `SURF`,
  `PROP`/`OCTR`, `COLL`/`CBVH`, `SPWN`; с `--asset-dir` читает `.mtmesh`/`.mttex` и пишет
  `MESD`/`TEXD`; без него — пустые меши (неприемлемо для визуала). `--synthetic-lightmaps`
  даёт только 256² синтетические страницы (не финальный визуал). T-039 добавляет
  `--lightmap-dir` и заполнение `MATL.diffuse_tex/detail_tex` из `material_ref.diffuse/detail`;
  `track` в `.mtlvl` v1 не компилируется (будущая секция `TRCK` — пост-MVP), новых секций нет.
- Рантайм Stage 3 рисует **только `SURF` и `PROP`** (каждый видимый элемент = 1 draw call);
  `GATE`/`CKPT`/`TRIG` геометрии не рисуют; merge статики и `detail_props` не реализованы
  (ADR-029 §4); `rr_level_load` валидирует секции/бюджеты; `rr_ref` поддерживает `SURF`/`PROP`,
  текстуры RGBA8/RGB565/DXT1/R8, лайтмапы RGB565/DXT1/RGBA4444; **не** рисует `GATE`/sky-меши/
  декали/частицы и не поддерживает DXT5/ETC1/ASTC.
- Схема 1.1 добавляет проверки `T-01…T-10` (track/prefab), `F-01…F-06` и ассетные бюджеты;
  `mtool validate` — официальная точка входа (обёртка в T-038/T-039), продуктовый лимит
  **≤150k tris на уровень** — error, цель 50–100k — warning; канонические V-23 400k/V-24 не
  отменяются. `registry`/`diff`/`--full`/V-32 — пост-MVP (ADR-029 §6).

### 4.10 Расхождения с `research/05` и `research/09` (список)

| # | Расхождение | Источник | Предлагаемое урезание/решение для MVP |
|---:|---|---|---|
| R-1 | `research/09/ai_agent_workflow.md` §7.1 шаблон `race_ring`: `mode="race"`, 6 ворот `gates[]`, 6 чекпоинтов, `race{}` с `laps`, `time_limit_s`, `penalties`, `leaderboard`, 353,4 м | `ai_agent_workflow.md` §7.1; `example_level.json` | **решено (PO/ADR-029)**: `mode="freestyle"`, ворота/элементы — пропы, `gates=[]`, `checkpoints=[]`, `race={}`/опущен (схема 1.1); 289,5 м петля; в `race_ring` добавлен справочный `track` без механики; гонка/таймер — после MVP |
| R-2 | `example_level.json` содержит `audio_emitters`, звуковые триггеры `snd://…ogg`, `nav` 12 узлов, `detail_props` 3500 инстансов, `wind_volumes` | `example_level.json` | **решено (PO/ADR-029 §6)**: звука/AI-гонщиков в MVP нет; `audio_emitters`, `nav`, `wind_volumes` пустые/не задаются; `detail_props.enabled=false`; `merge_static_props=false` |
| R-3 | `tool_specs.md`/`procedural_*` описывают `mtool gen-level/gen-mesh/gen-texture/bake-lightmaps/bake-level/registry/diff`, но `tools/mtool.py` реализует только `preview` | `tools/mtool.py`, `tool_specs.md` §3; отчёт 01 §4.2 | **закрыто ADR-029 §1**: T-038 — схема 1.1 в `tools/schemas/` + `mtool validate/compile/info/check-source` + `gen-mesh`/`gen-texture` + prefab-резолвер; T-039 — `.mtbs`/`bake-lightmaps`/`bake-level`/`--lightmap-dir`; `registry`/`diff`/`--full`/V-32 — пост-MVP |
| R-4 | В `level_schema.json` 1.0 у `material_ref` нет поля текстуры; `mtlvl_build.py` пишет `MATL.diffuse_tex=0xFFFFFFFF` | схема 1.0 `$defs/material_ref`; `mtlvl_build.py` | **решено (ADR-029 §3)**: канон схемы 1.1 — `material_ref.diffuse`/`detail` (`tex://…mttex`); T-039 заполняет `MATL.diffuse_tex`/`detail_tex` индексом `TEXI` и `TEXD`; `materials/*.mat.json` не обязательны для MVP; критерий T-039 — реальное отображение в `rr_ref`/GL |
| R-5 | `props[].collider` не попадает в `COLL`: компилятор строит `COLL` только из `colliders[]`, `PROP.collider_id=0xFFFFFFFF` | `mtlvl_build.py` 1584–1627, 1785–1844; `binary_format_mtlvl.md` §4.13 | сохраняется: все твёрдые объекты и **сегменты рам ворот с проёмом** — в `colliders[]`; `props[].collider` не использовать |
| R-6 | `mtlvl_build --lightmap-dir` из `tool_specs.md` §2 отсутствует; есть только `--synthetic-lightmaps` 256² | `mtlvl_build.py` 1483–1517, 2297; отчёт 01 §4.2 | **в объёме T-039** (ADR-029 §1/§3): `--lightmap-dir` (512² страницы из `lm_index.json`/`page_NNN.bin`), `SURF.lightmap_page/lightmap_rect`, реальный расчёт страниц ≤8×512²; до T-039 — synthetic |
| R-7 | `rr_ref` не рендерит `GATE`/декали/sky-меши; extras (DXT5/ETC1/ASTC, прозрачные проходы, частицы) не реализованы | `src/render/ref/rr_ref.c` шапка; отчёт 01 §2 | сохраняется: ворота — пропы; текстуры DXT1/RGB565/RGBA8/R8 (OQ-6 — подтверждение форматов в T-038/T-039/T-040); баннеры/таблички — квады/пропы |
| R-8 | В схеме 1.0 нет полей мягкой границы/таймера резпавна 5–10 с | схема 1.0; 01 отчёт §4.3 | **решено (ADR-029 §5)**: `world.out_of_bounds` в схеме 1.1 + невидимые стены/потолок в `colliders[]`; механика предупреждения/резпавна — `mt_app` Stage 4 |
| R-9 | В `procedural_meshes.md` нет генератора простой панели/коробки/мачты: есть `quad`, `banner`, `pole`, `container`, `ramp`, `gate`, `flag`, `tree`, `bush`, `building`, `terrain` | `procedural_meshes.md` §4–§8 | **открыто (OQ-4)**: композиция `quad` + `pole` + `container` покрывает хардлы/мачты/башню; вопрос новых генераторов/опций ворот решается в T-038 |
| R-10 | `example_level.json` использует `meta.thumbnail: "tex://levels/ridge_loop/thumb.png"` и `mesh://` пути с `.mtmesh`; компилятор читает только `.mttex`/`.mtmesh`, PNG не грузит | `example_level.json` строка 20; `mtlvl_build.py` 957–972 | `thumbnail` не задавать; PNG-превью хранить вне `level.json` (артефакт ревью) |
| R-11 | `research/09` шаблоны ссылаются на `assets/baked/...`, `gen/*.gen.json`, `materials/*.mat.json`, реестр — их нет в `tools/` | `tool_specs.md`, `report.md` §6; ADR-029 §2 | **решено (ADR-029 §2/§6)**: каталог `assets/props/<namespace>/<category>/<id>/` (`prop.json`, `.mtmesh`, `.mttex`, `gen/`), `catalog.json`, ссылки `prefab://`; коммит исходников + финального `.mtlvl` + golden (`.mtmesh/.mttex` пересобираются) |
| R-12 | Валидатор проверяет G1–G9 только для `gates[]`; при воротах-пропах эти проверки не выполняются; V-23/V-24/V-27/V-28/V-29/V-32 частично warning-пропуски без ассетов | `mtlvl_schema.py`; handoff T-036 | схема 1.1 добавляет `T-01…T-10`, `F-01…F-06`, ассетные бюджеты и `mtool validate` с лимитом 150k error (T-038/T-039); в T-040 — собственные проверки геометрии ворот-пропов с проёмом/коллайдеров (V-09/коридоры) |
| R-13 | `world.detail_props` в схеме есть, но компилятор не создаёт detail-инстансы | `mtlvl_build.py`; ADR-029 §4 | **решено (ADR-029 §4)**: detail и merge статики в MVP не реализуются, `detail_props.enabled=false`; визуальный фон — обычные пропы дерева/куста |

---

## 5. Математика и алгоритмы

### 5.1 Петля и повороты

Вершины кольца (XZ): G0 (0, 48), G1 (−44, 22), G2 (−46, −22), G3 (−10, −46),
G4 (36, −34), G5 (44, 12). Хорды: 51,11; 44,05; 43,27; 47,54; 46,69; 56,85 м; сумма **289,49 м**.
Угол поворота в вороте `i`: `acos(dot(d_in, d_out))`; расчёт по координатам даёт 48–70° (макс.
≈69,9° у G0), что ≤90° (канон G5) и комфортно для 5". Дистанции 44–57 м попадают в G4
(8…120 м). Кватернион yaw: `q=[0, sin(yaw/2), 0, cos(yaw/2)]`, `yaw = atan2(−d.x, −d.z)`, где
`d` — единичный вектор прохода; проверка `normalize(q·(0,0,−1)) = d`.

### 5.2 Проёмы, клиренс, читаемость

Конверт дрона `r=0.16 м` (`RR_DRONE_ENVELOPE_R`), клиренс `min(w,h)/2 − 0.16 ≥ 0.10 м`
(G1/G2 канона). Для наших ворот: square 2,0×2,0 → `1,0−0,16=0,84 м`; hoop Ø2,4 → `1,2−0,16=1,04`;
hex 2,2×2,2: расстояние до наклонной грани
`d_hex = (W·H/2)/sqrt(W² + H²/4) = 2,42/sqrt(4,84+1,21) = 0,984 м`, клиренс `0,824 м`;
арка 4,0×2,8 → `1,4−0,16=1,24 м`. Все с большим запасом. Видимость G8 при HFOV 120°, 1280 px:
`θ=2·atan(w/(2d))`, `px = θ·(W/2)/tan(HFOV/2)`; для `w=2,0`, `d=45 м`:
`θ=2·atan(0,0222)=0,0445 рад`, `px ≈ 0,0445·640/1,732 ≈ 16,4 px` — ниже порога 24 px
(он задан для 1,5 м с 23 м). Для ворот-пропов G8 не применяется, но для читаемости на
хордах 44–57 м стоит: либо увеличить square до 2,2×2,2 (≈18 px), либо использовать контрастные
цветные рамы/номера/флаги (в дизайне — цветные баннеры/таблички и мачты). Рекомендация: при
визуальной приёмке проверить читаемость на хорде 45 м; при необходимости поднять проём square
до 2,4 м (это не нарушает геометрию пропов). *Оценка читаемости — по формуле канона G8.*

### 5.3 Расстановка флагов и хардлов

- Старт: `right = (−d.z, 0, d.x)`; для G0 `d=(−0,8609,−0,5087)` → `right=(0,5087,−0,8609)`;
  флаги в `G0 ± 3,2·right`: (1,63; 45,25) и (−1,63; 50,76), древко 3,0 м, ткань 1,2×0,8.
- Split-S у G2: `d=(0,8321,−0,5547)`, `right=(0,5547,0,8321)`; позиция `G2 − 1,0·d` =
  (−46,83; −21,44), флаги `±2,0·right` → (−45,72; −19,78) и (−47,94; −23,11) — «позади и
  сбоку» по мотивам MultiGP (1,5' ≈ 0,46 м; у нас 1,0/2,0 м ради заметности 5").
- Хардлы: середина хорд G1→G2 (−45; 0) и G3→G4 (13; −40), панель 3,0×1,5 перпендикулярно
  маршруту, верх панели 1,5 м; облёт сверху (ворота G1/G2 на 1,2/2,3 м) или сбоку (ширина
  панели 3 м, запас до стен > 30 м) — безопасные варианты.

### 5.4 Лайтмапы и VRAM

Люксели: `W_l = ceil(extent_u·d) + 1 + 2·pad` (формула `research/05` §5.2). Террейн 192×192 м
при `d=3` люкселя/м → 576×576 + pad 4 = 580 > 512! **Ошибка первичной оценки**: считать надо по
видимой/игровой площади или уменьшить `d`. Для 192×192 при 3/м: 576×576, не влезает в 512².
Варианты: `d=2.5` → 480×480 + 4 = 484 ≤ 512 (1 страница) или разбить террейн на 2–4 плиты.
**Решение:** `d=2.5` люкселя/м для террейна (люксель 40 см) → 480×480 люкселей ≈ 230 400,
помещается в одну страницу 512² с pad; ангар 12×8×6: площадь стен+кровли ≈ 432 м² при `d=8` →
≈27 650 люкселей + pad, одна страница. Итого 2 страницы 512² (1 048 576 Б ≈ 1,0 МиБ), лимит
V-26 `max_pages=8`. Бейк: `(230 400 + 27 650) × (16 солнце + 32 небо/AO) ≈ 12,4 млн лучей`;
при 0,65 мкс/луч ≈ 8,0 с на 1 ядре + BVH/упаковка ≈ 8,5–10 с (оценка по `lightmap_baker.md`
§11; реальные `--jobs` в текущем `mtbake` однопоточные, D-28 — проверить в T-039/T-042).
VRAM текстур: см. §4.6 (≈2,96 МиБ DXT1/RGBA8/R8). Геометрия: ≈11k tris → вершины ≈16k×32 Б =
0,5 МБ, индексы ≈33k×2 Б = 0,07 МБ. V-41 (известная часть): 4 МиБ (объявленные 8 страниц) +
8 МиБ фиксированных буферов = 12 МиБ ≤ 96 МБ; фактическая оценка сценария: 3,0 + 1,0 + 0,6 +
10,9 (RT 720p из `docs/perf/render_retro.md` §15.3) ≈ 15,5 МиБ.

---

## 6. Данные и форматы

- **`level.json`** — `format_version "1.1"` по аддитивной схеме 1.1 `tools/schemas/level_schema_1_1.json`
  (вводит T-038; 1.0 в `research/` остаётся read-only; ADR-029 §1). Ключевые поля/отличия от
  `example_level.json` (1.0): `meta.mode="freestyle"`, `meta.class="5inch_freestyle"`,
  `meta.license="CC0-1.0"`, `gates=[]`, `checkpoints=[]`, `triggers=[]`, `race={}` (можно
  опустить в 1.1), `world.detail_props.enabled=false`, `meta.build.merge_static_props=false`,
  `world.out_of_bounds` (§4.8), `track` (справочный замкнутый маршрут, `T-01…T-10`),
  `material_ref.diffuse`/`detail` (`tex://…mttex`), `props[].prefab` (каталог
  `assets/props/<ns>/<cat>/<id>/` + `catalog.json`; ADR-029 §2), `world.grid.cell_size_m=32`
  (6×6 ячеек), `fog.end_m=180`, плоский террейн; `audio_emitters`, `nav`, `wind_volumes`
  пустые/не задаются.
- **`gen/*.mesh.gen.json` (`mt_meshgen-1.0`)** — описания мешей: `gate` (arch 4×2,8; square 2,0;
  hex 2,2; hoop 2,4), `flag` 1,2×0,8, `pole`, `quad` (24×24 плита, 4×0,8 шахматка, 3×1,5 хардл,
  4×1 вывеска, 1,2×0,6 лампа, стрелки), `container`, `building` 12×8×6, `tree`, `bush`,
  `terrain` 48×48 flat; каталог props — `prop.json` (`mt_prop-1.0`) + `.mtmesh`/`.mttex`/`gen/`.
  Детерминированный seed на каждый spec.
- **`gen/*.tex.gen.json` (`mt_texgen-1.0`)** — 16 текстур по `texture_request.md`/T-043 (seed,
  size, quantize rgb565+Bayer4 / off, tileable, formats `png,dxt1,rgb565,rgba8,r8` по типу).
- **`materials/*.mat.json`** — для MVP **не обязательны** (ADR-029 §3): привязка задаётся
  `material_ref.diffuse`/`detail` в `level.json` (канон); `mat://shared/<имя>` сохраняется как
  id материала (`variant` = `lightmap`/`vertexlit`/`masked`/`emissive`/`decal`).
- **`levels/race_ring/race_ring.mtlvl`** — компилируется `mtlvl_build.py compile --asset-dir
  --lightmap-dir` (секции `INFO/STRT/MATL/MESI/MESD/TEXI/TEXD/LMPI/LMPD/SURF/GRID/PVSD/PROP/OCTR/
  SPWN/COLL/CBVH`); `GATE/CKPT/TRIG/NAVG/AUDI/BSPL/LEAF` отсутствуют (или пустые); `track`
  в `.mtlvl` v1 **не компилируется** (будущая секция `TRCK` — пост-MVP, `.mtlvl` v1 не меняется).
  T-039 заполняет `MATL.diffuse_tex`/`detail_tex` индексом `TEXI` (не `0xFFFFFFFF`).
- **`layout_plan.json`** в этой папке — справочные координаты/кватернионы/коллайдеры/`track`
  для T-040 (не вход компилятора; после реализации `level.json` — источник для diff).
- **Что коммитить в T-040 (ADR-029 §6):** исходники (`levels/race_ring/level.json`,
  `gen/*.gen.json`, `assets/props/**` манифесты/спеки при использовании каталога), **финальный
  `.mtlvl`** и **golden-хеши** (`content_hash`/`source_hash`/`file_hash`/`pages_hash`); отчёты
  `validation_report.json`/`bake_report.json` (по политике репо); `.mtmesh`/`.mttex`/лайтмапы
  пересобираются и сверяются побайтово; PNG из `docs/current_research/02_level_race_ring/textures/`
  — только артефакт исследования, не в `levels/`; `registry`/`diff`/`--full`/V-32 — пост-MVP.

---

## 7. Производительность (оценки без допущения merge)

По ADR-029 §4 в рантайме Stage 3 **каждый видимый `SURF` и каждый `PROP` = 1 draw call**;
merge статических пропов и `detail_props` в MVP **не реализуются** (`detail_props.enabled=false`,
`merge_static_props=false`). Оценка DC ниже дана консервативно — по фактическому числу объектов,
без слияния.

| Статья | Оценка | Лимит/цель | Метод проверки |
|---|---:|---|---|
| Треугольники L0 | ≈10–12 тыс. (принято PO, не добивать) | **≤150k tris на уровень — error** (цель 50–100k — warning); V-23 400k/V-24 150k в кадре сохраняются | `mtool validate` (T-038/T-039) с ассетами (`tri_count`), `compile --asset-dir`, отчёт `info` |
| Видимые `SURF` | 3 (`sg_terrain`, `sg_start_pad`, `sg_start_checker`) | — | подсчёт JSON/`.mtlvl` |
| Видимые `PROP` | ≈73: 6 ворот, 20 (10 флагов + 10 древков), 6 (2 хардла + 4 стойки), 1 ангар, 3 контейнера, 8 (4 мачты + 4 лампы), 20 деревьев/кустов, 1 вывеска, ≈8 табличек/стрелок | конвенция **≤150–200 видимых `SURF`+`PROP`** на уровень/кадр | подсчёт объектов; `SURF.count`+`PROP.count` в `.mtlvl` (`mtlvl_build info`) |
| Draw calls в кадре (оценка) | **≈70–90 в худшем кадре** (все ~76 видимых + sky 1 + post 2 + OSD 1 + UI 2; без пост/OSD/UI в T-042 `NO_POST` — ≈78), типично 40–60 (frustum/distance cull) | ≤250 (жёсткий предел); конвенция ≤150–200 объектов; V-25 — вспомогательная оценка | фактические `draw_calls`/`triangles` из `rr_stats` в T-042 (`mt_gl_smoke --bench`, `NO_POST`) |
| Текстуры (VRAM) | ≈3,0 МиБ (RGB565-фолбэк ≈6,6 МиБ) | ≤64 МБ (V-27) | `mtool validate --asset-dir` суммирует `data_size`; отчёт `info` |
| Геометрия (VRAM) | ≈0,6 МБ | ≤24 МБ (V-28) | `--asset-dir`; `rr_stats.buffer_bytes` |
| Вершины в меше | макс. террейн 49×49=2 401 | ≤60 000 (V-29) | `--asset-dir`/манифест |
| Страницы лайтмапов | 2 × 512² RGB565 ≈1,0 МиБ (уточняется в T-039/T-040, OQ-5) | ≤8 страниц (V-26) | `bake_report.pages_used`, `LMPI.count` |
| Динамические пропы | 6 (флаги; подтверждено PO) | ≤24 (V-30) | V-30 |
| VRAM суммарно (оценка) | ≈15,5 МиБ | ≤96 МБ (V-41) | V-41 known + `rr_stats.vram_estimate_kb` |
| `.mtlvl` размер | ≈4,5–5,0 МБ | пакет <100 МБ (C6) | `stat` файла; `check_size` |
| GPU-кадр 720p, `NO_POST` | оценка ниже бюджета 11 мс (мало tris, ≈78 DC, без пост-проходов) | ≤16,67 мс (60 FPS) | `mt_gl_smoke --bench` на RX 550 (T-042, `RR_FLAG_NO_POST`); 8600 GT — ручной замер позже |
| CPU рендера | оценка: ~78 DC × 2,5–11 мкс + cull/sort ≈ 0,5–1,3 мс (без VAO — до ~1,5 мс) | ≤3,0 мс | `rr_stats` с T-042 |

Оговорка: числа выше — оценки по фактическому числу объектов и модели `perf_budget.md`;
фактические `draw_calls/triangles/VRAM` появятся в T-042 (замеры/SSIM — сцена с `RR_FLAG_NO_POST`,
пост/OSD/UI — Stage 4, ADR-029 §6). Если реальные сцены A/B/C превысят 250 DC — отдельная
задача на merge/инстансинг, а не тихая деградация бюджета. Лимит ≤150k tris на уровень —
error валидатора (цель 50–100k — warning); оценка 10–12k tris принята PO, искусственно не
добиваем (OQ-7 закрыт).

---

## 8. Детерминизм и надёжность

- **Генерация контента:** все меши/текстуры — `mtool gen-*` с явными seed, без `time/random/
  os.urandom/getenv`, своя детерминированная математика/шум (`research/09` §8); два прогона →
  `cmp` = 0; PNG без `tIME/tEXt`.
- **Сборка:** `mtlvl_build` детерминирован (сортировка секций/id, нулевой паддинг, canonical
  JSON `source_hash`, `uuid` из хеша); `content_hash`/`file_hash` стабильны; `--check-determinism`
  — в T-040 прогнать дважды.
- **Лайтмапы:** `mtbake` детерминирован (Hammersley, фиксированный порядок патчей/тайлов,
  `jobs` не влияет на байты — проверить в T-039/042); кэш по `lightmap_key`.
- **Рантайм:** рендер не влияет на хеш симуляции (R9); статическая геометрия/лайтмапы/текстуры
  — read-only; позиции коллайдеров стабильны; `sp_respawn` детерминирован.
- **Резпавн/границы:** `world.out_of_bounds.respawn_after_s=8` и предупреждение считаются по
  тикам симуляции (`uint64_t tick`), а не по wall-clock (R11) — требование к Stage 4 `mt_app`
  (ADR-029 §5; OQ-1 решён).
- **Проверки T-040:** детерминизм сборки 2×, `check-source`, `T-01…T-10` для `track`, отсутствие
  расхождений `layout_plan.json` ↔ `level.json` (координаты ворот/коллайдеров/узлов `track`),
  юнит-проверка геометрии ворот-пропов (проёмы, коридор, полный коллайдер с проёмом, коллизии
  коллайдеров V-09).

---

## 9. Риски

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| `MATL.diffuse_tex`/`detail_tex` не заполняются до T-039 (текущий код пишет `0xFFFFFFFF`) | высокая (факт в main до T-039) | «полный визуал» T-040 невозможен, `rr_ref`/GL рисуют без diffuse-текстур | **решено ADR-029 §3**: схема 1.1 `material_ref.diffuse/detail`, T-039 заполняет `MATL` из `TEXI/TEXD`; приёмка T-039 — реальное отображение в `rr_ref`/GL |
| Нет `mtool gen-*`/`bake-level`/`--lightmap-dir` | высокая (факт, объём T-038/T-039) | T-040 зависит от T-038/T-039; сроки | явный объём T-038/T-039 по §10.2; минимальный набор (gate/flag/quad/pole/terrain/building/container/tree/bush + 16 текстур); `registry`/`diff`/`--full`/V-32 отложены |
| Коллайдеры пропов не компилируются | средняя (факт) | твёрдые пропы без физики | все твёрдые объекты и **сегменты рам ворот с проёмом** — в `colliders[]`; `props[].collider` не использовать |
| `rr_ref` не рисует `GATE` | средняя (факт) | пропавшие ворота на golden-кадрах, если использовать `gates[]` | ворота — пропы `PROP`/`SURF`; `gates=[]` |
| Лайтмап-страница 512² не вмещает террейн при 3 люкселя/м (576×576) | средняя (расчёт) | `bake_report.status=budget_exceeded` / понижение density | `luxels_per_meter=2.5` для террейна (480×480+pad ≤512) или 2–4 плиты; проверить в T-039 (OQ-5) |
| Пересечение коллайдеров V-09 (стены/пол/потолок/контейнер/рамы ворот) | средняя | validate exit 1/2 | стыковка гранями без объёма (схема §4.2/`layout_plan.json`); сегменты рамы ворот стыкуются вокруг проёма; проверка `mtool validate`/V-09 в T-040 |
| Ворота-пропы не проверяются G1–G9 | средняя | ошибки геометрии/читаемости не ловятся каноническими G-проверками | `T-01…T-10` (track) + собственный тест T-040 (проёмы ≥2,0/clearance, хорды 43–57 м, повороты ≤90°, коридоры свободны, коллайдеры с проёмом); ручное превью |
| `mesh://` ворота строятся с origin в центре проёма, а не в основании — ошибка расстановки | средняя | ворота «в земле»/висят | фиксировать контракт origin в спеке `gen` и проверить референс-рендером; в `layout_plan.json` указаны центры проёмов |
| Текстуры-декали (RGBA8) с альфой: `rr_ref` без DXT5; альфа-границы могут «плыть» | низкая | артефакты на баннерах | alpha 0/255 в PNG (T-043: chevron binary alpha); `RR_TEX_FILTER_NEAREST` для декалей/табличек; проверка `rr_ref` |
| Draw calls без merge: ~76 видимых `SURF`/`PROP` + post/UI | средняя (факт ADR-029 §4) | рост DC/CPU при реальном рендере; при >250 нужен merge | конвенция ≤150–200 объектов соблюдена (~76), оценка худшего кадра ≈70–90 DC; фактические `rr_stats` — T-042; при превышении — отдельная задача на merge/инстансинг |
| WebGL1: нет S3TC → RGB565-фолбэк 6,9 МБ | низкая | превышение бюджета памяти на web | запас до 64 МБ огромен; формат WebGL1 (OQ-6) — T-038/T-039/T-040, проверка `TEXD` в Stage 5 |
| Петля не «гонка», пилот может не понять маршрут без таймера | средняя | сценарий «имитация петли» не читается | стрелки/шевроны, номера, флаги, ангар-ориентир, справочный `track`; превью-карта и рендер-кадры для ревью |
| `label`/5×7 шрифт только ASCII в PNG T-043 | низкая | нельзя кириллицу на вывесках T-043 | T-043 PNG остаются ASCII-артефактами (PO); T-038 добавляет кириллицу в шрифт для RU-надписей уровней; вывески `START`, `RING` |
| Расхождение с `research/09` шаблоном `race_ring` (`mode=race`) | низкая (после ADR-029 §1 и §4.10) | агент T-040 может скопировать шаблон с гонкой | явный список расхождений §4.10; схема 1.1 и 01 — источник истины; `race_ring` без `gates[]`/механики |

---

## 10. Рекомендации и план проверки/внедрения

### 10.1 Рекомендации (с учётом ADR-029 и решений PO 2026-12-16)

1. Утвердить компоновку §4.1–4.2: арена 160×160 м игровая / 192×192 bounds, петля 289,5 м из
   6 ворот-пропов, плоский террейн, 10 базовых коллайдеров + сегменты рам ворот с проёмом,
   `mode="freestyle"`, `gates=[]`, `checkpoints=[]`, `race={}`/опущен, справочный `track`.
2. Реализовать принятые ADR-029 решения в T-038/T-039: схема 1.1 в `tools/schemas/` (включая
   `track`, `world.out_of_bounds`, `material_ref.diffuse/detail`, `prefab`), `mtool validate`
   + лимит ≤150k tris на уровень (error; цель 50–100k — warning), генераторы `gen-mesh`/
   `gen-texture`, `.mtbs`/`bake-lightmaps`/`bake-level`, `--lightmap-dir`, заполнение
   `MATL.diffuse_tex`/`detail_tex`.
3. Зафиксировать контракт `gen-mesh` для ворот (origin = центр проёма, −Z = проход) и для
   квадов/панелей; открытый вопрос OQ-4 (новые генераторы `box`/мачта или опции ворот) решить
   в T-038; до решения использовать композицию `quad` + `pole` + `container`.
4. Твёрдые объекты и **полный коллайдер ворот с проёмом** — только через `colliders[]`
   (4 сегмента рамы + 2 стойки на ворота, без перекрытия прохода; V-09/коридоры проверить в
   T-040); `props[].collider` не использовать.
5. Границы: стены ±80 м + потолок 45–46 м в `colliders[]`; `world.out_of_bounds`
   (`warning_distance_m=8`, `respawn_after_s=8`, `respawn_point="sp_respawn"`); предупреждение
   и таймер-respawn 5–10 с — Stage 4 `mt_app` детерминированно от тика.
6. Текстуры: 16 PNG T-043 приняты и вставлены (§4.6); в T-038/T-040 сгенерировать `.mttex`
   по тем же описаниям (DXT1 для непрозрачных, RGBA8 для декалей, R8 для detail; формат
   WebGL1 — OQ-6 в T-038/T-039/T-040); бюджет VRAM ≈3,0 МиБ — запас >10× до 64 МБ.
7. Треугольники: ≈10–12k tris принято PO (лимит ≤150k на уровень — error, цель 50–100k —
   warning), искусственно не добивать; `detail_props` и merge статики в MVP не реализуются;
   DC считать по фактическим `SURF`+`PROP` (≈76 видимых, худший кадр ≈70–90 DC) и мерить в T-042.

### 10.2 План внедрения (вход для T-038…T-042)

| Задача | Что сделать для `race_ring` | Готово, когда |
|---|---|---|
| **T-038** (схема 1.1, генераторы, каталог props) | схема 1.1 в `tools/schemas/level_schema_1_1.json` (1.0 байт-в-байт); `mtool validate/compile/info/check-source` (обёртка `mtlvl_build.py`); `gen-mesh`/`gen-texture` stdlib; генераторы: `gate` (arch/square/hex/hoop + опции banner/lights/arrow/number по OQ-4), `flag`+`pole`, `quad`, `container`, `building`, `tree`, `bush`, `terrain`; каталог `assets/props/...` + `catalog.json` + резолвер `prefab://`; кириллица в шрифт; лимит ≤150k tris на уровень — error, 50–100k — warning | `mtool validate` 0 ошибок на 1.0-фикстуре (регрессия) и на тесте 1.1 с `track`/`out_of_bounds`/`prefab`; `gen-mesh`/`gen-texture` exit 0, 2 прогона байт-в-байт; манифесты с LOD/PSNR/seam; T-01…T-10/F-01…F-06 |
| **T-039** (лайтмапы, материалы, ассетные проверки) | сборщик `.mtbs`, `mtool bake-lightmaps`/`bake-level`, `mtlvl_build --lightmap-dir` (512² RGB565 страницы из `lm_index.json`/`page_NNN.bin`, `SURF.lightmap_page/lightmap_rect`, `LMPI/LMPD`); заполнение `MATL.diffuse_tex`/`detail_tex` из `material_ref.diffuse/detail` индексом `TEXI` (не `0xFFFFFFFF`); валидатор `--asset-dir`/`--props-dir` (V-23/24/27/28/29/41, T-*, F-*, 150k error); проверить 2 страницы (террейн 2,5 lpm, ангар 8 lpm), детерминизм `pages_hash`, `LIGHTMAP_PAGE_SIZE=512` | `.mtlvl` с ненулевыми `MATL.diffuse_tex`/`detail_tex` реально отображается в `rr_ref`/GL (без ручного патча байтов); `bake-lightmaps` даёт `lm_index.json`+`page_*.bin`, `--lightmap-dir` встраивает страницы; `SURF.lightmap_page≠0xFFFF` |
| **T-040** (`race_ring`) | `levels/race_ring/level.json` **1.1** по §4.8/`layout_plan.json` (track, `world.out_of_bounds`, `material_ref.diffuse`/`detail`, `prefab://` по каталогу, без `detail_props`/merge); `gen/*.mesh.gen.json`, `gen/*.tex.gen.json`; сгенерировать `.mtmesh/.mttex`, собрать `race_ring.mtlvl` с `--asset-dir`/`--lightmap-dir`; **коммит: исходники + финальный `.mtlvl` + golden-хеши** (`.mtmesh/.mttex`/лайтмапы пересобираются и сверяются побайтово); тесты геометрии ворот-пропов (проёмы/полный коллайдер с проёмом), коридоров, V-09, `T-01…T-10`, бюджетов; `mtool validate` — официальная точка входа | `mtool validate` 0 errors/0 budget errors (≤150k error, warning цели учтён); `compile --asset-dir --lightmap-dir` exit 0; два прогона `cmp`; `check-source` OK; `preview --renderer map` приемлем; budgets PASS; `rr_ref` показывает текстуры/лайтмапы |
| **T-042** (приёмка рендера) | Golden-кадры `rr_ref`/GL (старт, середина петли, вид сверху) + SSIM **с `RR_FLAG_NO_POST`** (пост/OSD/UI — Stage 4; ограничение указать в отчёте); `mt_gl_smoke --bench` (`NO_POST`) на `race_ring` 640×360 и 1280×720; фактические `draw_calls/triangles` из `rr_stats`, VRAM ≤64 МБ, 60 FPS (RX 550 и, при наличии, класс 8600 GT); GL-паритет R-04 (`tint/uv/scale/emissive/lightmap_rect/mip`) при необходимости | кадры не чёрные, SSIM ≥0.98, `rr_stats` в бюджете (≤250 DC; число видимых `SURF`+`PROP` ≤150–200); отчёт в `docs/perf`/handoff (Dev-D/Dev-G) |

**Команды проверки (после T-038/T-039; сейчас не выполнялись — инструментов нет):**
```bash
python tools/mtool.py validate levels/race_ring/level.json --json
python tools/mtlvl_build.py compile levels/race_ring/level.json \
    -o build/race_ring_a.mtlvl --asset-dir build/assets --lightmap-dir build/lightmaps
python tools/mtlvl_build.py compile levels/race_ring/level.json \
    -o build/race_ring_b.mtlvl --asset-dir build/assets --lightmap-dir build/lightmaps
cmp build/race_ring_a.mtlvl build/race_ring_b.mtlvl
python tools/mtlvl_build.py check-source levels/race_ring/level.json build/race_ring_a.mtlvl
python tools/mtlvl_build.py info build/race_ring_a.mtlvl --json
python tools/mtool.py preview levels/race_ring/level.json --out build/race_ring_map.png --renderer map
```
(`mtool compile/info/check-source` — обёртки T-038; до их появления использовать
`mtlvl_build.py`.) Сейчас выполнены только read-only проверки репозитория и сверка PNG T-043
с манифестом; код/PNG не менялись, сборки/тесты не запускались (исследование docs-only).
Для `tests/` T-040 предлагается: `tests/tooling/test_level_race_ring.py` — валидация JSON 1.1,
отсутствие `gates/checkpoints`, `track` (`T-01…T-10`), `world.out_of_bounds`, привязка
`material_ref.diffuse/detail`, бюджет ≤150k/детерминизм, геометрия ворот-пропов (проёмы, хорды,
повороты, коридоры, полный коллайдер с проёмом без перекрытия прохода), коллайдеры без
пересечений (V-09), `layout_plan` ↔ `level.json` для координат ворот/узлов `track`.

### 10.3 Открытые вопросы (статус после ADR-029 и решений PO)

**Решённые (PO 2026-12-16 / ADR-029):**
- **OQ-1 (границы/respawn) — решён:** `world.out_of_bounds` (`enabled`, `hard_wall`,
  `warning_distance_m=8`, `warning_message_key`, `respawn_after_s=8` в 5…10,
  `respawn_point="sp_respawn"`); стены/потолок — в `colliders[]`; предупреждение и respawn —
  механика `mt_app` Stage 4. Примечание: стены стоят на ±80 м внутри `world.bounds` ±96 м
  (бордюр 16 м под декор); Stage 4 считает warning от игровых стен/коллайдеров.
- **OQ-2 (режим и слой трассы) — решён:** `mode="freestyle"`, без `gates/checkpoints/race`;
  слой `track` добавлен в `race_ring` как справочный маршрут (`route.nodes[]` →
  `pr_gate_00_start…pr_gate_05`, G0→…→G5→G0), без механики/таймера, в `.mtlvl` v1 не
  компилируется; проверки `T-01…T-10`.
- **OQ-3 (материалы) — решён:** канон `material_ref.diffuse`/`detail` (`tex://…mttex`);
  T-039 заполняет `MATL.diffuse_tex/detail_tex` индексом `TEXI`; `materials/*.mat.json` не
  обязательны для MVP.
- **OQ-7 (треугольники) — решён:** ≤150k tris **на уровень** — error валидатора, цель 50–100k —
  warning; оценка `race_ring` ≈10–12k принята, искусственно не добивать.
- **OQ-8 (коллайдеры ворот) — решён:** полный коллайдер с проёмом (сегменты рамы/стоек в
  `colliders[]` вокруг проёма, без перекрытия прохода; проверить V-09/коридоры в T-040).
- **OQ-9 (аудио/nav/wind) — решён:** `audio_emitters`, `nav`, `wind_volumes` пустые.
- **OQ-10 (динамические флаги) — решён:** 6 динамических флагов (`static=false`) допустимо;
  лицензия `CC0-1.0`; коммит исходники + `.mtlvl` + golden; `registry`/`diff`/`--full`/V-32 —
  пост-MVP; T-042 — замеры с `NO_POST`.

**Оставшиеся открытые (технические, решаются в T-038/T-039/T-040):**
- **OQ-4 (генераторы мешей, T-038):** достаточно ли композиции существующих генераторов
  (`quad`/`pole`/`container`/`building`/`tree`/`bush`/`gate`/`flag`/`banner`) без нового
  `box`/`light_tower`? Нужны ли опции `gate`: `number`, `arrow`, `banner` с `banner_texture`
  для ворот-пропов (у пропа — материал/деквад)?
- **OQ-5 (лайтмапы, T-039/T-040):** подтвердить 512² страницы, террейн `luxels_per_meter=2.5`
  (1 страница), ангар 8 lpm (1 страница), итого 2 страницы; или требовать 4–6 lpm (разбить
  террейн на плиты/увеличить `max_pages`/время бейка)?
- **OQ-6 (форматы текстур, T-038/T-039/T-040):** подтвердить движковые форматы DXT1/RGB565/
  RGBA8/R8 для 16 текстур (`rr_ref` не поддерживает DXT5/ETC1/ASTC; WebGL1-фолбэк — Stage 5);
  16 PNG T-043 приняты как артефакты исследования, в `levels/` идут `.mttex`.

### 10.4 Статус текстов по протоколу

Этап 1 (запрос) и этап 2 (вставка PNG) завершены: T-043 принята (PR #43, `0770739`), 16 PNG и
`textures/README.txt` лежат в `docs/current_research/02_level_race_ring/textures/`, вставлены
ссылками в §4.6; генераторы `tools/research_textures/` и PNG не изменялись (AST-скан,
детерминизм ×2, IHDR/чанки и SHA-256 — PASS по L-060). Отчёт переведён в статус `review`.
Раздел 11 дополнен источниками ADR-029/01/T-043; внешние источники — без изменений (дата
обращения 2026-12-16).

---

## 11. Источники

**Проверенное:**
- `docs/PRODUCT_DECISIONS.md` (B8, B9, «Уровни в MVP», «Визуальный стиль» — свободный полёт,
  два уровня, ретро 2000–2005, без гонки/таймера/рекордов).
- `docs/ADR`/`ADR-029` (`docs/adr/ADR-029-stage3-levels-schema-props-materials-bounds.md`, 2026-12-16):
  схема 1.1 вне `research/` (`tools/schemas/`), `track`, `world.out_of_bounds`,
  `material_ref.diffuse/detail`, каталог props/`prefab://`, `.mtlvl` v1 без изменений, draw calls
  без merge/`detail_props`, полный коллайдер ворот с проёмом, 14 ответов PO 2026-12-16
  (≤150k tris на уровень error / 50–100k warning, `race_ring` ≈10–12k принят, CC0-1.0,
  `7inch_longrange` в enum, кириллица в шрифт T-038, коммит исходники+`.mtlvl`+golden,
  T-042 с `NO_POST`, `audio_emitters`/`nav`/`wind_volumes` пустые, `track` в `race_ring`).
- `docs/current_research/01_levels_common/report.md` (принят, PR #42, `ead0304`): инвентаризация
  `mtool`/`mtlvl_build`, проекты схемы 1.1 (`level_schema_1_1.delta.proposed.json`,
  `level_with_track.example.json`), каталог props, T-01…T-10/F-01…F-06, draw calls = число
  видимых `SURF`+`PROP`.
- `docs/STATUS.md` «Уровни Stage 3 — план ресерча и реализации»; `docs/ORCHESTRATOR_LOG.md`
  L-056…L-060 (L-059 — ADR-029/PO; L-060 — приёмка T-043 и проверка PNG: DETERMINISM ×2,
  IHDR/чанки, SHA-256 PASS).
- `docs/current_research/02_level_race_ring/textures/README.txt` (манифест T-043: 16 PNG,
  `512×512`/`512×128`/`512×256`/`256×256`, RGB8/RGBA8/Gray8, байты, SHA-256, seed `0x43A1`,
  генераторы `tools/research_textures/`, только IHDR/IDAT/IEND, собственное stdlib-генерирование);
  T-043 принят: PR #43, `0770739`; PNG и генераторы не изменялись при обновлении отчёта.
- `research/CONSTRAINTS.md` §2 (бюджеты кадра/памяти), §3 (метры/Y-up/−Z), §4 (R1–R15).
- `research/05_graphics_levels/report.md` §2.5–2.6, §5.1–5.3, §6.4–6.6, §7–8;
  `level_schema.json` (Draft 2020-12, `format_version 1.0`, `$defs/material_ref`, `$defs/trigger`,
  `$defs/world`, `$defs/prop`, `allOf` для `mode=race`/`geometry_mode=bsp`);
  `binary_format_mtlvl.md` (секции 4.1–4.22, §5, §7); `perf_budget.md` §2–§3, §8;
  `example_level.json` (структура, значения, отсутствие привязки текстур к материалам).
- `research/09_ai_tooling/report.md` §1–§8; `tool_specs.md` §1–§3, §5; `procedural_meshes.md`
  §1–§13 (генераторы `gate`/`flag`/`banner`/`quad`/`pole`/`container`/`tree`/`bush`/`terrain`/
  `building`, LOD, форматы `.mtmesh`); `procedural_textures.md` §1–§12 (форматы, atlas, RGB565,
  DXT1 без альфы, лимиты, бюджет 64 МБ); `lightmap_baker.md` §1–§13 (512² RGB565, 8 lpm,
  ≈12,4 с/1 ядро, бюджеты страниц); `ai_agent_workflow.md` §4, §7.1–7.3 (шаблон `race_ring`,
  чек-лист).
- `docs/handoff/render_retro.md` (T-022/T-036 — статусы V-23…V-41/G1–G9, частичные проверки;
  T-009/T-027/T-030/T-031/T-032 — что реализовано в `.mtlvl`/загрузчике); `docs/perf/render_retro.md`
  §15–§16 (факт: synthetic-сцена 3 DC/26 tris, RR 550, лимиты ≤250 DC/≤150k/≤64 МБ; реальные
  уровни PENDING).
- `tools/mtlvl_build.py` (1708–1866 — только `preview` в `mtool.py`; 1177–1201, 1367–1391 —
  `MATL.diffuse_tex=0xFFFFFFFF`; 957–972 — `_collect_tex_refs`; 1483–1517 — только synthetic
  lightmaps 256²; 1584–1627, 1785–1844 — `COLL` только из `colliders[]`; 1743–1783 — `TRIG`);
  `tools/mtlvl_schema.py` (V-01…V-41/G1–G9, условия `mode=race` для V-22/V-10);
  `src/render/ref/rr_ref.c` (шапка: поддержка SURF/PROP/текстур RGBA8/RGB565/DXT1/R8, лайтмапов;
  отсутствие GATE/декалей/DXT5/ETC1/ASTC); `src/render/rr_level_sections.c` (валидация секций,
  `MATL` → `TEXI` индексы).
- Внешние (дата обращения 2026-12-16):
  - MultiGP — Universal Time Trial: `https://www.multigp.com/universal-time-trial-utt`
    (5 ворот + 5 флагов, футбольное поле, проём 5'×5', tiny whoop 19"×19", плоский рельеф и
    свободные развороты по периметру);
  - MultiGP — Obstacles Guide: `https://www.multigp.com/multigp-drone-race-course-obstacles/`
    (5×5/7×6 gate, tower, double tower, ladder, dive/launch, split-S с флагами 1,5' за/сбоку,
    offset 90, hurdle 5'×10', super hurdle, gate+flag, h-hurdle);
  - FPV Drone Guide — Track Design & Setup: `https://fpvdroneguide.com/blog/fpv-racing-track-design-setup`
    (MultiGP 5'×5' стандарт, 7'×6' чемпионаты);
  - VelociDrone User Manual: `https://velocidrone.com/desktop_manual` (редактор трасс,
    Gate Navigation, объект windsock).

**Не проверено (оценка/предположение):**
- Количество треугольников (≈10–12k L0), draw calls (≈70–90 в худшем кадре, ≈76 видимых
  `SURF`+`PROP` без merge), `.mtlvl` ≈4,5–5,0 МБ и VRAM ≈15,5 МиБ — расчёт по фактическому
  числу объектов и таблицам `perf_budget.md`; проверить в T-040/T-042 (`mtool info`,
  `rr_stats`, `mt_gl_smoke --bench`, `NO_POST`).
- Время бейка лайтмапов ≈8,5–10 с на 1 ядре — оценка из `lightmap_baker.md` §11 (0,65 мкс/луч,
  реальная `--jobs`-многопоточность в текущем `mtbake` не подтверждена, D-28); проверить в T-039/T-042.
- Число страниц лайтмапов 512² (2 страницы: террейн 2,5 lpm + ангар 8 lpm) — оценка; проверить
  в T-039/T-040 (OQ-5).
- Читаемость ворот 2,0 м на хорде 45 м (≈16 px по формуле G8) — оценка; проверить на
  реальном рендере/скриншотах, при необходимости увеличить проём до 2,4 м.
- Реальная совместимость будущих `gen-*` (T-038) с форматами `.mtmesh`/`.mttex` и
  верификация `mtool validate/compile --asset-dir --lightmap-dir` на наших именах ресурсов —
  проверить в T-040; форматы `.mttex` для 16 текстур — OQ-6 (T-038/T-039/T-040).
- Визуальное качество/палитра 16 PNG оценены по манифесту T-043 (размеры/каналы/PSNR
  38–50 дБ в L-060), но не по рендеру в `rr_ref`/GL; проверить в T-040/T-042.
- Производительность на GeForce 8600 GT/60 FPS — не проверялась (в среде нет карты, реальные
  уровни не созданы; `docs/perf/render_retro.md` §15.4); проверить в T-042/позже.

---

## Приложения

- **`layout_plan.json`** — справочная раскладка: ворота-пропы, флаги, хардлы, декорации,
  коллайдеры (включая полный набор сегментов рам ворот с проёмом по ADR-029), спавны,
  `world.out_of_bounds` и `track`-маршрут. Не является входом компилятора и не валидировался
  `mtlvl_build`/схемой 1.1.
- **`texture_request.md`** — исходный ЗАПРОС НА ГЕНЕРАЦИЮ ТЕКСТУР (16 PNG, требования,
  таблица, проверка результата); выполнен в T-043.
- **`textures/`** — 16 PNG примеров (T-043, приняты PR #43) + `textures/README.txt` (манифест
  размеров/SHA-256/палитр); PNG не изменялись.
